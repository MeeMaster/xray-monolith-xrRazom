# Guard audit: `src/xrGame/xrRazom/sync/`

Scope: all 129 `.cpp`/`.h` files in `sync/` (31,431 lines; `cat sync/*.cpp sync/*.h | wc -l`). Read-only. Nothing in the repo was edited or built.

**How the numbers were made.** The `grep` counts are literal. Everything per function comes from an analyser kept outside the repository (below, "the analyser folder"); its outputs are in `tools/xrr_audit/guards/`:
- `parse.py` splits every `.cpp`/`.h` under `src/xrGame/xrRazom/` into function bodies, with namespace and class qualification. It finds 2,804 functions, 1,348 of them in `sync/`.
- `analyze.py` finds the guard sites, a name-resolved call graph over all of xrRazom, the engine call sites (every file under `src/` outside xrRazom) and the luabind registrations. It also runs a must-hold fact propagation: the facts every caller has established at each call site, iterated to a fixed point.
- `report.py <mode>` prints each table.

The commands below run from that folder (`python -I -X utf8 report.py <mode>`). All numbers come from one final run of `analyze.py`. Per-function verdicts are the analyser's. The functions I read in the source by hand are listed in §2b; the ground facts G1–G10 were all read in the source.

## Ground facts the redundancy proofs rest on

| # | Fact | Where |
|---|---|---|
| G1 | `is_session_active()` is `m_is_host \|\| m_link.is_peer_connected()`. So `is_host()` true implies `is_session_active()` true, by definition. | `net/xrr_net_manager.h`, `XrrNetManager::is_session_active` |
| G2 | `has_active_peers()` is `is_peer_connected() \|\| !m_players.peers().empty()`. | same header |
| G3 | The manager is created lazily by `XrrNetManager::instance()`. Callers are `M()` in `net/xrr_net_script.cpp` (every `XrrNet()` Lua call; `xrr_core.script` calls it at load), `xrr_players_nearest_dist_sq` (`player/xrr_player_manager.cpp`) and the Steam join callback (`net/xrr_steam.cpp`). It is destroyed only by `xrr_net_global_shutdown` (`net/xrr_net_init.cpp`). Once created, `get()` is non-null for the rest of the process. Before that it is null. | `net/xrr_net_manager.cpp` `instance` / `destroy` |
| G4 | `xrr_tick` calls `mgr->update()` whenever the manager exists, with no session test. `update()` therefore runs in a solo game, with `m_is_host == false`. | `mirror/xrr_mirror_registry.cpp` `xrr_tick`; `net/xrr_net_manager.cpp` `XrrNetManager::update` |
| G5 | `run_frame_polls` runs only inside `if (game_live)`, where `game_live = m_game_loaded && g_pGameLevel`. Most of its callees are called with no role or session test. The exceptions are `if (m_is_host)` around `xrr_creation_rows_host_tick` and `squadrows::host_flush`, and `if (is_host()) … else …` around the item-facts ticks. | `XrrNetManager::update`, `XrrNetManager::run_frame_polls` |
| G6 | `run_host_broadcasts` / `flush_host_npc_edges` return unless `m_is_host && game_live && !peers().empty()`. `run_peer_physics` returns unless `!m_is_host && game_live && is_peer_connected()`. | `net/xrr_net_manager.cpp` |
| G7 | `dispatch_typed` (static in `net/xrr_net_rpc.cpp`) is reached only through `XrrRpcDispatcher::dispatch_one`. Its callers are `XrrNetManager::set_game_loaded`, `replay_deferred_client_ready`, `replay_deferred_load_level`, `dispatch_pending` and `dispatch_pending_join`, and the last two are themselves called only from `XrrNetManager::update` / `pump_join_flow`. Every handler therefore runs inside a manager method, so `get()` is non-null. `dispatch_typed` applies **no role or session filter** per message (only the actor-state hold, the boot holds and the CLIENT_READY defer). | `net/xrr_net_rpc.cpp` `dispatch_typed`, `XrrRpcDispatcher::dispatch_pending(_join)`; `net/xrr_net_manager.cpp` |
| G8 | Join-flow types (`jf=1` in `net/xrr_msg_table.h`): 13 of 173 rows. They are SHOW_START, LOAD_LEVEL, WORLD_CREATE, SESSION_RESET, MCM_AUTHORITY, JOIN_ACTOR_PSTOR, JOIN_TASK_BULK, JOIN_INFO_PORTIONS, WORLD_ROWS, JOIN_PRE_COMPLETE, PEER_PSTOR, ALIFE_TELEPORT and INFO_PORTION_DISABLE. `dispatch_pending_join` dispatches only these, ahead of the `game_live` test. Every `jf=0` message is dispatched from `dispatch_pending` (inside `if (game_live)`) or from the two replays (inside the first `if (game_live)`). The `set_game_loaded` replay carries only `is_actor_state_msg` types, all of which are `jf=1`. | `grep -c "^XRR_MSG(" net/xrr_msg_table.h` = 173; `grep -n -E "^XRR_MSG\(\s*[A-Z_]+,\s*1"` = 13 |
| G9 | `g_pGameLevel` is deleted in five places (`grep -rn -E "DEL_INSTANCE\s*\(\s*g_pGameLevel\|xr_delete\s*\(\s*g_pGameLevel"` under `src/`).<br>1. `CApplication::OnEvent`, `eDisconnect` branch (`xrEngine/x_ray.cpp`). Every signaller of `KERNEL:disconnect` uses `Engine.Event.Defer` (`grep -rn "KERNEL:disconnect"`: 8 sites, all `Defer`).<br>2–5. Four connect-failure branches of `CLevel::net_start6` (`xrGame/Level_start.cpp`). `net_start6` is only a `g_loading_events` entry (`Level_start.cpp`, `push_back(LOADING_EVENT(this, &CLevel::net_start6))`) and is called from nowhere else under `src/`.<br>Neither path is reachable from `XrrNetManager::update` or a dispatch, so a non-null test earlier on the same `update()` call chain still holds. Caveat: `pump_join_flow` runs on the loading pump. It dispatches only `jf=1` types, so it does not touch the G8 claims, which are about `jf=0` handlers. `m_game_loaded` **can** flip mid-batch (code_architecture.md, `update()`). | `xrEngine/x_ray.cpp`, `xrGame/Level_start.cpp` |
| G10 | 132 engine call sites (outside xrRazom) call one of the 91 guarded `sync/` functions that the engine calls directly. Only 4 of them have an `xrr_*` role/session/world predicate in the 3 lines before the call: `Actor.cpp:2123`, `GameObject.cpp:1110`, `sound_player.cpp:161`, `sound_player.cpp:270`. | `engsites.py` in the analyser folder |

---

## 1. Guard counts

### 1a. Literal `grep` counts (whole `sync/`)

Command shape: `cd src/xrGame/xrRazom/sync && grep -E -o '<pattern>' *.cpp *.h | wc -l`. Rows marked P use `grep -P`.

| Pattern | Count |
|---|---|
| `XrrNetManager::get\(\)` (all uses) | 249 |
| `XrrNetManager\s*\*\s*mgr\s*=\s*XrrNetManager::get\(\)` | 220 |
| `auto\s*\*\s*mgr\s*=\s*XrrNetManager::get\(\)` | 19 |
| `auto\s+mgr\s*=\s*XrrNetManager::get\(\)` | 0 |
| other local names: `XrrNetManager* nm = …` (`xrr_alife_send.cpp` ×3), `XrrNetManager* net = …` (`xrr_container_intent.cpp` ×2) | 5 |
| bare reassignment `mgr = XrrNetManager::get();` (`xrr_relation_sync.cpp` `rel_dbg_active`) | 1 |
| inline `XrrNetManager::get()->` (`xrr_container_intent.cpp:132` `xrr_note_client_alife_create`, `xrr_squad_sync.cpp:385`) | 2 |
| inline `!XrrNetManager::get()` (`xrr_news_i18n.cpp:339`) | 1 |
| as an argument (`xrr_alife_send.cpp:600`) | 1 |
| `if (XrrNetManager*/auto* x = XrrNetManager::get())` (P) | 5 |
| `\(XrrNetManager\s*\*\s*mgr` + `,\s*XrrNetManager\s*\*\s*mgr` (parameter spellings, declarations + definitions) | 193 + 12 |
| `XrrNetManager\s*\*\s*(const\s+)?mgr\s*[,)]` (P, parameters) | 200 |
| `host_session\(` (3 definitions + 22 calls) | 25 |
| `!\s*mgr\b(?!\s*(->\|\.))` (P, true null tests on `mgr`) | 234 |
| `!\s*(nm\|net)\b(?!\s*(->\|\.))` (P) | 5 |
| `\bmgr\s*&&` / `if\s*\(\s*mgr\s*\)` / `\bmgr\s*\?` | 22 / 2 / 3 |
| `is_host\(\)` (all) | 268 |
| `!\s*(mgr\|nm\|net)->is_host\(\)` (P) | 122 |
| `(?<![!\w])(mgr\|nm\|net)->is_host\(\)` (P, positive) | 142 |
| `xrr_is_host\(\)` / `xrr_is_peer_session\(\)` | 4 / 12 |
| `is_session_active\(\)` / `!…->is_session_active\(\)` (P) | 103 / 92 |
| `xrr_session_active\(\)` | 3 |
| `has_active_peers\(\)` / `!…->has_active_peers\(\)` (P) / `xrr_has_active_peers\(\)` | 35 / 33 / 1 |
| `g_pGameLevel` / `!\s*g_pGameLevel\b` (P) | 160 / 120 |
| `ai\(\)\.get_alife\(\)` / `!\s*ai\(\)\.get_alife\(\)` (P) / `!\s*alife\b` (P) | 101 / 19 / 38 |
| `is_game_loaded\(\)` / `is_join_complete\(\)` / `world_sync_ready\(\)` / `xrr_peer_world\(\)` | 2 / 3 / 0 / 1 |

The `get()` spellings add up: 220 + 19 + 5 + 1 + 2 + 1 + 1 = 249.

### 1b. Guard sites by the analyser

A guard site here is an `if (…)` whose condition holds one of the listed terms, or a `return` expression combining them with `&&`/`||`/`?`. `analyze.py` resolves which local names hold the manager (`mgr`, `nm`, `net`, parameters, `if (auto* x = get())`) and which hold `ai().get_alife()`, so a test on a non-manager pointer is not counted. Command: `report.py summary`.

