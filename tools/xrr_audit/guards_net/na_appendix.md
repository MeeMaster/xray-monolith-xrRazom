
#### `net/xrr_item_intent_send.cpp` (22 guarded functions)

| function | ctx | guard kinds (if-conditions) | leading early-return kinds | mgr from | direct callers |
|---|---|---|---|---|---|
| `xrr_on_actor_item_drop` | c | mgr, role, session | mgr, role, session | local get() | ENGINE:Actor.cpp |
| `xrr_on_actor_item_spent` | c | mgr, role, session | mgr, role, session | local get() | ENGINE:Grenade.cpp |
| `xrr_on_actor_item_take` | c | mgr, role, session, world | mgr, role, session | local get() | ENGINE:Actor.cpp |
| `xrr_host_free_standing_item` | f(c+b) | mgr, role | mgr, role | local get() | xrr_own_item_to_voice |
| `xrr_own_item_to_voice` | f(c+b) | mgr, role | - | local get() | host_voices_item; xrr_on_actor_item_place_changed; xrr_on_gl_grenade_change (+8) |
| `xrr_on_actor_item_place_changed` | c | mgr, role, session | mgr, role, session | local get() | ENGINE:Inventory.cpp |
| `xrr_on_weapon_reload` | c | mgr, role, session | mgr, role, session | local get() | ENGINE:WeaponMagazined.cpp |
| `xrr_note_own_weapon_shot` | c | mgr, role | mgr, role | local get() | xrr_on_weapon_shot |
| `xrr_on_weapon_fire_end` | c | mgr, role, session | mgr, role, session | local get() | ENGINE:WeaponFire.cpp |
| `xrr_on_gl_grenade_change` | c | mgr, role, session | mgr, role, session | local get() | ENGINE:WeaponMagazinedWGrenade.cpp |
| `xrr_on_weapon_addon_change` | c | mgr, role, session | mgr, role, session | local get() | ENGINE:Weapon.cpp |
| `xrr_on_weapon_addon_attached` | c | mgr, role, session | mgr, role, session | local get() | ENGINE:WeaponMagazined.cpp,WeaponMagazinedWGrenade.cpp |
| `xrr_on_weapon_addon_detached` | c | mgr, role, session | mgr, role, session | local get() | ENGINE:WeaponMagazined.cpp,WeaponMagazinedWGrenade.cpp |
| `xrr_on_item_upgrade_installed` | c | mgr, role, session | mgr, role, session | local get() | ENGINE:inventory_upgrade_manager.cpp |
| `xrr_on_remaining_uses_changed` | c | mgr, role, session | mgr, role, session | local get() | ENGINE:eatable_item.cpp,script_game_object3.cpp |
| `xrr_enqueue_parts_resync` | d | mgr, session | mgr, session | local get() | xrr_mark_se_object_dirty |
| `xrr_tick_pending_parts_resync` | b | mgr, role, session | mgr, session | local get() | XrrNetManager::run_player_streams |
| `xrr_on_item_condition_set` | c | mgr, role, session | mgr, session | local get() | ENGINE:inventory_item.cpp,script_game_object.cpp |
| `xrr_on_item_ammo_set` | c | mgr, role, session | mgr, role, session | local get() | ENGINE:WeaponAK74.cpp,script_game_object.cpp,script_game_object3.cpp |
| `xrr_on_alife_actor_item_release` | f(c+a+d+b) | mgr, role, session, world | mgr, role, session | local get() | ENGINE:alife_simulator_base.cpp,alife_simulator_script.cpp; xrr_release_entity |
| `xrr_item_intent_give` | d | role, session, world | session, world | param | lua_players_send_give_item |
| `xrr_item_intent_gift_section` | d | role, session | role, session | param | lua_players_send_gift_section |

#### `net/xrr_rpc_player_sync.cpp` (20 guarded functions)

