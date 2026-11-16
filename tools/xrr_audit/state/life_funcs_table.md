93 {'mixed': 45, 'E': 32, 'D': 19, 'C-only': 48, 'C': 55, 'K': 18}
| Function | File | Seams | Class | Evidence |
|---|---|---|---|---|
| `xrr_peer_pstor_flush` | `sync/xrr_peer_pstor.cpp` | SE,LL | E | report(): Lua pstor diff + PEER_PSTOR send; reads m_is_host (must precede reset_session_flags) |
| `xrr_peer_mdata_send(final)` | `sync/xrr_peer_mdata.cpp` | SE,LL | E | Lua xrr_peer_mdata_prime + sweep/send |
| `xrr_peer_reports_final_flush` | `sync/xrr_peer_report.cpp` | SE | ED | Lua collectors + sends; caller gates on !m_is_host, g_pGameLevel->bReady, Actor() |
| `xrr_proxy_drop_host_actor_wire_id` | `player/xrr_peer_proxy.cpp` | SE,ALD | C | zeroes s_host_actor_wire_id (+log) |
| `xrr_dump_possession_telemetry` | `sync/xrr_possession.cpp` | SE | E | logs the counters, then zeroes them (dump-then-zero) |
| `SESSION_RESET broadcast + ClearRichPresence` | `net/xrr_net_manager.cpp` | SE | ED | send to m_players.peers() (reads m_is_host, players before reset_owned_subsystems) |
| `Lua OnSessionEnd -> xrr_session_cleanup` | `xrr_core.script / xrr_net_client.script` | SE | ED | "Before the teardown, while alife and level objects are still valid"; nests set_game_loaded(false) and ~20 xrr_register_cleanup closures |
| `XrrMcmSync::reset` | `sync/xrr_mcm_sync.cpp` | SE | CK | clears maps; called on a peer only (host map is its own config) |
| `xrr_time_authority_reset` | `net/xrr_time_authority.cpp` | SE | C | 4 assignments |
| `XrrLink::close_session` | `net/xrr_link.cpp` | SE | E | CloseConnection / listen socket / DestroyPollGroup |
| `xrr_clear_monster_ability_state` | `mirror/xrr_mirror_apply.cpp` | SE,L2 | C | 2 clears + s_bulk_tl = {} |
| `xrr_restore_always_active` | `net/xrr_net_manager.cpp` | SE | E | psDeviceFlags2.set(rsAlwaysActive, prev): restores a console var |
| `XrrPendingJoin::clear` | `net/xrr_pending_join.h` | SE,GL | C | field zeroing |
| `XrrNetManager::shroud_release` | `net/xrr_net_manager.cpp` | SE | E | master volume, g_bDisableAllInput=false, AF_GODMODE_RT |
| `XrrWorldEntry::reset (xrr_world_entry_reset)` | `net/xrr_rpc_join.cpp` | SE | K | keeps m_coop_boot_latch (cleared only if m_pending_auto_rejoin), m_host_auto_attempted, m_shroud_on; leaves m_pending_clock_tf / m_pending_clock_recv_ms |
| `m_pending_join_notices.clear / XrrPendingRestore::clear` | `net/xrr_net_manager.cpp, player/xrr_pending_restore.cpp` | SE,L1 | C | field zeroing |
| `xrr_clear_synced_containers` | `sync/xrr_container_sync.cpp` | SE,L1 | C | 5 clears + 1 assign |
| `xrr_clear_pending_npc_lock` | `sync/xrr_npc_lock.cpp` | SE,L1 | C | 3 assigns |
| `xrr_item_facts_clear(reason)` | `sync/xrr_item_facts.cpp` | SE,L1 | E | host_clear + peer_clear + intent_clear_all_inflight; the census logs (reset_creation_diag, print_link_census, print_state_census) dump then zero |
| `xrr_item_mdata_hold_reset` | `sync/xrr_item_se_data.cpp` | SE,L1 | C | 1 assign |
| `xrr_world_objects_clear` | `sync/xrr_world_objects.cpp` | SE,L1 | C | 1 clear |
| `xrr_artifact_sync_clear` | `sync/xrr_artifact_sync.cpp` | SE,L1 | E | clears + xrr_artifact_release_sound (ref_sound::destroy) |
| `xrr_npc_lock_clear` | `sync/xrr_npc_lock.cpp` | SE,L1 | C | 4 clears + 6 assigns |
| `XrrNpcInfoSync::reset` | `sync/xrr_npc_info_sync.cpp` | SE | C | 2 clears |
| `xrr_trade_sync_clear` | `sync/xrr_trade_sync.cpp` | SE,L1 | C | 4 assigns + 1 clear |
| `xrr_destroyed_clear` | `sync/xrr_destroyable_sync.cpp` | SE,L1 | C | 2 clears |
| `xrr::idspace::host_free_all_leases` | `core/xrr_id_space.cpp` | SE | ED | host_free_lease: srv->FreeID into the engine generator; needs xrr_server() alive |
| `xrr_drop_all_gear_reservations` | `sync/xrr_possession.cpp` | SE | ED | Level().Server->FreeID; iterates mgr->peer_db() (kept across SE by design) |
| `xrr_possession_clear_pending` | `sync/xrr_possession.cpp` | SE | C | 4 clears |
| `xrr::idspace::peer_clear_lease_pool` | `core/xrr_id_space.cpp` | SE,GL(peer),LL(GL) | ED | FreeID into xrr_server() only when s_pool_world_gen == s_world_gen; logs; already run once by the nested GL(false) |
| `xrr::idspace::peer_drop_stashed_lease` | `core/xrr_id_space.cpp` | SE | C | 1 clear (+log) |
| `xrr::idspace::peer_reset_world_ids_latch` | `core/xrr_id_space.cpp` | SE,LL | C | 2 assigns |
| `xrr::worldseed::peer_drop_pending` | `sync/xrr_world_seed.cpp` | SE,RB,boot abort | C | clears + creationrows::peer_drop_pending (+logs) |
| `xrr_world_seed_clear` | `sync/xrr_world_seed.cpp` | SE,HSL | C | creation_rows_clear + squadrows::clear (3 sets under s_lock) + 2 clears |
| `xrr::worldrows::peer_reset(why)` | `sync/xrr_world_rows.cpp` | SE,LL,boot abort | C | s_peer = PeerRows{} + 1 clear (+log) |
| `xrr_world_rows_clear` | `sync/xrr_world_rows.cpp` | SE | C | s_cut = Cut{} + 2 clears |
| `xrr_physics_sync_reset` | `sync/xrr_physics_sync.cpp` | SE,L1 | ED | phys_broadcast().reset() (resets the shared XrrHostClock) + xrr_tele_reset -> peer_stop_effects StopParticles on live objects |
| `xrr_corpse_sync_reset` | `sync/xrr_corpse_sync.cpp` | SE,L1 | CD | corpse_broadcast().reset(), which resets the XrrHostClock the phys and vehicle modules also read |
| `xrr_heli_sync_reset` | `sync/xrr_heli_sync.cpp` | SE,L1 | C | 3 clears + 3 assigns |
| `xrr_mounted_gun_sync_reset` | `sync/xrr_mounted_gun_sync.cpp` | SE,L1 | ED | car->Action(eWpnActivate,0), cease_fire on each entry: needs the CCar objects alive (before L2) |
| `xrr_vehicle_sync_reset` | `sync/xrr_vehicle_sync.cpp` | SE,L1 | EDK | release(car) on kinematic cars via Level().Objects; keeps spawned rows re-defaulted ("A solo game may go on with these cars") |
| `XrrPdaSync::on_session_end` | `sync/xrr_pda_sync.cpp` | SE | C | role_clear + stash_clear + sterrain_clear (+log); map spots are not removed |
| `XrrSquadSync::clear` | `sync/xrr_squad_sync.cpp` | SE | ED | hide_spot (RemoveMapLocation), release_beacon (xrr_release_entity on alife); needs g_pGameLevel, ai().alife |
| `xrr_nameplates_reset` | `ui/xrr_nameplates.cpp` | SE | C | 1 clear |
| `xrr_tags_clear` | `sync/xrr_tag_sync.cpp` | SE | E | remove_map_spot per tag, publish_arrows (sticky_pointers::publish), xrr_tag_render_destroy (xr_delete UI icons) |
| `xrr_chat_clear` | `sync/xrr_chat.cpp` | SE | C | 1 clear + 1 assign |
| `xrr_player_roster_reset` | `player/xrr_player_roster.cpp` | SE | C | 1 clear |
| `xrr_map_focus_reset` | `sync/xrr_map_mark_sync.cpp` | SE | E | RemovePointLocation per shown owner; sticky_pointers::publish |
| `xrr_peer_pstor_reset` | `sync/xrr_peer_pstor.cpp` | SE | C | assigns/clears + xrr_peer_mdata_reset (disarm + s_cache.clear) |
| `xrr_world_mdata_reset` | `sync/xrr_world_mdata.cpp` | SE | C | 6 assigns/clears |
| `xrr_host_transition_reset` | `net/xrr_net_level_change.cpp` | SE | C | XrrHostTransition::reset: 5 assigns + 3 clears |
| `xrr_wounded_session_reset` | `sync/xrr_wounded.cpp` | SE | ED | end_hold (detach prop, view stop), exit_wounded (cam_Set, SetWeaponHideState, Lua notify); its send_edge is skipped because is_session_active() is already false after close_session |
| `xrr_wounded_render_destroy` | `ui/xrr_wounded_render.cpp` | SE | E | xr_delete(ui_shader) |
| `XrrPlayerManager::reset` | `player/xrr_player_manager.cpp` | SE | C | 5 clears; must run after reset_session_modules ("several of those read the maps cleared here") |
| `XrrPlayerDummyRegistry::clear` | `player/xrr_player_dummy_registry.cpp` | SE,L2 | C | 6 clears |
| `XrrLink::clear_handoff` | `net/xrr_link.cpp` | SE | C | clears under m_handoff_mutex + atomic stores; writes m_pending_close_reason outside the lock |
| `OnlineBulkAccumulator::reset` | `sync/xrr_online_bulk.cpp` | SE,L1 | C | 4 assigns |
| `XrrRpcDispatcher::flush` | `net/xrr_net_rpc.cpp` | SE | C | 2 clears + 1 assign under m_mutex |
| `xrr::nethealth::clear` | `net/xrr_net_health.cpp` | SE | C | 1 clear + 2 assigns |
| `xrr_peer_report_session_reset` | `sync/xrr_peer_report.cpp` | SE | C | s_pr = {} + 1 clear |
| `xrr_item_sent_caps_clear` | `net/xrr_item_intent_send.cpp` | SE | C | 2 clears |
| `xrr_teleport_sync_reset` | `sync/xrr_teleport_sync.cpp` | SE | C | s_dedup = {} |
| `xrr_player_sync_reset` | `player/xrr_player_sync.cpp` | SE,GL,HLC,HSL | C | s_player_sync = {} (+log) |
| `MirrorRegistry::begin_level_teardown` | `mirror/xrr_mirror_registry.cpp` | L1,L2 | CK | 7 clears; leaves the peer-world flag and m_last_flags/torches/goodwill for L2 ("No NPC release") |
| `XrrPlayerDummyRegistry::drop_deferred_equipped` | `player/xrr_player_dummy_registry.h` | L1 | C | 1 clear |
| `xrr_tags_on_level_change` | `sync/xrr_tag_sync.cpp` | L1 | EK | erase_tag (remove_map_spot) for kind-1 tags only; others kept; xrr_tag_render_destroy |
| `xrr_map_focus_on_world_entry` | `sync/xrr_map_mark_sync.cpp` | L1 | CK | s_sent_valid=false always; s_focus.clear() on a peer only |
| `XrrWorldEntry::reset_for_level` | `net/xrr_world_entry.h` | L1 | CK | 3 assigns; "Leaves the LOAD_LEVEL backlog and actor-state hold alone" |
| `XrrHostTransition::reset_for_level` | `net/xrr_net_level_change.cpp` | L1 | CK | 1 clear + 1 assign; the rest of the object is kept |
| `MirrorRegistry::clear` | `mirror/xrr_mirror_registry.cpp` | L2 | C | begin_level_teardown again + clears + xrr_clear_monster_ability_state |
| `xrr_peer_world_end` | `mirror/xrr_mirror_registry.cpp` | L2 | C | 1 assign + 1 clear |
| `sync_lua_session_flags(true)` | `net/xrr_net_manager.cpp` | L2,GL,SE | ED | pushes Lua globals; "Forced: a save load's proxies re-register at the old count" |
| `XrrZoneStateSync::reset` | `sync/xrr_zone_state_sync.cpp` | L2 | C | 1 clear |
| `xrr_possession_drop_level_pending` | `sync/xrr_possession.cpp` | L2 | C | 3 clears |
| `xrr_cleanup_monster_ability_effects` | `net/xrr_rpc_monster_ability.cpp` | L2 | ED | cleanup_psy_hit/vampire: stop sounds, HUD().SetRenderable, RemoveCamEffector, u_EventSend (skipped when Actor() is gone); "Drop, never Destroy" particles; xrr_tele_cleanup_peer_effects |
| `XrrAiBroadcast::reset` | `ai/xrr_ai_broadcast.cpp` | GL,HLC,HSL,SE(lua) | C | member + 3 static clears; no direct SE call |
| `XrrPhysBroadcast::reset / XrrCorpseBroadcast::reset (direct)` | `sync/xrr_physics_sync.cpp, sync/xrr_corpse_sync.cpp` | GL,HLC,HSL | CD | same as the *_sync_reset wrappers minus xrr_tele_reset; each resets the shared XrrHostClock |
| `set_game_loaded(true) steps` | `net/xrr_net_manager.cpp` | GL(true) | EK | m_live_sent=false (start-of-lifetime reset), peer_apply_stashed_lease, clear_boot_in_flight, held actor-state replay through dispatch_one, purge_type(PEER_LEVEL_REQUEST) |
| `xrr_clear_host_menu_block` | `net/xrr_net_manager.cpp` | CGamePersistent::game_loaded | C | 1 assign; runs from the engine, not from any xrRazom seam |
| `XrrPdaSync::on_world_reload` | `sync/xrr_pda_sync.cpp` | HSL | C | same three clears as on_session_end (+log) |
| `XrrHostTransition::clear_settle_deadline / clear_save_load_notify` | `net/xrr_host_transition.h` | HSL | C | 1 assign / 1 clear |
| `XrrWorldEntry::drop_held_actor_state` | `net/xrr_rpc_join.cpp` | LL | C | 1 clear (+log) |
| `XrrPdaSync::invalidate_stale_stash_anchors` | `sync/xrr_pda_stash.cpp` | LL | DK | prunes only entries whose anchor is gone from ai().alife(): partial |
| `XrrSquadSync::invalidate_local_anchors` | `sync/xrr_squad_sync.cpp` | LL | K | blanks spot/anchor/beacon per entry, keeps the entries |
| `xrr_msg_queue_drop_preceding` | `net/xrr_net_rpc.cpp` | LL | K | moves a monotonic watermark; never resets it |
| `xrr_peer_pstor_on_level_change` | `sync/xrr_peer_pstor.cpp` | LL | EK | flushes (Lua + send), then mdata on_level_change (send + disarm, which keeps s_cache), then clears |
| `xrr_peer_world_begin` | `mirror/xrr_mirror_registry.cpp` | ALD(peer) | K | sets s_peer_world = true (start-of-lifetime) + squadrows::clear |
| `xrr::idspace::host_reserve_lease_records_after_load` | `core/xrr_id_space.cpp` | ALD(host) | ED | re-reserves lease ids in the rebuilt generator |
| `xrr_forget_gear_reservations` | `sync/xrr_possession.cpp` | ALD | K | clears PeerDb rows' reserved marks only: "id records kept for continuity" |
| `XrrPeerDb::clear / load` | `player/xrr_peer_db.cpp` | ALD | EK | world-load seam only; skipped once after a keep-live transition (consume_peerdb_keep_live); reads the sidecar |
| `drain_pending_disconnects body` | `net/xrr_net_manager.cpp` | DISC | EDK | per-peer erases (host_free_lease FreeID, npc_lock_release_all, vehicle unseat, proxy release + send, focus send, force-unlock sends, Lua OnPlayerDisconnected) with 3 ordering comments; PeerDb row kept (mark_disconnected) |
| `xrr_wounded_on_local_actor_spawn` | `sync/xrr_wounded.cpp` | ASP | EK | forget_hold (view forget: stop hands/sound), sets s_entry_check_pending = TRUE (non-default), Lua notify when it was wounded |
| `xrr_net_global_shutdown` | `net/xrr_net_init.cpp` | SHUT | ED | releases 4 groups of file-static ref_sound before destroySound(), then XrrNetManager::destroy |
