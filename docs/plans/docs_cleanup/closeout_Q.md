# Close-out: package Q (quests and tasks)

Target `docs/guides/quest_task_sync.md`. Ledgers: `xrr_task_replication_guards.md`,
`xrr_peer_task_setup_state.md`, `xrr_quest_reward_relay.md`, `xrr_news_broadcast_policy.md`,
`memory_quest_notes.md`, `contradictions_Q.md` (this folder).

## (a) Files changed and deleted

Changed:
- `docs/guides/quest_task_sync.md`: the design table loses the four Q rows. Added: the `GAME_NEWS`
  row and a `WORLD_MDATA` note in Messages; task-text details (the `""` wire sentinel, the stash, the
  wrap's skip and per-VM snapshot); the pstor family's suffix table and wire rules; a new "Multifetch
  lists" subsection; why verdicts come only from `FORCED_TASK`; the PAW switch-off and the local-task
  cut details; gather details under Turn-in; the relay set, the money delta, the peer's
  `OnQuestReward` and the fetch-pay FIFO under Rewards; the full PDA news mechanism and the
  shared-origins table; a new "Decisions that stand" section; and new known gaps for tasks, rewards
  and news. The guide no longer links any deleted doc.
- `src/xrGame/xrRazom/sync/xrr_pstor_essentials.h`: comment fix (g).
- `xrRazom/gamedata/scripts/xrr_patch_quest_story_effects.script`: comment fix (g).
- New ledger files in `docs/plans/docs_cleanup/` (listed above) and this close-out.

Deleted (plain `rm`, not staged):
- `docs/designs/features/xrr_task_replication_guards.md`
- `docs/designs/features/xrr_peer_task_setup_state.md`
- `docs/designs/features/xrr_quest_reward_relay.md`. TRIM, but nothing unbuilt was left: the test
  gates have all now run (h), and the DRX fee is a known gap in the guide.
- `docs/designs/features/xrr_news_broadcast_policy.md`

## (b) README edits

Remove these rows:
- Line ~37: `| [designs/features/xrr_peer_task_setup_state.md](…) | implemented † | …`, in the top list
  of designs that are in progress or untested.
- Line ~39: `| [designs/features/xrr_quest_reward_relay.md](…) | in-progress † | …`, in the same list.
- Line ~82: `| [xrr_news_broadcast_policy.md](designs/features/xrr_news_broadcast_policy.md) | implemented | …`
- Line ~86: `| [xrr_peer_task_setup_state.md](designs/features/xrr_peer_task_setup_state.md) | implemented † | …`
- Line ~89: `| [xrr_quest_reward_relay.md](designs/features/xrr_quest_reward_relay.md) | in-progress † | …`
- Line ~94: `| [xrr_task_replication_guards.md](designs/features/xrr_task_replication_guards.md) ⚠ | implemented † | …`

Change the guide row (line ~237) to:

`| [quest_task_sync.md](guides/quest_task_sync.md) | reference | Quests and tasks in co-op: the host-owned journal, offer → accept → completion, what a peer never runs, task text, the task pstor rider and multifetch lists, targets and shadows, local tasks, the silent restore, team progress, rewards (relayed calls, fetch pay, party gather), dialog actions the host runs (DRX), info portions, PDA news (share by origin), achievements, the Bar arena, decisions, known gaps |`

## (c) Inbound links to the deleted sources

Outside the files I may edit (`.claude/worktrees/*` are other checkouts and are left out):

| File | Link | Replacement |
|---|---|---|
| `docs/README.md` (6 rows) | the rows in (b) | remove them |
| `docs/designs/features/xrr_pda_taskboard_coop.md:7` | Context: `…/xrr_task_replication_guards.md` | `docs/guides/quest_task_sync.md` (Local tasks). Package G folds this doc anyway |
| `docs/designs/world/xrr_host_authoritative_restrictors.md:290` | `[xrr_news_broadcast_policy.md](../features/xrr_news_broadcast_policy.md) §4` | `[quest_task_sync.md](../../guides/quest_task_sync.md#pda-news)` (package W1) |
| `docs/designs/world/xrr_living_fire_fixes.md:717` | `features/xrr_news_broadcast_policy.md` | `guides/quest_task_sync.md#pda-news` (package G) |
| `docs/gamma/SUPPORT_STATUS.md:416` (row 116 Dialogues Expanded) | `see docs/designs/features/xrr_news_broadcast_policy.md` | `see docs/guides/quest_task_sync.md (PDA news)` |
| `docs/plans/docs_cleanup_scope.md:99,103,106,111` | inventory rows | leave them (the plan records the sources) |
| memory: `project-fetch-item-icon-peer-marks.md`, `project-fetch-reward-pricing.md`, `project-living-fire-peer-shot-and-explosions.md` | see (d) | see (d) |

No hits in `.claude/commands/`, `.claude/agents/` or `tools/`.

## (d) Memory edits

**`project-fetch-reward-pricing.md`.** All its gates have run: 3-player rolls and the solo check
are confirmed (h). New body:

```
---
name: project-fetch-reward-pricing
description: "Quest reward relay shipped (ef50eff57 + de65ded55, 2026-10-26), all gates run incl. 3-player and solo; mechanism in guides/quest_task_sync.md (Rewards); two possession leftovers open"
metadata: (unchanged)
---

Shipped and verified in-game (host + 1 peer GAMMA 2026-10-26; 3-player rolls and solo checked later).
Mechanism, decisions and known gaps (DRX change-factions fee paid by the host, frar finds nothing):
`docs/guides/quest_task_sync.md` (Rewards, Turn-in).

Open, possession side (package I / item_sync.md):
- The host accepts a peer DROP for an id it has already destroyed.
- `s_verb_applying` is call-scoped, with the same event-queue deferral that broke `s_verb_moved_own`
  (fixed: an id→tick map, 2 s TTL).
- "Known gaps listed in the session report": unknown which; ask the user before acting.
```

**`project-fetch-item-icon-peer-marks.md`.** Fix `FORCED_TASK_STATE` → `FORCED_TASK` (M1) and
repoint the design. Multifetch, a host fail by giver death and the surge/psi local tasks are confirmed
(h). New body:

```
QoL Bundle's `fetch_item_icon.script` (mod `337- QoL Bundle - Utjan`) marks a section from
`<tid>_fetch`, `pstor[tid].item_1_sec` or `m_data.multifetch_data[tid]`. Shipped eea4b9c9b +
b342d4c3b; verified in-game (join marks, host-accepted fetch, peer completion, multifetch, host fail
by giver death). Mechanism: `docs/guides/quest_task_sync.md` (Task text: the pstor family;
Multifetch lists; Why verdicts come only from FORCED_TASK). The vanilla load bug, ghost tasks and the
ADOPT re-roll are known gaps there.

## Open items
- 3-player case untested.
- The multifetch description flood (an older connect-spawn item) may be gone now that `_M` reaches
  the peer; not confirmed from a peer log.
```

**`project-living-fire-peer-shot-and-explosions.md`.** In the "Task-functor news" bullet, replace
`Policy doc: \`features/xrr_news_broadcast_policy.md\`.` with
`Mechanism: \`guides/quest_task_sync.md\` (PDA news).` Keep the known-leak sentence: it is still
open and not in the guide.

**MEMORY.md index.** Change the "Quest reward relay" line to
`- [Quest reward relay](project-fetch-reward-pricing.md) — shipped and fully verified (ef50eff57 + de65ded55); open: two possession leftovers for package I.`
Change the fetch_item_icon line's "open: 3-player, vanilla load bug" to "open: 3-player".

## (e) Suspected code defects (rows for `code_issues_to_revalidate.md`)

| Issue | Where | Status | Found by |
|---|---|---|---|
| A PAW waypoint task carried in a hosted save keeps running `check_task` on the host after PAW is switched off; its text functor returns nil, and vanilla `check_task` may `set_title(translate_string(nil))`, which leaves a null `m_Title` that `RPC_UpdateTaskName` would read with Discord on | `xrr_patch_paw.script` `switch_off_in_session`, vanilla `task_objects.script` `CGeneralTask:check_task`, `GametaskManager.cpp` `RPC_UpdateTaskName` | read in code only; the user hosted such a save with Discord on and saw no crash, so the chain probably breaks somewhere (the title may never differ, or the waypoint was not the active task). Low | Q |
| `_G.xrr_in_reward_effect` is never seeded, so each outermost reward effect reads a nil global, which the same file says costs an auto_load file probe | `xrr_patch_quest_story_effects.script`, reward-effect wrapper | the code shape is confirmed; the cost relies on the file's own comment. Perf only | Q |
| The frar pay FIFO can be taken by an unrelated host `reward_random_money` fired outside a condlist within 3 s of a completion. It then relays under that task id, and frar's own pay is not relayed | `xrr_patch_quest_story_effects.script` `take_fetch_pay_relay` | confirmed in code, low probability | Q |
| `OnQuestReward` parses arguments with `:([^:]+)`: an empty argument is dropped and the rest shift; an argument containing `,` would split the blob | `xrr_patch_quests.script` `OnQuestReward` | confirmed in code; condlist args cannot contain `:`, so low | Q |
| The host's `task_callback` gate `if not rtask.forced_status` always passes, because vanilla nils `forced_status` before the callback, so the host always re-sends the verdict | `xrr_patch_quests.script` `task_callback` | inert, not wrong (handlers are idempotent). Withdraw, or just remove the dead gate | Q |
| The DRX change-factions fee (`drx_sl_money_task_payment`) is charged to the host for a peer's task | `xrr_patch_quest_story_effects.script` `SUPPRESS_ON_PEER`, `xrr_patch_quest_drx.script` | confirmed in code; behavioural. Also in the guide's known gaps | Q |

## (f) Stale claims in docs other packages own

- **Package E** (`engine/lua-script-env.md`, luabind rules): the null half of the `xr_ToUTF8` chain
  is there; the format-string half is missing. Proposed addition: "`CGameTaskManager::RPC_UpdateTaskName`
  passes the translated task title to `snprintf` as the format string (Discord presence on), so a
  `%` in a title is read as a conversion. Vanilla, single-player too. If either half is ever fixed,
  fix both together (`xrEngine/x_ray.cpp` `xr_ToUTF8`, `GametaskManager.cpp`)."
- **Package G** (`gamma/INVESTIGATION_RESULTS.md`, PAW REVIEW row ~93): PAW's other hook surface (its
  death callbacks, `ui_paw_reticle`) is moot in sessions. `switch_off_in_session` unregisters all of
  PAW's callbacks, so the REVIEW row is stale. `SUPPORT_STATUS.md:416` link: see (c).