| function | ctx | guard kinds (if-conditions) | leading early-return kinds | mgr from | direct callers |
|---|---|---|---|---|---|
| `finish_player_state` | a | role | - | param | handle_player_state |
| `handle_player_state` | a | mgr, world | - | local get() | xrr_dispatch_player_sync_msg |
| `handle_player_equipped` | a | mgr, role, world | - | local get() | xrr_dispatch_player_sync_msg |
| `handle_player_grenade_throw` | a | mgr, role, world | - | local get() | xrr_dispatch_player_sync_msg |
| `handle_player_died` | a | mgr, role, world | mgr, world | local get() | xrr_dispatch_player_sync_msg |
| `xrr_handle_player_item_drop` | a | mgr, role, world | - | local get() | dispatch_typed |
| `xrr_handle_player_item_pickup` | a | mgr, role | - | local get() | dispatch_typed |
| `handle_player_inventory` | a | role | - | local get() | xrr_dispatch_player_sync_msg |
| `handle_request_inventory` | a | role | - | local get() | xrr_dispatch_player_sync_msg |
| `xrr_handle_inv_item_op` | a | mgr, role | mgr, role | local get() | dispatch_typed |
| `handle_player_quickslots` | a | role | - | local get() | xrr_dispatch_player_sync_msg |
| `handle_peer_anim` | a | mgr, role, world | - | local get() | xrr_dispatch_player_sync_msg |
| `handle_peer_push` | a | mgr, role, world | mgr, world | local get() | xrr_dispatch_player_sync_msg |
| `xrr_player_send_money_transfer` | d | role, session, world | session, world | param | lua_players_send_money |
| `handle_money_transfer` | a | mgr, role | mgr | local get() | xrr_dispatch_player_sync_msg |
| `handle_actor_shots` | a | mgr, role, world | - | local get() | xrr_dispatch_player_sync_msg |
| `xrr_send_local_weapon_state_edge` | c | mgr, session | mgr, session | local get() | ENGINE:Missile.cpp,Weapon.cpp,WeaponMagazinedWGrenade.cpp |
| `handle_weapon_state_edge` | a | mgr, role, world | - | local get() | xrr_dispatch_player_sync_msg |
| `handle_player_tag` | a | mgr, role | mgr | local get() | xrr_dispatch_player_sync_msg |
| `handle_player_chat` | a | mgr, role | mgr | local get() | xrr_dispatch_player_sync_msg |

#### `net/xrr_rpc_world.cpp` (23 guarded functions)

| function | ctx | guard kinds (if-conditions) | leading early-return kinds | mgr from | direct callers |
|---|---|---|---|---|---|
| `send_game_news` | b | role | role | param | xrr_tick_pending_news |
| `xrr_tick_pending_news` | b | mgr | mgr | local get() | XrrNetManager::run_frame_polls |
| `xrr_on_campfire_toggle` | c | mgr, role, session | mgr, role, session | local get() | ENGINE:ZoneCampfire.cpp |
| `xrr_world_apply_campfire` | a | world | world | - | handle_interact; handle_join_interactables |
| `handle_use_intent` | a | mgr, role | - | local get() | xrr_dispatch_world_msg |
| `xrr_world_send_logic_section` | d | role | - | param | lua_world_send_logic_section |
| `handle_logic_section` | a | mgr, role, world | mgr, role, world | local get() | xrr_dispatch_world_msg |
| `xrr_world_send_restrictor_effect` | d | role | role | param | lua_world_send_restrictor_effect |
| `xrr_world_send_restrictor_effect_to` | d | role | role | param | lua_world_send_restrictor_effect_to; xrr_world_send_restrictor_effect |
| `handle_restrictor_effect` | a | mgr, role | - | local get() | xrr_dispatch_world_msg |
| `xrr_world_request_entity_despawn` | d | role | role | param | lua_alife_request_despawn |
| `handle_despawn_request` | a | mgr, role | - | local get() | xrr_dispatch_world_msg |
| `xrr_world_send_time_advance_request` | c | role | role | param | xrr_time_advance_blocked |
| `handle_time_advance_request` | a | mgr, role | mgr, role | local get() | xrr_dispatch_world_msg |
| `xrr_world_send_effector` | d | role | role | param | lua_world_send_world_effector |
| `xrr_world_send_peer_screen_msg` | a | role | role | param | xrr_level_handle_peer_request |
| `xrr_script_event_send` | d | mgr, role, session | mgr, session | param | lua_players_send_script_event |
| `handle_script_event` | a | mgr, role | - | local get() | xrr_dispatch_world_msg |
| `xrr_world_send_anomaly_zones_sync` | d | role | role | param | lua_world_send_anomaly_zones |
| `handle_pulse_anomaly` | a | mgr, role | - | local get() | xrr_dispatch_world_msg |
| `xrr_world_send_mine_plant` | d | role | role | param | lua_world_send_peer_mine_plant |
| `handle_session_reset` | a | mgr, role | mgr | local get() | xrr_dispatch_world_msg |
| `xrr_dispatch_world_msg` | a | mgr, role | - | local get() | dispatch_typed |

