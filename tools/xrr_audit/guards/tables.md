
#### `sync/xrr_alife_send.cpp`

| Function (line) | Guard terms | Direct callers | Context | Facts caller-proven at entry | Own early-return checks | Redundant (caller) | Redundant (definitional) |
|---|---|---|---|---|---|---|---|
| `send_entity_offline` (74) | SESSION | xrr_on_alife_npc_offline | bridge | host,level,mgr,session | - | - | - |
| `send_peer_npc_killed` (128) | ROLE | xrr_on_crow_die, xrr_on_entity_die | bridge | mgr,peer,session | peer | peer | - |
| `xrr_alife_send_artifact_paths` (137) | ROLE,SESSION | lua_world_send_artifact_paths | mixed(callback+lua) | - | host | - | - |
| `xrr_send_npc_script_anim` (175) | NULL,ROLE,SESSION,WORLD |  ; engine: script_game_object2.cpp, stalker_animation_script.cpp | bridge | - | host,mgr,session | - | session |
| `xrr_send_npc_script_anim_clear` (199) | NULL,ROLE,SESSION |  ; engine: stalker_animation_script.cpp | bridge | - | host,mgr,session | - | session |
| `xrr_on_npc_item_attach` (213) | NULL,ROLE,SESSION,WORLD |  ; engine: script_game_object_inventory_owner.cpp | bridge | - | host,level,mgr,session | - | session |
| `xrr_on_object_net_spawn` (234) | NULL,ROLE,SESSION,WORLD |  ; engine: GameObject.cpp | bridge | - | host,mgr,session | - | - |
| `xrr_on_alife_npc_offline` (373) | NULL,ROLE,SESSION,WORLD |  ; engine: alife_switch_manager.cpp | bridge | - | host,level,mgr,session | - | session |
| `xrr_on_alife_npc_online` (390) | NULL,ROLE,SESSION,WORLD |  ; engine: alife_switch_manager.cpp | bridge | - | host,level,mgr,session | - | session |
| `xrr_broadcast_static_released` (433) | NULL,SESSION | xrr_on_alife_entity_release | bridge | host,level,mgr,session | mgr,peers | mgr | - |
| `xrr_peer_build_begin` (458) | ROLE,WORLD |  ; engine: alife_surge_manager.cpp | bridge | - | alife | - | - |
| `xrr_handle_static_released` (510) | WORLD | dispatch_typed | dispatch | mgr | alife | - | - |
| `xrr_on_alife_entity_release` (548) | NULL,ROLE,SESSION,WORLD |  ; engine: alife_simulator_base.cpp | bridge | - | host,level,mgr,session | - | session |
| `xrr_on_entity_die` (593) | NULL,ROLE,SESSION |  ; engine: entity_alive.cpp | bridge | - | mgr,peer,session | - | - |
| `xrr_on_crow_die` (639) | NULL,ROLE,SESSION |  ; engine: ai_crow.cpp | bridge | - | mgr,session | - | - |

#### `sync/xrr_item_facts_host.cpp`

