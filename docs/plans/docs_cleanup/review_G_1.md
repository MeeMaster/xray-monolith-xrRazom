# Review G-1 (phase 4): DAO, PDA Taskboard, Experience Framework, New Tasks, PBA, Mags Redux notes + two comments

Reviewer read the code and the mod sources (`D:\GAMMA\mods\…`, profile `G.A.M.M.A`). Findings are appended as
confirmed.

## R1. `dynamic_anomalies_overhaul.md`, "What the general layers already do", first bullet | error
- **Doc:** "DAO's zones are runtime-minted, parentless `CSE_ALifeCustomZone`s with `flCanSave` off. The cut
  keeps unsaved zones …"
- **Code:** DAO creates zones with `alife():create(anom_type, …)` and round-trips the packet through
  `utils_stpk.get_anom_zone_data` / `set_anom_zone_data` (`drx_da_main.script` zone spawn), which preserves
  the object flags; `CSE_ALifeObject::CSE_ALifeObject` starts from `m_flags.one()`
  (`xrServer_Objects_ALife.cpp`), and no `can_save` override exists in DAO or `se_zones.script`. DAO zones are
  **saveable** (which is why DAO tracks them across saves via `drx_da_anom_id_*`). The deleted design said
  "`flCanSave`" (on); the unsaved-zone case is NTA's (`nta_utils.spawn_at_position` sets `object_flags = 31`).
- **Fix:** "DAO's zones are runtime-minted, parentless, saveable `CSE_ALifeCustomZone`s. They ride the cut
  (`build_cut`), new ones leave as creation rows (`xrr_on_alife_object_added` → `xrr_creation_rows_host_tick`),
  and their on/off state rides `ZONE_STATE`: …" (drop "with `flCanSave` off" and "The cut keeps unsaved zones").

## R2. `dynamic_anomalies_overhaul.md`, "Hits that never reach DAO's handlers", Avatars bullet | error
- **Doc:** "DAO dispatches on `actor_on_before_hit` (`db.actor`), `npc_on_before_hit` and
  `monster_on_before_hit`".
- **Code:** `drx_da_main.script` `on_game_start` registers only `actor_on_before_hit` and
  `monster_on_before_hit` (plus the two item-take callbacks). `npc_on_before_hit` appears only as a transient
  per-NPC registration inside the Rebounder's `zone_mine_sphere` effect. A stalker hit by a flash runs no DAO
  handler at all.
- **Fix:** "**Avatars.** DAO dispatches on `actor_on_before_hit` (`db.actor` only) and `monster_on_before_hit`
  (stalkers get only the Rebounder's transient `npc_on_before_hit`); the `CActor`-derived avatar is neither, so a
  host-side flash on an avatar runs no DAO handler. Check this for any mod that keys destructive behaviour off a
  before-hit class dispatch."

## R3. `dynamic_anomalies_overhaul.md`, NOP table, `clean_dynamic_anomalies_global` row | nit
- **Doc:** "`sim:release` on other levels, then `clean_artefacts_on_level`".
- **Code:** `clean_dynamic_anomalies_global` loops every level: `clean_artefacts_on_level(k)` first; the current
  level is only `disable_anomalies_on_level`; other levels get `sim:release` plus the `drx_da_anom_id_*` arm.
- **Fix:** "per level: `clean_artefacts_on_level`, then `sim:release` of the zones on every other level (the
  current level's are disabled)".

## R4. `dynamic_anomalies_overhaul.md`, Known gaps | loss
- **Source/ledger:** design §8 gate 4 (emission artefact-refresh half) and gate 6 (zone survival under a forced
  DAO clean on the peer); ledger §8 asked about gates 1, 3, 4, 5, 6.
- **(h):** names flicker parity, the flash jump and "the post-emission half" only. Gate 6 is not covered;
  gate 4's emission half is covered only if "post-emission half" meant both emission halves.
- **Fix:** add to Known gaps: "- **A forced DAO clean on the peer** (level re-entry with a populated
  `updated_anomaly_levels`): no zone should disappear peer-side; not run. †" — and, unless the user confirms
  (h) covers it: "- **An emission artefact refresh after a peer pickup** keeps the item in the peer's
  inventory: not run. †"

