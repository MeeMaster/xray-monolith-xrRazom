# Per-situation work of every call in `XrrNetManager::update()`

This is a read-only audit of `develop-mt` at HEAD `bee90da32`. Nothing was edited, built or committed. Paths are relative to `src/xrGame/xrRazom/` unless they start with `src/`.

Method:
- I read `update()` and every step it calls directly, along with every link, dispatcher and lifecycle function they touch.
- Four sonnet sub-audits traced the enqueuers of each tick: `run_frame_polls` 1–11, 12–22 and 23–33, plus the mirror drains, vehicle, gun, PDA and squad ticks. Their greps are reproduced in section D.
- I re-read these guards myself: `xrr_tick_pending_news` / `hosting_peers`, `xrr_tick_gravi_waves`, `xrr_wounded_frame`, `xrr::worldseed::tick` / `peer_settled`, `xrr_tick_trade_open`, `xrr_npc_lock_tick`, `xrr_tag_update`, `xrr_world_objects_tick`, `xrr_relation_sync_flush_tick` / `xrr_on_community_goodwill_written`, `xrr_tick_possession` / `xrr_note_avatar_item_reject`, `xrr_on_item_created_in_parent` / `host_session`, `xrr_on_weapon_shot`, `xrr_enqueue_parts_resync`.
- Where my reading contradicts a sub-audit, the correction is stated in place (section B).

## A. Facts that decide many cells

1. **Predicates** (`net/xrr_net_manager.h`):
   - `is_session_active() = m_is_host || m_link.is_peer_connected()`, so it is true in H0.
   - `has_active_peers() = is_peer_connected() || !m_players.peers().empty()`, so it is false in S and H0.
   - `xrr_is_host()` is `!mgr || mgr->is_host()` (`mirror/xrr_mirror_registry.cpp`), so it is **false in solo**.
   - `is_join_complete()` is true unless the process is a peer before join completes.
2. **Hosting starts only inside `update()`.** `start_host_auto` has exactly one caller, `XrrNetManager::maybe_host_auto_start` (grep `start_host\(_lan\|_auto\)\?(` over `src/`). `start_host` and `start_host_lan` are called only from `start_host_auto`. Every host process is therefore born from an S frame of `update()`.
3. **Joining starts in two places:**
   - `take_steam_join` inside `service_session_lifecycle`. It is fed by the Steam overlay callback `XrrOverlayJoinListener::on_join_requested` (`net/xrr_link.cpp`) and by the cold-start `+connect` in `xrr_steam_init` (`net/xrr_steam.cpp`). Neither is role-gated, so both run in M and S.
   - The menu's direct-IP `connect()`.
4. **`end_session` sets `m_game_loaded = false`** (`XrrNetManager::reset_session_flags`). Lua `xrr_session_cleanup` sets `_G.GameLoaded = false` (`xrr_core.script`; called from `OnSessionEnd` and `disconnect_with_error` in `xrr_net_client.script`). `actor_on_first_update` fires once per level load. So a process whose session ended *while a level stays loaded* has `game_live == false` for the rest of that level. Call that state **S′**.
   - In S′ nothing inside the two `if (game_live)` blocks runs: no mirror drains, no `run_frame_polls`.
   - Most "residue drains in solo after a session" paths are therefore unreachable until the next level load.
   - Before that load, `on_level_objects_removed` (Level_network.cpp → `xrr_on_level_objects_removed`) clears the mirror queues.
   - The **S** column below is solo from the start of a level (`game_live` true).
5. **M has two real sub-states.** The menu pump (`CMainMenu::OnFrame` → `xrr_menu_tick`, only while `!g_pGameLevel || !g_pGameLevel->bReady`) runs both:
   - with no session: column **M**;
   - with a session: a peer connecting from the menu, or a peer between levels / in the boot pump. This is column **Mc**, added because it changes several cells.
   - The menu does not tick while a ready level exists. A pause menu over a live level does not pump; whether `CActor::UpdateCL` runs while paused was not checked.
6. **PH.** The dispatcher has no hold gate: `dispatch_pending` / `dispatch_one` never read `pending_world_sync()`. The only readers of `pending_world_sync()` are:
   - `shroud_reconcile`;
   - `tick_peer_world_entry` (twice);
   - `run_player_streams`' first block;
   - `xrr_should_hold_load`;
   - `net/xrr_net_level_change.cpp`;
   - a Lua bind (grep `pending_world_sync()`).

   `run_player_streams` and `tick_peer_world_entry` test `game_live && !pending_world_sync()`, so the code expects `game_live` to be true during the hold. PH cells for calls inside `game_live` assume that. A PH frame with `game_live` false reduces to the ungated calls.
7. **No inbound message exists in S or M.**
   - `XrrLink::receive_host` returns 0 when `m_poll_group` is invalid (host only).
   - `receive_peer` returns 0 when `!m_client.is_connected()`.
   - `end_session` flushes the RPC queue, the budget backlog and the join flag (`XrrRpcDispatcher::flush`), and clears the link hand-off (`XrrLink::clear_handoff`).

   So every queue whose only pushers are RPC handlers is "–" in S and M.

## B. The table

Cell legend:
- **W**: real work possible (state change, send, Lua call, engine call).
- **w**: only bookkeeping with no observable effect (an idempotent reset, a throttle stamp, a counter nothing reads in that situation, a send to an empty recipient set).
- **–**: provably no effect.
- **r**: works only on residue left by an earlier situation.
- **?**: unproven.
- **W\***: W if the host sends to a peer in the hold. The dispatcher does not gate, but the sender side was not checked.

Columns M and Mc are "–" for everything inside `if (game_live)` (cited once: `game_live = m_game_loaded && g_pGameLevel`, and the menu has no level).

### B1. Top level and `service_session_lifecycle`