| Function (line) | Guard terms | Direct callers | Context | Facts caller-proven at entry | Own early-return checks | Redundant (caller) | Redundant (definitional) |
|---|---|---|---|---|---|---|---|
| `host_session` (32) | NULL,ROLE,SESSION,WORLD | avatar_owner_conn, broadcast_item_move, broadcast_item_remove, broadcast_item_spawn_to +14 | mixed(bridge+callback+dispatch+engine-direct+lua+tick) | - | host,level,mgr,session | - | session |
| `xrr_arm_quest_consume_window` (102) | HELPER | lua_alife_arm_quest_consume, xrr_consume_party_section | mixed(callback+lua) | - | host,mgr,session | - | session |
| `avatar_owner_conn` (157) | NULL | apply_pending_creation, broadcast_item_move, xrr_restate_item_to_sender | mixed(bridge+dispatch) | - | mgr | - | - |
| `xrr_item_is_fixed` (170) | WORLD | item_placement, xrr_creation_row_flags, xrr_write_inv_fields, xrr_write_item_spawn | mixed(bridge+callback+dispatch+lua+tick) | - | level | - | - |
| `broadcast_item_spawn_to` (249) | NULL | apply_pending_creation, broadcast_item_spawn | mixed(bridge+tick) | - | mgr | - | - |
| `send_item_spawn_to_owner` (269) | NULL | apply_pending_creation | orphan | - | mgr | - | - |
| `xrr_send_unrowed_children_to` (282) | NULL,WORLD | xrr_proxy_emit_join_sync_to | dispatch | host,level,mgr,session | alife,mgr | mgr | - |
| `item_placement` (305) | WORLD | broadcast_item_move, xrr_restate_item_to_sender | mixed(bridge+dispatch) | mgr | - | - | - |
| `broadcast_item_move` (332) | NULL | xrr_on_container_item_arrived, xrr_on_world_item_taken | bridge | mgr | mgr | mgr | - |
| `broadcast_item_remove` (361) | NULL | state_held_item_removal, xrr_on_world_item_destroy | mixed(bridge+callback+dispatch+engine-direct+lua+tick) | mgr | mgr | mgr | - |
| `xrr_restate_item_to_sender` (377) | NULL | xrr_apply_container_put, xrr_apply_container_take, xrr_handle_player_item_drop, xrr_host_container_detach_addon +4 | dispatch | host,mgr,session | mgr | mgr | - |
| `item_state_target` (408) | HELPER | xrr_broadcast_item_state, xrr_forward_item_state | mixed(bridge+callback+dispatch+lua+tick) | - | host,mgr,session | - | session |
| `xrr_on_item_shell_frozen` (468) | HELPER |  ; engine: physics_shell_scripted.cpp | bridge | - | host,mgr,session | - | session |
| `xrr_on_world_item_reject` (500) | HELPER,WORLD |  ; engine: xrServer_process_event_reject.cpp | bridge | - | alife,host,mgr,session | - | session |
| `xrr_on_world_item_online` (524) | HELPER,WORLD | xrr_on_object_net_spawn | bridge | host,mgr,session | alife,host,mgr,session | host,mgr,session | - |
| `xrr_on_world_item_taken` (540) | NULL |  ; engine: xrServer_process_event_ownership.cpp | bridge | - | mgr | - | - |
| `xrr_on_world_item_offline` (564) | NULL,WORLD |  ; engine: alife_switch_manager.cpp | bridge | - | alife,mgr | - | - |
| `xrr_on_world_item_destroy` (583) | NULL,WORLD |  ; engine: xrServer_process_event_destroy.cpp | bridge | - | alife,mgr | - | - |
| `xrr_on_item_created_in_parent` (612) | HELPER |  ; engine: alife_simulator_base.cpp, xrServer_process_spawn.cpp | bridge | - | host,mgr,session | - | session |
| `xrr_on_host_alife_item_release` (643) | HELPER | xrr_on_alife_actor_item_release | mixed(bridge+callback+dispatch+engine-direct+lua+tick) | host,mgr,session | host,mgr,session | host,mgr,session | - |
| `xrr_on_container_item_arrived` (656) | HELPER | xrr_on_box_item_added, xrr_on_npc_item_added | bridge | host,mgr,session | host,mgr,session | host,mgr,session | - |
| `xrr_on_weapon_magazine_unloaded` (747) | NULL,ROLE,SESSION | xrr_host_container_unload ; engine: script_game_object_inventory_owner.cpp | mixed(bridge+dispatch) | - | host,mgr,session | - | session |

#### `sync/xrr_possession.cpp`

| Function (line) | Guard terms | Direct callers | Context | Facts caller-proven at entry | Own early-return checks | Redundant (caller) | Redundant (definitional) |
|---|---|---|---|---|---|---|---|
| `xrr_transfer_item` (74) | NULL,ROLE,SESSION,WORLD | handle_peer_give_item, xrr_apply_container_put, xrr_gather_party_section, xrr_handle_player_item_drop +4 | mixed(callback+dispatch+lua) | host,session | host,level,mgr,session | host,session | - |
| `xrr_move_item` (310) | NULL,ROLE,SESSION,WORLD | apply_item_move, link_existing_copy, spawn_item_into_parent | mixed(callback+dispatch+lua+tick) | mgr | level,mgr,peer,session | mgr | - |
| `xrr_promote_leased_id` (638) | NULL,ROLE,SESSION,WORLD | xrr_apply_container_put, xrr_handle_player_item_drop, xrr_host_process_sell, xrr_promote_peer_item_into_avatar | dispatch | host,mgr,session | host,level,mgr,session | host,mgr,session | - |
| `avatar_held_item` (783) | WORLD | collect_party_candidates, drain_avatar_drops, xrr_avatar_holds_item, xrr_destroy_avatar_item +1 | mixed(bridge+callback+dispatch+lua+tick) | mgr | level | - | - |
| `xrr_serve_peer_gear_ids` (907) | NULL,ROLE,WORLD | xrr_level_send_world_create | mixed(bridge+callback+dispatch+lua) | - | host,level,mgr | - | - |
| `xrr_reserve_recorded_gear_ids` (968) | NULL,ROLE,WORLD | handle_client_ready | dispatch | mgr | host,level,mgr | mgr | - |
| `xrr_materialize_avatar_inventory` (985) | NULL,ROLE,WORLD | xrr_tick_possession | tick | level,mgr | host,level,mgr | level,mgr | - |
| `xrr_drop_all_gear_reservations` (1105) | NULL,WORLD | XrrNetManager::reset_session_modules | mixed(callback+lua+tick) | mgr | level,mgr | mgr | - |
| `xrr_forget_gear_reservations` (1117) | NULL | xrr_on_alife_ids_restored | bridge | mgr | mgr | mgr | - |
| `xrr_reserve_gear_ids_after_load` (1139) | NULL,WORLD | xrr_on_alife_ids_restored | bridge | mgr | level,mgr | mgr | - |
| `xrr_reserve_gear_ids_at_disconnect` (1178) | NULL,ROLE,WORLD | XrrNetManager::drain_pending_disconnects | tick | mgr | host,level,mgr | mgr | - |
| `xrr_promote_peer_item_into_avatar` (1205) | NULL,ROLE,WORLD | xrr_handle_inv_item_op, xrr_promote_reported_lease_bolts | dispatch | host,mgr,session | alife,host,level,mgr | host,mgr | - |
| `xrr_forget_avatar_item_by_avatar` (1406) | NULL,ROLE | state_held_item_removal | mixed(bridge+callback+dispatch+engine-direct+lua+tick) | mgr | host,mgr | mgr | - |
| `xrr_gather_party_section` (1480) | NULL,ROLE,WORLD | lua_alife_gather_party_items | mixed(callback+lua) | - | host,level,mgr | - | - |
| `xrr_consume_party_section` (1510) | NULL,ROLE,WORLD | lua_alife_consume_party_items | mixed(callback+lua) | - | host,level,mgr | - | - |
| `xrr_apply_item_state` (1723) | WORLD | xrr_handle_container_intent, xrr_handle_item_state | dispatch | mgr | level | - | - |
| `xrr_note_avatar_item_reject` (1764) | NULL,ROLE,SESSION |  ; engine: xrServer_process_event_reject.cpp | bridge | - | host,mgr,session | - | session |
| `xrr_tick_possession` (1781) | NULL,WORLD | XrrNetManager::run_frame_polls | tick | level,mgr | - | - | - |