| Measure | Value |
|---|---|
| Functions in `sync/` | 1,348 |
| Functions with ≥1 guard | **409** |
| Guard sites | **568**: 455 early-exit `if`, 102 wrapping `if`, 11 `return`-expressions |
| Sites by term (a site can hold several) | ROLE 268, NULL (manager) 262, WORLD 211, SESSION 140, HELPER (`host_session()`) 8 |
| Depth-0 early-exit term-checks (the function's preamble requirements; the unit used in §3) | 733 |

Guard sites per file, top 15 (`report.py summary`): `xrr_alife_send.cpp` 27, `xrr_item_facts_host.cpp` 26, `xrr_possession.cpp` 25, `xrr_vehicle_sync.cpp` 25, `xrr_container_intent.cpp` 22, `xrr_wounded.cpp` 20, `xrr_npc_lock.cpp` 19, `xrr_pda_sync.cpp` 18, `xrr_relation_sync.cpp` 18, then `xrr_disguise_sync.cpp`, `xrr_entity_release.cpp`, `xrr_squad_sync.cpp` and `xrr_world_objects.cpp` at 17 each, and `xrr_peer_report.cpp` / `xrr_physics_sync.cpp` at 16.

Convention fact: 138 `sync/` definitions take an `XrrNetManager*` parameter. Only 12 of them null-test it, and for all 12 every caller has already established non-null (`report.py param`). Inside `sync/`, a passed-in manager is trusted. Only one obtained with `get()` is tested.

---

## 2. Entry context

Context is the set of roots reached by walking callers upward, stopping at a root:
- **(a) dispatch**: `dispatch_typed`.
- **(b) tick**: `XrrNetManager::update` / `tick` / `pump_join_flow`.
- **(c) bridge**: called from an engine file and declared in `core/xrr_engine_bridge.h`.
- **(d) Lua**: the function holding the luabind `module(L)[…]`, or an address taken inside it.
- **(e) internal**: called only from other xrRazom code. Reported both as "direct" below and folded into its roots.
- **(f) mixed**: more than one root.

The analyser marks an address taken (`&fn` in a call or a file-scope table) as "callback". `callback+lua` almost always means a `lua_*` wrapper in `net/xrr_net_script.cpp` registered through `def("…", &lua_x)`.

**All 409 guarded functions** (`report.py summary`):

| Context | Functions |
|---|---|
| (c) bridge only | 112 |
| (a) dispatch only | 103 |
| (b) tick only | 38 |
| (d) Lua only (`callback+lua`) | 26 |
| (f) mixed, 2+ of dispatch/tick/bridge/lua | 127 |
| engine-called but not in the bridge header | 2 |
| orphan (no caller found) | 1 (`send_item_spawn_to_owner`, called through a lambda in `apply_pending_creation`) |

By **direct** caller (`report.py direct`): 91 are called from engine files, all 91 declared in `xrr_engine_bridge.h`; 55 directly from `dispatch_typed` / `xrr_dispatch_*_msg`; 41 directly from an `XrrNetManager::` method; 3 are luabind targets themselves; 221 are internal helpers.

### 2a. Exhaustive table for the 13 files with the most guard sites

The 9 files above 17 sites, plus the four tied at 17. Command: `report.py table <files>`.

Column key:
- "Caller-proven" is the must-hold fact set at entry over every caller.
- "Own checks" lists only the facts of the function's depth-0 early-exit guards. A guard nested in a block, or a compound disjunct, shows as "-".
- Fact names: `mgr` = manager non-null; `host` = `is_host()`; `peer` = `!is_host()`, which is also true in a solo game (G4), so `peer` alone does not mean "connected peer"; `session`; `peers` = `has_active_peers`/peers non-empty; `level` = `g_pGameLevel`; `alife` = `ai().get_alife()`.
- "Redundant (caller)" = own checks ∩ caller-proven.
- "Redundant (definitional)" = a `session` test in the same condition as a positive `is_host` test (G1).
- `*` marks an ambiguous name resolution.

#### `sync/xrr_alife_send.cpp`

| Function (line) | Guard terms | Direct callers | Context | Caller-proven | Own checks | Redundant (caller) | Redundant (definitional) |
|---|---|---|---|---|---|---|---|
| `send_entity_offline` (74) | SESSION | xrr_on_alife_npc_offline | bridge | host,level,mgr,session | - | - | - |
| `send_peer_npc_killed` (128) | ROLE | xrr_on_crow_die, xrr_on_entity_die | bridge | mgr,peer,session | peer | peer | - |
| `xrr_alife_send_artifact_paths` (137) | ROLE,SESSION | lua_world_send_artifact_paths | Lua | - | host | - | - |
| `xrr_send_npc_script_anim` (175) | NULL,ROLE,SESSION,WORLD | engine: script_game_object2.cpp, stalker_animation_script.cpp | bridge | - | host,mgr,session | - | session |
| `xrr_send_npc_script_anim_clear` (199) | NULL,ROLE,SESSION | engine: stalker_animation_script.cpp | bridge | - | host,mgr,session | - | session |
| `xrr_on_npc_item_attach` (213) | NULL,ROLE,SESSION,WORLD | engine: script_game_object_inventory_owner.cpp | bridge | - | host,level,mgr,session | - | session |
| `xrr_on_object_net_spawn` (234) | NULL,ROLE,SESSION,WORLD | engine: GameObject.cpp | bridge | - | host,mgr,session | - | - |
| `xrr_on_alife_npc_offline` (373) | NULL,ROLE,SESSION,WORLD | engine: alife_switch_manager.cpp | bridge | - | host,level,mgr,session | - | session |
| `xrr_on_alife_npc_online` (390) | NULL,ROLE,SESSION,WORLD | engine: alife_switch_manager.cpp | bridge | - | host,level,mgr,session | - | session |
| `xrr_broadcast_static_released` (433) | NULL,SESSION | xrr_on_alife_entity_release | bridge | host,level,mgr,session | mgr,peers | mgr | - |
| `xrr_peer_build_begin` (458) | ROLE,WORLD | engine: alife_surge_manager.cpp | bridge | - | alife | - | - |
| `xrr_handle_static_released` (510) | WORLD | dispatch_typed | dispatch | mgr | alife | - | - |
| `xrr_on_alife_entity_release` (548) | NULL,ROLE,SESSION,WORLD | engine: alife_simulator_base.cpp | bridge | - | host,level,mgr,session | - | session |
| `xrr_on_entity_die` (593) | NULL,ROLE,SESSION | engine: entity_alive.cpp | bridge | - | mgr,peer,session | - | - |
| `xrr_on_crow_die` (639) | NULL,ROLE,SESSION | engine: ai_crow.cpp | bridge | - | mgr,session | - | - |

#### `sync/xrr_item_facts_host.cpp`

| Function (line) | Guard terms | Direct callers | Context | Caller-proven | Own checks | Redundant (caller) | Redundant (definitional) |
|---|---|---|---|---|---|---|---|
| `host_session` (32) | NULL,ROLE,SESSION,WORLD | 18 functions in this file | mixed | - | host,level,mgr,session | - | session |
| `xrr_arm_quest_consume_window` (102) | HELPER | lua_alife_arm_quest_consume, xrr_consume_party_section | Lua | - | host,mgr,session (+level) | - | session |
| `avatar_owner_conn` (157) | NULL | apply_pending_creation, broadcast_item_move, xrr_restate_item_to_sender | mixed(bridge+dispatch) | - | mgr | - | - |
| `xrr_item_is_fixed` (170) | WORLD | item_placement, xrr_creation_row_flags, xrr_write_inv_fields, xrr_write_item_spawn | mixed | - | level | - | - |
| `broadcast_item_spawn_to` (249) | NULL | apply_pending_creation, broadcast_item_spawn | mixed(bridge+tick) | - | mgr | - | - |
| `send_item_spawn_to_owner` (269) | NULL | apply_pending_creation (lambda) | orphan | - | mgr | - | - |
| `xrr_send_unrowed_children_to` (282) | NULL,WORLD | xrr_proxy_emit_join_sync_to | dispatch | host,level,mgr,session | alife,mgr | mgr | - |
| `item_placement` (305) | WORLD | broadcast_item_move, xrr_restate_item_to_sender | mixed(bridge+dispatch) | mgr | - | - | - |
| `broadcast_item_move` (332) | NULL | xrr_on_container_item_arrived, xrr_on_world_item_taken | bridge | mgr | mgr | mgr | - |
| `broadcast_item_remove` (361) | NULL | state_held_item_removal, xrr_on_world_item_destroy | mixed | mgr | mgr | mgr | - |
| `xrr_restate_item_to_sender` (377) | NULL | 8 container/trade/drop handlers | dispatch | host,mgr,session | mgr | mgr | - |
| `item_state_target` (408) | HELPER | xrr_broadcast_item_state, xrr_forward_item_state | mixed | - | host,mgr,session (+level) | - | session |
| `xrr_on_item_shell_frozen` (468) | HELPER | engine: physics_shell_scripted.cpp | bridge | - | host,mgr,session (+level) | - | session |
| `xrr_on_world_item_reject` (500) | HELPER,WORLD | engine: xrServer_process_event_reject.cpp | bridge | - | alife,host,mgr,session | - | session |
| `xrr_on_world_item_online` (524) | HELPER,WORLD | xrr_on_object_net_spawn | bridge | host,mgr,session | alife,host,mgr,session | host,mgr,session | - |
| `xrr_on_world_item_taken` (540) | NULL | engine: xrServer_process_event_ownership.cpp | bridge | - | mgr | - | - |
| `xrr_on_world_item_offline` (564) | NULL,WORLD | engine: alife_switch_manager.cpp | bridge | - | alife,mgr | - | - |
| `xrr_on_world_item_destroy` (583) | NULL,WORLD | engine: xrServer_process_event_destroy.cpp | bridge | - | alife,mgr | - | - |
| `xrr_on_item_created_in_parent` (612) | HELPER | engine: alife_simulator_base.cpp, xrServer_process_spawn.cpp | bridge | - | host,mgr,session (+level) | - | session |
| `xrr_on_host_alife_item_release` (643) | HELPER | xrr_on_alife_actor_item_release | mixed | host,mgr,session | host,mgr,session (+level) | host,mgr,session | - |
| `xrr_on_container_item_arrived` (656) | HELPER | xrr_on_box_item_added, xrr_on_npc_item_added | bridge | host,mgr,session | host,mgr,session (+level) | host,mgr,session | - |
| `xrr_on_weapon_magazine_unloaded` (747) | NULL,ROLE,SESSION | xrr_host_container_unload; engine: script_game_object_inventory_owner.cpp | mixed(bridge+dispatch) | - | host,mgr,session | - | session |

(+level): this file's `host_session()` also tests `g_pGameLevel`. That term is not caller-proven on any of these paths.

#### `sync/xrr_possession.cpp`

| Function (line) | Guard terms | Direct callers | Context | Caller-proven | Own checks | Redundant (caller) | Redundant (definitional) |
|---|---|---|---|---|---|---|---|
| `xrr_transfer_item` (74) | NULL,ROLE,SESSION,WORLD | handle_peer_give_item, xrr_apply_container_put, xrr_gather_party_section, xrr_handle_player_item_drop +4 | mixed(dispatch+lua) | host,session | host,level,mgr,session | host,session | - |
| `xrr_move_item` (310) | NULL,ROLE,SESSION,WORLD | apply_item_move, link_existing_copy, spawn_item_into_parent | mixed | mgr | level,mgr,peer,session | mgr | - |
| `xrr_promote_leased_id` (638) | NULL,ROLE,SESSION,WORLD | xrr_apply_container_put, xrr_handle_player_item_drop, xrr_host_process_sell, xrr_promote_peer_item_into_avatar | dispatch | host,mgr,session | host,level,mgr,session | host,mgr,session | - |
| `avatar_held_item` (783) | WORLD | collect_party_candidates, drain_avatar_drops, xrr_avatar_holds_item, xrr_destroy_avatar_item +1 | mixed | mgr | level | - | - |
| `xrr_serve_peer_gear_ids` (907) | NULL,ROLE,WORLD | xrr_level_send_world_create | mixed | - | host,level,mgr | - | - |
| `xrr_reserve_recorded_gear_ids` (968) | NULL,ROLE,WORLD | handle_client_ready | dispatch | mgr | host,level,mgr | mgr | - |
| `xrr_materialize_avatar_inventory` (985) | NULL,ROLE,WORLD | xrr_tick_possession | tick | level,mgr | host,level,mgr | level,mgr | - |
| `xrr_drop_all_gear_reservations` (1105) | NULL,WORLD | XrrNetManager::reset_session_modules | mixed | mgr | level,mgr | mgr | - |
| `xrr_forget_gear_reservations` (1117) | NULL | xrr_on_alife_ids_restored | bridge | mgr | mgr | mgr | - |
| `xrr_reserve_gear_ids_after_load` (1139) | NULL,WORLD | xrr_on_alife_ids_restored | bridge | mgr | level,mgr | mgr | - |
| `xrr_reserve_gear_ids_at_disconnect` (1178) | NULL,ROLE,WORLD | XrrNetManager::drain_pending_disconnects | tick | mgr | host,level,mgr | mgr | - |
| `xrr_promote_peer_item_into_avatar` (1205) | NULL,ROLE,WORLD | xrr_handle_inv_item_op, xrr_promote_reported_lease_bolts | dispatch | host,mgr,session | alife,host,level,mgr | host,mgr | - |
| `xrr_forget_avatar_item_by_avatar` (1406) | NULL,ROLE | state_held_item_removal | mixed | mgr | host,mgr | mgr | - |
| `xrr_gather_party_section` (1480) | NULL,ROLE,WORLD | lua_alife_gather_party_items | Lua | - | host,level,mgr | - | - |
| `xrr_consume_party_section` (1510) | NULL,ROLE,WORLD | lua_alife_consume_party_items | Lua | - | host,level,mgr | - | - |
| `xrr_apply_item_state` (1723) | WORLD | xrr_handle_container_intent, xrr_handle_item_state | dispatch | mgr | level | - (G8: yes) | - |
| `xrr_note_avatar_item_reject` (1764) | NULL,ROLE,SESSION | engine: xrServer_process_event_reject.cpp | bridge | - | host,mgr,session | - | session |
| `xrr_tick_possession` (1781) | NULL,WORLD | XrrNetManager::run_frame_polls | tick | level,mgr | - | - | - |

#### `sync/xrr_vehicle_sync.cpp`

| Function (line) | Guard terms | Direct callers | Context | Caller-proven | Own checks | Redundant (caller) | Redundant (definitional) |
|---|---|---|---|---|---|---|---|
| `release` (451) | ROLE | host_take_over, motion_tick, xrr_on_vehicle_attached, xrr_release_entity* +1 | mixed | - | - | - | - |
| `send_state` (661) | ROLE | stream, xrr_on_vehicle_detached | mixed(bridge+tick) | level,mgr,session | - | - | - |
| `xrr_handle_vehicle_state` (758) | NULL,ROLE,WORLD | dispatch_typed | dispatch | mgr | level,mgr,peer | mgr (+level by G8) | - |
| `xrr_handle_vehicle_damage` (844) | NULL,ROLE,WORLD | dispatch_typed | dispatch | mgr | level,mgr,peer | mgr (+level by G8) | - |
| `motion_tick` (874) | SESSION | xrr_vehicle_tick | tick | level,mgr,session | - | - | - |
| `xrr_vehicle_on_car_spawned` (957) | NULL,ROLE,SESSION | engine: Car.cpp | bridge | - | mgr,session | - | - |
| `xrr_on_vehicle_attached` (990) | NULL,ROLE,SESSION,WORLD | engine: Actor.cpp | bridge | - | level,mgr,session | - | - |
| `xrr_on_vehicle_detached` (1023) | NULL,ROLE,SESSION,WORLD | engine: Actor.cpp | bridge | - | level,mgr,session | - | - |
| `xrr_saved_vehicle_seat` (1079) | NULL,SESSION | engine: Actor.cpp | bridge | - | mgr | - | - |
| `xrr_vehicle_on_car_damage` (1098) | NULL,ROLE | engine: Car.cpp, CarDoors.cpp, CarWheels.cpp | bridge | - | host,mgr | - | - |
| `xrr_vehicle_seat_send` (1143) | ROLE | host_on_seat, refuse_seat, send_join_seat, xrr_on_vehicle_attached +1 | mixed(bridge+dispatch) | level,mgr,session | - | - | - |
| `xrr_handle_vehicle_seat` (1258) | NULL,ROLE,WORLD | dispatch_typed | dispatch | mgr | level,mgr | mgr (+level by G8) | - |
| `seat_tick` (1270) | ROLE | xrr_vehicle_tick | tick | level,mgr,session | - | - | - |
| `xrr_vehicle_tick` (1289) | NULL,SESSION,WORLD | XrrNetManager::update | tick | level,mgr | level,mgr,session | level,mgr | - |
| `xrr_vehicle_send_join` (1330) | NULL,ROLE,WORLD | XrrPlayerManager::sync_join_all | dispatch | mgr | host,level,mgr | mgr (+level by G8) | - |
| `xrr_vehicle_on_peer_departed` (1341) | NULL,WORLD | XrrNetManager::drain_pending_disconnects | tick | mgr | level,mgr | mgr | - |
| `xrr_vehicle_held_by` (1350) | WORLD | XrrNetManager::on_host_level_change | bridge | host,mgr,peers,session | level | - | - |

#### `sync/xrr_container_intent.cpp`

| Function (line) | Guard terms | Direct callers | Context | Caller-proven | Own checks | Redundant (caller) | Redundant (definitional) |
|---|---|---|---|---|---|---|---|
| `xrr_suppress_if_container` (33) | NULL,SESSION | xrr_move_item; engine: script_game_object_inventory_owner.cpp, UIActorMenuDeadBodySearch.cpp | mixed | - | mgr,session | - | - |
| `xrr_notify_container_move` (89) | NULL,ROLE,SESSION | engine: same two | bridge | - | mgr,peer,session | - | - |
| `xrr_note_client_alife_create` (130) | NULL,ROLE | engine: alife_simulator_script.cpp | bridge | - | - | - | - |
| `xrr_tick_window_creates` (146) | NULL,ROLE,SESSION,WORLD | XrrNetManager::run_frame_polls | tick | level,mgr | level,mgr,peer,session | level,mgr | - |
| `xrr_tick_intent_takes` (211) | NULL,ROLE,SESSION | XrrNetManager::run_frame_polls | tick | level,mgr | mgr,peer,session | mgr | - |
| `xrr_route_transfer_item` (239) | NULL,ROLE,SESSION,WORLD | engine: script_game_object_inventory_owner.cpp | bridge | - | level,mgr,peer,session | - | - |
| `xrr_route_ground_pickup` (292) | NULL,ROLE,SESSION,WORLD | engine: game_cl_base.cpp | bridge | - | level,mgr,peer,session | - | - |
| `xrr_apply_container_take` (365) | NULL,ROLE | xrr_handle_container_intent | dispatch | host,mgr,session | host,mgr | host,mgr | - |
| `xrr_apply_container_put` (421) | NULL,ROLE | xrr_handle_container_intent | dispatch | host,mgr,session | host,mgr | host,mgr | - |
| `xrr_send_container_detach_addon` (496) | NULL,ROLE,SESSION | lua_world_send_container_detach, xrr_route_container_addon_detach | mixed(bridge+lua) | - | mgr,peer,session | - | - |
| `xrr_send_container_mutate` (533) | NULL,ROLE,SESSION | xrr_on_item_condition_set, xrr_on_remaining_uses_changed, xrr_tick_pending_parts_resync | mixed(bridge+tick) | mgr,peer,session | mgr,peer,session | mgr,peer,session | - |
| `xrr_send_container_unload` (605) | NULL,ROLE,SESSION | lua_world_send_container_unload, xrr_route_weapon_unload | mixed(bridge+lua) | - | mgr,peer,session | - | - |
| `send_ground_unload` (641) | NULL | xrr_route_weapon_unload | bridge | mgr,peer,session | mgr | mgr | - |
| `xrr_route_weapon_unload` (658) | NULL,ROLE,SESSION | engine: script_game_object_inventory_owner.cpp | bridge | - | - | - | - |
| `xrr_send_container_disassemble` (786) | NULL,ROLE,SESSION | lua_world_send_container_disassemble | Lua | - | mgr,peer,session | - | - |
| `xrr_on_box_item_added` (867) | NULL,ROLE,SESSION | engine: InventoryBox.cpp | bridge | - | host,mgr,session | - | session |
| `xrr_on_npc_item_added` (880) | NULL,ROLE,SESSION,WORLD | engine: ai_stalker_events.cpp | bridge | - | host,level,mgr,session | - | session |

`xrr_apply_container_take/put` get host from the `xrr_handle_container_intent` guard (`net/xrr_rpc_npc_trade.cpp`, L203).

#### `sync/xrr_wounded.cpp`

| Function (line) | Guard terms | Direct callers | Context | Caller-proven | Own checks | Redundant (caller) | Redundant (definitional) |
|---|---|---|---|---|---|---|---|
| `session_rule` (99) | NULL,ROLE,SESSION | xrr_wounded_rule_medkit, xrr_wounded_rule_rescue | mixed(lua+tick) | - | - | - | - |
| `armed` (116) | NULL,ROLE,SESSION | xrr_wounded_on_condition_update, xrr_wounded_on_external_health (+3 ambiguous) | mixed | - | mgr,peer,session | - | - |
| `my_netid` (125) | NULL,SESSION | enter_wounded, exit_wounded | mixed | - | - | - | - |
| `nick_of` (139) | WORLD | news_remote_enter, news_remote_exit | dispatch | mgr | - | - | - |
| `send_edge` (156) | NULL,SESSION | enter_wounded, exit_wounded | mixed | - | mgr,session | - | - |
| `send_directed` (169) | ROLE | owner_handle_rescue_request, send_rescue_request | mixed(dispatch+tick) | mgr | - | - | - |
| `pick_rescue_target` (337) | NULL,SESSION,WORLD | xrr_wounded_frame, xrr_wounded_rescue_key_down | mixed(lua+tick) | mgr,session | level,mgr,session | mgr,session | - |
| `hold_target_in_reach` (360) | WORLD | xrr_wounded_frame | tick | level,mgr,session | level | level | - |
| `xrr_wounded_observe` (523) | NULL | handle_player_state | dispatch | level,mgr | mgr | mgr | - |
| `xrr_wounded_frame` (531) | NULL,SESSION | XrrNetManager::run_frame_polls | tick | level,mgr | mgr,session | mgr | - |
| `xrr_wounded_handle_msg` (604) | NULL,ROLE | dispatch_typed | dispatch | mgr | mgr | mgr | - |
| `xrr_wounded_rescue_key_down` (684) | NULL,SESSION | lua_players_rescue_key_down | Lua | - | mgr,session | - | - |

#### `sync/xrr_npc_lock.cpp`

| Function (line) | Guard terms | Direct callers | Context | Caller-proven | Own checks | Redundant (caller) | Redundant (definitional) |
|---|---|---|---|---|---|---|---|
| `xrr_npc_flags_set` (129) | NULL,ROLE | lua_alife_set_npc_flags | Lua | - | host,mgr | - | - |
| `xrr_npc_is_trader` (156) | NULL,ROLE,SESSION | lua_alife_is_npc_trader | Lua | - | mgr,peer,session | - | - |
| `xrr_npc_talk_allowed` (170) | NULL,ROLE,SESSION | engine: Actor.cpp | bridge | - | mgr,peer,session | - | - |
| `xrr_request_npc_lock` (225) | NULL,ROLE | xrr_talk_peer_request, xrr_trade_acquire_lock | bridge | mgr,session | mgr,peer | mgr | - |
| `xrr_send_npc_unlock` (243) | NULL,ROLE | 7 callers | mixed | - | mgr | - | - |
| `xrr_on_talk_dialog_opened` (257) | NULL,ROLE,SESSION | engine: UITalkWnd.cpp | bridge | - | mgr,peer,session | - | - |
| `xrr_on_talk_dialog_closed` (272) | NULL,ROLE,SESSION | engine: UITalkWnd.cpp | bridge | - | mgr,session | - | - |
| `xrr_talk_peer_request` (299) | NULL,ROLE,SESSION | engine: actor_communication.cpp | bridge | - | mgr,peer,session | - | - |
| `xrr_talk_host_is_locked` (319) | NULL,ROLE,SESSION | engine: actor_communication.cpp | bridge | - | host,mgr,session | - | session |
| `xrr_talk_host_lock` (327) | NULL,ROLE,SESSION | xrr_trade_acquire_lock; engine: actor_communication.cpp | bridge | - | host,mgr,session | - | session |
| `xrr_trade_acquire_lock` (353) | NULL,ROLE,SESSION | engine: UIGameSP.cpp | bridge | - | mgr,session | - | - |
| `release_trade_lock` (391) | NULL,ROLE | xrr_on_trade_ui_closed, xrr_trade_lock_tick | mixed | - | mgr,peer | - | - |
| `holds_trade_lock` (419) | NULL,ROLE,SESSION | xrr_on_trade_ui_closed, xrr_trade_lock_tick | mixed | - | mgr,session | - | - |
| `xrr_trade_lock_tick` (441) | NULL,ROLE | XrrNetManager::run_frame_polls | tick | level,mgr | - | - | - |

#### `sync/xrr_pda_sync.cpp`

| Function (line) | Guard terms | Direct callers | Context | Caller-proven | Own checks | Redundant (caller) | Redundant (definitional) |
|---|---|---|---|---|---|---|---|
| `XrrPdaSync::update` (82) | NULL,ROLE,SESSION | XrrNetManager::update (+2 ambiguous `update` matches) | tick (true caller) | - | mgr,peer,session | - | - |
| `XrrPdaSync::on_lua_spot_added` (94) | NULL,ROLE,SESSION | xrr_on_lua_spot_added | bridge | - | mgr,session | - | - |
| `XrrPdaSync::on_lua_spot_removed` (109) | NULL,ROLE,SESSION | xrr_on_lua_spot_removed | mixed(bridge+dispatch) | - | mgr,session | - | - |
| `XrrPdaSync::on_lua_spot_hint_changed` (129) | NULL,ROLE,SESSION | xrr_on_lua_spot_hint_changed | bridge | - | host,mgr,peers | - | - |
| `XrrPdaSync::recv_delta_spot_hint` (143) | NULL,ROLE,WORLD | handle_map_spot_delta | dispatch | mgr | level,mgr,peer | mgr (+level by G8) | - |
| `XrrPdaSync::on_entity_died` (160) | NULL,ROLE,SESSION | xrr_on_entity_die | bridge | mgr,session | mgr,peer,session | mgr,session | - |
| `XrrPdaSync::send_sterrain_add` (183) | NULL,ROLE,SESSION | detail::sterrain_host_added | bridge | host,mgr,session | host,mgr,peers | host,mgr | - |
| `XrrPdaSync::send_sterrain_remove` (197) | NULL,ROLE,SESSION | detail::sterrain_host_removed | mixed(bridge+dispatch) | host,mgr,session | host,mgr,peers | host,mgr | - |
| `XrrPdaSync::send_role_add` (209) | NULL,ROLE,SESSION | detail::role_host_added | bridge | host,mgr,session | host,mgr,peers | host,mgr | - |
| `XrrPdaSync::send_role_remove` (221) | NULL,ROLE,SESSION | detail::role_host_removed | mixed(bridge+dispatch) | host,mgr,session | host,mgr,peers | host,mgr | - |
| `XrrPdaSync::send_stash_add` (235) | NULL,ROLE,SESSION | detail::stash_host_added | bridge | host,mgr,session | host,mgr,peers | host,mgr | - |
| `XrrPdaSync::send_stash_remove` (256) | NULL,ROLE,SESSION | detail::stash_host_removed, recv_delta_stash_remove | mixed(bridge+dispatch) | host,mgr,session | host,mgr,peers | host,mgr | - |
| `XrrPdaSync::send_spot_hint` (270) | NULL,ROLE,SESSION | detail::stash_host_hint, detail::sterrain_host_hint | bridge | host,mgr,peers,session | host,mgr,peers | host,mgr,peers | - |
| `XrrPdaSync::send_peer_stash_remove` (282) | NULL,ROLE | detail::stash_peer_removed, lua_world_send_peer_stash_cleaned | mixed | - | mgr,peer | - | - |
| `XrrPdaSync::send_peer_stash_deploy` (297) | NULL,ROLE | lua_world_send_peer_stash_deploy | Lua | - | mgr,peer | - | - |

#### `sync/xrr_relation_sync.cpp`

| Function (line) | Guard terms | Direct callers | Context | Caller-proven | Own checks | Redundant (caller) | Redundant (definitional) |
|---|---|---|---|---|---|---|---|
| `rel_dbg_active` (125) | NULL,ROLE,SESSION | xrr_debug_goodwill_write, xrr_debug_log_npc_attitude | mixed(bridge+dispatch) | - | - (return-expr) | - | session |
| `xrr_on_community_goodwill_written` (297) | NULL,ROLE,SESSION,WORLD | engine: relation_registry.cpp | bridge | - | level,mgr,peer,session | - | - |
| `xrr_handle_peer_goodwill` (348) | NULL,ROLE,WORLD | dispatch_typed | dispatch | mgr | host,level,mgr | mgr (+level by G8) | - |
| `xrr_proxy_goodwill_fallback` (392) | WORLD | engine: relation_registry.cpp | bridge | - | - | - | - |
| `xrr_send_relation_sync` (431) | NULL,ROLE,WORLD | restore_peer_session_state, xrr_relation_sync_flush_tick, xrr_request_relation_sync | mixed | level,mgr | host,mgr | mgr | - |
| `xrr_send_npc_goodwill_on_online` (536) | NULL,ROLE,SESSION | xrr_on_npc_community_change, xrr_on_object_net_spawn | bridge | host,mgr,session | host,mgr,peers | host,mgr | - |
| `xrr_send_community_relations_snapshot` (559) | NULL,ROLE | restore_peer_session_state | dispatch | host,level,mgr,session | host,mgr | host,mgr | - |
| `xrr_on_community_relation_set` (579) | NULL,ROLE,SESSION | engine: relation_registry.cpp | bridge | - | host,mgr,peers | - | - |
| `xrr_handle_community_relations` (600) | NULL,ROLE | dispatch_typed | dispatch | mgr | mgr,peer | mgr | - |
| `xrr_on_npc_community_change` (638) | NULL,ROLE,SESSION,WORLD | engine: script_game_object_inventory_owner.cpp | bridge | - | host,level,mgr,peers | - | - |
| `xrr_handle_npc_community_change` (658) | NULL,ROLE,WORLD | dispatch_typed | dispatch | mgr | mgr,peer | mgr | - |
| `xrr_handle_relation_sync` (701) | NULL | dispatch_typed | dispatch | mgr | - (wrapping `if (mgr)`) | wrapping `mgr` test: yes | - |

#### `sync/xrr_disguise_sync.cpp`

| Function (line) | Guard terms | Direct callers | Context | Caller-proven | Own checks | Redundant (caller) | Redundant (definitional) |
|---|---|---|---|---|---|---|---|
| `xrr_send_peer_disguise_report` (77) | ROLE | lua_players_report_disguise | Lua | - | peer | - | - |
| `xrr_handle_peer_disguise` (88) | NULL,ROLE | dispatch_typed | dispatch | mgr | host,mgr | mgr | - |
| `xrr_send_peer_faction_change` (113) | ROLE | lua_players_report_faction_change | Lua | - | peer | - | - |
| `xrr_handle_peer_faction_change` (123) | NULL,ROLE | dispatch_typed | dispatch | mgr | host,mgr | mgr | - |
| `xrr_send_host_faction_set` (150) | ROLE | lua_alife_send_faction_set_to | Lua | - | host | - | - |
| `xrr_send_peer_disguise_input` (166) | ROLE | lua_players_report_disguise_input | Lua | - | peer | - | - |
| `xrr_handle_peer_disguise_input` (177) | NULL,ROLE | dispatch_typed | dispatch | mgr | host,mgr | mgr | - |
| `xrr_send_disguise_restore` (203) | ROLE | restore_peer_session_state | dispatch | host,level,mgr,session | host | host | - |
| `xrr_expose_proxy` (252) | NULL,ROLE | disg_host_expose | tick | host,level,mgr,peers,session | host,mgr | host,mgr | - |
| `xrr_send_disguise_suspicion` (286) | NULL,ROLE | disg_push_suspicion | tick | host,level,mgr,peers,session | host,mgr | host,mgr | - |
| `xrr_disguise_host_tick` (628) | NULL,ROLE,SESSION,WORLD | XrrNetManager::run_frame_polls | tick | level,mgr | host,level,mgr,peers | level,mgr | - |
| `xrr_send_disguise_mirror` (667) | ROLE | restore_peer_session_state, xrr_handle_peer_disguise, xrr_handle_peer_faction_change, xrr_send_my_disguise | mixed(dispatch+lua) | host,session | host | host | - |
| `xrr_send_disguise_mirror_to` (682) | ROLE | bulk_add_host_actor, bulk_add_peer_avatar | dispatch | host,level,mgr,session | host | host | - |
| `xrr_send_my_disguise` (693) | ROLE | lua_players_broadcast_my_disguise | Lua | - | host | - | - |
| `xrr_handle_disguise_mirror` (699) | NULL,ROLE | dispatch_typed | dispatch | mgr | mgr,peer | mgr | - |

#### `sync/xrr_entity_release.cpp`

| Function (line) | Guard terms | Direct callers | Context | Caller-proven | Own checks | Redundant (caller) | Redundant (definitional) |
|---|---|---|---|---|---|---|---|
| `xrr_server_entity` (23) | WORLD | 62 callers | mixed | - | - | - | - |
| `xrr_client_slots_clear` (68) | WORLD | MirrorRegistry::drain_pending_mirror_spawns, xrr_claim_host_id, xrr_peer_online_waits | mixed | - | level | - | - |
| `xrr_peer_online_waits` (80) | ROLE | engine: alife_dynamic_object.cpp | bridge | - | - | - | - |
| `xrr_server_entity_lost` (108) | SESSION,WORLD | xrr_live_object, xrr_on_actor_item_drop, xrr_on_actor_item_take; engine: GameObject.cpp | mixed | - | level,session | - | - |
| `xrr_live_object` (119) | WORLD | xrr_classify_holder, xrr_item_condition_of_se, xrr_move_item, xrr_tick_pending_item_props | mixed | - | level | - | - |
| `xrr_is_host_owned_entity` (162) | ROLE (`xrr_is_peer_session`) | 5 callers; Lua bind | mixed(bridge+lua) | - | - | - | - |
| `xrr_peer_release_blocked_se` (183) | ROLE | xrr_peer_release_blocked; engine: alife_simulator_script.cpp | mixed(bridge+lua) | - | - | - | - |
| `xrr_peer_release_blocked` (195) | ROLE | lua_gated_*; engine: script_game_object3.cpp | mixed(bridge+lua) | - | - | - | - |
| `xrr_release_entity` (213) | ROLE,WORLD | 19 callers; Lua bind | mixed | - | - | - | - |
| `xrr_destroy_client_object` (278) | WORLD | lua_gated_force_destroy_object, xrr_adopt_host_id, xrr_release_entity | mixed | - | level | - | - |

#### `sync/xrr_squad_sync.cpp`

| Function (line) | Guard terms | Direct callers | Context | Caller-proven | Own checks | Redundant (caller) | Redundant (definitional) |
|---|---|---|---|---|---|---|---|
| `XrrSquadSync::collect` (258) | WORLD | XrrSquadSync::host_scan | dispatch | alife,host,mgr,session | alife | alife | - |
| `XrrSquadSync::hide_spot` (533) | WORLD | apply_remove, clear, release_beacon, render | mixed | - | - | - | - |
| `XrrSquadSync::release_beacon` (549) | WORLD | apply_remove, clear, render, update_beacon_position | mixed | - | - | - | - |
| `XrrSquadSync::update_beacon_position` (562) | WORLD | apply_move, apply_upsert | dispatch | mgr,peer | alife | - | - |
| `XrrSquadSync::commander_mirror_here` (585) | WORLD | anchor_for_host_id, render | mixed | mgr | level | - | - |
| `XrrSquadSync::ensure_beacon` (617) | WORLD | anchor_for_host_id, render | mixed | mgr | alife | - | - |
| `XrrSquadSync::render` (793) | WORLD | XrrSquadSync::update | tick | mgr,session | level | - | - |
| `XrrSquadSync::update` (896) | NULL,ROLE,SESSION,WORLD | XrrNetManager::update (+2 ambiguous) | tick (true caller) | - | mgr,session | - | - |
| `XrrSquadSync::emit_join_bulk` (956) | NULL,ROLE,WORLD | XrrPlayerManager::sync_join_all | dispatch | mgr | alife,host,mgr | mgr | - |
| `XrrSquadSync::recv_join_chunk` (1015) | NULL,ROLE | xrr_dispatch_join_msg | dispatch | mgr | mgr,peer | mgr | - |
| `XrrSquadSync::recv_delta` (1030) | NULL,ROLE | xrr_dispatch_pda_msg | dispatch | mgr | mgr,peer | mgr | - |
| `XrrSquadSync::anchor_for_host_id` (1065) | NULL,ROLE,WORLD | lua_alife_squad_anchor | Lua | - | alife,mgr,peer | - | - |
| `XrrSquadSync::host_id_is_squad` (1099) | NULL,ROLE | lua_alife_host_id_is_squad | Lua | - | host,mgr | - | - |

`XrrSquadSync::update` / `XrrPdaSync::update` are called inline in `XrrNetManager::update`, after `run_player_streams`, with no role, session or `game_live` test. Their own session tests are therefore load-bearing in solo (G4).

#### `sync/xrr_world_objects.cpp`

| Function (line) | Guard terms | Direct callers | Context | Caller-proven | Own checks | Redundant (caller) | Redundant (definitional) |
|---|---|---|---|---|---|---|---|
| `write_object_fields` (63) | WORLD | broadcast_world_object_spawn | bridge | alife,host,mgr,session | - | - | - |
| `broadcast_world_object_spawn` (124) | NULL,ROLE,SESSION | xrr_on_world_object_online | bridge | alife,host,mgr,session | host,mgr,session | host,mgr,session | - |
| `broadcast_world_object_remove` (138) | NULL,ROLE,SESSION,WORLD | xrr_on_world_object_destroy, xrr_on_world_object_offline | bridge | alife,host,level,mgr,session | host,mgr,session | host,mgr,session | - |
| `release_local_object` (158) | NULL,WORLD | xrr_handle_world_object_remove | dispatch | alife,level,mgr | alife | alife | - |
| `try_link_existing_world_object` (248) | WORLD | xrr_handle_world_object_spawn | dispatch | mgr | alife | - | - |
| `xrr_on_world_object_online` (268) | NULL,ROLE,SESSION,WORLD | xrr_on_object_net_spawn | bridge | host,mgr,session | alife,host,mgr,session | host,mgr,session | - |
| `xrr_on_world_object_destroy` (283) | NULL,ROLE,SESSION,WORLD | engine: xrServer_process_event_destroy.cpp | bridge | - | alife,host,level,mgr,session | - | session |
| `xrr_on_world_object_offline` (306) | NULL,ROLE,SESSION,WORLD | engine: alife_switch_manager.cpp | bridge | - | alife,host,level,mgr,session | - | session |
| `xrr_handle_world_object_remove` (398) | WORLD | xrr_dispatch_alife_msg | dispatch | mgr | alife,level | level by G8 | - |

### 2b. The other 116 files

**Sample.** The same automated classification covers all 409 guarded functions (`report.py ctxlist <ctx>`). I read the following outside the 13 files by hand, against the analyser's verdict, and found no disagreement:
- `xrr_heli_host_tick` (`xrr_heli_sync.cpp`): tick under `run_host_broadcasts`; host, mgr and peers caller-proven.
- `xrr_handle_corpse_pose` (`xrr_corpse_sync.cpp`): dispatch; `!mgr` redundant (G7), `!g_pGameLevel` redundant (G8, CORPSE_POSE is jf=0).
- `xrr_creation_rows_host_tick` (`xrr_creation_rows.cpp`): mixed. Called under `if (m_is_host)` in `run_frame_polls` and unconditionally from `xrr_world_rows_send`, which is reached from `xrr_level_send_world_create`. Host is unproven on the second path.
- `xrr_peer_progress_poll` → `progress_reportable` (`xrr_peer_report.cpp`): tick, called unconditionally from `run_frame_polls`, so its `mgr->is_host() || !mgr->is_session_active()` is load-bearing (solo, G4).
- `XrrPdaSync::detail::sterrain_host_added` → `send_sterrain_add`: the host check is redundant through an unguarded intermediate (`on_lua_spot_added` checks `is_host`, `xrr_pda_sync.cpp`).

Inside the 13 files I also hand-read: `send_peer_npc_killed` / `xrr_on_entity_die` / `xrr_on_crow_die`, `xrr_on_object_net_spawn` → `xrr_on_world_item_online`, `xrr_on_box_item_added` → `xrr_on_container_item_arrived`, `xrr_tick_window_creates`, `xrr_trade_lock_tick`, and `host_session` (all three copies).

**Extrapolation.** The 409-function totals in §2 are computed, not extrapolated. What carries uncertainty is the call graph:
- Names are resolved by identifier, preferring the same file, then qualified names.
- Ambiguous generic method names (`update`, `apply`, `armed`, `release`) can add false callers. A false caller can only remove caller-proven facts, so the redundancy numbers are conservative.
- Calls made through `std::function`, lambdas stored in containers, or macros can be missed. A missed caller can add a false fact. The analyser limits this by treating every address-taken function as an unknown-context entry.

I estimate the per-function context labels at ≥90% correct, from the 14 hand checks plus the tables above, where I found three mislabels: the two `::update` ambiguities and one orphan, all called out in the rows. The mixed bucket (126) is inflated by lifecycle helpers (`end_session`, `clear_level_sync_state`, `reset_level_state`), which are reachable from all four roots.

---

## 3. Redundant versus load-bearing, by entry context

The unit is a depth-0 early-exit term-check: 733 in all. Command: `report.py stats`.

| Context | Term-checks | Caller-proven redundant | Definitional redundant (G1) | Notes |
|---|---|---|---|---|
| bridge | 268 | 40 | 19 | 0 of 91 engine-called functions have any caller-proven fact (G10) |
| dispatch | 181 | 85 (71 of them `mgr`) | 0 | plus about 38 `g_pGameLevel` checks redundant by G8, not counted in the 85 |
| tick | 70 | 49 (20 `mgr`, 21 `level`) | 0 | |
| Lua only (`callback+lua`) | 52 | 0 | 2 | |
| mixed | 158 | 37 | 4 | |
| engine-direct / orphan | 4 | 3 | 0 | |
| **Total** | **733** | **214** | **25** | 214 + 25 + ~38 G8 level checks = about 277 (38%) proven redundant |

Implications used, all definitional: `host` ⇒ `session` (G1); `host_session()` ⇒ `mgr, host, session` (+`level` for the `xrr_item_facts_host.cpp` copy); `peer-connected` ⇒ `session`. `has_active_peers` is **not** taken to imply `session`, because its `!peers().empty()` arm is not part of `is_session_active()`.

The per-function evidence (each caller and the caller's guard line that establishes the fact) is in the Appendix and in `proofs.txt` in the analyser folder (156 lines, `report.py proofs`). The 40 lines whose only proof is "caller is `dispatch_typed` / `xrr_dispatch_*`" share one proof, G7, and are left out of the Appendix.

### (a) Dispatch handlers

- **`mgr` null: provably redundant**, by G7. All 71 dispatch-context `!mgr` checks are redundant. The same holds for any test of a `get()` result inside a handler. Examples: `xrr_handle_peer_disguise`, `xrr_handle_mutant_loot` and the 7 `XrrPdaSync::recv_*` handlers via `handle_map_spot_delta` / `handle_join_map_spots`. Some dispatch-reached functions already omit the test and call `mgr->is_host()` directly (`receive_focus` in `xrr_map_mark_sync.cpp`, `xrr_teleport_handle_request` in `xrr_teleport_sync.cpp`).
- **`g_pGameLevel`: provably redundant for handlers of `jf=0` messages**, by G8 plus G9. I mapped about 40 dispatch-only functions with a level test to their message by hand. 38 are `jf=0`, including:
  - CORPSE_POSE, CORPSE_DRAG, PEER_DESTROYABLE_HIT, DESTROYABLE_DESTROY, EXPLOSIVE_EXPLODE, PEER_HELI_HIT, MOUNTED_GUN_STATE, PEER_NPC_USE, PHYS_STATE_BULK, PHYS_IMPULSE, PEER_GOODWILL, NPC_COMMUNITY_CHANGE, VEHICLE_STATE / DAMAGE / SEAT (all from `dispatch_typed`);
  - ITEM_MOVE, ITEM_REMOVE, WORLD_OBJECT_REMOVE, ARTIFACT_POS / REVEAL, DETECTOR_BEEP (`net/xrr_rpc_alife.cpp`);
  - JOIN_DESTROYED_OBJECTS (`net/xrr_rpc_join.cpp`);
  - CONTAINER_READY (`net/xrr_rpc_npc_trade.cpp`);
  - LEVEL_MUSIC, ZONE_STATE (`net/xrr_rpc_world.cpp`);
  - MAP_SPOT_DELTA;
  - ITEM_INTENT, buy and sell;
  - the CLIENT_READY → `XrrPlayerManager::sync_join_all` fan-out (`torrid_zones`, `zone_states`, `xrr_vehicle_send_join`, `host_alife`).

  Not redundant: `xrr_handle_alife_teleport` (ALIFE_TELEPORT is jf=1) and `notify` in `xrr_mcm_sync.cpp` (reached from `XrrMcmSync::handle`; the message type is not traced, so unproven).
- **`is_game_loaded`: load-bearing.** `m_game_loaded` can flip inside a batch (G9), as in `xrr_handle_alife_teleport` and `notify`.
- **Role: unproven** in every handler. `dispatch_typed` does not filter by direction (G7). A role test in a handler is the only check that a host-only or peer-only message arrived at the right role. Whether a wrong-direction message can arrive depends on the senders, which I did not trace. The 8 role checks marked caller-redundant are on internal callees of handlers that already tested the role (`xrr_apply_container_take/put` via `xrr_handle_container_intent`; `xrr_send_disguise_mirror_to` via `bulk_add_*`).
- **Session: unproven.** `dispatch_pending` runs after `service_session_lifecycle` has drained a session loss, but no code asserts a live session during dispatch. Only one dispatch-only function tests session.
- **`ai().get_alife()`: unproven** (16 checks, 2 caller-proven). A level does not imply ALife in the code I read.

### (b) Ticks

- **`mgr`: provably redundant**, 20 of 20. Every tick-only function is reached from an `XrrNetManager::` method passing `this`, or after `get()` has been tested.
- **`g_pGameLevel`: provably redundant**, 21 of 24, by G5 / G6 / G9. The `run_frame_polls`, `run_host_broadcasts` and `run_peer_physics` callees are all under `game_live`. Examples: `xrr_tick_trade_open`, `xrr_tag_update`, `xrr_tick_container_refresh`, `XrrCorpseBroadcast::on_host_tick` / `on_peer_tick`, `XrrPhysBroadcast::on_host_tick`. The 3 not proven:
  - `xrr_vehicle_on_peer_departed` and `xrr_reserve_gear_ids_at_disconnect` are reached from `drain_pending_disconnects` inside `service_session_lifecycle`, which runs before `game_live` is computed.
  - `xrr_client_spawn_queued` (`xrr_item_facts_peer.cpp`) has callers that establish nothing.

  `xrr_vehicle_tick`'s own level check *is* caller-proven (it is called inside `if (game_live)` in `update`).
- **Role: provably redundant only under `run_host_broadcasts` / `flush_host_npc_edges` / `run_peer_physics`**, and in the ticks `run_frame_polls` wraps in `if (m_is_host)` (5 of 10). Examples: `xrr_heli_host_tick`, `xrr_mounted_gun_host_tick` and `xrr_artifact_pos_host_tick` re-test `!mgr->is_host()`, which `run_host_broadcasts` tested. **Load-bearing** in the other `run_frame_polls` callees, which are called in both roles and in solo (G4, G5): `xrr_disguise_host_tick`, `xrr_world_mdata_tick`, `xrr_peer_progress_delta_tick`, `xrr_peer_pstor_tick`, `xrr_peer_mdata_tick`, `xrr_tick_window_creates`, `xrr_tick_intent_takes`.
- **Session / peers: load-bearing** in `run_frame_polls` callees (solo, G4), 0 of 5 caller-proven. Redundant under `run_host_broadcasts` (`peers().empty()`): `xrr_heli_host_tick`, `xrr_mounted_gun_host_tick` (`has_active_peers`).

### (c) Bridge entry points

- **0 of the 91 engine-called guarded functions** have any caller-proven fact. The analyser treats engine call sites as establishing nothing, and G10 backs that up: 128 of the 132 engine call sites are ungated. Every session and role test in them is the only gate, so they are **load-bearing in a solo game**: 57 functions test session, 33 host, 18 peer, 20 level, 8 alife (`report.py direct`).
- **`mgr` in bridge hooks: load-bearing only before the manager exists** (G3). That window is the process start up to the first `XrrNet()` call; `xrr_core.script` calls it at load. Whether any of the 76 null-testing hooks can fire in that window (for example ALife spawns during the first level load) is **unproven**.
- **Definitional redundancy: 19 bridge functions** test `is_session_active()` next to a required `is_host()` (G1). Examples: `xrr_send_npc_script_anim`, `xrr_on_alife_npc_online` / `_offline`, `xrr_on_alife_entity_release`, `xrr_on_box_item_added`, `xrr_on_world_object_destroy` / `_offline`, `xrr_talk_host_is_locked`, and every `host_session()` caller in `xrr_item_facts_host.cpp`.
- **Caller-proven inside bridge chains: 40.** These are bridge helpers called from another hook that already tested the term. The largest group, in `xrr_on_object_net_spawn`:

  ```cpp
  XrrNetManager* mgr = XrrNetManager::get();
  if (!mgr || !mgr->is_session_active()) return;
  …
  if (!mgr->is_host()) return;
  ```

  Every callee below it re-tests these: `xrr_on_world_item_online` (`host_session()`), `xrr_on_world_object_online`, `XrrNpcInfoSync::on_mirror_net_spawn` and `xrr_send_npc_goodwill_on_online`.

### (d) Lua binds

The `lua_*` wrappers in `net/xrr_net_script.cpp` establish nothing before calling into `sync/`. The 26 Lua-only functions carry 52 term-checks, 0 of them caller-proven (`report.py stats`, key `lua`). The 2 definitional ones are host+session conditions, for example `xrr_arm_quest_consume_window` via `host_session()`. **Role and session are load-bearing**, because Lua can call them solo. `mgr` is unproven-but-practically-non-null: Lua is running, so `xrr_core.script` has called `XrrNet()` at load. That is a script-side fact, not a C++ one.

### (e) and (f) Internal and mixed

The 37 caller-proven checks in mixed functions are listed in `proofs.txt`. Typical: `xrr_transfer_item` (host and session from all 8 callers), `xrr_move_item` (mgr), `xrr_send_relation_sync` (mgr). Everything else in mixed is unproven, because at least one root establishes nothing.

---

## 4. Stacked guards

`report.py chains`. 284 stacked edges were found, where a caller tests X at the call site and the callee tests X again; 212 of them have a `sync/` callee. There are 38 three-level chains. The 15 clearest:

| # | Term | Chain (each link re-tests the term) |
|---|---|---|
| 1 | host+mgr+session | `xrr_on_box_item_added` (`xrr_container_intent.cpp` L869 `!mgr\|\|!is_host\|\|!is_session_active`) → `xrr_on_container_item_arrived` (`xrr_item_facts_host.cpp` L657 `!host_session()`) → `broadcast_item_move` (L334 `!mgr`) → `avatar_owner_conn` (L159 `!mgr`). Four levels on `mgr`. |
| 2 | same | `xrr_on_npc_item_added` (L882) → `xrr_on_container_item_arrived` → `broadcast_item_move` → `avatar_owner_conn` |
| 3 | mgr+host+session | `xrr_on_object_net_spawn` (`xrr_alife_send.cpp` L247/L266) → `xrr_on_world_object_online` (`xrr_world_objects.cpp` L270) → `broadcast_world_object_spawn` (L126) |
| 4 | mgr+host+session | `xrr_on_object_net_spawn` → `xrr_on_world_item_online` (`host_session()`, L525) |
| 5 | mgr+host | `xrr_handle_container_intent` (`net/xrr_rpc_npc_trade.cpp` L203) → `xrr_apply_container_put` (L423 `!net\|\|!net->is_host()`) → `xrr_promote_leased_id` (`xrr_possession.cpp` L640 `!mgr\|\|!is_host\|\|!is_session_active`) |
| 6 | mgr | `xrr_handle_container_intent` → `xrr_apply_container_take` (L367) → `xrr_restate_item_to_sender` (L379) → `avatar_owner_conn` (L159). Four levels. |
| 7 | mgr+host | `xrr_handle_inv_item_op` (`net/xrr_rpc_player_sync.cpp` L671) → `xrr_promote_peer_item_into_avatar` (L1207) → `xrr_promote_leased_id` (L640) |
| 8 | mgr | `xrr_host_process_buy` / `_sell` (`xrr_trade_sync.cpp` L169/L218) → `xrr_restate_item_to_sender` → `avatar_owner_conn` |
| 9 | host+mgr+session | `xrr_on_world_object_destroy` / `_offline` (`xrr_world_objects.cpp` L285/L308) → `broadcast_world_object_remove` (L140) |
| 10 | host | `XrrPdaSync::on_lua_spot_added` (`xrr_pda_sync.cpp`, `if (mgr->is_host())`) → `detail::sterrain_host_added` (no test) → `send_sterrain_add` (L185 `!mgr\|\|!is_host\|\|!has_active_peers`). The same shape holds for `role_host_added`, `stash_host_added` and the `*_removed` / `*_hint` variants: 7 senders. |
| 11 | mgr+session | `xrr_on_entity_die` (`xrr_alife_send.cpp` L605) → `XrrPdaSync::on_entity_died` (L160 `!mgr\|\|!is_session_active`) |
| 12 | level | `XrrNetManager::run_host_broadcasts` (L823 `game_live`) → `XrrCorpseBroadcast::on_host_tick` (`xrr_corpse_sync.cpp` L166 `!g_pGameLevel`) → `scan_for_corpses` (L125 `!g_pGameLevel`) |
| 13 | level | `run_host_broadcasts` → `XrrPhysBroadcast::on_host_tick` (`xrr_physics_sync.cpp` L527) → `drain_pending_explosions` (L465) |
| 14 | host+level+peers | `run_host_broadcasts` (`m_is_host && game_live && !peers().empty()`) → `xrr_heli_host_tick` (`xrr_heli_sync.cpp` L153 `!mgr\|\|!is_host\|\|!has_active_peers`, then `!g_pGameLevel`). The same holds for `xrr_mounted_gun_host_tick` and `xrr_artifact_pos_host_tick`. |
| 15 | level | `xrr_item_facts_peer.cpp` `xrr_handle_item_remove` (L764 `!g_pGameLevel`) → `refresh_if_container` (L93) → `xrr_item_facts.cpp` `xrr_classify_holder` (L27) → `xrr_entity_release.cpp` `xrr_live_object` (L120) → `xrr_server_entity_lost` (L109). Five levels re-testing `g_pGameLevel`. |

Also stacked: `xrr_peer_pstor_on_level_change` (L537 `!mgr\|\|is_host`) → `xrr_peer_mdata_on_level_change` (L405, same test) → `xrr_peer_mdata_send` (L386 `!mgr`). The full list is `tools/xrr_audit/guards/chains.txt`.

---

## 5. Functions that run in both roles with a role branch inside

`report.py rolebr` (if/else and ternary on `is_host`), plus `report.py bothroles`. The second counts a function as both-role when it has a substantive host-region and a substantive peer-region, including the `if (host) { …; return; } peer-work` shape. The union is **38 functions**:
- 29 with both a host block and a peer block;
- 7 with a role ternary on a value (owner netid, log tag), excluding the `host_session` helper ternary;
- 2 if/else forms the region test misses (`xrr_peer_pstor_handle`, `xrr_on_vehicle_detached`).

Region form (29):
- `xrr_alife_send.cpp`: `xrr_on_object_net_spawn`, `xrr_on_entity_die`, `xrr_on_crow_die`
- `xrr_alife_teleport.cpp`: `xrr_alife_teleport_send`, `xrr_handle_alife_teleport`
- `xrr_artifact_sync.cpp`: `xrr_reveal_keepalive`, `xrr_on_detector_beep`
- `xrr_grenade_send.cpp`: `xrr_send_player_grenade_throw`
- `xrr_map_mark_sync.cpp`: `send_focus`, `receive_focus`, `xrr_map_mark_receive`
- `xrr_mutant_loot_sync.cpp`: `xrr_handle_mutant_loot`
- `xrr_npc_lock.cpp`: `xrr_send_npc_unlock`, `xrr_on_talk_dialog_closed`, `release_trade_lock`
- `xrr_pda_sync.cpp`: `XrrPdaSync::on_lua_spot_removed`
- `xrr_peer_report.cpp`: `xrr_handle_peer_stats`, `xrr_handle_peer_condition`, `xrr_handle_peer_var`
- `xrr_physics_sync.cpp`: `xrr_on_phys_impulse`
- `xrr_relation_sync.cpp`: `xrr_on_community_goodwill_written`
- `xrr_rename_sync.cpp`: `xrr_request_name_change`, `xrr_handle_player_name_change`
- `xrr_vehicle_sync.cpp`: `send_state`, `xrr_handle_vehicle_state`, `xrr_vehicle_on_car_spawned`, `xrr_vehicle_seat_send`, `xrr_handle_vehicle_seat`
- `xrr_wounded.cpp`: `send_directed`

Ternary form (7): `XrrAchievementSync::handle_earned`, `XrrEncyclopediaSync::handle_unlocked`, `XrrRouteSync::handle_opened`, `xrr_chat_send`, `new_tag` (`xrr_tag_sync.cpp`), `xrr_trader_ready_arrived`, `holds_trade_lock`.

This is a lower bound: compound conditions such as `sub == X && mgr->is_host()` are only partly recognised.

---

## 6. Helpers that bundle guards

From `report.py helpers` (short `bool`/`XrrNetManager*` functions in `sync/` whose body is a guard composition), plus the bridge predicates.

| Helper | Defined in | Expression | Callers | Duplicates |
|---|---|---|---|---|
| `host_session()` | `sync/xrr_item_facts_host.cpp` (file `static`) | `mgr && session && host && g_pGameLevel` | 18 | Same name, 3 definitions |
| `host_session()` | `sync/xrr_creation_rows.cpp` (anonymous namespace) | `mgr && session && host` | 2 | Same as the `squad_rows` copy; differs from `item_facts_host` (no level) |
| `host_session()` | `sync/xrr_squad_rows.cpp` (anonymous namespace) | `mgr && host && session` | 2 | Same as `creation_rows` |
| `rel_dbg_active()` | `sync/xrr_relation_sync.cpp` | setting && `mgr && host && session` | 2 | host-session bundle plus a setting |
| `xrr_zone_state_is_remote()` (bridge, `core/xrr_engine_bridge.h`) | `sync/xrr_zone_state_sync.cpp` | `mgr && !host && session` | 0 in xrRazom; 2 engine sites (`xrGame/CustomZone.cpp`) | Same expression as `xrr_is_peer_session()` |
| `xrr_is_peer_session()` (bridge) | `mirror/xrr_mirror_registry.cpp` | `mgr && session && !host` | 12 uses in `sync/` | `xrr_zone_state_is_remote`; inline spelled about 27 times |
| `xrr_is_host()` (bridge) | `mirror/xrr_mirror_registry.cpp` | `!mgr \|\| host` (true solo) | 4 in `sync/` | - |
| `xrr_session_active()` (bridge) | `mirror/xrr_mirror_registry.cpp` | `mgr && session` | 3 in `sync/` | inline `!mgr \|\| !mgr->is_session_active()` is the 3rd most common preamble (28) |
| `xrr_has_active_peers()` (bridge) | `mirror/xrr_mirror_registry.cpp` | `mgr && has_active_peers` | 1 in `sync/` | - |
| `progress_reportable(mgr)` | `sync/xrr_peer_report.cpp` | `!host && session && armed && !pending_restore` | 2 | - |
| `armed()` | `sync/xrr_wounded.cpp` | debug \|\| `mgr && session && rule && …` | 5 | A different `armed()` exists in `xrr_peer_report.cpp`, with the same name and other content |
| `session_rule()` | `sync/xrr_wounded.cpp` | `mgr && session && !host && overlay…` | 2 | - |
| `holds_trade_lock()` | `sync/xrr_npc_lock.cpp` | `mgr && session`, then a role ternary | 2 | - |
| `world_ready()` | `sync/xrr_creation_rows.cpp` (anonymous namespace) | `ai().get_alife() && g_pGameLevel && !Device.dwPrecacheFrame` (world bundle, no role) | 1 (`xrr::creationrows::peer_tick`) | - |

Inline spellings of the same bundles (§1a): one-line host+session tests appear on 63 lines (`grep -E '(is_host\(\).*is_session_active\(\)|is_session_active\(\).*is_host\(\))' *.cpp`). The analyser finds **27 conditions** in which `is_session_active()` sits beside a required `is_host()`, which is definitionally redundant (G1); the list is `tools/xrr_audit/guards/defred.txt`. All three `host_session()` bodies carry the same redundant `is_session_active()` term.

---

## 7. Guard preamble shapes

The first guard condition of each of the 409 guarded functions, with manager aliases normalised to `mgr`. Command: `report.py hist`. There are 128 distinct literal shapes, and 79 once the non-guard atoms (`!rd.good()`, `!L`, `!wpn` …) are removed. "Skeleton" is the count after that removal.

| # | Literal first condition | Literal | Skeleton |
|---|---|---|---|
| 1 | `!g_pGameLevel` → return | 39 | 59 |
| 2 | `!mgr` → return | 28 | 32 |
| 3 | `!mgr \|\| !mgr->is_session_active()` → return | 26 | 28 |
| 4 | `!mgr \|\| mgr->is_host()` → return | 24 | 30 |
| 5 | `!mgr \|\| !mgr->is_host()` → return | 23 | 24 |
| 6 | `!mgr \|\| !mgr->is_host() \|\| !mgr->has_active_peers()` → return | 19 | 21 |
| 7 | `!mgr \|\| !mgr->is_session_active() \|\| mgr->is_host()` → return | 16 | 16 |
| 8 | `!alife` → return | 14 | 16 |
| 9 | `!mgr \|\| !mgr->is_host() \|\| !mgr->is_session_active()` → return (session redundant, G1) | 10 | 11 |
| 10 | `!mgr \|\| !mgr->is_session_active() \|\| !mgr->is_host()` → return (session redundant, G1) | 10 | 10 |
| 11 | `!mgr->is_host()` → return | 10 | 10 |
| 12 | `!ai().get_alife()` → return | 7 | 8 |
| 13 | `!mgr \|\| mgr->is_host() \|\| !mgr->is_session_active()` → return | 7 | 7 |
| 14 | `!host_session()` → return | 7 | 8 |
| 15 | `const CALifeSimulator* alife = ai().get_alife()` (wrapping `if`) | 7 | 7 |
| 16 | `!mgr \|\| !mgr->is_host() \|\| !g_pGameLevel` → return | 6 | 11 |
| 17 | `!xrr_is_peer_session()` → return | 6 | 8 |
| 18 | `mgr->is_host()` → return | 5 | 5 |
| 19 | `mgr->is_host() \|\| !mgr->is_session_active()` → return | 5 | 5 |
| 20 | `!mgr->is_host()` (wrapping) | 4 | 4 |
| 21 | `g_pGameLevel` (wrapping) | 4 | 8 |
| 22 | `mgr && mgr->is_host() && sender != k_HSteamNetConnection_Invalid` | 3 | 3 (`mgr && mgr->is_host()`) |
| 23 | `!mgr \|\| !mgr->has_active_peers()` → return | 3 | 3 |
| 24 | `ai().get_alife()` (wrapping) | 3 | 4 |
| 25 | `!rd.good() \|\| !mgr \|\| !g_pGameLevel` → return | 3 | 6 (`!mgr \|\| !g_pGameLevel`) |

Rows 9 and 10 are one test in two orders (21 functions). Rows 4, 7, 13 and 19 are spellings of "peer only" or "peer in session".

---

## What I did not check

- **Message direction.** I did not check per message type whether a wrong-role message can reach a handler (who sends each type, and whether relays re-emit it). That is why every handler role test is "unproven", not "redundant".
- **Session during dispatch.** I did not prove that the session is active during a dispatch batch, whether queued messages from a just-closed connection can still dispatch after `end_session`.
- **The manager-null window.** I did not check whether any engine hook can fire before the first `XrrNet()` call (G3), which is what decides whether the bridge `!mgr` tests are ever taken. I also did not check when the engine loads `xrr_core.script` relative to ALife creation on the first level load.
- **ALife lifetime.** I did not check when `ai().get_alife()` can be null while `g_pGameLevel` is not, or the reverse. Every `alife` check is therefore counted as unproven unless a caller tested it.
- **Engine call-site gates.** These are counted only by a 3-line look-back for `xrr_*` predicates (G10). An engine site gated by vanilla state, or by a predicate further up its function, is counted as ungated.
- **Join-flow mapping.** The `jf=0` mapping for level tests was done by hand from the dispatch case labels for about 40 functions. It was not done for helpers that several messages reach, except where noted.
- **Call-graph limits.**
  - Calls through `std::function` members, lambdas stored and invoked later, function-pointer tables built at runtime, and macros may be missing.
  - Overloads and same-named statics in different files are resolved heuristically. The `*` marks, the two `::update` rows and `armed` are the known cases.
- **Guard-detection limits.**
  - Guards inside `while` / `for` conditions and `switch` are not counted.
  - A depth-0 early exit whose block holds nested braces before `return` is counted as a wrapping `if`.
  - The "own checks" column lists only simple disjuncts, so compound conditions (`sub == X && mgr->is_host()`) show as "-".
  - `has_active_peers` / `peers().empty()` are grouped as SESSION in the term counts but kept separate (`peers`) in the fact analysis.
- **Threads.** I did not check thread affinity: every proof assumes the main thread, which the files' own comments state for dispatch and ticks but which I did not verify per function.
- **Outside `sync/`.** Nothing outside `sync/` was audited for its own guards. Callers in `net/`, `mirror/`, `player/` and `ai/` were read only as callers.
- **Working-folder side effect.** At the start of this run a first `parse.py` was written to the shared working folder, where a file of that name already existed from another audit; it was overwritten. The analyser used for every figure here is the later version.

## Appendix: caller proofs outside the shared dispatch proof

`report.py proofs`, filtered. Format: `file function facts <= caller(guard line(s) in the caller that establish it, entry: facts the caller itself had at entry)`. Line numbers are in the caller's own file.

```
sync/xrr_alife_send.cpp send_peer_npc_killed peer <= xrr_on_entity_die(L611); xrr_on_crow_die(L645)
sync/xrr_alife_send.cpp xrr_broadcast_static_released mgr <= xrr_on_alife_entity_release(L557)
sync/xrr_alife_teleport.cpp xrr_alife_teleport_host host,mgr,session <= XrrNetManager::on_host_level_change(L491 entry:mgr); xrr_alife_teleport_routed(L117 L118); host_on_request( entry:host,mgr,session)
sync/xrr_artifact_sync.cpp xrr_artifact_pos_host_tick host,level,mgr <= XrrNetManager::run_host_broadcasts(L823 entry:mgr)
sync/xrr_container_intent.cpp xrr_tick_window_creates level,mgr <= XrrNetManager::run_frame_polls( entry:level,mgr)
sync/xrr_container_intent.cpp xrr_tick_intent_takes mgr <= XrrNetManager::run_frame_polls( entry:mgr)
sync/xrr_container_intent.cpp xrr_apply_container_take host,mgr <= xrr_handle_container_intent(L203 entry:mgr)
sync/xrr_container_intent.cpp xrr_apply_container_put host,mgr <= xrr_handle_container_intent(L203 entry:mgr)
sync/xrr_container_intent.cpp xrr_send_container_mutate mgr,peer,session <= xrr_on_remaining_uses_changed(L595 L597); xrr_tick_pending_parts_resync(L641 L660 L672 entry:mgr); xrr_on_item_condition_set(L692 L725)
sync/xrr_container_intent.cpp send_ground_unload mgr <= xrr_route_weapon_unload(L666)
sync/xrr_container_sync.cpp xrr_tick_container_refresh level <= XrrNetManager::run_frame_polls( entry:level)
sync/xrr_container_sync.cpp xrr_tick_deferred_trader_ready level,mgr <= XrrNetManager::run_frame_polls( entry:level,mgr)
sync/xrr_container_sync.cpp xrr_request_container_contents mgr <= xrr_request_container_open(L461)
sync/xrr_container_sync.cpp xrr_send_container_ready mgr <= handle_container_open(L47 entry:mgr); xrr_tick_deferred_box_send( entry:mgr); xrr_tick_deferred_trader_ready(L394 entry:mgr)
sync/xrr_corpse_sync.cpp XrrCorpseBroadcast::scan_for_corpses level <= XrrCorpseBroadcast::on_host_tick(L166 entry:level)
sync/xrr_corpse_sync.cpp XrrCorpseBroadcast::on_host_tick level <= XrrNetManager::run_host_broadcasts(L823)
sync/xrr_corpse_sync.cpp XrrCorpseBroadcast::on_peer_tick level <= XrrNetManager::run_peer_physics(L856)
sync/xrr_disguise_sync.cpp xrr_send_disguise_restore host <= restore_peer_session_state( entry:host)
sync/xrr_disguise_sync.cpp xrr_expose_proxy host,mgr <= disg_host_expose( entry:host,mgr)
sync/xrr_disguise_sync.cpp xrr_send_disguise_suspicion host,mgr <= disg_push_suspicion( entry:host,mgr)
sync/xrr_disguise_sync.cpp xrr_disguise_host_tick level,mgr <= XrrNetManager::run_frame_polls( entry:level,mgr)
sync/xrr_disguise_sync.cpp xrr_send_disguise_mirror host <= restore_peer_session_state( entry:host); xrr_handle_peer_disguise(L93); xrr_handle_peer_faction_change(L127); xrr_send_my_disguise(L694)
sync/xrr_disguise_sync.cpp xrr_send_disguise_mirror_to host <= bulk_add_peer_avatar( entry:host); bulk_add_host_actor( entry:host)
sync/xrr_heli_sync.cpp xrr_heli_host_tick host,level,mgr,peers <= XrrNetManager::run_host_broadcasts(L823 entry:mgr)
sync/xrr_item_facts_host.cpp xrr_send_unrowed_children_to mgr <= xrr_proxy_emit_join_sync_to( entry:mgr)
sync/xrr_item_facts_host.cpp broadcast_item_move mgr <= xrr_on_world_item_taken(L542); xrr_on_container_item_arrived(L657 entry:mgr)
sync/xrr_item_facts_host.cpp broadcast_item_remove mgr <= state_held_item_removal( entry:mgr); xrr_on_world_item_destroy(L585)
sync/xrr_item_facts_host.cpp xrr_restate_item_to_sender mgr <= xrr_handle_player_item_drop(L454 entry:mgr); xrr_apply_container_take(L367 entry:mgr); xrr_apply_container_put(L423 entry:mgr); xrr_host_container_detach_addon( entry:mgr); xrr_host_container_unload( entry:mgr); xrr_host_container_disassemble( entry:mgr); xrr_host_process_buy(L169 entry:mgr); xrr_host_process_sell(L218 entry:mgr)
sync/xrr_item_facts_host.cpp xrr_on_world_item_online host,mgr,session <= xrr_on_object_net_spawn(L247 L266)
sync/xrr_item_facts_host.cpp xrr_on_host_alife_item_release host,mgr,session <= xrr_on_alife_actor_item_release(L754 L756)
sync/xrr_item_facts_host.cpp xrr_on_container_item_arrived host,mgr,session <= xrr_on_box_item_added(L869); xrr_on_npc_item_added(L882)
sync/xrr_item_join.cpp host_alife mgr <= xrr_send_join_player_items( entry:mgr)
sync/xrr_item_se_data.cpp xrr_mint_parts_on_look mgr,session <= xrr_send_container_ready(L541 L556 entry:mgr)
sync/xrr_item_snapshot.cpp xrr_cse_inventory_item alife <= XrrItemSnapshot::apply_to(L273)
sync/xrr_map_mark_sync.cpp xrr_map_focus_update level <= XrrNetManager::run_frame_polls( entry:level)
sync/xrr_mcm_sync.cpp notify mgr <= XrrMcmSync::handle( entry:mgr)
sync/xrr_mounted_gun_sync.cpp xrr_mounted_gun_host_tick host,level,mgr,peers <= XrrNetManager::run_host_broadcasts(L823 entry:mgr)
sync/xrr_npc_info_sync.cpp XrrNpcInfoSync::on_mirror_net_spawn mgr <= xrr_on_object_net_spawn(L247)
sync/xrr_npc_lock.cpp xrr_request_npc_lock mgr <= xrr_talk_peer_request(L301); xrr_trade_acquire_lock(L355)
sync/xrr_pda_role.cpp XrrPdaSync::recv_delta_role_add mgr <= handle_map_spot_delta( entry:mgr)
sync/xrr_pda_role.cpp XrrPdaSync::recv_delta_role_remove mgr <= handle_map_spot_delta( entry:mgr)
sync/xrr_pda_role.cpp XrrPdaSync::recv_join_role_marker mgr <= handle_join_map_spots( entry:mgr)
sync/xrr_pda_role.cpp XrrPdaSync::append_role_to_join_bulk mgr <= XrrJoinSync::role_markers( entry:mgr)
sync/xrr_pda_stash.cpp XrrPdaSync::recv_stash_add mgr <= handle_join_stash_spots( entry:mgr); handle_map_spot_delta( entry:mgr)
sync/xrr_pda_stash.cpp XrrPdaSync::recv_delta_stash_remove mgr <= handle_map_spot_delta( entry:mgr)
sync/xrr_pda_stash.cpp XrrPdaSync::invalidate_stale_stash_anchors mgr,peer <= handle_load_level(L531 entry:mgr)
sync/xrr_pda_stash.cpp XrrPdaSync::emit_stash_join_bulk mgr <= XrrJoinSync::stash_spots( entry:mgr)
sync/xrr_pda_sterrain.cpp XrrPdaSync::recv_delta_sterrain_add mgr <= handle_map_spot_delta( entry:mgr)
sync/xrr_pda_sterrain.cpp XrrPdaSync::recv_delta_sterrain_remove mgr <= handle_map_spot_delta( entry:mgr)
sync/xrr_pda_sterrain.cpp XrrPdaSync::recv_join_sterrain mgr <= handle_join_map_spots( entry:mgr)
sync/xrr_pda_sterrain.cpp XrrPdaSync::append_sterrain_to_join_bulk mgr <= XrrJoinSync::role_markers( entry:mgr)
sync/xrr_pda_sync.cpp XrrPdaSync::recv_delta_spot_hint mgr <= handle_map_spot_delta( entry:mgr)
sync/xrr_pda_sync.cpp XrrPdaSync::on_entity_died mgr,session <= xrr_on_entity_die(L605)
sync/xrr_pda_sync.cpp XrrPdaSync::send_sterrain_add host,mgr <= XrrPdaSync::detail::sterrain_host_added( entry:host,mgr)
sync/xrr_pda_sync.cpp XrrPdaSync::send_sterrain_remove host,mgr <= XrrPdaSync::detail::sterrain_host_removed( entry:host,mgr)
sync/xrr_pda_sync.cpp XrrPdaSync::send_role_add host,mgr <= XrrPdaSync::detail::role_host_added( entry:host,mgr)
sync/xrr_pda_sync.cpp XrrPdaSync::send_role_remove host,mgr <= XrrPdaSync::detail::role_host_removed( entry:host,mgr)
sync/xrr_pda_sync.cpp XrrPdaSync::send_stash_add host,mgr <= XrrPdaSync::detail::stash_host_added( entry:host,mgr)
sync/xrr_pda_sync.cpp XrrPdaSync::send_stash_remove host,mgr <= XrrPdaSync::recv_delta_stash_remove(L278 L280 entry:mgr); XrrPdaSync::detail::stash_host_removed( entry:host,mgr)
sync/xrr_pda_sync.cpp XrrPdaSync::send_spot_hint host,mgr,peers <= XrrPdaSync::detail::stash_host_hint( entry:host,mgr,peers); XrrPdaSync::detail::sterrain_host_hint( entry:host,mgr,peers)
sync/xrr_peer_mdata.cpp xrr_peer_mdata_tick mgr <= XrrNetManager::run_frame_polls( entry:mgr)
sync/xrr_peer_mdata.cpp xrr_peer_mdata_send mgr <= XrrNetManager::send_final_peer_reports( entry:mgr); xrr_peer_mdata_on_level_change(L405 entry:mgr)
sync/xrr_peer_mdata.cpp xrr_peer_mdata_on_level_change mgr,peer <= xrr_peer_pstor_on_level_change(L537 entry:mgr)
sync/xrr_peer_mdata.cpp xrr_peer_mdata_fire_if_ready mgr,peer <= XrrNetManager::tick_peer_world_entry(L868 entry:mgr)
sync/xrr_peer_pstor.cpp xrr_peer_pstor_tick mgr <= XrrNetManager::run_frame_polls( entry:mgr)
sync/xrr_peer_pstor.cpp xrr_peer_pstor_flush mgr <= XrrNetManager::send_final_peer_reports( entry:mgr); xrr_peer_pstor_on_level_change(L537 entry:mgr)
sync/xrr_peer_report.cpp xrr_peer_progress_delta_tick level,mgr <= XrrNetManager::run_frame_polls( entry:level,mgr)
sync/xrr_peer_report.cpp xrr_absorb_proxy_progress_drift level <= xrr_proxy_release(L539)
sync/xrr_physics_sync.cpp XrrPhysBroadcast::apply_kinematic_interp level <= XrrPhysBroadcast::on_peer_tick( entry:level)
sync/xrr_physics_sync.cpp XrrPhysBroadcast::drain_pending_explosions level <= XrrPhysBroadcast::on_host_tick(L527 entry:level)
sync/xrr_physics_sync.cpp XrrPhysBroadcast::on_host_tick level <= XrrNetManager::run_host_broadcasts(L823)
sync/xrr_physics_sync.cpp xrr_mark_phys_explosion host,mgr <= xrr_on_explosive_exploded(L107)
sync/xrr_possession.cpp xrr_transfer_item host,session <= xrr_item_intent_give(L796 L834); handle_peer_give_item(L637); xrr_handle_player_item_drop(L454); xrr_apply_container_put(L423 entry:host,session); xrr_peer_take_item( entry:host,session); xrr_gather_party_section(L1482); xrr_host_process_buy(L169); xrr_host_process_sell(L218)
sync/xrr_possession.cpp xrr_move_item mgr <= link_existing_copy( entry:mgr); spawn_item_into_parent( entry:mgr); apply_item_move( entry:mgr)
sync/xrr_possession.cpp xrr_promote_leased_id host,mgr,session <= xrr_handle_player_item_drop(L454 entry:mgr); xrr_apply_container_put(L423 entry:host,mgr,session); xrr_promote_peer_item_into_avatar(L1207 entry:host,mgr,session); xrr_host_process_sell(L218 entry:mgr)
sync/xrr_possession.cpp xrr_reserve_recorded_gear_ids mgr <= handle_client_ready(L939 entry:mgr)
sync/xrr_possession.cpp xrr_materialize_avatar_inventory level,mgr <= xrr_tick_possession(L1786 entry:level,mgr)
sync/xrr_possession.cpp xrr_drop_all_gear_reservations mgr <= XrrNetManager::reset_session_modules( entry:mgr)
sync/xrr_possession.cpp xrr_forget_gear_reservations mgr <= xrr_on_alife_ids_restored(L565)
sync/xrr_possession.cpp xrr_reserve_gear_ids_after_load mgr <= xrr_on_alife_ids_restored(L565)
sync/xrr_possession.cpp xrr_reserve_gear_ids_at_disconnect mgr <= XrrNetManager::drain_pending_disconnects( entry:mgr)
sync/xrr_possession.cpp xrr_promote_peer_item_into_avatar host,mgr <= xrr_handle_inv_item_op(L671 entry:mgr); xrr_promote_reported_lease_bolts( entry:host,mgr)
sync/xrr_possession.cpp xrr_forget_avatar_item_by_avatar mgr <= state_held_item_removal( entry:mgr)
sync/xrr_relation_sync.cpp xrr_send_relation_sync mgr <= restore_peer_session_state( entry:mgr); xrr_request_relation_sync( entry:mgr); xrr_relation_sync_flush_tick( entry:mgr)
sync/xrr_relation_sync.cpp xrr_send_npc_goodwill_on_online host,mgr <= xrr_on_object_net_spawn(L247 L266); xrr_on_npc_community_change(L640)
sync/xrr_relation_sync.cpp xrr_send_community_relations_snapshot host,mgr <= restore_peer_session_state( entry:host,mgr)
sync/xrr_rename_sync.cpp send_request peer <= xrr_request_name_change(L236)
sync/xrr_rename_sync.cpp send_notify host <= host_apply_name_change( entry:host)
sync/xrr_rename_sync.cpp send_reject host <= host_apply_name_change( entry:host)
sync/xrr_rename_sync.cpp xrr_request_name_change mgr,session <= xrr_settings_on_player_name_changed(L70 L74)
sync/xrr_squad_rows.cpp xrr::squadrows::host_flush mgr <= XrrNetManager::run_frame_polls( entry:mgr)
sync/xrr_squad_sync.cpp XrrSquadSync::collect alife <= XrrSquadSync::host_scan( entry:alife)
sync/xrr_squad_sync.cpp XrrSquadSync::emit_join_bulk mgr <= XrrPlayerManager::sync_join_all( entry:mgr)
sync/xrr_tag_sync.cpp xrr_tag_update level <= XrrNetManager::run_frame_polls( entry:level)
sync/xrr_teleport_sync.cpp xrr_teleport_handle_request host <= handle_peer_teleport_request(L582)
sync/xrr_trade_sync.cpp xrr_tick_trade_open level <= XrrNetManager::run_frame_polls( entry:level)
sync/xrr_trade_sync.cpp xrr_trader_ready_arrived level,mgr <= xrr_receive_container_ready(L278 entry:mgr)
sync/xrr_trade_sync.cpp xrr_host_process_buy mgr <= xrr_handle_trader_intent( entry:mgr)
sync/xrr_trade_sync.cpp xrr_host_process_sell mgr <= xrr_handle_trader_intent( entry:mgr)
sync/xrr_trade_sync.cpp xrr_request_trader_stock mgr,peer <= xrr_trade_request_stock_if_needed(L354)
sync/xrr_trade_sync.cpp xrr_send_trader_buy mgr <= xrr_route_transfer_item(L241); xrr_notify_trade_transfer(L291)
sync/xrr_trade_sync.cpp xrr_send_trader_sell mgr <= xrr_notify_trade_transfer(L291)
sync/xrr_vehicle_sync.cpp xrr_vehicle_tick level,mgr <= XrrNetManager::update(L537 entry:mgr)
sync/xrr_vehicle_sync.cpp xrr_vehicle_send_join mgr <= XrrPlayerManager::sync_join_all( entry:mgr)
sync/xrr_vehicle_sync.cpp xrr_vehicle_on_peer_departed mgr <= XrrNetManager::drain_pending_disconnects( entry:mgr)
sync/xrr_world_mdata.cpp xrr_world_mdata_tick mgr <= XrrNetManager::run_frame_polls( entry:mgr)
sync/xrr_world_mdata.cpp xrr_world_mdata_send_join mgr <= XrrPlayerManager::sync_join_all( entry:mgr)
sync/xrr_world_objects.cpp broadcast_world_object_spawn host,mgr,session <= xrr_on_world_object_online(L270 entry:host,mgr,session)
sync/xrr_world_objects.cpp broadcast_world_object_remove host,mgr,session <= xrr_on_world_object_destroy(L285); xrr_on_world_object_offline(L308)
sync/xrr_world_objects.cpp release_local_object alife <= xrr_handle_world_object_remove(L407)
sync/xrr_world_objects.cpp xrr_on_world_object_online host,mgr,session <= xrr_on_object_net_spawn(L247 L266)
sync/xrr_world_rows.cpp xrr::worldrows::peer_handle mgr <= XrrNetManager::poll_boot_message( entry:mgr); xrr_dispatch_join_msg( entry:mgr)
sync/xrr_wounded.cpp pick_rescue_target mgr,session <= xrr_wounded_frame(L534 entry:mgr); xrr_wounded_rescue_key_down(L686)
sync/xrr_wounded.cpp hold_target_in_reach level <= xrr_wounded_frame( entry:level)
sync/xrr_wounded.cpp xrr_wounded_observe mgr <= handle_player_state(L165 entry:mgr)
sync/xrr_wounded.cpp xrr_wounded_frame mgr <= XrrNetManager::run_frame_polls( entry:mgr)
```

Line refs inside the appendix are the analyser's `if` line in the caller; they are a navigation aid, not citations to keep.
