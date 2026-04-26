# xrRazom — Development Roadmap

Sprints are ordered by dependency, not calendar time.
Each sprint has a single testable goal and a clear done condition.

---

## Sprint A — Join Flow Foundation ✅ (2026-04-20)

**Goal:** Peer can connect to host, host sends target level, peer's C++ layer accepts it.

| Item | Status |
|---|---|
| `LOAD_LEVEL (0x13)` message type + writer | ✅ |
| `CLIENT_READY (0x14)` message type + writer | ✅ |
| `SHOW_START (0x15)` message type + writer | ✅ |
| `XrrNetManager::set_pending_join` / `clear_pending_join` | ✅ |
| `GameManager:SendLoadLevel` / `SendShowStart` / `SendClientReady` Lua API | ✅ |
| 48-bit LAN IDs (fit in 53-bit double mantissa — safe Lua round-trip) | ✅ |
| `GameManager:SetNickName` / `GetNickName` Lua API | ✅ |
| Nickname collision detection in `dispatch_hello_from_peer` | ✅ |
| `JOIN_TASK_BULK (0x10)` builder (`BeginBulkTask` / `AddBulkTask` / `FlushBulkTask`) | ✅ |

---

## Sprint B — Peer Lands on Host Level ✅ (2026-04-21)

**Goal:** Peer physically loads and spawns on the host's current level at host's position.

**Done condition:** Peer log clean, peer appears at host's coords, no crash on either side.

| Item | Status |
|---|---|
| `actor_on_first_update` guards `SetGameLoaded` / `SendClientReady` against `fake_start` | ✅ |
| Pending join fires `ChangeLevel` only after real-level `m_game_loaded` | ✅ |
| Remove broken autosave wipe (`FS.file_delete`) from `xrr_net_manager.cpp` | ✅ |
| `player_ready` guard in `OnClientReady` — prevents double sync on fake_start→real transition | ✅ |
| Timer key collision fix — `"Sync_Spots_<netid>"` / `"Sync_Stashes_<netid>"` | ✅ |
| **Verified:** peer on host map, both logs clean | ✅ |

**Known limitation:** First-time peer (no existing save) briefly loads the vanilla faction-start
level before the pending join redirects them to the host's level. Returning peers with a save
skip this detour. Accepted for now; can be eliminated in Sprint E with a save-presence handshake.

---

## Sprint C — Sync Correctness on Join ✅ (2026-04-21)

**Goal:** Peer joining a running session sees correct task/map/economy state immediately.

| Item | Status |
|---|---|
| Verify task sync arrives and `OnJoinTask` applies correctly on peer | ✅ |
| Verify map spot sync arrives and PDA spots are visible on peer | ✅ |
| Verify economy difficulty factors apply on peer | ✅ |
| Stash sync via RPC arrives and stash map spots appear | ✅ |
| Surge/psi-storm active state syncs correctly at join time | ✅ |
| `CLIENT_READY` sync arrives while peer is on intermediate level — confirm benign | ✅ |

All six join-time sync messages now dispatched in C++ from `OnClientReady` with zero Lua round-trips. See `docs/phase5_alife_and_patching.md §5.1`.

---

## Sprint D — Disconnect / Reconnect Stability

**Goal:** Peer can disconnect and reconnect cleanly without requiring host restart.

| Item | Status |
|---|---|
| `player_ready` / `player_nicknames` tables cleared correctly on disconnect | 🔲 |
| `m_game_loaded` reset on client disconnect so pending join can re-fire on reconnect | 🔲 |
| Host session survives peer disconnect without state corruption | 🔲 |
| Reconnect identity — peer re-registers with same LAN ID, host treats as returning peer | 🔲 |
| `has_peer_file` returns true when peer's autosave exists → host sends `LOAD_LEVEL` instead of `SHOW_START` | 🔲 |

---

## Sprint E — Peer Persistence (save-presence handshake)

**Goal:** Peer with an existing save skips faction-start detour and lands directly on host's level.