| call | file + function | M | Mc | S | H0 | H+ | PH | PL | evidence |
|---|---|---|---|---|---|---|---|---|---|
| frame dedup `m_last_update_frame` | net/xrr_net_manager.cpp `update` | W | W | W | W | W | W | W | Unconditional write. It decides which of N `CActor::UpdateCL` / `CXrrPeerAvatar::UpdateCL` calls runs the body. |
| `xrr_probe_frame` | net/xrr_perf_probe.cpp | W | W | W | W | W | W | W | Guard: `if (!g_xrr_perf_probe) return;` only, a console cvar. With it on, the frame probe works in solo and at the menu too. |
| `sync_lua_session_flags()` | net/xrr_net_manager.cpp | – | W | – | W | W | W | W | Writes `XrrSessionActive` / `XrrHosting` / `XrrPeerCount` only when one changes (`if (!force && active == … ) return;`). In M and steady S nothing changes. A new VM is forced by `set_game_loaded(true)` → `sync_lua_session_flags(true)`. |
| `m_link.drain_accepts(m_is_host)` | net/xrr_link.cpp | – | ? | r | W | W | – | – | `m_pending_accepts` is pushed only for `inbound` conns (listen socket) in `on_connection_changed`. S gets residue only from an accept that raced end_session; the `!hosting` branch then `CloseConnection` ("Session ended between callback and drain"). Mc: a host at the menu with its socket open was not traced. |
| `drain_pending_disconnects(L)` | net/xrr_net_manager.cpp | – | ? | r | W | W | – | – | `m_pending_disconnects` is pushed for inbound closes in `on_connection_changed` and by `XrrLink::close_peer`, both host-side. In H0 it logs "unregistered" conns. A registered peer's disconnect is processed in the H+ frame that turns into H0, with full release, lease free and `OnPlayerDisconnected`. |
| `take_steam_join()` → `join_host` | net/xrr_net_manager.cpp `service_session_lifecycle` | **W** | w | **W** | w | w | w | w | Only test: `if (m_is_host \|\| m_link.is_peer_connected())` → log "ignored". In M and S this is the only in-game Steam overlay join path. Mc while still connecting (not yet `is_peer_connected`) would call `join_host` again; that edge was not traced. |
| `take_client_connected` → `OnConnected` | same | – | W | W | – | – | – | – | `m_pending_client_connected` is set only by `XrrLink::poll_loop` after HELLO is sent on an outbound connect. It fires in whatever situation the join began: the menu, or S (overlay join in game). |
| `m_pending_session_reset` → `end_session` | same | – | W | – | – | – | W | W | Set only by `request_session_reset`, whose callers are `boot_abort_reason` and `boot_abort_no_cut` (net/xrr_net_level_change.cpp, peer boot) and net/xrr_rpc_world.cpp `if (!mgr->is_host())`. Cleared in `reset_owned_subsystems`. |
| `take_session_lost` → `end_session`, `OnSessionLost` | same | – | W | – | – | – | W | W | `m_pending_session_lost` is stored only in the outbound (`!inbound`) close branch for `conn == m_client.connection()` (net/xrr_link.cpp `on_connection_changed`). |
| `pull_inbound_messages` | net/xrr_net_manager.cpp | – | W | – | W | W | W | W | See A7. On the host, HELLO is handled inline (`xrr_on_hello_received`), including in H0. |
| `m_rpc.dispatch_pending_join(L)` | net/xrr_net_rpc.cpp | – | W | – | r | W | W | W | `if (!m_join_flow_pending) return;`. The flag is set in `enqueue` and `requeue_superseded_boot`. HELLO never enqueues, so H0 only sees residue from a peer that just left. |
| `shroud_reconcile` | net/xrr_net_manager.cpp | – | W | – | – | – | W | W (once) | The work branch is `!m_is_host && pending_world_sync()`. The flag is set only in `handle_load_level` paths (net/xrr_rpc_join.cpp) and reset by `xrr_world_entry_reset` at end_session. The release branch needs `shroud_on()`, which only the peer branch sets. `reset_session_flags` releases it. PL: a release on the frame the flag clears, if `xrr_should_hold_load` did not already release it. |
| `maybe_host_auto_start(L)` | net/xrr_net_manager.cpp | – | – | **W** | w | w | w | w | Guard: `host_auto_attempted() \|\| !g_pGameLevel \|\| !bReady \|\| !Actor() \|\| fake_start`. It marks the latch once per local actor net_Spawn (`rearm_host_auto`). It starts hosting only when `host_session_intended()` (`xrr_setting(XRR_SET_HOST_SESSION) && !m_is_host && !is_peer_connected()`), i.e. only in S, then calls Lua `OnHostAutoStarted`. |

### B2. First `game_live` block

| call | file + function | M | Mc | S | H0 | H+ | PH | PL | evidence |
|---|---|---|---|---|---|---|---|---|---|
| `check_coop_boot_landing(L)` | net/xrr_net_manager.cpp | – | – | **W** | – | – | w | w | `if (m_is_host \|\| !consume_coop_boot_latch()) return;`. The latch is armed only on peer boots (`arm_coop_boot_latch` in net/xrr_rpc_join.cpp, and `consume_pending_auto_rejoin` in net/xrr_world_entry.h). It deliberately survives `xrr_world_entry` reset. Its whole purpose is the S frame after a boot whose session died ("fake_start with no session"), and it calls Lua `OnCoopBootLost`. On a peer it only consumes the latch. |
| `replay_deferred_client_ready(L)` | net/xrr_net_manager.cpp | – | – | – | – | W | – | – | Filled by `defer_client_ready` (net/xrr_net_rpc.cpp, CLIENT_READY on the host). `drop_conn` removes a leaver's entries in `drain_pending_disconnects`. Cleared in `reset_for_level` and by host transition reset. |
| `replay_deferred_load_level(L)` | net/xrr_net_manager.cpp | – | – | – | – | – | W | W | Filled by `defer_load_level` (net/xrr_net_rpc.cpp, peer LOAD_LEVEL). Cleared by the world-entry reset (net/xrr_rpc_join.cpp). |

### B3. Second `game_live` block (not counting `run_frame_polls`)

| call | file + function | M | Mc | S | H0 | H+ | PH | PL | evidence |
|---|---|---|---|---|---|---|---|---|---|
| `fire_pending_join_notices(L)` | net/xrr_net_manager.cpp | – | – | – | **W** | W | – | – | The pushers are `queue_join_notice` from the HELLO rejects in net/xrr_net_handshake.cpp (10 sites). A rejected joiner never enters `peers()`, so this is H0 work. The other pushers are the host transition and save-load blocks (net/xrr_net_level_change.cpp, `is_host()` / peers in flight). Cleared in `reset_session_flags`. Notices queued at the menu fire on the next live frame. |
| `m_pending_restore.tick(...)` | player/xrr_pending_restore.cpp `XrrPendingRestore::tick` | – | – | – | – | – | W | W | Set only by the peer WORLD_CREATE path (net/xrr_rpc_join.cpp `pending_restore().set` / `set_quickslots` / `set_mdata`). Cleared at end_session and `reset_level_state`. |
| `send_peer_live_if_settled()` | net/xrr_net_manager.cpp | – | – | – | – | – | W | W | `if (m_is_host \|\| m_live_sent \|\| !is_session_active()) return;`. Sends PEER_LIVE once. It has no hold test, so it can fire in PH. |
| `m_rpc.dispatch_pending(L)` | net/xrr_net_rpc.cpp | – | – | – (w with the probe on) | r | W | W | W | See A7. On an empty queue the only effect is `xrr_probe_note_inbound(0,…)` when `g_xrr_perf_probe` is set. |
| `drain_pending_mirror_spawns` | mirror (`MirrorRegistry`) | – | – | – | – | – | W | W | The only pusher is `enqueue_spawn`, from `read_online_entry` (ALIFE_ONLINE_BULK / ALIFE_ENTITY_ONLINE handlers, net/xrr_rpc_alife.cpp). |
| `drain_pending_mirror_setups` | mirror | – | – | – | – | – | W | W | `push_mirror_setup`, from `reonline_mirror` and the spawn drain. |
| `drain_spawned_script_anims` | mirror | – | – | – | – | – | W | W | `on_mirror_net_spawn`, from `xrr_on_object_net_spawn` under `is_session_active()` and then `!is_host()`. It also needs `m_script_anims`, which is network-fed. |
| `drain_pending_weapon_changes` | mirror | – | – | – | – | – | W | W | `defer_weapon_change`, from `apply_weapon_change` (ALIFE_NPC_WEAPON_CHANGE handler). |
| `drain_pending_slot_activations` | mirror | – | – | – | – | W | W | W | `queue_arm`, from `ensure_weapon` or `rearm`. It needs an avatar or a mirror. The host avatar path is `xrr_on_object_net_spawn` with `is_host()` for a dummy, and `handle_player_equipped`. |
| `drain_pending_grenades` | mirror | – | – | – | r | W | W | W | `enqueue_grenade`, from the GRENADE_THROW and PLAYER_GRENADE_THROW handlers only. |
| `xrr_vehicle_tick(this)` | sync/xrr_vehicle_sync.cpp | – | – | – | w | W | W | W | `if (!mgr \|\| !g_pGameLevel \|\| !mgr->is_session_active()) return;`. In H0 `motion_tick` adds to `s_housekeep_accum`, walks `s_cars` and clears `damage_dirty`, with no send (`may_send` is false). `s_cars` is filled ungated by the Car.cpp spawn hook, so it is populated in S too, but the tick returns there. |
| `xrr_mounted_gun_replay_tick()` | sync/xrr_mounted_gun_sync.cpp | – | – | – | r | W | W\* | W | No guard. `s_replayed` / `s_firing` are filled only by `xrr_handle_mounted_gun_state` (RPC). In H0, an id left by a departed driver gets `car->Action(eWpnActivate, 0)`, which is an engine call on residue. |

