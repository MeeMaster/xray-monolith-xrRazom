# Mod notes — PDA Taskboard (iTheon, lizzardman's custom build)

The live board is `478- Custom iTheon's PDA Taskboard - lizzardman`, over `293- PDA Taskboard - iTheon`;
both are enabled in the `G.A.M.M.A` profile, and so is `463- Tasks QoL Pack - Serious`. 478 wins every
file it ships (`pda_taskboard.script`, `ui_pda_taskboard_tab.script`, `z_taskboard_overrides.script`;
463's and 293's copies of the last two are shadowed). 293 supplies only `a_taskboard_utils.script` and
the MCM page (`pda_taskboard_mcm.script`, read by 478's `load_settings` through
`ui_mcm.get("pda_taskboard/" .. k)`); its own board never runs. Our patch is
`xrRazom/gamedata/scripts/mod_patches/xrr_patch_pda_taskboard.script`, written against 478's shapes.

## How the board works

The board is a headless dialog, run once per nearby NPC (`478/pda_taskboard.script`):

- `refresh_tasks` → `get_nearby_npcs` → `trigger_generate_available_tasks`, which calls
  `axr_task_manager.generate_available_tasks` per NPC with `currently_processed_npc_id` set.
- `get_prepared_task_data` brackets the rows with `z_taskboard_overrides.StartOverride` /
  `StopOverride`. `prepare_task` runs each row's `on_job_descr` and `trigger_fetch_func` and sets
  `task.details_id = z_taskboard_overrides.GetID()`. The stolen `CreateTimeEvent` closures replay a frame
  later into a `give_talk_message2` capture (`z_taskboard_overrides.script` `CreateTimeEventOverride`,
  `ExecuteStolenFunctions`). The row body is `get_long_task_description`.
- `get_nearby_npcs`: `level.iterate_nearest` within the MCM `scanning_range`, stalkers alive and not
  enemy, minus `excluded_npc_sections`, companions only if `companions_give_tasks`; plus Sidorovich
  (`esc_m_trader`) and Forester (`red_tech_forester`) by story id through `db.storage[id].object`
  (`add_by_sid`).
- `actually_is_sim`, a module local of six sections, makes those NPCs generate as sim.
- UI (`478/ui_pda_taskboard_tab.script`): `pda_taskboard_tab:OnBtnRefreshClicked` clears the list, calls
  `refresh_tasks` and draws from a 0.05 s `CreateTimeEvent`; `RefreshTaskList` greys out "limit reached"
  rows (`dialogs.has_tasks_by_npc`) and reads `get_details`; `OnTaskClicked` → `accept_task`.
- `accept_task(task_id, npc_id)` sets `currently_processed_npc_id` and calls
  `task_manager.get_task_manager():give_task(task_id, npc_id)` with the row's real npc id.

