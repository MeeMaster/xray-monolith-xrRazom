# xrRazom Lua side: guards, flags, structure (read-only audit)

Scope: `xrRazom/gamedata/scripts/*.script` (65) and `mod_patches/*.script` (51), 116 files, 25,038 lines (`wc -l *.script mod_patches/*.script`). All counts were run from that folder with Git Bash `grep -E`. C++ references are file + function. Nothing in the repo was edited, built or committed.

Shorthand used below: **H** = host process, **P** = peer process, **S** = solo, **H+** = host with at least one peer.

---

## 1. Role and session guards

### 1.1 Every session predicate Lua can see

| Predicate | Defined in | Exact meaning | H (no peers) | H+ | P | S | P orphaned* |
|---|---|---|---|---|---|---|---|
| `XrrIsConnected()` | `xrr_core.script` → `XrrNet():IsConnected()` → `XrrNetManager::is_connected_to_host()` = `m_link.is_peer_connected()` | the peer has a live link to its host | F | F | T | F | F |
| `XrrIsHosted()` | `xrr_core.script` → `:IsListening()` → `m_link.is_listening()` (`m_server.is_socket_open()`) | the listen socket is open | T† | T | F | F | F |
| `XrrIsHost()` | `xrr_core.script` | `not(Hosted or Connected)` gives `not (XrrPeerWorldOrphaned and level.present())`; otherwise `XrrNet():IsHost()` (`m_is_host`) | T | T | F | **T** | F |
| `XrrIsClient()` | `xrr_core.script` | `not XrrIsHost()` | F | F | T | F | T |
| `XrrWillHost()` | `xrr_core.script` → `XrrNetManager::will_host()` | `is_listening() \|\| host_session_intended()` (setting `xrr_host_session` on, not host, not connected). Used for install-time decisions | T | T | F | F‡ | F |
| `XrrSessionActive` (global) | written by C++ `XrrNetManager::sync_lua_session_flags`, seeded in `xrr_core.script` | `m_is_host \|\| m_link.is_peer_connected()` (the seed uses `IsListening() or IsConnected()`) | T† | T | T | F | F |
| `XrrHosting` (global) | same | `is_listening()` | T† | T | F | F | F |
| `XrrPeerCount` (global) | same | `m_dummies.ids().size()`, the number of avatars in this process (also non-zero on a peer that sees other players) | 0 | ≥1 | ≥1 if others are present | 0 | — |
| `XrrPeerWorldOrphaned` | `xrr_core.script`, set true in `xrr_net_client.OnSessionLost` | the peer lost its host and is waiting for its own deferred `disconnect` | F | F | F | F | T |
| `XrrNet():IsHost()` | bind of `XrrNetManager::is_host` | `m_is_host` | T | T | F | F | F |
| `XrrNet():JoinSettling()`, `:PeerChainWindow()` | binds | phase windows, not roles | | | | | |
| Per-file locals | `is_peer()` in `xrr_patch_quests`, `xrr_patch_task_guards`, `mod_patches/xrr_patch_fair_autocomplete`: `(XrrSessionActive and not XrrHosting) or XrrPeerWorldOrphaned`. `is_peer()` in `mod_patches/xrr_patch_anomalous_stash`, `on_peer()` in `mod_patches/xrr_patch_pba` and `xrr_patch_restrictor_logic`: `XrrSessionActive and not XrrHosting`. `in_session()` in `xrr_chat` (with `db.actor and`), `xrr_loot_gesture`, `xrr_patch_fasttravel`, `mod_patches/xrr_patch_immersive_sleep`, and `_ana_in_session()` in `xrr_patch_weather`: `XrrIsHosted() or XrrIsConnected()`. `in_session()` in `mod_patches/xrr_patch_fair_fast_travel`: `XrrWillHost() or XrrIsHosted() or XrrIsConnected()`. `hosting_peers()` in `xrr_patch_restrictor_logic`: `XrrHosting and XrrPeerCount > 0` | | | | | | |

\* Orphaned: between `OnSessionLost` (peer only; `XrrLink` raises it only for the client connection) and the `disconnect` time event.
† On the host's **first** world entry the socket opens later than `on_game_start`, in `XrrNetManager::maybe_host_auto_start`, which `update()` calls from `CActor::UpdateCL`. So `XrrIsHosted`, `XrrHosting` and `XrrSessionActive` are false at install time on that entry (docs/engine/lua-script-env.md "Engine lifecycle points seen from Lua"). Through that same window `XrrIsHost()` reads true because it is the solo branch.
‡ `XrrWillHost()` is true in a solo process whose host-session setting is on. Solo and "about to host" cannot be told apart at install time.

**Counts.** Each predicate was counted as total occurrences over the 116 files, definitions included, with `grep -rEo "<pat>" --include=*.script . | wc -l` and `grep -rEl … | wc -l`:

| pattern | uses | files |
|---|---|---|
| `XrrIsHost\(` | 72 | 20 |
| `XrrIsClient\(` | 75 | 26 |
| `XrrIsConnected\(` | 68 | 37 |
| `XrrIsHosted\(` | 85 | 37 |
| `XrrWillHost\(` | 10 | 8 |
| `XrrSessionActive` | 45 | 29 |
| `XrrHosting` | 76 | 28 |
| `XrrPeerCount` | 34 | 15 |
| `XrrPeerWorldOrphaned` | 6 | 5 |
| raw `:IsConnected(` / `:IsListening(` / `:IsHost(` / `:WillHost(` | 10 / 4 / 3 / 1 | 5 / 2 / 3 / 1 |
| `GetPeerCount(` | 21 | 14 |
| compound `XrrIsHosted() or XrrIsConnected()` (either order) | 25 | 20 |
| compound `XrrSessionActive and not XrrHosting` | 14 | — |
| `not XrrSessionActive` | 13 | — |
| `XrrHosting and XrrPeerCount` / `XrrPeerCount > 0` / `== 0` | 32 | — |

A line-level extraction (`guards.awk`, kept outside the repository; every line that holds any of the predicates above, tagged with its enclosing function) finds **461 lines in 91 of 116 files** (6 of them are comments). 28 files use no predicate at all (`grep -LE …`).

The same thing is spelled several ways. "In a session" appears as `XrrSessionActive`, as `XrrIsHosted() or XrrIsConnected()` (25 times, two luabind crossings), and as `XrrIsHosted() or XrrIsClient()` (`xrr_patch_common` ChangeLevel / sr_teleport / reset_goodwill, `xrr_patch_quest_story_effects` effect wrappers), which also counts the orphaned peer. "Host" appears as `XrrHosting` and as `XrrIsHosted()` with identical meaning; per-file counts are in the table in 1.2.

### 1.2 When the decision is made, in the seven named files

Per-file predicate counts (`grep -oE <pat> <file> | wc -l`):

| file | IsHost | IsClient | IsConnected | IsHosted | WillHost | SessionActive | Hosting | PeerCount | Orphaned | is_peer() |
|---|---|---|---|---|---|---|---|---|---|---|
| xrr_core | 2 | 0 | 3 | 3 | 0 | 1 | 1 | 1 | 2 | 0 |
| xrr_callbacks | 0 | 2 | 6 | 4 | 2 | 2 | 1 | 0 | 0 | 0 |
| xrr_net_client | 3 | 0 | 1 | 0 | 0 | 4 | 4 | 0 | 1 | 0 |
| xrr_net_server | 0 | 0 | 0 | 4 | 0 | 0 | 0 | 0 | 0 | 0 |
| xrr_patch_client | 0 | 0 | 4 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| xrr_patch_common | 0 | 8 | 7 | 11 | 0 | 1 | 2 | 13 | 0 | 0 |
| xrr_patch_quests | 16 | 6 | 2 | 5 | 0 | 1 | 17 | 3 | 1 | 2 |