### B4. `run_frame_polls` (33 ticks, all inside `game_live`)

| # | call | file + function | S | H0 | H+ | PH | PL | evidence (enqueuer and guard) |
|---|---|---|---|---|---|---|---|---|
| 1 | `xrr_creation_rows_host_tick` (site `if (m_is_host)`) | sync/xrr_creation_rows.cpp | – | w | W | – | – | The only pusher is `xrr_on_alife_object_added` (from src/xrGame/alife_simulator_base2.cpp `register_object`, unguarded), guarded by `host_session()` and then `has_active_peers()`. In H0 it runs `log_stats_once_a_second()` (logs only nonzero counters) and drops the queue on `!has_active_peers()`. |
| 2 | `squadrows::host_flush` (site `if (m_is_host)`) | sync/xrr_squad_rows.cpp | – | w (r) | W | – | – | It takes `s_lock` every frame. `s_dirty` is filled by `xrr_on_alife_squad_changed` (src/xrGame/alife_online_offline_group.cpp, which can run on the a-life thread), guarded by `host_session() && has_active_peers()`. H0 sees only residue. |
| 3 | `squadrows::peer_tick` (site `else`) | sync/xrr_squad_rows.cpp | – | – | – | W | W | It runs in S but returns on `s_parked.empty()`. `park` is reached from `peer_apply` ← `read_online_entry` (RPC). `xrr_peer_world_begin` clears it. |
| 4 | `xrr_player_sync_poll_equipped` (site `!m_is_host \|\| peers`) | player/xrr_player_sync.cpp | – | – | W | W | W | Called in S, where `!is_session_active()` returns. In H0 the call site skips it ("a join re-seeds via send_full/send_equipped"). In PH it does throttle and baseline writes, and sends are held while `pending_restore().has_pending()`. |
| 5 | `xrr_player_quickslots_poll` | player/xrr_player_sync.cpp | – | – | – | W | W | `if (!mgr \|\| mgr->is_host()) return;` then `!is_session_active() \|\| !is_game_loaded()`. |
| 6 | `xrr_peer_progress_poll` | sync/xrr_peer_report.cpp | – | – | – | w | W | `progress_reportable()`: `is_host() \|\| !is_session_active()` returns false. It stays unarmed until the progress restore arrives. |
| 7 | `xrr_tick_gravi_waves` | net/xrr_rpc_monster_ability.cpp | – | – | – | W\* | W | No guard. The only pusher of `s_active_waves` is `launch_gravi_wave` ← `xrr_apply_monster_ability_effect` ← `dispatch_one` case MONSTER_ABILITY_EFFECT, whose senders are host-side. It also drains `s_timed_particles` (same handler). Cleared only in `xrr_cleanup_monster_ability_effects` (`on_level_objects_removed`), not at end_session. |
| 8 | `xrr_tick_container_suppression` | sync/xrr_container_intent.cpp | r | **W** | W | W | W | Writers: `xrr_suppress_if_container` (guard `is_session_active()`; from `CScriptGameObject::TransferItem`, `UIActorMenuDeadBodySearch` `move_item_from_to`, and possession) and `xrr_apply_container_put` (host handler). So the host's own box moves fill it in H0. It is never cleared by any reset; entries age out after 2 s. |
| 9 | `xrr_tick_container_refresh` | sync/xrr_container_sync.cpp | – | r | W | W | W | All pushers of `s_pending_refresh` are host ITEM_INTENT handlers, peer-gated sends, or peer handlers (sub-audit list). Cleared at end_session and level change. |
| 10 | `xrr_tick_intent_takes` | sync/xrr_container_intent.cpp | r (clear) | r (clear) | – | W | W | The only pusher is `queue_container_take` ← `xrr_route_transfer_item`, guarded by `!is_session_active() \|\| is_host() → return false`. The tick only clears when `!is_session_active() \|\| is_host()`. |
| 11 | `xrr_tick_window_creates` | sync/xrr_container_intent.cpp | – | – | – | W | W | `xrr_note_client_alife_create`: `!xrr_is_peer_session()`, then `!peer_chain_window()`. The window is set only by `xrr_patch_workshop.script` (`SetPeerChainWindow`). |
| 12 | `xrr_tick_deferred_box_send` | sync/xrr_container_sync.cpp | – | r | W | – | – | `xrr_schedule_deferred_box_send` ← `handle_container_open` (RPC, `!is_host()` return). The H0 residue sends `xrr_send_container_ready` toward a closed conn. |
| 13 | `xrr_tick_deferred_trader_ready` | sync/xrr_container_sync.cpp | – | r | W | – | – | `xrr_schedule_trader_ready` ← `handle_container_open`. It drops entries whose `netid_by_conn` is 0. |
| 14 | `xrr_tick_pending_news` | net/xrr_rpc_world.cpp | w | w / r | W | w | w | Empty path: `s_pending_news_sound.clear()`. The pusher `xrr_queue_game_news` (from script_game_object_inventory_owner.cpp, unguarded) and the Lua bind `xrr_set_news_sound` are guarded by `hosting_peers()` = `is_host() && has_active_peers()`. Not in any reset; news queued in H+ is still sent in the next frame. |
| 15 | `xrr_disguise_host_tick` | sync/xrr_disguise_sync.cpp | – | r | W | – | – | `!is_host()` returns. In H0, `if (!has_active_peers()) { if (!s_disguise_mem.empty()) s_disguise_mem.clear(); return; }`. |
| 16 | `xrr_relation_sync_flush_tick` | sync/xrr_relation_sync.cpp | – | r | W | – | – | `xrr_request_relation_sync` ← `apply_to_peer` ← `share_with_peers` / `xrr_handle_peer_goodwill` (`!is_host()` returns), and ← `xrr_handle_peer_npc_hit` (RPC). The engine hook `xrr_on_community_goodwill_written` (relation_registry.cpp) returns on `!is_session_active() \|\| !g_pGameLevel`, and in H0 loops an empty `peers()`. Not in any reset; idle slots self-erase after 250 ms. |
| 17 | `xrr_peer_progress_delta_tick` | sync/xrr_peer_report.cpp | – | – | W | – | – | `!is_host() \|\| !has_active_peers()` returns. |
| 18 | `xrr_tick_pending_item_props` | sync/xrr_container_sync.cpp | – | r | W | W | W | Host pushers are RPC handlers (`xrr_apply_container_put`, `xrr_handle_player_item_drop`, `xrr_host_process_sell`) and avatar paths. Peer pushers are the ITEM_SPAWN / ITEM_MOVE handlers, the gift path (Lua `xrr_spawn_actor_item`, applied only under `XrrIsClient()`), and `inject_at_world_create`. **Correction:** the sub-audit's H0 "W (host paths)" should be r, because every host pusher needs a peer message or an avatar. |
| 19 | `xrr_tick_possession` | sync/xrr_possession.cpp | – | r | W | – | – | The pushers need an avatar: `defer_avatar_drop` (RPC), `xrr_queue_avatar_materialize` (CLIENT_READY), and `xrr_note_avatar_item_reject` (guard `!is_host() \|\| !is_session_active()`, then `xrr_is_player_dummy(parent)`, then dead). |
| 20 | `xrr_item_facts_host_tick` (site `is_host()`) | sync/xrr_item_facts_host.cpp | – | **W** | W | – | – | Pushers `xrr_on_item_created_in_parent` (alife_simulator_base.cpp, xrServer_process_spawn.cpp) and `xrr_on_world_item_reject` (xrServer_process_event_reject.cpp) are gated only by `host_session()` = `is_session_active() && is_host() && g_pGameLevel`, with no peer test. H0 queues and drains, and serialises snapshots (`xrr_capture_item_se_blob`) before `send_rpc_world`. |
| 21 | `xrr_item_facts_peer_tick` (site `else`) | sync/xrr_item_facts_peer.cpp | – | – | – | W | W | It runs in S, but its four queues have only RPC-handler pushers. |
| 22 | `xrr_tick_pending_explosions` | sync/xrr_destroyable_sync.cpp | – | – | – | W | W | The only pusher is `xrr_handle_explosive_explode` (EXPLOSIVE_EXPLODE). The engine hook `xrr_on_explosive_exploded` only sends (`!is_host()` returns). |
| 23 | `xrr_world_objects_tick` | sync/xrr_world_objects.cpp | – | – | – | W | W | `if (s_pending_fixups.empty()) return;`. The only pusher is `spawn_world_object` ← `xrr_handle_world_object_spawn` (WORLD_OBJECT_SPAWN). |
| 24 | `xrr::worldseed::tick` | sync/xrr_world_seed.cpp | w | W | W | W | W | It counts `s_postload_frames` every frame (`if (g_pGameLevel && Device.dwPrecacheFrame == 0) ++… else = 0`). The only reader is `peer_settled()`, from `apply_entry` (sync/xrr_creation_rows.cpp, peer path), so it is unread in S and on hosts. `flush_se_mutations`: `s_se_dirty` is filled by `xrr_mark_se_object_dirty` (guard `!is_session_active()` returns; `is_host() && xrr_is_world_fixture_se`; from Lua `MarkSeObjectDirty`). So H0 fills it, and the flush clears it on `!has_active_peers()`. The other three sub-calls are peer- and RPC-fed. |
| 25 | `xrr_npc_lock_tick` | sync/xrr_npc_lock.cpp | – | **W** | W | – | – | `xrr_npc_lock_try` ← `xrr_talk_host_lock` (guard `!is_session_active() \|\| !is_host()` returns; from `CActor::RunTalkDialog`) and the host NPC_LOCK handler. The host's own talk locks an NPC in H0, and the tick times it out after 300 s via `xrr_host_force_unlock_npc`. |
| 26 | `xrr_trade_lock_tick` | sync/xrr_npc_lock.cpp | w | W | W | W | W | First line: `if (s_trade_ui_open \|\| !holds_trade_lock()) { s_trade_watchdog_deadline = 0; return; }`. `xrr_trade_acquire_lock` (`CUIGameSP::StartTrade`) returns at `!is_session_active()` in S, but sets the host lock in H0. |
| 27 | `xrr_tick_trade_open` | sync/xrr_trade_sync.cpp | – | – | – | W | W | `if (s_pending_trade_npc == u16(-1)) return;`. Set by `xrr_schedule_trade_open` ← `xrr_trader_ready_arrived` (peer CONTAINER_READY handler) and `xrr_trade_open_after_lock` (NPC_LOCK_RESULT). |
| 28 | `xrr_wounded_frame(L)` | sync/xrr_wounded.cpp | w | w | W | W | W | `s_hud = {}`, then on `!is_session_active()` `end_hold()` plus four zeroes. In S every target is already zero: `s_hold_was_valid` is set only by `begin_hold`, reachable only past that guard. The console `xrr_wounded_debug` can enter the wounded state in S (`armed()` via `s_debug`), but the frame still takes the S branch. In H0 the full body runs, but there are no avatars to rescue. The S-branch `end_hold` is a second line after `xrr_wounded_session_reset` in end_session. |
| 29 | `xrr_tag_update` | sync/xrr_tag_sync.cpp | – | **W** | W | W | W | `if (!g_pGameLevel \|\| (s_tags.empty() && !s_arrows_dirty)) return;`. `apply_place` ← `commit` ← `xrr_tag_keypress` (ActorInput.cpp) and `xrr_tag_place_from_map` (UIMapWnd.cpp), both guarded by `!is_session_active()`, so the host tags in H0. Also ← `xrr_tag_apply_wire` (RPC). `xrr_tags_clear` runs at end_session. |
| 30 | `xrr_map_focus_update(this)` | sync/xrr_map_mark_sync.cpp | – | W | W | – | W | `!g_pGameLevel \|\| !is_session_active() \|\| !is_join_complete()`. In H0 it keeps `s_sent` state and calls `send_focus` to an empty set. |
| 31 | `xrr_peer_pstor_tick` | sync/xrr_peer_pstor.cpp | – | – | – | W\* | W | `is_host() \|\| !s_armed \|\| !L`. `s_armed` is set by `handle_restore` (PEER_PSTOR RESTORE, peer). |
| 32 | `xrr_peer_mdata_tick` | sync/xrr_peer_mdata.cpp | – | – | – | – | W | It is armed only by `xrr_peer_mdata_fire_if_ready`, which `tick_peer_world_entry` calls under `!pending_world_sync()`. |
| 33 | `xrr_world_mdata_tick` | sync/xrr_world_mdata.cpp | – | – | W | – | – | `!is_host() \|\| !L \|\| !has_active_peers()` returns. |

