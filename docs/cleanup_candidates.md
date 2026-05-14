# xrRazom Codebase Cleanup Candidates

Generated: 2026-05-14

---

## 1. XrrNetManager — god class

**Location:** `src/xrGame/xrRazom/net/xrr_net_manager.h` (375 lines, 140 methods, 70+ members)

The public API mixes:
- Session lifecycle (`start_host`, `end_session`, `connect`)
- RPC sends for ~15 different domains (PDA spots, containers, traders, anims, grenades, inventory, tasks...)
- Subsystem accessors (`mirrors()`, `phys_broadcast()`, `online_bulk()`, `peer_db()`)
- Player dummy management (7 thin wrappers around `XrrPlayerDummyRegistry`)
- Pending-join/restore state (10+ getters/setters)
- Map spot sends (10 `send_map_spot_*` methods)

**Suggested decomposition:** Stop routing every RPC send through XrrNetManager — PDA spot sends, container sends, trader sends, and grenade sends could each live on their respective sync objects (they already have the writer logic, they just need `XrrSendChannel&` passed in).

---

## 2. xrr_pda_sync.cpp — 1246 lines, 58 functions, one file

**Location:** `src/xrGame/xrRazom/sync/xrr_pda_sync.cpp`

Four distinct spot families (sterrain, role markers, faction warfare, stash) each with their own state, host dedup tables, recv/apply/emit methods — all in a single anonymous namespace. Effectively 4 modules crammed into one file.

**Suggested split:**
- `xrr_pda_sterrain.cpp` — sterrain spots
- `xrr_pda_role.cpp` — role markers (trader/mechanic/medic)
- `xrr_pda_faction.cpp` — faction warfare spots
- `xrr_pda_stash.cpp` — stash/deployable spots
- `xrr_pda_sync.cpp` — shared state (`s_session_active`, `update()`, classification helpers)

---

## 3. Long methods (60–236 lines)

| File | Method (approx) | Lines | Status |
|------|-----------------|-------|--------|
| `xrr_mirror_apply.cpp` | apply_monster_flags | 238→18 | **Done** — split into `apply_monster_visibility`, `apply_monster_jump`, `apply_monster_ability`, `apply_monster_locomotion` |
| `xrr_player_sync.cpp` | player sync tick writer | 206→145 | **Done** — extracted `compute_shot_delta`, `compute_player_delta_mask` |
| `xrr_player_sync.cpp` | equipped poll | 159→143 | **Done** — extracted `read_active_detector_section` (also deduped with `send_equipped`) |
| `xrr_container_sync.cpp:398` | container send/recv | 184 | |
| `xrr_container_sync.cpp:589` | container apply | 170 | |
| `xrr_physics_sync.cpp:305` | on_host_tick | 175 | |
| `xrr_net_manager.cpp:259` | update() | 165 | |
| `xrr_net_manager.cpp:607` | end_session() | 129 | |
| `xrr_trade_sync.cpp:167` | trader stock handler | 122 | |
| `xrr_ai_broadcast.cpp:676` | on_host_tick | 116 | |

Most remaining are serialize/deserialize or apply-state functions with sequential field reads.

---

## 4. xrr_container_sync.cpp — 735 lines, mixed concerns

**Location:** `src/xrGame/xrRazom/sync/xrr_container_sync.cpp`

Handles inventory boxes, corpses, and item properties with separate write/read/apply paths for each. The item-property deferred queue could be its own small file.

---

## 5. XrrNetManager::update() — orchestrator bloat (165 lines)

**Location:** `src/xrGame/xrRazom/net/xrr_net_manager.cpp:259`

Giant tick dispatcher: drains disconnects, pulls GNS messages, gates on `m_game_loaded`, runs 15+ subsystem ticks. Any new subsystem means touching this one method. Could extract the message-pull and disconnect-drain blocks into private helpers.

---

## Priority

1. **Split `xrr_pda_sync.cpp`** into 4 family-specific files — self-contained, families don't share mutable state, single largest file.
2. **Peel 10 `send_map_spot_*` methods off XrrNetManager** into `XrrPdaSync` directly — shrinks the god class.
3. **Extract helpers from the 200+ line methods** — `apply_npc_state`, player sync tick writer/reader.

---

## File size reference (top 15 C++)

| Lines | File |
|-------|------|
| 1246 | `sync/xrr_pda_sync.cpp` |
| 788 | `player/xrr_player_sync.cpp` |
| 735 | `sync/xrr_container_sync.cpp` |
| 728 | `sync/xrr_physics_sync.cpp` |
| 720 | `net/xrr_net_manager.cpp` |
| 736 | `net/xrr_net_manager_send.cpp` |
| 694 | `sync/xrr_trade_sync.cpp` |
| 686 | `ai/xrr_ai_broadcast.cpp` |
| 674 | `mirror/xrr_mirror_apply.cpp` |
| 569 | `sync/xrr_join_sync.cpp` |
| 542 | `net/xrr_net_rpc.cpp` |
| 537 | `sync/xrr_world_items.cpp` |
| 532 | `net/xrr_rpc_join.cpp` |
| 505 | `net/xrr_rpc_monster_ability.cpp` |
| 484 | `net/xrr_rpc_player_sync.cpp` |

## File size reference (Lua scripts)

| Lines | File |
|-------|------|
| 612 | `xrr_net_client.script` |
| 381 | `ui_main_menu.script` |
| 375 | `xrr_patch_client.script` |
| 356 | `xrr_core.script` |
| 338 | `xrr_patch_anomalies.script` |
| 256 | `xrr_net_server.script` |
| 222 | `xrr_callbacks.script` |
