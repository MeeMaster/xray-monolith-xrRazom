# Close-out: package E (engine reference docs)

Status: phases 1–4 done; review findings: see (i). Shared edits below are proposals for the governing
session. Open user questions: (j).

## (a) Files changed and deleted

Changed (one writer per file):
- `docs/engine/actor-avatar-npc.md` (1008 → 1140). Class tests: the CSE shares the avatar's clsid (one
  `object_factory_register.cpp` row), read avatar state through the client object, where an avatar meets an
  `IsStalker` gate, more gates that rightly keep excluding it, the patched gates as a list (kill-tracker
  `safename` †), known gaps (rank name from the monster table, `xr_camper` / `mob_camp`, `factionID_hud_mcm`).
  The identity swap: why all three globals, nesting, no second `pcall`, the per-hit by-name dispatcher
  lookup, install timing, why two dispatchers, blanket swap with declines, the literal `id() == 0` limit,
  known gaps (post-hit dispatch unswapped, stored-id pattern). Hits: id 0 resolves to the actor (E-DS4).
  Mirror NPCs: the peer's `is_enemy` is relation-only and overwrites the avatar wrapper (E-VS1). Meet: the
  `eva_evaluate` / Phantom Pacifist gap.
- `docs/engine/alife-objects-ids.md` (637 → 793). Ids: the 255-id tail block, reuse order from free stamps,
  the two generator asserts, `HOST_ID_RESERVE`; every fresh peer mint draws the lease (was "only its own
  actor's items"). Release: the `! ERROR on rejecting` paragraph (sender untraced), vanilla
  `_ALIFE_UNREGISTER` → `server_entity_on_unregister` + the `_G.alife_release` gap; the self-contradicting
  "only the avatar's local bolt" line gone. Online/offline: zones never switch offline,
  `keep_saved_data_anyway()` with the full class list. Saving: job state, statics' pstor, `se_actor` STATE
  callbacks carry no bytes. Items: the `m_cur_scope` STATE byte. Deferred queues: the frame-deadline rule,
  mirror setup and weapon change without deadlines, deferred item props († on the join-stall clause),
  pointer to the remainder doc. Pointers to `networking.md#the-game-type-stays-single` and
  `world_sync_creatures.md` (records, squad engine facts).
- `docs/engine/lua-script-env.md` (559 → 694). New "The companion gamedata" section. VM: what `lua_debug 1`
  loads, `-ldbg`. `-_g` header; unlocalizer root-only. luabind: the task-title chain named, plus the
  `snprintf` format-string half. Callbacks: `dynamic_callbacks.lua` only under `lua_debug 1` (was wrong),
  fixed order credited to the companion `axr_main` (base walks `pairs`), `AddScriptCallback` and xrRazom's
  ten names, time-event detail, ltx `useN_action_functor` by name vs value-held registrations (†) and the
  `lua_use_functor_cache` caveat (†). Monkey-patching: a wrapper that skips its original drops earlier
  wraps. Vanilla traps: the `xr_logic` "nil" save poison and its heal (four lazy binders, "a few seconds",
  text-scan heal, also solo).
- `docs/engine/networking.md` (402 → 507). New "The game type stays single" section (rule, classes of
  guarded sites, the reimplemented-MP-branch table, SP plumbing xrRazom relies on, the `&&` co-guards, two
  known gaps). Actor-state hold names its six held types incl. `INFO_PORTION_DISABLE`; `PEER_LIVE`: a peer
  without a character never blocks, three refusing gates incl. `xrr_level_handle_peer_request`; one pointer
  to the deferred-queue rule.
- `docs/engine/vanilla-game-logic.md` (256 → 278). New "Condlists" section (grammar as compiled, `~N` = N %,
  `tonumber` params, task condlists get `(db.actor, db.actor)`); the sympathy correction in "Goodwill limits
  and dead fields".
- `docs/engine/render-physics-anim.md` (282 → 294). `game.stop_hud_motion` / `.anm` stops, the global HUD
  movement layers, `custom_ui_func` first-person only, avatar props via `SetParentBone`.
- `docs/engine/ui-dxml-fonts.md` (435 → 476). New "ltx and DLTX loading" section; string tables, map spot on
  a server-only id, `_GUIs`, settings are console vars because base has no MCM, the sim-task discriminator.
- `docs/engine/threads-timing.md` (473 → 479). The 30 s / 11 s join stall frames and why short wall-clock
  deadlines fail.
- `docs/guides/player_sync.md`: the two isstalker links → `../engine/actor-avatar-npc.md#class-tests`.
  Both sentences around the links were reworded, since they described the deleted audit: "The full site
  audit is" → "The class tests, site by site, are in"; "The site audit backs the per-site swap" → "Many
  vanilla gates must keep excluding the avatar, so the swap is per site".
- `docs/audits/deferred_state_timer_audit_2026-08-29.md`: rewritten in place as the TRIM remainder, a short
  proposed doc "Wall-clock deadlines that still drop wire state" (materialize, grenade phase 2, PDA role,
  and three parks to classify).

Deleted (plain `rm`): `docs/designs/avatar/xrr_draftsman_identity_swap.md` (the folder is now empty),
`docs/audits/{xrr_isstalker_avatar_sweep, anomaly_modding_book_notes, modded_exes_gamedata_audit,
single_game_type_guard_audit_2026-10-12, vanilla_substitution_audit_2026-09-05}.md`.

Verdicts after the check: identity swap and isstalker sweep ABSORBED (diffs folded); modding book MOVE
(most engine facts were already there; advice handed to M in `E_to_M_modding_book.md`); modded-exes MOVE
(small: its headline claim was wrong, E-LS1); game type MOVE → `networking.md`; substitution audit HISTORY
(10 standing, 8 gone, 1 unsettled); deferred audit TRIM, with the fold target changed from `networking.md`
to `alife-objects-ids.md` (which already owned `XrrDeferred`).

Created (ledger): `E_to_M_modding_book.md`, `anomaly_modding_book_notes.md`, `xrr_draftsman_identity_swap.md`,
`xrr_isstalker_avatar_sweep.md`, `E_lua_script_env_sources.md`, `single_game_type_guard_audit_2026-10-12.md`,
`vanilla_substitution_audit_2026-09-05.md`, `deferred_state_timer_audit_2026-08-29.md`, `E_section6_rows.md`,
`contradictions_E.md`, `E_user_answers.md`, `E_write_*.md` (5), `review_E_a.md`, `review_E_b.md`, this file.

## (b) README edits

Remove (sources deleted):
- `## designs/avatar/` section entirely (≈54–58): its only row was `xrr_draftsman_identity_swap.md`.
- `audits/` rows: `anomaly_modding_book_notes.md` (≈87), `modded_exes_gamedata_audit.md` (≈91),
  `single_game_type_guard_audit_2026-10-12.md` (≈92), `vanilla_substitution_audit_2026-09-05.md` (≈95),
  `xrr_isstalker_avatar_sweep.md` (≈96).

Change the deferred audit's two rows (Open work ≈27, audits ≈88) to one Open-work row (and drop the audits
one; if the governing session moves the file under `designs/`, change the path):