### B5. After the `game_live` blocks

| call | file + function | M | Mc | S | H0 | H+ | PH | PL | evidence |
|---|---|---|---|---|---|---|---|---|---|
| `refresh_peer_view_caches` | net/xrr_net_manager.cpp | w | w | w | w | W | w | w | Rebuild branch: `m_is_host && game_live && peers`. The else branch does `m_sched_peer_views.clear()` and `xrr_crow_set_clear()`, which zeroes the crow stat counters (`mirror/xrr_mirror_registry.cpp`). |
| `run_host_broadcasts`: `m_ai_broadcast.on_host_tick`, `m_phys_broadcast.on_host_tick`, `m_corpse_broadcast.on_host_tick`, `xrr_artifact_pos_host_tick`, `xrr_heli_host_tick`, `xrr_mounted_gun_host_tick`, `xrr_level_music_host_tick` (7) | net/xrr_net_manager.cpp | – | – | – | – | W | – | – | Step guard: `!m_is_host \|\| !game_live \|\| peers().empty() \|\| settling(...)`. |
| `flush_host_npc_edges`: `flush_edges`, `flush_npc_shots` | ai/xrr_ai_broadcast.cpp | – | – | – | – (r) | W | – | – | Step guard: `!m_is_host \|\| !game_live \|\| peers().empty()`. Fill sites: `queue_edge` returns on `peers().empty()`, and `note_npc_shot` is reached from `xrr_on_weapon_shot` after `!is_host() \|\| !has_active_peers()` returns. H0 can hold only H+ residue, and it is not flushed until the next join. |
| `run_peer_physics`: `m_phys_broadcast.on_peer_tick`, `m_corpse_broadcast.on_peer_tick`, `xrr_mounted_gun_peer_tick` | net/xrr_net_manager.cpp | – | – | – | – | – | W | W | `m_is_host \|\| !game_live \|\| !is_peer_connected()` returns. There is no hold test, so it runs in PH. |
| `tick_peer_world_entry`: `xrr_peer_mdata_fire_if_ready` | same | – | – | – | – | – | – | W | `!m_is_host && game_live && !pending_world_sync()`. |
| `tick_peer_world_entry`: joined-dead kill | same | – | – | – | – | – | – | W | `join_died() && !m_is_host && game_live && !pending_world_sync() && last_alive`. |
| `xrr_player_sync_tick` | player/xrr_player_sync.cpp | – | – | – | – | W | – | W | Site: `game_live && !pending_world_sync() && (host ? peers : connected)`. |
| `flush_actor_shots` | net/xrr_net_manager.cpp | – | – | – | **W** | W | w | W | Site: `game_live && (m_is_host \|\| connected)`. `note_actor_shot` ← `xrr_on_weapon_shot` (guard `!is_session_active()` returns) fills in H0. The flush zeroes the count: "an unflushed count would burst-replay on the first join". |
| `xrr_player_inventory_tick` | player/xrr_player_sync.cpp | – | – | – | – | – | W | W | Site: `!m_is_host`. Then `!is_game_loaded()`, `pending_restore().has_pending()`, `!inv_force_send`. |
| `xrr_tick_pending_parts_resync` | net/xrr_item_intent_send.cpp | – | – | – | **W** | W | W | W | Site: `game_live && (host \|\| connected)`. `xrr_enqueue_parts_resync` (guard `!is_session_active()` returns) ← `xrr_mark_se_object_dirty` for items. In H0 that leads to `xrr_broadcast_item_state` (blob capture runs Lua) to nobody. "Parts resync drains on both sides, peerless too, or it banks up for the first join." |
| `XrrPdaSync::update` | sync/xrr_pda_sync.cpp | – | ? | – | – | – | W | W | `if (!mgr \|\| mgr->is_host() \|\| !is_session_active()) return;`. `s_pending` / `s_parked_adds` are filled by peer handlers and survive a peer level change. In Mc, `role_tick` with a non-empty `s_pending` reaches `Level().Objects.net_Find` with no level; not traced. |
| `XrrSquadSync::update` | sync/xrr_squad_sync.cpp | – | w | – | – | W | W | W | `!is_session_active()` returns. Host: `!has_active_peers()` returns. Peer: `s_reg.empty()` returns, then the 500 ms stamp, then `render()`, which returns on `!g_pGameLevel`. `s_reg` survives a level change. |
| `update_connection_health` | net/xrr_net_manager.cpp | w | W | w | w | W | W | W | `try_consume_window` stamps `s_next_ms` every 1 s window. With no level, `evaluate(empty)` clears the indicator, which is real in Mc (a peer between levels). The host only watches `is_ready` peers. |
| stats: `m_mirrors.sample_stats`, `xrr_stats_maybe_log` | net/xrr_net_manager.cpp, core/xrr_perf_stats.h | – | W | – | **W** | W | W | W | Gate: `is_session_active()`. In H0 it logs `[xrr-stats]` every 10 s. |
| unpause edge `xrr_net_unpause_for_multiplayer`, `m_had_peers` | net/xrr_net_manager.cpp | w | w | w | w | W | w | w | `m_is_host && !m_had_peers && has_peers`: the H0→H+ edge. `m_had_peers` is reset in `reset_session_flags`. |