#### `sync/xrr_vehicle_sync.cpp`

| Function (line) | Guard terms | Direct callers | Context | Facts caller-proven at entry | Own early-return checks | Redundant (caller) | Redundant (definitional) |
|---|---|---|---|---|---|---|---|
| `release` (451) | ROLE | host_take_over, motion_tick, xrr_on_vehicle_attached, xrr_release_entity* +1 | mixed(bridge+callback+dispatch+engine-direct+lua+tick) | - | - | - | - |
| `send_state` (661) | ROLE | stream, xrr_on_vehicle_detached | mixed(bridge+tick) | level,mgr,session | - | - | - |
| `xrr_handle_vehicle_state` (758) | NULL,ROLE,WORLD | dispatch_typed | dispatch | mgr | level,mgr,peer | mgr | - |
| `xrr_handle_vehicle_damage` (844) | NULL,ROLE,WORLD | dispatch_typed | dispatch | mgr | level,mgr,peer | mgr | - |
| `motion_tick` (874) | SESSION | xrr_vehicle_tick | tick | level,mgr,session | - | - | - |
| `xrr_vehicle_on_car_spawned` (957) | NULL,ROLE,SESSION |  ; engine: Car.cpp | bridge | - | mgr,session | - | - |
| `xrr_on_vehicle_attached` (990) | NULL,ROLE,SESSION,WORLD |  ; engine: Actor.cpp | bridge | - | level,mgr,session | - | - |
| `xrr_on_vehicle_detached` (1023) | NULL,ROLE,SESSION,WORLD |  ; engine: Actor.cpp | bridge | - | level,mgr,session | - | - |
| `xrr_saved_vehicle_seat` (1079) | NULL,SESSION |  ; engine: Actor.cpp | bridge | - | mgr | - | - |
| `xrr_vehicle_on_car_damage` (1098) | NULL,ROLE |  ; engine: Car.cpp, CarDoors.cpp, CarWheels.cpp | bridge | - | host,mgr | - | - |
| `xrr_vehicle_seat_send` (1143) | ROLE | host_on_seat, refuse_seat, send_join_seat, xrr_on_vehicle_attached +1 | mixed(bridge+dispatch) | level,mgr,session | - | - | - |
| `xrr_handle_vehicle_seat` (1258) | NULL,ROLE,WORLD | dispatch_typed | dispatch | mgr | level,mgr | mgr | - |
| `seat_tick` (1270) | ROLE | xrr_vehicle_tick | tick | level,mgr,session | - | - | - |
| `xrr_vehicle_tick` (1289) | NULL,SESSION,WORLD | XrrNetManager::update | tick | level,mgr | level,mgr,session | level,mgr | - |
| `xrr_vehicle_send_join` (1330) | NULL,ROLE,WORLD | XrrPlayerManager::sync_join_all | dispatch | mgr | host,level,mgr | mgr | - |
| `xrr_vehicle_on_peer_departed` (1341) | NULL,WORLD | XrrNetManager::drain_pending_disconnects | tick | mgr | level,mgr | mgr | - |
| `xrr_vehicle_held_by` (1350) | WORLD | XrrNetManager::on_host_level_change | bridge | host,mgr,peers,session | level | - | - |

#### `sync/xrr_container_intent.cpp`