| Item | Status |
|---|---|
| Include `has_save(bool)` flag in `CLIENT_READY` or a new handshake message | 🔲 |
| Host sends `LOAD_LEVEL` (no faction UI) when `has_save=true` | 🔲 |
| Peer file on disk: write `"peer - <netid>.scop"` after first successful join | 🔲 |
| Host reads peer file on reconnect for spawn position (vs defaulting to host position) | 🔲 |

---

## Sprint F — NPC AI Sync ✅ (2026-04-24)

**Goal:** Peers see host-owned NPCs move, aim, fire, and die in real time with correct animation and inventory.

| Item | Status |
|---|---|
| `ALIFE_NPC_STATE_BULK (0x1D)` 30 Hz unreliable delta stream: pos + yaw + aim + health + flags | ✅ |
| Mirror NPC spawn/release (`ALIFE_ONLINE_BULK 0x19`, `ALIFE_ENTITY_ONLINE 0x1A`, `ENTITY_RELEASED 0x1B`) | ✅ |
| Animation Layer 1 — base pose via `AI_FLAGS + force_sync_anim_state()` | ✅ |
| Animation Layer 2 — planner-driven (draw/holster/aim) via `AI_PLANNER_STATE (0x0080)` | ✅ |
| Animation Layer 3 — script-queue (idle gestures) via `ALIFE_NPC_SCRIPT_ANIM (0x1E)` | ✅ |
| Weapon fire sync — `FLAG_FIRING (0x40)`; edge-detected; damage gated; magazine refill | ✅ |
| Reload animations — `AI_WEAPON_STATE (0x0100)`; excluded from heartbeat | ✅ |
| NPC inventory + visual sync — `ALIFE_NPC_INVENTORY (0x20)`, `visual_name`, `character_name` | ✅ |
| Runtime weapon switch — `ALIFE_NPC_WEAPON_CHANGE (0x1F)` reliable | ✅ |
| Heartbeat recovery (~2 s) for packet-loss / late-join | ✅ |
| Peer-killed RPC — `PEER_NPC_KILLED (0x1C)` | ✅ |

Key bugs fixed: idle-animation freeze, `weapon_bones()` strapped_mode overwrite, stalker mirror XFORM rotation.

**Remaining:** grenade throw + monster melee attack sync — see `docs/impl_grenade_mutant_sync.md`.

---

## Sprint G — Player Actor Sync

**Status:** shipped 2026-04-26. Smoothness pass landed 2026-04-26 (later same day). See [`player_sync.md`](player_sync.md) for the canonical reference.

**Approach taken:** CAI_Stalker dummy proxy (re-uses NPC mirror infrastructure) rather than a custom actor class. Visual fidelity via `set_visual_name()` on the proxy, weapon mirroring via `ensure_mirror_weapon` + addon state sync.

**Smoothness pass — fixes shipped:**