Classes: (i) install-time only, (ii) call-time only (the wrapper or callback is installed for every role and tests the role on each call), (iii) both (installed for a role, and re-tested inside).

**xrr_core.script.** Lines 43–63 are definitions and seeds, not guards.
- `alife_release`: (ii) at line 103 (`XrrIsConnected() and xrr_is_host_owned(...)`) and line 132 (`XrrIsHosted() or XrrIsConnected()`).
- `alife_release_client`: (ii) `XrrIsHost()`.
- Nothing in this file is installed per role.

**xrr_callbacks.script.** `on_game_start` registers everything unconditionally except one call.
- (i): `xrr_patch_client.apply()` under `if XrrIsClient()` (line 281). This is the only install-time role gate in the file.
- (ii): `on_game_load` (`XrrIsConnected`), `actor_on_first_update` (`not (XrrSessionActive or XrrWillHost())`), `actor_on_sleep`, the `CInventory__eat` wrap (`wrap_item_use_gate`), `on_actor_menu_mode`, `on_item_before_move` (`XrrIsConnected`), `heli_sync_proxy_targets` (per frame, `XrrHosting`), `fu_wrapper` (every wrapped first-update callback), `xrr_first_update_guard`, and the `on_before_load_input` POST callback (`XrrIsClient()` inside, line 344).
- The `actor_on_update` registrations of `xrr_stats_report_update`, `xrr_condition_report_update` and `xrr_disguise_report_update` are unconditional. The first two return per frame on `not XrrSessionActive or XrrHosting` (`xrr_net_client.script`); they are (ii) and peer-only in effect.

**xrr_net_client.script.** Handlers are called by C++ through `xrr_lua_call_safe`, so the C++ dispatch decides whether they run.
- Lua-side role tests: `OnNameChanged` (`XrrIsHost()`; the message reaches every machine), `OnForcedTaskState` (`XrrIsHost()` branch: the host relays), `ensure_enemy_spot_loop` (`XrrIsConnected`), and the four `xrr_*_report_update/flush` functions (ii).
- `OnSessionLost` sets `XrrPeerWorldOrphaned`.

**xrr_net_server.script.**
- `OnPeerStashDeploy`: `if not XrrIsHosted() then return end`. C++ `handle_peer_stash_deploy` (`net/xrr_rpc_pda.cpp`) calls it without any role test, and the message table (`xrr_msg_table.h`) has no direction column. This Lua line is the only direction check.
- The mutant-loot wraps (`xrr_wrap_mutant_loot_host`: `ui_mutant_loot.start`, `SetMutantState`, `loot_mutant`) are installed on every role from `on_game_start`. Each tests `XrrIsHosted()` per call (ii).
- On a peer these wraps sit in the same chain as `xrr_patch_client`'s own `ui_mutant_loot.start` / `SetMutantState` replacements.

**xrr_patch_client.script.** The whole `apply()` is (i), installed only when `XrrIsClient()`.
- Four bodies re-test `XrrIsConnected()`, which makes them (iii): the mirror `net_spawn` wrap, `safe_release_manager.release`, `release_item_manager.clear`, and `xr_logic.try_switch_to_another_section`.
- The comment on `release_item_manager.clear` ("stays armed so vanilla resumes after the session") is the stated reason.
- Because the VM is rebuilt at the peer's disconnect, the only window in which `XrrIsClient()` is true while `XrrIsConnected()` is false is the orphaned frames.

**xrr_patch_common.script.** `apply()` is called unconditionally and installs 24 `patch_*` functions for every role. All 35 guard lines are (ii). Notable cases:
- Peer-only behaviour decided per call: `heli_b:net_spawn` (`XrrIsClient()`), `item_tent.use_compression_bag`, `get_nearby_tent`, `itm_tent_bag_func`.
- Host-only: `actor_in_zone` / `actor_inside_zone` (`XrrIsHosted()`), the arena start gate, which polls `XrrIsHosted()` from a 0.5 s time event, and `bar_arena_actor_inside`.
- About 9 hot-path wrappers start with `XrrPeerCount > 0` (or `== 0`) as a performance pre-check: `ignore_enemy_by_overrides`, `is_enemy`, `enemy_callback`, `is_enemy_fighting_actor`, `evaluator_danger`, `camper.process_danger`, `heli_combat:is_enemy`, `CCustomZone_BeforeActivateCallback`, `death_callback`.

**xrr_patch_quests.script.** `apply()` is called unconditionally, with an `_installed` one-shot.
- (i): line 781 only, `if not XrrIsHost() …` around `generate_cache()`. It gates a cache rebuild, not an install.
- Everything else is (ii). That includes `generate_available_tasks`, `CRandomTask:give_task` (Hosted / Client / solo ladder), `check_task` (`is_peer()`, then `XrrHosting`), `task_callback`, `give_reward`, `CGeneralTask:give_task`, `task_complete`, `relay_forced_state`, `text_npc_has_task` and the related dialog functions (7 × `XrrIsHost()`), `actor_has_item*` (3), `wrap_hosted_status`, the PSD wrappers, the delivery and chimera functions, and `peer_measure_update`.
- The C++-called handlers `OnQuestListRequest`, `OnQuestAccept`, `OnQuestSkip` (host) and `OnQuestListResponse`, `OnQuestReward` (peer) each test `XrrIsHost()`. Their C++ readers in `net/xrr_rpc_pda.cpp` (`handle_quest_*`) do not test the role, so these Lua lines are the only direction check.

**Totals for the seven files.** (i) only: 1 site (`xrr_callbacks` → `xrr_patch_client.apply`) plus the `generate_cache` gate. (iii): 4 sites, all in `xrr_patch_client`. Every other guard site in these files (about 117 lines) is (ii).

### 1.3 The 12-script sample

Six base scripts and six mod patches. Install gating, then what is tested per call.

