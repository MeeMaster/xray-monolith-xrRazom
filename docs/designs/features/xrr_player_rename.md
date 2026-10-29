# Mid-game player rename — design & implementation plan

Status: **DRAFT 2026-07-12 — design reviewed against code; carried over from the
VS Code design session ("change player name midgame"), §7 lists the deltas made
during review.**
Branch: TBD (off `develop`; at review time proto 41, next free XrrMsgType slot
**0x9C** — re-verify both at the source, `xrr_net_rpc.h` /
`xrr_net_handshake.cpp`, before starting).

## 1. Feature summary (requirements)

1. A player can change their display name mid-session (host and peer alike).
2. Other players get a notification "X is now known as Y".
3. The **host validates** the new name: rejected if taken by an active peer,
   the host, or **any offline `peer_db` entry** (someone's persisted identity).
4. On rejection: the requester's name reverts locally and they get a targeted
   notification with the reason.
5. On success: requester's local name updates, everyone's view of that player
   updates (nameplate, chat author), and the host-side sidecar identity is
   re-keyed — loadout/relations/conditions survive the rename.

## 2. The core model — name is identity, not cosmetics

Nickname is the **primary key** of a peer's persistent identity on the host.
Three concepts ride on the same string and must all update atomically:

| Concept | Where it lives | Verified anchor |
|---|---|---|
| **Identity** (loadout, relations, conditions, money, rank) | `XrrPeerDb::m_db` — `unordered_map<xr_string, PeerPlayerData>` keyed by lowercase nickname | `xrr_peer_db.h:7,52,67` |
| **Routing** (netid → nick → db entry) | `XrrPlayerManager::PeerInfo.nickname` | `xrr_player_manager.h:43` |
| **Display** (nameplate, chat author) | CSE `CSE_ALifeTraderAbstract::m_character_name{,_str}` set at avatar spawn; live object reads `CInventoryOwner::m_game_name` | `xrr_peer_proxy.cpp:444-445`, `xrr_nameplates.cpp:127-132` |

A rename re-keys the identity map node (preserving the full payload), updates
routing, and refreshes display on the live objects everywhere. This aligns
with the existing model rather than inventing a parallel one.

**Alternative considered and rejected:** re-keying `peer_db` by netid (SteamID)
and demoting the name to display-only would make rename trivial — but it is a
sidecar format change (v10), breaks the LAN case (LAN netids are per-install,
not stable identities), and contradicts the deliberate "name is the stable
identity across reconnects" decision (`xrr_peer_db.h:7`). Out of scope.

## 3. Motivation upgrade: this fixes a live latent bug

`RestoreSettings` is registered as the `on_option_change` MCM callback
(`xrr_callbacks.script:342`) and **already calls
`XrrNet():SetNickName(xrr_mcm_player_name())` unconditionally mid-session**
(`xrr_core.script:136`). Today, editing `player_name` in MCM mid-game:

- on a **peer**: silently rewrites `m_nickname` → the next reconnect's HELLO
  carries the new name (a level transition reuses the link and sends no
  HELLO; it is only sent on connect, `xrr_link.cpp`) → host `peer_db` lookup misses the old entry →
  identity/loadout orphaned, or spurious "nickname taken" rejection;
- on the **host**: `get_nickname()` changes for future HELLO collision checks
  while every connected peer still displays the old name on the host's avatar
  clone — permanently inconsistent.

The feature therefore **must gate this line**: while a session is active, the
MCM change routes through the rename request instead of raw `SetNickName`.
Solo (no session) keeps today's direct path byte-for-byte.

## 4. Trigger — MCM `on_option_change`, no polling

- Cache the **applied** name (`_G.xrr_applied_name`) when a session starts /
  join completes — the name the host accepted, not the raw MCM value.
- In `RestoreSettings` (or a sibling handler on the same callback): if session
  active and `xrr_mcm_player_name() ~= xrr_applied_name` → fire the rename
  request; do **not** call `SetNickName` directly. Host and peer share the
  watcher; only transport differs (host validates locally, peer sends RPC).
- `on_option_change` is in-game only (`ui_main_menu.script:227`) — main-menu
  edits keep flowing through the existing pre-join paths. No 1 Hz poll needed.
- In-flight guard: ignore a new request while one is pending; reset the
  baseline on accept/reject so the watcher doesn't re-fire.

## 5. Wire protocol — one slot, sub-action byte, proto bump

Mint one `XrrMsgType` at the next free slot (0x9C at review time — verify):

```
PLAYER_NAME_CHANGE  (leading sub-action u8)
  0x00 REQUEST  peer → host : w_str(new_name)
  0x01 NOTIFY   host → all  : w_u64(netid) + w_str(old_name) + w_str(new_name)
  0x02 REJECT   host → one  : w_u8(reason_code) + w_str(attempted_name)
```

All three reliable. The host applies its own rename directly (no self-send)
and broadcasts NOTIFY with its own netid. NOTIFY carries `old_name` so the
"X is now Y" notice never races the display refresh; REJECT carries the
attempted name for the localized message. Bump `XRR_PROTOCOL_VERSION`
(41 → 42 at review time).

## 6. Host-side validation (authoritative)

On REQUEST (or host's own change), resolve `sender_netid → current nick`, then:

1. **Sanitize** — trim; non-empty after trim; cap at **63 bytes** (the HELLO
   snapshot buffer `m_nickname_hello[64]`, `xrr_net_manager.h:740`); strip `%`
   (CGameFont varargs hazard — `xrr_nameplates.cpp:149`,
   `docs/engine/ui-dxml-fonts.md`, Fonts and HUD text).
2. **No-op / case-only guard** — `to_lower(new) == to_lower(current)` for the
   same peer is a cosmetic-case change (alice→Alice): allowed, skips collision
   check, still runs the full apply so casing propagates.
3. **Uniqueness — stricter than join.** The join check
   (`xrr_net_handshake.cpp:258-271`) rejects active-peer and host collisions
   but *intentionally reuses* offline `peer_db` entries. A rename must
   additionally reject **offline entries** (`connected == false`) — renaming
   into one would absorb someone else's persisted identity. The requester's
   own entry is excluded (you can always rename yourself).

`reason_code`: `0 taken_active`, `1 taken_host`, `2 taken_offline`, `3 invalid`.

## 7. Success path

Host, in order (single-threaded on the dispatch tick, so `netid→nick→find`
stays consistent):

1. **Re-key identity** — new `XrrPeerDb::rename(old_nick, new_nick)`:
   `m_db.extract(to_lower(old))` → re-insert under `to_lower(new)`, set
   `pd.nickname = new_nick`. No-op-safe; preserves the whole payload.
   (Skip for host self-rename — the host has no `peer_db` entry.)
2. **Update routing** — `XrrPlayerManager::rename_peer(netid, new_nick)` sets
   `PeerInfo.nickname`. Host self-rename: existing `set_nickname` path (keeps
   the `m_nickname_hello` snapshot + mutex discipline intact,
   `xrr_net_manager.cpp:224-227`).
3. **Refresh display on host** — live object:
   `CInventoryOwner::ChangeName(new)` (**exists already**,
   `InventoryOwner.h:63-67` — sets `m_game_name_str` + `m_game_name =
   TranslateName(...)`); CSE: reassign `m_character_name_str` /
   `m_character_name` exactly as spawn does (`xrr_peer_proxy.cpp:444-445`,
   shared helper) so future spawns/join-bulks carry the new name.
4. **Broadcast NOTIFY** `(netid, old, new)`.
5. **Persist** — next `peer_db().save()` writes the re-keyed map; no sidecar
   version bump (layout unchanged, only a key moved).
6. **Notice on host** — "X is now known as Y" via the existing news overlay
   (same channel as `OnPlayerConnected`, `xrr_net_client.script:95-101`).

Each peer on NOTIFY:

- Resolve the clone via `player_dummy_netid_to_client()` (populated on both
  perspectives — `xrr_nameplates.cpp:97`), call `ChangeName` on the live
  object + update its client-side CSE fields. Best-effort: if the clone isn't
  spawned yet, the next spawn reads the current name anyway.
- Show the notice.
- If `netid` is **own**: set `xrr_applied_name = new_name`, call the local
  `SetNickName(new_name)`, and **write back to the MCM store** —
  `axr_main.config:w_value("mcm", "xrrazom/player_name", new_name)` +
  `:save()` (pattern: `xrr_ui_peer_faction.script:563-569`). Critical:
  the next reconnect's HELLO must carry the accepted name or
  the re-keyed sidecar entry is orphaned.

## 8. Failure path (REJECT)

Requesting peer only:

- Revert the MCM store to `xrr_applied_name` (same write-back mechanism) and
  reset the watcher baseline so it doesn't re-fire.
- Targeted localized notice ("Name 'Charlie' is already taken", per
  `reason_code`) — strings in `configs/text/eng|rus/ui_xrrazom.xml`.
- Host self-rename rejection: no RPC — inline revert + local notice.

## 9. New/changed surface

**C++**
- `xrr_net_rpc.h` — `PLAYER_NAME_CHANGE` enum entry (end of player section).
- `xrr_net_manager_send.cpp` — writers `send_name_change_request` (peer),
  `broadcast_name_change`, `send_name_change_reject` (host).
- `xrr_net_rpc.cpp` — `dispatch_one` case: host = validate + apply,
  peer = apply NOTIFY / handle REJECT.
- `XrrPeerDb::rename`, `XrrPlayerManager::rename_peer`.
- Shared `xrr_set_player_display_name(client_id/host_id, name)` helper
  (live `ChangeName` + CSE refresh), used by host apply and peer NOTIFY.
- Validation helper (sanitize + uniqueness incl. offline scan).
- Lua surface: `XrrNet():RequestNameChange(name)` (or on the players facade),
  callbacks `OnNameChanged(netid_str, old, new, is_self)` /
  `OnNameRejected(reason, attempted)` — netid crosses into Lua as a decimal
  string per the u64 rule (`xrr_lua_call.h`).
- `XRR_PROTOCOL_VERSION` bump.

**Lua**
- `xrr_core.script` — gate the `SetNickName` line in `RestoreSettings` on
  session-active; add the applied-name baseline + request dispatch.
- `xrr_net_client.script` / `xrr_net_server.script` — `OnNameChanged` /
  `OnNameRejected` handlers: notice + MCM write-back/revert.
- `ui_xrrazom.xml` strings (eng/rus).

**Persistence** — no sidecar version bump.

## 10. Edge cases

- **Rename during join (Phase A)** — watcher gated until join complete; host
  drops REQUESTs from peers not yet registered/ready.
- **Rename + disconnect race** — host validates on the main dispatch tick;
  a vanished netid fails resolve → drop silently.
- **Two peers race for the same name** — serialized on the host tick; first
  wins, second gets `taken_active`.
- **Case-only self-rename** — allowed; propagates casing everywhere.
- **Old saves keep the old key (known limitation)** — a rename does not
  rewrite sidecars inside existing saves. Loading a pre-rename save restores
  the old-name entry while the peer's MCM now holds the new name → the peer
  joins that world as a fresh identity (same behaviour as any menu rename
  today; strictly better than today's mid-session silent divergence, §3).
  Document, don't engineer around.
- **MCM UI staleness** — writing the store directly doesn't refresh an open
  MCM page's widget; acceptable (same pattern as `SaveCoopOptions`).

## 11. Implementation stages

1. **Stage 1 — C++ core**: enum + writers + dispatch, `XrrPeerDb::rename`,
   `rename_peer`, display helper, validation, Lua bindings, proto bump.
2. **Stage 2 — Lua**: `RestoreSettings` gate + watcher, client/server
   handlers, MCM write-back/revert, strings.
3. **Stage 3 — netproto review**: run the `netproto-reviewer` agent over the
   new message (writer/reader/enum/Lua symmetry, u64 rule).
4. **Test matrix** (2-player, host + Sandboxie peer):
   - peer rename to free name → all three surfaces update on both machines;
     reconnect + level transition keep the loadout;
   - peer rename to host's / active peer's / offline entry's name → revert +
     targeted reason;
   - host self-rename → peers' view of host updates; future join collision
     checks use the new name;
   - case-only rename; rename attempt during Phase A; rename → save → load.