## R5. `pda_taskboard.md`, "What xrRazom proper provides" | loss (dependency)
- **Doc:** "How they work: [quest_task_sync.md](…#offer), [Accept](…#accept)."
- **Tree:** `quest_task_sync.md` Offer / Accept do not describe `xrr_request_task_availability`,
  `_G.xrr_task_sim_overrides`, the peer text helpers or the lock-first giver fallback; the text exists only as
  a proposal in `closeout_G_part_b.md` (c) for package Q. The ledger's decisions (no wire change, lock-first
  precedence, `_G` wrap completion) and the `xrr_quest_avail_full` staleness gap live only there.
- **Fix:** none in the note if (c) is applied before merge; the governing session must apply (c) (or the link
  points at sections that do not explain the mechanism). Record as a blocking hand-off in the close-out.

## R6. `pda_taskboard.md`, "Our patch", Sim sections bullet | nit
- **Doc:** "**Sim sections (host).** Copies …"
- **Code:** `xrr_patch_pda_taskboard.script` `on_game_start` fills `_G.xrr_task_sim_overrides` on every machine;
  only the host's `OnQuestListRequest` (`xrr_patch_quests.script`) reads it.
- **Fix:** "**Sim sections.** Copies the mod's six `actually_is_sim` sections into `_G.xrr_task_sim_overrides`,
  which the host's `OnQuestListRequest` reads."

## R7. `experience_framework.md`, "The player's progression persists" | nit
- **Doc:** "`traits_savedata` is copy class: fresh only at session boundaries."
- **Code:** `experience_tasks.script` `save_state` rebuilds `tasks_manager` and copies `last_ctime`
  (`CTime_to_table`); `session_lifecycle.md` known gaps lists `last_ctime` as copy class too.