| Function (line) | Guard terms | Direct callers | Context | Facts caller-proven at entry | Own early-return checks | Redundant (caller) | Redundant (definitional) |
|---|---|---|---|---|---|---|---|
| `xrr_suppress_if_container` (33) | NULL,SESSION | xrr_move_item ; engine: script_game_object_inventory_owner.cpp, UIActorMenuDeadBodySearch.cpp | mixed(bridge+callback+dispatch+lua+tick) | - | mgr,session | - | - |
| `xrr_notify_container_move` (89) | NULL,ROLE,SESSION |  ; engine: script_game_object_inventory_owner.cpp, UIActorMenuDeadBodySearch.cpp | bridge | - | mgr,peer,session | - | - |
| `xrr_note_client_alife_create` (130) | NULL,ROLE |  ; engine: alife_simulator_script.cpp | bridge | - | - | - | - |
| `xrr_tick_window_creates` (146) | NULL,ROLE,SESSION,WORLD | XrrNetManager::run_frame_polls | tick | level,mgr | level,mgr,peer,session | level,mgr | - |
| `xrr_tick_intent_takes` (211) | NULL,ROLE,SESSION | XrrNetManager::run_frame_polls | tick | level,mgr | mgr,peer,session | mgr | - |
| `xrr_route_transfer_item` (239) | NULL,ROLE,SESSION,WORLD |  ; engine: script_game_object_inventory_owner.cpp | bridge | - | level,mgr,peer,session | - | - |
| `xrr_route_ground_pickup` (292) | NULL,ROLE,SESSION,WORLD |  ; engine: game_cl_base.cpp | bridge | - | level,mgr,peer,session | - | - |
| `xrr_apply_container_take` (365) | NULL,ROLE | xrr_handle_container_intent | dispatch | host,mgr,session | host,mgr | host,mgr | - |
| `xrr_apply_container_put` (421) | NULL,ROLE | xrr_handle_container_intent | dispatch | host,mgr,session | host,mgr | host,mgr | - |
| `xrr_send_container_detach_addon` (496) | NULL,ROLE,SESSION | lua_world_send_container_detach, xrr_route_container_addon_detach | mixed(bridge+callback+lua) | - | mgr,peer,session | - | - |
| `xrr_send_container_mutate` (533) | NULL,ROLE,SESSION | xrr_on_item_condition_set, xrr_on_remaining_uses_changed, xrr_tick_pending_parts_resync | mixed(bridge+tick) | mgr,peer,session | mgr,peer,session | mgr,peer,session | - |
| `xrr_send_container_unload` (605) | NULL,ROLE,SESSION | lua_world_send_container_unload, xrr_route_weapon_unload | mixed(bridge+callback+lua) | - | mgr,peer,session | - | - |
| `send_ground_unload` (641) | NULL | xrr_route_weapon_unload | bridge | mgr,peer,session | mgr | mgr | - |
| `xrr_route_weapon_unload` (658) | NULL,ROLE,SESSION |  ; engine: script_game_object_inventory_owner.cpp | bridge | - | - | - | - |
| `xrr_send_container_disassemble` (786) | NULL,ROLE,SESSION | lua_world_send_container_disassemble | mixed(callback+lua) | - | mgr,peer,session | - | - |
| `xrr_on_box_item_added` (867) | NULL,ROLE,SESSION |  ; engine: InventoryBox.cpp | bridge | - | host,mgr,session | - | session |
| `xrr_on_npc_item_added` (880) | NULL,ROLE,SESSION,WORLD |  ; engine: ai_stalker_events.cpp | bridge | - | host,level,mgr,session | - | session |

#### `sync/xrr_wounded.cpp`

| Function (line) | Guard terms | Direct callers | Context | Facts caller-proven at entry | Own early-return checks | Redundant (caller) | Redundant (definitional) |
|---|---|---|---|---|---|---|---|
| `session_rule` (99) | NULL,ROLE,SESSION | xrr_wounded_rule_medkit, xrr_wounded_rule_rescue | mixed(callback+lua+tick) | - | - | - | - |
| `armed` (116) | NULL,ROLE,SESSION | progress_reportable*, xrr_peer_condition_set*, xrr_peer_stats_set*, xrr_wounded_on_condition_update +1 | mixed(bridge+callback+lua+tick) | - | mgr,peer,session | - | - |
| `my_netid` (125) | NULL,SESSION | enter_wounded, exit_wounded | mixed(bridge+callback+dispatch+lua+tick) | - | - | - | - |
| `nick_of` (139) | WORLD | news_remote_enter, news_remote_exit | dispatch | mgr | - | - | - |
| `send_edge` (156) | NULL,SESSION | enter_wounded, exit_wounded | mixed(bridge+callback+dispatch+lua+tick) | - | mgr,session | - | - |
| `send_directed` (169) | ROLE | owner_handle_rescue_request, send_rescue_request | mixed(dispatch+tick) | mgr | - | - | - |
| `pick_rescue_target` (337) | NULL,SESSION,WORLD | xrr_wounded_frame, xrr_wounded_rescue_key_down | mixed(callback+lua+tick) | mgr,session | level,mgr,session | mgr,session | - |
| `hold_target_in_reach` (360) | WORLD | xrr_wounded_frame | tick | level,mgr,session | level | level | - |
| `xrr_wounded_observe` (523) | NULL | handle_player_state | dispatch | level,mgr | mgr | mgr | - |
| `xrr_wounded_frame` (531) | NULL,SESSION | XrrNetManager::run_frame_polls | tick | level,mgr | mgr,session | mgr | - |
| `xrr_wounded_handle_msg` (604) | NULL,ROLE | dispatch_typed | dispatch | mgr | mgr | mgr | - |
| `xrr_wounded_rescue_key_down` (684) | NULL,SESSION | lua_players_rescue_key_down | mixed(callback+lua) | - | mgr,session | - | - |