`| [audits/deferred_state_timer_audit_2026-08-29.md](audits/deferred_state_timer_audit_2026-08-29.md) | proposed | Wall-clock deadlines that still drop one-shot wire state in deferred queues (avatar materialize, grenade phase 2, PDA role, three parks to classify); the rule and the fixed queues: [engine/alife-objects-ids.md](engine/alife-objects-ids.md#deferred-and-id-keyed-queues) |`

Engine rows (≈124–132), new text for the changed ones:

`| [actor-avatar-npc.md](engine/actor-avatar-npc.md) | reference | The actor's movement, condition and health writes, the peer avatar and how vanilla code and Lua see it (class tests, the before-hit identity swap), hits and before-hit callbacks, what a mirror NPC still runs, monster abilities on mirrors, NPC refresh and interpolation |`

`| [alife-objects-ids.md](engine/alife-objects-ids.md) | reference | Ids (generator reuse order, the lease), create/spawn/register, ownership events, release, online/offline, teardown, saving, items and deferred / id-keyed queues (the frame-deadline rule) — vanilla engine and xrRazom |`

`| [lua-script-env.md](engine/lua-script-env.md) | reference | The companion gamedata, the Lua VM's lifetime, modules and globals, load-time rewrites, luabind binding rules, callbacks and functors, monkey-patch capture timing, lifecycle points seen from Lua, vanilla script state traps (the xr_logic "nil" save poison), formatting and ini traps |`

