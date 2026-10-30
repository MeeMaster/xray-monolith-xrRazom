# Contradictions: package S

Index of every contradiction the S ledgers found. The full doc-says / code-does text is in the named
ledger's §5. **Rule for all of them:** the guide states only what the code does. "Resolved" means
the code settles which side is right; "open" means the code alone does not.

## Settled by the code (the guide follows the code)

| Id | Ledger | Short form |
|---|---|---|
| PS1 | xrr_actor_pstor_ownership | The pstor restore rides the actor snapshot, not Phase A |
| PS2 | xrr_actor_pstor_ownership | Host-side task-registry GC as designed is not what the code does |
| PS3 | xrr_actor_pstor_ownership | The single-blob m_data stage 2 model was replaced by the per-key sweep |
| PS4 | xrr_actor_pstor_ownership | The manifest has 15 keys, not 17 (`drink`/`sleep` dropped, f860ff4ce) |
| PS5 | xrr_actor_pstor_ownership | The m_data fire point is at world create, not after `JOIN_BULK_COMPLETE` |
| PS6 | xrr_actor_pstor_ownership | `xrr_peer_mdata.dump_keys` is not the knob that exists |
| PS7 | xrr_actor_pstor_ownership | `xrr_local_` keys: the host never sends them, but a peer's go into PeerDb |
| PS8 | xrr_actor_pstor_ownership | The flush runs on every `LOAD_LEVEL`, not "at a transition start" (guide-wrong) |
| PS11–PS13 | xrr_actor_pstor_stage0_results | Stage-0 "today" numbers, rule 4, per-NPC binders: history, stale |
| PS14 | xrr_dbg_pstor_patch | "`git apply` it to bring the probe back" is stale; the harness mirrors 2026-08-14 rules |
| MB1–MB4 | xrr_peer_mdata_sweep | Lua encoder surface, status block, CTime detection, scratch writers |
| MB6 | xrr_peer_mdata_sweep | "The blob applies last": it applies first, at world create. The rule stands, the reason was wrong (script comment fixed) |
| MB7 | xrr_peer_mdata_sweep | Non-manifest keys survive a cross-level ChangeLevel (guide-wrong) |
| MB8–MB13 | xrr_actor_state_before_first_update | The rev-4 owed-snapshot model is retired; the code is the §7a shape |
| MB14 | xrr_actor_state_before_first_update | `set_game_loaded` comment on "a save load's second LOAD_LEVEL" (comment fixed) |
| MB15–MB16 | memory_S_mdata_boot | Stale line numbers, rotation / `live_key` vocabulary in the staleness note |
| MB17 | memory_S_mdata_boot | `default_faction` is probably covered by the faction channel |
| MB18 | memory_S_mdata_boot | `disguise_state` does have a competing channel (`xrr_patch_disguise`) → suspected defect |
| MB19 | memory_S_mdata_boot | History-index line 46 points at a §7 that is being deleted |
| ST1 | xrr_host_authored_settings | Friendly fire is now evaluated on the host only (41623e596) (guide-wrong) |
| ST2–ST3 | xrr_host_authored_settings | Status line, wire numbers |
| ST4–ST10 | xrr_mcm_host_authority | Overlay covers `[options]` too; the map is not on `XrrNetManager`; the callback gate is `is_game_loaded`; the checkbox lock gap is closed by `capture_checks`; … |
| ST11 | xrr_settings_migration_from_mcm | 21 settings, not 16 |
| ST12 | xrr_settings_migration_from_mcm | Host value via overlay map + cvar fallback, not a separate accessor |
| ST14 | xrr_settings_migration_from_mcm | `UIOptions` fills only the slider registry, not six |
| ST16 | xrr_settings_migration_from_mcm | `xrr_max_players` is read in more than one place |
| ML1 | xrr_main_menu_patch_not_replace | `insertElementBefore` is no longer broken (upstream 2180e9839) (comment fixed) |
| ML2 | xrr_main_menu_patch_not_replace | `main_menu_on_init` is not the last statement of `__init` (comment fixed) |
| ML4–ML5 | xrr_main_menu_patch_not_replace | Stale anchors, "uncommitted" status |
| ML6–ML9 | xrr_load_hold_shroud | "No code changed" (built, 3d05712c9); release call site; arming per branch; state location |
| ML10 | xrr_join_notify_and_ready_barrier | The barrier keys on `PEER_LIVE`, not `CLIENT_READY` |
| ML11 | xrr_join_notify_and_ready_barrier | The gate sits in `CALifeUpdateManager::change_level` |
| ML13 | xrr_join_notify_and_ready_barrier | No "wire frontier" exists |
| ML15 | xrr_join_notify_and_ready_barrier | "Uncommitted" status |
| CS1 | xrr_config_manifest_exact | Committed 9c5fdf4fe |
| CS2 | xrr_config_manifest_exact | A `NOT HERE` line carries no size/path/archive (guide-wrong) |
| CS3 | xrr_config_manifest_exact | The "should not happen" fallback is reachable (xrr_rewrites files) → suspected defect |
| CS4 | xrr_coop_save_gate | A refusal is the script event `xrr:save_refused`, not `PEER_SCREEN_MSG` |
| CS5 | xrr_coop_save_gate | Status header self-contradicts |
| CS6 | xrr_coop_save_gate | `gamma/SUPPORT_STATUS.md` YACS row stale (package G) |
| CS7 | xrr_coop_save_gate | `xrr_menu.script` "console commands are blocked" (comment fixed) |
| CS8–CS10 | shipped_host_save_considerations | Transfer limits, claim location, reconciler list stale |
| CS11–CS17 | xrr_player_rename | The MCM trigger and storage are gone; the trigger is the `xrr_player_name` cvar (05faa9a4c) |
| CS18 | memory_S_connect_saves | Guide: a menu wait would crash because `CMainMenu::OnFrame` ticks before its level guard. Code: `xrr_menu_tick()` is itself guarded (`!g_pGameLevel \|\| !bReady`). **Resolved:** drop the crash reason; the rule stands on the user's decision (`feedback-no-main-menu-wait`) |

## Open

| Id | Ledger | Why open | Next |
|---|---|---|---|
| ML12 | xrr_join_notify_and_ready_barrier | `replay_deferred_load_level` replays only the newest held `LOAD_LEVEL`; the design says an earlier SAVE_LOAD wins | **Traced in review:** real, narrow, enabled by an early `PEER_LIVE` (review R6). Rows in closeout (e) |
| PS (DETACH flush) | xrr_actor_pstor_ownership §8b | On a host save load the peer's flush of pre-load pstor/m_data can be stored over the loaded PeerDb record; keys the save lacks are never deleted | Same timing family as ML12 (a host save load racing the peer's in-flight state). `code_issues_to_revalidate.md` |
| ST13 | xrr_settings_migration_from_mcm | Hosting page editable on a peer; the design planned a lock | **User: leave it.** Not a gap |
| ST15 | xrr_settings_migration_from_mcm | Four `xrr_session` rows show the peer's own value under the lock; two of them govern the peer's own teleports | **User: the whole page should be host-synced.** Defect against intent → closeout (e), guide known gap |
