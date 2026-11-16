# xrRazom C++ audit: dependency graph and size measurements

Scope: `src/xrGame/xrRazom/` all `.h`/`.cpp`. Folders: ai (3 files), core (13 files), mirror (11 files), net (49 files), player (22 files), sync (129 files), ui (6 files). Total 233 files (118 .cpp, 115 .h). The `ui` folder is outside the requested folder list; it is included in every table.
Script: `dep_audit.py` (`python -I dep_audit.py`), kept outside the repository. Comments and string literals are stripped before pattern matching unless stated.

## 1. Include graph

Method: every `#include "..."` (comments stripped) resolved against the includer's directory, then `xrRazom/`, then `src/xrGame/` (vcxproj has `..` as include dir); only targets inside xrRazom count. One edge per (includer, included) pair. Total resolved edges: 1123. Quoted includes that do not resolve into xrRazom (engine/PCH headers) are excluded.

### 1a. Folder matrix (rows = includer folder, cols = included folder, cell = edges)

| from \ to | ai | core | mirror | net | player | sync | ui | row total |
|---|---|---|---|---|---|---|---|---|
| ai | 2 | 4 | 1 | 4 | 0 | 2 | 0 | 13 |
| core | 0 | 10 | 0 | 4 | 1 | 3 | 0 | 18 |
| mirror | 3 | 12 | 9 | 8 | 4 | 16 | 0 | 52 |
| net | 2 | 52 | 8 | 117 | 28 | 200 | 0 | 407 |
| player | 3 | 13 | 3 | 11 | 23 | 30 | 0 | 83 |
| sync | 10 | 137 | 5 | 112 | 27 | 247 | 0 | 538 |
| ui | 0 | 5 | 1 | 3 | 0 | 3 | 0 | 12 |

### 1b. Top 25 headers by fan-in

| header | total | .cpp includers | .h includers |
|---|---|---|---|
| core/xrr_buf.h | 88 | 75 | 13 |
| net/xrr_net_manager.h | 88 | 88 | 0 |
| net/xrr_net_rpc.h | 74 | 59 | 15 |
| core/xrr_engine_bridge.h | 66 | 65 | 1 |
| core/xrr_lua_call.h | 42 | 41 | 1 |
| sync/xrr_entity_release.h | 31 | 31 | 0 |
| sync/xrr_possession.h | 23 | 23 | 0 |
| player/xrr_player_manager.h | 21 | 20 | 1 |
| sync/xrr_item_facts_host.h | 16 | 16 | 0 |
| mirror/xrr_mirror_registry.h | 15 | 13 | 2 |
| sync/xrr_container_sync.h | 15 | 15 | 0 |
| sync/xrr_item_facts.h | 15 | 13 | 2 |
| sync/xrr_item_se_data.h | 15 | 15 | 0 |
| sync/xrr_item_snapshot.h | 15 | 13 | 2 |
| sync/xrr_pda_sync.h | 15 | 15 | 0 |
| sync/xrr_mirror_map.h | 14 | 14 | 0 |
| sync/xrr_world_rows.h | 14 | 14 | 0 |
| core/xrr_id_space.h | 13 | 13 | 0 |
| net/xrr_transport.h | 13 | 8 | 5 |
| sync/xrr_pstor_serialize.h | 13 | 13 | 0 |
| sync/xrr_world_seed.h | 13 | 13 | 0 |
| player/xrr_peer_data.h | 12 | 9 | 3 |
| player/xrr_player_sync.h | 12 | 12 | 0 |
| ai/xrr_ai_broadcast.h | 11 | 9 | 2 |
| sync/xrr_physics_sync.h | 11 | 10 | 1 |

### 1c. Top 25 .cpp by fan-out (distinct xrRazom files included)

| file | fan-out |
|---|---|
| net/xrr_net_manager.cpp | 60 |
| net/xrr_net_rpc.cpp | 44 |
| net/xrr_net_script.cpp | 43 |
| net/xrr_net_level_change.cpp | 33 |
| net/xrr_rpc_join.cpp | 32 |
| sync/xrr_alife_send.cpp | 27 |
| sync/xrr_join_sync.cpp | 25 |
| net/xrr_rpc_player_sync.cpp | 23 |
| net/xrr_rpc_npc_trade.cpp | 20 |
| sync/xrr_possession.cpp | 19 |
| mirror/xrr_mirror_registry.cpp | 17 |
| mirror/xrr_mirror_spawn.cpp | 16 |
| net/xrr_rpc_alife.cpp | 16 |
| net/xrr_rpc_pda.cpp | 15 |
| player/xrr_peer_proxy.cpp | 15 |
| player/xrr_player_sync.cpp | 15 |
| net/xrr_item_intent_send.cpp | 14 |
| net/xrr_net_send_level.cpp | 14 |
| net/xrr_rpc_world.cpp | 14 |
| sync/xrr_container_intent.cpp | 14 |
| sync/xrr_container_sync.cpp | 13 |
| sync/xrr_creation_rows.cpp | 13 |
| sync/xrr_trade_sync.cpp | 13 |
| sync/xrr_world_seed.cpp | 13 |
| player/xrr_player_manager.cpp | 12 |

### 1d. Include cycles among headers (SCCs of size > 1, header-only subgraph)

No header cycles (0 SCCs of size > 1).
Header self-includes: none

### 1e. Includers of net/xrr_net_manager.h

Headers directly including it: 0
.cpp directly including it: 88 of 118
Headers reaching it only transitively via header includes: 0
.cpp reaching it directly or via headers: 88

### 1f. Includers of net/xrr_net_rpc.h and net/xrr_transport.h

- `net/xrr_net_rpc.h`: headers directly including: 15 -> ai/xrr_ai_broadcast.h, mirror/xrr_mirror_helpers.h, net/xrr_host_transition.h, net/xrr_link.h, net/xrr_net_level_change.h, net/xrr_net_manager.h, net/xrr_rpc_join.h, net/xrr_rpc_npc_trade.h, net/xrr_rpc_pda.h, net/xrr_rpc_player_sync.h, net/xrr_rpc_world.h, net/xrr_world_entry.h, sync/xrr_join_chunk.h, sync/xrr_lua_string_list.h, sync/xrr_wounded.h; .cpp directly including: 59; .cpp reaching it (direct or via headers): 93; headers reaching it transitively (incl. direct): 15
- `net/xrr_transport.h`: headers directly including: 5 -> net/xrr_net_handshake.h, net/xrr_net_health.h, net/xrr_net_manager.h, net/xrr_net_rpc.h, net/xrr_net_sockets.h; .cpp directly including: 8; .cpp reaching it (direct or via headers): 96; headers reaching it transitively (incl. direct): 19

