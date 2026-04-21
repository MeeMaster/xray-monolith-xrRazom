# Phase 5 — A-Life Sync & Game Patching

> **Phase 5.1 shipped 2026-04-21.** See the "What actually landed" section below.
> Planning scope: STogether-style frozen-world A-Life, defer `tasks_*.script`, A-Life first.

## What actually landed in Phase 5.1

Six typed messages now dispatched from the `CLIENT_READY` handler entirely in C++ — no Lua round-trips in the join-sync hot path:

| Message | Hex | What it syncs |
|---|---|---|
| `JOIN_INFO_PORTIONS` | 0x18 | Host's ALife info-portion registry (`m_known_info_registry`) — fixes DRX SL task instant-completion |
| `JOIN_ACTOR_PSTOR` | 0x17 | Full actor pstor via recursive typed-value serialiser (bool/number/string/table, depth 3, strip list applied) |
| `JOIN_TASK_BULK` | 0x10 | Active task instances — `give_task` fires with pstor + info portions already in place |
| `JOIN_ECONOMY` | 0x12 | `diff_game` / `diff_eco` floats from `alife_storage_manager.get_state()` |
| `JOIN_ENTITIES_BULK` | 0x16 | Loot state of inv-boxes / corpses host already opened |
| `EMISSION_SYNC_WITH` | 0x0E×2 | Surge / psi-storm active state |

**Key architectural decisions taken during implementation:**

- All join-time sync moved out of Lua `OnClientReady` into `CLIENT_READY` `dispatch_typed` — zero DLL→Lua→DLL loops.
- `HasPendingJoin()` C++ guard added — `CLIENT_READY` deferred until peer lands on actual game level, not faction-select level. Prevents syncing to a level that transitions away.
- `sync_join_all` dedup via `m_ready_peers` — duplicate `CLIENT_READY` from fake_start→real-level transition silently dropped.
- `JOIN_ACTOR_PSTOR` sends full pstor (strip list: `_owner_net_id`, `debug_*`, `drug_*_expiration`, `companion_*`) rather than task-prefixed-only. Covers DRX SL progression flags, story milestones, and all quest context vars.
- `JOIN_INFO_PORTIONS` reads `CALifeSimulator::registry().get<CInfoPortionRegistry>()` directly — pure C++, no Lua API needed.
- `xrr_pstor_types.h` shared header ensures writer/reader enum values stay in sync at compile time.

**Verified:** peer joins host, task appears in PDA, DRX SL task persists (no instant completion). Host log shows all six `SyncJoin*` lines. Peer log shows `applied N/N` confirmations.

---

## Context