## C. Answers

### 1. W in S (solo, level live from the start)

These calls must stay role-independent.

| call | what it does in solo | observable if it stopped |
|---|---|---|
| `maybe_host_auto_start` | The **only** place hosting starts (A2). With `xrr_host_session` set, it opens the socket and calls `OnHostAutoStarted`. It also marks the once-per-net_Spawn latch. | Yes: the co-op host could never start. |
| `service_session_lifecycle` → `take_steam_join` → `join_host` | Consumes a Steam overlay "Join Game" or cold-start `+connect` while in solo. | Yes: an overlay join from inside a solo game would be ignored (latched until the menu pump consumes it). |
| `service_session_lifecycle` → `take_client_connected` → `OnConnected` | Fires once the overlay join started in S completes. | Yes: the connected-dialog flow. |
| `check_coop_boot_landing` | After a peer boot whose session died mid-load, the solo fake_start world calls `OnCoopBootLost` (return to menu). | Yes: the player would be stranded in an empty fake_start world. |
| `xrr_probe_frame` | Frame probe, cvar-gated. | Only with `g_xrr_perf_probe` on: no probe output in solo. |
| frame dedup | Bookkeeping that decides which UpdateCL runs the body. | Not on its own. |

Everything else in S is **w** or **–**:
- `sync_lua_session_flags` writes only on a flip, and S never flips except via `maybe_host_auto_start`, whose `enter_session` forces the sync itself.
- `refresh_peer_view_caches` else branch: clears empty containers and zeroes crow stats, which nothing logs outside a session.
- `update_connection_health`: a window stamp and `evaluate(empty)`; `nethealth::clear()` already ran at end_session.
- `xrr::worldseed::tick` counter: unread in S. It is re-zeroed by `peer_drop_pending` at rows BEGIN (`xrr::worldrows::peer_begin`) before any peer read.
- `xrr_wounded_frame`: all of its targets are already zero in S.
- `xrr_trade_lock_tick`: zero-writes a value that is already zero.
- `xrr_tick_pending_news`: clears an empty string.
- `dispatch_pending`: a probe note with the cvar on.
- Ticks 3, 4, 21: called, return empty.