Transitive header sets:
- `net/xrr_net_rpc.h`: ai/xrr_ai_broadcast.h, mirror/xrr_mirror_helpers.h, net/xrr_host_transition.h, net/xrr_link.h, net/xrr_net_level_change.h, net/xrr_net_manager.h, net/xrr_rpc_join.h, net/xrr_rpc_npc_trade.h, net/xrr_rpc_pda.h, net/xrr_rpc_player_sync.h, net/xrr_rpc_world.h, net/xrr_world_entry.h, sync/xrr_join_chunk.h, sync/xrr_lua_string_list.h, sync/xrr_wounded.h
- `net/xrr_transport.h`: ai/xrr_ai_broadcast.h, mirror/xrr_mirror_helpers.h, net/xrr_host_transition.h, net/xrr_link.h, net/xrr_net_handshake.h, net/xrr_net_health.h, net/xrr_net_level_change.h, net/xrr_net_manager.h, net/xrr_net_rpc.h, net/xrr_net_sockets.h, net/xrr_rpc_join.h, net/xrr_rpc_npc_trade.h, net/xrr_rpc_pda.h, net/xrr_rpc_player_sync.h, net/xrr_rpc_world.h, net/xrr_world_entry.h, sync/xrr_join_chunk.h, sync/xrr_lua_string_list.h, sync/xrr_wounded.h

`net/xrr_net_rpc.h` direct includes matching steam/gns: none
`net/xrr_transport.h` direct includes matching steam/gns: ['steam/steam_api_common.h', 'steam/isteamnetworkingsockets.h', 'steam/isteamnetworkingutils.h', 'steam/isteamnetworkingmessages.h']

## 2. Manager usage profile

Method: in each file (except net/xrr_net_manager.cpp) count `<var>-><method>`/`<var>.<method>` for every identifier declared as `XrrNetManager*`/`&` (incl. `auto x = XrrNetManager::get()`), plus `XrrNetManager::get()->m`, `::instance()->m`, and `<helper>()->m` for functions returning `XrrNetManager*`. Heuristic: variable names are matched file-wide (same-name non-manager variables in one file would be miscounted); only the first member after the pointer is counted (`mgr->get_player_manager()->x` counts `get_player_manager`). Accesses through other expressions are not covered.

Variable names found (name: number of files declaring it): `mgr`: 117, `XrrNetManager`: 1, `s_instance`: 1, `s`: 1, `m`: 1, `nm`: 1, `net`: 1, `m_mgr`: 1

Functions returning XrrNetManager* (name: decl/def count): `host_session` (3), `instance` (1), `get` (1), `M` (1), `lua_XrrNet` (1), `hosting_in_level` (1)

Total manager member accesses counted: 1506 in 82 files. Files mentioning `XrrNetManager`: 122.

### Per-folder totals by category

| folder | role/session | send/routing | sub-object | lua_state | other | total | files using |
|---|---|---|---|---|---|---|---|
| ai | 4 | 3 | 7 | 0 | 1 | 15 | 1 |
| core | 2 | 2 | 2 | 0 | 5 | 11 | 2 |
| mirror | 26 | 0 | 29 | 0 | 14 | 69 | 3 |
| net | 177 | 91 | 192 | 3 | 76 | 539 | 15 |
| player | 29 | 11 | 50 | 0 | 11 | 101 | 5 |
| sync | 410 | 156 | 154 | 6 | 42 | 768 | 53 |
| ui | 2 | 0 | 1 | 0 | 0 | 3 | 3 |
| ALL | 650 | 263 | 435 | 9 | 149 | 1506 | 82 |

### Top 30 files by manager calls

| file | total | role/session | send/routing | sub-object | lua_state | other |
|---|---|---|---|---|---|---|
| net/xrr_rpc_player_sync.cpp | 87 | 26 | 12 | 40 | 0 | 9 |
| net/xrr_item_intent_send.cpp | 67 | 44 | 16 | 1 | 0 | 6 |
| net/xrr_net_level_change.cpp | 67 | 15 | 3 | 30 | 1 | 18 |
| sync/xrr_alife_send.cpp | 61 | 23 | 11 | 25 | 1 | 1 |
| net/xrr_rpc_world.cpp | 60 | 27 | 25 | 5 | 1 | 2 |
| net/xrr_rpc_join.cpp | 57 | 16 | 6 | 27 | 1 | 7 |
| net/xrr_net_script.cpp | 54 | 14 | 0 | 30 | 0 | 10 |
| mirror/xrr_mirror_registry.cpp | 47 | 21 | 0 | 12 | 0 | 14 |
| sync/xrr_vehicle_sync.cpp | 46 | 24 | 9 | 8 | 0 | 5 |
| sync/xrr_disguise_sync.cpp | 42 | 19 | 9 | 13 | 0 | 1 |
| sync/xrr_wounded.cpp | 40 | 16 | 7 | 7 | 0 | 10 |
| sync/xrr_possession.cpp | 39 | 16 | 0 | 23 | 0 | 0 |
| player/xrr_peer_proxy.cpp | 37 | 7 | 0 | 24 | 0 | 6 |
| sync/xrr_pda_sync.cpp | 37 | 28 | 9 | 0 | 0 | 0 |
| player/xrr_player_sync.cpp | 35 | 17 | 10 | 4 | 0 | 4 |
| sync/xrr_container_intent.cpp | 35 | 27 | 7 | 0 | 0 | 1 |
| sync/xrr_relation_sync.cpp | 33 | 15 | 5 | 12 | 0 | 1 |
| sync/xrr_npc_lock.cpp | 29 | 23 | 5 | 0 | 1 | 0 |
| sync/xrr_rename_sync.cpp | 29 | 9 | 3 | 7 | 1 | 9 |
| sync/xrr_peer_report.cpp | 27 | 13 | 9 | 5 | 0 | 0 |
| net/xrr_rpc_npc_trade.cpp | 25 | 11 | 4 | 10 | 0 | 0 |
| net/xrr_rpc_npc_hit.cpp | 23 | 8 | 5 | 7 | 0 | 3 |
| net/xrr_net_rpc.cpp | 22 | 12 | 1 | 5 | 0 | 4 |
| sync/xrr_map_mark_sync.cpp | 22 | 12 | 7 | 2 | 0 | 1 |
| net/xrr_rpc_alife.cpp | 19 | 0 | 0 | 18 | 0 | 1 |
| net/xrr_rpc_monster_ability.cpp | 19 | 4 | 2 | 13 | 0 | 0 |
| sync/xrr_corpse_sync.cpp | 18 | 5 | 3 | 9 | 0 | 1 |
| sync/xrr_item_facts_host.cpp | 18 | 4 | 8 | 6 | 0 | 0 |
| net/xrr_rpc_pda.cpp | 17 | 0 | 14 | 1 | 0 | 2 |
| sync/xrr_artifact_sync.cpp | 17 | 8 | 6 | 2 | 0 | 1 |

### Global histogram: method -> call count