| script | install-time role gate | call-time guards (lines) | class |
|---|---|---|---|
| `xrr_patch_task_guards` | none (`apply` always) | 11 (`is_peer()`, `XrrHosting`, …) | ii |
| `xrr_patch_restrictor_logic` | none (`applied` one-shot) | 13 (`XrrSessionActive`, `XrrHosting`, `on_peer()`, `hosting_peers()`) | ii |
| `xrr_patch_weather` | `apply`: `if XrrIsHost() then apply_host() elseif XrrIsClient() then apply_peer()`; `apply_anabiotic()` for every role | `apply_host` bodies re-test `XrrHosting` / `XrrIsHosted()` (lines 355, 370, 398, and 106 / 119 in helpers); `apply_peer` bodies re-test `XrrIsClient()` / `XrrIsConnected()` (436, 488, 508); anabiotic `_ana_in_session()` ×5 | iii (host/peer halves), ii (anabiotic) |
| `xrr_patch_companions` | none | 3 | ii |
| `xrr_patch_anomalies` | none | 7 (`XrrIsHost()`, `XrrHosting`, `XrrIsHosted()`) | ii |
| `xrr_patch_quest_story_effects` | none | 9 (pick_section `XrrSessionActive`; effect wrappers `XrrIsClient()` ×2, `XrrIsHosted()` ×3 per call) | ii |
| `mod_patches/xrr_patch_nta` | mod-presence only (`if not nta_utils`) | 17, including 5 status-functor wraps each opening with `if not XrrIsHosted() then return orig(...)` | ii |
| `mod_patches/xrr_patch_pba` | mod-presence only | 9 (`on_peer()`, `is_peer_hit`) | ii |
| `mod_patches/xrr_patch_fair_autocomplete` | mod-presence only | 4 (`is_peer()`) | ii |
| `mod_patches/xrr_patch_immersive_sleep` | mod / function presence | 9 (`in_session()`) | ii |
| `mod_patches/xrr_patch_quest_drx` | none | 9 (`XrrIsHost()`, `_G.xrr_host_driven_task_effect`) | ii |
| `mod_patches/xrr_patch_wpo` | none | 1 | ii |

Install-time role gates over all 116 files, found by a guard line whose enclosing function is `on_game_start` / `apply` / `install`:
- `xrr_callbacks`: `xrr_patch_client.apply()` on the peer.
- `xrr_patch_game_setup`: `XrrIsClient() or not XrrWillHost()` → `apply_host`.
- `xrr_patch_warfare`.
- `xrr_patch_weather`: host / peer halves.
- `xrr_patch_wounded`: `XrrIsHost()` → return, so peer only.
- `mod_patches/xrr_patch_peer_world_init`: peer only.
- `mod_patches/xrr_patch_rf_packages`: `apply_peer` / `apply_host`.
- `mod_patches/xrr_patch_stealth_kill_detection`.
- `mod_patches/xrr_patch_useful_idiots`: `install_host` / `install_peer`, `XrrWillHost`.
- `mod_patches/xrr_patch_wearable_devices`.
- `mod_patches/xrr_patch_paw`: `switch_off_in_session()`.

That is about 11 files. The other 80 guard-using files decide only at call time.

### 1.4 Can the role change inside one Lua VM?

Facts from code and docs:

1. **A new VM at every world entry.** A new game, a save load and a level change each build a `CALifeSimulator`. Its `restart_all` → `CScriptEngine::init` → `CScriptStorage::reinit` `lua_close`s the old VM. `on_game_start` never runs twice into a live VM, except under `-keep_lua` (docs/engine/lua-script-env.md "The script VM and its lifetime").
2. **Peer → solo.** This does not happen within a VM, with one transient. `OnSessionLost` sets `XrrPeerWorldOrphaned` and queues `exec_console_cmd("disconnect")` (`xrr_net_client.script`). `OnSessionReset` and `OnCoopBootLost` go through `disconnect_with_error`, which does the same. The peer therefore leaves the VM within a frame, and for those frames `XrrIsConnected()` is false while `XrrIsClient()` stays true.
3. **The peer is connected before `on_game_start`.** It connects at the main menu (lua-script-env.md), so `XrrIsClient()` is already final at install. `xrr_callbacks.on_game_start` relies on this.
4. **Solo → host happens inside the VM, on the first world entry.** `maybe_host_auto_start` opens the socket after `on_game_start`, once `bReady` holds and the actor exists (`net/xrr_net_manager.cpp`). Later world entries see `XrrIsHosted()` true at install time, because the socket survives level changes and only `end_session` closes it. The documented install-time predicate for "will host" is `XrrWillHost()`. It cannot distinguish a solo process with the setting on from a host before its socket opens. `mark_host_auto_attempted` latches once per world entry, and `on_local_actor_net_spawned` re-arms it, so a mid-game toggle of the setting acts only at the next world entry.
5. **Host → solo.** No path closes the host's socket while its world keeps running.
   - `end_session` is reached from `service_session_lifecycle`. On the host that runs on `m_pending_session_reset`, which only peer-side paths request (`net/xrr_net_level_change.cpp` boot aborts; `handle_session_reset` gated `!mgr->is_host()`, `net/xrr_rpc_world.cpp`). It also runs on `take_session_lost`, which only the client connection raises (`XrrLink`, `net/xrr_link.cpp`).
   - The Lua `EndSession()` callers are `xrr_menu.OnXrrMsgOk` (while connecting), `xrr_ui_peer_faction.OnQuit` (peer) and quit / new-game. session_lifecycle.md: `StartGame` ends a hosting session, then a new world follows. `OnMessageQuitGame` ends it before quitting.
   - Not found: any in-game "stop hosting".
6. **Host with 0 peers ↔ H+ happens inside the VM all the time.** Peers join and leave mid-game; `XrrPeerCount` changes and `XrrHosting` does not.

So **within one VM the peer role is fixed** (apart from the orphan frames), **the host role can turn on once** on the first world entry (solo-like → hosting), and **peer count varies freely**. Install-time gating works for peer-vs-not with `XrrIsClient()`, and for host-vs-not only through `XrrWillHost()`, at the cost of also installing in a solo process that has the setting on. Anything keyed on "has peers" must be tested at call time.

---

## 2. Stacked guards: the 15 clearest