#### `sync/xrr_npc_lock.cpp`

| Function (line) | Guard terms | Direct callers | Context | Facts caller-proven at entry | Own early-return checks | Redundant (caller) | Redundant (definitional) |
|---|---|---|---|---|---|---|---|
| `xrr_npc_flags_set` (129) | NULL,ROLE | lua_alife_set_npc_flags | mixed(callback+lua) | - | host,mgr | - | - |
| `xrr_npc_is_trader` (156) | NULL,ROLE,SESSION | lua_alife_is_npc_trader | mixed(callback+lua) | - | mgr,peer,session | - | - |
| `xrr_npc_talk_allowed` (170) | NULL,ROLE,SESSION |  ; engine: Actor.cpp | bridge | - | mgr,peer,session | - | - |
| `xrr_request_npc_lock` (225) | NULL,ROLE | xrr_talk_peer_request, xrr_trade_acquire_lock | bridge | mgr,session | mgr,peer | mgr | - |
| `xrr_send_npc_unlock` (243) | NULL,ROLE | handle_npc_lock_result, release_trade_lock, xrr_host_force_unlock_npc, xrr_on_talk_dialog_closed +3 | mixed(bridge+callback+dispatch+lua+tick) | - | mgr | - | - |
| `xrr_on_talk_dialog_opened` (257) | NULL,ROLE,SESSION |  ; engine: UITalkWnd.cpp | bridge | - | mgr,peer,session | - | - |
| `xrr_on_talk_dialog_closed` (272) | NULL,ROLE,SESSION |  ; engine: UITalkWnd.cpp | bridge | - | mgr,session | - | - |
| `xrr_talk_peer_request` (299) | NULL,ROLE,SESSION |  ; engine: actor_communication.cpp | bridge | - | mgr,peer,session | - | - |
| `xrr_talk_host_is_locked` (319) | NULL,ROLE,SESSION |  ; engine: actor_communication.cpp | bridge | - | host,mgr,session | - | session |
| `xrr_talk_host_lock` (327) | NULL,ROLE,SESSION | xrr_trade_acquire_lock ; engine: actor_communication.cpp | bridge | - | host,mgr,session | - | session |
| `xrr_trade_acquire_lock` (353) | NULL,ROLE,SESSION |  ; engine: UIGameSP.cpp | bridge | - | mgr,session | - | - |
| `release_trade_lock` (391) | NULL,ROLE | xrr_on_trade_ui_closed, xrr_trade_lock_tick | mixed(callback+lua+tick) | - | mgr,peer | - | - |
| `holds_trade_lock` (419) | NULL,ROLE,SESSION | xrr_on_trade_ui_closed, xrr_trade_lock_tick | mixed(callback+lua+tick) | - | mgr,session | - | - |
| `xrr_trade_lock_tick` (441) | NULL,ROLE | XrrNetManager::run_frame_polls | tick | level,mgr | - | - | - |

#### `sync/xrr_pda_sync.cpp`