No queue has a solo enqueuer. That covers `s_pending_news`, `s_active_waves`, all three possession queues, the explosion and world-object queues, the relation slots, NPC locks, tags and trade-open. Every one has a pusher guarded by `is_session_active()` / `hosting_peers()` / `host_session()` or reachable only from an RPC handler (A7).

The one S queue that can be non-empty is tick 8's suppression map, and only as residue (C5). Other residue arrives only in S′, where `game_live` is false (A4).

### 2. W in M (menu)

- **M (no session):**
  - `take_steam_join` (the menu path of the Steam overlay or cold-start join);
  - `xrr_probe_frame` (with the cvar on);
  - the frame dedup.
  - Everything else is "–" or w (`update_connection_health` window, `refresh_peer_view_caches` else branch).
- **Mc (a session at the menu: a peer connecting from the menu, or between levels):**
  - `sync_lua_session_flags`;
  - `take_client_connected` / `OnConnected`;
  - the `m_pending_session_reset` and `take_session_lost` teardowns;
  - `pull_inbound_messages`;
  - `dispatch_pending_join`;
  - `shroud_reconcile` (the shroud is raised from `handle_load_level`);
  - `update_connection_health` (clears the indicator);
  - the stats block;
  - `XrrSquadSync::update` (w);
  - `XrrPdaSync::update` (?).
- None of the `game_live` blocks run in M or Mc.

### 3. W in H0 (hosting, zero peers)

**Join-path and session plumbing:**
- `drain_accepts`;
- `drain_pending_disconnects`;
- `pull_inbound_messages` (inline HELLO, including rejects);
- `fire_pending_join_notices` (HELLO-reject notices are H0 work by construction);
- `sync_lua_session_flags` (hosting flips).

**Bookkeeping that bounds or seeds state for a later joiner:**
- `xrr_item_facts_host_tick` (20): host item-creation facts are queued and drained without a peer test.
- `xrr::worldseed::tick` (24): clears `s_se_dirty` filled by `MarkSeObjectDirty`.
- `xrr_tick_pending_parts_resync`: drains so it "does not bank up for the first join".
- `flush_actor_shots`: zeroes the shot count, "would burst-replay on the first join".
- `xrr_tick_container_suppression` (8): ages host box-move suppressions.
- `xrr_npc_lock_tick` (25): times out the host's own talk locks.
- `xrr_trade_lock_tick` (26): host trade lock watchdog.
- `xrr_tag_update` (29): host's own tags.
- `xrr_map_focus_update` (30): keeps `s_sent` so the first send is a diff.

**Housekeeping and logs:**
- `xrr_vehicle_tick` (w).
- `xrr_creation_rows_host_tick` (w: stats and queue drop).
- `squadrows::host_flush` (w: lock).
- `xrr_wounded_frame` (w: the body runs).
- The stats log.

**Residue only (r):** 9, 12, 13, 15, 16, 18, 19, the grenade drain, the mounted-gun replay, `dispatch_pending` / `dispatch_pending_join`, and NPC edges/shots.

### 4. Role split over the 85 call rows of B (each sub-call counted on its own; the frame dedup, W everywhere, left out of the three lists)

"W" means W or W\* in at least one column of that side. Host = H0/H+, peer = Mc/PH/PL. Rows with no W on either side but W in S/M are listed separately.

**W on both host and peer (24):**
`xrr_probe_frame`, `sync_lua_session_flags`, `pull_inbound_messages`, `dispatch_pending_join`, `dispatch_pending`, `drain_pending_slot_activations`, `drain_pending_grenades`, `xrr_vehicle_tick` (host H+), `xrr_mounted_gun_replay_tick`, `xrr_player_sync_poll_equipped` (4), `xrr_tick_container_suppression` (8), `xrr_tick_container_refresh` (9), `xrr_tick_pending_item_props` (18), `xrr::worldseed::tick` (24), `xrr_trade_lock_tick` (26), `xrr_wounded_frame` (28), `xrr_tag_update` (29), `xrr_map_focus_update` (30), `XrrSquadSync::update`, `flush_actor_shots`, `xrr_tick_pending_parts_resync`, `xrr_player_sync_tick`, `update_connection_health`, stats block.

**Host-only (27):**
`drain_accepts`, `drain_pending_disconnects`, `replay_deferred_client_ready`, `fire_pending_join_notices`, ticks 1, 2, 12, 13, 14, 15, 16, 17, 19, 20, 25, 33, `refresh_peer_view_caches` (rebuild branch), the 7 `run_host_broadcasts` ticks, the 2 `flush_host_npc_edges` calls, and the unpause edge.

**Peer-only (30):**
- `take_client_connected` (in Mc; also in S as a connecting peer);
- `m_pending_session_reset`, `take_session_lost`;
- `shroud_reconcile`;
- `replay_deferred_load_level`, `m_pending_restore.tick`, `send_peer_live_if_settled`;
- 4 mirror drains: spawns, setups, script anims, weapon changes;
- ticks 3, 5, 6, 7, 10, 11, 21, 22, 23, 27, 31, 32;
- `run_peer_physics` ×3;
- `tick_peer_world_entry` ×2;
- `xrr_player_inventory_tick`, `XrrPdaSync::update`.

**Neither role; W only in S/M (3):** `maybe_host_auto_start`, `take_steam_join`, `check_coop_boot_landing`. All three must survive a refactor that runs nothing in solo.

