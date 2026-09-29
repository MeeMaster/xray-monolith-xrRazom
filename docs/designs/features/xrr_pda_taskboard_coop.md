# iTheon's PDA Taskboard in co-op — design

Status: **implemented** 2026-08-12, rev 2 (design review: B1 precedence inverted,
host is_sim seam added, part C fallback + tracker seam named).
Symptom: a peer's taskboard is empty; it lists tasks only from NPCs that peer has
personally opened a dialog with.
Context: `docs/gamma/HOOK_SURFACE.md`, `docs/designs/features/xrr_task_replication_guards.md`
(the sibling task-replication work), CLAUDE.md § *GAMMA mod-issue triage*.

**As built**, two deviations from §6:

- The batch deadline is **5 s**, not the ~2 s sketched in Part A. A cold ~20-NPC
  refresh measured 1.7 s of host-side generation; since completion is driven by
  the answer count, the deadline only matters when a reply is never coming, so
  the margin is free.
- B1's fallback tests `type(task_giver_id) == "number"` before the range check.
  This is the first code to compare that argument numerically, and a non-number
  giver from any of ~577 mods would otherwise throw *after* the local give already
  ran.

Gate coverage (§8) at merge: **1, 3, 4 proven** host+peer — 65/65 request/response
across three refreshes, `is_sim=true` on four of the six override sections, and one
board accept plus one dialog accept resolving the same giver id on the same NPC.
**2 partial** (lists match the host's; no fetch task was ever exercised, so the
`<tid>_fetch` → `strformat` branch has not run in-game). **5, 6, 7 not exercised**;
7's timeout path is covered only by an offline harness over the extracted source.

## 1. Which mod is actually live

