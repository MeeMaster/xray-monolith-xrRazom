# Docs cleanup: scope of work (audits + designs)

Scope for the first step of the second-brain work: empty `docs/audits/` and reduce `docs/designs/`
to designs that are not built yet. Everything built moves into the subject docs that describe the
tree as it is now (`guides/`, `engine/`, `gamma/`, `mt/`). New structure comes after this step, so
the cleanup uses the folders we already have and adds only two new guides.

This doc is the input for an orchestrated run. It lists every source file with a **proposed**
verdict and target doc. Each verdict is checked against the tree before anything moves (§3, phase
1). The verdicts below come from `README.md` rows (checked 2026-09-29), inbound links and
commit history. Nobody has re-read the source docs yet.

## 1. Rules

**Outcome.**
- `audits/` is empty and removed.
- `designs/` holds only `proposed` docs, plus the unbuilt remainder of `in-progress` ones.
- Every built mechanism is in exactly one subject doc, with the code it describes named.

**Verdicts.**

| Verdict | Meaning | Action |
|---|---|---|
| `FOLD → X` | Built. Its mechanism is missing from X, or X only covers part of it | Verify against the tree, write the as-built mechanism into X, delete the source |
| `ABSORBED → X` | Built, and X already describes it | Diff the source against X, add anything verified that X lacks, delete the source |
| `TRIM → X` | Partly built | Fold the built part into X. The unbuilt part stays in `designs/` as a short proposed doc (only the open design, no history) |
| `SUPERSEDED → X` | Replaced by a newer mechanism | Copy the *why-not* into X's decisions section if X doesn't have it, then delete |
| `STAY` | Not built | Leave it in `designs/`. Fix its status only if the check shows part of it is built |
| `HISTORY` | A triage, review, census or raw data that has served its purpose | Move any finding that is still open into X's known gaps or a memory open item, then delete |
| `MOVE → X` | Living reference that sits in the wrong folder | Merge it into X, delete the source |

**Check before folding.** Each source doc is checked against the tree first. Grep the message
slot, function, patch file or cvar it names. A source can turn out to be in a different state than
its verdict says:

- **Built differently, or replaced since.** It becomes `SUPERSEDED`.
- **Some of it is still open.** It becomes `TRIM`.
- **It contradicts the code.** For example, an audit finding the code has since fixed, or a design
  claim the tree does the opposite of. Log it in the ledger (§4) and write only what the code
  does. If it is unclear whether the doc or the code is wrong, ask the user. A design describing
  something the code doesn't do can mean a regression.

**What a target doc gets.** The mechanism as built, with a code anchor for each fact (the
`docs/engine/` rule). It also gets a short **Decisions** section with the constraint or rejected
alternative that still matters. Several guides already have "standing decisions"; the others get
one. The step-by-step history goes. A `†` (built but not tested in-game) carries over as a `†` on
the guide section.

**Code findings.** A wrong code comment is fixed right away and committed with the package's docs.
A suspected code defect is not fixed in this pass. It goes into
[code_issues_to_revalidate.md](code_issues_to_revalidate.md) with its location and how sure the
check is, to be revalidated and fixed later.

**Delete, don't archive.** Git keeps the old text. `archive/` is only for a doc that another doc
still cites by name, which after the close-out (phase 3) should be none. Should `archive/` itself
(4 docs + `perf-legacy/`) go the same way? See the open questions.

## 2. Inventory

`refs` are inbound links from outside `designs/` and `audits/` (guides, engine, gamma, mt, tooling).
`mem` is the number of memory notes citing the doc. Both have to be repointed before the delete.

### designs/architecture/

| Doc | Lines | README status | Proposed verdict | Target |
|---|---|---|---|---|
| xrr_architecture_direction.md | 484 | in-progress | TRIM | finished steps → `guides/code_architecture.md` (new); ADR stays with the open steps (mem 3, refs 4) |
| xrr_config_manifest_exact.md | 205 | implemented | FOLD | `guides/session_lifecycle.md` (HELLO checks) |
| xrr_container_sync_split.md | 231 | implemented | FOLD | `guides/code_architecture.md` |
| xrr_gns_lane_separation.md | 116 | proposed | STAY | — |
| xrr_manager_cleanup_plan.md | 683 | implemented | FOLD | `guides/code_architecture.md` |
| xrr_manager_separation_plan.md ⚠ | 605 | implemented | FOLD | `guides/code_architecture.md` |
| xrr_remote_authored_predicates.md | 531 | in-progress | TRIM | stages 1–3 → `world_sync_creatures.md` (MirrorRegistry) + `engine/actor-avatar-npc.md`; §7 stays (mem 1) |
| xrr_script_event_channel.md | 265 | implemented | FOLD | `guides/modding_guide.md` + `guides/lua_api.md` |
| xrr_script_fingerprint.md | 191 | proposed | STAY | — (mem 1) |
| xrr_step1_lifecycle_contract.md | 277 | proposed | STAY | — (mem 1) |
| xrr_step2_netmanager_decoupling.md | 504 | implemented | FOLD | `guides/code_architecture.md` |
| xrr_world_connect_spawn.md | 235 | implemented | ABSORBED | `world_sync_overview.md` |
| xrr_world_connect_spawn_plan.md | 4349 | implemented | HISTORY | deferred items (per-entry item-state park, G1) → `world_sync_objects.md` known gaps (mem 1) |

### designs/avatar/