- **Package S** (`session_lifecycle.md`): the user states that clients always load into the host's
  location, so a peer never joins on another level. Make sure the guide says this, if it does not.
- **Package W1** (`xrr_host_authoritative_restrictors.md:290`): the link in (c). Also, if that design's
  text says the restrictor news scope keys on `relayed_restrictor()`, that is wrong: `patch_pick_news`
  keys on `storage_of(npc).xrr_local == false` (contradiction N1).
- **Package U**: the guide now links `coop_ui.md` for map marks replacing PAW. Keep that anchor stable.

## (g) Code comments fixed

- `src/xrGame/xrRazom/sync/xrr_pstor_essentials.h`, `is_task_id_key`: said these keys "merge-apply
  rather than overwrite". Only a table value merges, and only on a peer; `_fetch` and `_fetch_count`
  are scalars and overwrite. Now: "On a peer a table value under one of these keys merges; any other
  value overwrites."
- `xrRazom/gamedata/scripts/xrr_patch_quest_story_effects.script`, file header: said captured effects
  "are broadcast to every peer". Most are now relayed as calls each peer runs, by_dist sends the
  host's money delta, and several suppressed effects are not relayed at all. Rewritten.
- Not changed: the `xrr_patch_paw.script` header says a carried waypoint task "stays dormant". The
  ledger questioned this (D1), but the user's run shows no crash, so it is left until D1 is
  revalidated. The `xrr_rpc_pda.cpp` `xrr_pda_send_quest_accept` pseudo-id list is partial but not
  wrong.