`| [networking.md](engine/networking.md) | reference | Network threads, the inbound queue and dispatch pumps, sending and reach, keeping the world clock in step, the host's NPC stream rates, why the game type stays single, wire and container traps |`

`| [ui-dxml-fonts.md](engine/ui-dxml-fonts.md) | reference | Script-window callbacks and keyboard capture, the Lua inventory and trade windows, dxml dispatch and XML file names, ltx and DLTX loading, the options store and console variables, the main-menu patch, map spots, the GAMMA taskboard speaker, fonts and HUD text |`

`| [vanilla-game-logic.md](engine/vanilla-game-logic.md) | reference | Info portions and their two-way replication, the encyclopedia unlock funnel, condlists, the attitude formula, goodwill reward side effects, the reset_all_relations bug, level-transition seams, time events, the input lock, level sizes |`

## (c) Inbound links to deleted sources (outside files E may edit)

| File | Link to | Replace with |
|---|---|---|
| `docs/README.md` | the rows in (b) | as in (b) |
| `docs/gamma/mods/zcp.md` | `designs/avatar/xrr_draftsman_identity_swap.md` | **already done by package G**: `../../engine/actor-avatar-npc.md#the-identity-swap` |
| `docs/plans/docs_cleanup_scope.md` §2/§6 | names only (no links) | nothing; mark E done in the §3 table |

`git grep` for the seven basenames outside `docs/plans/docs_cleanup/` and `.claude/worktrees/` returns only
README, the scope doc and `alife-objects-ids.md`'s pointer to the kept remainder. No `.claude/commands`,
tool or test file names them.

## (d) Memory edits

**`project-deferred-timer-fix-round.md`** — description:
`"Deferred-state timer fixes (a596dcc23, verified 2026-08-29); mechanism in engine/alife-objects-ids.md; open queues in the proposed deadline doc"`. Body:

> **Where it lives:** the rule and the fixed queues are in `docs/engine/alife-objects-ids.md` "Deferred and
> id-keyed queues"; the still-open wall-clock deadlines are the proposed doc
> `docs/audits/deferred_state_timer_audit_2026-08-29.md` (or its new path).
>
> **Only here:** the 2026-08-29 in-game run (GAMMA host + peer, two joins incl. a Bar transition) saw zero
> `pending item props EXPIRED`, load-hold released on both joins, 8 PDA "gave up on role" (the role-spot
> deadline firing for real) and 35 deterministic "pending item props DROPPED". The A1 path that run verified
> (`xrr_reconcile_set`) was deleted in fc4c07578; today's `xrr_defer_child_props` path has not been checked
> against a join stall (user, 2026-10-30: keep the †).

MEMORY.md line: `- [Deferred timer fix round](project-deferred-timer-fix-round.md) — A1–A3 fixed a596dcc23, verified; mechanism in engine/alife-objects-ids.md; open deadlines: the proposed doc audits/deferred_state_timer_audit_2026-08-29.md.`

**`bug_host_static_objects_destroyed.md`** — the trap is now folded; cut to a pointer. Description:
`"Pointer: xr_logic nil save poison → engine/lua-script-env.md; open: pickup direct path release"`. Body:

> The vanilla `xr_logic` "nil" save poison and its heal (`xrr_patch_logic_heal.script`) are in
> `docs/engine/lua-script-env.md` ("Vanilla script state traps"); the door / restrictor section guard on
> replication is in `docs/guides/world_sync_objects.md` ("Section replication").
>
> **Open:** the pickup direct path may release whatever id a peer names — not re-audited since the
> shared-id rework; check before acting. (The despawn request is a row in `code_issues_to_revalidate.md`.)

`memory-index-project-history.md` line: `- [Host "loses" static objects](bug_host_static_objects_destroyed.md) — pointer: the xr_logic "nil" save poison is in engine/lua-script-env.md; open: the pickup direct path release, unverified.`

(The old body's door-guard name `xrr_patch_activatables.try_apply_door_state` does not exist; the guard is
`try_apply_logic_section`, `xrr_patch_logic_section.script`. `memory_W1_connect_spawn.md` §2 repeats the
stale name — ledger only, no edit.)

**`memory_I_items.md` (ledger, package I's)**: says `axr_main`'s `intercepts` "is file-local and never
reset" across loads; `CScriptEngine::init` builds a new VM per world entry (except `-keep_lua`). Unsettled
(E-LS11): if a memory note carries this claim, check it before relying on it.

## (e) Suspected code defects (rows for `code_issues_to_revalidate.md`)

| Issue | Where | Status | Found by |
|---|---|---|---|
| `_G.alife_release` never raises `server_entity_on_unregister` for the `_ALIFE_UNREGISTER` classes (outfits, detectors, torches, PDAs, eatables, …), as vanilla `alife_release` does; its consumers (`axr_main` `se_object` tables, `xrr_item_mdata.server_entity_on_unregister`, the `fighting_players` clear) never prune for them. Single-player too | `xrr_core.script` `_G.alife_release`; vanilla `_g.script` `alife_release` | confirmed in code; high (changes solo behaviour) | E |
| "Use matches" from the inventory never uses up the match (host and solo); a peer's `SendInteract` carries the match's id, so the host's `get_campfire()` is nil and nothing lights | `xrr_patch_activatables.script` `apply` (`campfire_go_on`, `actor_on_item_use`); `xrr_net_client.script` `OnPlayerInteracted` | confirmed in code; registration order inferred from axr_main's file order | E |
| The peer's `se_smart_terrain:update` replacement never raises `actor_on_interaction("smarts")`: visited smarts stay empty, `game_fast_travel` removes the peer's fast-travel spots | `xrr_patch_client.script` `apply` | confirmed in code, not seen in-game | E |
| Every peer sleep and the host's forced nap skip GAMMA's `get_immersive_sleep_hours` (rest rate, early wakeup) | `xrr_patch_weather.script` `local_nap_dream` | confirmed in code; GAMMA only | E |
| Reward captures ignore the original's target and branch: `give_item` / `give_items` (NPC-targeted in vanilla) land on the peer's actor; `give_letter` relays even when vanilla returned early | `xrr_patch_quest_story_effects.script` `REWARD_CAPTURE` | confirmed in code shape; examples not re-run | E |
| `eva_evaluate` never calls the captured original while the host has peers, dropping GAMMA Perk-Based Artefacts' Phantom Pacifist wrap | `xrr_patch_meet.script` `eva_evaluate` | confirmed in code; also a known gap in `engine/actor-avatar-npc.md` | E |
| The avatar's rank name in the PDA rankings comes from the monster table: `ranks.get_obj_rank_name` is called without `XrrAvatarAwareCall` | `xrr_patch_pda.script` `coc_rankings_set_description` and the pack path | confirmed in code; known gap in Class tests | E |
| `can_peer_talk_eval` vs the host's talkability for a corpse-looting squad commander (per-player `use` re-derivation vs the host's cached `meet_manager.use`) | `xrr_patch_meet.script` `can_peer_talk_eval` | unsettled by reading; low | E |
| Pulse-light constants copied from base `bind_anomaly_field` differ from GAMMA's copy (80 / 0.015 / 0.005) | `xrr_patch_anomalies.script` `pa_ensure_assets`, `pa_hit`, `pa_light_dim` | confirmed; cosmetic | E |
| The task title is passed to `snprintf` as the format string (Discord presence on by default), and `xr_ToUTF8` has no null check; fix both together | `GametaskManager.cpp` `CGameTaskManager::RPC_UpdateTaskName`; `x_ray.cpp` `xr_ToUTF8` | confirmed in code; no live `%` title found; vanilla (modded exes) | E |
| Milspec's kill log credits a peer kill with the peer's name but community "The Zone" and killer type 0: `xrr_patch_kill_tracker` wraps only `safename`, so `new_kill`'s `IsStalker(killer)` branch fails for an avatar | `xrr_patch_kill_tracker.script`; GAMMA `ish_kill_tracker.script` `new_kill` | read in code, not run; cosmetic | E |
| `XrrPlayers():IsPlayerDummy(id)` read false once for a live avatar id | `XrrPlayers():IsPlayerDummy` | one log line, never reproduced; low | E |
| A peer mirror may roll its own specific character: the mirror spawn copies the visual and name but not `m_SpecificCharacter` (voice / icon / dialogs could differ) | `mirror/xrr_mirror_spawn.cpp`; `CSE_ALifeTraderAbstract::specific_character` | read in code, not run; medium-low; relates to the mirror-spawn CSE blob design | E |
| `-ldbg` without `lua_debug 1` calls `debugger_attach`, which only `global.lua` defines (loaded only under `lua_debug`) | `DebuggerAttach` (script engine); `global.lua` | read, untested; low; modded-exes code (never report upstream) | E |
| Time-event closures that capture userdata were never swept | time-event call sites across `xrRazom/gamedata/scripts/` | not swept; low | E |