| method | category | calls | files |
|---|---|---|---|
| is_host | role/session | 425 | 70 |
| is_session_active | role/session | 161 | 53 |
| dummies | sub-object | 138 | 36 |
| get_player_manager | sub-object | 111 | 33 |
| send_to_host_reliable | send/routing | 65 | 29 |
| peer_db | sub-object | 61 | 14 |
| get_my_snetid | other | 56 | 27 |
| send_rpc_all | send/routing | 54 | 24 |
| mirrors | sub-object | 53 | 14 |
| has_active_peers | role/session | 40 | 22 |
| send_rpc_to | send/routing | 37 | 17 |
| phys_broadcast | sub-object | 24 | 9 |
| send_rpc_to_conn | send/routing | 21 | 12 |
| send_up_or_fanout | send/routing | 18 | 8 |
| get_nickname | other | 14 | 9 |
| pending_restore | sub-object | 13 | 6 |
| route_any_to_any | send/routing | 13 | 7 |
| queue_join_notice | other | 12 | 2 |
| send_rpc_world | send/routing | 12 | 8 |
| send_rpc_all_unreliable | send/routing | 11 | 7 |
| ai_broadcast | sub-object | 10 | 6 |
| online_bulk | sub-object | 10 | 2 |
| lua_state | lua_state | 9 | 9 |
| is_game_loaded | role/session | 9 | 5 |
| is_connected_to_host | role/session | 8 | 6 |
| corpse_broadcast | sub-object | 8 | 3 |
| pending_join | sub-object | 7 | 2 |
| relay_raw_reliable_except | send/routing | 7 | 4 |
| send_to_host_unreliable | send/routing | 6 | 5 |
| set_host_directed_level_change | other | 5 | 2 |
| send_rpc_all_except | send/routing | 5 | 4 |
| send_rpc_all_incl_joining | send/routing | 5 | 4 |
| peer_chain_window | other | 4 | 3 |
| reset_level_state | other | 4 | 3 |
| relay_player_state_to_all_except | send/routing | 4 | 3 |
| set_nickname | other | 3 | 2 |
| is_join_complete | role/session | 3 | 2 |
| release_player_dummy | other | 3 | 2 |
| sched_peer_views | other | 3 | 1 |
| request_session_reset | other | 3 | 2 |
| set_game_loaded | other | 3 | 2 |
| will_host | other | 3 | 3 |
| send_rpc_to_conn_unreliable | send/routing | 2 | 2 |
| send_peer_load_last_save_request | other | 2 | 2 |
| host_directed_level_change | other | 2 | 2 |
| set_pending_error | other | 2 | 1 |
| stamp_peer_save_load_cooldown | other | 2 | 1 |
| host_broadcast_settling | role/session | 2 | 2 |
| ready_conns | send/routing | 2 | 2 |
| note_actor_shot | other | 1 | 1 |
| set_draw_player_marks | other | 1 | 1 |
| on_level_objects_removed | other | 1 | 1 |
| friendly_fire | other | 1 | 1 |
| update | other | 1 | 1 |
| tick | other | 1 | 1 |
| on_local_actor_net_spawned | other | 1 | 1 |
| world_sync_ready | role/session | 1 | 1 |
| shroud_release | other | 1 | 1 |
| broadcast_game_saved | other | 1 | 1 |
| send_peer_quicksave_request | other | 1 | 1 |
| max_players | other | 1 | 1 |
| on_host_level_change | other | 1 | 1 |
| session_reset_pending | other | 1 | 1 |
| requeue_superseded_boot | other | 1 | 1 |
| poll_boot_message | other | 1 | 1 |
| pump_join_flow | other | 1 | 1 |
| check_peer_save_load_cooldown | other | 1 | 1 |
| has_peer_data_lua | other | 1 | 1 |
| any_peer_proxy_beyond | other | 1 | 1 |
| rpc_sleep_request | other | 1 | 1 |
| rpc_sleep_begin | other | 1 | 1 |
| size | other | 1 | 1 |
| begin | other | 1 | 1 |
| is_listening | role/session | 1 | 1 |
| set_pending_join_steam64 | other | 1 | 1 |
| register_player_dummy | other | 1 | 1 |
| send_rpc_world_to_conn | send/routing | 1 | 1 |
| peer_live_sent | other | 1 | 1 |
| send_peer_goodwill | other | 1 | 1 |
| close_peer_conn | other | 1 | 1 |

## 3. Singleton reach

### `XrrNetManager::get(` occurrences per folder

| folder | occurrences | files |
|---|---|---|
| ai | 2 | 1 |
| core | 6 | 2 |
| mirror | 43 | 3 |
| net | 131 | 13 |
| player | 15 | 4 |
| sync | 249 | 51 |
| ui | 3 | 3 |
| ALL | 449 | 77 |

Also `XrrNetManager::instance(` occurrences: 4

Distinct functions (brace-matching heuristic, section 7) containing at least one `XrrNetManager::get(`; occurrences outside any detected function body are lumped as one pseudo-function per file:

| folder | functions with get() |
|---|---|
| ai | 2 |
| core | 6 |
| mirror | 42 |
| net | 107 |
| player | 13 |
| sync | 248 |
| ui | 3 |
| ALL | 421 |

Functions/declarations taking `XrrNetManager*`/`&` as a parameter (regex: `XrrNetManager [*&] [name] [= default]` directly followed by `,` or `)`; .cpp and .h separately):

| folder | in .cpp | in .h |
|---|---|---|
| ai | 5 | 5 |
| core | 0 | 0 |
| mirror | 5 | 3 |
| net | 99 | 54 |
| player | 29 | 16 |
| sync | 136 | 66 |
| ui | 0 | 0 |
| ALL | 274 | 144 |

Top files by such parameters: net/xrr_rpc_world.cpp (20), net/xrr_item_intent_send.cpp (18), sync/xrr_peer_report.cpp (18), sync/xrr_vehicle_sync.cpp (18), net/xrr_rpc_world.h (17), net/xrr_net_script.cpp (13), net/xrr_rpc_pda.cpp (13), net/xrr_rpc_pda.h (13), sync/xrr_disguise_sync.cpp (13), net/xrr_rpc_player_sync.cpp (12), player/xrr_peer_proxy.cpp (12), player/xrr_player_sync.cpp (11), sync/xrr_peer_report.h (10), net/xrr_net_level_change.cpp (9), net/xrr_net_level_change.h (9)

### Zero-arg reference-returning accessors `Type& xrr_name()`

Found 6 accessors named `xrr_*`. Call sites = textual `name()` matches in scope minus the definition/declaration matches (approximate).

| accessor | returns @ defined in | approx call sites | files matching | per folder |
|---|---|---|---|---|
| xrr_world_entry | XrrWorldEntry@net/xrr_rpc_join.cpp; XrrWorldEntry@net/xrr_world_entry.h | 89 | 11 | {'mirror': 2, 'net': 86, 'sync': 3} |
| xrr_host_transition | XrrHostTransition@net/xrr_host_transition.h; XrrHostTransition@net/xrr_net_level_change.cpp | 23 | 5 | {'net': 25} |
| xrr_host_clock | XrrHostClock@net/xrr_host_clock.h | 12 | 5 | {'net': 2, 'sync': 11} |
| xrr_player_sync_state | XrrPlayerSyncState@player/xrr_player_sync.cpp; XrrPlayerSyncState@player/xrr_player_sync.h | 6 | 4 | {'net': 6, 'player': 2} |
| xrr_tags | xr_vector<XrrTag>@sync/xrr_tag_sync.h | 2 | 3 | {'sync': 2, 'ui': 1} |
| xrr_chat_lines | xr_vector<XrrChatLine>@sync/xrr_chat.cpp; xr_vector<XrrChatLine>@sync/xrr_chat.h | 1 | 3 | {'sync': 2, 'ui': 1} |

