# Ledger: `audits/vanilla_substitution_audit_2026-09-05.md` (package E, phase 1)

Checked against the tree on `docs/cleanup`, 2026-10-30. Vanilla = `D:\Playground\anomaly_unpacked\scripts\`
(base 1.5.3); GAMMA = the flattened peer root `D:\Games\Anomaly GAMMA Peer\gamedata\scripts\`; ours =
`xrRazom/gamedata/scripts/`; companion = repo-root `gamedata/scripts/`. All anchors are file + symbol.

## Verdict

**HISTORY, confirmed.** The audit is an inventory at `d00de3513`; it describes no mechanism to fold. Of its
19 unjustified findings, **8 are gone** (fixed or replaced since), **10 still stand**, 1 is unsettled. The
6 "justified" sites still stand and need no action beyond the decisions below. The addendum's
`is_enemy` claim is **stale in its detail** (the peer no longer sets `RETURN_FALSE`) but the shadowing it
describes still holds. Delete the source after: the standing defects become rows in
`docs/plans/code_issues_to_revalidate.md`, the subject docs get the known gaps named below, the one
engine-doc contradiction (E-VS1) is fixed in `engine/actor-avatar-npc.md`.

## Every substitution

Status: **STANDING** = still in code, behaves as the audit says; **GONE** = removed or replaced (replacement
named); **STALE** = the audit's claim is wrong today; **UNSETTLED** = not decidable by reading.

### High (7 in the audit; `REWARD_CAPTURE.give_items`/`.give_item` counted as one)

| # | Site | Status | Anchor today | Destination |
|---|---|---|---|---|
| H1 | `_G.alife_release` drops vanilla's `_ALIFE_UNREGISTER` → `server_entity_on_unregister` dispatch | **STANDING** (defect, single-player too) | `xrr_core.script` `_G.alife_release` (file-scope, unconditional); vanilla `_g.script` `alife_release` reads the section's `class` and raises `server_entity_on_unregister` for `_ALIFE_UNREGISTER[class]` (table filled in base `class_registrator.script`); ours never reads `class`. Consumers include our own `xrr_item_mdata.script` `server_entity_on_unregister` and `xrr_patch_common.script` `patch_combat_ignore_proxy_bypass` (`fighting_players` clear) | `engine/alife-objects-ids.md` release section (known gap) + **code_issues row** |
| H2 | `bind_campfire.campfire_go_on` drops `utils_item.discharge(obj)`; peer sends the item's id | **STANDING** | `xrr_patch_activatables.script` `apply`: `campfire_go_on` has no discharge and sends `SendInteract(obj:id(), 0, true)`; the discharge sits in our `bind_campfire.actor_on_item_use`, which only our `use_campfire` calls. The inventory path dispatches the function `bind_campfire.on_game_start` registered (`RegisterScriptCallback("actor_on_item_use", actor_on_item_use)`), which runs before `xrr_callbacks.on_game_start` (axr_main's pass 2 runs in name order, `file_pred` in `LocatorAPI.h`, per `engine/lua-script-env.md` "Monkey-patching and capture timing") and calls our `campfire_go_on(matches, nil)`. Host `xrr_net_client.script` `OnPlayerInteracted` does `level.object_by_id(obj_id):get_campfire()` — nil for a match | → closeout (f), guide `peer_world_actions.md` (INTERACT/campfire) known gap + **code_issues row** |
| H3 | Peer `se_smart_terrain:update` body replacement skips `actor_on_interaction("smarts", …)`, `smart_terrain_on_update`, campfire sweep | **STANDING** | `xrr_patch_client.script` `apply`, `function smart_terrain.se_smart_terrain:update()` (keeps `dist_to_actor`, `nearest_to_actor_smart`, then `self.disabled = true`). No xrRazom code raises `actor_on_interaction("smarts")`; vanilla consumers `game_statistics.actor_on_interaction` (visited smarts) and `game_fast_travel` (`update_travel_markers` removes spots not visited) | → closeout (f), guide `world_sync_creatures.md` "Lua, peer-only" list (it names `register_npc` but not `update`) + **code_issues row** |
| H4 | Peer binder wraps force `self.loaded = false` | **GONE** | Removed by `3902848e2` (world rows stage 4): rows now carry each online object's logic, and the wraps "would discard the logic the rows now carry". `bind_physic_object` / `bind_restrictor` `update` are no longer wrapped | none (history) |
| H5 | `set_degtyarev_taskforce_squad_as_companion` aliased onto `__companion_add` | **GONE** | `xrr_patch_companions.script` `SPECIAL_DIALOGS` + `apply`: each special dialog function gets its own pseudo-id `__companion_dlg:<module>.<name>`; the host handler runs the original `module[name](db.actor, npc)`, so story-id recruit and special-squad flags are vanilla's. Introduced `0e9f1dcc3` | guide `npc_mirror_sync.md` (already names `SPECIAL_DIALOGS`; no write) |
| H6 | `local_nap_dream` omits `get_immersive_sleep_hours` (GAMMA rest rate, early wakeup, message) | **STANDING** (GAMMA-only) | `xrr_patch_weather.script` `local_nap_dream` ("Vanilla dream_callback minus level.change_game_time"). Two installs: `apply_peer` sets `ui_sleep_dialog.dream_callback = local_nap_dream` (every peer sleep), and the host's `dream_callback` wrap calls it for a forced/survival nap (`_xrr_host_local_nap`). The live GAMMA `ui_sleep_dialog.script` `dream_callback` calls `hours = get_immersive_sleep_hours(hours)` before `level.change_game_time` (re-read in the flattened root). `xrr_patch_immersive_sleep.script` handles only the tiredness veto | → closeout (f), `gamma/mods/immersive_sleep.md` (package G) + **code_issues row** |
| H7 | `REWARD_CAPTURE.give_items` / `.give_item` relay NPC-targeted gives as actor rewards | **STANDING** | `xrr_patch_quest_story_effects.script` `REWARD_CAPTURE` (`give_item`, `give_items` return plain sections); peer `xrr_patch_quests.script` `OnQuestReward` creates plain sections on `db.actor` with `alife_create_item` | → closeout (f), guide `quest_task_sync.md` reward relay (describes the mechanism, not the NPC-target gap) + **code_issues row** |

### Medium (11)

| # | Site | Status | Anchor today | Destination |
|---|---|---|---|---|
| M1 | `REWARD_CAPTURE.reward_item` / `.reward_random_item` pay the peer 100 % | **GONE** | Both are `relay_call(...)` in `REWARD_CAPTURE`; the peer's `OnQuestReward` runs its own `xr_effects[eff]` with the relayed arguments, so it takes vanilla's own condition/uses roll | guide `quest_task_sync.md` (already says "its own random roll") |
| M2 | `REWARD_CAPTURE.give_letter` captures after an early-return branch | **STANDING** | Vanilla `xr_effects.give_letter` creates the item only when `ui_pda_encyclopedia_tab.is_unlocked_note("encyclopedia__notes_" .. p[1])` is false; `REWARD_CAPTURE.give_letter` returns the section unconditionally; the capture runs after any `pcall(orig)` that did not throw (`xr_effects` wrapper in the same file), regardless of the branch vanilla took | → closeout (f), `quest_task_sync.md` known gap + **code_issues row** (shares one row with H7: "captures ignore the original's branch / target") |
| M3 | `REWARD_CAPTURE.inc_faction_goodwill_to_actor` primary delta only | **GONE** | No goodwill entry in `REWARD_CAPTURE`; the file comment above it: "Goodwill has no capture: the C++ goodwill setter hook shares the host's actual write". Goodwill effects remain in `SUPPRESS_ON_PEER`. Matches package P's report | guide `quest_task_sync.md` (already: "Goodwill is not captured…") |
| M4 | Fetch-pay mute substitutes `calc_fetch_money` | **GONE** | `calc_fetch_money` / `consume_fetch_pay_mute` absent from the tree; the host pays vanilla, and `take_fetch_pay_relay` relays `relay_call("reward_random_money")` so each peer rolls the installed frar formula | guide `quest_task_sync.md` "Fetch pay" (already covers it) |
| M5 | `_G.alife_create_item` local-actor branch ignores `t` cond fields | **GONE** | `xrr_patch_client.script` `apply`, `_G.alife_create_item`: `if t then alife_process_item(sec, id, t) end` after `xrr_spawn_actor_item`. Residual still true: `t.ammo` lands as one box (the wrap's own comment) | none; residual already stated in code comment |
| M6 | `set_stalker_living_legend_as_companion`, `dialogs_agr_u.set_speaker_as_companion` lose special flags | **GONE** | Same `SPECIAL_DIALOGS` mechanism as H5 | none |
| M7 | `can_peer_talk_eval` refuses a corpse-looting commander the host may talk to | **UNSETTLED** | `xrr_patch_meet.script` `can_peer_talk_eval`: the corpse/help-wounded refusal now sits only in the `use == "true"` branch, exactly as vanilla `xr_meet.process_npc_usability`. A divergence could only come from `use` re-derived per player (`peer_meet_condlists`, `DEF_USE`) versus the host's cached `meet_manager.use`; not decidable by reading | **code_issues row** (revalidate, low confidence) |
| M8 | `eva_evaluate` skips the original whenever peers are present | **STANDING** | `xrr_patch_meet.script` `eva_evaluate`: with `meet_sync_active()` (`XrrHosting and XrrPeerCount > 0`) the whole body is re-implemented and `_orig_eva_evaluate` never runs. GAMMA `perk_based_artefacts.script` wraps `xr_meet.evaluator_contact.evaluate` at load to return false under `af_star_phantom` / `af_moh_invisibility`; that wrap is the captured original, so the Phantom Pacifist perk stops working on the host once a peer joins. (Its `process_npc_usability` wrap survives: our wrap calls the original first) | `engine/actor-avatar-npc.md` "Meet, talk and conditions" known gap + **code_issues row** |
| M9 | `pda.coc_rankings_set_description` shows monster rank names for an avatar | **STANDING** | `xrr_patch_pda.script` `apply`, `pda.coc_rankings_set_description` (host row: `ranks.get_obj_rank_name(av)`), and the same call in the ranking pack path. Vanilla `ranks.get_obj_rank_name` picks the stalker table only for `IsStalker`/`IsTrader` clsids; the call is not wrapped in `XrrAvatarAwareCall`. The avatar's rank name is therefore from the monster table on the host and in what peers receive | `engine/actor-avatar-npc.md` "Class tests" (a missed swap site) + **code_issues row**; `coop_ui.md` PDA ranking line is not wrong (it says names travel as ids) |
| M10 | Peer task `"target"` fallback answers a target the host cleared | **GONE** | `xrr_patch_task_guards.script` `wrap_task_functors`: `if not synced then return nil end` — a cleared target (entry deleted in `xrr_net_client.script`) returns nil; `tsk.current_target` is the fallback only while a synced entry exists but does not resolve. From `0ee99a99b` | guide `quest_task_sync.md` (covers synced targets) |
| M11 | `host_help_medkit` gives the NPC no medkit | **GONE** | `xrr_patch_wounded.script` `host_help_medkit`: `xr_wounded.unlock_medkit(npc)`, then `alife_create_item("medkit_script", npc)` if absent | guide `npc_mirror_sync.md` (already: "gives the NPC the medkit or bandage") |

### Low (1)

| # | Site | Status | Anchor today | Destination |
|---|---|---|---|---|
| L1 | Pulse-light constants copied from `bind_anomaly_field` drift | **STANDING** (cosmetic) | `xrr_patch_anomalies.script` `pa_ensure_assets` (`range = 100`, `lanim_brightness = 0.025`), `pa_hit` (0.2), `pa_light_dim` (0.025). They equal base 1.5.3 `bind_anomaly_field.script`; GAMMA's copy uses 80 / 0.015 / 0.005 | **code_issues row** (low, cosmetic; fix shape: read the values off `bind_anomaly_field` at `apply`) |

### Justified, with a residual (6) — all STANDING, no action

| Site | Anchor today |
|---|---|
| `task_manager.CRandomTask:task_fail` | `xrr_patch_client.script` `apply` |
| `xr_effects.bar_arena_teleport_2` (whole-box scoop) | `xrr_patch_common.script` (arena gear ownership block, `_orig_tp2`) |
| `item_tent.itm_tent_bag_func` | `xrr_patch_common.script` (`_orig_tent_bag`) |
| `patched_actor_has_weapon` | `xrr_patch_meet.script` `patched_actor_has_weapon`; already in `engine/actor-avatar-npc.md` "Meet, talk and conditions" |
| `pulse_update_wrapper` | `xrr_patch_anomalies.script` `pulse_update_wrapper` (installed as `bind_anomaly_field.pulse_anomaly_update`) |
| `xr_conditions.distance_to_barrier` | `xrr_patch_task_guards.script`; already in `quest_task_sync.md` |

### Refuted (15) — not re-checked

Recorded by the audit so they are not re-raised; nothing to fold.

### Addendum: `xr_combat_ignore.is_enemy` owned by two files

| Claim | Status | Code today |
|---|---|---|
| The peer sets `is_enemy = RETURN_FALSE` | **STALE** | `xrr_patch_client.script` `apply` assigns `xr_combat_ignore.is_enemy = function(obj, enemy) return obj:alive() and enemy:alive() and obj:relation(enemy) >= game_object.enemy end` (relation only, no `on_enemy_eval`, no overrides). Matches package P |
| On a peer `xrr_patch_common`'s avatar wrapper is dead | **STANDING** | `xrr_patch_common.script` `apply` calls `patch_combat_ignore_proxy_bypass()` on every machine (no host gate), and `xrr_callbacks.script` `on_game_start` runs `xrr_patch_common.apply()` before `xrr_patch_client.apply()`; the client assignment does not chain, so `patch_combat_ignore_proxy_bypass`'s `is_enemy` wrapper never runs on a peer. Neither file's comment names the other |
| Follow-up sweep: other symbols `xrr_patch_client` overwrites that `xrr_patch_common` wrapped | **done here** | Direct assignments in both files intersect at `xr_combat_ignore.is_enemy` (shadowed) and `xr_effects.bar_arena_teleport` (client captures common's wrapper as `_orig_arena_tp` and calls it: chained, fine). Scope: these two files, `a.b =` / `function a.b` / `function a:b` forms only |

## Facts to fold, per engine file

**`engine/alife-objects-ids.md`** (release section, after the two existing `_G.alife_release` paragraphs):
- **Vanilla:** `alife_release` (`_g.script`) reads the section's `class` and, for classes in
  `_ALIFE_UNREGISTER` (filled in `class_registrator.script`: outfits, detectors, torches, PDAs, eatables,
  …), raises `server_entity_on_unregister` before releasing. It is the only raise for those classes;
  `se_projector`, `se_stmgun` and `sim_squad_scripted` raise their own.
- **Known gap:** xrRazom's `_G.alife_release` (`xrr_core.script`) replaces it at file scope on every
  machine, solo included, and never raises that callback, so its consumers (`axr_main`'s `se_object`
  tables, `xrr_item_mdata.server_entity_on_unregister`, …) never prune for those classes.

**`engine/actor-avatar-npc.md`**:
- Fix E-VS1 (below): the peer's `xr_combat_ignore.is_enemy` is relation-only, not "return false".
  Add: it does not chain to `xrr_patch_common`'s avatar wrapper, which therefore runs only on the host.
- "Class tests": a missed swap site — `ranks.get_obj_rank_name` on the avatar (`xrr_patch_pda.script`
  `coc_rankings_set_description` and the ranking pack) is called without `XrrAvatarAwareCall`, so the
  avatar gets the monster rank table. Known gap.
- "Meet, talk and conditions": `eva_evaluate` (`xrr_patch_meet.script`) re-implements
  `evaluator_contact.evaluate` whenever the host has peers and never calls the captured original, so a
  mod wrap of it is skipped (GAMMA Perk-Based Artefacts' Phantom Pacifist). Known gap. (Compare:
  `process_npc_usability` calls the original first.)

No other engine file takes anything from this source.

## Decisions worth keeping

- **Peer-side suppression (`NOP`/`RETURN_*`/empty body) is the sanctioned pattern; a substitution that
  computes its own answer is the defect class.** Already the stance of `engine/lua-script-env.md`
  monkey-patching; a one-line statement there is optional.
- **A wrapper that skips the original also skips every mod that wrapped it before us** (M8 is the live
  case). **Absent** from `engine/lua-script-env.md` "Monkey-patching and capture timing" (checked: it
  covers capture timing and the empty-stub miss only). Fold there: "A wrapper that computes its own
  answer instead of calling its captured original also drops every wrap installed before the capture —
  e.g. `xrr_patch_meet.script` `eva_evaluate` drops Perk-Based Artefacts' `evaluator_contact.evaluate`
  wrap while the host has peers."
- Six substitutions are justified (table above); do not re-raise them.

## Open items and where they go

New rows for `docs/plans/code_issues_to_revalidate.md` (format: Issue | Where | Status | Found by = E):

1. `_G.alife_release` never raises `server_entity_on_unregister` for `_ALIFE_UNREGISTER` classes; solo too
   | `xrr_core.script` `_G.alife_release`; vanilla `_g.script` `alife_release` | confirmed in code; high
   (single-player behaviour change).
2. Inventory "use matches" never discharges the match (host and solo), and a peer's `SendInteract`
   carries the match's id so the host lights nothing | `xrr_patch_activatables.script` `apply`
   (`campfire_go_on`, `actor_on_item_use`); `xrr_net_client.script` `OnPlayerInteracted` | confirmed in
   code; registration order inferred from axr_main's file-list order.
3. Peer `se_smart_terrain:update` never raises `actor_on_interaction("smarts")`: visited smarts stay
   empty and `game_fast_travel` removes the peer's fast-travel spots | `xrr_patch_client.script` `apply` |
   confirmed in code, not seen in-game.
4. Every peer sleep and the host's forced nap (`local_nap_dream`) skip GAMMA's `get_immersive_sleep_hours` (rest rate, early wakeup) | 
   `xrr_patch_weather.script` `local_nap_dream` | confirmed in code; GAMMA only.
5. Reward captures ignore the original's target and branch: `give_item`/`give_items` (NPC-targeted in
   vanilla) land on the peer's actor; `give_letter` relays even when vanilla returned early |
   `xrr_patch_quest_story_effects.script` `REWARD_CAPTURE` | confirmed in code shape; the Hidden Threat
   and Barmen examples are the audit's, not re-run.
6. `eva_evaluate` never calls the original while peers are present, dropping GAMMA PBA's Phantom
   Pacifist | `xrr_patch_meet.script` `eva_evaluate` | confirmed in code.
7. Avatar rank name comes from the monster table in the PDA rankings | `xrr_patch_pda.script`
   `coc_rankings_set_description` and the pack path (`ranks.get_obj_rank_name` without
   `XrrAvatarAwareCall`) | confirmed in code.
8. `can_peer_talk_eval` vs host talkability for a corpse-looting squad commander | `xrr_patch_meet.script`
   `can_peer_talk_eval` | unsettled by reading; low.
9. Pulse-light constants copied from base `bind_anomaly_field` differ from GAMMA's | 
   `xrr_patch_anomalies.script` `pa_ensure_assets`, `pa_hit`, `pa_light_dim` | confirmed; cosmetic.

Guide known gaps (not writable by E → closeout (f)): H2 → `peer_world_actions.md`; H3 →
`world_sync_creatures.md`; H6 → `gamma/mods/immersive_sleep.md`; H7/M2 → `quest_task_sync.md`.

Already recorded elsewhere, no new row: the host-side avatar `is_enemy` / `ignore_enemy_by_overrides`
hand-rolled `relation >= 2` answer (`guides/player_sync.md` known gaps, "Literal player ids").

## Contradictions (doc-says / code-does)

See `contradictions_E.md` § vanilla_substitution_audit: E-VS1 (engine doc), E-VS2..E-VS4 (source stale), E-VS5 (unsettled, M7).

## Tested / untested

- The audit itself ran nothing in-game; every finding is from reading. `distance_to_barrier` is the only
  site it calls "verified in-game".
- This check ran nothing; all statuses are from reading the tree. The GONE verdicts rest on code shape,
  not an in-game run.

## Inbound links (outside `docs/plans/docs_cleanup/` and `docs/audits/`)

- `docs/README.md` (audits table row) — removed by close-out with the audits section.
- `docs/plans/docs_cleanup_scope.md` (inventory row; §6 E row) — the scope doc itself, no repoint.
- No guide, engine doc, memory note, `.claude/` command or code file links it (`git grep`). The
  `.claude/worktrees/*/docs/README.md` hits are other sessions' checkouts, not links to repoint.