#### `net/xrr_rpc_join.cpp` (12 guarded functions)

| function | ctx | guard kinds (if-conditions) | leading early-return kinds | mgr from | direct callers |
|---|---|---|---|---|---|
| `xrr_infoportion_diag_event` | f(c+a) | mgr, session | mgr, session | local get() | handle_info_portion_payload; send_info_portion; send_info_portion_disabled |
| `send_info_portion` | f(c+a) | role | role | param | handle_info_portion_payload; xrr_on_actor_info_portion |
| `send_info_portion_disabled` | f(c+a) | role | role | param | handle_info_portion_payload; xrr_on_actor_info_portion_disabled |
| `handle_info_portion_payload` | a | mgr, role | - | local get() | handle_info_portion_disabled; handle_join_info_portions |
| `handle_world_create` | a | mgr, role | mgr, role | local get() | xrr_dispatch_join_msg |
| `handle_load_level` | a | mgr, role, world | mgr, role | local get() | xrr_dispatch_join_msg |
| `handle_peer_character_select` | a | mgr, role, world | - | local get() | xrr_dispatch_join_msg |
| `xrr_join_resync_difficulty` | d | role, session | role, session | param | lua_net_resync_difficulty |
| `handle_client_ready` | a | mgr, world | - | local get() | xrr_dispatch_join_msg |
| `handle_join_bulk_complete` | a | mgr | mgr | local get() | xrr_dispatch_join_msg |
| `handle_join_torrid_zones` | a | world | world | - | xrr_dispatch_join_msg |
| `xrr_dispatch_join_msg` | a | mgr, role | - | local get() | dispatch_typed |

#### `net/xrr_net_level_change.cpp` (12 guarded functions)

| function | ctx | guard kinds (if-conditions) | leading early-return kinds | mgr from | direct callers |
|---|---|---|---|---|---|
| `xrr_level_change_refused` | c | mgr, role, session | mgr, role, session | local get() | ENGINE:alife_update_manager.cpp |
| `xrr_intercept_level_change` | c | mgr, role, session | mgr | local get() | ENGINE:alife_update_manager.cpp |
| `xrr_relocate_join_actor` | c | mgr | mgr | local get() | ENGINE:alife_graph_registry.cpp |
| `xrr_seed_join_health` | c | mgr, role, world | mgr, role, world | local get() | ENGINE:Level_start.cpp |
| `xrr_await_world_cut` | c | mgr, role | mgr, role | local get() | ENGINE:Level_start.cpp |
| `xrr_boot_hold` | c | mgr, role | mgr, role | local get() | ENGINE:Level_start.cpp |
| `xrr_apply_world_create` | c | mgr, role, world | mgr, role | local get() | ENGINE:Level_start.cpp |
| `XrrNetManager::on_host_level_change` | c | role | role | - | xrr_intercept_level_change |
| `xrr_block_host_save_load` | c | mgr, role, session | mgr, role, session | local get() | ENGINE:Level_network_messages.cpp |
| `xrr_level_on_host_save_load` | c | role | role | param | xrr_on_host_save_load |
| `xrr_level_on_alife_load` | c | role | - | param | xrr_level_on_host_save_load; xrr_on_alife_ids_restored |
| `xrr_level_handle_peer_request` | a | role | role | param | xrr_dispatch_join_msg |

#### `net/xrr_rpc_alife.cpp` (3 guarded functions)

| function | ctx | guard kinds (if-conditions) | leading early-return kinds | mgr from | direct callers |
|---|---|---|---|---|---|
| `xrr_teardown_mirror` | a | mgr, world | mgr, world | local get() | xrr_dispatch_alife_msg |
| `xrr_offline_mirror` | a | mgr, world | mgr, world | local get() | xrr_dispatch_alife_msg |
| `xrr_dispatch_alife_msg` | a | mgr, world | mgr | local get() | dispatch_typed; xrr_handle_npc_edge_batch |