Before each edit, `git diff -- <file>` showed no other session's changes.

## (h) The user's answers about in-game status (2026-10-30)

- Confirmed working: multifetch on a peer; a host fail by giver death fails the task on the peer; the
  surge and psi-storm hide tasks on a peer; 3-player reward rolls; a solo quest completion since the
  relay; the text floor's gate 7; a peer doing a change-factions task; arena round tips appear once;
  Living Fire narration appears once.
- "Join on another level is not possible: clients load into the host's location." The setup-state
  test step 6 is moot, and it is not a gap.
- Not reported: a doubled restrictor `+info` line or a doubled NTA stage-0 tip. Both stay in the guide
  as possible doubles that have not been seen.
- A save with an active PAW waypoint, hosted with Discord on: tried, no crash.
- So the guide carries no `†`.

## (i) Unresolved

- The change-factions answer confirms that a peer did such a task. It does not say who paid the fee.
  The code says the host pays, so the gap is in the guide either way; if the user saw the peer pay,
  revisit.
- The "known gaps listed in the session report" that the reward memory note mentions cannot be
  checked: the report is not in the tree. Kept in memory as a question.
- The guide still links `designs/session/xrr_actor_pstor_ownership.md` (package S) and
  `designs/world/xrr_host_authoritative_restrictors.md` (package W1). Those packages' deletes will
  orphan the links; repoint them to `session_lifecycle.md` and `world_sync_objects.md` at the
  close-out.