| Function (line) | Guard terms | Direct callers | Context | Facts caller-proven at entry | Own early-return checks | Redundant (caller) | Redundant (definitional) |
|---|---|---|---|---|---|---|---|
| `XrrPdaSync::update` (82) | NULL,ROLE,SESSION | XrrNetManager::update, mirror_stalker_after_inherited*, xrr_tick* ; fn-pointer table | mixed(bridge+callback+tick) | - | mgr,peer,session | - | - |
| `XrrPdaSync::on_lua_spot_added` (94) | NULL,ROLE,SESSION | xrr_on_lua_spot_added | bridge | - | mgr,session | - | - |
| `XrrPdaSync::on_lua_spot_removed` (109) | NULL,ROLE,SESSION | xrr_on_lua_spot_removed | mixed(bridge+dispatch) | - | mgr,session | - | - |
| `XrrPdaSync::on_lua_spot_hint_changed` (129) | NULL,ROLE,SESSION | xrr_on_lua_spot_hint_changed | bridge | - | host,mgr,peers | - | - |
| `XrrPdaSync::recv_delta_spot_hint` (143) | NULL,ROLE,WORLD | handle_map_spot_delta | dispatch | mgr | level,mgr,peer | mgr | - |
| `XrrPdaSync::on_entity_died` (160) | NULL,ROLE,SESSION | xrr_on_entity_die | bridge | mgr,session | mgr,peer,session | mgr,session | - |
| `XrrPdaSync::send_sterrain_add` (183) | NULL,ROLE,SESSION | XrrPdaSync::detail::sterrain_host_added | bridge | host,mgr,session | host,mgr,peers | host,mgr | - |
| `XrrPdaSync::send_sterrain_remove` (197) | NULL,ROLE,SESSION | XrrPdaSync::detail::sterrain_host_removed | mixed(bridge+dispatch) | host,mgr,session | host,mgr,peers | host,mgr | - |
| `XrrPdaSync::send_role_add` (209) | NULL,ROLE,SESSION | XrrPdaSync::detail::role_host_added | bridge | host,mgr,session | host,mgr,peers | host,mgr | - |
| `XrrPdaSync::send_role_remove` (221) | NULL,ROLE,SESSION | XrrPdaSync::detail::role_host_removed | mixed(bridge+dispatch) | host,mgr,session | host,mgr,peers | host,mgr | - |
| `XrrPdaSync::send_stash_add` (235) | NULL,ROLE,SESSION | XrrPdaSync::detail::stash_host_added | bridge | host,mgr,session | host,mgr,peers | host,mgr | - |
| `XrrPdaSync::send_stash_remove` (256) | NULL,ROLE,SESSION | XrrPdaSync::detail::stash_host_removed, XrrPdaSync::recv_delta_stash_remove | mixed(bridge+dispatch) | host,mgr,session | host,mgr,peers | host,mgr | - |
| `XrrPdaSync::send_spot_hint` (270) | NULL,ROLE,SESSION | XrrPdaSync::detail::stash_host_hint, XrrPdaSync::detail::sterrain_host_hint | bridge | host,mgr,peers,session | host,mgr,peers | host,mgr,peers | - |
| `XrrPdaSync::send_peer_stash_remove` (282) | NULL,ROLE | XrrPdaSync::detail::stash_peer_removed, lua_world_send_peer_stash_cleaned | mixed(bridge+callback+dispatch+lua) | - | mgr,peer | - | - |
| `XrrPdaSync::send_peer_stash_deploy` (297) | NULL,ROLE | lua_world_send_peer_stash_deploy | mixed(callback+lua) | - | mgr,peer | - | - |

#### `sync/xrr_relation_sync.cpp`

| Function (line) | Guard terms | Direct callers | Context | Facts caller-proven at entry | Own early-return checks | Redundant (caller) | Redundant (definitional) |
|---|---|---|---|---|---|---|---|
| `rel_dbg_active` (125) | NULL,ROLE,SESSION | xrr_debug_goodwill_write, xrr_debug_log_npc_attitude | mixed(bridge+dispatch) | - | - | - | - |
| `xrr_on_community_goodwill_written` (297) | NULL,ROLE,SESSION,WORLD |  ; engine: relation_registry.cpp | bridge | - | level,mgr,peer,session | - | - |
| `xrr_handle_peer_goodwill` (348) | NULL,ROLE,WORLD | dispatch_typed | dispatch | mgr | host,level,mgr | mgr | - |
| `xrr_proxy_goodwill_fallback` (392) | WORLD |  ; engine: relation_registry.cpp | bridge | - | - | - | - |
| `xrr_send_relation_sync` (431) | NULL,ROLE,WORLD | restore_peer_session_state, xrr_relation_sync_flush_tick, xrr_request_relation_sync | mixed(bridge+dispatch+tick) | level,mgr | host,mgr | mgr | - |
| `xrr_send_npc_goodwill_on_online` (536) | NULL,ROLE,SESSION | xrr_on_npc_community_change, xrr_on_object_net_spawn | bridge | host,mgr,session | host,mgr,peers | host,mgr | - |
| `xrr_send_community_relations_snapshot` (559) | NULL,ROLE | restore_peer_session_state | dispatch | host,level,mgr,session | host,mgr | host,mgr | - |
| `xrr_on_community_relation_set` (579) | NULL,ROLE,SESSION |  ; engine: relation_registry.cpp | bridge | - | host,mgr,peers | - | - |
| `xrr_handle_community_relations` (600) | NULL,ROLE | dispatch_typed | dispatch | mgr | mgr,peer | mgr | - |
| `xrr_on_npc_community_change` (638) | NULL,ROLE,SESSION,WORLD |  ; engine: script_game_object_inventory_owner.cpp | bridge | - | host,level,mgr,peers | - | - |
| `xrr_handle_npc_community_change` (658) | NULL,ROLE,WORLD | dispatch_typed | dispatch | mgr | mgr,peer | mgr | - |
| `xrr_handle_relation_sync` (701) | NULL | dispatch_typed | dispatch | mgr | - | - | - |

#### `sync/xrr_disguise_sync.cpp`