| # | site (script, function) | Lua guard | what the callee already does |
|---|---|---|---|
| 1 | `xrr_core.alife_release` | `XrrIsConnected() and xrr_is_host_owned(id)` | `xrr_is_host_owned_entity` (`sync/xrr_entity_release.cpp`) opens with `if (!xrr_is_peer_session()) return false;` (`session_active && !is_host`, `mirror/xrr_mirror_registry.cpp`) |
| 2 | `xrr_patch_client.apply` → `safe_release_manager.release` | installed only on `XrrIsClient()`, then `XrrIsConnected() and xrr_is_host_owned(...)` | triple: install gate + Lua test + the C++ peer-session test |
| 3 | `xrr_net_server.xrr_wrap_mutant_loot_host` (3 wraps: `start`, `SetMutantState`, `loot_mutant`) | `XrrIsHosted()` before `XrrWorld():SendMutantLootedEdge` | `xrr_mutant_loot_send_looted_edge` (`sync/xrr_mutant_loot_sync.cpp`): `if (!mgr->is_host() \|\| !mgr->is_session_active()) return;` |
| 4 | `xrr_patch_quests` `xr_conditions.actor_has_item`, `actor_has_item_amount`, `actor_has_item_count` | `XrrHosting and XrrPeerCount > 0` before `XrrAlife():PartyItemCount` | `lua_alife_party_item_count`: `if (… \|\| !m->is_host()) return 0;` (the Lua check also saves a crossing per condlist eval) |
| 5 | `xrr_patch_quests` `task_callback` | `completing = … and XrrIsHosted()` before `ArmQuestConsume` / `ConsumePartyItems` | `xrr_arm_quest_consume_window`: `if (!host_session()) return;`; `xrr_consume_party_section`: `if (!mgr \|\| !mgr->is_host() …) return 0;` |
| 6 | `xrr_patch_common.patch_actor_in_zone_team`, `patch_arena_start_gate` (`bar_arena_actor_inside`) | `XrrIsHosted()` before `AnyPlayerInside` / `AllPlayersInside` | `xrr_players_any_inside` / `_all_inside` (`player/xrr_player_manager.cpp`) return false unless `hosting_in_level()` (`is_host && g_pGameLevel`) |
| 7 | `xrr_patch_common.patch_news_sound_broadcast` | `XrrPeerCount > 0 and XrrHosting` before `xrr_set_news_sound` | `xrr_set_news_sound` (`net/xrr_rpc_world.cpp`): `if (!hosting_peers() \|\| !news_is_shared()) return;` |
| 8 | `xrr_callbacks.actor_on_sleep` | `XrrIsHosted() or XrrIsConnected()` before `SendPeerAnim` | `send_peer_anim` → `send_up_or_fanout`: host fan-out over `ready_conns` returns when it is empty; `send_to_host` returns when not connected. Without the guard the visible effect is one `[DROPPED …]` log line |
| 9 | `xrr_patch_common.patch_change_level_guard`, `patch_sr_teleport_transition_notice` | `XrrIsHosted() or XrrIsClient()` before `SendTransitionPending` | `xrr_join_notify_transition_pending` → `route_any_to_any`: a non-host send goes to `send_to_host_reliable` and is a no-op when unconnected; `mark_notice_sent()` would still run |
| 10 | `xrr_patch_client.apply` wrappers: mirror `net_spawn`, `release_item_manager.clear`, `try_switch_to_another_section` | installed only on the peer, then `XrrIsConnected()` per call | install gate re-tested; differs only in the orphan frames |
| 11 | `xrr_patch_weather.apply_host` bodies (`dream_callback2`, `OnButtonSleep`, `select_weather`, `send_emission_state`, `sched_host_push`) | installed when `XrrIsHost()`, then `XrrHosting` / `XrrIsHosted()` per call | install-time role re-tested at call time; needed because `XrrIsHost()` is also true in solo and on a host before its socket opens |
| 12 | `xrr_patch_weather.apply` | `if XrrIsHost() then … elseif XrrIsClient() then …` | `XrrIsClient()` is defined as `not XrrIsHost()`, so the `elseif` test is always true, a second 1–3-crossing call |
| 13 | `xrr_patch_quests` `task_callback` | `XrrIsHosted()` at line 1039, `XrrIsClient()` at 1065, `XrrIsHosted()` again at 1083 | the same predicate evaluated two or three times per task-state change; each `XrrIsClient()` makes 1–3 luabind calls (`XrrIsHost` → `XrrIsHosted` + `XrrIsConnected` [+ `IsHost`]) |
| 14 | `xrr_patch_quest_story_effects.apply`, `SUPPRESS_ON_PEER` effect wrapper | `not (XrrIsClient() or XrrIsHosted())`, then `XrrIsClient() and …`, then `XrrIsHosted()` twice more (`fetch_tid`, `captures`) | up to 5 predicate calls per `xr_effects` call; `XrrIsClient()` already evaluates `XrrIsHosted()` internally |
| 15 | `mod_patches/xrr_patch_fair_fast_travel.in_session` | `XrrWillHost() or XrrIsHosted() or XrrIsConnected()` | `will_host()` = `is_listening() \|\| …`, so the `XrrIsHosted()` term is subsumed by the first |

Related, deliberate and documented as such: the `XrrPeerCount > 0` / `XrrSessionActive` pre-checks before `XrrPlayers():IsPlayerDummy(id)` (`xrr_patch_common`: `XrrIsPlayerId`, the combat / danger / heli / zone / box wrappers, about 9 sites). `is_dummy` is false outside a session anyway, and the stated purpose is to avoid a luabind crossing on per-NPC paths (lua-script-env.md, "gate per-frame Lua on the plain session flags"). Six other wrappers in the same file call `IsPlayerDummy` with no pre-check at all (`patch_death_manager_proxy_guard`, `patch_before_hit_identity_swap`, `patch_heli_kill_attribution`, `patch_motivator_death_dispatch`, `patch_game_relations_avatar_killer`, `patch_dynamic_news_avatar`), so the convention is applied unevenly.

Not stacked but the reverse: the `XrrIsHost()` / `XrrIsHosted()` tests in `OnQuest*` (`xrr_patch_quests`), `OnPeerStashDeploy` and `xrr_patch_pda.on_ranking_request` are the **only** direction checks for those messages; the C++ `handle_*` readers (`net/xrr_rpc_pda.cpp`) do not check the role.

---

## 3. Flags used as scopes or latches

Lua readers are from `grep -rn <name> xrRazom/gamedata/scripts gamedata/scripts`; C++ readers from `grep -rn <name> src/xrGame`. "Error-safe" means the clear runs even if the wrapped call raises.

| flag | setter(s) | reader(s) | question it answers | error-safe | nesting |
|---|---|---|---|---|---|
| `_G.xrr_applying_remote_task` | `xrr_net_client.apply_remote_task` (true / false around `pcall(tm.give_task)`) | `xrr_patch_quests` `give_task` | "this give_task is the host's broadcast being applied, so don't echo QUEST_ACCEPT" | yes (pcall) | bool, reset to false |
| `_G.xrr_restoring_tasks` | `apply_remote_task` when `silent` | `xrr_patch_quests` `news_manager.send_task`, `actor_menu.set_fade_msg` wraps | "mute task news during a join restore" | yes | bool, reset to false; always nested inside `xrr_applying_remote_task` (same function) |
| `_G.xrr_applying_logic_section` | `xrr_patch_logic_section.try_apply_logic_section` around `pcall(xr_logic.switch_to_section)` | `xrr_patch_restrictor_logic.switch_to_section` | "the peer's switch is the host's LOGIC_SECTION, so allow it" | yes | bool, reset to false |
| `_G.xrr_in_condlist_effects` | `xrr_patch_quest_story_effects` `pick_section_from_condlist` wrap (save prev, set true, `xpcall`, restore prev) | qse `on_actor_info`, effect wrappers, `crate_should_fire`; `xrr_patch_restrictor_logic` (line 536); **C++** `in_condlist_replay()` (`sync/xrr_relation_sync.cpp`, tests boolean true) | "effects are firing from a condlist, which the peer replays and the host re-derives" | yes (xpcall) | save/restore, nests correctly |
| `_G.xrr_current_condlist` | same wrap | qse `crate_should_fire` | the condlist whose `+info` gates decide a crate effect | yes | save/restore |
| `_G.xrr_suppress_condlist_info_sync` | same wrap (prev saved, false inside); set true by qse `xr_effects.create_squad` on a peer inside a condlist | **C++** `xrr_peer_suppress_condlist_info()` (`net/xrr_rpc_join.cpp`) | "don't send this condlist's self-latch `+info` up" | yes (cleared by the outer xpcall restore) | save/restore at the outer scope; the inner set is a latch until that scope ends |
| `_G.xrr_in_reward_effect` | qse effect wrapper (`nested` saved, true, `pcall`, restored) | the same wrapper | "outermost reward effect only captures" | yes | save/restore |
| `_G.xrr_host_driven_task_effect` | `xrr_patch_quests` `task_callback`, peer branch, around `pcall(_orig_task_callback)` | `mod_patches/xrr_patch_quest_drx` (2 sites) | "this on_complete / on_fail replay is host-driven, so the peer's DRX overrides no-op" | yes | bool, reset to false |
| `_G.xrr_completing_task_id` | `xrr_patch_quests` `task_callback`, host / solo branch: `= id` … `= false` | `xrr_patch_quest_story_effects` (accumulate reward; `fetch_reward_and_remove`), `xrr_patch_task_guards` (line 159), `mod_patches/xrr_patch_quest_drx` (line 150) | "which task's on_complete is running, so effects accumulate into one QUEST_REWARD" | **partly.** The call is in a `pcall` only when `reward_task or penalty_task`; otherwise `_orig_task_callback(tsk, state)` runs unprotected (line 1101), so a throw leaves the id set. Also set in solo, because the branch is the `else` of `XrrIsClient()` | value, reset to false; no nesting |
| `_G.xrr_looting_for_peer` | `xrr_net_client.xrr_ensure_corpse_loot` around `pcall(create_release_item)` | `mod_patches/xrr_patch_skills` (line 48) | "corpse loot generated for a peer looter" | yes | bool |
| `_G.xrr_quest_accept_conn` | `xrr_patch_quests.OnQuestAccept` (story-handler path) around `with_peer_dialog` (pcall) | `xrr_patch_common` arena handler, `xrr_patch_companions`, `xrr_patch_wounded`, `mod_patches/xrr_patch_quest_drx`, `mod_patches/xrr_patch_individually_recruitable_companions` | "which peer connection triggered this story handler" | yes | value, reset to nil |
| `_G.xrr_qse_info_hook` | qse `apply` (one-shot) | qse `apply` | "info callback already registered" (install latch; matters only under `-keep_lua`) | n/a | never cleared |
| `_G.XrrSuppressTransitionNotice` | `xrr_net_client.xrr_change_level` | `xrr_patch_common` `ChangeLevel` wrap (read and cleared) | "this reload is host-directed, so send no TRANSITION_PENDING" | consumed on read | one-shot |
| `_G.XrrPeerWorldOrphaned` | `xrr_core` (false), `OnSessionLost` (true) | `XrrIsHost`, `is_peer()` ×3 files | "peer world without a host" | n/a | latch until the VM is rebuilt |
| `_G.XrrDebugTasks` | seeded only | `xrr_net_client` (2) | debug switch | n/a | — |