#### `net/xrr_rpc_npc_trade.cpp` (8 guarded functions)

| function | ctx | guard kinds (if-conditions) | leading early-return kinds | mgr from | direct callers |
|---|---|---|---|---|---|
| `sender_avatar_id` | a | mgr, role | mgr, role | param | handle_container_open; xrr_handle_trader_intent |
| `handle_container_open` | a | mgr, role | mgr, role | local get() | xrr_dispatch_npc_trade_msg |
| `xrr_handle_container_intent` | a | mgr, role | - | local get() | dispatch_typed |
| `handle_npc_lock` | a | mgr, role | mgr | local get() | xrr_dispatch_npc_trade_msg |
| `handle_npc_lock_result` | a | mgr, world | mgr | local get() | xrr_dispatch_npc_trade_msg |
| `xrr_host_force_unlock_npc` | b | mgr, role | mgr, role | local get() | XrrNetManager::drain_pending_disconnects; xrr_npc_lock_tick |
| `handle_npc_unlock` | a | mgr, role | mgr | local get() | xrr_dispatch_npc_trade_msg |
| `handle_npc_flags` | a | mgr, role | mgr, role | local get() | xrr_dispatch_npc_trade_msg |

#### `net/xrr_net_script.cpp` (12 guarded functions)

| function | ctx | guard kinds (if-conditions) | leading early-return kinds | mgr from | direct callers |
|---|---|---|---|---|---|
| `lua_players_avatar_move_state` | d | world | world | - | luabind def |
| `lua_players_get_peer_var_of` | d | role | role | M() | luabind def |
| `lua_players_set_peer_var_of` | d | role | role | M() | luabind def |
| `lua_players_proxy_safemode` | d | world | world | - | luabind def |
| `lua_players_proxy_strapped` | d | world | world | - | luabind def |
| `lua_players_nearest_in_range_xz` | d | mgr, role, world | mgr, role, world | M() | luabind def |
| `resolve_dummy_at_index` | d | world | world | - | lua_players_get_peer_health_at; lua_players_get_peer_nickname_at |
| `lua_players_get_peer_faction_at` | d | role | - | M() | luabind def |
| `lua_alife_local_item_by_host` | d | world | world | - | luabind def |
| `host_bake_item` | d | mgr, role, session, world | mgr, role, session, world | local get() | lua_alife_set_ammo_count; lua_alife_set_item_condition |
| `lua_alife_party_item_count` | d | role | role | M() | luabind def |
| `lua_alife_peer_record_holds` | d | role | role | M() | luabind def |

#### `mirror/xrr_mirror_registry.cpp` (21 guarded functions)

| function | ctx | guard kinds (if-conditions) | leading early-return kinds | mgr from | direct callers |
|---|---|---|---|---|---|
| `MirrorRegistry::resolve_obj` | f(a+b) | world | world | - | MirrorRegistry::apply_weapon_change; MirrorRegistry::drain_pending_weapon_changes; mirror_corpse_at (+5) |
| `MirrorRegistry::teardown_registered` | f(a+b) | mgr | mgr | local get() | MirrorRegistry::apply_creature_rows; MirrorRegistry::claim_host_id; xrr_teardown_mirror |
| `MirrorRegistry::sample_stats` | b | world | world | - | XrrNetManager::update |
| `xrr_live_host_creature_at` | f(a+d) | world | world | - | MirrorRegistry::apply_creature_rows; MirrorRegistry::note_script_anim; XrrNpcInfoSync::companion_known_count (+1) |
| `xrr_is_remote_authored_or_corpse_at` | c | world | world | - | ENGINE:Explosive.cpp |
| `xrr_script_health_write_refused` | c | world | world | - | ENGINE:script_game_object.cpp,script_game_object4.cpp |
| `xrr_client_alife_create_blocked` | c | mgr, role | mgr, role | local get() | ENGINE:alife_simulator_script.cpp |
| `xrr_player_dummy_ids` | c | mgr | mgr | local get() | ENGINE:monster_enemy_memory.cpp |
| `xrr_mirror_forget` | c | mgr | mgr | local get() | ENGINE:psy_dog.cpp |
| `xrr_send_entity_released` | c | mgr, role, session | - | local get() | ENGINE:psy_dog.cpp |
| `xrr_on_alife_save` | c | mgr | mgr | local get() | ENGINE:alife_storage_manager.cpp |
| `xrr_on_alife_ids_restored` | c | mgr, role, session | mgr | local get() | ENGINE:alife_storage_manager.cpp,alife_update_manager.cpp |
| `xrr_on_alife_load` | c | mgr, role, session | mgr | local get() | ENGINE:alife_update_manager.cpp |
| `xrr_peer_blocks_online` | c | mgr, role, session | mgr, role, session | local get() | ENGINE:alife_dynamic_object.cpp,alife_online_offline_group.cpp |
| `xrr_should_hold_load` | c | mgr, world | mgr, world | local get() | ENGINE:GamePersistent.cpp |
| `xrr_broadcast_game_saved` | c | mgr, role | - | local get() | ENGINE:console_commands.cpp |
| `xrr_find_nearest_proxy` | c | mgr | mgr | local get() | ENGINE:poltergeist.cpp |
| `live_players` | c | mgr, role | - | local get() | xrr_any_player_sees; xrr_pick_player_target |
| `xrr_nearest_peer_dist_sq` | c | mgr, role | mgr, role | local get() | ENGINE:CustomMonster.cpp,CustomZone.cpp,Weapon.cpp,script_zone.cpp,step_manager.cpp; xrr_nearest_actor_distance |
| `xrr_peer_anchors` | c | mgr, role | mgr, role | local get() | ENGINE:EngineThreading.cpp |
| `xrr_crow_set_rebuild` | b | mgr, role, world | mgr, role, world | local get() | XrrNetManager::refresh_peer_view_caches |

