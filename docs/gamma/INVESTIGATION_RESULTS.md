# GAMMA compatibility — broad investigation results

Generated 2026-07-02. Method and verdict vocabulary: `INVESTIGATION_GUIDE.md`; hook ground truth: `HOOK_SURFACE.md`.
Source of truth for the mod set: active MO2 profile `D:\GAMMA\profiles\G.A.M.M.A\modlist.txt` — **577 enabled mods** (matches the installer's `modpack_data\modlist.txt` up to whitespace + 1 mod). All mods resolved to `D:\GAMMA\mods\<name>\`; GAMMA's `modpack_patches\gamedata\` overlay was checked for supersession of every flagged file (only `scopeRadii.script`, `xr_combat_ignore.script`, `sim_squad_scripted.script` supersede anything flagged).

Inventory + verdicts only — no fixes proposed here.

## Summary

| Verdict | Count |
| --- | --- |
| BLOCKER-CANDIDATE | 4 |
| REVIEW | 142 |
| VERIFY | 169 |
| SAFE | 262 |
| **Total** | **577** |

(VERIFY counts nine near-identical weapon-reanimation mods collapsed into one table row; see "Row accounting" at the end.)

Headline findings:

1. **The deployment model is the first blocker, not any single mod.** MO2's USVFS makes enabled-mod files shadow loose files in the real game dir. xrRazom's loose-deploy strategy lost its Tier 1 overrides under GAMMA: MCM ships `ui_main_menu.script` (Host/Join UI + `PendingError()` polling silently vanish), Tasks QoL Pack ships `tasks_stash.script` and GAMMA Quests Rebalance ships `tasks_pump_station_defense.script` (the last two overrides are since deleted from xrRazom, so GAMMA's copies apply). xrRazom must deploy as a top-priority MO2 mod, and `ui_main_menu.script` must be rebased onto MCM's copy.
2. **Engine parity is a non-issue.** Our fork *is* themrdemonized's Anomaly Modded Exes fork (merge-base 2026-04-13); DLTX and DXML are present; the highest version gate any enabled GAMMA mod requires is 20250422. No engine-level BLOCKER found.
3. **Config fingerprint is viable.** Nothing in GAMMA generates machine-local ltx that lands in pSettings; two identically-installed copies will produce the same CRC32.
4. **The dominant REVIEW class is peer-side execution of NPC hit/death/use callbacks and script-driven `alife():create` world mutation** — both escape the C++ mirror scheme-suppression cut (which only severs binder update + planner). ~60 mods land in REVIEW on exactly these two grounds.
5. **GAMMA's craft/repair/parts economy collides with our Tier 2 patches everywhere**: `trade_manager.update` is monkey-patched by a shared `trader_autoinject.script` shipped by 9+ mods; `item_parts.func_disassembly`, `item_cooking.UICook.OnCook`, `item_repair.UIRepair.OnRepair`, `ui_workshop.*`, `inventory_upgrades.question_repair_item` are each re-patched or module-replaced by multiple mods. Chain-order (who wraps whom) is the recurring open question, plus several full-module replacements our runtime patches must land on (`ui_inventory` ×4, `utils_ui` ×2, `itms_manager` ×3, `death_manager` ×3, `dialogs`, `xr_conditions` ×2, `xr_effects` ×2, `gameplay_disguise` ×2, `xr_meet` ×2, `ui_sleep_dialog` ×2).

## Cross-cutting answers

### Q1 — Deployment / VFS collision order

On a same-relpath collision, **the enabled GAMMA mod (virtualized via USVFS) wins over loose files in the real game dir**. MO2 2.5.2, `gamePath=D:\Anomaly`, active profile `G.A.M.M.A`; executables launch the *real* `bin\*.exe`, so exes are outside the VFS — whichever exe was copied to disk last runs (plain overwrite race, favourable: our exes can simply replace GAMMA's `modpack_patches\bin\`). No `fsgame.ltx` override anywhere in GAMMA — stock loose-over-db precedence holds. Concrete Tier 1 shadowing found:

- `ui_main_menu.script` ← `109- MCM Mod Configuration Menu - RavenAscendant` (enabled) — **our override is shadowed**.
- `tasks_stash.script` ← `463- Tasks QoL Pack - Serious` (enabled, high priority) — was shadowed; xrRazom's copy is now deleted, so GAMMA's applies.
- `tasks_pump_station_defense.script` ← `G.A.M.M.A. Quests Rebalance` — was shadowed; xrRazom's copy is now deleted, so GAMMA's applies.
- xrRazom's `xrr_*.script` files have unique names — merged unshadowed.

Open: USVFS "virtual shadows real" asserted from MO2 semantics, not tested in-game (test: launch GAMMA through MO2 with xrRazom loose files — no Host/Join UI ⇒ confirmed); `D:\Anomaly` real gamedata contents unverified. Fix direction (out of scope): deploy xrRazom gamedata as a top-priority MO2 mod and rebase the three Tier 1 files onto GAMMA's winning copies.

### Q2 — Engine parity

**No BLOCKER.** The xrRazom engine is a direct descendant of themrdemonized's Anomaly Modded Exes (repo branch `all-in-one-vs2022-wpo`, merge-base `591b6f2b` = upstream 2026-04-13). DLTX: present (`src\xrCore\Xr_ini.cpp`). DXML/`on_xml_read`: present (`src\xrXMLParser\xrXMLParser.cpp:143`, `src\xrGame\ScriptXMLInit.cpp:55`); ~40 `modxml_*.script` consumers in GAMMA all satisfied. Explicit `get_modded_exes_version()` gates found in GAMMA mods top out at **20250422** (enabled; Weapon Cover Tilt fire-bone feature) / 20250908 (disabled Alife Plus) — both far below our 20260413 base. Residual: GAMMA's companion script set (`modpack_patches\gamedata\scripts\`) has 2 files ours lacks (`options_modded_exes_wallmarks.script`, `sim_squad_scripted.script`) — decide which companion-script set deploys and open the Modded Exes options menu once in-game as a smoke test.

### Q3 — Config fingerprint viability

**Achievable.** The fingerprint hashes pSettings only (sorted section/key/value walk, `xrr_net_handshake.cpp:88-118`). GAMMA's runtime-written ltx (`ubgl_no_3db_settings_cache.ltx`, `laser_settings_user.ltx`, `ini_file_ex:save()` users) all land at `$game_config$` root *outside* the system.ltx include tree and the DLTX `mod_system_*` wildcard — never merged into pSettings. MCM's `axr_options.ltx` and `modpack_patches\appdata\*` are appdata, not hashed. Breakers: mod-set/load-order divergence (by design), any future mod runtime-writing a `mod_system_*.ltx` (none today), divergent MO2 `overwrite\` accumulation. Open: audit `ini_file_ex:save()` callers writing under included paths (none found in sample).

### Q4 — Mirror scheme-suppression audit (the AI-mod yardstick)

Authoritative cut: `CGameObject::shedule_Update` (`GameObject.cpp:1101`) skips `CScriptBinder::shedule_Update` for mirrors/dummies ⇒ `xr_logic` never initializes, schemes never activate, `npc_on_update` never fires. Plus `CCustomMonster::UpdateCL:363`, `ai_stalker.cpp` planner/sight cuts (:1019/:1263/:1393), 88 guard uses across 40 engine files, ~60 legacy Lua NOPs in `xrr_patch_client.script`, and proxies have no binder at all.

**Gaps (what DOES execute on mirrors/proxies):** `motivator_binder:net_spawn` (unguarded — `db.add_obj`, `npc_on_net_spawn` fires); engine callbacks registered there (`npc_on_hit/death/use/hear`, item take/drop); `_G.CNPCBeforeLookAtActor` (called before the mirror cut, `ai_stalker.cpp:1355`); `actor_on_update` sweeps over `db.storage`/`level.iterate_nearest`; `CreateTimeEvent` loops; host-side proxies nil-index `db.storage[id].<field>` sweeps (proven crash class — the `xrr_patch_meet` fix). AI-mod verdicts in the table below are judged against exactly this yardstick.

### Q5 — DRX version drift

**No drift.** Every `dialogs.drx_sl_*` (5), `xr_effects.drx_sl_*` (3), and `axr_task_manager.drx_sl_*`/trigger function `xrr_patch_quest_drx.script` expects exists with compatible shape in GAMMA (`222- Warfare A Life overhaul - Vintar0\...\dialogs.script`, `G.A.M.M.A. Quests Rebalance\...\xr_effects.script`; no GAMMA mod ships `axr_task_manager.script` — base copy live; `463- Tasks QoL Pack` only additively patches `get_first_available_task`). Minor follow-ups: non-DRX divergence of the two GAMMA `dialogs.script` copies; Tasks QoL's `npc:id()`-keyed pstor cache is an id-space desync candidate (per-mod row); repo-internal ordering of `xrr_patch_client.script:317` NOP vs `xrr_patch_quest_drx.apply()`.

## Verdict tables

### BLOCKER-CANDIDATE (4)

| Mod | Category | Verdict | Colliding files/functions | Rationale / follow-up |
| --- | --- | --- | --- | --- |
| 109- MCM Mod Configuration Menu - RavenAscendant | UI core | BLOCKER-CANDIDATE | `ui_main_menu.script` (Tier 1 same-name) | Shadows our Host/Join UI + `PendingError()` polling under USVFS; rebase our override onto MCM's copy |
| 463- Tasks QoL Pack - Serious | Quests | BLOCKER-CANDIDATE | `tasks_stash.script` (Tier 1 same-name); `monkey_axr_task_manager.script`, `monkey_news_manager.script` | Our stash-task override is deleted, so this copy applies; also ~15 new task types (quest_serialize coverage) + `npc:id()`-keyed pstor task cache (id-space desync candidate) |
| G.A.M.M.A. Quests Rebalance | Quests | BLOCKER-CANDIDATE | `tasks_pump_station_defense.script` (Tier 1 same-name); full `xr_effects.script` override (our 16 patched fns present) | Our defense-mission override is deleted, so this copy applies; xr_effects drift looks OK but rebase check needed |
| 338- Soulslike Gamemode - Jabbers | Custom gamemode | BLOCKER-CANDIDATE | `soulslike.script` (`actor_on_before_death` interception, save/load_state), `soulslike_scenarios.script` (mass `alife_create`, patches `treasure_manager.box_in_same_map`) | Replaces actor death/respawn with per-client scripted scenarios + world spawns — f
### REVIEW

| Mod | Category | Verdict | Colliding files/functions | Rationale / follow-up |
| --- | --- | --- | --- | --- |
| Maybelline's Restore XCV phantoms | Custom mechanic (psi) | REVIEW | `xcv_phantoms_fix.script` → `xcv_phantoms.actor_on_update` alife squad spawn/release | actor_on_update spawns/releases phantom alife squads — runs on peer too → peer-local squads outside sync domains |
| Oleh's Tasks Crash Fixes | Quests | REVIEW | `tasks_measure.script` → `xr_conditions.validate_measure_task`, `xr_effects.setup_measure_task`, `task_functor.general_measure` | Quest-domain functor patches; measure-task type — confirm xrr_quest_serialize covers it |
| Scrunkly's Collection of Mods | Quests/tasks | REVIEW | `tasks_guide.script`, `task_status_functor.script` | New task types + escort mechanic — quest_serialize coverage and host-authority of money/squad flow open |
| 478- Custom iTheon's PDA Taskboard - lizzardman | UI/quests | REVIEW | `pda_taskboard.script` → `task_manager:give_task`, `axr_task_manager.generate_available_tasks` | Settled: the accept replicates — a peer's board fetches availability from the host and the accept sends the row's real npc id (xrRazom's general off-dialog availability and accept + `xrr_patch_pda_taskboard`); verified in-game. See [mods/pda_taskboard.md](mods/pda_taskboard.md). |
| G.A.M.M.A. Accurate Defense Values | UI | REVIEW | full `ui_inventory.script` (Tier 2 module) | Full-file replacement of a module xrr_patch_currency patches; class present — verify our runtime patch lands on this version |
| Oleh's Miscellaneous Sound Improvements | Sounds+scripts | REVIEW | `zz_item_repair_sounds_oleh.script` → `item_repair.UIRepair.OnRepair` (exact xrr_patch_workshop target); `ui_inventory.UIInventory.LMode_TakeAll/PutAll` | Settled for `OnRepair`: `xrr_patch_workshop` does not wrap it (re-binds the button, resolves the method at click time). `LMode_TakeAll/PutAll` not re-checked. |
| Oleh's Extended MovementSFX | Sounds+scripts | REVIEW | `z_npc_footsteps.script` → overwrites `xr_motivator.motivator_binder.net_spawn` wholesale (no chaining) | Copied-vanilla net_spawn replacement runs on peer mirror binders and stomps other net_spawn patches |
| G.A.M.M.A. Guns Have No Condition | Mechanics/UI | REVIEW | full `utils_ui.script` (`Check_TradeMode` present :1141) + `ui_item.script` | Full-file replacement of a patched module — verify our Check_TradeMode wrap lands |
| 417- New Extensible RF Sources - Catspaw | Items/devices | REVIEW | `z_rftip_note_spawner.script` wraps `death_manager.spawn_cosmetics` + `alife_create_item` into corpses | NPC-death loot injection — must be host-only (peer mirror deaths must not double-spawn) |
| 447- FDDA Redone - lizzardman | Animations/items | REVIEW | `zzzz_liz_fdda_redone_ui_inventory.script` → `ui_inventory.UIInventory.Action_Equip/UnEquip/Drop/On_CC_DragDrop` | Anim-gates equip/drop/use — confirm those paths still traverse the callbacks our sync rides |
| 287- G.A.M.M.A. Massive Text Overhaul Project | Text | REVIEW | full `txr_routes.script` (Tier 4 target `list_map` :1321) + `ui_pda_encyclopedia_tab.script` | Replaces two patched-module files — verify xrr_patch_routes/encyclopedia land on these versions |
| 290- Atmospherics Shaders Weathers and Reshade - Hippobot | Shaders/weather | REVIEW | full `visual_memory_manager.script` + `npc_on_before_hit` registration | Hit callbacks execute on mirrors; NPC-vision tweak could diverge from host outcomes; SSFX engine check |
| G.A.M.M.A. Vices are free | Dialog/mechanic | REVIEW | full `xr_conditions.script` (Tier 3 module; our targets present) + `bind_awr.script` | Full replacement of xr_conditions — verify base matches our patches; AWR world-object use outside interactable sync |
| G.A.M.M.A. AI Rework | AI | REVIEW | full `xr_conditions.script`; `xr_danger.script` (`npc_on_update`/`npc_on_death_callback`); `schemes_ai_gamma.script` (`npc_on_hit_callback`) | Tier 3 module replaced + NPC hit/death callbacks execute on mirrors per yardstick |
| xcvb's Guards Spawner | Warfare/spawning | REVIEW | `guards_spawner.script`, `emission_guard_patch.script` (`squad_on_update`, squad spawning) | Timer-driven squad spawning; peer-side fire = double-spawn outside host authority |
| Wildkins's Ammo Parts on Hover | UI/UX | REVIEW | full `itms_manager.script` (Tier 2 module; our targets present) | Verify semantics match xrr_patch_client/xrr_patch_activatables |
| 471- Craft From Stashes - tetrider | Custom mechanics | REVIEW | wraps `ui_workshop.UIWorkshopCraft.Craft`, `UIWorkshopRepair.Repair`, `item_repair.UIRepair.*`, `item_cooking.UICook.*` | Chain order settled: `xrr_patch_workshop` wraps none of these methods (it re-binds the buttons and resolves the method at click time). Open: consumes items from stash containers (container-sync path). |
| Serious Workshop optimization | UI/custom | REVIEW | full `ui_workshop.script` + re-patches `Craft`/`Repair` | Settled: its `ui_workshop.script` keeps the `InitCallBacks` and button names `xrr_patch_workshop` re-binds (`button_craft`, `button_repair`, `button_upgrade`), and the patch resolves `Craft` / `Repair` at click time, so its re-patches run. |
| SixSloth's & Veerserif's Hideout Furnitures 2.2.1 GAMMA patch | Custom mechanics | REVIEW | `ui_furniture_workshop.script` (`alife():create`), `zzz_workshop_return_items.script` (`ui_workshop.UIWorkshop.Close` patch) | Player-placed furniture spawns world objects outside sync domains; peer placement won't replicate |
| Momopate's Loot Stabilizer | Custom mechanics | REVIEW | `momopate_savescummer_v2.script` wraps `death_manager.create_release_item/create_item/try_spawn_ammo/spawn_cosmetics/set_weapon_drop_condition` | death_manager Tier 2 chain; corpse-loot generation must stay host-authoritative (seeded regen on peer would duplicate/diverge) |
| 330- Personal Adjustable Waypoint - Catspaw | Quests/UI | REVIEW | `tasks_placeable_waypoints.script` (`task_functor.waypoint_*`, npc/monster death callbacks, `alife():create`), `ui_paw_reticle.script` | Settled: moot in co-op. PAW is switched off in every session (`xrr_patch_paw.script` `switch_off_in_session` unregisters all its callbacks, death callbacks and reticle included); its waypoint task is declared local. See [PAW is off in co-op](../guides/coop_ui.md#paw-is-off-in-co-op). |
| ilrathCXV's Meat Spoiling Timer | Custom mechanics | REVIEW | `meat_spoiling.script` (save_state, `alife_create_item("rotten_meat")`, `actor_on_item_take/use`) | Stateful item mutation outside sync domains — host/peer meat state diverges; swap in shared stashes open |
| Garbage Transition Point in Rostok CLOSER | World objects | REVIEW | `lc_custom.script`: `alife():create` level changer on `actor_on_first_update` | Both host and peer independently spawn → duplicate/unsynced level-changer server object |
| G_FLAT's Individualy Recruitable Companions | Companions | REVIEW | `stalker_cloning_utility.script` (alife NPC cloning), `individually_recruitable_companions.script` → `dialogs_axr_companion.become_actor_companion` | Settled: `xrr_patch_individually_recruitable_companions.script` forwards a peer's recruit to the host, which clones and recruits; verified from a peer (`SUPPORT_STATUS.md`). |
| G_FLAT's and Grok's Hunting Kit Rework | Custom mechanics | REVIEW | `ui_mutant_loot.script` override (`monster_on_actor_use_callback`, `monster_on_loot_init`, `alife_create_item`) | Use-callback fires on peer for mirror monsters; loot grant must be host-authoritative or duplicates |
| Fermuto's Part Disassembly Fix | Custom mechanics | REVIEW | full `item_parts.script` (Tier 2; `evaluate_parts` :465 / `func_disassembly` :72 present) | Verify signatures/semantics match xrr_patch_client assumptions |
| Darkasleif's Stop Selling Documents | Dialogs | REVIEW | full `dialogs.script` (2705 lines) | Our heaviest Tier 2/3 patch surface — verify every patched `dialogs.*` target exists in this copy + deployment-order winner |
| Darkasleif's Cars Fixes | Custom mechanics | REVIEW | `LevelChangeCars.script` (`actor_on_attach/detach_vehicle`, level-change persistence) | Settled: vehicles are synced ([vehicle_sync.md](../guides/vehicle_sync.md)); `xrr_patch_level_change_cars.script` puts every machine out of its car before a level change, so no car is carried on GAMMA; verified on GAMMA. |
| Cypret's SafeSpawn | Custom mechanics | REVIEW | `safespawn.script`: NPC relocation on `actor_on_first_update`/`on_level_changing` | Force-teleports NPCs at spawn — on a peer this moves mirrors/server objects the peer doesn't own |
| Anomaly 1.5.2 fixes | Fixes/quests | REVIEW | full `task_functor.script` — `spy_task_target_functor` **absent** | Patched-module override lacking our patch target → nil-target drift for xrr_patch_client's wrap |
| G.A.M.M.A. ZCP 1.4 Balanced Spawns | Spawn/warfare | REVIEW | full `pda.script`, `ui_mm_faction_select.script`, `sim_board.script`, `smart_terrain.script`, `sim_squad_scripted.script` (superseded by modpack_patches), `bind_anomaly_field.script` + alife():create | Multiple patched modules replaced (targets present) + core alife spawn rewrite (Tier 6 squad-spawn domain). Peer first run: the spawn half of `game_setup`'s `item_removal_done` block is muted (`try_spawn_world_item`), the release half is not — its releases are refused, and `treasure_manager.release_stash_by_id` drops the peer's own stash-cache entries for the boxes it lists. `bar_medic_remove_stuff` and `darkscape_remove_physics_objects` also run on every peer world entry, unmuted. |
| G.A.M.M.A. Vehicles in Darkscape | World spawn | REVIEW | `grok_vehicles_spawner.script` (alife():create vehicles) | Settled: the spawner is muted on a peer (`xrr_patch_peer_world_init.script`), peers get the cars as world rows, and driving is synced ([vehicle_sync.md](../guides/vehicle_sync.md)); fuel, script repairs and stationary guns are not. |
| G.A.M.M.A. Snipers Remover | Spawn/AI | REVIEW | `grok_sniper_remover.script` — iterates `db.OnlineStalkers` + `alife():release(se)` | Settled: the B4 host-ownership gate refuses the peer's releases. The sweep itself is muted on a peer by a row in `xrr_patch_peer_world_init.script` †. |
| G.A.M.M.A. Rostok Mutant Arena Remover | World interaction | REVIEW | `z_ph_door_bar_arena_remover.script` re-patches `ph_door.try_to_open/close_door` | Same functions xrr_patch_activatables wraps — chain/order test |
| G.A.M.M.A. No NPC Friendly Fire | AI/relations | REVIEW | `grok_no_npc_friendly_fire.script` — `npc_on_before_hit` zeroes `shit.power` + `set_relation` | Before-hit runs on mirrors; interacts with relation sync + relayed-hit SHit power |
| G.A.M.M.A. Light Sources Spawner | World objects | REVIEW | `bind_light_furniture.script` (custom binder) | New stateful world binder outside sync domains — interactable/toggleable (desync) or ambient-only? |
| G.A.M.M.A. Disguise does not remove patches | Mechanics | REVIEW | full `gameplay_disguise.script` (`hud_update` present :1236) | Confirm xrr_patch_disguise wrap lands on the winning copy |
| G.A.M.M.A. Books Pass Time | Mechanics | REVIEW | `Wait.script` — `level.change_game_time` on item use | Peer-side time advance outside the sleep/anabiotic path we patch → game-time desync (Tier 6) |
| G.A.M.M.A. Additional Storylines fixes | Quests/AI | REVIEW | `grok_additional_storyline_npc_invincible.script` — `npc_on_before_hit` invulnerability | Before-hit nulling executes on mirrors; verify relayed-hit path applies invincibility on both sides |
| G.A.M.M.A. Weapon Pack | Weapons | REVIEW | `trader_autoinject.script` (`alife_create_item` via `trade_manager.update` wrap), `close_combat_weapons_launchers.script` (npc net_spawn/death callbacks), `z_parts_inject.script` | Trader restock must be host-only (trade domain); net_spawn bookkeeping fires on mirrors |
| G.A.M.M.A. Sleep Balance | Mechanics | REVIEW | full `ui_sleep_dialog.script` (`dream_callback` :331) | Tier 4 patched module replaced — confirm `dream_callback`/`dream_callback2` signatures match xrr_patch_weather wraps |
| G.A.M.M.A. Skill System Balance | Mechanics | REVIEW | `haru_skills.script` — `monster_on_before_hit`/`actor_on_before_hit` damage scaling, `monster_on_loot_init` | Before-hit scaling executes peer-side on mirrors and feeds relayed SHit — double-apply/divergence risk |
| G.A.M.M.A. Radiation Dynamic Areas | World mechanics | REVIEW | `gamma_dynamic_radiation_areas_from_arzsi.script` — spawns radiation fields, dynamic state | Stateful world radiation outside sync domains — host-only spawn + actor-local computation, or shared drifting state? |
| G.A.M.M.A. Psy rework | Custom mechanics | REVIEW | `arszi_psy.script` — `on_enemy_eval` registration; actor psy state | `on_enemy_eval` sits in the enemy-eval chain we patch via `xr_combat_ignore.is_enemy`; runs independently on both machines |
| G.A.M.M.A. Agroprom Underground Transition Randomizer | World mechanics | REVIEW | `agroprom_underground_transition_randomizer.script` | Random pick per-machine (host/peer disagree on level-changer target) or persisted host-side? |
| G.A.M.M.A. Agroprom Underground Remake | World mechanics | REVIEW | `agroprom_drugkit_spawner_gamma.script` (`alife():create`) + bundled randomizer | Script-side item spawner runs on whichever machine executes it — duplicate/peer-side spawn |
| G.A.M.M.A. Close Quarter Combat | AI/combat | REVIEW | `grok_bo.script` — `npc_on_before_hit`/`monster_on_before_hit` | Hit-time damage modifiers fire on peer mirrors — verify vs host-authoritative hit relay |
| G.A.M.M.A. Better Quick Release System | Custom mechanics | REVIEW | full `item_backpack.script` (`alife():create`) | Dynamic backpack-stash creation — inside our world-object/container sync domain or not? |
| G.A.M.M.A. UI | UI/UX rework | REVIEW | full `utils_ui.script` (:1061), `ui_inventory.script` (:140, wraps `pick_section_from_condlist`), `item_cooking.script` (:521), `item_repair_override.script`, `axr_companions.script` | All our targets survive, but four Tier 2 modules wholesale replaced — per-module compat note + load-order check |
| G.A.M.M.A. Artefacts Reinvention | Custom mechanics (artifacts) | REVIEW | full `ui_workshop.script` (targets :2111/:815 present); `grok_artefacts_random_spawner.script`, `grok_artefact_despawner.script`, `item_artefact.script` | Artifact spawn/despawn/condition scripts run per-machine against our artifact sync domain |
| G.A.M.M.A. Starter items are not broken | Items / Tier 2 host | REVIEW | full `itms_manager.script` (`new_game_equippment` :691) | Tier 2 module wholesale replaced; verify our patch applies to it |
| G.A.M.M.A. Rare Stashes Balance | Custom mechanics (stashes) | REVIEW | full `treasure_manager.script` (+`alife():create`), `grok_stashes_on_corpses.script`, `simulation_objects.script` | Stash generation on corpse spawn is script-side world mutation — created host-only or both? |
| G.A.M.M.A. NPC Loot Claim Remade | Custom mechanics (NPC) | REVIEW | `grok_loot_claim.script` — npc/monster death callbacks + save/load_state | Death callbacks execute on mirrors; loot-claim state is world/NPC-shared outside sync domains |
| G.A.M.M.A. Lottery Rebalance | Quests/dialogs | REVIEW | `dialogs_mlr.script` override — direct `alife():create` reward functors | Dialog reward spawns bypass the `mlr_utils.spawn_item`/`xr_effects.spawn_*` wrappers we patch — host-authority gap |
| G.A.M.M.A. Killing Friends Reduces Goodwill | Relations | REVIEW | `grok_killing_friends_reduces_goodwill.script` — `npc_on_death_callback` → `game_relations.change_factions_community_num` | Relations are host-authoritative; death callback fires on peer for mirrors → potential double application |
| G.A.M.M.A. Economy | Economy rework | REVIEW | full `death_manager.script` (`decide_items_to_keep` :368), `game_statistics.script` (death/achievement callbacks), `xrs_rnd_npc_loadout.script`, ~10 trader-inject scripts | Tier 2 death-loot target replaced (survives); callbacks run on mirrors; loadout gen vs mirror-inventory sync |
| G.A.M.M.A. Dynamic Tasks Balance | Quests | REVIEW | `tasks_assault.script` override | Verify assault-task functor shapes covered by xrr_quest_serialize / axr_task_manager assumptions |
| G.A.M.M.A. Cooking Overhaul | Custom mechanics / Tier 4 host | REVIEW | full `bind_campfire.script` (functions survive), `campfire_placeable.script` (`alife():create`) | Tier 4 activatables module replaced (verify signatures); player-placed campfires = new world objects |
| G.A.M.M.A. Arti Recipes Overhaul | Economy/craft | REVIEW | `inventory_upgrades_mp.script` redefines `inventory_upgrades.question_repair_item` (:32); `trader_autoinject.script` wraps `trade_manager.update` | Two direct collisions on our Tier 2 targets — chain order must be established |
| 480- Squad Filler - xcvb | World/NPC mechanic | REVIEW | `squads_filler.script` — `actor_on_update` + `squad:add_squad_member` on offline squads | actor_on_update sweep mutating squads also runs on the peer → peer-side world mutation |
| 470- Gadgets for Hideout Furniture - DoktorDauerfeuer | Custom mechanics | REVIEW | `bind_alarm_system.script`, `bind_artifact_harvester.script`, `bind_trading_computer.script`, `weapon_showcase.script` (`alife():create`) | Placeable stateful furniture binders spawning objects — outside sync domains |
| 468- Inventory Antifreeze - Demonized | UI perf | REVIEW | rewrites ~18 `utils_ui.UICellContainer.*` methods | Heavy rewire of a Tier 2 module (deferred cell display); our target untouched — check trade/container UI timing |
| 458- Repair Notifications - SaloEater | Custom mechanics (parts) | REVIEW | `zzz_dit_repair_notifications.script` overwrites `item_parts.func_disassembly` | Exact Tier 2 target of xrr_patch_client; chain-order test (triple-wrapped with 393) |
| 453- Items Model Drop After Usage - Kute | Cosmetic mechanic | REVIEW | `model_dropper_mcm.script` — `alife():create` + CreateTimeEvent | Peer-side cosmetic object spawns the host never sees (minor desync) |
| 451- Ashot and Yar Special Delivery Quest | Quest | REVIEW | `aysd.script` — new `task_functor.*`, `xr_effects.reward_*`, `dialogs.relocate_money` | New questline riding patched task/dialog surface; quest_serialize + money-reward sync coverage |
| 450- Useful Idiots - bellyillish | AI (companions) | REVIEW | `a_idiots_mdata.script`, `illish/patches/axr_companions.lua`, `illish/patches/xr_combat.lua`; npc net_spawn/hit/hear/item callbacks | Companion AI overhaul: NPC-side callbacks execute on mirrors/proxies (mirror-brain risk) |
| 448- New Player Experience - strangerism | Quest/tutorial | REVIEW | `npe_actions.script` (`task_functor.npe_*`), `npe_director.script`/`npe_execution.script` (CreateTimeEvent sequences) | Scripted tutorial director + new task functors; co-op behaviour of forced sequences unassessed |
| 413- Milspec PDA - Catspaw | UI/PDA rework | REVIEW | `zzzzzz_ui_pda_npc_tab_mpdaprogressive.script` (`ui_pda_npc_tab.use_view`), `ish_kill_tracker.script` (npc death/use callbacks) | Patches the Tier 4 module xrr_patch_pda patches; kill-tracker callbacks fire for mirrors on peer |
| 403- New Tasks - iTheon | Quests | REVIEW | 15+ `tasks_*.script` modules (some `alife():create`), `z_nta_xr_effects.script`, `z_nta_xr_conditions.script` | New task-table shapes vs xrr_quest_serialize; task-driven spawns need host-authority check |
| 399- Tosox Mini Mods Repo - Tosox | Fix pack | REVIEW | `z_companions_dont_blow_disguises.script` (`gameplay_disguise.*`), `z_task_marker_delivery_fix.script` (DRX task functors) | Patches a module we patch (different fn, chain likely OK) + DRX-adjacent functors |
| 393- Disassembly Item Tweaks - Asshall | Custom mechanics (parts) | REVIEW | `zzz_dit.script` — overwrites `item_parts.func_disassembly` | Exact Tier 2 target; chain/overwrite-order test (stacks with 458) |
| 390- Workshop Parts Inventory - strangerism | Custom mechanics (crafting) | REVIEW | `zone_keeper.script`, `zzz_zone_keeper_mp.script` | Crafting pulls parts from workshop/player stashes, bypassing the actor-inventory path our container/trade sync rides |
| 374- Stealth Kill Detection Fix - Catspaw | AI | REVIEW | `stealth_kill_detection.script` — `npc_on_death_callback`, `npc_on_silent_kill_callback` | Death callbacks execute on peer for mirror deaths — double-execution of detection/alert effects |
| 349- Hideout Furniture Expansion - Maid & HarukaSai | Custom mechanics | REVIEW | `meat_spoiling.script` (`alife_create_item` into containers), `ui_stove_furniture.script` (`alife_create` storage boxes), `rax_icon_layers.script` (utils_ui wraps, chain-safe) | Script-spawned containers/items run on whichever client executes them — duplicate-spawn/desync |
| 332- QoL Patch to RF Receiver Hidden Packages - Cookbook | Custom mechanics | REVIEW | `TB_RF_Receiver_Packages.script` (`alife_create` packages + squads, relation timers) | Script-driven spawns and relation changes execute on whichever client runs them |
| 329- Fair Fast Travel 2.7+ - Catspaw | Custom mechanics | REVIEW | `game_fast_travel.script` (`alife_create` zones, companion teleport, time skip), `game_backpack_travel.script` | Travel settled: `xrr_patch_fasttravel.script` (gathered party, the initiator's move drags everyone, time cost applied once on the host). Open: first-run zone spawning is unmuted on a peer — `spawn_fast_travel_zones` runs every peer world entry and its creates are refused; the peer's `spawned_travel_zones` stays empty, so zone-restricted travel origins may be refused on a peer (`docs/plans/code_issues_to_revalidate.md`). |
| 327- Semi Radiant AI - xcvb | AI | REVIEW | `xr_cond_snipers_add.script` (additive xr_conditions) | Additive-only (no name collisions); radiant logic is host-side condlist — needs the standard AI-mod compat note |
| 301- Immersive Skinning - Utjan | Custom mechanic (mutant loot) | REVIEW | `immersive_skinning.script` → replaces `ui_mutant_loot.UIMutantLoot.Loot`, `actor_on_net_destroy` bone hook | In-field skinning bypasses the loot UI flow — confirm corpse-loot transfer still hits container sync |
| 295- Descriptive Stash Coordinates - Aoldri | Quest/UI tweak | REVIEW | replaces `news_manager.send_treasure` (no chaining) | Verify stash-task sync doesn't depend on vanilla send_treasure order (xrRazom no longer overrides `tasks_stash.script`) |
| 294- Autolooter - iTheon | Custom mechanic (looting) | REVIEW | `z_auto_looter.script` (calls `item_parts.func_disassembly` + `ui_inventory.GUI` automation); `zzzz_auto_looter_fix_by_kdvfirehawk.script` redefines `item_parts.get_suitable_dtool` | Automated corpse-loot + field disassembly on peer = host-authority question (HOOK_SURFACE flags corpse-looting mods) |
| 293- PDA Taskboard - iTheon | Quest/UI rework | REVIEW | `z_taskboard_overrides.script` → patches `mob_trade.GetTalkingNpc` (exact xrr_patch_quests target) + fakes talk APIs; `ui_pda_taskboard_tab.script` | Settled: in GAMMA 478 shadows both scripts, so 293 is a library (utils + MCM page) and its board never runs; our `GetTalkingNpc` and `get_speaker` wrap the installed originals, so the wrap order no longer matters (`HOOK_SURFACE.md`). See [mods/pda_taskboard.md](mods/pda_taskboard.md). |
| 292- Ithaca M37 Shotgun - Blackgrowl | New weapon + injectors | REVIEW | `trader_autoinject.script` → `trade_manager.update`; `z_parts_inject.script`; `loadouts_injector.script` | trade_manager.update wrap-chain vs our patch; loadout injection needs host-only guard check |
| 288- ACE52 Rifle Replacer - Firebreath | New weapon + injectors | REVIEW | `inventory_upgrades_mp.script` **fully redefines `inventory_upgrades.question_repair_item`** (no chaining) + `ui_inventory.UIInventory:RMode_OnRepair/RMode_RepairYes`; `trader_autoinject.script` | If it loads after xrr_patch_currency it clobbers our repair-currency patch outright — load-order test |
| 281- Axes Remodel and Reanimation - BarryBogs | Weapon anims + UI framework | REVIEW | `custom_functor_autoinject.script` (rewrites `ui_inventory.UIInventory` incl. `__init`); `half_damage.script` (`npc_on_before_hit`) | UIInventory ctor collision with xrr_patch_currency; before-hit executes on mirrors |
| 277- Tommy Gun - Firebreath | New weapon + injectors | REVIEW | `trader_autoinject.script`; `loadouts_injector.script` + new-game loadout inject | Same trade_manager.update chain; loadout injection host-side only |
| 268- VSSK Reanimation and Remodel - BarryBogs | New weapon + injectors | REVIEW | `trader_autoinject.script`; `vks_trade_inject.script` | trade_manager.update wrap-chain vs xrr_patch_client |
| 262- MP412 Rex Reanimation - Aoldri | Weapon anims + patches | REVIEW | `aol_mp412_monkeypatches.script` → replaces `ui_inventory.UIInventory.RMode_UpgradeYes`, `ui_workshop.UIWorkshopUpgrade.Upgrade` | Tier 2 upgrade/economy actions redefined without chaining; host authority for upgrades |
| 255- Coffee in the Zone - sticknou | New consumable + injector | REVIEW | `trader_autoinject.script` → `trade_manager.update` | Chain question; item use itself actor-local |
| 254- Better RF Receiver sound - Coverdrave | Custom mechanic (misnamed) | REVIEW | `TB_RF_Receiver_Packages.script` (full supply-drop mechanic: spawns, actor_on_update loop, save/load_state); `item_radio.script` override | Stateful world mechanic outside sync domains — peer-side spawns/state would desync |
| 248- Night Mutants - xcvb | Mutants/spawn sim | REVIEW | `night_mutants.script` (`actor_on_update`, `squad_on_npc_death`, `server_entity_on_unregister`) | Time-of-day population logic; actor_on_update sweep runs on peer — mutates local alife outside mirror domain |
| 246- Gunslinger Controller Suicide - Demonized | Mutant ability | PATCHED | `gunslinger_controller.script` (479 Voiced Actor Refined's copy wins): actor-local effects while a controller with `get_enemy()` is within 10 m of `db.actor` | Mirrors had no enemy, so the peer never triggered; the AI bulk now carries a monster's enemy (`AI_AIM_TARGET`) for mirror `get_enemy()`. Suicide's `set_health_ex(0)` downs the player in a session; kept as a revivable down, like `arszi_psy`'s psy death |
| 245- Hideout Furniture - Aoldri | Custom mechanic (placeables) | REVIEW | `hf_monkeypatches.script` redefines `ui_inventory.UIInventory:LMode_TakeAll`; `placeable_furniture.script` (alife creates) | Player-spawned world objects/stashes outside world-object sync; Tier 2 ui_inventory touch |
| 234- Dynamic Anomalies Overhaul - Demonized | Custom mechanic (world) | REVIEW | `drx_da_main.script` `alife():create` anomalies; `npc_on_item_take` (×2) | Settled: the lifecycle is host-only (`xrr_patch_drx_da`); verified in-game. See [mods/dynamic_anomalies_overhaul.md](mods/dynamic_anomalies_overhaul.md). |
| 226- Display Campfires on Map - Maid | UI/map | REVIEW | `campfires_on_map_mcm.script:102` patches `bind_campfire.use_campfire` | Direct Tier 4 collision — xrr_patch_activatables wraps `bind_campfire.*`; chain order |
| 225- Placeable Campfires - xcvb | Custom mechanic (world) | REVIEW | `campfire_placeable.script` (`alife():create` campfires) | Player-spawned campfire world objects outside sync + bind_campfire interactable domain |
| 452- Interaction Dot Marks - Catspaw | UI/HUD | REVIEW | `ui_hud_dotmarks.script:6540` npc death/silent-kill callbacks; heavy `db.storage` sweeps | Callbacks + storage sweeps execute on peer mirrors (cosmetic, but needs compat note) |
| 311- NPC Stop Looting Dead Bodies - DTTheGunslinger | AI/loot | REVIEW | full `death_manager.script` (Tier 2; target survives) | Same-file collision with 152 — MO2 priority decides which wins |
| 197- New Storylines (DLTX minimodpack) - Demonized | Quests | REVIEW | `task_functor_hidden_threat.script`, `ah_dialogs.script`, `operacia_monolith.script`/`utils_slht.script` (`alife():create` story spawns) | New questlines with own task functors + story spawns — Tier 3 quest-sync + serialize coverage |
| 196- DLTX Minimodpack - Demonized | Misc bundle | REVIEW | `ui_mutant_loot.script` (`monster_on_actor_use_callback`, loot init); `bind_crow.script` | Changes mutant-looting interaction path our container/loot sync rides |
| 184- Body Health System - Grokitach | Custom mechanic | REVIEW | full `itms_manager.script` (Tier 2; our targets present); `zzz_player_injuries.script` | Injury state actor-local but big itms_manager rewrite needs a compat note |
| 181- Ballistics Overhaul (GBOOBS) - Grokitach | Combat mechanic | REVIEW | `grok_bo.script:569-570` `npc_on_before_hit`/`monster_on_before_hit` | Hit-modification callbacks fire on peer for mirror hits before host relay — double-application risk |
| 176- Encyclopedia Messages Restored - RavenAscendant | UI/encyclopedia | REVIEW | wraps `ui_pda_encyclopedia_tab.unlock_note/unlock_article` | Encyclopedia sync domain — verify chain with xrr_patch_encyclopedia (`enc.set_article`), no double-notify |
| 167- New sorting tabs htsb patch - Bartoche | UI/inventory | REVIEW | full `ui_inventory.script` (Tier 2) | `class "UIInventory"` present; rebase/deployment-order note |
| 166- New sorting tabs - Bartoche | UI/inventory | REVIEW | full `ui_inventory.script` (Tier 2) | Same — our patch must land on Bartoche's copy |
| 161- Improved player and NPCs ranks - mandothreesixtee | Progression | REVIEW | full `game_statistics.script` + `game_achievements.script`; npc death + achievement callbacks | We patch `pda.calculate_rankings`/ride achievement callback; peer-side rank points from mirror deaths = stat desync |
| 160- Military not attacked by duty at Rostok - GhenTuong | AI/relations | REVIEW | `gameplay_peace_zone.script` (`npc_on_before_hit`, `on_enemy_eval`) | Feeds the combat-ignore chain we patch; chain-order + mirror-side eval |
| 159- Extra level transitions - Demonized | World objects | REVIEW | `lc_extra_transitions.script:82` `alife():create` on `actor_on_first_update` | Creates level changers at startup on both sides — peer-local world objects outside mirror map |
| 155- UNISG Trader Fix - Qball | Quests/dialogs | REVIEW | full `dialogs_lostzone.script` (new xr_effects functors) | Addon dialog/task functor surface (Tier 3); host-authority for its task setup |
| 154- RF Receiver Tasks - Tweaki_Breeki | Quests/custom mechanic | REVIEW | `TB_RF_Receiver_Packages.script` (actor_on_update loop, save_state), `item_radio.script` | New stateful package/task mechanic outside sync domains + non-vanilla task shapes vs quest_serialize |
| 152- Configurable loot condition - dph | Loot economy | REVIEW | full `death_manager.script` (Tier 2; target present) | Same-file collision with 311 (priority decides); deployment-order test |
| 149- Upgrades pricing overhaul - KronQ | Craft/repair economy | REVIEW | `inventory_upgrades_mp.script`, `upgrade_rank_pricing.script` (`inventory_upgrades.effect_funct`), `zzzzzzz_repair_modifiers.script` | Tier 2 inventory_upgrades/repair domain — verify our `prereq_functor_a`/`question_repair_item` patches still chain |
| 148- Outfit Drop Chance - arti | Loot/death economy | REVIEW | `outfit_drop_mcm.script` → replaces `death_manager.validate_drop`, adds corpse outfit spawns | Same module as our `decide_items_to_keep` patch; corpse-spawn path must not double-run on peer |
| 147- Streamlined Upgrades - arti | Craft/upgrades | REVIEW | `aaaa_monkeys.script`, `aaaa_streamlined_mp.script`, `kit_binder.script` | Reworks the upgrade tree that `inventory_upgrades.prereq_functor_a` (our target) drives |
| 144- Prefer Best Disassembly Tool - Demonized | Craft QoL | REVIEW | patches `item_parts.get_suitable_dtool`/`GetItemList` | Same module as our item_parts patches — different functions, check chain order |
| 143- Keep Crafting Window Opened - Demonized | Craft UI | REVIEW | `zz_item_cooking_*.script` → `item_cooking.UICook.OnCook`; `zz_item_repair_*.script` → `item_repair.UIRepair.OnRepair`; workshop InitControls | Settled: no collision. `xrr_patch_workshop` patches no craft/repair/cook method; `gate_button` re-binds the buttons after `InitCallBacks` and calls `self[method]` at click time, so this mod's version runs. Verified on a peer (window stays open). |
| 141- Fixed Crafting with Multi-Use Items | Craft fix | REVIEW | `zzz_timsi_ui_workshop.script` → `ui_workshop.UIWorkshopCraft.UpdateItem` | Same class as our `Craft` patch; likely chains fine, confirm load order |
| 140- Weapon Parts Overhaul - arti | Weapon condition mechanic | REVIEW | `arti_jamming.script` (npc/monster before-hit, actor_on_update), `inventory_upgrades_mp.script`, `utils_ui_custom.script`, `wpo_loot.script` | Stateful weapon-condition mechanic in Tier 2 domain; before-hit executes on peer for mirrors |
| 139- Craft and Repair Overhaul - Grokitach | GAMMA core craft/repair | REVIEW | `workshop_tool.script` + config rework of repair/parts flow | Guide names GAMMA's repair/parts rework a direct Tier 2 collision with xrr_patch_workshop/client assumptions |
| 135- Undercover Communications - Banjaji | Disguise | REVIEW | full `gameplay_disguise.script` (our `hud_update` target exists) | Full override of a module we patch; wins same-file conflict vs 123 |
| 134- Weapons Drop on bodies - Jabbers | Loot/death | REVIEW | `keep_guns_on_bodies.script` → patches `death_manager.keep_item` | Same loot pipeline as our patch; verify chain and host-only execution |
| 128- Guide Tasks Fix - RavenAscendant | Quests | REVIEW | full `tasks_guide.script` (save_state, squad death) | Confirm guide tasks flow through the functors we patch and quest_serialize covers its state |
| 126- Companions no headlamps in Stealth - Tweaki_Breeki | NPC scheme | REVIEW | full `sr_light.script` (toggles NPC `device_torch`) | Torch state is a synced xrRazom domain (ITEM_STATE attach + NPC state bulk light) — does peer-side scheme fight mirror torch sync? |
| 124- Nitpickers Modpack - Ishmaeel | QoL bundle | REVIEW | `ish_item_stats.script` → `utils_ui.prepare_stats_table`; `monke_patch_ui.script`, `ish_xr_effects_neu.script`, `ish_fast_transfer.script` | Tier 2 module patched (different fn — chain check) plus many small UI patches |
| 123- Modular Tweaks - Vintar0 | Tweaks bundle | REVIEW | full `gameplay_disguise.script` (shadowed by 135), `xr_meet.script`, `xr_wounded.script` | `xr_meet` full override vs xrr_patch_meet targets — verify names survive |
| 119- HD Glowsticks - r3zy | Item + trader inject | REVIEW | `trader_autoinject.script` → `trade_manager.update` (winning copy; also shipped by 86/87) | Direct collision with xrr_patch_client's wrap — chain-order test |
| 111- Immersive Sleep - tkcrits | Sleep/UI | REVIEW | full `ui_sleep_dialog.script` (targets present) | Full override of a module xrr_patch_weather patches; sleep-flow changes vs our sleep/weather sync |
| 108- Remove dropping weapons from damage - Great_Day | Tweaks | REVIEW | full `actor_effects.script`, `xr_meet.script` (shadowed by 123), `xrs_facer.script` | Second xr_meet override — same xrr_patch_meet target-drift question |
| 87- G36Pack patch - Strogglet15 | Weapon pack patch | REVIEW | `trader_autoinject.script` (shadowed by 119's copy); `g36pack_traderinject.script` | Same trade_manager.update collision; stock injection host-side only |
| 86- G36Pack - Strogglet15 | Weapon pack | REVIEW | `trader_autoinject.script` (shadowed); `g36pack_traderinject.script` | Same collision |
| 62- Stash Overhaul No Loot - Grokitach | Stash mechanics | REVIEW | full `treasure_manager.script` (`alife_create` stash spawns), `grok_stashes_on_corpses.script` (`npc_on_use`) | Stash creation is world-shared state outside sync domains; `npc_on_use` fires on mirrors/proxies |
| 61- Stash Overhaul TBFix - Grokitach | Stash fix | REVIEW | `TB_Remove_Bugged_Stashes.script` (`on_game_load` → `tb_release_bugged`: `treasure_manager.release_stash_by_id` + `safe_release_manager.release`; no creates) | Settled for G.A.M.M.A.: G.A.M.M.A. Rare Stashes Balance overrides the script with an empty file, so it never runs. Outside that profile it is unmuted on a peer: its `alife_object` releases hit the host-ownership refusal and `treasure_manager.release_stash_by_id` drops the peer's own cache entries. |
| 60- Stash Overhaul - Grokitach | Stash mechanics | REVIEW | same files as 62 | One compat note covers both (one wins by priority) |
| 59- Fixes bugged stashes - Tweaki_Breeki | Stash fix | REVIEW | `TB_Remove_Bugged_Stashes.script` (shadowed by 61's winner) | Same peer-side spawn question; settled as for 61 (empty in the G.A.M.M.A. profile). |
| 58- New Stashes Location - Tweaki_Breeki | Stash content | REVIEW | `tb_new_stashes.script` (3× `alife_create`) | Spawns new stash objects locally — peer-side alife divergence |
| 56- Phantoms at low psy health - xcvb | Gameplay/mutants | REVIEW | `xcv_phantoms.script` (`alife_create` phantoms, `monster_on_update`, `on_enemy_eval`, `monster_on_before_hit`) | Spawns real alife mutants client-locally + monster callbacks run on mirrors — desync + double-brain risk |
| 52- Perk-Based Artefacts - Demonized | Custom mechanic | REVIEW | `perk_based_artefacts.script` (before-hit callbacks, `alife_create`, heavy CreateTimeEvent loops) | Artifact perks mutate hit damage and spawn entities — collides with artifact sync + hit-relay; time-event loops run on proxies |
| 51- Tougher important NPCs and companions - hexef | Gameplay/NPC | REVIEW | `hxf_tough_important_npcs.script` (`npc_on_before_hit` scaling) | Does it double-apply across the hit relay (peer scales, host scales again)? |
| 45- Stealth Overhaul - xcvb | AI/stealth | REVIEW | `xr_combat_ignore.script` (same-name as our Tier 2 patch-target module; **modpack_patches copy supersedes, targets `is_enemy`/`ignore_enemy_by_overrides` intact**), `visual_memory_manager.script`, `xr_danger.script` | Our xrr_patch_common wrap must land on the GAMMA-final xr_combat_ignore; vision/danger overrides run hit/hear/death logic on mirrors |
| 19- Horror Overhaul - DesmanMetzger | World events/audio | REVIEW | full `psi_storm_manager.script`, `sr_psy_antenna.script` | Psi-storm world-event state is world-shared, outside our sync domains — desync assessment |
| 15- Voiced Actor - DesmanMetzger | Audio + companions | REVIEW | full `axr_companions.script` (squad_on_update, alife_create), `arszi_psy.script`, `AGDD_voiced_actor.script` (npc/monster death+hit callbacks) | Ships the vanilla companion core our `dialogs_axr_companion` patches call into; callbacks execute on mirrors |
| 11- Preblowout Murder - Ethylia | World events | REVIEW | full `surge_manager.script` (condlist picks, `alife_create`) | Replaces the surge world-event manager wholesale — surge state must be host-authoritative/identical both sides |
| 9- Exo Servomotor Sounds - HarukaSai | Audio script | REVIEW | `z_npc_footsteps.script` — wholesale replacement of `xr_motivator.motivator_binder.net_spawn/net_destroy` | Rewrites the NPC motivator lifecycle our mirror suppression rides; runs NPC-side sound
### VERIFY

| Mod | Category | Verdict | Colliding files/functions | Rationale / follow-up |
| --- | --- | --- | --- | --- |
| Oleh's Package Loot Rework | Item use effect | VERIFY | wraps `itms_manager.use_package_random` (chained) | Confirm spawned items land normally in synced actor inventory |
| SaloEater's Use Package Only Once | QoL | VERIFY | wraps `utils_item.delay_event_timer` (chained) | Item create/release event path — confirm no reorder of our item sync |
| SaloEater's Remember HFE's Stove Slot | QoL | VERIFY | wraps `item_cooking.UICook.CollectValidItems/Close` (chained) | Same module as our OnCook patch, different functions — expect fine |
| Momopate's Barrel Condition Effects Display | Repair/UI | VERIFY | `zzzz_arti_jamming_repairs.script` (barrel `replace_part`) | Field repair changes own-item condition outside item_repair.UIRepair — confirm actor-local |
| G.A.M.M.A. Unjam Reload on the same key | Weapon mechanic | VERIFY | `arti_jamming.script` (actor weapon callbacks only) | Actor-local jam mechanic; confirm nothing NPC-side in-game |
| 437- Weighted NPC Random Loadouts - SD | NPC loadout | VERIFY | `xrs_rnd_npc_loadout.script` override (`se_stalker_on_spawn`) | Confirm peer mirror/proxy spawns don't run divergent loadout gen |
| Oleh's Weapons Sounds Tweaks and Fixes | Sounds | VERIFY | actor-local sound activators outside `xr_sound.set_sound_play` | Confirm ordering fix unaffected |
| G.A.M.M.A. Short Psi Storms | World event | VERIFY | `psi_storm_manager.script` override (duration retune) | Confirm psi-storm/surge timing is host-driven under our weather/world sync |
| 190- Screen Space Shaders - Ascii1457 | Shaders | VERIFY | `bind_anomaly_field.script` override; SSFX suite | Tier 0 check: our fork must carry the SSFX shader/engine hooks; scripts visual/MCM |
| 189- Beef's NVG - theRealBeef | Devices | VERIFY | `item_device.script` override + `actor_on_update` NVG effects | Actor-local NVG rendering; confirm no NPC-side logic |
| 188- Enhanced Shaders - KennShade | Shaders | VERIFY | — | Tier 0 engine-feature dependency check against our fork |
| 465- Laser Settings - Borksy | Weapon visual | VERIFY | `zzz_bas_laser_control.script` (actor callbacks; writes `laser_settings_user.ltx` outside pSettings) | Actor-local laser control; confirm no NPC weapon-laser iteration |
| 472- Dark Signal Amplified Footsteps Extended | Sounds+scripts | VERIFY | `footstep_sounds.script` | Actor-local footstep sound activators |
| 274- Dark Signal Audio Pack - Shrike | Sounds+scripts | VERIFY | `eft_rattle.script` | Actor-local sound activator outside xr_sound |
| 416- Devices of Anomaly Redone - BarryBogs | Devices | VERIFY | `item_device.script` override (not a hook target) | Actor-local device UI/anims; confirm use effects actor-local |
| 410- 3DSS for GAMMA | Scopes | VERIFY | writes `ubgl_no_3db_settings_cache.ltx` (outside pSettings) | Tier 0 engine-feature check (3D scope support — expected present, our fork carries 3DSS edits); scripts actor-local |
| 436- Alpha AKM Reanimation - SeDzhiMol | Animations | VERIFY | — | Confirm HUD anims don't affect proxy/mirror playback |
| 422- Desert Eagle Re-animated | Animations | VERIFY | — | Standard anim check (HUD-only expected) |
| Simpington's Cocaine Animation | Animations | VERIFY | — | Item-use anim vs proxy/mirror animation sets |
| SaloEater's Voiced Actor Gamma Patch | Companions | VERIFY | wraps `axr_companions.*` + `UIWheelCompanion.Order` (chain-safe) | Verify companion-wheel orders on a peer route through our companion sync |
| Trabopap's Field Strip Shows Parts Health | UI | VERIFY | `tpa_patch_repairs.script` → `utils_ui.UICellProperties_item.__init` | Tier 2 module, different member than our patch — chain-safe |
| Teivaz's Gunslinger Exo Animations Port | Animations+script | VERIFY | `enhanced_animations.script` (`alife_create_item` anim dummy) | Actor-local anim system; confirm transient dummy items tolerated by inventory sync |
| Razfarg's Scroll Fix | UI | VERIFY | `utils_ui.UICellContainer.Reset` patch | Different function than ours; chain-safe |
| Momopate's Improved Pulses | Custom mechanics | VERIFY | patches `surge_manager.hit_power`, `bind_anomaly_field.pulse_anomaly_hit`, `psi_storm_manager.*` | Actor-local damage; confirm no divergence of surge state our weather sync replicates |
| Momopate's Detailed Weapon Stats | UI | VERIFY | `utils_ui.prepare_stats_table`, `UIInfoItem.Update` | Different functions than our patch; tooltip-only |
| Grok's and Darkasleif's Armor Exchange | Items/dialog | VERIFY | `grok_armor_trade.script` uses `dialogs.relocate_item_section_from/to_actor` + CreateTimeEvent | Confirm `relocate_item_section_*` is covered by our dialog/trade sync |
| Grok's & Bert's Casings Falling Sounds | Sounds | VERIFY | direct `sound_object:play` on actor fire/footstep | 2D actor-local, expected fine |
| G_FLAT's Unusable Parts Handler | Custom mechanics | VERIFY | `unusable_parts_handler.script` (`actor_on_item_take`, `GUI_on_show`) | Confirm part discard/convert is an actor-local item op our container sync sees |
| G_FLAT's More Measurement Task Maps | Quests | VERIFY | wraps `xr_conditions.validate_measure_task` (chain-safe additive) | — |
| G_FLAT's Gavrilenko Tasks Fix | Quests | VERIFY | `z_gavrilenko_tasks_fix.script` (`GUI_on_show`) | Confirm it doesn't mutate task tables outside the functors quest sync rides |
| G_FLAT's Inventory Anti-Closing | UI | VERIFY | `ui_inventory.UIInventory.On_CC_Mouse1_DB/InitProperties/On_CC_DragDrop` | Tier 2 module, different methods; chain order with xrr_patch_currency |
| FishWings XR Reach Task Script Fix | AI scheme | VERIFY | ships `xr_reach_task.script` (not a hook target) | Scheme rides binder update → inert on mirrors; confirm host-side only |
| Demonized More Dangerous Phantoms | Mutants | VERIFY | patches `phantom_manager.*.net_destroy` | Phantoms are actor-local hallucinations; confirm they never enter mirror/hit sync |
| Darkasleif's Nimble Upgrades Guns | Dialog trade | VERIFY | `NimbleTrade.script` dialog functors | Confirm item/money relocation syncs like other dialog trades |
| Darkasleif's More Vodka Trades | Dialog trade | VERIFY | `dialogs.relocate_item_section_to_actor` | Item-section relocation coverage in dialog/trade sync |
| Asnen's and Grok's Better Cigarettes Animations | Animations | VERIFY | `enhanced_animations.script` (additive) | Actor-local item-use anims; confirm no proxy/mirror anim touch |
| AlphaLion's Reworked Stash Quest and Map Markers | UI/DXML | VERIFY | `modxml_AL_*.script` | DXML map-spot/quest-arrow injection; confirm no map-spot type changes vs MAP_SPOT_DELTA |
| G.A.M.M.A. X10 spawn rebalance | Fix/sound | VERIFY | wraps `sr_psy_antenna.PsyAntenna:update_sound` | Actor-local direct sound activator; confirm actor-local only |
| 479- Voiced Actor Refined - SaloEater | Audio/actor | VERIFY | `agdd_voiced_actor.script` (npc/monster hit+death callbacks), `gunslinger_controller.script` (`monster_on_net_spawn`) | Callbacks fire on mirrors but only trigger actor-local voice/HUD; confirm no shared state |
| G.A.M.M.A. Voiced Actor | Audio/actor | VERIFY | `AGDD_voiced_actor.script` (shadowed by 479) | Same as above |
| G.A.M.M.A. Upgrades Overhaul | Crafting/upgrades | VERIFY | `aaaa_streamlined_mp.script` (rebuilds upgrade trees from ini) | No monkey-patch of our targets found; confirm no generated ltx lands in pSettings |
| G.A.M.M.A. Stealth Crash Fix | AI | VERIFY | full `visual_memory_manager.script` | Engine-called vision exports; host-authoritative combat, confirm no per-NPC Lua state on mirrors |
| G.A.M.M.A. Reliable Animation Settings | Animations | VERIFY | `enhanced_animations.script`, `take_item_anim.script` | Actor-local anim system; shadows Asnen copy per priority |
| G.A.M.M.A. Part Type Fixer | Parts economy | VERIFY | `parts_match_item.script` (read-only) | Confirm no disassembly-path change vs `item_parts.func_disassembly` patch |
| G.A.M.M.A. Fast Transfer fix | UI/inventory | VERIFY | patches `utils_ui.UICellContainer.On_Hover` | Confirm hover-transfer rides the standard move path our container sync hooks |
| G.A.M.M.A. Keybinds fixes | UI | VERIFY | wraps `ui_inventory.UIInventory.__init` (chains) | Verify order vs xrr_patch_currency's ctor patch |
| G.A.M.M.A. Camera reanimation fixes | Animations | VERIFY | `camera_reanim_project.script` | Actor-local camera anims |
| G.A.M.M.A. Alife fixes | Save/load | VERIFY | full `alife_storage_manager.script` | Our Tier 5 save/load_state subscribers + peer_db sidecar ride this module — confirm callback dispatch unchanged |
| G.A.M.M.A. 3D PDA and Headlamp Animations | Animations | VERIFY | `actor_effects.script` override | Actor-local hands/camera effects |
| G.A.M.M.A. No harmonica | Sounds/scheme | VERIFY | `sr_camp.script`, `xr_campfire_point.script` overrides | Scheme edit; inert on mirrors, `use_guitar/use_harmonica` patch untouched — confirm host-side camp behaviour |
| G.A.M.M.A. DNPCAV Crash Fix | UI/fix | VERIFY | wraps `ui_inventory.UIInventory.Action_Move` (guard-only chain) | Verify order vs xrr_patch_currency |
| G.A.M.M.A. Wepl Hit Effects Rework | HUD/effects | VERIFY | `wepl_hit_effect.script` — actor/npc before-hit | Confirm it only reads (no `shit.power` mutation) on mirrors |
| 423- Mossberg 590 Reanimation | Animations | VERIFY | uni_anim_*/ads_reloads scripts | Actor-local HUD weapon anims |
| 421- AK Family Reanimation | Animations | VERIFY | uni_anim_*/ads_reloads scripts | Same |
| G.A.M.M.A. Large Files | Assets/anims/shaders | VERIFY | ships `shaders/` + weapon-tilt scripts | Anims tier + shader dir → Tier 0 parity question (covered by cross-cutting engine diff) |
| G.A.M.M.A. Sin and Mutants are Allies | AI/relations | VERIFY | `monster_on_before_hit` (idempotent zeroing) | Confirm relayed-hit path yields same outcome both sides |
| G.A.M.M.A. Radiation Effects Overhaul | Actor mechanics | VERIFY | `grok_progressive_rad_damages.script` | Actor-local progressive radiation; confirm no NPC-side state |
| G.A.M.M.A. Psy Fields in the North | Custom mechanics | VERIFY | `grok_psy_fields_in_the_north.script` | Actor-local psy damage gated by info portions — confirm gating infos reach peer via info sync |
| G.A.M.M.A. Mutants Overhaul | Mutants (config) | VERIFY | configs/creatures only | Verify no *new* monster classes needing mirror spawn/apply support |
| G.A.M.M.A. Miracle Machine Remake | World tweak | VERIFY | `release_restr_in_x16.script` | Confirm info-gated world change resolves identically on peer |
| G.A.M.M.A. Actor Damage Balancer | Combat/UI | VERIFY | `monke_patch_ui.script` (patches `utils_ui.prepare_stats_table`) | Actor-local scaling; confirm chain benign |
| G.A.M.M.A. Medications Balance | Custom mechanics | VERIFY | `zzz_player_injuries.script` | Strictly actor-local injury system — confirm sleep-path interop with our ui_sleep_dialog patch |
| G.A.M.M.A. Economy no BAS injection | Economy | VERIFY | `bas_trade_inject.script` | Trader stock injection rides trade_manager.update chain — confirm chaining (host-authoritative trade) |
| G.A.M.M.A. Armors repair like WPO | Items (use functor) | VERIFY | `item_exo_device.script` | Confirm actor-local / host-side-meaningful use effect |
| G.A.M.M.A. Achievements Balance | Achievements | VERIFY | full `game_achievements.script` (still fires `actor_on_achievement_earned`) | Confirm per-player evaluation matches achievement sync expectations |
| 487- MAC10 Quality Control | Item + anim scripts | VERIFY | uni_anim/aol framework | Actor-first-person only — confirm no proxy/mirror anim impact |
| 484- Fast Pistol Swap | Actor input/QoL | VERIFY | — | Confirm swapped weapon propagates via normal actor state sync |
| 481- Non-Linear ADS | Actor camera/QoL | VERIFY | — | Actor-local ADS curve |
| 477- Tasks Guide Spot | UI (map spots) | VERIFY | `actor_on_leave_dialog` only | Peer-local guide map spots, no task-functor touch |
| 473- Hideout Cat | Custom mechanic (cosmetic) | VERIFY | — | Hideout-local binder; confirm no peer-side binder oddity |
| 467- Lower Weapon Sprint | Actor anim/QoL | VERIFY | — | Actor-local |
| 464- Inventory Open Lag Reducer | UI perf | VERIFY | patches another sorting addon | None of our targets |
| 462- Procedural Movement Animations | Actor anims | VERIFY | — | Camera/HUD procedural motion; confirm no proxy/mirror interference |
| 460- Item Sources In Details | UI tooltip | VERIFY | modxml injector | Actor-local |
| Yet Another Knife Reanimation | Item + anim scripts | VERIFY | uni_anim/aol framework | Actor-first-person only |
| 446- Quick Action Wheel | UI/input | VERIFY | additive actor callbacks | Item use flows through normal use path — confirm in-game |
| 433- UDP-9 Carbine | Item + mag scripts | VERIFY | `mags_patches.script`/`utjan_mag_check.script` | Mags-system sync risk belongs to the base mags mod |
| 426- Dynamic Emission Cover | Actor mechanic | VERIFY | — | Actor-local shelter raycast; emission timing synced by weather domain |
| 425- Dynamic News Manager Fixes - dEmergence | News tweak | VERIFY | patches only `dynamic_news_manager.*` | Not our `news_manager.send_task` |
| 424- Weapon Inertia Expanded | Actor anims | VERIFY | — | Actor-local |
| 419- Artefacts Belt Scroller | UI | VERIFY | — | Belt changes ride normal inventory sync |
| 418- Dynamic Icons Indicators | UI | VERIFY | — | Actor-local |
| 406- Random RPK Reanimation | Item + scripts | VERIFY | `loadouts_injector.script` | Confirm config-parse-time loadout injection (fingerprint-covered), not runtime spawning |
| 404- DesertTech MDR Pack | Item + anim scripts | VERIFY | uni_anim framework | Actor-first-person only |
| 394- Return Menu Music - Mirrowel | UI (menu) | VERIFY | `main_menu_on_init/on_quit` callbacks | Our Tier 1 ui_main_menu override still fires them (:43/:319 confirmed); one in-game check |
| 396- Glowsticks Reanimated | Item + world spawn | PATCHED | `zz_glowstick_mcm.script` (winning copy ships with G.A.M.M.A. Starting Loadouts) | Not a normal item: throw/drop releases it and `alife_create`s a `lights_glowstick` lamp. Host-authoritative via `xrr_patch_glowstick.script` |
| 392- NPCs Don't Attack Boxes - OnTuMuCT | AI | VERIFY | `axr_npc_vs_box.script` (planner scheme; `alife_release_id` boxes) | Planner scheme — inert on mirrors; box release host-side and synced |
| 384/366/363/361/354/353/351/348/347- weapon reanimations (Armsel Protecta, AS VAL, Winchester 1892, BAS SR-2M, AK12, RPD, M249, FN F2000, MP7 — various authors) | Animations | VERIFY | FDDA-family anim scripts (`ads_reloads`, `uni_anim_*`, `aol_*`) | Actor-local HUD anim framework; standard anims-tier in-game check (9 rows) |
| 382- Guitar Animation - Daiviey | Animations | VERIFY | `guitar_anim.script`/`harmonica_anim.script` (CreateTimeEvent draw/holster) | Item show/hide overlaps our guitar-play replication — confirm no active-slot confusion on proxy |
| 378- FDDA Enhanced Animations - lizzardman | Animations | VERIFY | HUD FOV tweak | Actor-local |
| 372- Guitar Position Fix - VodoXleb | Animations | VERIFY | `state_mgr_animation_list_animpoint.script` override | Anim data identical both sides; confirm mirror campfire anims still play |
| 371- FDDA Enhanced Animations - Mirrowel & MFS Team | Animations | VERIFY | — | Item-use HUD anims |
| 359- Pretty Pistols Reanimated - FIREBREATH | Animations | VERIFY | `jam_animations.script` | Actor-local |
| 355- Steyr Scout - JMerc75 | Items + animations | VERIFY | — | Anims default check |
| 352- SV98 Reanimation | Animations | VERIFY | — | Anims default |
| 350- Ledge Grabbing - Demonized | Actor movement | VERIFY | `actor_on_update` climb/teleport | Confirm proxy pose/position during scripted climbs |
| 345- HUD Icons Time - bvcx | UI | VERIFY | full `actor_status.script` (not a hook target) | Actor-local HUD rework |
| 344- Lesser Camera Sway When Hit | Animations | VERIFY | — | Actor-local camera anims |
| 337- QoL Bundle - Utjan | UI/QoL | VERIFY | wraps `itms_manager.actor_on_item_before_use`, `utils_ui.UICellItem` layers | Different functions than ours — chain-safe; confirm load-order chaining |
| 336- Item UI Improvements - Utjan | UI | VERIFY | `rax_icon_layers.script` etc. | Visual icon-layer wraps, not our patched method |
| 328- Higher Rank NPCs Headlight Disabled - KraizerX | AI/QoL | VERIFY | `tmp9.script` patches `sr_light.check_light`, toggles NPC torches | Peer-side torch toggling may fight the mirror torch sync (ITEM_STATE attach + NPC state bulk light) — confirm torch authority |
| 322- Tactical Torch Reanimation - Skywhyz | Animations | VERIFY | — | Confirm mirror torch item renders fine with new torch assets |
| 321- 9a91 Reanimation - SeDzhiMol | Animations | VERIFY | — | Shared anim framework, actor-local |
| 320- PP2000 Remodel & Reanimation | Animations | VERIFY | — | Same |
| 319- Vihr Reanimation | Animations | VERIFY | — | Same |
| 318- BAS Saiga Reanimation v2 | Animations | VERIFY | — | Same |
| 316- SPAS12 Reanimation & Remodel | Animations | VERIFY | — | Mag-check/tilt scripts all actor HUD-local |
| 315- SVU Reanimation & Remodel | Animations | VERIFY | — | Calls xr_sound helper only; actor-local |
| 312- Gunslinger Guns for Anomaly | Weapon assets/anims | VERIFY | — | Large OMF/HUD anim pack — standard anims check |
| 303- Dark Signal UI Audio - Shrike | Sounds + script | VERIFY | `item_nvg.script` override (not our target) | Confirm actor-local audio only |
| 296- Custom Companions Squad Size - CatspawMods | Companion tweak | VERIFY | writes `axr_companions.max_actor_squad_size` | Confirm host-authoritative companion recruit honors host's cap |
| 286- High-level Toolkits Include Low-level Toolkits | Crafting tweak | VERIFY | wraps `ui_workshop.UIWorkshop.Reset` (calls original) | Same module as our patches, different function |
| 284- Headlamp Reanimated - Celestrilia | Animations | VERIFY | — | Torch-adjacent (mirror torch item) anims check |
| 279- Crafting Info in Tooltips - Utjan | UI tweak | VERIFY | wraps `utils_ui.UIInfoItem.__init` | Different class than our patch; tooltip-only |
| 278- Kar 98 Remodel and Reanimation | Animations | VERIFY | — | Anims default |
| 253- Attach Patches with hotkey - Demonized | Item interaction | VERIFY | `patches_by_hotkey_mcm.script` | Confirm hotkey attach rides the normal attach path our sync covers |
| 249- Backpack Icons - DeadEnvoy | UI/icons | VERIFY | `utils_ui.get_item_axis` patch | Not our target; confirm chain loads clean |
| 239- Torch Reanimation - Ishtar | Animations | VERIFY | — | Mirror torch asset check |
| 238- Binocular Reanimation - Firebreath | Animations | VERIFY | — | Anims default |
| 233- AUGmented Weapon Pack - Firebreath | Items | VERIFY | `trader_autoinject.script` | Confirm host-side-only trader stock vs our trade_manager.update patch |
| 227- Increased Companions Distance - Dhatri | AI (companions) | VERIFY | full `axr_beh.script`, `xr_companion.script` | Parameter tweak; schemes inert on mirrors — confirm no peer-side activation |
| 206- Areas transition without confirmation | UX | VERIFY | full `ui_sr_teleport.script` | Confirm co-op level-change flow tolerates instant auto-transitions |
| 205- Old ammo to new ammo converter - Great_Day | Items (use effect) | VERIFY | full `item_weapon.script`; `actor_on_item_use` conversion | Actor-local mutation; confirm peer-side item creation registers through item sync |
| 203- YACS Better Campfire Saves - Ishmaeel | UX (saves) | VERIFY | `on_before_save_input`, `on_console_execute` | Confirm it doesn't block xrRazom's save flow on host |
| 173- Parts in tooltip - Demonized | UI | VERIFY | patches `utils_ui.UIInfoItem.*` | Different class than ours; confirm chain clean |
| 163- Identification UI - CrookR | UI/HUD | VERIFY | `factionID_hud_mcm.script` (npc death callback, db.storage reads) | Cosmetic; confirm reads behave on mirror NPCs |
| 158- ABF - Jurkonov | Actor damage | VERIFY | `chem/fire/psy_damage.script` (actor before-hit/hit) | Actor-local tuning; confirm no double-application on relayed hits to the peer actor |
| 156- No Exos in the South - Grokitach | Spawn/loadout | VERIFY | `grok_nes.script`, `grok_no_north_faction_in_south.script` (`npc_on_update`) | npc_on_update — inert on mirrors per C++ cut; confirm suppression covers script-callback path |
| 136- Previous weapon pulled after PDA - Demonized | QoL | VERIFY | `pda_to_previous_weapon.script` | Actor-local slot switch; confirm active-slot sync tolerates it |
| 132- Companion anti awol - Skieppy | Companion AI | VERIFY | `companion_anti_awol.script` (`on_enemy_eval`) | Confirm no peer-side effect on mirror companions |
| 131- Life granter Counter - ToothlessShark | PDA UI | VERIFY | full `ui_pda_encyclopedia_tab.script` | Confirm UI-only, no article-state writes |
| 127- Toggle Scope - Ishmaeel | Weapon QoL | VERIFY | `ish_toggle_scope.script` | Confirm attachment change replicates to host/proxy weapon |
| 125- New Safe Zones - Tweaki_Breeki | World mechanic | VERIFY | `TB_Coordinate_Based_Safe_Zones.script` | Confirm host-authoritative, no clash with xr_combat_ignore chain |
| 121- He is with me - RavenAscendant | Companion QoL | VERIFY | `he_is_with_me.script` (`on_enemy_eval`) | Additive combat-ignore; confirm host-side-only semantics |
| 117- Gotta Go Fast - Grokitach | Movement | VERIFY | `speed.script` | Confirm proxy movement/anim sync tolerates non-vanilla actor speed |
| 116- Dialogues Expanded - indyora | Dialog/news | VERIFY | full `dynamic_news_manager.script`, `ui_item.script` (not our targets) | Confirm no overlap with `news_manager.send_task` path |
| 115- Campfire slowly regens life - arti | QoL | VERIFY | `cozy_campfire.script` reads `bind_campfire.campfires_all` | Confirm peer sees synced campfire lit state |
| 114- Aslan Lottery Fixes - Starcry_ | Dialog fix | VERIFY | full `dialogs_mlr.script` | Confirm reward/spawn paths still route through `mlr_utils.spawn_item` |
| 110- SortingPlus - RavenAscendant | Inventory UI | VERIFY | `rax_dynamic_custom_functor.script`, `rax_icon_layers.script` | Additive; confirm no Check_TradeMode interference |
| 103- L96 Reanimation - FIREBREATH | Animations | VERIFY | — | Anims default |
| 102- UMP Reanimation - FIREBREATH | Animations | VERIFY | — | Anims default |
| 101- BAS scopes 2D shader-based patch - Kuez | Shader/engine | VERIFY | `scopeRadii.script` (superseded by modpack_patches copy) | Confirm our fork carries GAMMA's scope shader features (expected: yes) |
| 95- Doom-like weapon inspection - Grokitach | Anim QoL | VERIFY | `grok_doom_weapons_inspect.script` | Confirm no proxy anim leak |
| 92- Vityaz Replacer Remake - Blackgrowl | Weapon replacer + anims | VERIFY | uni_anim_* controllers | Actor-local first-person |
| 91- Pretty Pistols Pack - Blackgrowl | Weapon pack | VERIFY | `loadouts_injector.script`, `ppp_fort17_autoinject.script` | Confirm config-time injection (fingerprint-covered), not runtime spawn |
| 76- BAS patch 28-12-21 (2nd 76) - Mich | Weapon pack patch | VERIFY | `despawn_guns.script` (older copy), `zzz_bas_laser_control.script` | Laser control actor-local; despawn superseded by main BaS copy |
| 76- Boomsticks and Sharpsticks - Mich | Weapon pack | VERIFY | `despawn_guns.script` (patches `trader_autoinject.update`, `alife_release` NPC guns), `trader_autoinject.script` | Verify peer doesn't double-inject trader stock or alife_release mirrored items |
| 71- Weapons Reanimation and Rebalance - Blindside | Weapon anims/rebalance | VERIFY | `scoping_hud_fov` script | Anims check: weapon OMFs vs proxy playback |
| 68- FAL animations - Souvlaki | Animations | VERIFY | — | HUD-only anims check |
| 49- Skill System - Haruka | Custom mechanic | VERIFY | `haru_skills.script` (npc/monster before-hit, one alife_create) | Skill state actor-local — verify damage modifiers consistent through peer→host hit relay |
| 48- Powered Exos ExoServomotorSounds patch - arti | Audio script | VERIFY | `exo_servo_sounds.script` | Actor-local sound activator |
| 47- Powered Exos - arti | Custom mechanic | VERIFY | `item_exo_device.script`, `exo_loot.script` (`trader_on_restock` + alife_create) | Battery actor-local; verify trader loot injection host-side-only |
| 46- Outfits Affects Movespeed - arti | Gameplay/actor | VERIFY | `monke_patch_ui.script` | Movespeed actor-local; inspect what monke_patch_ui patches once |
| 42- Camera Reanimation INERTIA - IENCE | Camera anims | VERIFY | — | Confirm no interaction with our cam-effector replication (xrr_patch_effects) |
| 41- LowerSprintAnimaiton - Skieppy | Anims | VERIFY | — | Actor-local |
| 40- Food Drugs and Drinks Animations FDDA - Feel_Fried | Item-use anims | VERIFY | `enhanced_animations.script` (one alife_create), `take_item_anim.script` | Verify item re-create during anim doesn't fight container/world-object sync |
| 39- RemadeAnimations - ChadSTALKEREnjoyer | Actor/NPC anims | VERIFY | — | Confirm proxy stalker (`modded_stalker_animations`) playback unaffected |
| 16- Hit Effects - Wepl | Audio/FX | VERIFY | `wepl_hit_effect.script` (`npc_on_hit_callback`) | Fires on mirrors — confirm effect stays cosmetic on relayed hits |
| 7- EFT Jump and Land SFX - HarukaSai | Audio script | VERIFY | `eft_jump_sounds.script` | Actor-local sound activator |
| 6- EFT Aim Rattle - Qudix | Audio script | VERIFY | `eft_rattle.script` | Actor-local zoom/raise activator |
| 5- Anomaly Radio Extended - DesmanMetzger | Audio/world | VERIFY | `ph_sound.script` override + `spawns/` | Confirm ph_sound scheme stays cosmetic/local and spawn content identical both installs |

### SAFE (262)

Asset/config/text-only mods, or scripts with no xrRazom hook-surface contact (per targeted slice scans). Category column shows the MO2 section label. No action.

| Mod | Category | Verdict | Colliding files/functions | Rationale |
| --- | --- | --- | --- | --- |
| 335- Auto-Stacking Items - Zatura | G.A.M.M.A. Disabled (DO NOT ACTIVATE) | SAFE | — | Asset/config-only or no hook-surface contact |
| SaloEater's Double Click to Use Tools | Alternative Addons & Patches | SAFE | — | Asset/config-only or no hook-surface contact |
| Anomaly 1.5.3 Shaders Fix | Alternative Addons & Patches | SAFE | — | Asset/config-only or no hook-surface contact |
| G.A.M.M.A. New Main Menu | Alternative Addons & Patches | SAFE | — | Asset/config-only or no hook-surface contact |
| G.A.M.M.A. Inspect on double tap F disabler | Realistic Magazines | SAFE | — | Asset/config-only or no hook-surface contact |
| G.A.M.M.A. Deer Hunter as 338 Federal | G.A.M.M.A. Fixes | SAFE | — | Asset/config-only or no hook-surface contact |
| 442- Expanded & Fixed Maps - HailTheMonolith | G.A.M.M.A. Fixes | SAFE | — | Asset/config-only or no hook-surface contact |
| 438- Sights and Optics Retexture - Meowie | G.A.M.M.A. Fixes | SAFE | — | Asset/config-only or no hook-surface contact |
| 444- Thick Russian Reticles - Napolemon | G.A.M.M.A. Fixes | SAFE | — | Asset/config-only or no hook-surface contact |
| 428- Authentic Reticle for 3DSS - Napolemon | G.A.M.M.A. Fixes | SAFE | — | Asset/config-only or no hook-surface contact |
| 360- GAMMA Reload Timing Fix - aegis27 | G.A.M.M.A. Fixes | SAFE | — | Asset/config-only or no hook-surface contact |
| G.A.M.M.A. Repair Kit Renaming | G.A.M.M.A. Fixes | SAFE | — | Asset/config-only or no hook-surface contact |
| 388- Aydins Grass Tweaks SSS Terrain LOD Compatibility - aytabag | G.A.M.M.A. Fixes | SAFE | — | Asset/config-only or no hook-surface contact |
| 476- Precomputed Gasmask Noise - SoulCrystal & LVutner | G.A.M.M.A. Fixes | SAFE | — | Asset/config-only or no hook-surface contact |
| 289- Grass Tweaks (reinstall for different options) - Aydin | G.A.M.M.A. Fixes | SAFE | — | Asset/config-only or no hook-surface contact |
| 461- GAMMA Immaculate Munitions Pack GIMP - andtheherois | G.A.M.M.A. Fixes | SAFE | — | Asset/config-only or no hook-surface contact |
| 411- Renegades Fixed Ports Collection - Cr3pis | G.A.M.M.A. Fixes | SAFE | — | Asset/config-only or no hook-surface contact |
| 409- Mark Switch - party50 & meowie | G.A.M.M.A. Fixes | SAFE | — | Asset/config-only or no hook-surface contact |
| Retrogue's Additional Weapons | G.A.M.M.A. Fixes | SAFE | — | Asset/config-only or no hook-surface contact |
| G.A.M.M.A. Dark Signal Audio Lite | G.A.M.M.A. Fixes | SAFE | — | Asset/config-only or no hook-surface contact |
| G.A.M.M.A. Silenced Shots Audio AI Comments | G.A.M.M.A. Fixes | SAFE | — | Asset/config-only or no hook-surface contact |
| 285- Dark Signal Blowout and Anomalies Audio - Shrike | G.A.M.M.A. Fixes | SAFE | — | Asset/config-only or no hook-surface contact |
| 275- Dark Signal Footsteps - Shrike | G.A.M.M.A. Fixes | SAFE | — | Asset/config-only or no hook-surface contact |
| G.A.M.M.A. NPCs Faster Reactions | G.A.M.M.A. Fixes | SAFE | — | Asset/config-only or no hook-surface contact |
| Wildkins's DAO Svarog Patch | G.A.M.M.A. Fixes | SAFE | — | Asset/config-only or no hook-surface contact |
| Slugler's & Andtheherois's No old ammo in wheel | G.A.M.M.A. Fixes | SAFE | — | Asset/config-only or no hook-surface contact |
| Veerserif's Hideout Furniture Craft and Trade | G.A.M.M.A. Fixes | SAFE | — | Asset/config-only or no hook-surface contact |
| SilverBlack's Gas Mask Sounds | G.A.M.M.A. Fixes | SAFE | — | Asset/config-only or no hook-surface contact |
| SaloEater's Replace Shows Parts Health | G.A.M.M.A. Fixes | SAFE | — | Asset/config-only or no hook-surface contact |
| Tiskar's weapon part color clarity fix | G.A.M.M.A. Fixes | SAFE | — | Asset/config-only or no hook-surface contact |
| Tiskar's repair threshold Icon replacers | G.A.M.M.A. Fixes | SAFE | — | Asset/config-only or no hook-surface contact |
| Tiskar's colored upgrade kit icons | G.A.M.M.A. Fixes | SAFE | — | Asset/config-only or no hook-surface contact |
| Teepo's Speed Fix | G.A.M.M.A. Fixes | SAFE | — | Asset/config-only or no hook-surface contact |
| 368- Attachment Alignment Fixes - Tiskar & Burn | G.A.M.M.A. Fixes | SAFE | — | Asset/config-only or no hook-surface contact |
| Solarint's New Piano Songs | G.A.M.M.A. Fixes | SAFE | — | Asset/config-only or no hook-surface contact |
| Particles Cinematic VFX 3.5 1.1.2 BOTZ YAWM | G.A.M.M.A. Fixes | SAFE | — | Asset/config-only or no hook-surface contact |
| Oflin's and Noot Noot's Pointless Yellow Task Recoloring DLTX | G.A.M.M.A. Fixes | SAFE | — | Asset/config-only or no hook-surface contact |
| Nullpath's KSG23 | G.A.M.M.A. Fixes | SAFE | — | Asset/config-only or no hook-surface contact |
| Norfair's Saiga12 Textures Improvements | G.A.M.M.A. Fixes | SAFE | — | Asset/config-only or no hook-surface contact |
| Maid's and Grok's BaS Dynamic Zoom Enabler | G.A.M.M.A. Fixes | SAFE | — | Asset/config-only or no hook-surface contact |
| LVutner's Shader Corner Shadow Fix | G.A.M.M.A. Fixes | SAFE | — | Asset/config-only or no hook-surface contact |
| LSZ AI Tweaks | G.A.M.M.A. Fixes | SAFE | — | Asset/config-only or no hook-surface contact |
| Kute's Free Zoom Rewrite | G.A.M.M.A. Fixes | SAFE | — | Asset/config-only or no hook-surface contact |
| Grulag's In-game G.A.M.M.A. Manual | G.A.M.M.A. Fixes | SAFE | — | Asset/config-only or no hook-surface contact |
| Grizzy's Guns Inertia | G.A.M.M.A. Fixes | SAFE | — | Asset/config-only or no hook-surface contact |
| G_FLAT's Status Icons Always Shown | G.A.M.M.A. Fixes | SAFE | — | Asset/config-only or no hook-surface contact |
| G_FLAT's Remember Belt Items | G.A.M.M.A. Fixes | SAFE | — | Asset/config-only or no hook-surface contact |
| G_FLAT's Msv Above Radiation Icon | G.A.M.M.A. Fixes | SAFE | — | Asset/config-only or no hook-surface contact |
| G_FLAT's Indirect Parts Favoriter | G.A.M.M.A. Fixes | SAFE | — | Asset/config-only or no hook-surface contact |
| Frosty's NPC Weapons Reposition | G.A.M.M.A. Fixes | SAFE | — | Asset/config-only or no hook-surface contact |
| Demonized FDDA New Time Events | G.A.M.M.A. Fixes | SAFE | — | Asset/config-only or no hook-surface contact |
| Data's Cigarette Replacer | G.A.M.M.A. Fixes | SAFE | — | Asset/config-only or no hook-surface contact |
| Darkasleif's Text Edits | G.A.M.M.A. Fixes | SAFE | — | Asset/config-only or no hook-surface contact |
| Damien's Bolt Fix | G.A.M.M.A. Fixes | SAFE | — | Asset/config-only or no hook-surface contact |
| Catspaw's Timed Tutorial Prompts | G.A.M.M.A. Fixes | SAFE | — | Asset/config-only or no hook-surface contact |
| Burn's Optimised World Models | G.A.M.M.A. Fixes | SAFE | — | Asset/config-only or no hook-surface contact |
| Ayra's Better Glowsticks Position | G.A.M.M.A. Fixes | SAFE | — | Asset/config-only or no hook-surface contact |
| A_triangle's NPC Weapon Position Tweak | G.A.M.M.A. Fixes | SAFE | — | Asset/config-only or no hook-surface contact |
| G.A.M.M.A. MCM values - Rename to keep your personal changes | G.A.M.M.A. Fixes | SAFE | — | Asset/config-only or no hook-surface contact |
| G.A.M.M.A. Vehicles Edits | G.A.M.M.A. Fixes | SAFE | — | Asset/config-only or no hook-surface contact |
| G.A.M.M.A. Weathers | G.A.M.M.A. Fixes | SAFE | — | Asset/config-only or no hook-surface contact |
| G.A.M.M.A. Tutorials | G.A.M.M.A. Fixes | SAFE | — | Asset/config-only or no hook-surface contact |
| G.A.M.M.A. Scopes radius fixes | G.A.M.M.A. Fixes | SAFE | — | Asset/config-only or no hook-surface contact |
| G.A.M.M.A. Optimised World Models | G.A.M.M.A. Fixes | SAFE | — | Asset/config-only or no hook-surface contact |
| G.A.M.M.A. Not so instant tooltip | G.A.M.M.A. Fixes | SAFE | — | Asset/config-only or no hook-surface contact |
| G.A.M.M.A. No Masks Textures | G.A.M.M.A. Fixes | SAFE | — | Asset/config-only or no hook-surface contact |
| G.A.M.M.A. Heavy Metal Magazines | G.A.M.M.A. Fixes | SAFE | — | Asset/config-only or no hook-surface contact |
| G.A.M.M.A. Items Parts Fixes | G.A.M.M.A. Fixes | SAFE | — | Asset/config-only or no hook-surface contact |
| G.A.M.M.A. Crook's Identification UI Fix | G.A.M.M.A. Fixes | SAFE | — | Asset/config-only or no hook-surface contact |
| G.A.M.M.A. Burnt Fuzz Balance | G.A.M.M.A. Fixes | SAFE | — | Asset/config-only or no hook-surface contact |
| G.A.M.M.A. Burer Fix | G.A.M.M.A. Fixes | SAFE | — | Asset/config-only or no hook-surface contact |
| G.A.M.M.A. Binoculars Rework | G.A.M.M.A. Fixes | SAFE | — | Asset/config-only or no hook-surface contact |
| G.A.M.M.A. Arzsi's Mutants Bleeding Fixes | G.A.M.M.A. Fixes | SAFE | — | Asset/config-only or no hook-surface contact |
| G.A.M.M.A. Anim Checker | G.A.M.M.A. Fixes | SAFE | — | Asset/config-only or no hook-surface contact |
| G.A.M.M.A. Alife optimization | G.A.M.M.A. Fixes | SAFE | — | Asset/config-only or no hook-surface contact |
| G.A.M.M.A. Soundtrack | G.A.M.M.A. Audio | SAFE | — | Asset/config-only or no hook-surface contact |
| G.A.M.M.A. Soundscape Overhaul | G.A.M.M.A. Audio | SAFE | — | Asset/config-only or no hook-surface contact |
| G.A.M.M.A. More guitar tracks | G.A.M.M.A. Audio | SAFE | — | Asset/config-only or no hook-surface contact |
| G.A.M.M.A. Footsteps | G.A.M.M.A. Audio | SAFE | — | Asset/config-only or no hook-surface contact |
| G.A.M.M.A. Desman Horror Overhaul fixes | G.A.M.M.A. Audio | SAFE | — | Asset/config-only or no hook-surface contact |
| G.A.M.M.A. Better Mercs Voices | G.A.M.M.A. Audio | SAFE | — | Asset/config-only or no hook-surface contact |
| Blackgrowl's Extra Guns Replacers | G.A.M.M.A. Combat and Balance | SAFE | — | Asset/config-only or no hook-surface contact |
| G.A.M.M.A. Quick Action Wheel Balance | G.A.M.M.A. Combat and Balance | SAFE | — | Asset/config-only or no hook-surface contact |
| G.A.M.M.A. P90 One Handed | G.A.M.M.A. Combat and Balance | SAFE | — | Asset/config-only or no hook-surface contact |
| G.A.M.M.A. Outfits Balances | G.A.M.M.A. Combat and Balance | SAFE | — | Asset/config-only or no hook-surface contact |
| G.A.M.M.A. NPC Spawns | G.A.M.M.A. Combat and Balance | SAFE | — | Asset/config-only or no hook-surface contact |
| G.A.M.M.A. MP7 Replacer EFT position | G.A.M.M.A. Combat and Balance | SAFE | — | Asset/config-only or no hook-surface contact |
| G.A.M.M.A. Guns easier cleaning | G.A.M.M.A. Combat and Balance | SAFE | — | Asset/config-only or no hook-surface contact |
| G.A.M.M.A. Enhanced Recoil | G.A.M.M.A. Combat and Balance | SAFE | — | Asset/config-only or no hook-surface contact |
| G.A.M.M.A. BAS anm fixes | G.A.M.M.A. Combat and Balance | SAFE | — | Asset/config-only or no hook-surface contact |
| G.A.M.M.A. Bandage and Tourniquet Reanimation | G.A.M.M.A. Combat and Balance | SAFE | — | Asset/config-only or no hook-surface contact |
| G.A.M.M.A. Armors Balancing | G.A.M.M.A. Combat and Balance | SAFE | — | Asset/config-only or no hook-surface contact |
| Roadside's Lens Flares | G.A.M.M.A. HUD | SAFE | — | Asset/config-only or no hook-surface contact |
| G.A.M.M.A. Postprocess Effects | G.A.M.M.A. HUD | SAFE | — | Asset/config-only or no hook-surface contact |
| G.A.M.M.A. Icons replacer and fixes | G.A.M.M.A. HUD | SAFE | — | Asset/config-only or no hook-surface contact |
| G.A.M.M.A. Icons Cr3pis Ammo | G.A.M.M.A. HUD | SAFE | — | Asset/config-only or no hook-surface contact |
| G.A.M.M.A. Icons | G.A.M.M.A. HUD | SAFE | — | Asset/config-only or no hook-surface contact |
| G.A.M.M.A. Press Key to Drop Item | G.A.M.M.A. HUD | SAFE | — | Asset/config-only or no hook-surface contact |
| G.A.M.M.A. Minimalist HUD | G.A.M.M.A. HUD | SAFE | — | Asset/config-only or no hook-surface contact |
| G.A.M.M.A. Starting Locations | G.A.M.M.A. Economy and Craft | SAFE | — | Asset/config-only or no hook-surface contact |
| G.A.M.M.A. Starting Loadouts | G.A.M.M.A. Economy and Craft | SAFE | — | Asset/config-only or no hook-surface contact |
| G.A.M.M.A. NPC Loadouts | G.A.M.M.A. Economy and Craft | SAFE | — | Asset/config-only or no hook-surface contact |
| G.A.M.M.A. No trade with random stalkers | G.A.M.M.A. Economy and Craft | SAFE | — | Asset/config-only or no hook-surface contact |
| G.A.M.M.A. Helmets need armor repair kits | G.A.M.M.A. Economy and Craft | SAFE | — | Asset/config-only or no hook-surface contact |
| G.A.M.M.A. Expert toolkits tier 5 | G.A.M.M.A. Economy and Craft | SAFE | — | Asset/config-only or no hook-surface contact |
| G.A.M.M.A. Exo Balance | G.A.M.M.A. Economy and Craft | SAFE | — | Asset/config-only or no hook-surface contact |
| G.A.M.M.A. Dynamic Loot Balance | G.A.M.M.A. Economy and Craft | SAFE | — | Asset/config-only or no hook-surface contact |
| G.A.M.M.A. Disable WPO Overheat | G.A.M.M.A. Economy and Craft | SAFE | — | Asset/config-only or no hook-surface contact |
| G.A.M.M.A. Difficulty Presets Rebalance | G.A.M.M.A. Economy and Craft | SAFE | — | Asset/config-only or no hook-surface contact |
| G.A.M.M.A. Crafting Tools Weight Reduce | G.A.M.M.A. Economy and Craft | SAFE | — | Asset/config-only or no hook-surface contact |
| G.A.M.M.A. Armors no integrated helmet | G.A.M.M.A. Economy and Craft | SAFE | — | Asset/config-only or no hook-surface contact |
| 491- Uzi Family - SoulCrystal | 224- Newly added addons | SAFE | — | Asset/config-only or no hook-surface contact |
| 490- MSBS Grot - Bert | 224- Newly added addons | SAFE | — | Asset/config-only or no hook-surface contact |
| 489- SVT-40 'n AVT-40 - Blackgrowl | 224- Newly added addons | SAFE | — | Asset/config-only or no hook-surface contact |
| 486- Billwa's Weapon Collection - SeDzhiMol & Billwa | 224- Newly added addons | SAFE | — | Asset/config-only or no hook-surface contact |
| 485- Escape From Tarkov MTS-255 Shotgun Revolver - frostychun | 224- Newly added addons | SAFE | — | Asset/config-only or no hook-surface contact |
| 475- TARP Tent Apparatus Remains Positioned - zorius | 224- Newly added addons | SAFE | — | Asset/config-only or no hook-surface contact |
| 474- Arena Crowd Sound Reactions Restored - MFB | 224- Newly added addons | SAFE | — | Asset/config-only or no hook-surface contact |
| 455- EFT RSH-12 - frostychun | 224- Newly added addons | SAFE | — | Asset/config-only or no hook-surface contact |
| 445- M60 Texture Improved - Kryiron | 224- Newly added addons | SAFE | — | Asset/config-only or no hook-surface contact |
| 443- Photo of a Loved One Animated - Apathy_Knight | 224- Newly added addons | SAFE | — | Asset/config-only or no hook-surface contact |
| 432- BRN-180 Assault Rifle - JMerc75 | 224- Newly added addons | SAFE | — | Asset/config-only or no hook-surface contact |
| Oleh's Bolt Impact Sounds | 224- Newly added addons | SAFE | — | Asset/config-only or no hook-surface contact |
| Teamson & Oleh's Bullet and Grenade Impact Sounds | 224- Newly added addons | SAFE | — | Asset/config-only or no hook-surface contact |
| 415- M98B Reanimation - frostychun | 224- Newly added addons | SAFE | — | Asset/config-only or no hook-surface contact |
| 440- Alternative Snorks - KynesPeace | 224- Newly added addons | SAFE | — | Asset/config-only or no hook-surface contact |
| 414- Alternative Pseudogiants - KynesPeace | 224- Newly added addons | SAFE | — | Asset/config-only or no hook-surface contact |
| 408- BAS Pistols Reanimation Pack - frostychun | 224- Newly added addons | SAFE | — | Asset/config-only or no hook-surface contact |
| 407- IWP MP9 - frostychun | 224- Newly added addons | SAFE | — | Asset/config-only or no hook-surface contact |
| 405- IWP Benelli - frostychun | 224- Newly added addons | SAFE | — | Asset/config-only or no hook-surface contact |
| 400- Bar Map Edits - Karobeccary | 224- Newly added addons | SAFE | — | Asset/config-only or no hook-surface contact |
| 395- Pripyat Department Store Open Doors - ComradeCatilina | 224- Newly added addons | SAFE | — | Asset/config-only or no hook-surface contact |
| 389- Meadow Terrain Mask Fix - zorius | 224- Newly added addons | SAFE | — | Asset/config-only or no hook-surface contact |
| 386- PS6 Voin and Aztec NPCs Overhaul - Strogglet15 | 224- Newly added addons | SAFE | — | Asset/config-only or no hook-surface contact |
| 385- Even More Hideout Furnitures - facelessez | 224- Newly added addons | SAFE | — | Asset/config-only or no hook-surface contact |
| 373- Gunslinger Binoculars - vektacitys | 224- Newly added addons | SAFE | — | Asset/config-only or no hook-surface contact |
| Boomsticks and Sharpsticks 2022 Guns | 224- Newly added addons | SAFE | — | Asset/config-only or no hook-surface contact |
| 370- Smooth Campfire Illumination - MrWhite | 224- Newly added addons | SAFE | — | Asset/config-only or no hook-surface contact |
| 369- Psysucker Redone - gergi2000 | 224- Newly added addons | SAFE | — | Asset/config-only or no hook-surface contact |
| 364- Alternative Bloodsuckers - KynesPeace | 224- Newly added addons | SAFE | — | Asset/config-only or no hook-surface contact |
| 362- No More Flashlights on BAS Weapons - MotaRin | 224- Newly added addons | SAFE | — | Asset/config-only or no hook-surface contact |
| 358- Global Map Rework - DeadEnvoy | 224- Newly added addons | SAFE | — | Asset/config-only or no hook-surface contact |
| 357- Grey Tree Barks Begone - Joe325 | 224- Newly added addons | SAFE | — | Asset/config-only or no hook-surface contact |
| 356- Lurker HD Remodel - KeatonB_08 & KynesPeace | 224- Newly added addons | SAFE | — | Asset/config-only or no hook-surface contact |
| 346- Controller Sound Replacer - TJGSASQUATCH | 224- Newly added addons | SAFE | — | Asset/config-only or no hook-surface contact |
| 341- Extra Level Transitions Rostok Garbage Yantar Facing Fix - Qball | 224- Newly added addons | SAFE | — | Asset/config-only or no hook-surface contact |
| 339- XM4 Rifle - KeatonB_08 | 224- Newly added addons | SAFE | — | Asset/config-only or no hook-surface contact |
| 334- Defended Lab X10 - _Shen_ | 224- Newly added addons | SAFE | — | Asset/config-only or no hook-surface contact |
| 435- Fixed Artifact for Anomaly - Strogglet15 | 224- Newly added addons | SAFE | — | Asset/config-only or no hook-surface contact |
| 333- Fixed Artefacts Colision and Visuals - KronQ and Longreed | 224- Newly added addons | SAFE | — | Asset/config-only or no hook-surface contact |
| 331- Barrier Defense Task Emission Fix - Catspaw | 224- Newly added addons | SAFE | — | Asset/config-only or no hook-surface contact |
| 326- Miserable Axe and Sledgehammer Retexture - Reconboi | 224- Newly added addons | SAFE | — | Asset/config-only or no hook-surface contact |
| 325- Alternative Cats - KynesPeace | 224- Newly added addons | SAFE | — | Asset/config-only or no hook-surface contact |
| 324- Alternative Fleshes - KynesPeace | 224- Newly added addons | SAFE | — | Asset/config-only or no hook-surface contact |
| 323- Alternative Boars - KynesPeace | 224- Newly added addons | SAFE | — | Asset/config-only or no hook-surface contact |
| 317- SPAS12 Reanimation & Remodel Addons - Firebreath | 224- Newly added addons | SAFE | — | Asset/config-only or no hook-surface contact |
| 367- 9x39 Family Beautification - Blackgrowl | 224- Newly added addons | SAFE | — | Asset/config-only or no hook-surface contact |
| 308- Tactical Fonts for Anomaly 1k - CryoManne | 224- Newly added addons | SAFE | — | Asset/config-only or no hook-surface contact |
| 306- Modular Compass Minimap -  lifestorock | 224- Newly added addons | SAFE | — | Asset/config-only or no hook-surface contact |
| 304- Dark Signal Weather and Ambiance Audio - Shrike | 224- Newly added addons | SAFE | — | Asset/config-only or no hook-surface contact |
| 302- Minimalist companion UI - Kageeskl | 224- Newly added addons | SAFE | — | Asset/config-only or no hook-surface contact |
| 299- Blind Dogs Remodel and Retexture - KynesPeace | 224- Newly added addons | SAFE | — | Asset/config-only or no hook-surface contact |
| 298- Pseudodogs and Psydogs Remodel and Retexture - KynesPeace | 224- Newly added addons | SAFE | — | Asset/config-only or no hook-surface contact |
| 297- Safer Hip Model Replacer -  gyiafdsgyil | 224- Newly added addons | SAFE | — | Asset/config-only or no hook-surface contact |
| 291- Configurable Balanced Mutants - izperehoda | 224- Newly added addons | SAFE | — | Asset/config-only or no hook-surface contact |
| 313- ACE52 Rifle Replacer Patches - Firebreath | 224- Newly added addons | SAFE | — | Asset/config-only or no hook-surface contact |
| 283- Autumn No Leaves LOD Fix - owencraig08 | 224- Newly added addons | SAFE | — | Asset/config-only or no hook-surface contact |
| 282- GAMMA Loading Screens - CS Eden | 224- Newly added addons | SAFE | — | Asset/config-only or no hook-surface contact |
| 280- Gunslinger Controller Audio Improved - DesmanMetzger | 224- Newly added addons | SAFE | — | Asset/config-only or no hook-surface contact |
| 276- Dark Signal Mutants Audio - Shrike | 224- Newly added addons | SAFE | — | Asset/config-only or no hook-surface contact |
| 269- HQ Glass Overlay - Cr3pis | 224- Newly added addons | SAFE | — | Asset/config-only or no hook-surface contact |
| 267- Dynamic Dialog UI - Demonized | 224- Newly added addons | SAFE | — | Asset/config-only or no hook-surface contact |
| 266- UMP Reanimation Addons - FIREBREATH | 224- Newly added addons | SAFE | — | Asset/config-only or no hook-surface contact |
| 256- Water Flask Animation Rework - Apathy_Knight | 224- Newly added addons | SAFE | — | Asset/config-only or no hook-surface contact |
| 251- Better Portraits Icons - Lauta_ro | 224- Newly added addons | SAFE | — | Asset/config-only or no hook-surface contact |
| 250- Better Bullet Casing - toxicfox777 | 224- Newly added addons | SAFE | — | Asset/config-only or no hook-surface contact |
| 247- Player Icon Fix - MissingnoBW | 224- Newly added addons | SAFE | — | Asset/config-only or no hook-surface contact |
| 243- AUGmented Weapon Pack Addons - Firebreath | 224- Newly added addons | SAFE | — | Asset/config-only or no hook-surface contact |
| 235- Weapon Cover Tilt - Demonized | 224- Newly added addons | SAFE | — | Asset/config-only or no hook-surface contact |
| 230- Repair Bonuses in Details Window - Demonized | 224- Newly added addons | SAFE | — | Asset/config-only or no hook-surface contact |
| No Weapon Jam Chance at Full Condition | 202- Optional | SAFE | — | Asset/config-only or no hook-surface contact |
| 201- SquareDOV (square minimap) - RavenAscendant | 199- Minimap (pick one) | SAFE | — | Asset/config-only or no hook-surface contact |
| 195- Better blood decals - Ni7L5T | 194- DLTX | SAFE | — | Asset/config-only or no hook-surface contact |
| 192- Cr3pis Iconpack Helmet Less Armors - Cr3pis | 191- Icons | SAFE | — | Asset/config-only or no hook-surface contact |
| 186- Shader Driven Scopes BAS patch - CrookR | 180- High Priority | SAFE | — | Asset/config-only or no hook-surface contact |
| 185- Shader Driven Scopes - CrookR | 180- High Priority | SAFE | — | Asset/config-only or no hook-surface contact |
| 183- GBOOBS BWRR patch - Grokitach | 180- High Priority | SAFE | — | Asset/config-only or no hook-surface contact |
| 182- GBOOBS vanilla ammo - Grokitach | 180- High Priority | SAFE | — | Asset/config-only or no hook-surface contact |
| 178- Free Zoom - SlowVibe | 162- UI | SAFE | — | Asset/config-only or no hook-surface contact |
| 177- Minimap Toggle - RavenAscendant | 162- UI | SAFE | — | Asset/config-only or no hook-surface contact |
| 175- Battery Warning - RavenAscendant | 162- UI | SAFE | — | Asset/config-only or no hook-surface contact |
| 174- Save Name Change - RavenAscendant | 162- UI | SAFE | — | Asset/config-only or no hook-surface contact |
| 172- Cost in tooltip - RavenAscendant | 162- UI | SAFE | — | Asset/config-only or no hook-surface contact |
| 171- Instant tooltip - RavenAscendant | 162- UI | SAFE | — | Asset/config-only or no hook-surface contact |
| 170- New mutants icons parts - TDLemon | 162- UI | SAFE | — | Asset/config-only or no hook-surface contact |
| 168- Alternative icons - Strogglet15 | 162- UI | SAFE | — | Asset/config-only or no hook-surface contact |
| 164- Hunger Thirst Sleep UI 0.71 - xcvb | 162- UI | SAFE | — | Asset/config-only or no hook-surface contact |
| 157- Fixed Player Thermal Res - Indescript | 150- Progression | SAFE | — | Asset/config-only or no hook-surface contact |
| 153- More Dynamic Tasks - xcvb | 150- Progression | SAFE | — | Asset/config-only or no hook-surface contact |
| 146- Ammo Maker BAS Patch - arti | 138- Craft and Repair | SAFE | — | Asset/config-only or no hook-surface contact |
| 145- Ammo Maker - arti | 138- Craft and Repair | SAFE | — | Asset/config-only or no hook-surface contact |
| 130- Decreased Bush Earing distance for NPC - Blindside | 107- QoL | SAFE | — | Asset/config-only or no hook-surface contact |
| 129- Mask Reflections - shader fix - Grokitach | 107- QoL | SAFE | — | Asset/config-only or no hook-surface contact |
| 122- Zone Tales in Loading Screens - Oni | 107- QoL | SAFE | — | Asset/config-only or no hook-surface contact |
| 120- Glowsticks position - Kidzukami | 107- QoL | SAFE | — | Asset/config-only or no hook-surface contact |
| 118- Gotta go Also Slow - reter | 107- QoL | SAFE | — | Asset/config-only or no hook-surface contact |
| 113- Knife Pistol in Binocular Slot - RavenAscendant | 107- QoL | SAFE | — | Asset/config-only or no hook-surface contact |
| 106- Remove (BAS) label from guns names - Joheed | 64- Gunplay | SAFE | — | Asset/config-only or no hook-surface contact |
| 105- Re-sound for BAS snipers and pistols - Rex1534 | 64- Gunplay | SAFE | — | Asset/config-only or no hook-surface contact |
| 104- L96 Reanimation JSRS patch - FIREBREATH | 64- Gunplay | SAFE | — | Asset/config-only or no hook-surface contact |
| 100- BAS Scopes Extravaganza 2d scopes - Kuez | 64- Gunplay | SAFE | — | Asset/config-only or no hook-surface contact |
| 99- BAS Scopes Extravaganza red dots - Kuez | 64- Gunplay | SAFE | — | Asset/config-only or no hook-surface contact |
| 98- Better Bolt Animations - TheShinyHaxorus | 64- Gunplay | SAFE | — | Asset/config-only or no hook-surface contact |
| 97- CLAD lasers for BAS - Nrsy | 64- Gunplay | SAFE | — | Asset/config-only or no hook-surface contact |
| 96- BAS Stealth sound fix - Unknown | 64- Gunplay | SAFE | — | Asset/config-only or no hook-surface contact |
| 93- Fire Mode Switcher - TheVoidPancake | 64- Gunplay | SAFE | — | Asset/config-only or no hook-surface contact |
| 90- EFT Reposition Gun's Replacers patch - sneaky | 64- Gunplay | SAFE | — | Asset/config-only or no hook-surface contact |
| 89- Dragunov Replacer patch - Strogglet15 | 64- Gunplay | SAFE | — | Asset/config-only or no hook-surface contact |
| 88- Dragunov Replacer - Strogglet15 | 64- Gunplay | SAFE | — | Asset/config-only or no hook-surface contact |
| 85- Saiga 12K replacer patches - Strogglet15 | 64- Gunplay | SAFE | — | Asset/config-only or no hook-surface contact |
| 84- Saiga 12K replacer - Strogglet15 | 64- Gunplay | SAFE | — | Asset/config-only or no hook-surface contact |
| 83- Abakan Replacer patch - Strogglet15 | 64- Gunplay | SAFE | — | Asset/config-only or no hook-surface contact |
| 82- Abakan Replacer - Strogglet15 | 64- Gunplay | SAFE | — | Asset/config-only or no hook-surface contact |
| 81- MP7 Reposition - PYP | 64- Gunplay | SAFE | — | Asset/config-only or no hook-surface contact |
| 80- MP7 Replacer - PYP | 64- Gunplay | SAFE | — | Asset/config-only or no hook-surface contact |
| 79- Better silenced BAS shotguns - Karlack | 64- Gunplay | SAFE | — | Asset/config-only or no hook-surface contact |
| 78- EFT Reposition BAS JSRS patch - sneaky | 64- Gunplay | SAFE | — | Asset/config-only or no hook-surface contact |
| 77- EFT Reposition BAS patch - sneaky | 64- Gunplay | SAFE | — | Asset/config-only or no hook-surface contact |
| 75- JSRS BWRR patch - sneaky | 64- Gunplay | SAFE | — | Asset/config-only or no hook-surface contact |
| 74- EFT Reposition BWRR vanilla stats patch - sneaky | 64- Gunplay | SAFE | — | Asset/config-only or no hook-surface contact |
| 73- EFT Reposition BWRR patch - sneaky | 64- Gunplay | SAFE | — | Asset/config-only or no hook-surface contact |
| 72- Adjustable Scope View - sneaky | 64- Gunplay | SAFE | — | Asset/config-only or no hook-surface contact |
| 70- EFT Reposition AWAR patch - sneaky | 64- Gunplay | SAFE | — | Asset/config-only or no hook-surface contact |
| 69- AWAR - JCesarN | 64- Gunplay | SAFE | — | Asset/config-only or no hook-surface contact |
| 67- JSRS - Solarint | 64- Gunplay | SAFE | — | Asset/config-only or no hook-surface contact |
| 66- EFT Reposition Main - sneaky | 64- Gunplay | SAFE | — | Asset/config-only or no hook-surface contact |
| 65- Fluid Aim - Skieppy | 64- Gunplay | SAFE | — | Asset/config-only or no hook-surface contact |
| 63- Stash Overhaul BAS - Grokitach | 57- Stashes | SAFE | — | Asset/config-only or no hook-surface contact |
| 50- Disable Burnt Fuzz - _STYX_ | 43- Gameplay | SAFE | — | Asset/config-only or no hook-surface contact |
| 36- Better Rain texture - Detron | 21- Visual | SAFE | — | Asset/config-only or no hook-surface contact |
| 35- Wet Surfaces Fix - CryoManne | 21- Visual | SAFE | — | Asset/config-only or no hook-surface contact |
| 34- Nicer Flashlights - shortnamesalex | 21- Visual | SAFE | — | Asset/config-only or no hook-surface contact |
| 33- HD mutant models and textures - Umbrellord | 21- Visual | SAFE | — | Asset/config-only or no hook-surface contact |
| 32- FVM Nosorogs models - Blackgrowl | 21- Visual | SAFE | — | Asset/config-only or no hook-surface contact |
| 31- Fixed Vanilla Models and Textures - Blackgrowl | 21- Visual | SAFE | — | Asset/config-only or no hook-surface contact |
| 30- Dux's Innemurable Characters Kit Blackjack patch - DuxFortis | 21- Visual | SAFE | — | Asset/config-only or no hook-surface contact |
| 29- Dux's Innemurable Characters Kit - DuxFortis | 21- Visual | SAFE | — | Asset/config-only or no hook-surface contact |
| 28- Black Jack - Feel_Fried | 21- Visual | SAFE | — | Asset/config-only or no hook-surface contact |
| 26- High Res PDA Maps - Bazingarrey | 21- Visual | SAFE | — | Asset/config-only or no hook-surface contact |
| 25- High Res Loading Screens - Bazingarrey | 21- Visual | SAFE | — | Asset/config-only or no hook-surface contact |
| 24- Skies Redux - d_nan | 21- Visual | SAFE | — | Asset/config-only or no hook-surface contact |
| 23- THAP Rework - IENCE | 21- Visual | SAFE | — | Asset/config-only or no hook-surface contact |
| 20- EFT footsteps and tinnitus 1.1 - Souvlakii | 1- Audio | SAFE | — | Asset/config-only or no hook-surface contact |
| 18- Ambient Music Pack - Wojach | 1- Audio | SAFE | — | Asset/config-only or no hook-surface contact |
| 17- Inventory open close sound - HollidayW | 1- Audio | SAFE | — | Asset/config-only or no hook-surface contact |
| 13- Quieter Wood Boxes Breaking - cringeybabey | 1- Audio | SAFE | — | Asset/config-only or no hook-surface contact |
| 12- PDA Radio Extended - Starcry_ | 1- Audio | SAFE | — | Asset/config-only or no hook-surface contact |
| 10- Better sound - Grokitach | 1- Audio | SAFE | — | Asset/config-only or no hook-surface contact |
| 8- Better Merc voicelines - YankeeGolf | 1- Audio | SAFE | — | Asset/config-only or no hook-surface contact |
| 4- Injury Audio Extended - DesmanMetzger | 1- Audio | SAFE | — | Asset/config-only or no hook-surface contact |
| 3- Soundscape Overhaul - Solarint | 1- Audio | SAFE | — | Asset/config-only or no hook-surface contact |
| 2- Main Menu Theme - Deathcard Cabin - Grokitach | 1- Audio | SAFE | — | Asset/config-only or no hook-surface contact |

## Row accounting

577 enabled mods in the active profile. Verdict rows: 4 BLOCKER-CANDIDATE + 142 REVIEW + 169 VERIFY (161 table rows; one row covers 9 near-identical FDDA-family weapon reanimations: 384/366/363/361/354/353/351/348/347) + 262 SAFE = 577.

Working artifacts (session outputs): `worklist.tsv` (priority, name, section, location), `slice_00..09.tsv`.
