# Ledger: docs/designs/features/xrr_player_rename.md

Package S, target `docs/guides/session_lifecycle.md`. `RS` =
`src/xrGame/xrRazom/sync/xrr_rename_sync.cpp`; `ST` = `src/xrGame/xrRazom/core/xrr_settings.cpp`.

## 1. Verdict

**FOLD → `guides/session_lifecycle.md`.** Fully built (ed578dcda "mid-session player rename,
host-validated", then 05faa9a4c moved the trigger to the `xrr_player_name` console variable). The doc's
own status ("DRAFT 2026-07-12 … Branch: TBD") is stale, which is likely what the README's ⚠ flags. The
as-built trigger and persistence differ from the design (§5), so fold from the code, not the doc.

**Where it fits:** the guide has no rename text. Suggested home: a short subsection
"### The nickname is the identity" at the end of "Connect: the HELLO checks" (the nickname row there
already says "PeerDb keys a player's record by nickname"), covering the join check and the rename
together. Not in "Saves": a rename touches PeerDb in memory only; the sidecar follows at the next save.

## 2. Facts to fold

### The identity model
- PeerDb is keyed by the lowercased nickname (`XrrPeerDb::to_lower`, the only case fold;
  `player/xrr_peer_db.cpp`); `PeerInfo.nickname` routes netid → nick (`player/xrr_player_manager.*`);
  display lives in the avatar's live `CInventoryOwner` name and its CSE `m_character_name{,_str}`.
  **[in-guide: Connect]** only as "PeerDb keys a player's record by nickname"; the rest **[missing]**.
- HELLO accept calls `peer_db().ensure(nick, netid)`: an existing (offline) record under that
  nickname is reused and marked connected; that is how a reconnect restores its identity
  (`xrr_on_hello_received`, `net/xrr_net_handshake.cpp`; `XrrPeerDb::ensure`). **[missing]** (also in
  the config-manifest ledger).
- The HELLO nickname check is case-insensitive against connected peers and the host, and deliberately
  does not check offline PeerDb records. **[missing]** (case-insensitivity) / **[in-guide: Connect]**
  (the row itself).

### Rename trigger (as built)
- The name is the console variable `xrr_player_name` (`CCC_XrrPlayerName`, `console_commands.cpp`);
  on a changed value it calls `xrr_settings_on_player_name_changed` (`ST`):
  - no manager (the `user.ltx` replay) → nothing;
  - unchanged vs `get_nickname()` → nothing;
  - no session → `set_nickname` directly (`""` becomes `"Player"`);
  - in session, join not complete (`is_join_complete()`) → the value is rolled back to the name in
    use and persisted; "request dropped: join not complete";
  - otherwise `xrr_request_name_change` (`RS`). **[missing]**.
- `XrrNet():RequestNameChange` does not exist; the replacement is setting the cvar
  (`docs/guides/lua_api.md` 1.3 table). **[missing]** here; already right in `lua_api.md`.

### Wire: `PLAYER_NAME_CHANGE` (one slot, sub-action byte)
- Row in `net/xrr_msg_table.h` (jf=0); sub-action `XrrNameChangeSub` (`net/xrr_net_rpc.h`):
  `REQUEST` peer → host `str new_name`; `NOTIFY` host → all `u64 netid, str old, str new`
  (`send_rpc_all`); `REJECT` host → requester `u8 reason, str attempted` (`send_rpc_to_conn`). Reasons
  `XrrNameChangeReason`: 0 taken by an active peer, 1 taken by the host, 2 owned by an offline PeerDb
  record, 3 invalid (empty after sanitize); `0xFF` = OK, internal. Dispatched from `RPC`
  `dispatch_one` → `xrr_handle_player_name_change` (`RS`). **[missing]**.
- Host drops a `REQUEST` whose sender connection maps to no netid or to a peer not ready
  (`netid_by_conn`, `is_ready`). The requester is taken from the connection, not the payload.
  **[missing]**.

### Host validation and apply (`host_apply_name_change`, `RS`)
- Requester vanished (no current nick) → silent drop.
- `sanitize_player_name`: strips `%` and `"`, trims whitespace, caps at 63 bytes (the HELLO nickname
  buffer). Empty → `INVALID`. **[missing]**.
- `validate_name_collision`: a case-only change of one's own name is always OK; then collision with
  another connected peer → `TAKEN_ACTIVE`; with the host's name (peer requester) → `TAKEN_HOST`; with
  any PeerDb record → `TAKEN_ACTIVE` if connected, else `TAKEN_OFFLINE`. **Stricter than HELLO**, which
  reuses an offline record: a rename must not take over someone's persisted identity. **[missing]**.
- Reject: a peer gets `REJECT`; the host's own rejected rename rolls `xrr_player_name` back
  (`xrr_settings_persist_player_name(get_nickname())`) and fires `OnNameRejected` locally.
  **[missing]**.
- Accept, host self-rename: `set_nickname`, persist the cvar (`cfg_save`), update the local actor's
  live name and CSE fields directly (not `se_actor:set_character_name`, which re-enters Lua). The host
  has no PeerDb record. **[missing]**.
- Accept, peer: `XrrPeerDb::rename(old, new)` (extract + re-insert the node under the new key, payload
  intact; case-only change rewrites `nickname` in place), `XrrPlayerManager::rename_peer`, then
  `set_player_display_name` on the host's copy of that avatar (live `ChangeName` + CSE fields, so later
  spawns, join bulks and the PDA ranking carry it). A failed `rename` logs "identity not re-keyed"
  (should be impossible: HELLO `ensure` created the record). **[missing]**.
