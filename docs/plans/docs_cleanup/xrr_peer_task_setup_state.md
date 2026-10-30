# Ledger: docs/designs/features/xrr_peer_task_setup_state.md

Package Q, target `docs/guides/quest_task_sync.md`. `QP` = `xrRazom/gamedata/scripts/xrr_patch_quests.script`,
`PDA` = `src/xrGame/xrRazom/net/xrr_rpc_pda.cpp`, `ESS` = `src/xrGame/xrRazom/sync/xrr_pstor_essentials.{h,cpp}`.
Line numbers are for the ledger only.

## 1. Verdict

**FOLD → `guides/quest_task_sync.md`.** All three parts are built (eea4b9c9b parts 1+2, b342d4c3b part 3,
per memory). The guide already has parts 1 and 3 correctly; part 2 (multifetch over `WORLD_MDATA`) is
missing from the guide entirely. Status line "untested in-game" is stale: memory records user
verification of join marks, a host-accepted fetch and a peer-side completion (S1). No unbuilt
design remains: "Not covered" items are known gaps.

**†:** none on parts 1 and 3 (memory records verification). † on part 2 (multifetch) until the user
confirms a multifetch run (question 1).

## 2. Facts to fold

### Part 1: the TASK_UPDATE pstor family
- ALREADY IN GUIDE (Messages table row `TASK_UPDATE`; "Task text" ¶ "Dynamic tasks need their pstor
  family") — the rider carries `pstor[tid]`, `<tid>_fetch`, `<tid>_fetch_count`, applied before
  `OnPlayerTask` gives the task, field-wise merge for the table.
- ADD (one line, "Task text" or Messages note): the suffix list is one table,
  `XrrPstorEssentials::TASK_KEY_SUFFIXES = { "", "_fetch", "_fetch_count" }` (`ESS.h:9`), read by both
  the essentials classifier (`task_base_len`, `ESS.cpp:20-28`) and the rider writer
  (`write_task_pstor_family`, `PDA:51-69`), so the classifier and the wire cannot drift; a new key
  family is a row.
- ADD (detail): writer sends `u8 count` then `count × { str suffix; pstor value }`, every suffix
  every time, an absent key as `PSTOR_NIL` (`PDA:59-67`); if the actor pstor cannot be collected it
  sends count 0 (`PDA:54-58`). Reader `apply_task_pstor_family` (`PDA:34-47`) runs each entry through
  `xrr_pstor_apply_host_value` (`sync/xrr_peer_pstor.cpp:503-...`): merge only on a peer, only for a
  task-id key whose incoming value is a table; everything else is `pstor_apply_actor_var`
  (overwrite). A nil value is a no-op — `pstor_apply_actor_var` refuses nil
  (`sync/xrr_pstor_serialize.cpp:203-207`), so the rider never deletes a key.
- ALREADY IN GUIDE: the join bulk carries no pstor; the joiner gets the family from `JOIN_ACTOR_PSTOR`.
  Checked: in `sync/xrr_join_sync.cpp` pstor appears only in `actor_pstor` (`:82-104`, the
  `JOIN_ACTOR_PSTOR` chunker); the task bulk writes none.

### Part 2: multifetch lists over WORLD_MDATA (MISSING from guide)
- ADD: `tasks_multifetch` keeps each multifetch task's required/optional lists in a file-local `_M`,
  built only by `xr_effects.multifetch_on_job_descr` (offer setup, host), persisted only through
  `save_state` (`m_data.multifetch_data = _M`) and restored only by `load_state`
  (`_M = m_data.multifetch_data or {}`) (vanilla `tasks_multifetch.script:52-58`, `:347`).
- ADD: `"multifetch_data"` is a row of the world m_data manifest (`xrr_world_mdata.script:22`), so it
  rides `WORLD_MDATA` (`net/xrr_msg_table.h:71`): rotation diff, at join
  (`xrr_world_mdata_send_join`, `sync/xrr_world_mdata.cpp:181`, called from
  `player/xrr_player_manager.cpp:91`) and on demand (`XrrWorld():TouchWorldMData`).
- ADD: host wrap (`QP:836-847`, inside `apply()`): `xr_effects.multifetch_on_job_descr` runs the
  original, then — only when `XrrHosting` — `tasks_multifetch.save_state(alife_storage_manager.get_state())`
  then `XrrWorld():TouchWorldMData("multifetch_data")`. The `save_state` aliases `_M` into m_data
  before publishing; without it, after a host load with no `multifetch_data`, m_data would not hold
  `_M` and the rotation would ship a delete (code comment `QP:834-835`).
- ADD: peer side: `xrr_world_mdata.on_apply("multifetch_data", …)` calls
  `tasks_multifetch.load_state(alife_storage_manager.get_state())`, rebinding `_M` to the delivered
  table (`QP:844-846`; dispatcher `xrr_world_mdata_apply`, `xrr_world_mdata.script:44-53`). Nothing
  else runs on the peer, so no offer news is posted.
- ADD (Messages table): a `WORLD_MDATA` row or a line under the table: "multifetch lists ride the world
  m_data mirror (`WORLD_MDATA`), not a task message".
- ADD (context, one line): the wrap covers every host-side run of the offer setup (own dialog,
  taskboard, `capture_offer_message` serving a peer), because all of them call the same `xr_effects`
  entry (installed in `apply()`, after `axr_main` loaded every script, `QP:700-701`).

### Part 3: a peer's verdict comes only from FORCED_TASK
- ALREADY IN GUIDE ("What a peer never runs", row "The status functor and condlists") — peer branch of
  the `check_task` wrap nils `status_functor` and swaps `condlist` for a shared empty table
  (`NO_CONDLISTS`), restoring both after (`QP:849-869`); a local task keeps its condlists.
- ADD (the why, one sentence): every dynamic task has `condlist_0 = {!task_giver_alive(<tid>)} fail`; a
  peer world holds only the host's online creatures, so a giver off-level or out of range has no peer
  CSE and the condlist latched `last_check_task = "fail"`. The peer's `task_fail` override
  (`xrr_patch_client.script:379-387`) refuses to fail without `forced_status == "fail"`, so the task
  stayed in the PDA, but every reader of `last_check_task` (fetch_item_icon, Catspaw's task monitor)
  saw it failed.
- ADD: a peer's `last_check_task` is set only by consuming a `forced_status` (vanilla
  `CRandomTask:task_complete` / `task_fail`, `task_manager.script:133-135`, `:157-159`; peer
  `task_fail` override). The host sends `FORCED_TASK` from `task_callback` for every completion and
  failure (`QP:955-973`; vanilla clears `forced_status` before the callback, so the `not
  rtask.forced_status` gate passes), so a condlist completion on the host still completes on the peer
  one message later.

## 3. Decisions worth keeping

- **No periodic host→peer diff of essential pstor keys** (rejected: a host-side Lua diff every
  period, against the no-host-garbage rule). The rider rides the existing `TASK_UPDATE`.
- **Multifetch reuses the world m_data mirror** instead of a task-message field: `_M` is exactly the
  "WORLD-class m_data a mod reads only in `load_state`" case the manifest exists for; the peer runs
  vanilla's own `load_state`, nothing else.
- **General gap, not a mod patch**: found through GAMMA QoL Bundle's `fetch_item_icon.script`, but the
  class is any peer-side reader of running-task state.
- **Verdicts only from `FORCED_TASK`** for non-local tasks; local tasks keep condlists because the peer
  is their only authority and `FORCED_TASK` is never sent for them.

## 4. Open items / known gaps

| Item | Code confirms open? | In-game | Home |
|---|---|---|---|
| Completed quest still marked after load/level change: vanilla `CGeneralTask:load_state` doesn't restore `last_check_task`, `<tid>_fetch` / `_M[tid]` never cleared, so a stage-255 record looks live to fetch_item_icon (SP too) | yes (no clear of `_fetch` or `_M` in our scripts; vanilla behaviour per design/memory) | — | guide known gaps (Tasks) — ADD |
| Peer keeps `pstor[tid]` after completion (`on_complete = nil` skips `save_var(id, nil)`) | yes (`xrr_net_client.script:240-245`) | — | ALREADY IN GUIDE ("What a peer never runs", `on_complete` row) |
| Ghost tasks: a completion missed while mid-transition/away has no reconciliation; part 3 widens it (peer condlists can no longer self-complete) | yes (no reconcile path found) | unverified | ALREADY IN GUIDE (Tasks gap 3) — FIX the link target and add the "part 3 widens it" clause |
| ADOPT never re-rolls: `wrap_fetch_setup` adopts any valid `<tid>_fetch` while connected or hosted, so a re-offered repeatable fetch keeps the previous item | yes (`QP:806-829`, gate `XrrIsConnected() or XrrIsHosted()`) | — | guide known gaps (Tasks) — ADD |
| `<tid>_target_id` is essential by suffix (`ESS.cpp:109`) but not in the rider family | yes; harmless (targets synced separately) | — | guide one line or drop (writer's choice) |
| Multifetch description flood (`world_connect_spawn_plan` P3) may be gone now that `_M` exists on the peer | not statically checkable | not confirmed from a peer log | memory or guide known gaps "unconfirmed" |
| Test plan steps 2 (multifetch marks), 3 (3-player), 5 (host load with no `multifetch_data`), 6 (join on another level), 7 (host fail by giver kill; local surge task) not recorded as run | — | memory records only join marks, host-accepted fetch, peer-side completion | memory (test gates) |

## 5. Contradictions (also in `contradictions_Q.md`)

- **S1 status.** Design: "implemented, untested in-game (2026-10-26)". Memory
  `project-fetch-item-icon-peer-marks.md` (modified 2026-10-28): user verified join marks, a
  host-accepted fetch and a peer-side completion. Memory is newer. Ask which test-plan steps ran
  (multifetch especially).
- **S2 suffix table location.** Design §1: the table is "introduced in `xrr_pstor_essentials.cpp`".
  Code: `XrrPstorEssentials::TASK_KEY_SUFFIXES` in `xrr_pstor_essentials.h:9` (the `.cpp` uses it).
  Naming only.
- **S3 protocol.** Design: "143 → 144". Current proto is later (memory index says 145 after the MT
  merge). History; drop, never fold a number.
- **S4 guide link.** Guide Known gaps (Tasks, bullet 3) links
  `xrr_peer_task_setup_state.md#not-covered`; that doc is deleted in phase 3 — the gap text must be
  self-contained in the guide.

## Code comments

- `ESS.h:13-14` (`is_task_id_key`): "these keys merge-apply rather than overwrite" — only a table value
  on a peer merges (`xrr_pstor_apply_host_value`, `xrr_peer_pstor.cpp:506-510`); `_fetch` /
  `_fetch_count` are scalars and overwrite. Misleading; should say "a table value under these keys
  merges on a peer".

## Suspected defects

- Dead gate, harmless: in the host `task_callback` (`QP:960`, `:968`) `if not rtask.forced_status` always
  passes, because vanilla `task_complete` / `task_fail` nil `forced_status` before the engine fires
  the callback (`task_manager.script:133-135`, `:157-159`). So the host always re-sends the verdict;
  handlers are idempotent. Sure about the vanilla order; the gate is inert, not wrong.
- Otherwise none found in parts 1–3. (Low: the multifetch wrap only installs if
  `xr_effects.multifetch_on_job_descr` is a function at `apply()` time — a mod that removes or renames
  it silently disables part 2. Not a defect today; GAMMA's two multifetch tasks use the vanilla
  effect per design.)

## In-game questions for the user

1. Was the multifetch case (test step 2, `mil_smart_terrain_7_10_freedom_trader_stalker_task_5`) ever
   checked on a peer, or only fetch marks?
2. Was a host-side fail by giver death (step 7) seen to fail the task on the peer?
3. Was a peer joining on a level other than the givers' (step 6) checked after part 3?

## 6. Drop list

- Status line, protocol bump line, "After implementing: check-cpp, netproto-reviewer".
- "Where the state reaches a peer today" table (pre-fix state).
- The test plan as a plan (unrun steps → §4 / memory).
- Line refs `xrr_patch_task_guards.script:95`, `xrr_patch_quests.script:1833`, `xrr_rpc_pda.cpp:43`,
  `xrr_pstor_serialize.cpp:203` (stale/rot).
- The GAMMA mod names `G.A.M.M.A. Quests Rebalance` / `Hip quest rewrite` overriding the two multifetch
  ids — optional one-liner for `gamma/` if wanted, not for the guide.