| Doc | Lines | README status | Proposed verdict | Target |
|---|---|---|---|---|
| xrr_actor_avatar_pivot.md | 1089 | implemented | ABSORBED | `player_sync.md` + `engine/actor-avatar-npc.md` |
| xrr_draftsman_identity_swap.md ⚠ | 396 | implemented | ABSORBED | `engine/actor-avatar-npc.md` (identity swap) |
| xrr_literal_zero_player_test.md | 539 | implemented | FOLD | `player_sync.md` (guard idioms) |
| xrr_peer_vitals_via_cse.md | 321 | implemented | FOLD | `player_sync.md` |

### designs/features/

| Doc | Lines | README status | Proposed verdict | Target |
|---|---|---|---|---|
| party_hud_player_distinction_options.md | 85 | proposed | STAY | — |
| xrr_coop_companions.md | 224 | implemented | FOLD | `npc_mirror_sync.md` (mem 1) |
| xrr_coop_map_marks.md | 452 | implemented | FOLD | `coop_ui.md` |
| xrr_money_transfer.md | 91 | implemented † | FOLD | `item_sync.md` (intents) |
| xrr_mounted_gun_sync.md | 190 | implemented † | FOLD | `guides/vehicle_sync.md` (new) (mem 1) |
| xrr_news_broadcast_policy.md | 202 | implemented | FOLD | `quest_task_sync.md` (news) (refs 3) |
| xrr_paw_shared_pins.md | 286 | superseded | SUPERSEDED | `coop_ui.md` decisions |
| xrr_pda_taskboard_coop.md | 368 | implemented | FOLD | `gamma/mods/pda_taskboard.md` (new mod note) |
| xrr_peer_faction_goodwill.md | 412 | implemented | FOLD | `player_sync.md` (faction, goodwill) |
| xrr_peer_task_setup_state.md | 86 | implemented † | FOLD | `quest_task_sync.md` (mem 1) |
| xrr_player_rename.md ⚠ | 221 | implemented † | FOLD | `session_lifecycle.md` |
| xrr_proximity_voice_chat.md | 521 | proposed | STAY | — |
| xrr_quest_reward_relay.md | 84 | in-progress † | TRIM | `quest_task_sync.md` (rewards); open test gates stay in memory (mem 2) |
| xrr_rescue_animation.md | 317 | superseded | SUPERSEDED | `player_sync.md` (wounded and rescue) |
| xrr_rescue_first_person.md | 400 | implemented | FOLD | `player_sync.md` + `engine/render-physics-anim.md` (clip facts) (mem 1) |
| xrr_rescue_options.md | 195 | implemented | FOLD | `player_sync.md` |
| xrr_squad_registry_sync.md ⚠ | 227 | implemented | SUPERSEDED? | check against squad rows → `world_sync_creatures.md` |
| xrr_task_replication_guards.md ⚠ | 558 | implemented † | FOLD | `quest_task_sync.md` |
| xrr_thrown_bolt_pickup.md | 580 | implemented † | FOLD | `item_sync.md` |
| xrr_vehicle_passengers.md | 203 | implemented † | FOLD | `guides/vehicle_sync.md` (new) (mem 1) |
| xrr_vehicle_sync.md | 637 | implemented † | FOLD | `guides/vehicle_sync.md` (new) (mem 1) |
| xrr_wounded_rescue.md | 388 | implemented | FOLD | `player_sync.md` (wounded and rescue) |

### designs/ids/