Zero-arg ref-returning accessors without the `xrr_` prefix: 12 found. First 60: `ai_broadcast` (XrrAiBroadcast@net/xrr_net_manager.h); `corpse_broadcast` (XrrCorpseBroadcast@net/xrr_net_manager.h); `dummies` (XrrPlayerDummyRegistry@net/xrr_net_manager.h); `ids` (std::unordered_set<u16>@player/xrr_player_dummy_registry.h); `mirrors` (MirrorRegistry@net/xrr_net_manager.h); `online_bulk` (OnlineBulkAccumulator@net/xrr_net_manager.h); `peer_db` (XrrPeerDb@net/xrr_net_manager.h); `peers` (xr_vector<PeerInfo>@player/xrr_player_manager.h); `pending_join` (XrrPendingJoin@net/xrr_net_manager.h); `pending_restore` (XrrPendingRestore@net/xrr_net_manager.h); `phys_broadcast` (XrrPhysBroadcast@net/xrr_net_manager.h); `sched_peer_views` (xr_vector<PeerView>@net/xrr_net_manager.h)

## 4. Bridge surface (core/xrr_engine_bridge.h)

Declared functions parsed: 276; unique names: 276; unparsed statements: 10: struct XrrCommunityGoodwillChangeScope { XrrCommunityGoodwillChangeScope() { xrr_change_goodwill_enter() || } ~XrrCommunityGoodwillChangeScope() { xrr_change_goodwill_leave() || } XrrCommunityGoodwillChangeScope(const XrrCommunityGoodwillChangeScope&) = delete || XrrCommunityGoodwillChangeScope& operator=(const XrrCommunityGoodwillChangeScope&) = delete || struct XrrOwnGoodwillScope { XrrOwnGoodwillScope() { xrr_own_goodwill_enter() || } ~XrrOwnGoodwillScope() { xrr_own_goodwill_leave() || } XrrOwnGoodwillScope(const XrrOwnGoodwillScope&) = delete || XrrOwnGoodwillScope& operator=(const XrrOwnGoodwillScope&) = delete || class XrrTimeSyncApplyGuard { public: XrrTimeSyncApplyGuard() || ~XrrTimeSyncApplyGuard(). Header lines: 973.

Method: bridge functions = every `xrr_*` function declaration in the header (comments stripped, split on `;`). Class by return type + name prefix. Definition file = .cpp inside xrRazom with a brace-matched function whose unqualified name equals the bridge name (heuristic extractor, section 7). Engine call sites = textual `name(` occurrences in .cpp/.h/.hpp/.inl/.c files under `src/` outside `src/xrGame/xrRazom/` (comments/strings stripped; references without `(` are missed).

| class | functions | engine call sites | with zero engine call sites |
|---|---|---|---|
| other (non-bool) | 94 | 107 | 20 |
| xrr_on_* hook | 82 | 114 | 0 |
| other bool query | 53 | 141 | 2 |
| xrr_send_/relay_/broadcast_* | 25 | 45 | 3 |
| bool xrr_is_* | 18 | 103 | 2 |
| xrr_route_* | 4 | 6 | 0 |
| TOTAL | 276 | 516 | 27 |

### Definition-file histogram (bridge functions defined per .cpp)

| definition .cpp | bridge functions |
|---|---|
| mirror/xrr_mirror_registry.cpp | 45 |
| net/xrr_item_intent_send.cpp | 15 |
| net/xrr_time_authority.cpp | 12 |
| sync/xrr_alife_send.cpp | 12 |
| sync/xrr_wounded.cpp | 10 |
| mirror/xrr_mirror_apply.cpp | 10 |
| sync/xrr_relation_sync.cpp | 9 |
| sync/xrr_container_intent.cpp | 9 |
| sync/xrr_npc_lock.cpp | 9 |
| net/xrr_net_level_change.cpp | 8 |
| sync/xrr_heli_sync.cpp | 7 |
| sync/xrr_item_facts_host.cpp | 7 |
| sync/xrr_vehicle_sync.cpp | 7 |
| sync/xrr_artifact_sync.cpp | 6 |
| net/xrr_rpc_monster_ability.cpp | 6 |
| sync/xrr_entity_release.cpp | 6 |
| net/xrr_net_manager.cpp | 5 |
| sync/xrr_mounted_gun_sync.cpp | 5 |
| sync/xrr_destroyable_sync.cpp | 4 |
| sync/xrr_alife_teleport.cpp | 3 |
| sync/xrr_world_objects.cpp | 3 |
| core/xrr_script_rewrite.cpp | 3 |
| sync/xrr_physics_sync.cpp | 3 |
| player/xrr_player_sync.cpp | 3 |
| ui/xrr_nameplates.cpp | 3 |
| net/xrr_rpc_world.cpp | 3 |
| sync/xrr_pda_sync.cpp | 3 |
| net/xrr_rpc_npc_hit.cpp | 3 |
| sync/xrr_grenade_send.cpp | 3 |
| sync/xrr_telekinesis_sync.cpp | 3 |
| player/xrr_peer_avatar.cpp | 2 |
| sync/xrr_corpse_sync.cpp | 2 |
| sync/xrr_map_mark_sync.cpp | 2 |
| sync/xrr_news_i18n.cpp | 2 |
| sync/xrr_trade_sync.cpp | 2 |
| sync/xrr_npc_info_sync.cpp | 2 |
| net/xrr_rpc_join.cpp | 2 |
| sync/xrr_container_sync.cpp | 2 |
| sync/xrr_zone_state_sync.cpp | 2 |
| sync/xrr_world_rows.cpp | 2 |
| ui/xrr_wounded_render.cpp | 2 |
| sync/xrr_tag_sync.cpp | 2 |
| sync/xrr_chat.cpp | 1 |
| core/xrr_id_space.cpp | 1 |
| ui/xrr_message_box_bridge.cpp | 1 |
| mirror/xrr_mirror_stalker.cpp | 1 |
| net/xrr_net_handshake.cpp | 1 |
| net/xrr_transport.cpp | 1 |
| sync/xrr_possession.cpp | 1 |
| sync/xrr_creation_rows.cpp | 1 |
| sync/xrr_squad_rows.cpp | 1 |
| sync/xrr_sound_send.cpp | 1 |
| ai/xrr_ai_broadcast.cpp | 1 |
| sync/xrr_npc_use.cpp | 1 |
| ui/xrr_chat_render.cpp | 1 |
| net/xrr_net_health.cpp | 1 |
| ui/xrr_tag_render.cpp | 1 |
| net/xrr_net_script.cpp | 1 |
| net/xrr_rpc_player_sync.cpp | 1 |
| sync/xrr_wounded_view.cpp | 1 |

Bridge functions with no definition found by the extractor: 9: xrr_arena_walkin_active, xrr_force_break_object, xrr_force_clear_override_animation, xrr_force_destroy_object, xrr_force_explode_object, xrr_force_kill_lamp, xrr_hide_explosive_object, xrr_is_explosive_item, xrr_net_unpause_for_multiplayer
Bridge functions defined in more than one file: none

### Top 40 bridge functions by engine call sites

| function | class | returns | defined in | engine call sites | engine files |
|---|---|---|---|---|---|
| xrr_peer_world | other bool query | bool | mirror/xrr_mirror_registry.cpp | 30 | 14 |
| xrr_is_player_dummy | bool xrr_is_* | bool | mirror/xrr_mirror_registry.cpp | 29 | 20 |
| xrr_session_active | other bool query | bool | mirror/xrr_mirror_registry.cpp | 22 | 16 |
| xrr_is_peer_session | bool xrr_is_* | bool | mirror/xrr_mirror_registry.cpp | 15 | 11 |
| xrr_peer_world_live | other bool query | bool | mirror/xrr_mirror_registry.cpp | 14 | 8 |
| xrr_is_mirror_heli | bool xrr_is_* | bool | sync/xrr_heli_sync.cpp | 13 | 3 |
| xrr_is_remote_authored | bool xrr_is_* | bool | mirror/xrr_mirror_registry.cpp | 13 | 9 |
| xrr_send_monster_ability_effect | xrr_send_/relay_/broadcast_* | void | net/xrr_rpc_monster_ability.cpp | 10 | 4 |
| xrr_is_player_downed | bool xrr_is_* | bool | sync/xrr_wounded.cpp | 8 | 2 |
| xrr_client_alife_create_blocked | other bool query | bool | mirror/xrr_mirror_registry.cpp | 7 | 1 |
| xrr_is_host | bool xrr_is_* | bool | mirror/xrr_mirror_registry.cpp | 6 | 6 |
| xrr_nearest_actor_distance | other (non-bool) | float | mirror/xrr_mirror_registry.cpp | 5 | 3 |
| xrr_nearest_peer_dist_sq | other (non-bool) | float | mirror/xrr_mirror_registry.cpp | 5 | 5 |
| xrr_on_alife_squad_changed | xrr_on_* hook | void | sync/xrr_squad_rows.cpp | 5 | 1 |
| xrr_send_peer_destroyable_hit | xrr_send_/relay_/broadcast_* | bool | sync/xrr_destroyable_sync.cpp | 5 | 5 |
| xrr_wounded_rescue_locks_input | other bool query | bool | sync/xrr_wounded.cpp | 5 | 2 |
| xrr_is_remote_actor | bool xrr_is_* | bool | mirror/xrr_mirror_registry.cpp | 4 | 4 |
| xrr_is_remote_authored_or_corpse | bool xrr_is_* | bool | mirror/xrr_mirror_registry.cpp | 4 | 3 |
| xrr_on_weapon_addon_detached | xrr_on_* hook | void | net/xrr_item_intent_send.cpp | 4 | 2 |
| xrr_pick_player_target | other (non-bool) | const CEntityAlive* | mirror/xrr_mirror_registry.cpp | 4 | 4 |
| xrr_reveal_keepalive | other (non-bool) | void | sync/xrr_artifact_sync.cpp | 4 | 3 |
| xrr_arena_walkin_active | other bool query | bool | ? | 3 | 2 |
| xrr_broadcast_monster_ability_effect | xrr_send_/relay_/broadcast_* | void | net/xrr_rpc_monster_ability.cpp | 3 | 3 |
| xrr_find_nearest_proxy | other (non-bool) | CEntityAlive* | mirror/xrr_mirror_registry.cpp | 3 | 1 |
| xrr_has_active_peers | other bool query | bool | mirror/xrr_mirror_registry.cpp | 3 | 3 |
| xrr_map_mark_forward | other bool query | bool | sync/xrr_map_mark_sync.cpp | 3 | 1 |
| xrr_mirror_stalker_update_cl | other (non-bool) | void | mirror/xrr_mirror_stalker.cpp | 3 | 2 |
| xrr_note_client_alife_create | other (non-bool) | CSE_Abstract* | sync/xrr_container_intent.cpp | 3 | 1 |
| xrr_on_actor_item_place_changed | xrr_on_* hook | void | net/xrr_item_intent_send.cpp | 3 | 1 |
| xrr_on_destroyable_destroyed | xrr_on_* hook | void | sync/xrr_destroyable_sync.cpp | 3 | 3 |
| xrr_on_item_ammo_set | xrr_on_* hook | void | net/xrr_item_intent_send.cpp | 3 | 3 |
| xrr_on_map_mark_applied | xrr_on_* hook | void | sync/xrr_map_mark_sync.cpp | 3 | 1 |
| xrr_peer_wants_crow_id | other bool query | bool | mirror/xrr_mirror_registry.cpp | 3 | 3 |
| xrr_send_local_weapon_state_edge | xrr_send_/relay_/broadcast_* | void | net/xrr_rpc_player_sync.cpp | 3 | 3 |
| xrr_send_npc_script_anim | xrr_send_/relay_/broadcast_* | void | sync/xrr_alife_send.cpp | 3 | 2 |
| xrr_tele_on_activate | other (non-bool) | void | sync/xrr_telekinesis_sync.cpp | 3 | 2 |
| xrr_tele_on_fire_t | other (non-bool) | void | sync/xrr_telekinesis_sync.cpp | 3 | 2 |
| xrr_vehicle_on_car_damage | other (non-bool) | void | sync/xrr_vehicle_sync.cpp | 3 | 3 |
| xrr_any_player_sees | other bool query | bool | mirror/xrr_mirror_registry.cpp | 2 | 2 |
| xrr_debug_goodwill_write | other (non-bool) | void | sync/xrr_relation_sync.cpp | 2 | 1 |

### Bridge functions with ZERO engine call sites

| function | class | defined in |
|---|---|---|
| xrr_apply_clock_delta_ms | other (non-bool) | net/xrr_time_authority.cpp |
| xrr_apply_time_factor | other (non-bool) | net/xrr_time_authority.cpp |
| xrr_arm_host_menu_block | other (non-bool) | net/xrr_net_manager.cpp |
| xrr_change_goodwill_enter | other (non-bool) | sync/xrr_relation_sync.cpp |
| xrr_change_goodwill_leave | other (non-bool) | sync/xrr_relation_sync.cpp |
| xrr_crow_set_clear | other (non-bool) | mirror/xrr_mirror_registry.cpp |
| xrr_crow_set_rebuild | other (non-bool) | mirror/xrr_mirror_registry.cpp |
| xrr_friendly_fire | other bool query | mirror/xrr_mirror_registry.cpp |
| xrr_game_time_now_ms | other (non-bool) | net/xrr_time_authority.cpp |
| xrr_is_host_owned_entity | bool xrr_is_* | sync/xrr_entity_release.cpp |
| xrr_is_host_squad_se | bool xrr_is_* | mirror/xrr_mirror_registry.cpp |
| xrr_mark_phys_explosion | other (non-bool) | sync/xrr_physics_sync.cpp |
| xrr_nameplates_reset | other (non-bool) | ui/xrr_nameplates.cpp |
| xrr_nameplates_set_show | other (non-bool) | ui/xrr_nameplates.cpp |
| xrr_own_goodwill_enter | other (non-bool) | sync/xrr_relation_sync.cpp |
| xrr_own_goodwill_leave | other (non-bool) | sync/xrr_relation_sync.cpp |
| xrr_relay_npc_hit_to_peer | xrr_send_/relay_/broadcast_* | net/xrr_rpc_npc_hit.cpp |
| xrr_rewrite_file_keys | other (non-bool) | core/xrr_script_rewrite.cpp |
| xrr_send_monster_control_edge | xrr_send_/relay_/broadcast_* | mirror/xrr_mirror_apply.cpp |
| xrr_send_peer_actor_hit | xrr_send_/relay_/broadcast_* | net/xrr_rpc_npc_hit.cpp |
| xrr_set_client_alife_create_gate | other (non-bool) | mirror/xrr_mirror_registry.cpp |
| xrr_set_peer_dialog_active | other (non-bool) | net/xrr_net_manager.cpp |
| xrr_time_advance_arm | other (non-bool) | net/xrr_time_authority.cpp |
| xrr_time_advance_disarm | other (non-bool) | net/xrr_time_authority.cpp |
| xrr_time_advance_host_apply | other bool query | net/xrr_time_authority.cpp |
| xrr_time_authority_reset | other (non-bool) | net/xrr_time_authority.cpp |
| xrr_wounded_render_destroy | other (non-bool) | ui/xrr_wounded_render.cpp |

## 5. Engine side (files under src/ outside src/xrGame/xrRazom/)

Engine-side source files scanned: 6163. Files including `xrr_engine_bridge.h`: 154.
Total `xrr_*(` call-like occurrences in engine files: 636 in 175 files; of these, call sites of names declared in the bridge header: 516.
`xrr_*(` names used in engine files but NOT declared in the bridge header: {'xrr_steam_init': 1, 'xrr_net_global_init': 1, 'xrr_net_global_shutdown': 2, 'xrr_steam_shutdown': 1, 'xrr_device_torso_motion': 2, 'xrr_full_body_motion': 3, 'xrr_torso_pitch_active': 3, 'xrr_play_torso_overlay': 2, 'xrr_stop_torso_overlay': 4, 'xrr_model_yaw': 1, 'xrr_relaxed_torso_motion': 4, 'xrr_relaxed_legs_motion': 2, 'xrr_peer_link_members': 2, 'xrr_peer_unlink_members': 2, 'xrr_gated_create': 1, 'xrr_gated_spawn_item': 1, 'xrr_gated_spawn_item2': 1, 'xrr_gated_spawn_item3': 1, 'xrr_gated_spawn_ammo': 1, 'xrr_gated_spawn_on_level2': 2, 'xrr_gated_spawn_on_level': 1, 'xrr_gated_register': 1, 'xrr_gated_release': 1, 'xrr_gated_teleport': 1, 'xrr_set_attach': 1, 'xrr_engine_to_replay': 2, 'xrr_engine_from_replay': 2, 'xrr_damage_apply': 2, 'xrr_weapon_state': 2, 'xrr_explode': 1, 'xrr_lights_on': 1, 'xrr_is_on': 2, 'xrr_set_lights': 1, 'xrr_wheels': 1, 'xrr_steering_wheels': 1, 'xrr_steering_speed': 1, 'xrr_steer': 1, 'xrr_doors': 1, 'xrr_rpm_share': 1, 'xrr_set_rpm_share': 1, 'xrr_gear': 1, 'xrr_set_gear': 1, 'xrr_settings_on_flag_changed': 1, 'xrr_settings_on_player_name_changed': 1, 'xrr_net_push_stamp': 3, 'xrr_arm_invulnerable': 2, 'xrr_set_last_chance': 1, 'xrr_remote_initiator': 4, 'xrr_mark_remote_initiator': 2, 'xrr_switch_avatar_light': 2, 'xrr_net_start_await_cut': 2, 'xrr_net_start_hold': 2, 'xrr_net_start_world': 2, 'xrr_peer_in_session': 4, 'xrr_peer_block_breaking': 3, 'xrr_split_at': 2, 'xrr_pending_split_bone': 2, 'xrr_health_writable': 3, 'xrr_set_zoom_state': 1, 'xrr_play_reload_sound': 1, 'xrr_id_is_free': 1, 'xrr_id_block_size': 1, 'xrr_id_block_count': 1, 'xrr_id_used_count': 1, 'xrr_id_used_block_top': 1, 'xrr_id_block_used_count': 1, 'xrr_hit_local_actor': 2, 'xrr_clear_override_animation_force': 3, 'xrr_vampire_can_grab': 1, 'xrr_dummy_is_reloading_weapon': 3, 'xrr_control_hit_effector': 1, 'xrr_control_hit_sound': 1, 'xrr_set_detection_factor': 1}
Quoted includes in engine files whose path contains `xrRazom` or `xrr_` (path: count): {'xrRazom/core/xrr_engine_bridge.h': 120, 'xrRazom/net/xrr_net_init.h': 1, 'xrRazom/net/xrr_steam.h': 1, '../../xrRazom/core/xrr_engine_bridge.h': 10, '../../../xrRazom/core/xrr_engine_bridge.h': 18, '../xrRazom/core/xrr_engine_bridge.h': 5, 'xrRazom/player/xrr_peer_avatar.h': 1, '../xrGame/xrRazom/core/xrr_engine_bridge.h': 1}

### Top 30 engine files by `xrr_*(` call count

| file | xrr_ call sites |
|---|---|
| xrGame/alife_simulator_script.cpp | 25 |
| xrGame/Car.h | 17 |
| xrGame/ActorAnimation.cpp | 16 |
| xrGame/alife_online_offline_group.cpp | 16 |
| xrGame/Actor.cpp | 14 |
| xrGame/script_game_object_inventory_owner.cpp | 14 |
| xrGame/console_commands.cpp | 13 |
| xrGame/CustomMonster.cpp | 13 |
| xrGame/Car.cpp | 12 |
| xrGame/PHSkeleton.cpp | 11 |
| xrGame/level_script.cpp | 10 |
| xrGame/ActorInput.cpp | 9 |
| xrGame/enemy_manager.cpp | 9 |
| xrGame/Explosive.cpp | 9 |
| xrGame/Helicopter.cpp | 9 |
| xrGame/map_marks.cpp | 9 |
| xrGame/ai/monsters/poltergeist/poltergeist.cpp | 9 |
| xrGame/ai/stalker/ai_stalker.cpp | 9 |
| xrGame/Helicopter2.cpp | 8 |
| xrGame/Missile.cpp | 8 |
| xrGame/xrServer.h | 8 |
| xrGame/ai/monsters/burer/burer.cpp | 8 |
| xrGame/alife_dynamic_object.cpp | 7 |
| xrGame/alife_update_manager.cpp | 7 |
| xrGame/Level_start.cpp | 7 |
| xrGame/MainMenu.cpp | 7 |
| xrGame/ai/monsters/basemonster/base_monster.cpp | 7 |
| xrGame/Actor.h | 6 |
| xrGame/actor_communication.cpp | 6 |
| xrGame/GamePersistent.cpp | 6 |

### Bridge predicates used in `if (` / `while (` conditions (top 30)

Heuristic: a call counts as 'in a condition' when its line has `if (`/`if(`/`while (` before the call position, or the line starts with `&&`, `||` or `!` (continuation). Multi-line conditions whose call sits on a line without those tokens are missed; ternaries and assignments (`bool b = xrr_...`) are not counted. Predicates = bridge functions returning `bool`.

| predicate | in-condition uses | all call sites |
|---|---|---|
| xrr_peer_world | 29 | 30 |
| xrr_is_player_dummy | 25 | 29 |
| xrr_session_active | 16 | 22 |
| xrr_is_peer_session | 14 | 15 |
| xrr_peer_world_live | 14 | 14 |
| xrr_is_mirror_heli | 12 | 13 |
| xrr_is_remote_authored | 9 | 13 |
| xrr_is_player_downed | 8 | 8 |
| xrr_client_alife_create_blocked | 7 | 7 |
| xrr_wounded_rescue_locks_input | 5 | 5 |
| xrr_send_peer_destroyable_hit | 5 | 5 |
| xrr_is_remote_authored_or_corpse | 4 | 4 |
| xrr_is_host | 4 | 6 |
| xrr_is_remote_actor | 3 | 4 |
| xrr_map_mark_forward | 3 | 3 |
| xrr_peer_online_waits | 2 | 2 |
| xrr_peer_keeps_row_client_data | 2 | 2 |
| xrr_peer_world_build_active | 2 | 2 |
| xrr_device_time_factor_blocked | 2 | 2 |
| xrr_peer_wants_crow_id | 2 | 3 |
| xrr_zone_state_is_remote | 2 | 2 |
| xrr_arena_walkin_active | 2 | 3 |
| xrr_is_peer_explosion | 2 | 2 |
| xrr_has_active_peers | 2 | 3 |
| xrr_route_weapon_unload | 2 | 2 |
| xrr_route_transfer_item | 2 | 2 |
| xrr_any_player_sees | 2 | 2 |
| xrr_npc_talk_allowed | 1 | 1 |
| xrr_relay_mirror_npc_use | 1 | 1 |
| xrr_corpse_drag_capture | 1 | 1 |

Total bool-predicate call sites: 256; counted as in-condition: 218.

## 6. File statics `s_*`

Method: every line (comments stripped) containing the keyword `static`, not `const`/`constexpr`, with an identifier `s_\w+` directly followed by `;`, `=`, `{` or `[` (a following `(` = function, skipped); includes function-local statics, class-static member declarations in headers and out-of-class definitions (a declaration in .h plus its definition in .cpp counts twice). Type buckets from the text between `static` and the name.

Total mutable `static ... s_*` variables: 202 in 49 files.

| bucket | count |
|---|---|
| container | 72 |
| scalar (arith) | 70 |
| other/struct/class/enum | 30 |
| bool | 27 |
| pointer | 3 |

(`scalar (arith)` = arithmetic types other than bool; `pointer` = any type containing `*`; `other` = structs/classes/enums/handles not matched above.)

| file | static s_* count |
|---|---|
| sync/xrr_item_facts_peer.cpp | 19 |
| sync/xrr_item_facts_host.cpp | 10 |
| sync/xrr_npc_lock.cpp | 10 |
| sync/xrr_vehicle_sync.cpp | 10 |
| sync/xrr_possession.cpp | 9 |
| mirror/xrr_mirror_registry.cpp | 8 |
| net/xrr_net_handshake.cpp | 8 |
| net/xrr_rpc_monster_ability.cpp | 8 |
| sync/xrr_artifact_sync.cpp | 8 |
| net/xrr_net_rpc.cpp | 7 |
| net/xrr_net_script.cpp | 6 |
| net/xrr_rpc_world.cpp | 6 |
| sync/xrr_container_sync.cpp | 6 |
| sync/xrr_heli_sync.cpp | 6 |
| sync/xrr_trade_sync.cpp | 6 |
| net/xrr_net_manager.cpp | 5 |
| sync/xrr_container_intent.cpp | 5 |
| sync/xrr_mounted_gun_sync.cpp | 5 |
| net/xrr_item_intent_send.cpp | 4 |
| sync/xrr_corpse_sync.cpp | 4 |
| sync/xrr_physics_sync.cpp | 4 |
| ai/xrr_ai_broadcast.cpp | 3 |
| net/xrr_rpc_join.cpp | 3 |
| net/xrr_rpc_player_sync.cpp | 3 |
| sync/xrr_alife_send.cpp | 3 |
| sync/xrr_alife_teleport.cpp | 3 |
| sync/xrr_destroyable_sync.cpp | 3 |
| sync/xrr_peer_report.cpp | 3 |
| sync/xrr_world_seed.cpp | 3 |
| net/xrr_link.cpp | 2 |

| folder | static s_* |
|---|---|
| ai | 3 |
| core | 0 |
| mirror | 8 |
| net | 57 |
| player | 3 |
| sync | 131 |
| ui | 0 |

Heuristic extra: `s_*` declarations on lines without `static` (anonymous-namespace variables, `T X::s_y = ...` definitions, possible locals/assignments named s_*), .cpp only: 589 in 66 files (NOT included in totals above).

## 7. Size

| folder | files | lines (raw) |
|---|---|---|
| ai | 3 | 1115 |
| core | 13 | 2509 |
| mirror | 11 | 4163 |
| net | 49 | 17485 |
| player | 22 | 5857 |
| sync | 129 | 31431 |
| ui | 6 | 681 |
| ALL | 233 | 63241 |

| folder | non-blank lines after comment stripping (approx) |
|---|---|
| ai | 871 |
| core | 1619 |
| mirror | 3277 |
| net | 13842 |
| player | 4480 |
| sync | 24540 |
| ui | 514 |
| ALL | 49143 |

### 40 largest functions (heuristic)

Heuristic: brace matching over comment-stripped text; a function body is a `{` whose preceding header (since the last `;`, `{`, `}` at the same level; preprocessor lines blanked) contains `)` and does not start with a control keyword; namespace/class/struct bodies are transparent, enum/initializer bodies opaque. Line count = lines from the opening `{` through the closing `}` (header lines before `{` not counted). Lambdas stay inside their enclosing function. Macro-heavy constructs may be mis-parsed.
Functions detected: 2803 (.cpp: 2545, .h: 258).

| lines | file | function | starts at line |
|---|---|---|---|
| 350 | net/xrr_rpc_monster_ability.cpp | xrr_apply_monster_ability_effect | 255 |
| 314 | sync/xrr_possession.cpp | xrr_move_item | 310 |
| 289 | player/xrr_peer_db.cpp | XrrPeerDb::load | 453 |
| 285 | net/xrr_rpc_alife.cpp | xrr_dispatch_alife_msg | 139 |
| 270 | sync/xrr_physics_sync.cpp | XrrPhysBroadcast::on_host_tick | 526 |
| 252 | net/xrr_net_rpc.cpp | XrrRpcDispatcher::dispatch_pending | 1106 |
| 242 | ai/xrr_ai_broadcast.cpp | XrrAiBroadcast::on_host_tick | 704 |
| 220 | net/xrr_net_script.cpp | xrr_script_register | 1214 |
| 190 | sync/xrr_news_i18n.cpp | decompile | 357 |
| 180 | net/xrr_net_level_change.cpp | xrr_level_on_host_save_load | 636 |
| 178 | net/xrr_net_handshake.cpp | xrr_on_hello_received | 450 |
| 173 | mirror/xrr_mirror_apply.cpp | xrr_apply_npc_state_bulk | 564 |
| 170 | net/xrr_net_rpc.cpp | dispatch_typed | 807 |
| 158 | net/xrr_rpc_join.cpp | handle_client_ready | 924 |
| 157 | player/xrr_peer_db.cpp | XrrPeerDb::save | 265 |
| 151 | mirror/xrr_mirror_spawn.cpp | MirrorRegistry::drain_pending_mirror_spawns | 234 |
| 151 | net/xrr_rpc_join.cpp | xrr_dispatch_join_msg | 1174 |
| 147 | player/xrr_peer_avatar.cpp | CXrrPeerAvatar::apply_player_state | 131 |
| 142 | player/xrr_pending_restore.cpp | XrrPendingRestore::try_deferred_equip | 214 |
| 139 | sync/xrr_possession.cpp | xrr_transfer_item | 74 |
| 137 | sync/xrr_corpse_sync.cpp | XrrCorpseBroadcast::on_host_tick | 165 |
| 136 | mirror/xrr_mirror_spawn.cpp | MirrorRegistry::drain_pending_mirror_setups | 808 |
| 136 | net/xrr_rpc_npc_trade.cpp | xrr_handle_container_intent | 107 |
| 136 | sync/xrr_item_snapshot.cpp | XrrItemSnapshot::apply_to | 171 |
| 135 | net/xrr_rpc_join.cpp | handle_load_level | 528 |
| 133 | sync/xrr_alife_send.cpp | xrr_on_object_net_spawn | 234 |
| 132 | net/xrr_net_level_change.cpp | XrrNetManager::on_host_level_change | 486 |
| 132 | player/xrr_player_sync.cpp | xrr_player_sync_tick | 413 |
| 126 | net/xrr_perf_probe.cpp | xrr_probe_frame | 160 |
| 122 | net/xrr_rpc_player_sync.cpp | xrr_handle_inv_item_op | 666 |
| 122 | player/xrr_player_sync.cpp | xrr_player_sync_poll_equipped | 777 |
| 112 | net/xrr_rpc_join.cpp | handle_world_create | 414 |
| 111 | mirror/xrr_device_torso.cpp | XrrDeviceTorso::select_active | 110 |
| 111 | mirror/xrr_mirror_apply.cpp | xrr_handle_monster_control_edge | 842 |
| 110 | sync/xrr_world_rows.cpp | xrr_peer_build_rows | 966 |
| 109 | mirror/xrr_mirror_spawn.cpp | MirrorRegistry::apply_creature_rows | 555 |
| 108 | net/xrr_rpc_player_sync.cpp | handle_player_grenade_throw | 292 |
| 104 | sync/xrr_possession.cpp | xrr_materialize_avatar_inventory | 985 |
| 102 | sync/xrr_join_sync.cpp | tasks | 154 |
| 101 | ai/xrr_ai_broadcast.cpp | XrrAiBroadcast::extract_and_dispatch_global | 597 |

Function-size distribution: median 8, p90 35, p99 126, max 350; functions > 100 lines: 41; > 200: 8.

## 8. Mermaid diagrams

### Folder-level include graph (edge label = include edges; self-edges omitted)

```mermaid
flowchart LR
  ai["ai"]
  core["core"]
  mirror["mirror"]
  net["net"]
  player["player"]
  sync["sync"]
  ui["ui"]
  ai -->|4| core
  ai -->|1| mirror
  ai -->|4| net
  ai -->|2| sync
  core -->|4| net
  core -->|1| player
  core -->|3| sync
  mirror -->|3| ai
  mirror -->|12| core
  mirror -->|8| net
  mirror -->|4| player
  mirror -->|16| sync
  net -->|2| ai
  net -->|52| core
  net -->|8| mirror
  net -->|28| player
  net -->|200| sync
  player -->|3| ai
  player -->|13| core
  player -->|3| mirror
  player -->|11| net
  player -->|30| sync
  sync -->|10| ai
  sync -->|137| core
  sync -->|5| mirror
  sync -->|112| net
  sync -->|27| player
  ui -->|5| core
  ui -->|1| mirror
  ui -->|3| net
  ui -->|3| sync
```

Self-edges (same folder): ai=2, core=10, mirror=9, net=117, player=23, sync=247, ui=0

### Top-20 fan-in headers (node label = header + fan-in; edges = direct includes among these 20)

```mermaid
flowchart LR
  n0["core/xrr_buf.h<br/>fan-in 88"]
  n1["net/xrr_net_manager.h<br/>fan-in 88"]
  n2["net/xrr_net_rpc.h<br/>fan-in 74"]
  n3["core/xrr_engine_bridge.h<br/>fan-in 66"]
  n4["core/xrr_lua_call.h<br/>fan-in 42"]
  n5["sync/xrr_entity_release.h<br/>fan-in 31"]
  n6["sync/xrr_possession.h<br/>fan-in 23"]
  n7["player/xrr_player_manager.h<br/>fan-in 21"]
  n8["sync/xrr_item_facts_host.h<br/>fan-in 16"]
  n9["mirror/xrr_mirror_registry.h<br/>fan-in 15"]
  n10["sync/xrr_container_sync.h<br/>fan-in 15"]
  n11["sync/xrr_item_facts.h<br/>fan-in 15"]
  n12["sync/xrr_item_se_data.h<br/>fan-in 15"]
  n13["sync/xrr_item_snapshot.h<br/>fan-in 15"]
  n14["sync/xrr_pda_sync.h<br/>fan-in 15"]
  n15["sync/xrr_mirror_map.h<br/>fan-in 14"]
  n16["sync/xrr_world_rows.h<br/>fan-in 14"]
  n17["core/xrr_id_space.h<br/>fan-in 13"]
  n18["net/xrr_transport.h<br/>fan-in 13"]
  n19["sync/xrr_pstor_serialize.h<br/>fan-in 13"]
  n1 --> n9
  n1 --> n2
  n1 --> n18
  n1 --> n7
  n2 --> n18
  n7 --> n0
  n8 --> n11
  n11 --> n13
  n19 --> n0
```