| Function (line) | Guard terms | Direct callers | Context | Facts caller-proven at entry | Own early-return checks | Redundant (caller) | Redundant (definitional) |
|---|---|---|---|---|---|---|---|
| `xrr_send_peer_disguise_report` (77) | ROLE | lua_players_report_disguise | mixed(callback+lua) | - | peer | - | - |
| `xrr_handle_peer_disguise` (88) | NULL,ROLE | dispatch_typed | dispatch | mgr | host,mgr | mgr | - |
| `xrr_send_peer_faction_change` (113) | ROLE | lua_players_report_faction_change | mixed(callback+lua) | - | peer | - | - |
| `xrr_handle_peer_faction_change` (123) | NULL,ROLE | dispatch_typed | dispatch | mgr | host,mgr | mgr | - |
| `xrr_send_host_faction_set` (150) | ROLE | lua_alife_send_faction_set_to | mixed(callback+lua) | - | host | - | - |
| `xrr_send_peer_disguise_input` (166) | ROLE | lua_players_report_disguise_input | mixed(callback+lua) | - | peer | - | - |
| `xrr_handle_peer_disguise_input` (177) | NULL,ROLE | dispatch_typed | dispatch | mgr | host,mgr | mgr | - |
| `xrr_send_disguise_restore` (203) | ROLE | restore_peer_session_state | dispatch | host,level,mgr,session | host | host | - |
| `xrr_expose_proxy` (252) | NULL,ROLE | disg_host_expose | tick | host,level,mgr,peers,session | host,mgr | host,mgr | - |
| `xrr_send_disguise_suspicion` (286) | NULL,ROLE | disg_push_suspicion | tick | host,level,mgr,peers,session | host,mgr | host,mgr | - |
| `xrr_disguise_host_tick` (628) | NULL,ROLE,SESSION,WORLD | XrrNetManager::run_frame_polls | tick | level,mgr | host,level,mgr,peers | level,mgr | - |
| `xrr_send_disguise_mirror` (667) | ROLE | restore_peer_session_state, xrr_handle_peer_disguise, xrr_handle_peer_faction_change, xrr_send_my_disguise | mixed(callback+dispatch+lua) | host,session | host | host | - |
| `xrr_send_disguise_mirror_to` (682) | ROLE | bulk_add_host_actor, bulk_add_peer_avatar | dispatch | host,level,mgr,session | host | host | - |
| `xrr_send_my_disguise` (693) | ROLE | lua_players_broadcast_my_disguise | mixed(callback+lua) | - | host | - | - |
| `xrr_handle_disguise_mirror` (699) | NULL,ROLE | dispatch_typed | dispatch | mgr | mgr,peer | mgr | - |

#### `sync/xrr_entity_release.cpp`

| Function (line) | Guard terms | Direct callers | Context | Facts caller-proven at entry | Own early-return checks | Redundant (caller) | Redundant (definitional) |
|---|---|---|---|---|---|---|---|
| `xrr_server_entity` (23) | WORLD | CXrrPeerAvatar::mint_local_bolt, MirrorRegistry::claim_host_id, MirrorRegistry::drain_pending_grenades, MirrorRegistry::drain_pending_mirror_spawns +58 | mixed(bridge+callback+dispatch+engine-direct+lua+tick) | - | - | - | - |
| `xrr_client_slots_clear` (68) | WORLD | MirrorRegistry::drain_pending_mirror_spawns, xrr_claim_host_id, xrr_peer_online_waits | mixed(bridge+callback+dispatch+lua+tick) | - | level | - | - |
| `xrr_peer_online_waits` (80) | ROLE |  ; engine: alife_dynamic_object.cpp | bridge | - | - | - | - |
| `xrr_server_entity_lost` (108) | SESSION,WORLD | xrr_live_object, xrr_on_actor_item_drop, xrr_on_actor_item_take ; engine: GameObject.cpp | mixed(bridge+callback+dispatch+engine-direct+lua+tick) | - | level,session | - | - |
| `xrr_live_object` (119) | WORLD | xrr_classify_holder, xrr_item_condition_of_se, xrr_move_item, xrr_tick_pending_item_props | mixed(bridge+callback+dispatch+engine-direct+lua+tick) | - | level | - | - |
| `xrr_is_host_owned_entity` (162) | ROLE | xrr_alife_teleport_routed, xrr_route_container_addon_detach, xrr_route_weapon_unload, xrr_script_ammo_write_refused +1 ; Lua bind | mixed(bridge+callback+lua) | - | - | - | - |
| `xrr_peer_release_blocked_se` (183) | ROLE | xrr_peer_release_blocked ; engine: alife_simulator_script.cpp | mixed(bridge+callback+lua) | - | - | - | - |
| `xrr_peer_release_blocked` (195) | ROLE | lua_gated_force_destroy_object, lua_gated_release_entity ; engine: script_game_object3.cpp | mixed(bridge+callback+lua) | - | - | - | - |
| `xrr_release_entity` (213) | ROLE,WORLD | MirrorRegistry::drain_pending_grenades, MirrorRegistry::refresh_from_rows, MirrorRegistry::remove, MirrorRegistry::teardown_registered +15 ; Lua bind | mixed(bridge+callback+dispatch+engine-direct+lua+tick) | - | - | - | - |
| `xrr_destroy_client_object` (278) | WORLD | lua_gated_force_destroy_object, xrr_adopt_host_id, xrr_release_entity | mixed(bridge+callback+dispatch+engine-direct+lua+tick) | - | level | - | - |

