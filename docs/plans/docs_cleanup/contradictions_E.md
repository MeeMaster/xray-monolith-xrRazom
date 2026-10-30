# Contradictions: package E

## xrr_isstalker_avatar_sweep

Ledger: [xrr_isstalker_avatar_sweep.md](xrr_isstalker_avatar_sweep.md). Target: `engine/actor-avatar-npc.md#class-tests`.

| Id | Doc says | Code does | State |
|---|---|---|---|
| E-IS1 | Audit: `xrr_patch_kill_tracker` re-registers `ish_kill_tracker.new_kill` on both death callbacks and wraps `safename` | Wraps `safename` only; `1819f105b` removed the `new_kill` wrapper (the swap sent it into `kse_obj:character_name()` on the avatar CSE) | settled: code right |
| E-IS2 | Audit: `xrr_patch_paw.script` patches `ui_paw_reticle.IsValidTagTarget` / `GetTargetName` and `valid_waypoint_target` | No `IsStalker` handling; PAW is switched off in a session (`switch_off_in_session`) | settled: code right |
| E-IS3 | Audit/commit `6c804e861`: `xrr_patch_faction_id.script` exists | File absent (removed by the user's call) | settled |
| E-IS4 | Audit: `patch_combat_ignore_proxy_bypass` suppresses `on_enemy_eval`; `xrr_patch_pda` comment contradicts its code | Both fixed: `is_enemy` bypass dispatches `on_enemy_eval` under the swap; the `on_game_start` rankings comment matches | settled |
| E-IS5 | Audit: `bind_monster` / `bind_heli` / `bind_physic_object` keep excluding because the peer's counter is credited from C++ `xrr_rpc_npc_hit.cpp` | `xrr_rpc_npc_hit.cpp` sends no stat increment; rank/rep credit is drift (`forward_progress_delta`), heli credit is `patch_heli_kill_attribution`; the peer's `killed_*` statistic path was not located | **unsettled, minor**: Class tests does not state this reason; writer must not import it |
| E-IS6 | Class tests: `patch_character_community_avatar` returns the object's own `character_community()` | Only when non-empty; otherwise vanilla (`"monster"`) | omission, add |
| E-IS7 | Class tests: `patch_motivator_death_dispatch` re-raises `npc_on_death_callback` and stamps `death_by_id` | Also sets `death_time`, after the original runs | omission, add |

## xrr_draftsman_identity_swap

Ledger: [xrr_draftsman_identity_swap.md](xrr_draftsman_identity_swap.md). Target: `engine/actor-avatar-npc.md#the-identity-swap`, `#hits`.

| Id | Doc says | Code does | State |
|---|---|---|---|
| E-DS1 | Source §2/§6.3: the peer never dispatches before-hit for its own shots; the host dispatch is the only gate | `CAI_Stalker::Hit` / `CBaseMonster::Hit` → `xrr_on_mirror_hit` → `raise_before_hit` on the peer; target already says both machines | settled: code + target right, source stale |
| E-DS2 | Source §3c: host fills `weaponID` from the avatar's `ActiveItem()`, `0xFFFF` when empty or strapped | Replaced by `2ee95b182`: the sender's real `weaponID` rides in `XrrHitWire` (`core/xrr_hit_wire.h`) | settled: source stale |
| E-DS3 | Source §4c: `arti_jamming` `reduce_damage` is a live literal-0 gate | Winning copy (G.A.M.M.A. Unjam Reload) has both `RegisterScriptCallback` lines commented out in `on_game_start`; the live-registering WPO copy is shadowed. Target does not name it | settled: dead; nothing to remove from target. `gamma/INVESTIGATION_RESULTS.md` WPO row describes the shadowed copy (package G) |
| E-DS4 | Target "Hits": with zeroed `weaponID`, `grok_actor_damage_balancer.actor_on_before_hit` returns because `level.object_by_id(shit.weapon_id)` is nil | `AC_ID = 0`: `object_by_id(0)` is the actor, not nil, so that return is not taken; what the old failure then was is not settleable by reading | **unsettled, historical**: reword to "does not resolve to a weapon"; ask the user only if the old mechanism matters |
| E-DS5 | Source §5: peer-side self-dispatch rejected | The peer now raises its own before-hit (`raise_before_hit`) and discards the `CScriptHit` | settled: do not carry the rejection over |
| E-DS6 | Source §4a row 5 / §4b rows 10–11: peace zone correct under the swap; opt-outs restore "no bonus" by re-registering | `xrr_patch_rostok_peace_zone` keeps crime per peer; `xrr_patch_skills` / `xrr_patch_pba` relay the peer's factor (`RelayedHitScale`), PBA at `process_artefacts` | settled: source stale; as-built in npc_mirror_sync.md |

## single_game_type_guard_audit

Ledger: [single_game_type_guard_audit_2026-10-12.md](single_game_type_guard_audit_2026-10-12.md). Target: `engine/networking.md` (new section "The game type stays single").

No doc-says / code-does contradictions: every behavioural claim holds at HEAD. Anchor drift only, corrected in the ledger: `xrr_grenade_send` is a file (functions `xrr_send_grenade_throw` / `xrr_send_player_grenade_throw`); `xrr_is_mirror_or_corpse` is now `xrr_is_remote_authored_or_corpse` in `CEntityAlive::Die`; census +2 upstream sites in `map_manager.cpp` (`8c1b95dd7`).

## deferred_state_timer_audit

Ledger: [deferred_state_timer_audit_2026-08-29.md](deferred_state_timer_audit_2026-08-29.md). Target: `engine/alife-objects-ids.md#deferred-and-id-keyed-queues` (changed from the scope's `networking.md`), stall figures to `engine/threads-timing.md#frame-time-during-a-join`.

| Id | Doc says | Code does | State |
|---|---|---|---|
| E-DT1 | A1 / memory: join snapshots funnel through `xrr_reconcile_set`; fix is `RECONCILE_ITEM_PROPS_DEADLINE_MS` 120 s at that call site | `xrr_reconcile_set` deleted in `fc4c07578`; constant survives as `HOLDER_ONLINE_PROPS_DEADLINE_MS`, used only by `xrr_defer_child_props` when `awaiting_online(holder)` (`sync/xrr_container_sync.cpp`) | settled: source + memory stale |
| E-DT2 | A1 exemplar: `JOIN_ITEM_PROPS_DEADLINE_MS` in `sync/xrr_world_items.cpp` | File gone; `player/xrr_pending_restore.cpp` passes a literal 120000 | settled: source stale |
| E-DT3 | A1 reasons: no teardown clear; a pending entry counts as present in later reconciles | Still no clear of `s_pending_props`, but `xrr_tick_pending_item_props` drops an entry whose CSE is gone; the reconcile no longer exists | settled: reason 3 moot, reason 1 partly |
| E-DT4 | A3 / memory: unconditional `cancel_pending_arm` added in `xrr_teardown_mirror` | It is in `MirrorRegistry::teardown_registered` (called from `xrr_teardown_mirror`) and `remove_client` | settled: anchor moved, same effect |
| E-DT5 | A4: 60 s wall-clock `PARENTED_SPAWN_TTL_MS` | `PendingParentedSpawn : XrrDeferred`, `PARENTED_WAIT_FRAMES` 3600 (`sync/xrr_item_facts_peer.cpp`) | settled: changed, closed by shape |
| E-DT6 | (b): torch-switch 6 s timer in `mirror/xrr_mirror_torch.cpp` | No such timer; NPC torch is the host's item | settled: source stale |
| E-DT7 | "Six sites are (a)" | Three more (a)-shaped wall-clock drops: `PARK_MS` (`xrr::creationrows::peer_tick`), `MIRROR_CLAIM_RETRY_MS` (`MirrorRegistry::drain_pending_mirror_spawns`), `PARK_ESCAPE_MS` (`xrr::squadrows::peer_tick`) | **unsettled**: resend paths not traced; carried into the proposed remainder as "to classify" |
| E-DT8 | Audit header / last line: A1–A3 "unbuilt, awaiting in-game test" | Memory: verified in-game the same night | settled: memory later; audit text never updated |

## lua-script-env sources

Ledger: [E_lua_script_env_sources.md](E_lua_script_env_sources.md). Target: `engine/lua-script-env.md`.

| Id | Doc says | Code does | State |
|---|---|---|---|
| E-LS1 | Modded-exes audit §1.1: `on_console_execute`, `on_localization_change`, `on_before_save_input`, `on_before_load_input`, `actor_on_weapon_zoom_in`, `actor_on_stash_remove` don't exist in vanilla; work only with the bundle | All six are in vanilla 1.5.3 `axr_main.script`'s intercept table and fired by vanilla scripts. The companion-only callbacks come from `callbacks_gameobject.script` / `dxml_core.script` (`AddScriptCallback`); xrRazom does use some (`on_loading_screen_dismissed`, `game_object_on_net_spawn/destroy`, `on_map_*`, `on_xml_read`) | settled: audit wrong |
| E-LS2 | Audit §1.1: vanilla `axr_main` drops unknown registrations "silently" | `callback_set` prints `callback %s doesn't exist!` + callstack, then returns | settled |
| E-LS3 | Audit §2.5: xrRazom overrides `ui_main_menu.script` wholesale; cites root `DXML.md` | No such override: `xrr_menu.script` installs methods on `ui_main_menu.main_menu`; four `modxml_xrr_*.script` use DXML; no root `DXML.md` | settled: audit stale |
| E-LS4 | Audit §3: xrRazom uses MCM instead of `options_builder`; lists `xr_combat_ignore` | `modxml_xrr_options.script` builds its page with `options_builder`; no companion `xr_combat_ignore.script` | settled: audit stale |
| E-LS5 | Target "Callbacks and registries": fixed-order dispatch labelled Vanilla | True of the companion `axr_main.make_callback` (`spairs` by priority); base 1.5.3 walks `pairs` | settled: add the attribution |
| E-LS6 | W1 §2 / memory `bug_host_static_objects_destroyed`: lazy logic init includes smart-terrain binders | Lazy (`not self.initialized and db.actor` in `:update`): restrictor, physic object, heli, car. NPC logic is set at `net_spawn` via `smart_terrain.setup_gulag_and_logic_on_spawn` | settled |
| E-LS7 | W1 §2 / memory: door guard is `xrr_patch_activatables.try_apply_door_state` | No such function; it is `try_apply_logic_section` (`xrr_patch_logic_section.script`), already in `world_sync_objects.md` | settled |
| E-LS8 | W1 §2 / memory: gen-2 heal only when no "reachable" whole-word `nil` | `logic_can_reach_nil` is a text scan of every value of every section; requires `[logic] active` too | settled: reword |
| E-LS9 | W1 §2: "up to ~6 s after the actor's first update" | Not derivable from code | **unsettled, observational**: drop the figure unless the user confirms it |
| E-LS10 | Package I hand-off: C++ resolves `useN_action_functor` by name at call time | True only while `lua_use_functor_cache` is off (default); with it on, `CScriptEngine::functor` caches the value until the next VM build | settled: fold as a caveat |
| E-LS11 | `memory_I_items.md`: `axr_main`'s `intercepts` "is file-local and never reset" across loads | `CScriptEngine::init` → `CScriptStorage::reinit` builds a new VM per world entry (target "The script VM and its lifetime"), except `-keep_lua` | **unsettled**: I's observation; ask the user / package I whether the note still says so |

## vanilla_substitution_audit

Ledger: [vanilla_substitution_audit_2026-09-05.md](vanilla_substitution_audit_2026-09-05.md). Targets: `engine/alife-objects-ids.md` (release), `engine/actor-avatar-npc.md`.

| Id | Doc says | Code does | State |
|---|---|---|---|
| E-VS1 | `engine/actor-avatar-npc.md` "on top of the C++ cut": the peer "sets `xr_combat_ignore.is_enemy` to return false" | `xrr_patch_client.script` `apply` sets it to `obj:alive() and enemy:alive() and obj:relation(enemy) >= game_object.enemy`; it does not chain to `xrr_patch_common`'s wrapper | settled: code right, fix the engine doc |
| E-VS2 | Audit addendum: peer `is_enemy = RETURN_FALSE` | Relation-only function, as E-VS1; the shadowing of the common wrapper still holds | settled: source stale (agrees with package P) |
| E-VS3 | Audit: `REWARD_CAPTURE.inc_faction_goodwill_to_actor` captures the primary delta, "unclear, needs a design call" | No goodwill entry in `REWARD_CAPTURE` (`xrr_patch_quest_story_effects.script`); the C++ goodwill setter hook shares the host's write | settled: source stale (agrees with package P) |
| E-VS4 | Audit: peer binders force `self.loaded = false`; `set_degtyarev…` aliased to `__companion_add`; fetch pay uses `calc_fetch_money`; `alife_create_item` ignores `t`; `host_help_medkit` gives nothing; task target falls back after a clear; `reward_item` pays 100 % | All gone: `3902848e2` removed the binder wraps; `SPECIAL_DIALOGS` pseudo-ids (`xrr_patch_companions.script`); `relay_call` + `take_fetch_pay_relay`; `alife_process_item(sec, id, t)`; `alife_create_item("medkit_script", npc)`; `if not synced then return nil end` (`wrap_task_functors`) | settled: source stale |
| E-VS5 | Audit M7: `can_peer_talk_eval` refuses a corpse-looting commander the host may talk to | The corpse/help-wounded refusal mirrors vanilla `process_npc_usability` (`use == "true"` branch only); any divergence would come from the per-player `use` re-derivation | **unsettled**: not decidable by reading; routed to `code_issues_to_revalidate.md` as low |

## §6 rows

Ledger: [E_section6_rows.md](E_section6_rows.md). Targets: `engine/alife-objects-ids.md`, `engine/vanilla-game-logic.md`, `engine/networking.md`.

| Id | Doc says | Code does | State |
|---|---|---|---|
| E-S1 | closeout_W1 F5 / `xrr_world_connect_spawn.md` ledger: `keep_saved_data_anyway()` is true only for `CSE_ALifeAnomalousZone` and `se_projector` / `se_stmgun` | It is a luabind virtual; vanilla `se_car`, `se_heli`, `se_item.se_physic`, `se_item.se_lamp`, `se_item.se_eatable`, `se_stalker.se_trader`, `se_zones.se_restrictor` (all registered in `class_registrator.script`) return true too | settled: code right; the W1 decision D4 ("same rule the host's own load applies") still holds, only the class list was wrong |
| E-S2 | closeout_I (f) / `item_fact_authority_triage`: `alife_release` → `alife():release(se, true)` destroys the server entity under a live client object; the line is vanilla noise | `CALifeSimulator__release` sends `GE_DESTROY` for an online entity; `Process_event_destroy`'s inline reject cannot log it. The line is a later reject for an id already destroyed; its sender is untraced. `mt/upstream/known_defects.md` X12 lists the same line as "not root-caused", with a double release | **unsettled**: fold only "vanilla code, reject for a destroyed id, sender untraced"; whether it is harmless noise or X12's double release needs a log trace |
| E-S3 | `alife-objects-ids.md` §Ids: the peer mints ids only for its own actor's items; §Release: only the avatar's local bolt is minted | Every peer `PerformIDgen(0xffff)` draws the lease: actor items, `CXrrPeerAvatar::mint_local_bolt`, `xrr_create_task_shadow`, `ensure_beacon` (`xrr_squad_beacon`) | settled: doc stale and self-contradicting |
| E-S4 | closeout_I (f): `FreeID(id, 0)` puts a block at the front of reuse | Stamp 0 ties with every never-freed block; `min_element` takes the lowest index among them; within a block the list is LIFO | settled: wording sharpened |
| E-S5 | `vanilla-game-logic.md`: sympathy rows are 0.0, so the cascade changes no faction goodwill | `sim_squad_scripted:set_squad_sympathy` gives members of squads with `sympathy` (=1 in several base squads) a non-zero value | settled: code right |
| E-S6 | `networking.md`: two gates refuse while a peer is in flight; held types listed as five | Three refusals (`xrr_level_handle_peer_request` too); six held types incl. `INFO_PORTION_DISABLE`; a peer without a character is skipped | settled: omissions |

## anomaly_modding_book_notes

Ledger: [anomaly_modding_book_notes.md](anomaly_modding_book_notes.md). Targets: `engine/lua-script-env.md` (+ routed rows for other engine docs); advice → [E_to_M_modding_book.md](E_to_M_modding_book.md).

| Id | Doc says | Code does | State |
|---|---|---|---|
| E-MB1 | Source §1.1: `xrRazom/gamedata/` never authored an unlocalizer | Five `unlocalizer_xrr_*.ltx` in `xrRazom/gamedata/configs/unlocalizers/` | settled: source stale |
| E-MB2 | Source §1.2: build scripts never reference `pdb` | `Copy-XrrBuiltExe` copies it for ProfiledDX11 only, by design; `New-XrrZip` skips `*.pdb` (`lib/xrr-common.ps1`) | settled: source stale |
| E-MB3 | Source §2: `dxml_core` `insertElementBefore` writes into the parent's array part, never serialized | `insertElementBefore` inserts into `parent.kids` | settled: fixed in the companion tree |
| E-MB4 | Source §2 cites `engine_lua_class_method_copy.md` | File absent; content in lua-script-env § luabind binding rules | settled: dead link |
| E-MB5 | Source §3: callback firing order unspecified | Companion `axr_main.callback_set` / `make_callback`: tier, `before`/`after`, registration index (base 1.5.3: `pairs`, E-LS5) | settled |
| E-MB6 | Source §3: `AddScriptCallback` must run from `on_game_start`; xrRazom mints no callbacks | `axr_main.callback_add` only has to precede registrations; xrRazom adds ten at file scope (`xrr_callbacks`, `xrr_net_server`, `xrr_patch_weather`, `xrr_wounded`) | settled |
| E-MB7 | Source §3: `~30` is a 70 % chance | `xr_logic.pick_section_from_condlist` fails on `N < math.random(100)` → 30 % | settled: source inverted |
| E-MB8 | Source §3: condlist params are strings only | `xr_logic.extract_conditions`: `tonumber(p) or p` | settled |
| E-MB9 | Source §3: task-lifecycle condlists run with actor = nil, npc = nil | `task_objects.script` / `task_manager.script` pass `(db.actor, db.actor)` | settled |
| E-MB10 | Source §3: `alun_utils.parse_condlist` parses a raw string | `_G.alun_utils` is a one-field stub (`utils_obj.script`); raw-string parser is `utils_data.parse_condlist` | settled for base Anomaly; a mod's own `alun_utils` not checked |
| E-MB11 | Source §3: `clear_log` wipes the on-disk log | `CCC_ClearLog`: `CConsole::ClearLog` + `xrLogger::FlushLog` (writes to disk) | settled: opposite |
| E-MB12 | Source §3: switches are only `-_g`/`-dbg`/`-dbgdev`; no log/appdata override | `ECoreParams` (`xrParams.h`) ~100 entries; `-overlaypath` re-roots `$logs$`/`$app_data_root$` (`LocatorAPI.cpp`); `-fsltx` (`x_ray.cpp`); `-ldbg` | settled for code; **user decision** whether testing practice should use it |
| E-MB13 | Source §3: HELLO fingerprint covers ltx only, not spawn binaries | `xrr_local_spawn_fingerprint` (all.spawn header CRC) is in HELLO (`xrr_net_handshake.cpp`); AI-map not covered | settled: gap closed for spawn |
| E-MB14 | Source §4: `xrr_mirror_prop.cpp` / `xrr_mirror_detector.cpp` | `player/xrr_avatar_prop.cpp` (`xrr_attach_prop`) / `player/xrr_avatar_detector.cpp` | settled: anchor moved |
| E-MB15 | Source §3: weapon ltx `movement_layer_0..5` | Global `[hud_movement_layers]` in `defines.ltx`, read in `player_hud.cpp` | settled |
| E-MB16 | Source §3: `CActor` and `CAI_Stalker` siblings under `DLL_Pure` | Closest common base `CEntityAlive` (`Actor.h`, `CustomMonster.h`) | settled: imprecise |
| E-MB17 | Source §3: five DLTX directives | Six: `!key` key delete too (`CInifile::LTXLoad`, `bIsDelete`) | settled |
| E-MB18 | Target lua-script-env § Callbacks: `dynamic_callbacks.lua` loads before `_g.script` | Loaded only under `lua_debug 1` (`CScriptStorage::reinit`) | settled: target imprecise, fix in fold |