The mod's `create_overrides` rewires `get_speaker`, `mob_trade.GetTalkingNpc` and `db.actor:is_talking`
game-wide while that id is set: [Speaker override and sim givers](#speaker-override-and-sim-givers).
Its `GetTalkingNpc` wrap is installed from `on_game_load`, after our `apply()`. Our `GetTalkingNpc` and
`get_speaker` wrap the installed originals, so the order no longer matters and both wraps chain †
([HOOK_SURFACE.md](../HOOK_SURFACE.md#capture-timing-audit)).

## Speaker override and sim givers

**Vanilla (GAMMA): the PDA Taskboard rewires "who is the player talking to" for the whole game.**
`478- Custom iTheon's PDA Taskboard` replaces, in `z_taskboard_overrides.create_overrides`, the three
functions every mod uses to ask that question. While `pda_taskboard.get_currently_processed_npc_id()`
returns an id:
- `_G.get_speaker` and `mob_trade.GetTalkingNpc` return that NPC;
- `db.actor:is_talking()` returns true.

The mod sets that private local only inside its own `prepare_task`, `accept_task` and
`trigger_generate_available_tasks`. Making `get_currently_processed_npc_id` return an id at any other
time, even for one call, puts the actor "in conversation" game-wide. A peer that did this to render a
task got a PDA that opened empty, with no tabs and no cursor, and no Lua error.

**xrRazom: never fake `get_currently_processed_npc_id`.** `xrr_patch_pda_taskboard.script` renders a
peer's task row from the host's capture instead. Treat any mod global that answers "who is the player
talking to" the same way: design the peer path so it needs no speaker.

**xrRazom: whether a giver offers sim tasks is decided by the giver NPC's section name.**
`xrr_patch_quests.script` treats an NPC as a sim giver when its section contains `sim_` or `simulation_`
or is in `_G.xrr_task_sim_overrides`. `xrr_patch_pda_taskboard.script` adds the taskboard's own sim-giver
NPC sections (`ACTUALLY_IS_SIM`, a copy of its module-local `actually_is_sim`).

## What xrRazom proper provides

Off-dialog availability and off-dialog accept are general, not part of this patch:
`xrr_request_task_availability` (one `QUEST_LIST_REQUEST` per NPC id, 5 s timeout), the
`_G.xrr_task_sim_overrides` seam the host's `OnQuestListRequest` reads for `is_sim`, the peer text
helpers `xrr_peer_task_offer_preview` / `xrr_peer_task_long_description` /
`xrr_peer_render_fetch_preview`, and the `CRandomTask:give_task` fallback that sends a real npc-id giver
when no dialog lock is held (all in `xrr_patch_quests.script`). How they work:
[quest_task_sync.md](../../guides/quest_task_sync.md#offer), [Accept](../../guides/quest_task_sync.md#accept).

## Our patch

Self-applied from its own `on_game_start`, gated on the presence of `pda_taskboard` and
`ui_pda_taskboard_tab.pda_taskboard_tab`, so with 293 alone it is inert.

- **Refresh (peer).** `on_refresh_clicked`, installed as a table entry on
  `pda_taskboard_tab.OnBtnRefreshClicked` because the window is built lazily: clears the list, collects
  ids from the mod's own `pda_taskboard.get_nearby_npcs()` and calls `xrr_request_task_availability`. Its
  callback runs `pda_taskboard.refresh_tasks()` and `self:DrawCategoryList()`. This replaces the
  original's 0.05 s draw timer: the data the peer's `generate_available_tasks` rebuilds from does not
  exist until the host answers.
- **Row text (peer).** `prepare_task` skips the original: no `on_job_descr` (it has world side effects for
  every scanned NPC) and no faked `currently_processed_npc_id`. It calls `xrr_peer_render_fetch_preview`,
  which renders the fetch "needs:" line from the host-synced `<tid>_fetch` (the mod's stealer can capture
  it), and sets the body from the mod's own `get_long_task_description` with `dialogs._FETCH_TEXT` set
  from that var, so a `*mechanic_task*` shows `job_descr` as on the host (`tools/xrr_test/tests/gamma_patch_fixes.lua`). Without that function it falls
  back to `xrr_peer_task_long_description`.
- **Details (peer).** `get_details` asks the original first when the row has a `details_id` (the stolen
  queue replays a frame later and only while the PDA is shown, so an id is not proof); else the host's
  capture through `xrr_peer_task_offer_preview`; else the original (igi tasks, categories that post no
  iconed message).
- **Sim sections.** Copies the mod's six `actually_is_sim` sections into
  `_G.xrr_task_sim_overrides`, which the host's `OnQuestListRequest` reads.
- **Accept** needs no glue: the mod passes a real npc id, which the general fallback sends.
- **MCM.** `xrr_mcm_authority.script` declares `pda_taskboard` host-authored: the scan radius and
  companions-give-tasks are the host's.

Verified in-game on host + peer: a fetch row's item name matches the host's, host and solo regression,
Refresh spam, the timeout path, and Sidorovich / Forester on a peer's board.

### Decisions

- **The general half is xrRazom proper**, the patch is thin glue: any mod that generates or gives tasks
  off-dialog reuses it.
- **Never fake `get_currently_processed_npc_id`** ([why](#speaker-override-and-sim-givers)).
  The gap it would close needs a `fetch_func` whose var is not `<task_id>_fetch`; none in the set.
- **Mod data stays in the mod patch.** The six sim sections are duplicated here; the seam in
  `xrr_patch_quests.script` carries none.
- **The patch targets 478 only.** If the modlist reorders, it is rewritten against whichever file wins.

## Known gaps

- On a peer, vanilla `generate_ongoing_tasks` overwrites the `ongoing_tasks[id]` the host's response
  wrote. Harmless: both derive from the shared journal.
- The availability callback can fire up to 5 s later, after the PDA closed; `DrawCategoryList` then runs
  on a hidden tab, inside `avail_req_finish`'s `pcall`.
- The mod's own bug: `clear_task_that_already_eccepted` names its loop variable `table`, so `table.insert`
  throws once a listed row is already in `task_info`. Low risk on a peer, whose
  `generate_available_tasks` already drops held tasks.