#### `sync/xrr_squad_sync.cpp`

| Function (line) | Guard terms | Direct callers | Context | Facts caller-proven at entry | Own early-return checks | Redundant (caller) | Redundant (definitional) |
|---|---|---|---|---|---|---|---|
| `XrrSquadSync::collect` (258) | WORLD | XrrSquadSync::host_scan | dispatch | alife,host,mgr,session | alife | alife | - |
| `XrrSquadSync::hide_spot` (533) | WORLD | XrrSquadSync::apply_remove, XrrSquadSync::clear, XrrSquadSync::release_beacon, XrrSquadSync::render | mixed(bridge+callback+dispatch+engine-direct+lua+tick) | - | - | - | - |
| `XrrSquadSync::release_beacon` (549) | WORLD | XrrSquadSync::apply_remove, XrrSquadSync::clear, XrrSquadSync::render, XrrSquadSync::update_beacon_position | mixed(bridge+callback+dispatch+engine-direct+lua+tick) | - | - | - | - |
| `XrrSquadSync::update_beacon_position` (562) | WORLD | XrrSquadSync::apply_move, XrrSquadSync::apply_upsert | dispatch | mgr,peer | alife | - | - |
| `XrrSquadSync::commander_mirror_here` (585) | WORLD | XrrSquadSync::anchor_for_host_id, XrrSquadSync::render | mixed(bridge+callback+lua+tick) | mgr | level | - | - |
| `XrrSquadSync::ensure_beacon` (617) | WORLD | XrrSquadSync::anchor_for_host_id, XrrSquadSync::render | mixed(bridge+callback+lua+tick) | mgr | alife | - | - |
| `XrrSquadSync::render` (793) | WORLD | XrrSquadSync::update | mixed(bridge+callback+tick) | mgr,session | level | - | - |
| `XrrSquadSync::update` (896) | NULL,ROLE,SESSION,WORLD | XrrNetManager::update, mirror_stalker_after_inherited*, xrr_tick* ; fn-pointer table | mixed(bridge+callback+tick) | - | mgr,session | - | - |
| `XrrSquadSync::emit_join_bulk` (956) | NULL,ROLE,WORLD | XrrPlayerManager::sync_join_all | dispatch | mgr | alife,host,mgr | mgr | - |
| `XrrSquadSync::recv_join_chunk` (1015) | NULL,ROLE | xrr_dispatch_join_msg | dispatch | mgr | mgr,peer | mgr | - |
| `XrrSquadSync::recv_delta` (1030) | NULL,ROLE | xrr_dispatch_pda_msg | dispatch | mgr | mgr,peer | mgr | - |
| `XrrSquadSync::anchor_for_host_id` (1065) | NULL,ROLE,WORLD | lua_alife_squad_anchor | mixed(callback+lua) | - | alife,mgr,peer | - | - |
| `XrrSquadSync::host_id_is_squad` (1099) | NULL,ROLE | lua_alife_host_id_is_squad | mixed(callback+lua) | - | host,mgr | - | - |

#### `sync/xrr_world_objects.cpp`

| Function (line) | Guard terms | Direct callers | Context | Facts caller-proven at entry | Own early-return checks | Redundant (caller) | Redundant (definitional) |
|---|---|---|---|---|---|---|---|
| `write_object_fields` (63) | WORLD | broadcast_world_object_spawn | bridge | alife,host,mgr,session | - | - | - |
| `broadcast_world_object_spawn` (124) | NULL,ROLE,SESSION | xrr_on_world_object_online | bridge | alife,host,mgr,session | host,mgr,session | host,mgr,session | - |
| `broadcast_world_object_remove` (138) | NULL,ROLE,SESSION,WORLD | xrr_on_world_object_destroy, xrr_on_world_object_offline | bridge | alife,host,level,mgr,session | host,mgr,session | host,mgr,session | - |
| `release_local_object` (158) | NULL,WORLD | xrr_handle_world_object_remove | dispatch | alife,level,mgr | alife | alife | - |
| `try_link_existing_world_object` (248) | WORLD | xrr_handle_world_object_spawn | dispatch | mgr | alife | - | - |
| `xrr_on_world_object_online` (268) | NULL,ROLE,SESSION,WORLD | xrr_on_object_net_spawn | bridge | host,mgr,session | alife,host,mgr,session | host,mgr,session | - |
| `xrr_on_world_object_destroy` (283) | NULL,ROLE,SESSION,WORLD |  ; engine: xrServer_process_event_destroy.cpp | bridge | - | alife,host,level,mgr,session | - | session |
| `xrr_on_world_object_offline` (306) | NULL,ROLE,SESSION,WORLD |  ; engine: alife_switch_manager.cpp | bridge | - | alife,host,level,mgr,session | - | session |
| `xrr_handle_world_object_remove` (398) | WORLD | xrr_dispatch_alife_msg | dispatch | mgr | alife,level | - | - |