Three mods in the GAMMA list ship a taskboard. The one that runs is **lizzardman's
`478- Custom iTheon's PDA Taskboard`** — modlist line 131, above `463- Tasks QoL Pack`
(line 132) and iTheon's original `293- PDA Taskboard` (line 539). Verified by
byte-comparing the flattened peer install `D:\Games\Anomaly GAMMA Peer\gamedata\scripts\`
against each candidate:

| Script | Winner |
| --- | --- |
| `pda_taskboard.script` | 478 (only 478 has it) |
| `ui_pda_taskboard_tab.script` | 478 |
| `z_taskboard_overrides.script` | 478 |
| `a_taskboard_utils.script`, `optimized_time_events.script`, `pda_taskboard_mcm.script` | 293 |

Any patch must be written against **478's** shapes. 293's `ui_pda_taskboard_tab.script`
is a different, larger file (491 lines vs 241) with a different row model — reading the
wrong one will produce a patch that hooks nothing.

## 2. How the mod works

**The taskboard is a headless dialog.** It fakes a conversation with each nearby NPC so
it can run the same code the talk window runs, then captures the offer message instead of
letting it render.

1. **`pda_taskboard.get_nearby_npcs()`** (`:136`) — `level.iterate_nearest(db.actor:position(),
   config.scanning_range, …)`, keeping objects where `IsStalker(obj) and obj:alive() and
   obj:relation(db.actor) ~= game_object.enemy`, minus an excluded-section list, minus
   companions unless `companions_give_tasks`. Then Sidorovich and Forester are added by
   story id via `db.storage[id].object`. `scanning_range` is MCM, default **100 m**,
   range 50–300.
2. **`trigger_generate_available_tasks(npc_list)`** (`:169`) — per NPC, sets
   `currently_processed_npc_id` and calls `axr_task_manager.generate_available_tasks(npc,
   is_sim)`, which fills `axr_task_manager.available_tasks[npc_id]` by walking `CFG_CACHE`
   for ids prefixed with the NPC's task section, filtered on `task_info[task_id] == nil`
   and `has_completed_task_prerequisites`. For sim NPCs the offer is latched by a per-NPC
   RNG roll stored as `db.storage[id].dyn_quest_rand`.
3. **`get_prepared_task_data(npc_list)`** (`:205`) — reads that table back and buckets each
   task id by category: `task_category_override`, else the function name parsed out of
   `on_job_descr` / `fetch_func`, normalized through `normalizer`, defaulting to `rest`.
4. **`z_taskboard_overrides.StartOverride()`** (`:115`) flips a flag that makes
   `CreateTimeEventOverride` — installed over `CreateTimeEvent` inside ~20 task modules by
   `InstallOverride()` (`:107`) — **steal** any `time == 0` closure instead of scheduling it.
   `prepare_task()` (`pda_taskboard:227`) then runs the task's `on_job_descr` condlist for
   real and `axr_task_manager.trigger_fetch_func` for fetch tasks, and takes the long text
   from `get_long_task_description()` (`:246`) = `strformat(get_fetch_task_description ||
   get_task_job_description, dialogs._FETCH_TEXT)`. `StopOverride()` (`:122`) schedules
   `ExecuteStolenFunctions`, which replays each stolen closure with
   `tasks_details_capture_next = true`, so the overridden `db.actor.give_talk_message2`
   (`z_taskboard_overrides:37`) harvests `{task_title, task_details, task_icon}` into
   `tasks_details`; `task.details_id` indexes it.
5. To make step 4 work at all, `create_overrides()` also overrides
   `mob_trade.GetTalkingNpc`, `db.actor.is_talking` and `_G.get_speaker` to resolve to
   `currently_processed_npc_id`.
6. **UI** (`ui_pda_taskboard_tab:91`) — per row: `level.object_by_id(task.npc_id)` for
   icon/name/community, `dialogs.has_tasks_by_npc(npc)` for the greyed-out "limit reached"
   state, `get_details(task)` for title/details/icon, `task.task_description` for the body.
7. **Accept** (`:110` → `pda_taskboard.accept_task:80`) —
   `task_manager.get_task_manager():give_task(task_id, npc_id)`.

So it relies on exactly three things:

- **A.** `available_tasks` populated for NPCs the player never talked to.
- **B.** Task-init effects (`on_job_descr`, `trigger_fetch_func`) being runnable locally.
- **C.** `give_task` accepting an arbitrary giver id with no dialog open.

On a peer, all three are host-only.

## 3. Root cause

### 3.1 A — availability is dialog-scoped (the reported symptom)

[xrr_patch_quests.script:608](../../../xrRazom/gamedata/scripts/xrr_patch_quests.script:608)
replaces `generate_available_tasks` on the peer with a pure local filter over
`_G.xrr_quest_avail_full[npc_id]`. That cache is written **only** by `OnQuestListResponse`
([:1928](../../../xrRazom/gamedata/scripts/xrr_patch_quests.script:1928)), which fires only in
reply to `SendQuestListRequest`, which is sent from exactly one place — `GUI_on_show("Dialog")`
for the currently-locked NPC
([:1801](../../../xrRazom/gamedata/scripts/xrr_patch_quests.script:1801)).

- NPC never talked to → cache nil → `rebuilt = {}` → `available_tasks[id] = {}` → the
  category list is empty.
- NPC talked to earlier this session → cache present → its tasks appear.

That is the symptom verbatim, and it also proves the rest of the board already works on a
peer: the nearby scan finds mirrors, `IsStalker`/`relation` behave, rows render.

The peer-side override is *correct as far as it goes* — availability is host state (the
`dyn_quest_rand` latch, `db.storage[id].section_logic`, the host's `task_info` at
generation time). The bug is that our transport for it is scoped to one NPC and triggered
by a UI event rather than by a data need.

### 3.2 B — task-init effects are NOPed on peers

`prepare_task` runs `on_job_descr` locally. On a peer,
[xrr_patch_task_guards.script:45](../../../xrRazom/gamedata/scripts/xrr_patch_task_guards.script:45)
returns `nil` from `setup_smart_control_task`, `on_init_delivery_task`,
`on_init_fate_task`, `drx_sl_create_quest_stash`, `setup_top_10_task`,
`recover_mutant_data_location`, `pick_anomaly_scanner_field`, … — so nothing is stolen,
nothing is captured, and details render blank for those categories. The effects that are
*not* guarded are worse: they would execute real side effects on the peer for every task of
every scanned NPC, which is exactly the divergence the guard layer exists to prevent.

### 3.3 C — accept is silently dropped

The peer branch of `give_task` takes the giver from `xrr_pending_npc_lock_host_id()`
([:662](../../../xrRazom/gamedata/scripts/xrr_patch_quests.script:662)). A board accept has no
dialog, so the pending lock is 0 and the branch logs
`give_task PEER id=… no lock host_id, not sent`. The peer gives itself the task; the host
never hears about it. Shared journal broken, silently.

This one is invisible today — it is masked by 3.1, because the peer has no board rows to
click. It surfaces the instant availability is fixed.

## 4. Classification

**General gap, not a mod patch.** The class is:

> a mod needs task availability for NPCs the peer has not opened a dialog with — and,
> symmetrically, a peer accepts a task from a giver it is not in dialog with.

Other mods in the same class in this modlist: `128- Guide Tasks Fix`,
`477- Tasks Guide Spot`, `463- Tasks QoL Pack` (its own taskboard variant),
`403- New Tasks - iTheon`. Anything calling `generate_available_tasks` outside a dialog
lands in the same hole. Per the triage rules that is a structural fix in xrRazom proper,
with only thin glue as a per-mod patch.

**The reuse is already there.** `capture_offer_message`
([:523](../../../xrRazom/gamedata/scripts/xrr_patch_quests.script:523)) is the *same trick* as
`z_taskboard_overrides`: steal `CreateTimeEvent`, proxy `give_talk_message2`, harvest
`{caption, text, icon, templ}`. The host already runs it per available task and already
ships the result locale-portably in the QUEST_LIST_RESPONSE blob, alongside the
`<tid>_fetch` / `_fetch_count` vars from `collect_task_variables`
([xrr_quest_serialize.script:14](../../../xrRazom/gamedata/scripts/xrr_quest_serialize.script:14)).
And `peer_task_text` ([:1025](../../../xrRazom/gamedata/scripts/xrr_patch_quests.script:1025))
is already a peer-side reimplementation of `pda_taskboard.get_long_task_description`.
Nothing new needs inventing — the machinery needs **scope** and **exposure**.

## 5. Protocol decision: no wire change

`QUEST_LIST_REQUEST` (`u32 npc_host_id`) already means *"give me available tasks for NPC
X"* — [xrr_net_rpc.h:93](../../../src/xrGame/xrRazom/net/xrr_net_rpc.h:93),
[xrr_net_manager_send.cpp:363](../../src/xrGame/xrRazom/net/xrr_net_manager_send.cpp:363),
[xrr_rpc_pda.cpp:286](../../../src/xrGame/xrRazom/net/xrr_rpc_pda.cpp:286). The board needs it
for ~10 NPCs, so the peer sends N of them. **No enum slot, no payload change, no proto bump.**

Considered and rejected: widening the request to `u32 count` + `count × u32 ids` with a
`npc_host_id = 0xFFFFFFFF` sentinel response as batch-complete. It buys one completion
signal — but the peer needs a **timeout regardless**, because the host early-returns
*without replying* when `level.object_by_id(npc_host_id)` fails
([:1849](../../../xrRazom/gamedata/scripts/xrr_patch_quests.script:1849)). With a timeout in
place the sentinel is redundant, and the payload change would break wire compatibility with
any install on the old shape (the host would read the npc id as a count). Revisit only if a
caller ever needs a request count large enough for reliable-channel head-of-line blocking to
matter; ~10 is not it.

## 6. Design

Three parts. Parts A and B are xrRazom proper and go in **their own commit**, separate from
the mod patch in part C.

### Part A — off-dialog availability (xrRazom proper)

Export from `xrr_patch_quests.script`:

```
xrr_request_task_availability(ids, on_complete)
```

Peer-side. Sends one `XrrAlife():SendQuestListRequest(id)` per id, records the in-flight set
and a deadline, and calls `on_complete()` when every id has been answered **or** the deadline
passes (~2 s). `OnQuestListResponse`'s body needs no change — it already caches into
`xrr_quest_avail_full[id]`, which is precisely the board's data source. The completion
tracker observes it by **wrapping the `_G.OnQuestListResponse` assignment** after it is made
([:2085](../../../xrRazom/gamedata/scripts/xrr_patch_quests.script:2085)) — the C++ dispatcher
resolves the handler by name on every dispatch, so a post-assignment wrap sees each response;
a `RegisterScriptCallback`-style hook or a cached function ref would silently miss (the
`engine_script_callback_registry` rule). An in-flight guard makes a second call while one is
outstanding a no-op, so a mashed Refresh cannot stack requests.

Host-side: `OnQuestListRequest` is already re-entrant across dispatches — it opens and closes
the peer-dialog window per call
([:1854](../../../xrRazom/gamedata/scripts/xrr_patch_quests.script:1854) /
[:1895](../../../xrRazom/gamedata/scripts/xrr_patch_quests.script:1895)) under a `pcall`. It
gains one generic seam: the `is_sim` computation
([:1864](../../../xrRazom/gamedata/scripts/xrr_patch_quests.script:1864)) consults
`_G.xrr_task_sim_overrides[section]` (nil-safe, empty by default) before the name-based
fallback, so a mod patch can correct NPCs whose task pool doesn't follow the section-name
convention. xrRazom proper carries no mod data — the table is populated by part C (item 4);
with no patch loaded the computation is unchanged.

### Part B — off-dialog accept + exported peer text helpers (xrRazom proper)

**B1 — giver resolution.** In the `give_task` peer branch, keep the dialog lock as the
primary source and fall back to the explicit `task_giver_id` argument only when no lock is
held:

```lua
local host_id = xrr_pending_npc_lock_host_id()
if not (host_id and host_id > 0) then
    host_id = (task_giver_id and task_giver_id > 0 and task_giver_id < 65535
               and level.object_by_id(task_giver_id) ~= nil)
              and task_giver_id or nil