Module-local scope flags (`grep -nE "^\s*local\s+_?[a-z_]*(applying|in_|suppress|dispatching|depth|replaying|muted|…)…= (false|0|nil)"` and reading the code):

| flag | file, function | error-safe | kind |
|---|---|---|---|
| `swap_depth` (IsStalker swap), `send_depth` (SendScriptCallback swap) | `xrr_patch_common` `call_with_proxy_isstalker`, `avatar_rules` | yes (pcall) | **depth counters** |
| `_capture` (arena payout) | `xrr_patch_common.patch_arena_reward_all` | yes | value |
| `_capturing` (arena loadout) | `xrr_patch_client.apply` `xr_effects.bar_arena_teleport` | **no.** `_orig_arena_tp` is called unprotected, so on a throw `_capturing` stays a table and every later `alife_create` on the peer appends to it until the next arena teleport | value |
| `_G.AC_ID` swap | `xrr_patch_common.patch_minigun_avatar_target` | yes (pcall) | save/restore |
| `db.actor` / `AC_ID` / `level.actor_moving_state` swap | `xrr_patch_common.call_with_player_identity` | yes (inner pcall) | save/restore |
| `peer_dialog_npc_id` | `xrr_patch_quests` `with_peer_dialog`, `without_dialog_sham` | yes | value, mirrored to C++ `SetPeerDialogActive` |
| `_frar_pay_tid` | qse `call_binding_pay` | yes | value |
| `_dispatching_box_open`, `_disassembling_for_peer` | `xrr_net_server` | yes | bool |
| `dis_suppress_until` | `xrr_net_server.xrr_host_on_container_disassemble` | n/a | 5 s time window |
| `applying` / `issuer` | `xrr_patch_companions` (~line 319) | yes | bool |
| `in_order` | `mod_patches/xrr_patch_useful_idiots.as_order` | yes | bool |
| `_in_wrap` | `xrr_patch_effects` | yes | bool |
| `in_sync` | `xrr_patch_quests` (`CreateTimeEvent` capture, ~line 610) | yes | bool |
| `replaying` | `xrr_patch_restrictor_logic` | yes | bool |
| `in_loot` | `xrr_loot_gesture` | UI state | bool |
| `warn_muted`, `fetch_render_fired`, `transition_fade_on`, `_xrr_sleep_guard_until` | quests, quests, common, weather | n/a | latches / time windows |

**Near-duplicates.**
- `xrr_restoring_tasks` is always set inside `xrr_applying_remote_task`, by the same function.
- `xrr_suppress_condlist_info_sync` is meaningful only while `xrr_in_condlist_effects` is set.
- `xrr_patch_companions.applying_order()` and `useful_idiots`' `in_order` answer the same question ("in a player's order"); `useful_idiots` line 85 ORs the two.
- `xrr_host_driven_task_effect` (peer, task replay) and `xrr_in_condlist_effects` (peer, condlist replay) both mean "this is a replay of host-authoritative effects" for different entry points.
- C++ counterparts in the same family: the `InfoPortionApplyScope` bool behind `XrrPda():IsApplyingRemoteInfo()`, `AchievementApplyScope`, the news depth counters reached through `xrr_with_news_broadcast` / `xrr_without_news_broadcast`, `BeginOwnGoodwill` / `EndOwnGoodwill` (`s_own_depth`, a depth counter, entered from `xrr_patch_common.patch_reset_goodwill_own` under pcall), `ArmQuestConsume` (a time window), `PeerChainWindow`, and `SetPeerDialogActive`.
- None of the Lua "applying remote" flags (`xrr_applying_remote_task`, `xrr_applying_logic_section`) has a C++ scope behind it; they are pure Lua.
- No flag is set around a call without protection except `xrr_completing_task_id` (one path) and `_capturing`. All the `_G` booleans are bools reset to `false`, not depth counts; only qse's three save/restore flags and common's two depth counters nest.

---

## 4. Existence guards

The rule (CONTRIBUTING.md, "Scripts and configs") forbids guarding shipped modules and engine globals. It allows the `modxml_*` console-cmd gate, and a `_G` name another script publishes where the reader can run first. "Shipped" here means base `anomaly_unpacked/scripts` (415) + repo-root `gamedata/scripts` + xrRazom (590 names, `/tmp/shipped.txt`).