Reconciliation with the prior audit's 6/8/19 split of `run_frame_polls`:
- Of the 19 "both / data" ticks, only 4, 8, 9, 18, 24, 26, 28, 29 and 30 do real work on both sides.
- 7, 10, 11, 22, 23 and 27 are peer-only in effect.
- 12, 13, 14, 16, 19 and 25 are host-only in effect.
- Corrected split of the 33 ticks: host-only 12 (1, 2, 12, 13, 14, 15, 16, 17, 19, 20, 25, 33), peer-only 12 (3, 5, 6, 7, 10, 11, 21, 22, 23, 27, 31, 32), both 9 (4, 8, 9, 18, 24, 26, 28, 29, 30).
- Three ticks are called on the "wrong" role and return empty there: 3 and 21 (the `else` branches, so they also run in S) and 4 (called in S). Four ticks in the 12-host list have H0 work that a joiner depends on: 20 and 25 do real work, while 1 and 2 do bookkeeping (w).

### 5. Filled in one situation, drained in another

| queue | filled | drained / effect elsewhere | reset coverage |
|---|---|---|---|
| `m_link.m_pending_join_steam64` | Steam callback in any situation | M (menu pump) or S/any `update()`; in a session it is logged and dropped | `exchange(0)` on read |
| coop boot latch | peer boot (net/xrr_rpc_join.cpp) | S (fake_start after a dead session) | survives `xrr_world_entry` reset by design |
| host auto latch | net_Spawn rearm | first ready-level frame in any role | `rearm_host_auto` only |
| join notices | at the menu (HELLO rejects can run there) | the next live host frame | `reset_session_flags` |
| `s_suppressed_items` (8) | H0/H+/peer | any later live frame, including the next level or session, aged 2 s | **no reset** |
| `s_pending_take_batches` (10), `s_window_creates` (11) | peer | cleared by the tick in S or on a host | **no reset**, tick-only |
| `s_pending_news` (14), `s_rel_sync_slots` (16) | H+ | H0 (news sent after the last peer left; slots no-op) | **no reset** |
| box-send / trader-ready (12, 13), item props (18), possession (19), container refresh (9) | H+ | H0 for up to 1–3 s after the last peer drops | cleared at end_session and level change |
| `s_active_waves`, `s_timed_particles` (7) | peer | not cleared at end_session; cleared at `on_level_objects_removed` | level unload only |
| mirror queues (6 drains) | peer, H+ | not cleared at end_session (`reset_session_flags` comment), only by `begin_level_teardown` / `clear()` | **Correction to the sub-audit:** the claimed PL→S drain is unreachable. After end_session `m_game_loaded` is false (A4), so the drains do not run until the next level, and level unload clears them first. |
| `s_replayed` (gun), grenade and arm queues | H+ | H0 (`car->Action(eWpnActivate)` on residue) | end_session and level change for the gun |
| NPC `m_pending_shots` / edge buffer | H+ | not flushed in H0; flushed at the next join unless `prune_peer` / `reset` ran | `XrrAiBroadcast::reset` (level, `set_game_loaded(false)`) |
| `s_postload_frames` | every live frame in any role | read only on a peer, which zeroes it at rows BEGIN | `peer_drop_pending` |
| `s_cars` (vehicles) | engine spawn hook in S | H0 after auto-start uses the S-filled registry | `xrr_vehicle_sync_reset` keeps spawned entries |
| PDA `s_pending` / `s_parked_adds`, squad `s_reg` | peer | survive a peer level change; drained in the next level, and possibly in Mc (?) | end_session only |
| `s_cache` world mdata (33) | H+ | resumes against held bytes at the next join after H0 | end_session |

### 6. Ordering constraints in `update()`

| pair | reason |
|---|---|
| dedup before everything | a second UpdateCL in the same frame must not run the body |
| `sync_lua_session_flags` before `service_session_lifecycle` | Lua globals are current for `OnConnected` / `OnSessionLost`, and `OnConnected` re-syncs itself |
| `drain_accepts` → `drain_pending_disconnects` → `take_steam_join` → `take_client_connected` → reset → session lost | the comments: "L first: take_client_connected consumes the flag"; a reset or a loss returns before any dispatch |
| `service_session_lifecycle` before `pull_inbound_messages` | after end_session the step returns false, so a flushed session dispatches nothing |
| `pull_inbound_messages` → `dispatch_pending_join` → `dispatch_pending` | data flow: pull enqueues, both dispatchers drain the same frame |
| `dispatch_pending_join` before `shroud_reconcile` | LOAD_LEVEL dispatched here raises `pending_world_sync`, and the shroud applies the same frame. Comment: "Above the game_live gate" |
| `maybe_host_auto_start` before `game_live` | a host born this frame runs its host branches the same frame (`m_is_host` read afterwards) |
| `check_coop_boot_landing` / `replay_deferred_client_ready` / `replay_deferred_load_level` → `game_live` recompute | "A replayed LOAD_LEVEL leaves this world: nothing below may report it live." |
| `fire_pending_join_notices`, `m_pending_restore.tick` → `send_peer_live_if_settled` | PEER_LIVE waits on `m_pending_restore.has_pending()`, which `tick` advances |
| `dispatch_pending` → `drain_mirror_queues` → `run_frame_polls` | handlers enqueue spawns, grenades, waves, fixups, locks, trade-open, refreshes and pstor arm, which drain the same frame |
| inside `drain_mirror_queues`: spawns → setups; setups → slot activations; weapon changes → slot activations | `push_mirror_setup` from the spawn drain; `ensure_weapon` → `queue_arm`; the comment "Before slot activations: a weapon change resolved here queues one." Spawn drain → `register_player_dummy` feeds `seat_tick` |
| `xrr_vehicle_tick` → `xrr_mounted_gun_replay_tick` | `xrr_car_gun_authority` reads `Engaged()` / `Holder()`, which `seat_tick` changes |
| tick 1 first in `run_frame_polls` | "the reply and fact senders below must see this frame's creations announced" |
| 12/13 before 20 | they read `xrr_has_pending_creations`, which 20 drains |
| 18 before 9 / 19 / 21 | 18 schedules container refreshes, delayed 400 ms. 19 and 21 push into 18's queue, so those pushes apply next frame |
| 10 before 11 | TAKE intents are sent before PUT intents in a frame |
| 25 before 26 | a 25 timeout can release the host trade lock that 26 reads |
| 26 before 27 | the peer watchdog skips while `xrr_trade_deferred_open_npc()` is set, and 27 consumes that |
| inside 24: counter → `creationrows::peer_tick` → `drain_pending_mutations` | `peer_settled()` sees this frame's count; a fixture created this tick gets its mutation the same tick |
| `run_frame_polls` → `tick_peer_world_entry` | `xrr_peer_mdata_fire_if_ready` arms tick 32 for the next frame |
| `refresh_peer_view_caches` before `run_host_broadcasts` | "Outside the broadcast settle gate: NPC scheduling must track peers mid-transition." |
| `run_host_broadcasts` and `flush_host_npc_edges` | `flush_edges` before `flush_npc_shots`: "Edges before shells". The step sits outside the settle gate: "reliable discrete-event channel must not stall through a transition" |
| `run_player_streams`: `xrr_player_sync_tick` → `flush_actor_shots` → inventory → parts resync | no comment fixes it; data independent as read |
| PDA / Squad after the drains | PDA `role_tick` needs mirrors registered via `enqueue_spawn` and onlined by the drain; squad `render` uses `commander_mirror_here` |
| `update_connection_health` after dispatch | `is_ready(netid)` set by a CLIENT_READY dispatched this frame is watched this frame |
| unpause edge last | `m_had_peers` must be compared after this frame's disconnects and HELLO accepts changed `peers()` |