#### `player/xrr_player_sync.cpp` (12 guarded functions)

| function | ctx | guard kinds (if-conditions) | leading early-return kinds | mgr from | direct callers |
|---|---|---|---|---|---|
| `push_detection_tick` | b | role | - | param | xrr_player_sync_tick |
| `xrr_player_sync_on_local_death` | f(c+b) | mgr, session | mgr, session | param | xrr_on_entity_die; xrr_player_sync_tick |
| `xrr_player_sync_tick` | b | mgr, role, session, world | mgr, role, session, world | param | XrrNetManager::run_player_streams |
| `xrr_player_sync_send_full` | a | mgr, role, session | mgr, session | param | finish_player_state; restore_peer_session_state |
| `xrr_local_full_body_motion` | c | session | session | - | ENGINE:ActorAnimation.cpp |
| `xrr_player_sync_send_equipped` | f(a+b) | mgr, session, world | mgr, session, world | param | xrr_player_sync_poll_equipped; xrr_player_sync_send_full |
| `xrr_player_sync_poll_equipped` | b | mgr, session, world | mgr, session, world | param | XrrNetManager::run_frame_polls |
| `send_inventory_snapshot` | f(a+d+b) | world | world | param | xrr_player_inventory_tick |
| `xrr_player_inventory_tick` | f(a+d+b) | role, world | role, world | param | XrrNetManager::run_player_streams; xrr_player_inventory_send_now |
| `xrr_player_quickslots_poll` | b | mgr, role, session, world | mgr, role, session, world | param | XrrNetManager::run_frame_polls |
| `xrr_use_gesture_on_item_take` | c | mgr, session | - | local get() | xrr_on_actor_item_take |
| `xrr_on_actor_item_use` | c | mgr, session | mgr, session | local get() | ENGINE:Inventory.cpp |

#### `player/xrr_peer_proxy.cpp` (6 guarded functions)

| function | ctx | guard kinds (if-conditions) | leading early-return kinds | mgr from | direct callers |
|---|---|---|---|---|---|
| `host_actor_wire_id` | a | role, world | role, world | param | bulk_add_host_actor |
| `bulk_add_peer_avatar` | a | world | - | param | xrr_proxy_emit_join_sync_to |
| `xrr_proxy_emit_join_sync_to` | a | role, session, world | role, session, world | param | handle_client_ready |
| `xrr_proxy_spawn` | a | role, session, world | role, session, world | param | handle_client_ready |
| `xrr_proxy_release` | b | role, world | role | param | XrrNetManager::drain_pending_disconnects |
| `xrr_proxy_snapshot_all_relations` | c | role, world | role, world | param | xrr_on_alife_save |