- Send rate 50 Hz with 500 ms heartbeat; AI_POS forced every tick during motion so receiver NET deque always has fresh samples
- Receive-time NET timestamping (no logical clock; sample spacing matches actual arrival spacing → engine interp speed = peer's real ground speed)
- Discontinuity handling in `apply_net_update` (fresh-proxy / spatial-jump / temporal-jump) with timestamp compression for slides + position overwrite for true teleports; NET never emptied (autosave thread asserts `!NET.empty()`)
- Receiver-owned `movement_type` via 5-sample NET-deque velocity window with hysteresis in `CAI_Stalker::UpdateCL` — eliminates "running in place" and Walk/Run flicker; sender vtier is informational only
- Unconditional `XFORM().translate_over(NET_Last.p_pos)` for mirrors regardless of `animation_movement_controlled()` — fixes mirror getting stuck during run animation
- Reliable peer↔host send_full handshake on join — both sides have each other's full state immediately after their respective mirrors are registered

| Item | Status |
|---|---|
| `xrr_player_sync.{h,cpp}` — sender + struct (`XrrPlayerSyncState`) | ✅ |
| `xrr_rpc_player_sync.cpp` — peer-side handlers (host apply + relay; peer apply) | ✅ |
| `PLAYER_STATE (0x22)` unreliable — pos/yaw/aim/health/flags/radiation, ~30 Hz | ✅ |
| `PLAYER_EQUIPPED (0x23)` reliable — visual/armor/weapon/slot/addon state | ✅ |
| `FLAG_RELOAD = 0x80` — reload edge mirror | ✅ |
| Addon state (scope/silencer/GL) sync — in-place via `SetAddonsState` + `UpdateAddonsVisibility` | ✅ |
| Visual swap on armor change | ✅ |
| Player dummy registry on `XrrNetManager` | ✅ |
| `WEAPON_FIRED` standalone message | dropped — `FLAG_FIRING` edge in PLAYER_STATE flags suffices |
| `DAMAGE_EVENT` reliable | 🔲 (next) |
| Player name tags on HUD (`ShowNames` MCM flag) | 🔲 |
| Player map markers (`ShowMarks` MCM flag) | 🔲 |

**Deferred follow-ups:** see [`.tasks/player_sync_followups.md`](../.tasks/player_sync_followups.md) — custom no-supplies NPC section, Lua/C++ poller consolidation.

---

## Phase 5 — A-Life Sync & Game Patching (planned 2026-04-21)

**Goal:** Close A-Life sync foundation and promote `_stash` game patches so shared world state is consistent between host and peer. Frozen-world model (no NPC position sync, no squad replication); `tasks_*.script` deferred.

Full plan: [phase5_alife_and_patching.md](phase5_alife_and_patching.md).

| Phase | Item | Status |
|---|---|---|
| 5.1 | Join-time state sync: `JOIN_INFO_PORTIONS (0x18)`, `JOIN_ACTOR_PSTOR (0x17)`, `JOIN_TASK_BULK`, `JOIN_ECONOMY (0x12)`, `JOIN_ENTITIES_BULK (0x16)`, `EMISSION_SYNC_WITH` — all dispatched from `CLIENT_READY` in C++, zero Lua round-trips. `HasPendingJoin()` guard defers `CLIENT_READY` until peer lands on real level. Task PDA sync + DRX SL task persistence verified. | ✅ 2026-04-21 |
| 5.2 | Promote `xrr_patch_world.script` (death/resurrection, campfire, doors, buttons) | 🔲 |
| 5.3 | Promote `xrr_patch_items.script` (stash UI, treasure, workshop) | 🔲 |
| 5.4 | Promote `xrr_patch_game.script` (surge/psi-storm orchestration → typed `EMISSION (0x06)`) | 🔲 |
| 5.5 | Promote `xrr_patch_pda.script` (NPC contacts / faction tabs) | 🔲 |
| 5.6 | Migrate legacy `RPC()` → typed: `ONGOING_TASK_SYNC`, `STASH_BULK`, `JOIN_MAP_SPOTS` writer, `CHAT` writer (0x19–0x1C) | 🔲 |
| 5.6b | Real-time map spot sync — broadcast individual `ADD_MAP_SPOT (0x1D)` / `REMOVE_MAP_SPOT (0x1E)` when host's map changes mid-session; re-enable the commented-out `rsm()` hook in `xrr_pda_sync.script` | 🔲 |
| 5.7 | Stability — `INVALID_ID (65535)` guard sweep, `m_game_loaded` reset on client disconnect, `has_peer_file` read side | 🔲 |

Phase 5 subsumes parts of Sprint C (sync correctness) and Sprint D (INVALID_ID, m_game_loaded, has_peer_file). Sprint E (peer-file writing) and Sprint F (player visibility) remain separate tracks.

---

## Deferred / Long-term

| Item | Notes |
|---|---|
| Host migration | Requires ALife state transfer — very hard without engine changes |
| Dedicated headless host | Engine rendering stripped; clients connect to it |
| Chat (`xrr_chat.script`) | Module written; key bind registration commented out — promote alongside `CHAT` writer in Phase 5.6 |
| Quest patch (`xrr_patch_quests.script`) | NPC dialog lock hooks commented out — deferred with `tasks_*.script` |
| `tasks_*.script` (18 files in `_stash`) | Quest definitions — deferred until A-Life foundation + patches are stable |
| `xrr_patch_items.script` event-driven RPCs | Workshop craft, mine plant, stash create — keep on RPC until Phase 5.6 successor pass |