Sprints A+B (handshake, level load, peer lands on host's level) are done. The typed-message protocol is in place (22 XrrMsgTypes, 0x00–0x15), with Lua handlers wired through `_G`. Client-side A-Life suppression is already promoted (`xrr_patch_client.script` is byte-identical to its `_stash` version — ~50 alife_create/sim_squad/smart_terrain/death_manager/release_body_manager paths NOPed on clients). The host-authoritative model is live.

What's missing is the next layer:

1. Level-entity state must sync when a peer joins (inventory boxes, quest items, corpses — STogether's STAGE 1 equivalent).
2. The `_stash` patch files that drive shared world behaviour (death/resurrection flow, stash UI, surge/psi-storm orchestration, PDA contacts) are not yet promoted.
3. The live `xrr_net_server.script` still uses legacy `RPC()` string-eval for ongoing tasks / economy / stashes / PDA map spots — Sprint C holdovers.

Scope excludes `tasks_*.script` (18 files, deferred) and Phase 6 remote-player visibility (separate track). A-Life visibility model is **STogether-style frozen world** — no NPC position sync, no squad replication. This plan closes the A-Life foundation and re-introduces the shared-world patches needed for MP to behave consistently.

## Scope

**In scope:**

1. New typed message `JOIN_ENTITIES_BULK (0x16)` — join-time level-entity sync.
2. Promote `xrr_patch_world.script`, `xrr_patch_items.script`, `xrr_patch_game.script`, `xrr_patch_pda.script` from `_stash` → live, stripped of MP-dead branches.
3. Migrate remaining legacy `RPC()` string-eval calls in live code to typed messages: `ONGOING_TASK_SYNC`, `ECONOMY_SYNC`, `STASH_BULK`, `CHAT` writer, `JOIN_MAP_SPOTS` writer (reader already exists).
4. Stability pass: `INVALID_ID (65535)` guard sweep, `m_game_loaded` reset on client disconnect, `has_peer_file()` stub → real implementation (read side only; writing peer files is Sprint E).

**Out of scope (explicit):**

- `tasks_*.script` (18 quest-definition files in `_stash`) — deferred.
- NPC position sync, squad replication, smart_terrain sync — not in frozen-world model.
- Phase 6 remote-player visibility (binder_player wiring, position broadcast, death/respawn).
- `item_tent.script`, `xrr_chat.script` UI — re-introduce opportunistically alongside `CHAT` writer.

## Plan

### Phase 5.1 — Join-time State Sync — **SHIPPED 2026-04-21**

Shipped as a bundle of six typed messages; see the "What actually landed" section above. The original plan below targeted `JOIN_ENTITIES_BULK` as the lead deliverable — STogether's STAGE 1 level-entity sync, done correctly with typed payload instead of `serialize_table_simple` (O(n²), flagged in [weak_points.md](weak_points.md) as the join-time freeze spike). The remaining messages were pulled in during the same sprint.

**Files:**

- `src/xrGame/xrRazom/xrr_net_rpc.h` — add `JOIN_ENTITIES_BULK = 0x16` to enum.
- `src/xrGame/xrRazom/xrr_net_manager.cpp` / `xrr_net_manager_send.cpp` — writer: `BeginBulkEntities` / `AddBulkEntity(server_id, section, pos_x, pos_y, pos_z, flags, loot_state)` / `FlushBulkEntities`.
- `src/xrGame/xrRazom/xrr_net_rpc.cpp` dispatch_typed — reader: fan out per-entry `OnJoinEntity(...)` calls (same pattern as `JOIN_TASK_BULK` at L304).
- `xrRazom/gamedata/scripts/xrr_net_client.script` — add `OnJoinEntity(server_id, section, x, y, z, flags, loot_state)` handler; mark storage box as already-looted if flag set (mirrors `se_load_var(id, name, "loot_dropped")` path from `IsUsedStorage`).
- `xrRazom/gamedata/scripts/xrr_net_server.script` — in `OnClientReady` after `FlushBulkTask()`, iterate level objects on host level, emit bulk entries for inventory boxes, quest items, and stalker corpses with loot state.

**Reuses:**

- `PlayerManager::BeginBulkTask/AddBulkTask/FlushBulkTask` pattern — duplicate with entity-shaped payload (`src/xrGame/xrRazom/xrr_player_manager.cpp:110`).
- Existing `ENTITY_SPAWNED (0x02)` for runtime spawns; this is the *join-time bulk* complement, not a replacement.

**Pitfalls:**

- Gate on `CLIENT_READY` (already done) so peer has a live scene when the bulk arrives — STogether sent STAGE 1 before peer was confirmed on level, causing invalid local IDs.
- Emit server-IDs and resolve via `GetLocalIDByServerID` on peer; wrap all 48-bit IDs per luabind u64 rule ([architecture.md](architecture.md)).

---

### Phase 5.2 — Promote `xrr_patch_world.script`

Contains the MP death/resurrection flow (`bind_stalker_ext.death_manager_mp`) and shared interactive-object sync (campfire/instruments/doors/buttons via `GameManager:OnIInteract` + `GameManager:OnICustomAnimation`). Without it, MP death is undefined behaviour — solo calls `load_last_save` which corrupts the MP session.

**Files:**

- `xrRazom/gamedata/scripts/_stash/xrr_patch_world.script` → `xrRazom/gamedata/scripts/xrr_patch_world.script`.
- `xrRazom/gamedata/scripts/xrr_callbacks.script:130` — uncomment `xrr_patch_game.apply()` block and add `xrr_patch_world.apply()` (order: world before game).

**Cleanup required during promotion:**

- Strip every `if IsGameTypeSingle() then ... else ... end` dead else-branch — vanilla Anomaly is always single, so the else is unreachable dead code.
- Replace `alife_create_awaite` calls (single-global `AwaitThing`, concurrent-spawn corruption per [weak_points.md](weak_points.md)) with a request-token map — new C++ helper in `xrr_player_manager.cpp` returning a fresh `u32` token per spawn, keyed against a `std::unordered_map<u32, callback>`; Lua stores its closure per token.
- Dedupe with existing animation hooks in `xrr_callbacks.script` (campfire animation broadcast is already partially live).

**Audit:** `GameManager:OnICustomAnimation(...)` calls go through typed `ANIMATION (0x05)` — keep. `bind_stalker_ext.death_manager_mp` internal `RPC("bind_stalker_ext", "death_manager_mp", ...)` calls stay for now but flag for Phase 5.6 migration (low priority, small payload).

---

### Phase 5.3 — Promote `xrr_patch_items.script`

**Must precede any typed-stash migration** because `xrr_net_server.script:116–117` already references `treasure_manager.sync_all_stashes` and `item_backpack.sync_all_stashes` — currently a guarded no-op (`if treasure_manager.sync_all_stashes then`). This patch defines those functions.

**Files:**

- `xrRazom/gamedata/scripts/_stash/xrr_patch_items.script` → `xrRazom/gamedata/scripts/xrr_patch_items.script`.
- `xrr_callbacks.script` — add `xrr_patch_items.apply()` (after world).

**Cleanup:**

- Strip MP-dead `else` branches.
- Audit the many internal `RPC("treasure_manager", ...)`, `RPC("item_backpack", ...)`, `RPC("ui_workshop", ...)` calls. Keep them live for now; they're host→client dispatches for inventory operations. Phase 5.6 migrates the join-critical ones; event-driven ones stay on RPC until a later pass.
- The `GameManager:OnIDrop(obj:id(), 65535)` calls map to `DROP_ITEM (0x07)` — typed, already working.
- `engine_perform_special_sync` uses `RPC("xrr_patch_items", "receive_special_sync", ...)` — flag for later typed replacement (new `SPECIAL_SYNC` msg), not blocking.

---

### Phase 5.4 — Promote `xrr_patch_game.script`

Wraps `surge_manager` / `psi_storm_manager` start/stop so emission events reach the typed `EMISSION (0x06)` pipeline via `GameManager:OnEmissionPsy(is_psy, active)`. Without this, a host-triggered surge never reaches clients — they see no blowout, no damage, and desync permanently.

**Files:**

- `xrRazom/gamedata/scripts/_stash/xrr_patch_game.script` → `xrRazom/gamedata/scripts/xrr_patch_game.script`.
- `xrr_callbacks.script:130` — uncomment `xrr_patch_game.apply()`.

**Cleanup:**

- Strip MP-dead branches.
- `remote_sync_rank` uses `RPC("xrr_patch_game", "remote_sync_rank", ...)` — small payload, flag for typed replacement in a later pass (add `RANK_SYNC` msg).
- `RPC("ui_sleep_dialog", "sleep_test", ...)` stays — infrequent, fine for RPC.

---

### Phase 5.5 — Promote `xrr_patch_pda.script`

PDA NPC contact/faction tab sync. Distinct from already-live `xrr_pda_sync.script` (which owns map spots). Review the 16 KB body for RPC holdouts and typed-message opportunities; strip MP-dead branches.

**Files:**

- `xrRazom/gamedata/scripts/_stash/xrr_patch_pda.script` → `xrRazom/gamedata/scripts/xrr_patch_pda.script`.
- `xrr_callbacks.script` — add `xrr_patch_pda.apply()`.

---

### Phase 5.6 — Migrate live-code legacy `RPC()` → typed messages

Eliminates remaining string-eval in the hot join path. Ordered by payload criticality.

| Holdout in live code | Location | New typed msg | Notes |
|---|---|---|---|
| `dialogs.remote_sync_ongoing_tasks` | `xrr_net_server.script:78` | `ONGOING_TASK_SYNC (0x17)` | Host→joining peer, one-shot. Payload: bulk list of `axr_task_manager.ongoing_tasks` entries (id, stage, timer, give_to). |
| `game_difficulties.sync_array_diffs` | `xrr_net_server.script:105` | `ECONOMY_SYNC (0x18)` | Payload: two floats (`diff_game`, `diff_eco`). Trivial. |
| `treasure_manager.sync_all_stashes` | `xrr_net_server.script:116` | `STASH_BULK (0x19)` | Reuse Begin/Add/Flush pattern. Payload per entry: server_id, contents hash/metadata, map_spot flag. |
| `item_backpack.sync_all_stashes` | `xrr_net_server.script:117` | same `STASH_BULK (0x19)` | Unify under one msg if payload allows; else separate (`BACKPACK_BULK`). |
| `JOIN_MAP_SPOTS (0x11)` writer | `xrr_pda_sync.script` via RPC wrapper | Typed writer in C++ | Reader at `xrr_net_rpc.cpp:319` already exists — complete the writer side so the pair is symmetric. |
| `CHAT (0x08)` writer | Missing entirely (reader at L174) | Typed writer in C++ | Bind to `GameManager:OnIChatMSG()` (or new typed method) to replace current no-op. |

**Deferred until later phase** (event-driven, not join-critical): `xrr_patch_items` internal RPCs (workshop craft, mine plant, stash create) — lower blast radius, safe to keep string-eval for now.

---

### Phase 5.7 — Stability & reconnect prep (Sprint D foothold)

- `INVALID_ID (65535)` guard sweep per [weak_points.md](weak_points.md) critical item — audit every `GetLocalIDByServerID` call site in Lua, add early-return on 65535.
- `XrrNetManager::m_game_loaded` reset on client disconnect so a reconnect re-fires pending join (currently sticky on reconnect per [weak_points.md](weak_points.md) reconnect-identity item).
- `has_peer_file(peer_netid)` in `xrr_net_server.script:17` — implement: check for `peer - <netid>.scop` on disk under user saves. Host then sends `LOAD_LEVEL` instead of `SHOW_START` on reconnect (skips faction UI). Peer-file *writing* is Sprint E — out of scope here; this phase only wires the *read* side so Sprint E lands cleanly.

---

## Critical files

**C++ (xrGame/xrRazom/):**

- `xrr_net_rpc.h` — enum additions (0x16, 0x17, 0x18, 0x19).
- `xrr_net_manager.cpp` + `xrr_net_manager_send.cpp` — typed writers.
- `xrr_net_rpc.cpp` `dispatch_typed()` — typed readers.
- `xrr_player_manager.cpp` — Begin/Add/Flush helpers for new bulk types; request-token map for spawn callbacks (replaces `AwaitThing` global).

**Lua (xrRazom/gamedata/scripts/):**

- `xrr_net_client.script` — new `OnJoin*` / `OnEntitySpawnAck` handlers, export to `_G`.
- `xrr_net_server.script` — replace 4 legacy `RPC()` calls, emit `JOIN_ENTITIES_BULK`, implement `has_peer_file`.
- `xrr_callbacks.script:124–145` — enable `apply()` for promoted patches (world / items / game / pda) in the correct order.
- `xrr_patch_world.script`, `xrr_patch_items.script`, `xrr_patch_game.script`, `xrr_patch_pda.script` — promoted from `_stash` with MP-dead-branch stripping and `alife_create_awaite` replacement.

## Pitfalls & invariants

- **No new string-eval RPC calls.** `RPC("module", "fn", "string", ...)` is legacy. Typed XrrMsgType only.
- **No DLL→Lua→DLL loops** in xrRazom files. Fix when noticed during patch promotion.
- **Edit `xrRazom/gamedata/scripts/` only**; never `D:\Games\...\gamedata`. Build deploys to both test installs.
- **Strip MP-dead `else` branches** — Anomaly is always single; `IsGameTypeSingle()==true`.
- **luabind u64 rule** — 48-bit IDs fit double; any wider identifier goes through the typed wrapper ([architecture.md](architecture.md)).
- **Timer keys must include peer netid** — `"Sync_X_<netid>"` pattern, not fixed ([weak_points.md](weak_points.md)).
- **Gate heavy sync on `CLIENT_READY`**, never on `OnPlayerConnected` — peer has no scene yet at HELLO. Already done; don't regress.
- **Every new msg requires symmetric writer + reader + enum entry + Lua handler.** Run `netproto-reviewer` after each addition.
- **Every new bulk msg should use Begin/Add/Flush** to keep frame packing consistent with existing `JOIN_TASK_BULK`.

## Verification (end-to-end)

Per phase, run the full host + peer session via Sandboxie (`D:\Games\Anomaly xrRazom` as host, `C:\Sandbox\riabk\New_Box\...\Anomaly xrRazom Peer` as peer). Tail `appdata/logs/xray_*.log` for `[xrRazom]` markers.

- **5.1 (JOIN_ENTITIES_BULK):** Host spawns/loots an inventory box on level, peer joins → verify peer sees box marked looted. Quest item on host level → peer sees item at correct position. No `invalid local id` warnings.
- **5.2 (world):** Peer dies on host level → MP resurrection flow (low-health respawn), not solo `load_last_save`. Campfire animation broadcasts. Door/button state syncs.
- **5.3 (items):** Host places a stash, peer joins → peer sees stash map spot. Craft/repair operations don't desync inventories.
- **5.4 (game):** Host-started surge reaches peer (emission damage fires on peer; blowout VFX play).
- **5.5 (pda):** NPC contact info (trader, mechanic, medic tabs) identical on host and peer.
- **5.6 (RPC → typed):** `git grep "RPC(" xrRazom/gamedata/scripts/xrr_net_server.script` returns empty (all migrated). Join sequence log shows 4 new typed msg IDs in order.
- **5.7 (stability):** Peer disconnects + reconnects within 30 s → rejoins cleanly, no `INVALID_ID` warnings, no duplicate tips. `has_peer_file` returns true only when the `peer - <netid>.scop` exists.

**Review gates:** `netproto-reviewer` after each new XrrMsgType. `stogether-diff` after 5.1 (JOIN_ENTITIES_BULK) and 5.4 (emission) to catch pattern drift from the reference mod. `peer-session-triager` if host/peer logs diverge.
