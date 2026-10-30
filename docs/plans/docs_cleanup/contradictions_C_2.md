# Contradictions, package C (check agent 2)

Sources: `docs/designs/architecture/xrr_manager_separation_plan.md` (SEP),
`docs/designs/architecture/xrr_manager_cleanup_plan.md` (CLN),
`docs/designs/architecture/xrr_container_sync_split.md` (CSS),
`docs/audits/xrr_world_items_analysis_2026-09-14.md` (WIA). Paths relative to
`src/xrGame/xrRazom/`. In every row the code is current and the doc is stale.

| Id | Doc | Doc says | Code does |
|---|---|---|---|
| C2-1 | SEP Step 2 | `if (L) m_L = L` keeps a refreshed cache; dropping the cache and resolving at each use is "not chosen" | No cache: `XrrNetManager::lua_state()` returns `ai().script_engine().lua()` every call; header says never cache it (`net/xrr_net_manager.{h,cpp}`) |
| C2-2 | SEP Step 3 | Guard `!is_session_active() && m_pending_lost_conn == Invalid`; eco tier reset beside `clear_pending_faction()` in `end_session` | Guard is `!is_session_active() && !m_link.has_parked_lost_conn()`; eco tier reset is in `XrrWorldEntry::reset()` (`net/xrr_rpc_join.cpp`) |
| C2-3 | SEP Step 4 | `XrrHostTransition` owned by `XrrNetManager` as one member; manager accessors keep their names and forward | A file-static `s_host_transition` in `net/xrr_net_level_change.cpp` behind `xrr_host_transition()`; the forwards were deleted (CLN P2); only `host_broadcast_settling()` remains |
| C2-4 | SEP Step 4 | `begin(level)` | `XrrHostTransition::begin()` takes no argument (`net/xrr_host_transition.h`) |
| C2-5 | SEP §2b R3 | Destination headers `net/xrr_rpc_npc_hit.h`*, `sync/xrr_grenade_send.h`* created | Neither header exists; `xrr_relay_npc_hit_to_peer`, `xrr_send_grenade_throw` etc. are declared in `core/xrr_engine_bridge.h` |
| C2-6 | SEP §2b R4 | Mutant-loot senders go to `net/xrr_rpc_npc_trade`* | They are `xrr_mutant_loot_send_*` in `sync/xrr_mutant_loot_sync.h`, beside `xrr_handle_mutant_loot` |
| C2-7 | SEP §2b "four senders stay" | Four stay: `flush_actor_shots`, cooldown, sleep pair, quicksave/load-last/game-saved trio | Also on the class: `send_client_ready`, `send_peer_live_if_settled`, `send_peer_goodwill`; of all of them only `flush_actor_shots`, the cooldown, `send_peer_live_if_settled`, `send_peer_goodwill` need private state (the rest have a public route) |
| C2-8 | SEP §2c table, §4 | C4 open | Done: 83af2783b moved achievement / route / encyclopedia / info-portion block / apply guards to `XrrPda()`; teleport and stats/condition blobs are on `XrrPlayers()` (`net/xrr_net_script.cpp` `xrr_script_register`) |
| C2-9 | SEP §3 (peer world-entry) | Blocked by the `OnLoadLevel` / `XrrChangeLevelIssued` Lua round trip | Round trip gone (adb8802d5): C++ owns the `LOAD_LEVEL` branch and calls Lua `xrr_change_level` via `lua_change_level` (`net/xrr_rpc_join.cpp`); state is in `XrrWorldEntry` (602e3aed8). Only the explicit-phase redesign is unbuilt |
| C2-10 | SEP §3 F11 | `XrrPlayerManager::peers()` host-only trap "documented in two headers" | `peers()` (`player/xrr_player_manager.h`) carries no comment; the teleport guard it named is host-gated first (`xrr_teleport_send_all`) |
| C2-11 | CLN §5 | Ten alternating access blocks; one island is the NPC inventory queue (`queue_npc_inventory`, `m_npc_inv_queue`) | Six blocks; the NPC inventory queue no longer exists (no grep hit) |
| C2-12 | CLN P4 / §4 | The reflexive-broadcast guard "becomes one mechanism" | Three scopes remain (two bool RAII apply guards, one depth-count news scope), plus a fourth since: `XrrNewsBroadcastShare` / `xrr_with_news_broadcast` (24a9ec4d5) |
| C2-13 | CLN P1 call-site table | `sync/xrr_world_items.cpp` calls `host_avatar_host_id` | File does not exist (split in cb8305485) |
| C2-14 | CSS §6 | `xrr_container_sync.cpp` keeps CONTAINER_OPEN / CONTAINER_SNAPSHOT send + broadcast, chunk reassembly, `xrr_reconcile_set`, three deferred snapshot sends | Snapshot channel removed (fc4c07578): `CONTAINER_OPEN` → `CONTAINER_READY` (never items); no `xrr_reconcile_set`; deferrals are box send + trader ready only |
| C2-15 | CSS Verification | Five `xrr_tick_*` left in `xrr_container_sync.cpp` (refresh, item props, box send, corpse, NPC) | Four: refresh, deferred box send, item props, deferred trader ready |
| C2-16 | CSS pushback 4 | `xrr_item_facts_host.cpp` does not include `xrr_container_sync.h`; moving deferrals there would add that direction | It includes `xrr_container_sync.h` now |
| C2-17 | CSS couplings | Refresh slot cleared by neither clear | `xrr_clear_synced_containers` clears `s_pending_refresh`; `s_pending_props` is still cleared by nothing |
| C2-18 | WIA status | "implemented, uncommitted, not yet run in-game" | Committed cb8305485 (2026-09-15), later shipped |
| C2-19 | WIA §6-§7 | `xrr_item_join` holds ground-item join bulk, player inventories and the explosive reconcile | Only `xrr_send_join_player_items`; ground items and the explosive reconcile were deleted for rows (1238a7dce, 976f8fa55) |