| Doc | Lines | README status | Proposed verdict | Target |
|---|---|---|---|---|
| xrr_lease_survives_host_reload.md | 263 | implemented † | FOLD | `item_sync.md` (the peer's lease) |
| xrr_mirror_register_before_online.md | 517 | implemented † | FOLD | `world_sync_creatures.md`; design gates and edge cases stay as a memory open item (mem 1) |
| xrr_mirror_spawn_cse_blob.md | 268 | proposed | STAY | — |
| xrr_shared_id_space.md | 985 | implemented | ABSORBED | `world_sync_objects.md` (the id claim) + `engine/alife-objects-ids.md` |
| xrr_stable_peer_item_ids.md | 641 | implemented | FOLD | `item_sync.md` (mem 1) |
| xrr_static_id_table.md | 442 | superseded | SUPERSEDED | `world_sync_objects.md` decisions; the `spawn_supplies` guards that remain → body (mem 1) |
| xrr_track_b_possession.md ⚠ | 2042 | implemented | HISTORY | what's still true → `item_sync.md` (one host id) |
| xrr_wave5_creature_adoption.md ⚠ | 1775 | implemented | HISTORY | what's still true → `world_sync_creatures.md` |

### designs/peer-authority/

| Doc | Lines | README status | Proposed verdict | Target |
|---|---|---|---|---|
| xrr_anim_prop_items.md | 365 | implemented | FOLD | `item_sync.md` |
| xrr_container_item_mutate_forward.md | 358 | implemented † | FOLD | `item_sync.md` (container writes) |
| xrr_corpse_open_signal.md ⚠ | 403 | implemented | FOLD | `item_sync.md` (corpse loot) |
| xrr_item_mdata.md | 594 | implemented † | FOLD | `item_sync.md` (Lua item data) (refs 3) |
| xrr_live_npc_item_facts.md | 334 | implemented | FOLD | `world_sync_objects.md` (item facts) |
| xrr_modular_scope_index.md | 327 | implemented † | FOLD | `item_sync.md` |
| xrr_parts_ownership.md | 222 | implemented † | FOLD | `item_sync.md` (parts) |
| xrr_peer_container_content_authority.md | 546 | implemented | FOLD | `world_sync_objects.md` (boxes) |
| xrr_peer_hit_callback_seam.md | 619 | implemented | FOLD | `npc_mirror_sync.md` (mem 1) |
| xrr_peer_hit_scale.md | 388 | implemented † | FOLD | `npc_mirror_sync.md` (mem 1) |
| xrr_peer_item_fact_authority.md | 356 | implemented | FOLD | `world_sync_objects.md` (item facts) (mem 1) |
| xrr_peer_item_take_seam.md | 356 | implemented † | FOLD | `item_sync.md` (take seam) |
| xrr_peer_mdata_sweep.md | 527 | implemented | FOLD | `session_lifecycle.md` (pstor ownership) |
| xrr_peer_monster_use_seam.md ⚠ | 203 | implemented | FOLD | `peer_world_actions.md` |
| xrr_peer_nearby_stash_reads.md | 304 | implemented | FOLD | `item_sync.md` (stash reads) |
| xrr_peer_use_intent_seam.md | 361 | implemented | FOLD | `peer_world_actions.md` (verbs) |
| xrr_peer_workshop_release_forwarding.md | 213 | implemented | FOLD | `peer_world_actions.md` |
| xrr_wave6_reparent_verb.md ⚠ | 3934 | implemented | HISTORY | what's still true → `item_sync.md` (intents) |

### designs/session/

| Doc | Lines | README status | Proposed verdict | Target |
|---|---|---|---|---|
| locale_sync_deferred.md | 96 | reference | MOVE | `coop_ui.md` known gaps (text in the reader's language) |
| peer_rep_rank_persistence.md | 139 | implemented | FOLD | `player_sync.md` (PeerDb record) |
| xrr_actor_pstor_ownership.md | 1381 | implemented | FOLD | `session_lifecycle.md` (pstor ownership) (refs 4) |
| xrr_actor_state_before_first_update.md | 587 | implemented | FOLD | `session_lifecycle.md` (mem 1) |
| xrr_coop_save_gate.md | 499 | implemented | FOLD | `session_lifecycle.md` (save ownership) |
| xrr_dbg_pstor_patch.diff | 452 | reference | HISTORY | — (git keeps it) |
| xrr_host_authored_settings.md | 336 | implemented | FOLD | `session_lifecycle.md` (host-authored settings) |
| xrr_join_notify_and_ready_barrier.md | 301 | implemented | FOLD | `session_lifecycle.md` |
| xrr_load_hold_shroud.md ⚠ | 220 | implemented † | FOLD | `session_lifecycle.md` + `engine/threads-timing.md` (load-screen hold) |
| xrr_main_menu_patch_not_replace.md | 634 | implemented | FOLD | `session_lifecycle.md` + `engine/ui-dxml-fonts.md` |
| xrr_mcm_host_authority.md ⚠ | 499 | implemented | FOLD | `session_lifecycle.md` |
| xrr_settings_migration_from_mcm.md | 699 | implemented † | FOLD | `session_lifecycle.md` + `engine/ui-dxml-fonts.md` (options store) |

### designs/world/

| Doc | Lines | README status | Proposed verdict | Target |
|---|---|---|---|---|
| xrr_dao_coop_support.md | 654 | implemented | FOLD | `gamma/mods/dynamic_anomalies_overhaul.md` (new mod note) |
| xrr_dyn_anomaly_seed_migration.md | 641 | implemented | FOLD / SUPERSEDED? | `world_sync_objects.md`; check whether connect-spawn retired the seed |
| xrr_host_authoritative_restrictors.md | 637 | implemented | FOLD | `world_sync_objects.md` |
| xrr_living_fire_fixes.md | 720 | **proposed** | TRIM | memory says PR 88 merged (proto 116), so the README row is stale. Built part → `gamma/mods/new_tasks_itheon.md`; four review findings stay open (mem 1) |
| xrr_peer_emission_schedule_mirror.md | 363 | implemented | FOLD | `world_sync_overview.md` (world-wide state) |
| xrr_runtime_world_seed.md | 501 | implemented | FOLD / SUPERSEDED? | `world_sync_objects.md`; same check as the seed above |
| xrr_se_object_mutation.md | 427 | implemented | FOLD | `world_sync_objects.md` |
| xrr_seed_transition_skip.md | 140 | implemented | FOLD / SUPERSEDED? | `world_sync_objects.md` |
| xrr_squad_rows.md | 376 | implemented † | TRIM | scope A → `world_sync_creatures.md` (squads); "Open after scope A" stays (mem 3, `tools/xrr_test/tests/squad_rows.lua`) |
| xrr_static_world_seed.md | 600 | implemented | FOLD / SUPERSEDED? | `world_sync_objects.md` |

### audits/

| Doc | Lines | README status | Proposed verdict | Target |
|---|---|---|---|---|
| anomaly_modding_book_notes.md ⚠ | 327 | reference † | MOVE | verified facts → `engine/lua-script-env.md`, mod-author advice → `modding_guide.md` |
| deferred_state_timer_audit_2026-08-29.md ⚠ | 257 | in-progress | TRIM | A1–A3 fixed → `engine/networking.md`; if A4–A7 are still open they become a proposed design (mem 3) |
| gamma_session_triage_2026-10-04.md | 145 | reference | HISTORY | open items → `gamma/SUPPORT_STATUS.md` / mod notes |
| gamma_session_triage_2026-10-13.md | 170 | in-progress | HISTORY | open items → `gamma/SUPPORT_STATUS.md` + the existing triage memory note (mem 2) |
| item_fact_authority_triage_2026-09-14.md | 223 | reference | HISTORY | the death-strip race, if still live → `item_sync.md` known gaps |
| modded_exes_gamedata_audit.md ⚠ | 91 | reference | MOVE | `engine/lua-script-env.md` (companion gamedata) |
| peer_local_minting_audit_2026-09-13.md | 191 | reference | HISTORY | re-check the census against the id-perfect peer; sites still live → `item_sync.md` / `world_sync_objects.md` known gaps |
| peer_squad_identity_analysis_2026-10-12.md | 169 | reference | SUPERSEDED | squad rows scope A built it; tiers and risks → `world_sync_creatures.md` decisions |
| shipped_host_save_considerations_2026-10-17.md | 77 | reference | MOVE | `session_lifecycle.md` decisions ("why the peer doesn't load the host save") |
| single_game_type_guard_audit_2026-10-12.md | 121 | reference | MOVE | `engine/` (game type stays "single"; the writer picks the subject file) |
| upstream_contribution_candidates_2026-10-12.md | 92 | reference | MOVE (part) | the "ungated edits that change single-player" list → `mt/decisions.md`; the contribution ranking goes (we never contact upstream) |
| upstream_delta_2026-08-27.md | 250 | superseded | MOVE (part) | watch list → `mt/upstream/known_defects.md` (mem 1, refs 1) |
| vanilla_substitution_audit_2026-09-05.md | 234 | reference | HISTORY | re-check; substitutions still standing → their subject engine doc |
| xrr_actor_pstor_stage0_results.md | 311 | reference | HISTORY | size numbers still quoted → `session_lifecycle.md` |
| xrr_isstalker_avatar_sweep.md | 297 | reference | ABSORBED | `engine/actor-avatar-npc.md` (class tests) (refs 2) |
| xrr_live_session_385427c39.md | 485 | reference | HISTORY | — |
| xrr_manager_state_of_the_code.md | 510 | reference | HISTORY | F1–F15 still standing → ADR open steps |
| xrr_pr26_review_findings.md | 214 | reference | HISTORY | open findings → `player_sync.md` known gaps |
| xrr_step2_decoupling_datapack.md | 451 | reference | HISTORY | — |
| xrr_world_items_analysis_2026-09-14.md ⚠ | 260 | implemented | HISTORY | — |

**Totals.** At most 12 docs stay as designs: 6 `STAY` plus the open remainders of 6 `TRIM`, though
the reward relay's remainder may only be test gates that go to memory. About 70 fold or merge into
16 target docs, and about 30 are deleted as history or superseded.

### Strays in the same pass

- `plans/xrr_loot_gesture.md` (implemented) → `player_sync.md` + `engine/render-physics-anim.md`.
- `handoffs/xrr_step2_decoupling_grounding_task.md`, `handoffs/xrr_map_marks_implementation_task.md`
  (the second has no README row): delete as `HISTORY`.
- Out of scope unless the user adds them: `handoffs/xrr_issue62_wire_shapes_handoff.md`,
  `perf/84`/`85` (PR 27 review rounds, audit-shaped), `journeys/xrr_wounded_rescue_impl_results.md`
  (a polish backlog, not a post-mortem), and `archive/`.

## 3. Phases

**Work packages, one per target doc.** Each target doc has exactly one writer, so no two agents
edit the same file. A package owns its target doc, every source routed to it, and the deletes and
link repoints for those sources. A source split across two targets (for example
`xrr_rescue_first_person.md`) goes to the package of its main target. That package's writer also
makes the small edit in the second target, unless the second target belongs to a package running
at the same time; then the second package gets it.

| Pkg | Target doc | Sources |
|---|---|---|
| W1 | `guides/world_sync_overview.md` + `world_sync_objects.md` — **done** | connect-spawn ×2, world seeds ×4, se mutation, dyn-anomaly seed, restrictors, emission, shared id space, static id table, live-NPC item facts, peer container authority, item-fact authority, minting audit |
| W2 | `guides/world_sync_creatures.md` — **done** | remote-authored predicates, register-before-online, wave 5, squad rows, squad registry, squad identity analysis |
| N | `guides/npc_mirror_sync.md` — **done** | companions, hit callback seam, hit scale |
| I | `guides/item_sync.md` — **done** | track B, wave 6, stable item ids, lease, item mdata, parts, modular scope, anim props, container mutate, take seam, stash reads, corpse open, bolt pickup, money transfer, item-fact triage |
| A | `guides/peer_world_actions.md` — **done** | use intent, monster use, workshop forwarding |
| P | `guides/player_sync.md` — **done** | avatar pivot, literal zero, vitals, goodwill, rep/rank, wounded rescue, rescue ×3, loot gesture, PR 26 review |
| Q | `guides/quest_task_sync.md` — **done** | task guards, task setup state, reward relay, news policy |
| U | `guides/coop_ui.md` — **done** | map marks, PAW pins, locale gaps |
| S | `guides/session_lifecycle.md` — **done** | pstor ownership + stage 0 + diff, state before first update, save gate, host-authored settings, MCM authority, settings migration, main menu, join barrier, load hold, rename, config manifest, peer mdata sweep, host-save considerations |
| V | `guides/vehicle_sync.md` (new) — **done, pilot** | vehicle sync, passengers, mounted gun |
| C | `guides/code_architecture.md` (new) — **done** | ADR (done steps), manager cleanup, separation, step 2, container split, manager state, datapack, world items, step-2 handoff |
| M | `guides/modding_guide.md` + `lua_api.md` — **done** | script event channel, modding-book advice |
| E | `engine/*` (one writer per file) — **done** | identity swap, isstalker sweep, modding-book facts, modded-exes audit, game-type audit, substitution audit, deferred-timer A1–A3 |
| G | `gamma/` — **done** | DAO, PDA taskboard, Living Fire, triage ×2 |
| T | `mt/` — **done** | upstream delta, contribution candidates |

**Phase 0: baseline.** The working tree is clean. This doc plus the ledger folder
`docs/plans/docs_cleanup/` exists. Snapshot the README index.

**Phase 1: check (read-only, parallel).** One Opus agent per package reads each source and its
target doc and checks every claim it would fold against the tree. For each source it writes
`docs/plans/docs_cleanup/<source>.md`:
- the confirmed verdict;
- the facts to fold, each with its code anchor;
- the decisions worth keeping;
- the open items, and where each one goes;
- the contradictions, as doc-says / code-does pairs.

The agent writes after each source, not at the end. The app has crashed during long agent runs,
and a crash should cost one source, not the package. A package with a contradiction it can't
settle stops and reports instead of guessing.

**Phase 2: fold (one writer per target doc).** Only facts from the ledger get written. The writer
doesn't re-derive anything from the source doc, which keeps a stale design from leaking into the
guide unchecked. `TRIM` remainders get rewritten in place as short proposed docs.

**Phase 3: close-out (one agent, serial).**
- Delete the sources.
- Repoint every inbound link: guides and engine docs, `.claude/commands/design-review.md`,
  `doc-cleanup.md`, `tester-changelog.md`, `tools/xrr_test/tests/squad_rows.lua`, and the 22
  memory notes, whose open items move to the guide's known gaps or stay in memory pointing at the
  guide.
- Rewrite `README.md`: the audits section goes, the designs sections keep only the docs that stay,
  and rows are added for the new docs.
- Check: `git grep` for `designs/`, `audits/` and every deleted basename returns only links that
  resolve.

**Phase 4: review.** For each package, a reviewer that wasn't the writer gets the diff and the
ledger. It checks three things:
- every folded fact has an anchor that exists;
- no decision was dropped silently;
- no open item vanished.

**Size.** About 15 check agents, about 16 writers (E splits per engine file), 1 close-out agent and
about 15 reviewers, so roughly 45 agents in all. Run one package end to end as a pilot first: V is
small, self-contained and its target is a new doc. Then run the rest in two or three waves so a
bad verdict pattern shows up early.

**Commits.** One `docs(<scope>): …` commit per package, after the user has read it. The close-out
gets its own commit. No code changes, so there's nothing to test in-game. Any contradiction that
points at a code bug goes to the user as a finding and is never fixed inside this pass.

## 4. Ledger

`docs/plans/docs_cleanup/`: one file per source (phase 1 output) plus `contradictions.md`. The
folder is deleted with this doc once phase 4 passes. Contradictions that are still open become
memory items or issues first.

## 5. Pilot: package V (done)

The three vehicle designs were folded into `guides/vehicle_sync.md` and deleted. X13 in
`mt/upstream/known_defects.md` moved to "Fixed since recorded". The three vehicle memory notes were
cut down to pointers plus the items only memory holds. Ledger: `docs/plans/docs_cleanup/`.

What the pilot showed, and what changes for the remaining packages:

- **Checking first pays off.** The ledger found 9 design-vs-code contradictions and 4 more in
  memory, and none of them reached the guide. A guide written from the designs would have described
  the retired `JOIN_WORLD_SEED` join, a re-show of the avatar that never runs, and a car gun that
  only the host fires.
- **The review has to read the code, not only the ledger.** The only real error in the guide (how a
  peer handles a seat vacancy) came from ambiguous wording in the ledger, and only a reviewer
  reading `peer_on_seat` caught it. The review also turned up 10 small losses. Keep phase 4 as an
  independent code-reading pass.
- **Memory notes are sources.** Each package also takes the memory notes that cite its sources:
  their facts are checked like the designs', and phase 3 cuts the notes to pointers.
- **Stale claims in docs no package owns yet.** These are recorded in `contradictions.md` and wait
  for the owning package:
  - `gamma/SUPPORT_STATUS.md` still says vehicles have no co-op support (package G).
  - The car-gun bones-thread race is a candidate for `mt/upstream/known_defects.md` (package T).
- **Code findings follow the rule in §1.** V fixed one wrong comment, on `xrr_is_host()` in
  `xrr_engine_bridge.h`, and listed five suspected defects in
  [code_issues_to_revalidate.md](code_issues_to_revalidate.md).
- **Ask the user about in-game status in one batch per package, before the guide is written.** The
  records disagreed on which car features had been tested; the user confirmed all of them, which
  removed the guide's untested list.
- **Cost.** Checking ~1,000 design lines took one agent about 320k tokens and 19 minutes. The review
  took about 230k tokens and 7 minutes. The full run is roughly 10M tokens.

## 6. Handed to later packages

Wave 1 (S, Q, U) ran as three parallel sessions in one checkout, each writing only its own target
docs, ledgers and code comments and proposing its README, link and memory edits in a
`closeout_<pkg>.md`; the governing session applied those and committed each package. Stale claims they
found in docs other packages own; each package reads its rows before phase 1:

| Package | Doc | Stale claim → what the code does | Found by |
|---|---|---|---|
| G | `gamma/SUPPORT_STATUS.md` | Vehicles "no co-op support" (rows near "Darkasleif", "Vehicles in Darkscape") → built, see `guides/vehicle_sync.md`; the car mods still need triage | V |
| G | `gamma/SUPPORT_STATUS.md` | No PAW entry → PAW is switched off in co-op (`guides/coop_ui.md`) | U |
| G | `gamma/SUPPORT_STATUS.md` | YACS row: save gate "uncommitted/untested" → shipped and tested; world-mode flags are issue 100 | S |
| G | `gamma/INVESTIGATION_RESULTS.md` | PAW REVIEW row → moot: `switch_off_in_session` unregisters all PAW callbacks | Q |
| G | `gamma/SUPPORT_STATUS.md` class-level open item #3 and the `143- Keep Crafting Window Opened` row | `xrr_patch_workshop` captures originals at file scope, load order could drop a patch → it captures none: `gate_button` wraps `InitCallBacks` and resolves `self[method]` at click time; the user confirmed the window stays open on a peer | A |
| G | `gamma/INVESTIGATION_RESULTS.md` row 143 (REVIEW, who-wraps-whom) | moot for the same reason; same for the Craft From Stashes / Serious Workshop / Oleh's sounds chain-order rows | A, I |
| G | `gamma/SUPPORT_STATUS.md` item 2 | Asks whether corpse-loot generation is host-only → it is host-only and lazy; peers get the results as facts | I |
| G | `gamma/mods/mags_redux.md` §7 | "`carried_mags` is lost on a peer reload", cites `xrr_send_container_snapshot` → `carried_mags` is declared (the five open cases in memory replace the row); the function is gone | I |
| M | `guides/modding_guide.md` §5.6 | Manifest read "when the first peer joins" → at the first rotation tick with peers, a touch, or the first join push, whichever comes first (`ensure_armed`) | I |
| E | `engine/alife-objects-ids.md` §Ids, §Items, release | Missing: the id-exhaustion discriminator and reuse order; the modular-scope `m_cur_scope` STATE byte; `! ERROR on rejecting: entity not found` is vanilla noise. Exact text in `docs_cleanup/closeout_I.md` (f) | I |
| E | `engine/lua-script-env.md` | Missing: ltx `useN_action_functor` resolves `module.fn` at call time; `add_functor` / `RegisterScriptCallback` hold the value, so a wrap must re-register | I |
| T | `mt/decisions.md` ungated SP edits | Missing: the `m_cur_scope` STATE byte and `net_Spawn` read (solo keeps a modular optic across offline); user signed it off | I |
| C | `guides/code_architecture.md` | Candidate decision "no dual-model session flag during a migration"; the user asked for an explanation, answer pending (closeout_I D4) | I |
| W1 | `guides/world_sync_objects.md` "Item facts" | Condition voiced "when `discrete`" → only for companion / NPC-ruck items, box or corpse items on every write (`xrr_on_item_condition_set`); `host_voices_item` also admits live free-standing items (`xrr_host_free_standing_item`); the props-timer "has not fired" claim vs X10's 116 expiries: ask the user | I |
| W1 | `designs/peer-authority/xrr_live_npc_item_facts.md`, `xrr_peer_item_fact_authority.md` | `device_torch` `anim_item` exemption → gone; "dead avatar refused as a `CONTAINER_MUTATE` container" → accepted (`dead_avatar` branch) | I |
| W1, W2, C | `designs/ids/xrr_shared_id_space.md`, `xrr_wave5_creature_adoption.md`, `audits/peer_local_minting_audit_2026-09-13.md`, `audits/xrr_live_session_385427c39.md` | Still link deleted I designs (track B, wave 6, stable ids); all HISTORY or ABSORBED, so they go with their package | I |
| W1 | `guides/item_sync.md` | Links `xrr_peer_container_content_authority.md`: repoint to `world_sync_objects.md` | I |
| G | `gamma/HOOK_SURFACE.md`, `gamma/nito_pack_triage_2026-09-21.md` | Name `xrr_is_mirror_npc` → gone: `xrr_is_npc_mirror` / `xrr_peer_world` | W2 |
| E | `engine/alife-objects-ids.md` §Ids | "The peer mints ids only for its own actor's items" → task shadows (`xrr_create_task_shadow`) and squad beacons (`xrr_squad_beacon`) also mint from the lease; the squad engine facts and the host-actor stand-in lifecycle sit in `world_sync_creatures.md`, E may move them and link | W2 |
| M | `guides/lua_api.md` `xrr_squad_pda_shows` | "Every monster squad passed as `"monster"`" → monster squads never reach the registry (`classify_squad`) | W2 |
| — | `guides/item_sync.md` (deferred props), `guides/coop_ui.md` (squad and stash marks), `guides/quest_task_sync.md` (optional link), `journeys/xrr_mirror_story_identity.md` | `xrr_defer_child_props` holder rules and `xrr_defer_item_props` newest-wins; the squad-mark render policy; `check_task` skips squad targets; a stale surge warning. Text in `docs_cleanup/closeout_W2.md` (f); closed packages, do at the structure step | W2 |
| T | `mt/upstream/known_defects.md` X10 | Open → move to "Fixed since recorded": "X10 — no `pending item props EXPIRED` in any peer log since creation rows (2026-10-21); retired by the user 2026-10-30. The queue (`xrr_defer_item_props`) and its wall-clock deadline remain in code" | W1 |
| E | `engine/alife-objects-ids.md` / `vanilla-game-logic.md`; `engine/lua-script-env.md` "Vanilla script state traps" | Missing: `keep_saved_data_anyway()` true only for `CSE_ALifeAnomalousZone` and `se_projector` / `se_stmgun`; smart-terrain job state rides `STATE_Write`; statics have no persisted pstor; the tail id block holds 255 ids; zones never switch offline. And the `xr_logic` "nil" save poison (text in `docs_cleanup/memory_W1_connect_spawn.md` §2); then cut memory `bug_host_static_objects_destroyed.md` to a pointer (closeout_W1 (d)) | W1 |
| G | `gamma/INVESTIGATION_RESULTS.md` | Unmuted first-run mods on the peer: `TB_Remove_Bugged_Stashes`, Fair Fast Travel (`fft_restrictors_spawned`), the release half of ZCP `item_removal_done` (none in `xrr_patch_peer_world_init.script`) | W1 |
| — | `guides/item_sync.md` "The lease" and "The runtime voice of se data"; `guides/world_sync_creatures.md` known gaps; `guides/npc_mirror_sync.md` torch | Lease grant / refill facts (closeout_W1 (f) F2), the fixture-channel link (F3); creature rows carry no attach tail, `CSE_ALifeMonsterBase::on_spawn` ungated, the arm-timeout burst (F7); the NPC torch mechanism and the lit-torch-on-a-dead-corpse gap (F8). Closed packages: do at the structure step | W1 |
| — | `net/xrr_net_level_change.h` | The parameter `with_seed` now means "with the cut": rename to `with_cut` (a code change) | W1 |
| — | `guides/session_lifecycle.md` (pstor caps) | "An over-cap key keeps its previous baseline instead of reading as a delete" → holds only for the 4 KB value cap; a key past the 256-key or 64 B name cap reads as a delete (code-issue row). Package S closed: structure step | M |
| T | `mt/upstream/known_defects.md` X12 | "Not root-caused" → `engine/alife-objects-ids.md` now says `! ERROR on rejecting: entity not found` is a reject for an already-destroyed id, sender untraced; whether that is X12's double release needs a log trace | E |
| — | `guides/peer_world_actions.md` (INTERACT / campfire), `guides/world_sync_creatures.md` ("Lua, peer-only", known gaps, squad engine facts), `guides/quest_task_sync.md` (reward relay), `guides/npc_mirror_sync.md` known gaps, `guides/player_sync.md` (movement pointer) | The match-use gap; the peer's `se_smart_terrain:update` replacement and the `PhantomManager` / `PsyAntenna` gap; squad engine facts belong in `engine/alife-objects-ids.md`; the reward-capture target gap; the `momo_multihit_fix` and PBA `on_enemy_eval` gaps; a pointer to `networking.md#the-game-type-stays-single`. Text in `docs_cleanup/closeout_E.md` (f); closed packages: structure step | E |
| user | CLAUDE.md "Logs" | `-overlaypath <dir>` re-roots `$logs$` and `$app_data_root$` after FS init (`CLocatorAPI`), `-fsltx <file>` picks the fsgame ltx; never tried in co-op. At most a one-line note | E |
| — | `guides/world_sync_overview.md` Decisions ("The peer world-init mutes stay"), `guides/world_sync_objects.md` known gaps / logs, `gamma/mods/hideout_furniture.md` §4 (⚠ in README), `guides/item_sync.md` (fix 3: runtime explosives have no guide home), `guides/player_sync.md` (PeerDb drift gap), `guides/coop_ui.md` (`map_remove_all_object_spots` unhooked), `guides/session_lifecycle.md` (`PEER_LIVE` vs `JOIN_PRE_COMPLETE` decision), engine docs (fix 0's rejected shapes; orphan-frame gates; the shader-swap facts; the `mt_Scheduler` worker list) | Text in `docs_cleanup/closeout_G.md` (f); W1, I, P, U, S and E are closed: structure step. Level music is documented in no guide | G |
| — | `engine/threads-timing.md` "Threading console variables"; `engine/alife-objects-ids.md` or `networking.md`; `guides/npc_mirror_sync.md` known gaps; `xrr_patch_client.script` | The "nothing reads or writes `psDeviceFlags`" sentence (xrRazom touches non-threading bits); `CLevel::PostponedSpawn` misses the swapped-out prefetch batch and queued M_SPAWNs, so `xrr_client_slots_clear` cannot use it as a pending-spawn test (check that use); 08's "Later gaps" (aura params, melee mirroring, `dynamic_items_by_level`, the corpse weapon under `npc_dont_drop_weapons_on_death`, SSRS reloads never calling `xrr_on_weapon_reload`); three dead peer NOP lines. Text in `docs_cleanup/closeout_T.md` (f); structure step | T |
| user | CLAUDE.md "Message protocol → Adding a message" step 3, "xrRazom C++ layout" | Step 3 names `dispatch_one` as the reader; the reader is a case in the `dispatch_typed` chain (pre-gates, six `xrr_dispatch_*_msg`, the residual switch) in `net/xrr_net_rpc.cpp` or the domain's `net/xrr_rpc_*.cpp`. The bridge-only-header anchor has one exception (`net/xrr_net_init.h` in `x_ray.cpp`). The layout section could link `guides/code_architecture.md`. Text in `docs_cleanup/closeout_C.md` (f) F1–F3 | C |
| — | `engine/alife-objects-ids.md` (release and destroy), `guides/npc_mirror_sync.md` (mirror weapons), `guides/player_sync.md` known gaps, `guides/session_lifecycle.md` | `CObjectList::net_Unregister` clears `map_NETID[id]` only if the slot still holds the object; an NPC mirror's weapon is never minted locally; the avatar dies silently (code-issue row); the save/load bridge entry points live in `mirror/xrr_mirror_registry.cpp`. Closed packages: structure step | C |
| G | `gamma/` (wherever Fair Autocomplete Tasks Enhanced is listed as active) | `492- Fair Autocomplete Tasks Enhanced` is a post-hit kill-tracker consumer → disabled in the current `G.A.M.M.A` profile | N |
| G / S | a gamma note or `session_lifecycle.md` | Missing: Experience Framework (tester mod, not in the profile) diverges NPC levels (the peer rolls `GetBaseNPCLevel` per mirror); persistence via `xrr_peer_mdata.register("experience_framework_savedata", …)` in `xrr_patch_experience_framework.script` | N |
| E | `engine/vanilla-game-logic.md` "Goodwill limits and dead fields" | "Every row is 0.0 … changes no faction goodwill" → true of the community table, but `sim_squad_scripted:set_squad_sympathy` writes per-character sympathy from squad descriptions | P |
| E | `audits/vanilla_substitution_audit_2026-09-05.md` `REWARD_CAPTURE.inc_faction_goodwill_to_actor` | "Unclear, needs a design call"; peer `is_enemy = RETURN_FALSE` → the capture is gone (the setter hook shares the host's write); the `is_enemy` claim is stale | P |
| E | `designs/avatar/xrr_draftsman_identity_swap.md` §4c | `arti_jamming` `reduce_damage` row → its registration is commented out (dead) | P |
| E | `guides/player_sync.md` (two links) | Link `audits/xrr_isstalker_avatar_sweep.md`; repoint to `../engine/actor-avatar-npc.md#class-tests` when E deletes it | P |
| G | `gamma/mods/useful_idiots.md` §3 | May still name the earlier Lua-side searcher as the fix → the fix is the `xrr_rewrites/xrr_useful_idiots.ltx` rewrite | P |
| C | `net/xrr_net_manager.h` above `send_peer_goodwill` | "On the manager: reads m_live_sent" → `peer_live_sent()` is public, so the stated placement reason no longer holds | P |
| — | `journeys/xrr_wounded_rescue_impl_results.md`; `archive/perf-legacy/40_broadcast_micro.md` | Hysteresis 0.30/0.20 (code 0.10/0.20), "a save load arrives fresh" (stays down), "no rescuer anim" (shipped); the `stalker_xrr_proxy` strncmp (removed) → structure step / open question 1 | P |
| — | `guides/xrr_sync_reference.md` "ITEM_INTENT wire layout"; `guides/quest_task_sync.md` "Turn-in" | One report layout for every op, peer → host only → ops 0–2 only, verbs have own bodies, `GIVE` also host → recipient; Turn-in lacks the over-consume why and four gaps. Text in `closeout_I.md` (f); no package owns them, do at the structure step | I |
| G | `gamma/PEER_PERSISTENCE.md` body | Pstor replicates wholesale; `xrr_local_` stripped from both paths; arena bridge location; PER_PLAYER counts → allowlist down, a peer's `xrr_local_` keys go to PeerDb (`session_lifecycle.md`) | S |
| M | `guides/lua_api.md`, PeerVar paragraph | "`xrr_local_` never crosses the wire", "saved every few seconds" → keys reach the host every 5 s and disk only at a host save | S |
| M | `guides/modding_guide.md` §5.2 | "this blob applies last" → the m_data blob applies first, at world create | S |
| E | `engine/lua-script-env.md`, luabind rules | Missing the format-string half of the `xr_ToUTF8` chain: `RPC_UpdateTaskName` passes the translated title to `snprintf` as the format (Discord on), vanilla | Q |
| E | `engine/networking.md`, actor-state hold | Leaves `INFO_PORTION_DISABLE` implicit; doesn't say peers without a character are exempt from the loading-peer barrier | S |
| W1 | `world_sync_objects.md` | Confirm creation rows (`xrr_on_alife_object_added` → `xrr_creation_rows_host_tick`) have no level filter (off-level gap) | U |
| W1 | `designs/world/xrr_host_authoritative_restrictors.md` | If it says the restrictor news scope keys on `relayed_restrictor()`: `patch_pick_news` keys on `storage_of(npc).xrr_local == false` | Q |
| W1 | `designs/architecture/xrr_world_connect_spawn.md` decision 2 | Keep the long "why not load the host's save" in `world_sync_overview.md`, pointing at `session_lifecycle.md`'s short decision | S |
| W1 | `designs/architecture/xrr_world_connect_spawn_plan.md` | Still links the deleted host-save audit and join-barrier design; HISTORY, deleted by W1 | S |

## 7. Open questions

1. **Delete vs archive.** Default: delete; git keeps the old text. Does `archive/` (4 docs +
   `perf-legacy/`) go in this pass too?
2. **Decisions in guides.** Default: each guide gets a short Decisions section. The alternative is
   guides that hold mechanism only. That's cleaner, but the rejected alternatives are lost (they
   stay only in git).
3. **New targets.** Default: `guides/vehicle_sync.md`, `guides/code_architecture.md`,
   `gamma/mods/pda_taskboard.md`, `gamma/mods/dynamic_anomalies_overhaul.md`. Alternative: put
   vehicles into `player_sync.md` and the code map into `CLAUDE.md`.
4. **Strays.** Default: include `plans/xrr_loot_gesture.md` and the two dead handoffs, and leave
   `perf/84`/`85`, the issue-62 handoff and the rescue polish backlog for the later structure step.