## (f) Stale claims and gaps in docs other packages own

| Doc | Claim / gap | What the code does | Owner |
|---|---|---|---|
| `guides/peer_world_actions.md` (INTERACT / campfire) | no known gap | the match-use defect in (e) row 2 | governing session (A done) |
| `guides/world_sync_creatures.md` "Lua, peer-only" | names `register_npc`, not `se_smart_terrain:update` | the peer's `update` replacement skips `actor_on_interaction("smarts")`, `smart_terrain_on_update`, the campfire sweep (`xrr_patch_client.script` `apply`) | governing session (W2 done) |
| `guides/world_sync_creatures.md` known gaps | — | `PhantomManager` / `PsyAntenna` unverified on a peer | governing session |
| `guides/world_sync_creatures.md` "The engine facts squads rest on" | vanilla facts in a guide | by the docs rule they belong in `engine/alife-objects-ids.md`; linked from there now, move at the structure step | structure step |
| `guides/quest_task_sync.md` reward relay | describes the mechanism, not the NPC-target / `give_letter` branch gap | (e) row 5 | governing session (Q done) |
| `gamma/mods/immersive_sleep.md` | — | (e) row 4 | G |
| `guides/npc_mirror_sync.md` known gaps | — | `momo_multihit_fix` hit-id dedupe vs relayed hits may collide (low, unconfirmed); PBA `on_enemy_eval` moh-invisibility protects only `enemy:id() == AC_ID` (peer side host-only) | N / G |
| `gamma/INVESTIGATION_RESULTS.md` WPO `arti_jamming` row | live | the winning copy (Unjam Reload) has both `RegisterScriptCallback` lines commented out; `reduce_damage` is dead | G |
| `gamma/` triage method | — | modding-book §5 triage steps (grep `mod_*_*.ltx`; grep `_functor =` / condlist fields) not in HOOK_SURFACE / INVESTIGATION_GUIDE | G |
| `mt/upstream/known_defects.md` X12 | "not root-caused" | `engine/alife-objects-ids.md` now states `! ERROR on rejecting: entity not found` is a reject for an already-destroyed id, sender untraced; whether it is X12's double release needs a log trace (E-S2) | T |
| `guides/player_sync.md` "Movement and interpolation" (`M_CL_UPDATE` / `OnClient()`) | — | optional pointer to `../engine/networking.md#the-game-type-stays-single` | governing session |
| CLAUDE.md "Logs" | "separate installs per peer" implied as the only route | `-overlaypath <dir>` re-roots `$logs$` and `$app_data_root$` after FS init (`CLocatorAPI`, `src/xrCore/LocatorAPI.cpp`); `-fsltx <file>` picks the fsgame ltx (`x_ray.cpp`). Never tried in co-op: at most a one-line note, no recommendation | user |