**Counts.**
- `XrrX and XrrX()`-style accessor / predicate existence: **5**, all `XrrIsClient and XrrIsClient()` / `XrrIsConnected and XrrIsConnected()`: `xrr_menu.script` lines 163, 168, 174, 253 and `xrr_travel_settings_authority.session_rule` line 64. Both run in the main-menu VM before `xrr_core` publishes the name (the comment in `session_rule` says so). These fall under the published-`_G`-name exception.
- Nil-guards on accessor results (`local n = XrrNet() if not n`, `if not XrrNet()`): **0** (`grep -rnE "local ([a-z_]+) *= *Xrr(Net|…)\(\)" -A1 | grep "if not"` gives only method-result false positives).
- `type(M.f) == "function"` with M a shipped module: **19** (`grep -noE 'type\([a-z_]…\.[A-Za-z_…]*\)\s*[~=]=\s*"function"'`, filtered by module list).
- `if [not] M.f then` with M shipped, `db.*` excluded: **49 hits**. About 10 of them test runtime data or own latches rather than existence (`axr_main.__xrr_fu_isolated`, `safe_release_manager._xrr_fingerprinted`, `axr_companions._xrr_orders_forwarded`, `axr_main.config`, `treasure_manager.caches` ×2, `dialogs.last_task_id` ×2, `axr_task_manager.ongoing_tasks`, `bind_campfire.campfires_all`). That leaves **about 39** function / class existence tests on base modules.
- "INSTALL FAILED / WARNING … missing" log branches: **68 lines** (`grep -nE '(INSTALL (FAILED|WARNING)|missing)' | grep -E 'log\(|printf\(|printe\('`): 20 in `xrr_patch_common`, 13 in `mod_patches/xrr_patch_nta` (an optional mod, so legitimate), 3 in `mod_patches/xrr_patch_pba`, and the rest spread over 17 files.
- Capture-then-`if not orig then return`: 10.
- Guards on xrRazom globals that are seeded at file scope or in `xrr_core`: 7 (`grep -nE '(_G\.)?(xrr_[a-z_]+) and (_G\.)?\2(\[|\.)'`) + 3 (`if [not] _G.xrr_* then`).
- Guard on an xrRazom function: `xrr_patch_weather.apply` `if xrr_register_cleanup then` (always defined by `xrr_core`).

**20 examples**, file + function, with the guarded name:
1. `xrr_patch_weather.apply`: `if xrr_register_cleanup then` (an xrRazom global).
2. `xrr_patch_client.apply` (`actor_on_item_take_from_box` callback): `_G.xrr_treasure_boxes and _G.xrr_treasure_boxes[id]`. It is seeded at `xrr_net_client` file scope, so the guard may be a load-order case.
3. `xrr_patch_quests.generate_available_tasks`: `_G.xrr_quest_avail_full and …`, seeded at line 16 of the same file.
4. `xrr_patch_quests.xrr_peer_task_offer_preview`: `_G.xrr_task_offer_msgs and …`, seeded at line 13.
5. `xrr_patch_quests.OnQuestAccept`: `_G.xrr_story_quest_handlers and …`, seeded at line 62.
6. `xrr_patch_quests` (line 1848): `_G.xrr_task_sim_overrides and …`, seeded at line 68.
7. `xrr_quest_serialize` (line 13): `_G.xrr_local_tasks and …`, seeded in `xrr_patch_quests`.
8. `xrr_net_client` (line 361): `_G.xrr_synced_task_text and …`, seeded in `xrr_core` and never nil'd.
9. `xrr_net_client` (line 475): `if not _G.xrr_shadow_dedup then return end`, seeded in `xrr_core`.
10. `xrr_patch_client.apply`: `XrrTraderProfiles and XrrTraderProfiles[npc:id()]`, seeded at `xrr_net_client` file scope.
11. `xrr_callbacks.wrap_item_use_gate`: `local orig = _G.CInventory__eat if not orig then return end` (repo-root engine-callback global).
12. `xrr_callbacks.on_game_start`: `if bind_stalker_ext.actor_on_first_update …` / `elseif not …` with a FAILED log.
13. `xrr_patch_client.apply`: `if type(xr_effects.bar_arena_teleport) == "function"`.
14. `xrr_patch_client.apply`: `if item_backpack.UICreateStash then`, `if itms_manager.use_place then`, `if release_item_manager.clear and …`.
15. `xrr_patch_common.patch_arena_gear_ownership`: `type(xr_effects.bar_arena_teleport) / _2 == "function"`.
16. `xrr_patch_common.patch_arena_reward_all`: `type(dialogs.relocate_money_to_actor) == "function"`, `type(dialogs_bar[name]) ~= "function"`.
17. `xrr_patch_common.patch_combat_ignore_proxy_bypass`: `if orig_check_enemy_name then … else log("INSTALL WARNING …")`, `if process and process.enemy_callback`, `if xr_danger.evaluator_danger`, `if camper and camper.process_danger`, `if heli_cls and heli_cls.is_enemy`.
18. `xrr_patch_common.patch_sleepbag_packup`: `if not item_tent.use_compression_bag then return end`.
19. `xrr_patch_bribe` (lines 146–149): `type(xr_bribe.set_bribe / cmd.bribes_reset / announce_break / at_peace) == "function"`.
20. `xrr_net_client.xrr_ensure_corpse_loot`: `if death_manager.create_release_item then` and `if item_money.actor_on_loot_money then`. Also in `xrr_net_server.xrr_wrap_mutant_loot_host`: `if not ui_mutant_loot.UIMutantLoot then return end`.

Others of the same kind: `xrr_patch_currency.on_game_start` / `apply_*` (9 `if M.Class/f then` tests, lines 29–115), `xrr_patch_anomalies` (`type(bind_anomaly_field.*)` ×2), `xrr_patch_fasttravel` / `xrr_patch_routes` / `xrr_patch_task_guards` / `xrr_patch_teleport` (`type(…) ~= "function"`), `xrr_patch_quests` (`axr_task_manager.trigger_fetch_func`, `generate_cache`, chimera / agr_u / delivery functions), and `xrr_patch_game_setup.on_game_start`. The last one tests `game_setup.*` / `bind_item.*` tables that exist only when the unlocalizer is configured, and logs "not unlocalized"; that test is configuration-dependent rather than an existence test. Not counted as violations: guards in `mod_patches/` on the patched optional mod's own symbols (`if not nta_utils`, `if not perk_based_artefacts`, `drx_da_main`, …).

---

## 5. Structure

**Wiring.**
- Each script's `on_game_start` runs in axr_main's unsorted order; `xrr_callbacks.script` says so in its header. `xrr_callbacks.on_game_start` explicitly orders 15 `apply()` calls: common, activatables, logic_section, client (peer only), anomalies, weather, task_guards, quests, quest_story_effects, restrictor_logic, quest_drx, companions, useful_idiots, immersive_sleep, mcm_authority, travel_settings_authority.
- `xrr_callbacks.on_game_start` then installs the first-update chain guard on `bind_stalker_ext`, the `CInventory__eat` wrap, and 15 callback registrations.
- At file scope `xrr_callbacks` wraps `axr_main.callback_set` / `callback_unset`, so every `actor_on_first_update` registrant gets a pcall in a session.
- Every other `xrr_patch_*` and mod patch uses its own `on_game_start`. Several carry `_applied` / `_installed` one-shots, which matter only under `-keep_lua`.
- Cleanup goes through `xrr_register_cleanup(fn)` (`xrr_core`; 20 registrations, `grep -c "xrr_register_cleanup("`), run by `xrr_session_cleanup`.

**`xrr_patch_client.apply()`.** One 779-line function. Hand count, cross-checked by grep over its body (`sed -n 62,840p`):

