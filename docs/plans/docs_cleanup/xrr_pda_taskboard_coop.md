# Ledger: docs/designs/features/xrr_pda_taskboard_coop.md

Package G. Target `docs/gamma/mods/pda_taskboard.md` (new mod note). Lua paths under
`xrRazom/gamedata/scripts/`; `PQ` = `xrr_patch_quests.script`, `PTB` = `xrr_patch_pda_taskboard.script`.
Mod paths under `D:\GAMMA\mods\478- Custom iTheon's PDA Taskboard - lizzardman\gamedata\scripts\`
(`478/`) unless named otherwise.

## 1. Verdict

**FOLD → `gamma/mods/pda_taskboard.md`**, with one split the scope row does not name: Parts A and B
are xrRazom proper (general off-dialog availability + off-dialog accept, commit baf3fd5b5) and
`guides/quest_task_sync.md` "Offer" / "Accept" do not describe them yet (Offer step 1 says the request
comes only from `GUI_on_show`; Accept step 1 says only "with the NPC's host id"). Recommended: the
general mechanism goes into `quest_task_sync.md` (3–4 lines in Offer + Accept + one known gap), the
mod note holds the mod's shapes and Part C, and links to the guide. If package G must not touch
`quest_task_sync.md` (package Q owns it, already committed), the G writer appends the lines there in its
own commit or hands them to the governing session. Nothing stays in `designs/`.

All three parts are built: baf3fd5b5 (A+B), 5df884710 (C), later revised by 9355b4ba9 (fetch preview)
and a9fb8c619 (get_details order), self-applied since e923cf77b.

## 2. Which mod is live (settled)

`D:\GAMMA\profiles\G.A.M.M.A\modlist.txt` (MO2: higher line = higher priority, `+` = enabled):
- line 140 `+478- Custom iTheon's PDA Taskboard - lizzardman`
- line 141 `+463- Tasks QoL Pack - Serious`
- line 548 `+293- PDA Taskboard - iTheon`