- Then `NOTIFY` to every ready peer (the renamed one included), and `OnNameChanged` on the host. A
  joining peer is skipped safely: its join bulk is built from the re-keyed PeerDb. **[missing]**.

### Peer apply
- `NOTIFY` about itself: `set_nickname`, persist the cvar (so the next `HELLO` carries the accepted
  name, or the re-keyed record is orphaned), update the local actor's display name. About someone else:
  `set_player_display_name` on that avatar copy, best-effort (an unspawned copy reads the new name at
  spawn). `REJECT`: roll the cvar back to `get_nickname()`. **[missing]**.
- Lua: `OnNameChanged(netid_str, old, new, is_self)` (`xrr_net_client.script`, fires on every machine,
  host included; netid as a decimal string) shows `st_xrr_renamed`; on the host it also re-keys the
  companion leaders (`xrr_patch_companions.rename_leader`). `OnNameRejected(reason, attempted)` shows
  `st_xrr_name_taken_active` / `_host` / `_offline` / `st_xrr_name_invalid` (eng/rus/ukr present).
  **[missing]**.

### Persistence
- No sidecar change: the next `XrrPeerDb::save` writes the re-keyed map. **[missing]**.
- Older saves keep the old key: loading a pre-rename save restores the old-name record, and the peer
  (now carrying the new name) joins that world as a new character. **[missing]**; known limitation.

## 3. Decisions worth keeping

- **The nickname is the identity key, not cosmetics.** Rejected: re-keying PeerDb by netid and making
  the name display-only — a sidecar format change, and LAN netids are per install, not stable
  identities.
- **A mid-session name change can only go through the host-validated rename.** A raw local change would
  orphan the peer's PeerDb record at the next `HELLO` (or collide), and a host's raw change would leave
  every peer showing the old name.
- **Rename uniqueness is stricter than the join check**: HELLO reuses an offline record on purpose
  (reconnect), a rename must not absorb one.
- **One message with a sub-action byte**, `NOTIFY` carrying `old` so the "X is now Y" notice never races
  the display refresh.