| kind | count |
|---|---|
| `= NOP` | 37 |
| `= RETURN_TRUE` / `RETURN_FALSE` | 4 |
| empty-body methods / functions (`function X() end`, incl. `= function() end`) | 18 |
| constant-return bodies (`return true/false/nil end`) | 12 (6 DynamicNewsManager `Tick*` true, `RadioInHeli` false, `enemy_callback` false, 4 `sim_board` nil) |
| data replacements | 1 (`death_manager.item_by_story_id = {}`), plus `tasks_defense.load_state({})` |
| wrappers that call the original (conditionally or after work) | ~25 (2 `net_spawn`, `release_item_manager.clear`, `alife_create_item`, `map_add_object_spot_ser`, `bar_arena_teleport` + capturing `alife_create`, `evaluate_parts`, `detach_addon`, `func_disassembly`, `init_drop_settings`, `try_switch_to_another_section`, `trade_init`, `is_trader`, `kill_actor`, 5 squad methods via loop, squad `on_register` / `on_unregister`, `ui_mutant_loot.start`, `SetMutantState`) |
| full replacements (no original) | ~17 (`safe_release_manager.release` / `execute_destroy_callback`, `_G.alife_create`, `trade_manager.update`, `ui_debug_launcher.release_obj`, `CRandomTask:task_fail`, `itms_manager.new_game_equippment`, `se_smart_terrain:update`, `squad:update`, `spy_task_target_functor`, `xr_wounded.is_wounded` / `is_heavy_wounded_by_id`, `xr_combat_ignore.is_enemy`, `UICreateStash:OnAccept`, `item_tent.itm_tent_func`, `itms_manager.use_place`, `move_mgr:initialize`) |
| callback unregistrations | 8 (6 via `unregister_cb`: `guaranteed_loot` + 5 warfare; 2 direct `UnregisterScriptCallback` on `tasks_defense` / `tasks_guide`) |
| callbacks / timers added | 5 `RegisterScriptCallback`, 1 `CreateTimeEvent` (phantoms), 1 `AddUniqueCall` |
| C++ gate | `XrrNet():SetClientCreateGate(true)` (+ cleanup) |

The whole file is installed only on a peer, by `xrr_callbacks`. It is never undone: the VM rebuild restores vanilla (lua-script-env.md, "a wrap that is never undone is safe only because of the rebuild").

**`mod_patches/xrr_patch_peer_world_init.script`** (58 lines). Its `on_game_start` returns unless `XrrIsClient()`. It then walks three data tables: `NOPS` (8 `{module, fn}` rows → `function() end`), `CALLBACKS` (3 rows → `UnregisterScriptCallback`) and `SEEDS` (1 m_data flag set `on_game_load`). It tests `if m and m[fn]` per row, because the rows name optional mods.

**C++ → Lua handlers.** C++ calls named globals through `xrr_lua_call_safe` / `xrr_lua_call_bool` / `lua_getglobal` + `xrr_lua_pcall` (`core/xrr_lua_call.h`). 83 distinct names are called through `xrr_lua_call*` (`grep -rnoE 'xrr_lua_call[a-z_]*\(\s*[A-Za-z_]+,\s*"[A-Za-z_]+"' | sort -u`), plus a few raw `lua_getglobal` sites (`OnPeerQuicksaveRequest`, `OnArtifactPath`, `OnMutantLootRequest`, `OnAchievementBulk`, …).
- `xrr_net_client.script` exports 31 `_G.On*` and `xrr_net_server.script` exports 10, so **41** live there. Across all scripts there are 67 distinct `On*` globals; the others sit in `xrr_patch_quests` (`OnQuest*`), `xrr_patch_weather` (`OnTimeChanged`, `OnWeatherChanged`, …), `xrr_patch_common` (`OnTransitionPending` / `Cancel`), `xrr_script_event` (`OnScriptEvent`) and others.
- Of the 41, **0** have, as their only work, a callback into an `Xrr*()` accessor (accessor calls per body by `grep -oE 'Xrr…\(\):[A-Za-z]+'`).
- Four make an accessor call, and each does Lua-side work first:
  - `OnForcedTaskState`, host branch: writes `tsk.forced_status`, then `SendForcedTaskState`.
  - `OnMutantLootClose`: lock table + pstor writes, then `SendMutantLootedEdge`.
  - `OnPlayerConnected`: reads `db.actor` position, `has_alife_info("story_mode_disabled")` and `game_difficulties.get_eco_factor`, then `SendLoadLevel` / `SendShowStart`. Most of its inputs are engine state; the Lua-only parts are the story-mode info and the eco factor.
  - `OnRankingRequest` → `xrr_patch_pda.on_ranking_request`: vanilla Lua rankings, then `XrrPda():SendRankingResponse`.
- 7 are one-line Lua→Lua trampolines: `OnMutantLootState`, `OnLogicSection`, `OnRankingResponse`, `OnRfBind`, `OnRadioChannelState`, `OnRankingRequest`, `OnPdaStashReveal`.
- The `xrr-lua-loop-checker` agent was not run.

---

## 6. Largest scripts and functions; deepest role / flag ladders

Largest scripts (lines): `xrr_patch_quests` 2036, `xrr_net_client` 1176, `xrr_patch_common` 1117, `xrr_patch_client` 903, `xrr_patch_restrictor_logic` 805, `mod_patches/xrr_patch_nta` 728, `xrr_patch_companions` 690, `xrr_patch_weather` 689, `xrr_patch_meet` 643, `xrr_net_server` 612.

Largest top-level functions, measured `function` to the next column-0 `end`, so they include nested closures:

| lines | function |
|---|---|
| 982 | `xrr_patch_quests.apply` |
| 779 | `xrr_patch_client.apply` |
| 214 | `xrr_patch_pda.on_game_start` |
| 185 | `xrr_patch_common.patch_combat_ignore_proxy_bypass` |
| 182 | `xrr_menu.install_methods` |
| 180 | `mod_patches/xrr_patch_quest_drx.apply` |
| 170 | `xrr_patch_inventory.on_game_start` |
| 129 | `xrr_patch_quest_story_effects.apply` |
| 129 | `mod_patches/xrr_patch_hideout_furniture.on_game_start` |
| 112 | `mod_patches/xrr_patch_nta.install_mirage` |

**Ten deepest role / flag ladders** (conditions quoted in order):

1. `xrr_patch_quests` `task_callback`:
   - `if XrrIsHosted()` → `if state == task.completed` → `if rtask` → `if not rtask.forced_status` (and the `task.fail` mirror);
   - then `if XrrIsClient()` [`_G.xrr_host_driven_task_effect = true`, pcall] `else` `_G.xrr_completing_task_id = id` → `if reward_task or penalty_task` → `completing = (state == task.completed) and XrrIsHosted()` → `if need_by_sec` → `if completing then ArmQuestConsume` → `if reward_task or penalty_task` (pcall) `else` (unprotected) → `if before` → `if remainder > 0` → `if reward_task … elseif penalty_task`.
