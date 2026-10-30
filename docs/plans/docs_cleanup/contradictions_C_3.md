# Contradictions: package C, check agent 3

Every doc-says / code-does pair found by the C3 ledgers. The full text is in each named ledger's §5.
**Rule for all of them:** the guide states only what the code does. "Settled" means the code decides
which side is right.

| Id | Ledger | Doc says | Code does | State |
|---|---|---|---|---|
| C3-1 | xrr_step2_netmanager_decoupling | §4.4: sender relocation killed; §3.5: the 96 domain senders stay | Re-filed into domain modules (PR #51). 8 domain senders remain on the class | settled: code |
| C3-2 | xrr_step2_netmanager_decoupling | §3.5: the GNS handoff is not even grouped into a nested struct | `class XrrLink` (`net/xrr_link.h`) owns sockets, the poll thread, the mutex and the atomics | settled: code |
| C3-3 | xrr_step2_netmanager_decoupling | §3.5/§9: the join/level latch pool cannot split and has no destination | `XrrHostTransition` (`net/xrr_host_transition.h`) and `XrrWorldEntry` (`net/xrr_world_entry.h`), split by role | settled: code. The defect class is still open (ADR Step 1) |
| C3-4 | xrr_step2_netmanager_decoupling | §3.5: the two reflexive guards stay on the manager, with no owner | `xrr_applying_remote_info_portion()` (`net/xrr_rpc_join.h`) and `XrrAchievementSync::applying_remote()` | settled: code |
| C3-5 | xrr_step2_netmanager_decoupling | §3.5 owned sub-objects include `m_client`, `m_server` and `m_npc_inv_queue` | client/server live in `XrrLink`; `XrrNpcInventoryQueue` is gone; `m_dummies`, `m_pending_join`, `m_pending_restore` and `m_link` are owned | settled: code |
| C3-6 | xrr_step2_netmanager_decoupling | §7.1: teleport dedup is never reset | `xrr_teleport_sync_reset()` is called from `XrrNetManager::end_session` | settled: code (fixed) |
| C3-7 | xrr_step2_netmanager_decoupling | §7.2: `m_pending_save_load_notify` is touched by no lifecycle root | `XrrHostTransition::m_save_load_notify`, cleared in `XrrHostTransition::reset` | settled: code (fixed) |
| C3-8 | xrr_step2_netmanager_decoupling | §7.3/§9: `m_L` is never reset across a VM restart | No cache: `XrrNetManager::lua_state()` resolves `ai().script_engine().lua()` per call | settled: code (fixed) |
| C3-9 | xrr_step2_netmanager_decoupling | §7.4: `route_any_to_any` is public with zero external callers; `ready_conns` is private | 6 external callers (`xrr_rpc_join.cpp`, `xrr_rpc_world.cpp`); `ready_conns` is public, with the scratch-buffer warning in its comment | settled: code |
| C3-10 | xrr_step2_netmanager_decoupling | §7.5: the mutex comment sits 130 lines from `m_nickname_hello` | Both are in `XrrLink`, adjacent | settled: code (fixed) |
| C3-11 | xrr_step2_netmanager_decoupling | §7.6: eleven senders are `XrrNetManager::` in name only | Free functions (`sync/xrr_alife_send.h` and others) | settled: code |
| C3-12 | xrr_step2_netmanager_decoupling | §3.2 rule text: never `xrr_send_*` / `xrr_relay_*` / `xrr_on_*` | CLAUDE.md now: domain-first preferred, `xrr_send_<domain>_*` "equally established", only bridge-name collisions forbidden | settled: CLAUDE.md is the live rule |
| C3-13 | xrr_step2_netmanager_decoupling | §1 premises: 71 TUs include the header, 401 `get()`, 85 `mgr` params, 198 defs, a 1,244-line header | 88 TUs / ~442 / ~141 / ~86 defs / 355 lines | drift, history |
| C3-14 | xrr_step2_netmanager_decoupling (ADR-001) | ADR Step 2 2b: peer progress/stats/condition → `sync/xrr_relation_sync.*`. Item 8: leave `XrrNet()` untouched. Open item 1 names `xrr_net_manager_send.cpp`. Open item 2 asks whether `m_player_sync` is public on purpose | `sync/xrr_peer_report.*`; `XrrMcm()` / `XrrPda()` split off `XrrNet()`; the send TU is gone; `m_player_sync` left the class (`xrr_player_sync_state()`) | settled: code. ADR remainder needs the edits |
| C3-15 | xrr_step2_netmanager_decoupling (separation plan) | Step 4: `XrrHostTransition` is "owned by `XrrNetManager` as one member". §2c: C4 open | A TU static behind `xrr_host_transition()` in `net/xrr_net_level_change.cpp`; C4's ten binds are gone | settled: code |
| C3-16 | xrr_step2_netmanager_decoupling | (cross-doc) `xrr_gns_lane_separation.md` on `XrrSendChannel` | It already says "was nominated"; consistent | no action |
| C3-17 | xrr_step2_decoupling_datapack | §C/§E: four public data members; §B.1: `send_to_host_*` bypass `m_rpc`; §B.2: `route_any_to_any` has 0 external callers | No public data members; `XrrLink::send_to_host` goes through `XrrRpcDispatcher`; 6 external callers | settled: code, history |
| C3-18 | xrr_step2_decoupling_grounding_task | ~197 defs across 8 TUs, a 1,244-line header | ~86 defs across 4 TUs, 355 lines | drift, history |
| C3-19 | xrr_live_session_385427c39 | Fix 2b: readiness gate on `xrr_tick_trade_open` (2 s cap) | No gate: opens from the frame poll after `CONTAINER_READY`; late items fill through the arrival refresh | settled: code (redesigned) |
| C3-20 | xrr_live_session_385427c39 | Fix 3: `xrr_schedule_npc_snapshot`, `note_snapshot_expected`, a 3→5 s expect window | None exist. Mirrors come online from rows; `MirrorRegistry::spawn_weapon_entity` never mints for an NPC | settled: code (superseded) |
| C3-21 | xrr_live_session_385427c39 | Fix 1: `ProcessGameEvents` drain at the end of `xrr_handle_static_live_set` | Handler gone; no xrRazom `ProcessGameEvents` call. Only the `net_Unregister` identity guard (fix 1b) survives | settled: code (superseded) |