- **Old saves are not rewritten** (document, don't engineer around).

## 4. Open items / known gaps

| Item | Code confirms open? | In-game status claimed | Home |
|---|---|---|---|
| A pre-rename save restores the old-name record; the renamed peer joins it as a new character | yes, by design | — | guide known gaps |
| No in-flight guard (design §4): a second change while a request is pending sends another request; each is validated in order, so the end state is consistent | yes: nothing records a pending request (`ST`, `RS`) | — | not a gap unless the user wants it; mention only if folded |
| `HELLO` does not sanitize the nickname the way a rename does (no `%`/`"` strip, no trim), and its collision check is exact apart from case: `"Bob "` and `"Bob"` both join, as distinct PeerDb keys | yes (`xrr_on_hello_received` vs `sanitize_player_name`) | — | `code_issues_to_revalidate.md` (§8b) |
| Other per-nickname state outside PeerDb and companions (Lua tables keyed by nick, e.g. UI rosters, map marks) | not swept; only `rename_leader` re-keys anything in Lua | — | ask / later sweep |
| Design §11 test matrix (free name, taken host/active/offline, host self-rename, case-only, Phase A, rename → save → load) | — | never recorded as run | ask user |

## 5. Contradictions (prefix CS)

- **CS11 status.** Doc: "DRAFT 2026-07-12 … Branch: TBD". Code: built (ed578dcda, 05faa9a4c). README:
  "implemented †" with ⚠. Doc stale.
- **CS12 trigger.** Doc §3/§4/§9: MCM `player_name`, `on_option_change` → `RestoreSettings` gate,
  `_G.xrr_applied_name` baseline, in-flight guard. Code: the `xrr_player_name` cvar's `Execute` →
  `xrr_settings_on_player_name_changed`; the baseline is `get_nickname()`; no in-flight guard; no MCM
  involvement. Doc stale (the settings migration replaced MCM).
- **CS13 persistence of the accepted / reverted name.** Doc §7/§8: write back into the MCM store
  (`axr_main.config:w_value("mcm", "xrrazom/player_name", …)`). Code: `xrr_settings_persist_player_name`
  sets the cvar and runs `cfg_save` (`user.ltx`). Doc stale.
- **CS14 Lua surface.** Doc §9: `XrrNet():RequestNameChange(name)`. Code: no such binding;
  `docs/guides/lua_api.md` lists it as removed in favour of the cvar. Doc stale; lua_api right.
- **CS15 sanitize.** Doc §6: strip `%` only, cites `xrr_nameplates.cpp:149` as a CGameFont varargs
  hazard. Code: strips `%` and `"`; the nameplate draws with `Out(x, y, "%s", nick)`
  (`ui/xrr_nameplates.cpp`), so the hazard there is already closed; the `%` strip still matters for
  other `printf`-style text paths (not traced). Minor.
- **CS16 strings.** Doc §8/§9: strings in `eng|rus`. Code: eng, rus and ukr present. Doc stale.
- **CS17 slot / proto.** Doc: slot 0x9C, proto 41 → 42. Slots have no wire value now (`xrr_msg_table.h`
  row order); proto is 145. Drop.

## 6. In-game test status

- README row: "implemented †" (built, not tested in-game) and ⚠ (flagged).
- Doc status: "DRAFT … design reviewed against code" — no run recorded.
- §11 test matrix listed as a plan, no results.
- No memory note records a rename run (memory grep: no rename project note).
- Questions for the user: has a mid-session rename been tried at all (peer to a free name; peer to a
  taken name; host self-rename), especially after the move to the `xrr_player_name` console variable?
  If not, the guide section carries `†`.

## 7. Drop list

- Status/branch header, proto and slot numbers (CS17), line-number anchors throughout.
- §3 "motivation upgrade" (the latent MCM bug it described no longer exists in that form; its lesson is
  the decision "only through the host-validated rename").
- §4 MCM trigger design, §9 surface list, §11 stages (built or replaced).
- §10 edge cases except "old saves keep the old key" (kept as a gap) and the join/disconnect races,
  which are now plain code facts (§2).
- "MCM UI staleness" (no MCM page involved any more).

## 8. Code findings

(a) Wrong code comments: none found. (`set_nickname`'s "a host rename sanitizes it" is right:
`host_apply_name_change` sanitizes before every accept.)

(b) Suspected defects:
- **HELLO nickname is not sanitized** (`xrr_on_hello_received`, `net/xrr_net_handshake.cpp`, vs
  `sanitize_player_name`, `RS`): a join name can carry `%`, `"`, or leading/trailing spaces that a
  rename would strip, and lookalike names (`"Bob"` / `"Bob "`) both join. Sure about the code path;
  impact unclear (low). The cvar side may already trim (`CCC_String` not checked).

## 9. Stale claims in other docs

- `docs/README.md` row: "implemented †" ⚠ — goes with the source; the † carries to the guide section
  unless the user reports a run.
- `docs/guides/coop_ui.md` ("The nickname is the cvar `xrr_player_name` … capped where it is read") and
  `docs/guides/lua_api.md` (`RequestNameChange` → cvar) agree with the code.