2. `xrr_patch_quests` `CRandomTask:give_task`: `if self.task_info[task_id]` → `if XrrIsHosted()` / `elseif XrrIsClient()` → `if _G.xrr_applying_remote_task` / `else` → `if not (host_id and host_id > 0)` → `if host_id and host_id > 0` → `if fsec` / `else`; final `else` (SOLO).
3. `xrr_patch_quest_story_effects` `SUPPRESS_ON_PEER` wrapper: `if not (XrrIsClient() or XrrIsHosted())` → `if XrrIsClient() and _G.xrr_in_condlist_effects` → `fetch_tid = name == "reward_random_money" and not _G.xrr_in_condlist_effects and XrrIsHosted() and take_fetch_pay_relay()` → `nested = _G.xrr_in_reward_effect` → `captures = capture and not nested and XrrIsHosted() and _G.xrr_in_condlist_effects` → `if not ok` → `if fetch_tid` → `if captures` → `if not cok / elseif _G.xrr_completing_task_id / elseif money or items`.
4. `xrr_patch_quests` `CGeneralTask:check_task`: `if not db.actor` → `if is_peer()` → `if not (local_tasks and local_tasks[self.id])`; `if not XrrHosting then return orig`; `if not self.t`; `if w and w.pass and self.stage == 0` → `if peer_contrib` → `if satisfied` → `if prev_stage ~= 1`; then `if stage/target/giver changed … elseif self.current_target` → `if se` → `if not sent / elseif elapsed and drift` → `if HostIdIsSquad`.
5. `xrr_patch_common` `xr_effects.bar_arena_teleport_2`: `if not (XrrIsHosted() or XrrIsConnected())` → `if box2` → `if not XrrIsConnected()` → `if box` → `if not next(_arena_deposit)` → `if XrrIsConnected() / else` → `if csv` → `if mine[id]`; `if XrrIsConnected() / else`.
6. `xrr_core.alife_release`: `if XrrIsConnected() and xrr_is_host_owned(se_obj.id)` → `if not (creature or squad_cls) and XrrNet():PeerChainWindow()` → `if not creature`; `if creature` → `if squad` / `elseif squad_cls` / `else` → `if XrrIsHosted() or XrrIsConnected()` / `else`.
7. `xrr_patch_restrictor_logic.try_switch`: `if XrrSessionActive` → `if XrrHosting` → `if actor and l and XrrPeerCount > 0 and has_actor_conds(st, l)` → `if not (ost and ost.xrr_local)` / `else` → `if ost and ost.xrr_local == false`.
8. `xrr_patch_restrictor_logic.switch_to_section`: `st = XrrSessionActive and npc and db.storage[...]` → `if not (st and st.xrr_local == false)` → `if not XrrHosting` → `if not _G.xrr_applying_logic_section` → `if switched` → `if not st.active_section`; `if XrrPeerCount > 0`.
9. `xrr_patch_common` `dialogs_bar[name]` (arena reward): `if XrrIsConnected()` (delegate) → `if not (XrrHosting and XrrPeerCount > 0) then return fn()` → `_capture = 0`, pcall → `if not ok` → `if m > 0`. Paired handler: `pid and pid > 0`.
10. `xrr_callbacks.xrr_first_update_guard` + `actor_on_first_update`: `if not _G.GameLoaded` → pcall(`actor_on_first_update`: `if _G.GameLoaded` → `if not (XrrSessionActive or XrrWillHost())`) → `if not (XrrSessionActive or XrrWillHost())` → pcall chain → `if not ok`. The same predicate pair is tested in both functions on one frame.

Runner-up: `xrr_patch_weather.apply` → `apply_host` / `apply_peer` (install-time) with re-tests inside (see 1.3). Also `xrr_patch_common.item_tent.use_compression_bag` / `itm_tent_bag_func`: `if XrrIsClient()` → … `if XrrIsHosted()` → … else vanilla.

---

## 7. Existing patterns that solve guarding well

| pattern | where | use |
|---|---|---|
| Install-time role gate around a whole file | `xrr_callbacks.on_game_start`: `if XrrIsClient() then xrr_patch_client.apply() end`; `mod_patches/xrr_patch_peer_world_init` (`if not XrrIsClient() then return end`) | ~11 files of 91 that use predicates (1.3) |
| Role-split install | `xrr_patch_weather.apply` (`apply_host` / `apply_peer`), `mod_patches/xrr_patch_rf_packages` (`apply_peer` / `apply_host`), `mod_patches/xrr_patch_useful_idiots` (`install_host` / `install_peer`, with `XrrWillHost()`), `xrr_patch_game_setup` (`XrrIsClient() or not XrrWillHost()` → `apply_host`) | 4 files |
| Data-table registration, gated once | `xrr_patch_peer_world_init` `NOPS` / `CALLBACKS` / `SEEDS` (12 rows, one gate) | 1 file; the project memory index records it as the place for redundant mod world-inits on the peer |
| Host-only dispatch decided in C++, with Lua handlers that carry no role test | `xrr_use_intent.register` / `dispatch` ("Called on the host only"), 33 `register` calls; `xrr_script_event.register` / `dispatch`, 6 calls | 39 registrations |
| Helper wrapper that installs "host-only, else original" | `xrr_patch_quests.wrap_hosted_status(name, fn)` (`if not XrrHosting then return orig(...)`) | 7 uses, local to that file. `mod_patches/xrr_patch_nta` writes the same shape by hand 5 times (`if not XrrIsHosted() then return orig(tsk, task_id) end`), and `install_pump_station_defense` once more |
| "Peer forwards, host runs" helper | `xrr_dialog_delegate.run_on_host(module, fn)`: the wrapper tests `XrrIsHost()` and otherwise sends `SendQuestAccept`; the host side registers into `xrr_story_quest_handlers` | 8 call sites |
| Named predicate helpers | `is_peer()` (4 files, two spellings), `in_session()` / `_ana_in_session()` (6 files, two spellings), `on_peer()` (2), `hosting_peers()` (1) | file-local copies, not shared; the other ~400 guard lines are written inline |
| Plain-global flags for hot paths | `XrrSessionActive` / `XrrHosting` / `XrrPeerCount` (C++ `sync_lua_session_flags`), documented in lua-script-env.md | 155 uses vs 300 `XrrIs*()` calls (counts in 1.1) |
| Error-safe scopes | `with_peer_dialog`, `call_with_proxy_isstalker` (depth), qse `pick_section` save / restore + `xpcall`, C++ `xrr_with_news_broadcast` / `xrr_without_news_broadcast` (depth, `lua_news_scope`) | all but two Lua scopes are pcall-protected (section 3) |
| Cleanup registry | `xrr_register_cleanup` | 20 registrations |

---

## What I did not check

- I did not read every function in the 109 scripts outside the seven named files and the 12-script sample. The counts for those are grep-level (the guard-line extraction and the module-name filter) and were not classified per site.
- The existence-guard filter uses module names from an unpacked copy of the base game's `scripts.db0` (base game only) plus the repo layers. GAMMA- or mod-supplied overrides of base modules were not considered, and neither was whether a base function exists in every supported Anomaly version.
- `3rd party mods/` (MCM, FDDA, …) was not treated as shipped.
- I did not verify that every C++ `xrr_lua_call*` site corresponds to a live Lua global, nor gating at the C++ caller for all 83 names. Only the ones cited above were read: `net/xrr_rpc_pda.cpp` handlers, `OnSessionLost` / `OnConnected` in `xrr_net_manager.cpp`, and the mutant-loot request.
- I did not run the `xrr-lua-loop-checker` agent. The round-trip count is from accessor-call greps over handler bodies, one level deep (it follows the one-line trampolines only for `xrr_patch_pda.on_ranking_request` and the radio / pda / logic forwarders' accessor use).
- Anything at runtime: no logs, no game runs. Claims about the orphan window, the host's first-entry timing and the absence of host → solo are from code and docs only.
- The `-keep_lua` path and the main-menu VM (`modxml_*`, `xrr_menu`) were not audited beyond the five predicate-existence guards.
- I did not measure how much luabind overhead the stacked predicate calls actually add.