All three enabled. 478 wins every file it ships. Byte-compare of the flattened peer
(`D:\Games\Anomaly GAMMA Peer\gamedata\scripts\`, `$XrrGammaPeerRoot`):

| Script | Winner |
|---|---|
| `pda_taskboard.script` | 478 (only 478 ships it) |
| `ui_pda_taskboard_tab.script` | 478 (463 and 293 also ship one, shadowed) |
| `z_taskboard_overrides.script` | 478 (463 and 293 also ship one, shadowed) |
| `a_taskboard_utils.script`, `pda_taskboard_mcm.script` | 293 (only 293 ships them) |
| `optimized_time_events.script` | **`G.A.M.M.A. Arti Recipes Overhaul`**, not 293 (contradiction C2) |

So 293 is a support library for 478 in GAMMA (MCM page + utils); its own board UI never runs. The patch
is written against 478's shapes. `PTB` `on_game_start` is presence-gated on `pda_taskboard` and
`ui_pda_taskboard_tab.pda_taskboard_tab`, so with 293 alone (no 478 → no `pda_taskboard` module) it is
inert.

## 3. Facts to fold

### Mod note — the mod (478)
- The board is a headless dialog: `pda_taskboard.refresh_tasks` → `get_nearby_npcs` →
  `trigger_generate_available_tasks` (calls `axr_task_manager.generate_available_tasks` per NPC, with
  `currently_processed_npc_id` set) → `get_prepared_task_data` → `z_taskboard_overrides.StartOverride`,
  `prepare_task` per row (runs `on_job_descr` + `trigger_fetch_func`), `task.details_id =
  z_taskboard_overrides.GetID()`, `StopOverride` (stolen closures replay a frame later into
  `give_talk_message2` capture). Anchors: `478/pda_taskboard.script` `refresh_tasks`, `prepare_task`,
  `get_long_task_description`; `478/z_taskboard_overrides.script` `CreateTimeEventOverride`,
  `StartOverride`, `StopOverride`, `GetID`, `ExecuteStolenFunctions`, `create_overrides`.
- `get_nearby_npcs`: `level.iterate_nearest` within MCM `scanning_range`, stalkers alive and not enemy,
  minus `excluded_npc_sections`, companions only if `companions_give_tasks`; plus Sidorovich
  (`esc_m_trader`) and Forester (`red_tech_forester`) by story id via `db.storage[id].object`
  (`add_by_sid`).
- `actually_is_sim` (module local, six sections) makes those NPCs generate as sim
  (`trigger_generate_available_tasks`).
- UI: `478/ui_pda_taskboard_tab.script` `pda_taskboard_tab:OnBtnRefreshClicked` (clears the list,
  `backend.refresh_tasks()`, draws from a 0.05 s `CreateTimeEvent`), `RefreshTaskList`
  (`dialogs.has_tasks_by_npc` for the "limit reached" grey-out, `backend.get_details`),
  `OnTaskClicked` → `backend.accept_task`.
- Accept: `pda_taskboard.accept_task(task_id, npc_id)` sets `currently_processed_npc_id`, calls
  `task_manager.get_task_manager():give_task(task_id, npc_id)` with the row's real npc id.
- The speaker rewiring (`create_overrides`: `get_speaker`, `mob_trade.GetTalkingNpc`,
  `db.actor.is_talking`) is ALREADY in `engine/ui-dxml-fonts.md` "The PDA taskboard" and the wrap order
  vs our `apply()` is ALREADY in `gamma/HOOK_SURFACE.md` (refuted-collision bullet). Link, don't repeat.
- Mod's own bug (not ours): `clear_task_that_already_eccepted` names its loop variable `table`, so
  `table.insert` throws `attempt to call field 'insert' (a nil value)` once a listed row is already in
  `task_info` (`478/pda_taskboard.script` `clear_task_that_already_eccepted`; still present). On a peer
  the risk is low: the peer's `generate_available_tasks` already drops held tasks (below).
- MCM page comes from 293 (`pda_taskboard_mcm.script`); 478's `load_settings` reads
  `ui_mcm.get("pda_taskboard/" .. k)`.

### Mod note — our patch (`PTB`)
- `on_refresh_clicked` (peer only, `XrrIsClient()`): clears the list, collects ids from the mod's own
  `pda_taskboard.get_nearby_npcs()`, calls `xrr_request_task_availability(ids, cb)`; `cb` runs
  `pda_taskboard.refresh_tasks()` + `self:DrawCategoryList()`. Replaces the original's 0.05 s timer.
  Installed by table entry on `ui_pda_taskboard_tab.pda_taskboard_tab.OnBtnRefreshClicked`, because the
  window is built lazily.
- `prepare_task` (peer): skips the original (no `on_job_descr`, no faked
  `currently_processed_npc_id`); calls `xrr_peer_render_fetch_preview(task_id)` (renders the fetch
  "needs:" line from the host-synced `<tid>_fetch`, which the mod's stealer can capture), then sets
  `task_data.task_description = xrr_peer_task_long_description(task_id)`.
- `get_details` (peer): if the row has a `details_id`, asks the original first (the stolen queue
  replays a frame later and only while the PDA is shown, so an id is not proof); else the host capture
  via `xrr_peer_task_offer_preview` → `{task_title, task_details, task_icon}`; else falls through to the
  original (igi tasks, categories that post no iconed message).
- Host side: registers the six `ACTUALLY_IS_SIM` sections into `_G.xrr_task_sim_overrides` (copy of the
  mod's local; mod data stays in the mod patch).
- Accept needs no glue: the mod passes a real npc id; Part B's fallback uses it.
- Self-applies from its own `on_game_start` (no `xrr_callbacks` entry; `grep pda_taskboard` finds only
  `PTB` and `xrr_mcm_authority.script`).
- MCM: `xrr_mcm_authority.script` `declare("pda_taskboard", "host")` — scan radius and
  companions-give-tasks are host-authored (f28c19611). **Write this, not the design's "per-machine".**

### quest_task_sync.md — xrRazom proper (Parts A, B)
- **ADD (Offer)**: besides the dialog, a peer can request availability off-dialog:
  `xrr_request_task_availability(ids, on_complete)` (`PQ`, exported via `_G`) sends one
  `QUEST_LIST_REQUEST` per id, completes when every id is answered or after `AVAIL_REQ_TIMEOUT` = 5 s
  (the host sends no reply for an id `level.object_by_id` can't resolve, or when the generation throws,
  `OnQuestListRequest`); a second call while a batch is in flight returns false (not queued). Progress
  is observed by wrapping the `_G.OnQuestListResponse` binding after assignment (dispatcher resolves by
  name each call) → `avail_req_note_answer`. Session cleanup drops the batch (`xrr_register_cleanup`
  block in `apply()`). No wire change: same message, N requests.
- **ADD (Offer)**: host `OnQuestListRequest` computes `is_sim` as
  `_G.xrr_task_sim_overrides[section]` (empty by default, filled by mod patches) or the `sim_` /
  `simulation_` name rule.
- **ADD (Accept)**: the peer's `CRandomTask:give_task` wrap takes the giver from the dialog lock
  (`xrr_pending_npc_lock_host_id`) first — on the dialog path `task_giver_id` is usually a squad id —
  and falls back to `task_giver_id` only when no lock is held and it is a number in (0, 65535) that
  `level.object_by_id` resolves; otherwise logs `give_task PEER id=… no lock host_id, not sent`. The
  guide's Local-tasks line ("sent … from any giver with a live npc id") already alludes to this.
- **ADD (Offer)**: exported peer text helpers shared by dialog and board:
  `xrr_peer_task_offer_preview` (host capture, `UnpackI18nText` applied), `xrr_peer_task_long_description`
  (reads `task_manager.task_ini` `fetch_descr` + synced `<tid>_fetch`, else `job_descr`),
  `xrr_peer_render_fetch_preview`; `peer_task_text` (local in `apply()`) calls all three.
  The guide's "Fetch previews are the exception" paragraph ALREADY covers the fetch render.
- **ADD (known gap)**: `_G.xrr_quest_avail_full` is cleared only on session cleanup; entries for NPCs
  long out of range linger, so a stale dialog can offer a task the host has since given away. Each
  board refresh or dialog open re-fetches.

## 4. Decisions worth keeping (mod note, or guide for the general ones)

- **General gap, not a mod patch**: off-dialog availability/accept are xrRazom proper; the mod patch is
  thin glue. (Guide.)
- **No wire change**: N × `QUEST_LIST_REQUEST`, not a batched request with a sentinel completion — the
  peer needs a timeout anyway (host may not reply), so the sentinel buys nothing and the shape change
  would break old installs. Revisit only if a caller needs request counts where head-of-line blocking
  matters. (Guide.)
- **Lock-first giver precedence**: preferring the argument would send a squad id on the dialog path and
  put the host's peer-dialog window on an id that resolves to nil. (Guide.)
- **Completion via a post-assignment `_G` wrap**, not a registered callback or cached ref. (Guide.)
- **Never fake `get_currently_processed_npc_id`** (already in `engine/ui-dxml-fonts.md`; the mod note
  links it). The gap it would close needs a `fetch_func` whose var is not `<task_id>_fetch` — none in
  the set (a9fb8c619).
- **Mod data in the mod patch**: the six sim sections are duplicated in `PTB`, the seam in `PQ` carries
  none.
- **Patch targets 478 only**; if the modlist reorders, Part C is rewritten against whichever file wins.

## 5. Open items

| Item | State | Home |
|---|---|---|
| `xrr_quest_avail_full` never invalidated (staleness window) | open, code confirms (`PQ` cleanup only) | `quest_task_sync.md` known gaps |
| `generate_ongoing_tasks` runs vanilla on the peer and overwrites the `ongoing_tasks[id]` the response wrote; harmless (derived from the shared journal) | by design | mod note one-liner or drop |
| Sidorovich / Forester on a peer's board (`add_by_sid` reads `db.storage[id].object`) | code reading: a mirror's `net_Spawn` still runs binder/xr_logic setup (`engine/actor-avatar-npc.md` "Callbacks past the binder gate"), so likely present; never observed in-game | mod note, `†` |
| Peer board body for a `mechanic_task` differs from the host's board (see D2) | suspected, cosmetic | `code_issues_to_revalidate.md` |
| Gates 2 (fetch row), 5, 6, 7 | records disagree | ask the user (§9) |
| `INVESTIGATION_RESULTS.md` REVIEW rows for 478 and 293 | stale: resolved by baf3fd5b5 + 5df884710 | package G (contradictions_G_2) |
| `SUPPORT_STATUS.md` 293 row claims "user-verified … mod 293 by name" | misleading: 293's board never runs in GAMMA | package G (contradictions_G_2) |

## 6. Contradictions (also in `contradictions_G_2.md`)

- **C1 modlist lines.** Doc §1: 478 line 131, 463 line 132, 293 line 539. Now: 140 / 141 / 548. Order
  unchanged; drift only.
- **C2 `optimized_time_events.script` winner.** Doc §1: 293. Peer flatten matches
  `G.A.M.M.A. Arti Recipes Overhaul`. Irrelevant to the patch; write the current winner or omit.
- **C3 scanning range per machine.** Doc §7: "Scanning range is per-machine MCM … needs no MCM sync".
  Code: `xrr_mcm_authority.script` declares `pda_taskboard` host-authored (f28c19611).
- **C4 peer `prepare_task` leaves `details_id` nil and never runs `trigger_fetch_func`.** Doc §6 Part C
  item 2. Code: `PTB` `prepare_task` calls `xrr_peer_render_fetch_preview` (runs
  `axr_task_manager.trigger_fetch_func` with the synced item, 9355b4ba9), so the mod's stealer can mint a
  `details_id`; `get_details` asks the original first when one exists (a9fb8c619).
- **C5 long description source.** Doc §6 B2: `get_fetch_task_description` / `get_task_job_description`
  (CFG_CACHE reads). Code: `xrr_peer_task_long_description` reads `task_manager.task_ini` keys directly;
  no `_FETCH_TEXT` global involved (as the design intended).
- **C6 class membership.** Doc §4: `128- Guide Tasks Fix`, `477- Tasks Guide Spot`, `403- New Tasks`
  are in the off-dialog-availability class. Grep of `D:\GAMMA\mods` for `generate_available_tasks`: none
  of the three calls it. Callers: 478, 293/463 (shadowed UI), `222- Warfare` / Duty Expansion /
  Darkasleif `dialogs.script` (dialog path), `483- Alife Plus` (disabled, `-` line 417). Drop the list.
- **C7 status line.** Doc: "Gate coverage at merge … 2 partial, 5, 6, 7 not exercised".
  `SUPPORT_STATUS.md` 478 row: "Directly user-verified"; a9fb8c619 body: "Verified in-game on host + one
  peer". Ask the user.

## 7. Suspected code defects (→ `code_issues_to_revalidate.md`)

| Issue | Where | Status | Found by |
|---|---|---|---|
| The peer's board body for a `*mechanic_task*` uses `fetch_descr`; the mod's own `get_long_task_description` uses `job_descr` for those, so host and peer boards show different text for the same row (the peer matches the dialog text: the live GAMMA `dialogs.script` `text_npc_has_task` in the flattened peer is fetch-first too) | `xrr_patch_quests.script` `xrr_peer_task_long_description`; `478/pda_taskboard.script` `get_long_task_description` | confirmed in code; cosmetic | G |
| The availability callback can fire up to 5 s later, after the PDA closed; `self:DrawCategoryList()` then runs on a hidden tab (pcall'd in `avail_req_finish`, so at worst a log line) | `xrr_patch_pda_taskboard.script` `on_refresh_clicked`; `xrr_patch_quests.script` `avail_req_finish` | read only; low | G |

## 8. Wrong code comments

- `xrr_patch_quests.script`, `apply()`, comment on the peer `axr_task_manager.generate_available_tasks`
  override. Was: "The peer filters the host's snapshot, refreshed only on dialog (re)open." Proposed:
  "The peer filters the host's snapshot, refreshed by each QUEST_LIST_RESPONSE (dialog open or a board
  refresh)."

## 9. Ask the user

1. Taskboard gates: design says at merge 1, 3, 4 proven; 2 partial (no fetch row exercised); 5 (host +
   solo regression), 6 (Refresh spam), 7 (stale ids / timeout) not exercised. `SUPPORT_STATUS.md` says
   "directly user-verified"; a9fb8c619 says "verified in-game on host + one peer" (after the fetch fix).
   Which have run since? In particular: a fetch row's item name matching the host's, and the timeout path.
2. Do Sidorovich / Forester appear on a peer's board?

## 10. Drop list

§2 step-by-step with line refs (the mod note gets the function-level shape above), §3 root-cause
narrative (as built now), §5 rejected-batch details beyond the one decision, §6 code sketches, §8 gate
plan, as-built deviation preamble (5 s and the `type()` check are in the code; the `type()` check is the
one fact worth a clause: the fallback tests `type(task_giver_id) == "number"` because a non-number giver
from another mod would throw after the local give already ran).