## D. Enqueuer greps

My greps, over `src/` or `src/xrGame/xrRazom` unless noted:
- Predicates and setters: `bool\s+(is_session_active|is_host|is_listening|has_active_peers|is_join_complete|is_game_loaded|…)\s*\(`; `m_is_host\s*=`; `s_peer_world\s*=`; `set_game_loaded|SetGameLoaded` (src plus `xrRazom/gamedata/scripts`); `xrr_session_cleanup|GameLoaded\s*=` (scripts).
- Entry points: `xrr_menu_tick|xrr_tick\b`; `start_host\(_lan\|_auto\)\?(`; `EndSession` (scripts); `end_session()`.
- Link flags: `m_pending_join_steam64|m_pending_accepts\.|m_pending_disconnects\.|m_pending_client_connected|m_pending_session_lost`; `set_pending_join_steam64`; `request_session_reset`.
- Boot latches and deferred queues: `consume_coop_boot_latch|arm_coop_boot_latch|host_auto_attempted`; `queue_join_notice(`; `has_deferred_client_ready|defer_client_ready|defer_load_level(`.
- Restore and flag resets: `pending_restore()\.(set|clear)|m_pending_join_notices|m_live_sent\s*=`; `set_pending_world_sync|m_pending_world_sync\s*=`; `pending_world_sync()`.
- Dispatcher: `m_join_flow_pending = true`.
- Shots and resync: `m_pending_actor_shots`, `note_actor_shot`, `xrr_enqueue_parts_resync(`, `note_npc_shot(`, `queue_edge`.
- Spot-checked guards: `peer_settled|s_postload_frames`.

The sub-audit greps (full lists in their reports) cover:
- Tick names, to find definitions.
- Creation rows and squad rows: `xrr_on_alife_object_added|xrr_creation_rows_clear|s_pending\b`; `xrr_on_alife_squad_changed|squadrows::(peer_apply|clear|…)`.
- Monster abilities: `s_active_waves|launch_gravi_wave|s_timed_particles|xrr_apply_monster_ability_effect|xrr_send_monster_ability_effect`.
- Containers: `xrr_schedule_container_refresh|xrr_suppress_if_container|xrr_route_transfer_item|xrr_note_client_alife_create|peer_chain_window|SetPeerChainWindow` (repo `*.script`); `xrr_schedule_deferred_box_send|s_deferred_trader_ready|xrr_defer_item_props|xrr_defer_child_props|s_pending_props`.
- Possession: `xrr_spawn_actor_item` (all files and `*.script`); `defer_avatar_drop|xrr_queue_avatar_materialize|xrr_note_avatar_item_reject`.
- News and relations: `s_pending_news|xrr_queue_game_news|xrr_set_news_sound|hosting_peers\(\)`; `xrr_request_relation_sync|s_rel_sync_slots|xrr_on_community_goodwill_written|xrr_handle_peer_goodwill`.
- Item facts: `s_pending_rejects|s_pending_creations|xrr_on_item_created_in_parent|xrr_on_world_item_reject`; `s_pending_fixups|s_pending_parented|s_pending_moves|s_client_flags|…`.
- Explosions and world objects: `s_pending_explosions|xrr_on_explosive_`; `s_pending_fixups|spawn_world_object\(`.
- World seed: `peer_settled|peer_drop_pending|defer_blob|peer_handle_fixture|xrr_mark_se_object_dirty|MarkSeObjectDirty`.
- NPC and trade locks: `xrr_npc_lock_try\(|s_host_trade_lock_npc\s*=|…|xrr_trade_acquire_lock\(`; `xrr_schedule_trade_open|xrr_trade_open_after_lock|xrr_trader_ready_arrived`.
- Wounded: `s_key_held|s_hud\b|s_debug|enter_wounded\(`; `xrr_wounded_rescue_*`.
- Tags: `xrr_tag_apply_wire|xrr_tag_keypress|xrr_tag_place_from_map|xrr_tags_clear`.
- Peer persistence: `s_armed`; `xrr_peer_mdata_fire_if_ready|xrr_peer_mdata_apply\(`; `XRR_PSTOR_RESTORE`.
- Mirrors: `m_pending_spawns|m_pending_setups|m_spawned_script_anims|m_pending_weapon_changes|m_pending_slot_activations|m_pending_grenades|m_script_anims`; `enqueue_spawn|enqueue_grenade|on_mirror_net_spawn|push_mirror_setup|defer_weapon_change|queue_arm\(|ensure_weapon\(|rearm\(`.
- Vehicles and mounted guns: `s_replayed|s_wanted|s_must_leave|s_cars\b|xrr_vehicle_on_car_spawned|xrr_handle_mounted_gun_state|xrr_handle_vehicle_seat`.
- Lifecycle: `reset_level_state\(|on_level_objects_removed\(|clear_level_sync_state\(|reset_session_modules\(`.

## What I did not check

- **Pause and Mc hosting.** Whether `CActor::UpdateCL` runs while the pause menu is open over a live level. Also whether a hosting process can sit at the menu pump with its socket open (the Mc cells for `drain_accepts` / `drain_pending_disconnects` are "?").
- **PH.** Whether `game_live` is actually true during the hold (inferred from code that tests `game_live && !pending_world_sync()`). Also whether the host sends gravi-wave, mounted-gun or PEER_PSTOR RESTORE traffic to a peer still in the hold (the W\* cells).
- **Mc edge cases.** A second `join_host` from `take_steam_join` while an outbound connect is still pending. `XrrPdaSync::role_tick` running in Mc with no level.
- **Send helpers with no peers.** Whether `send_rpc_world` / `send_rpc_all*` return early (affects how much H0 work ticks 20, 24 and 30 really do).
- **Host-start edges.** Whether the host's `m_game_loaded` is true when `maybe_host_auto_start` runs before `actor_on_first_update`, i.e. the first H0 frames.
- **Scripts outside `xrRazom/gamedata/scripts`.** Lua under repo-root `gamedata/`, `3rd party mods/`, and GAMMA mods was not searched for xrRazom binds (`MarkSeObjectDirty`, `xrr_spawn_actor_item`, `SetPeerChainWindow`).
- **A-life-thread timing.** The `xrr_on_alife_squad_changed` / `register_object` timing against end_session.
- **Coverage of the per-tick traces.** I did not re-trace every sub-audit enqueuer myself. I re-read the guards listed in the method note; the other cells rest on the sub-audits' quoted guards.
- **In-game.** Nothing was run in-game or checked against logs.