- The multifetch description flood (an older connect-spawn item) may be gone now that `_M` exists on
  the peer. That is unconfirmed from a log, so it is left out of the guide and goes to memory (d).

## Phase 4 (review)

A fresh Opus reviewer read the guide diff against the code and the ledgers. It found no line numbers
and no dead links. I checked each finding against the code and applied it:
- **Wrong, stale:** the news ledger's watch item "NTA `install_defense` runs the original on a peer, so a
  stage-0 tip may double". The peer's `check_task` wrap nils `status_functor` before the original runs
  (`xrr_patch_quests.script` `apply()`), so the NTA wrap's `not XrrIsHosted() → orig` branch runs only
  in solo. I dropped it from the guide's known gaps.
- **Imprecise, reworded:**
  - The stash is also dropped by an update that carries no text.
  - An empty host title falls through to the local functor first.
  - The `""` decision applies to what the local functor returns.
  - `task_fail` on a peer is xrRazom's override, not vanilla's, and a local task keeps its condlists.
  - "refused" is now "refuses".
  - Gather stops once the shortfall is covered.
  - "Dynamic tasks carry" a giver-alive condlist, not always as `condlist_0`.
  - "The host-only origins are not run on the peer" replaces "each declared script": the reviewer
    could not confirm the peer never runs `xr_remark`, `mob_remark` or `sim_offline_combat`.
- **Dropped decisions, restored:**
  - It is a general gap, not a mod patch.
  - There is no second `give_task` sanitiser.
  - Revisit the local-task registry if it grows past a handful.
  - `xrr_note_translation` is the rail for host-locale text.
  - What players see from relayed rewards.
- Open item check: every item homed in the guide is present.