end
```

Why lock-first (rev 1 had the precedence reversed — that would have regressed the dialog
path):

- The dialog path's `task_giver_id` is usually **not** an object id. The main random-task
  accept (`axr_task_manager.npc_give_first_available_ordered_task`,
  `axr_task_manager.script:793`) and the DRX paths (`dialogs.script:441`, `:470`) pass
  `se_obj.group_id` when the NPC is squadded — nearly every stalker in GAMMA. A squad id
  passes a bare `< 65535` range check but is not a level object, so preferring the argument
  would send it on the wire and put the host's `set_peer_dialog_npc` window on an id that
  `level.object_by_id` resolves to nil — exactly the nil-speaker on_init failures that
  window exists to prevent ([:2002](../../../xrRazom/gamedata/scripts/xrr_patch_quests.script:2002)).
- With lock-first, the dialog path is byte-for-byte today's behaviour. The board path holds
  no lock (PDA and dialog UI are mutually exclusive), and `accept_task` passes the row's
  real `npc:id()` — a shared id (`xrr_npc_lock.cpp:187`: "the local id IS the host id"), so
  the fallback covers exactly the board case.
- The `level.object_by_id` validation makes a group-id giver from any future off-dialog
  caller degrade to today's "no lock host_id, not sent" behaviour instead of a bad wire send.
- `OnQuestAccept` ([:1960](../../../xrRazom/gamedata/scripts/xrr_patch_quests.script:1960)) takes
  the npc id straight off the wire and never consults the lock, so nothing host-side needs to
  change. Callers that pass no giver (`dialogs.script:32`) keep today's behaviour.

**B2 — text helpers.** `peer_task_text`
([:1025](../../../xrRazom/gamedata/scripts/xrr_patch_quests.script:1025)) is currently a `local`
inside `apply()` doing two separable jobs. Split them into exported functions and make
`peer_task_text` a caller of both, so dialog and board cannot drift:

- `xrr_peer_task_offer_preview(task_id)` → `{caption, text, icon, templ}` with
  `UnpackI18nText` already applied, or nil. (The replay-into-talk-menu `CreateTimeEvent`
  stays in `peer_task_text` — it is dialog-specific.)
- `xrr_peer_task_long_description(task_id)` → the formatted string, i.e. today's
  [:1050-1059](../../../xrRazom/gamedata/scripts/xrr_patch_quests.script:1050) body: fetch tasks
  resolve the item name from the synced `<tid>_fetch` pstor var, others fall back to
  `job_descr`. Return the finished string rather than relying on a `_FETCH_TEXT` global —
  the current code sets `_G._FETCH_TEXT` while the taskboard reads `dialogs._FETCH_TEXT`, and
  a returned string sidesteps that mismatch entirely.

Both are safe on the peer: `CFG_CACHE` is built there by `apply()`
([:599](../../../xrRazom/gamedata/scripts/xrr_patch_quests.script:599)), and
`get_fetch_task_description` / `get_task_job_description` are pure `CFG_CACHE` +
`game.translate_string` reads (`axr_task_manager.script:802`, `:811`).

### Part C — `xrr_patch_pda_taskboard.script` (mod patch, dedicated file)

Thin overrides, all delegating to parts A and B. Items 1–3 are peer-only; item 4 is
host-side:

1. **`pda_taskboard_tab.OnBtnRefreshClicked`** — wrap. On the peer: clear the task list,
   collect the ids the mod's own `get_nearby_npcs()` already filtered, call
   `xrr_request_task_availability(ids, …)`, and run the existing
   `refresh_tasks()` + `DrawCategoryList()` sequence from the completion callback instead of
   from the fixed `0.05 s` `CreateTimeEvent`. Wrap the class method directly (not an
   inherited one) — see the `engine_lua_class_method_copy` rule.
2. **`pda_taskboard.prepare_task`** — on the peer, do not touch `on_job_descr` or
   `trigger_fetch_func`; set `task_data.task_description =
   xrr_peer_task_long_description(task_data.task_id)` and leave `details_id` nil (the
   `StartOverride`/`StopOverride` bracket then steals nothing and `GetID()` returns nil,
   which is the shape `get_details` already expects).
3. **`pda_taskboard.get_details`** — on the peer, return
   `{task_title = m.caption, task_details = m.text, task_icon = m.icon}` from
   `xrr_peer_task_offer_preview(task_info.task_id)`. When the preview is nil (categories
   that never send an iconed message; igi tasks, which arrive with `details_id == nil` and
   `has_details == false`), fall through to the original `get_details` so the local igi
   path keeps working.
4. **Host-side `is_sim` correction** — register the six `actually_is_sim` sections
   (`pda_taskboard.script:6` — Garik, Zhorik, Liolik, the Duty zone-guard general, Lukash's
   two bodyguards) into `_G.xrr_task_sim_overrides` (part A's seam). The mod's list is a
   `local`, unreadable at runtime, so the sections are duplicated here with a pointer at the
   source — mod data stays in the mod patch. Without this, host generation runs those six as
   non-sim (no `<section>_task_*` configs exist) and a peer's board shows no rows for them
   while the host player's board shows sim tasks.

Accept then needs no glue at all: `accept_task` already passes the row's `npc_id` into
`give_task`, and B1's no-lock fallback makes that the giver.

## 7. Costs and accepted risks

- **A peer Refresh runs task generation for ~10 NPCs on the host's frame**, including
  `capture_offer_message`'s `on_job_descr` execution per available task, and it mutates
  host-side state (`available_tasks[id] = nil`, `clear_skipped_tasks()`, task pstor vars).
  This is the same work the host's own Refresh does — the mod's cost, not ours — but it now
  lands on the host at a moment the host did not choose. Mitigation: the in-flight guard,
  plus the peer filtering its NPC set before sending. If a hitch shows up in testing, a short
  cooldown on the Refresh button is the next lever.
- **`xrr_quest_avail_full` is never invalidated.** Entries linger for NPCs long out of range,
  so a stale dialog with an NPC talked to hours ago can still show a task the host has since
  given away. Pre-existing behaviour, self-healing on each board Refresh, not worsened here —
  out of scope.
- **`generate_ongoing_tasks` is not overridden on the peer.** It runs vanilla and overwrites
  the `ongoing_tasks[id]` that `OnQuestListResponse` just wrote
  ([:1918](../../../xrRazom/gamedata/scripts/xrr_patch_quests.script:1918)). It derives from the
  shared journal so both sides agree, which is why the row "limit reached" flag
  (`dialogs.has_tasks_by_npc` → `generate_ongoing_tasks`, `dialogs.script:50`) works today.
  Noted because it makes the `ongoing` field of the response redundant on this path; not
  touched here.
- **Sidorovich / Forester special case** (`pda_taskboard:154`) reads `db.storage[id].object`.
  Whether mirror NPCs get a `db.storage` entry was **not verified**. Worst case those two are
  missing from a peer's board — cosmetic, and orthogonal to everything above.
- **Scanning range is per-machine MCM.** Host and peer may scan different radii. That is
  correct here (each machine decides its own board scope) and needs no MCM sync — which is
  parked behind the general mod-settings seam anyway.

## 8. Gates (in-game, host + peer)

1. **Availability.** Peer opens the board near a cluster of NPCs it has never talked to →
   categories and rows populate. Host log shows one `OnQuestListRequest` per scanned NPC;
   peer log shows the matching `OnQuestListResponse` count. Include at least one
   `actually_is_sim` NPC (e.g. Garik at the Bar) and confirm it shows sim tasks on the
   peer's board (part C item 4).
2. **Text.** A row shows non-empty title, details, icon **and** long description. Include at
   least one fetch task and confirm the item name matches the host's for the same task id.
3. **Accept.** Peer accepts from the board → host log shows `OnQuestAccept` with the right
   giver → task appears in **both** journals with the same giver and the same target.
4. **No regression, dialog path.** Peer opens a normal dialog with a trader: offer preview
   and job text unchanged from today (this is what the B2 refactor risks).
5. **No regression, host + solo.** Host's own board behaves exactly as before; solo play
   unchanged.
6. **Spam.** Mash Refresh on the peer → no request stacking, one generation pass on the host,
   no visible hitch.
7. **Stale ids.** Refresh, then walk away and refresh again → no rows for NPCs the host no
   longer has online; no orphaned in-flight state (the timeout path must fire).

Known mod bug, not ours: `clear_task_that_already_eccepted` (`pda_taskboard.script:286`)
shadows the `table` library with its loop variable, so it throws
`attempt to call field 'insert' (a nil value)` the moment a board row is already in
`task_info` — reachable by refreshing immediately after an accept, before the host's
regeneration filters the task out. If that signature appears during gating, it is the mod's
pre-existing bug, not the patch.

## 9. Non-goals

- Fixing the `xrr_quest_avail_full` staleness window (§7).
- Syncing the taskboard's MCM settings between machines.
- Supporting 293's or 463's taskboard variants — 478 is what runs; if the modlist ever
  reorders, part C is rewritten against whichever file wins.
- Any change to `QUEST_LIST_REQUEST` / `QUEST_LIST_RESPONSE` wire shape (§5).