- **Fix:** "`traits_savedata` and `tasks_manager.last_ctime` are copy class: fresh only at session boundaries
  ([the peer's m_data](../../guides/session_lifecycle.md#the-peers-m_data))."

## R8. `mags_redux.md`, untouched paragraphs | nit (rule: no line numbers)
- **Doc:** still carries `script_storage.cpp:43`, `alife_simulator_script.cpp:633`, `xrr_mirror_registry.cpp:364`,
  `xrr_entity_release.cpp:88` `host_owns` (now ~line 145: stale), `magazines.script:474`, `magazines_mcm.script:108`.
  The `:510` / `:507` refs in the quoted crash evidence and the log line are evidence, keep them.
- **Fix:** drop the `:N` suffix on the xrRazom/engine refs (`script_storage.cpp`, `alife_simulator_script.cpp`
  `xrr_gated_spawn_item2`, `xrr_mirror_registry.cpp`, `xrr_entity_release.cpp` `host_owns`) and on
  `magazines.script` `eject_magazine` / `magazines_mcm.script`.

## R9. `src/xrGame/xrRazom/sync/xrr_entity_release.cpp`, `host_owns` comment | nit
- **Comment:** `// host world fixtures (script-created, parentless)`.
- **Code:** `xrr_is_static_world_seed_se` (`sync/xrr_world_seed.cpp`) = parentless, `m_tSpawnID == -1`
  (not all.spawn), saveable or a zone, and not an item / creature / squad / break debris. "Script-created" is
  close but the test is "not from all.spawn".
- **Fix (optional):** `// runtime-minted parentless world objects (not all.spawn)`.

## R10. `xrRazom/gamedata/scripts/xrr_patch_quests.script`, `apply()` comment | nit
- Content verified: `_G.xrr_quest_avail_full` is written by the `QUEST_LIST_RESPONSE` handler, which both the
  dialog and `xrr_request_task_availability` trigger. The line is ~117 columns.
- **Fix (optional):** wrap to two lines: `-- The peer filters the host's snapshot, refreshed by each`
  / `-- QUEST_LIST_RESPONSE (dialog open or a board refresh).`

## R11. `mags_redux.md` §7, `carried_mags` rider bullet | nit (dependency)
- **Doc:** "Cases 1–4 are rows in `docs/plans/code_issues_to_revalidate.md`."
- **Tree:** only case 1 is a row today (owner I, "carried-mags reconcile runs on the host too"); cases 2–4 exist
  only as proposed rows in `closeout_G_part_c.md`.
- **Fix:** none if the close-out rows land before merge; otherwise "Case 1 is a row in …; cases 2–4 are
  proposed there."

## Checked and correct (no finding)
- DAO: all nine `PEER_NOP` names exist in `drx_da_main.script`; `gate_peer_lifecycle` / `XrrIsConnected()`;
  flash roll, `XrrIsClient()` → `xrr_use_intent.request{verb="drx_da:flash_time"}`, `FLASH_DEDUPE_MS` 10 s,
  `on_flash_time_intent` bounds and log lines; `change_game_time` → `xrr_time_advance_blocked` /
  `xrr_on_engine_time_advanced`; `host_owns` doors (`alife():release`, `DestroyObject`, `_G.alife_release` via
  `xrr_is_host_owned`, srm `release`); `xrr_gated_create` log; MCM declares; `on_peer_item_take`; the code-issue
  row for the flash path (`closeout_G_part_a.md`). All anchors resolve.
- Taskboard: profile lines/priority, 478's `get_nearby_npcs` / `add_by_sid` / `actually_is_sim` /
  `prepare_task` / `get_long_task_description` (`mechanic_task` → `job_descr`) /
  `clear_task_that_already_eccepted` (`table` shadow), `z_taskboard_overrides` (`on_game_load`
  `create_overrides`, stolen 0-delay events, `IsShown()` capture), patch wiring, 5 s timeout, `pcall` in
  `avail_req_finish`. Gates per (h).
- Experience Framework: sub-key list, merge-not-replace in `xrr_peer_mdata_apply`, `GetBaseNPCLevel`,
  `Stalker_OnBeforeHit` returning unscaled for an attacker with no `NPCs[]` entry, profile `-` line.
- New Tasks / Living Fire: `install_peer_spawn_guard`, `skip` / `wrapped` table matches the code,
  `prometheus_kill_actor` replacement + `hit_already` latch, quake relay (cam id 3, 6 s), `object_flags = 31`
  in 463's `nta_utils`, `destroy_with_explosion` → srm, `grok_bo.invincible_npcs_sections`; D1 per (h); review
  findings 1/4 and CI-G-3 in `closeout_G_part_a.md`; Sin-stalker † correct (not in (h)).
- PBA: §1 assignments, §4b trap, §4c (`dragon_eye_on_death`, `peer_death`, `pba:corpse`, `host_corpse` →
  `explode_corpse`, `claw_on_death`, `skull_miser_on_death`), §8 (`note_kill_bone`, `guard_thistle_hud`).
- Mags Redux diff: `host_settle`, `with_eject_timer_inline`, `mags:eject_ground` + `XrrPlayerIdentityCall`,
  `host_starter_mags` on `xrr_on_peer_new_character`, `print_err` shim, both `declare`s, reconcile constants,
  `s_mdata_hold_since`, `XRR_PEER_MDATA_VALUE_MAX`, `host_ground_eject`, `xrr_send_container_ready`,
  `fresh_rejoin`; all five magazine folders `-` in the profile (`Heavy Metal Magazines` ships no scripts).

Counts: 2 error (R1, R2), 2 loss (R4, R5), 7 nit (R3, R6, R7, R8, R9, R10, R11).