## (g) Code comments fixed

None. No ledger found a wrong code comment.

## (h) The user's answers about in-game status

Asked in one batch (`E_user_answers.md`): the before-hit identity swap is tested (no †); of the class-test
gates, peer-kill relations without double count, stealth parity and solo-unchanged are tested, the
kill-tracker name is not (†); today's A1 path under a join stall keeps its †; the "~6 s" figure is dropped.

## (i) Review (phase 4)

Two independent Opus reviewers read the code against the diff (`review_E_a.md`: actor-avatar-npc,
lua-script-env, networking; `review_E_b.md`: alife-objects-ids, the four small docs, the remainder doc,
player_sync). 5 errors, 8 nits, no losses; **all applied**:
- R-E1: the `xr_motivator` gate is in `death_callback` (`s_kill_count`, never incremented), not hit-side.
- R-E2: xrRazom's C++ does use the cached `CScriptEngine::functor` path (`raise_before_hit`, …); the
  conclusion about `apply()` wraps stands, the stated reason was wrong.
- F1/F2: the `FreeID(id, 0)` re-reserve is in `CALifeSimulator__spawn_item2` / `spawn_ammo` /
  `reprocess_spawn`, and it is a named re-reserve (`PerformIDgen(E->ID)`), not reliance on LIFO order.
- F3: the sim-task test is the giver NPC's section (substring `sim_` / `simulation_`, or the overrides
  table), not a task-section prefix (`xrr_patch_quests.script`, `OnQuestListRequest` path).
- Nits: functor-cache caveat linked from Hits (R-E3); `ProcessEventQueueState` commented out (R-E4);
  `is_enemy` wraps also need `XrrPeerCount > 0` (R-E5); every `se_*.script` raises
  `server_entity_on_unregister` (F4); fuller `clear_client_data` caller list (F5); the 30.4 s frame precedes
  `JOIN_PRE_COMPLETE` (F6); all task condlists get `(db.actor, db.actor)` (F7); 3600 frames ≈ 25 s at
  144 fps (F8).
Everything else (anchors, links, † per `E_user_answers.md`, no chronology, kept known gaps) verified.
R-E1, F1 and F3 came from ledger wording, as in the pilot. After the review: the `ui-dxml-fonts.md`
Contents bullet was brought in line with F3, and modding-book O3 (`save_obj` / `load_obj` keep the active
section) was added as one sentence to the save-poison paragraph, which had only implied it.

## (j) Open questions

1. **The logic heal's in-game status** (`xrr_patch_logic_heal.script`): no record says it was run; the doc
   carries no †. Add one?
2. **Move the deferred remainder under `designs/`?** It sits in `audits/` (rewritten in place as asked);
   `audits/` is meant to end empty. Proposed: `designs/ids/xrr_deferred_queue_deadlines.md`, plus the
   `alife-objects-ids.md` pointer and the memory note.
3. **E-DS4**: what the old zeroed-`weaponID` failure actually was can't be settled by reading; the doc no
   longer states a mechanism. Only matters if someone wants the history.
