# Task setup state on peers: the fetch item and multifetch lists

Status: implemented, untested in-game (2026-10-26). General gap fix in xrRazom proper, no per-mod patch. Changes the TASK_UPDATE payload (protocol 143 → 144); no new message slot. Three parts: the fetch-item rider, multifetch over WORLD_MDATA, and peer task verdicts from FORCED_TASK only.

## Problem

Two pieces of per-task state are written only on the host, by the task's offer setup, and never reach a peer once the task is running:

- **`<tid>_fetch` / `<tid>_fetch_count`** (actor pstor): the item a fetch task wants, rolled by `setup_fetch_task` and its siblings (`tasks_fetch.script`).
- **`_M[tid]`** (`tasks_multifetch.script`, a file-`local`, persisted as `m_data.multifetch_data`): the required and optional item lists of a multifetch task, built by `multifetch_on_job_descr`, which runs only on the host.

Found through GAMMA's `337- QoL Bundle - Utjan` → `fetch_item_icon.script`, which marks inventory cells from exactly these sources (plus `pstor[tid].item_1_sec` for deliveries, which already works). On a peer the mark is missing for host-accepted fetch tasks and for every multifetch task. The class is any peer-side reader of running-task state, typically inventory or UI mods; xrRazom's own task text is not affected, because the peer renders the host's synced title and descr (`xrr_patch_task_guards.script:95`) and offers already carry `<tid>_fetch`.

### Where the state reaches a peer today

| Path | `<tid>_fetch` | `multifetch_data` |
|---|---|---|
| `JOIN_ACTOR_PSTOR` (every essential key at join) | yes | no |
| `QUEST_LIST_RESPONSE` vars (`collect_task_variables`, `xrr_patch_quests.script:1833`) | only for the NPC's *available* tasks | no |
| `TASK_UPDATE` pstor rider (`write_task_pstor_var`, `xrr_rpc_pda.cpp:43`) | no: it sends `pstor[task_id]` only | no |
| `JOIN_TASK_BULK` | no pstor at all; relies on `JOIN_ACTOR_PSTOR`, sent first | no |
| `WORLD_MDATA` (`xrr_world_mdata.script` manifest) | n/a | no: not in the manifest |

So a fetch task the host accepts after the peer joined has no `<tid>_fetch` on that peer until the next join. A peer-accepted fetch works for that peer, because it holds the host's roll from the dialog, but with three players the other peer misses it the same way.

## Design

### 1. TASK_UPDATE carries the task's pstor key family

The rider's single value becomes the whole family of keys the essentials classifier assigns to the task:

```
TASK_UPDATE tail (replaces the single pstor value)
  u8  count
  count × { str suffix ("" | "_fetch" | "_fetch_count"); pstor value (PSTOR_NIL = host has none) }
```

- **Suffix list:** a table introduced in `xrr_pstor_essentials.cpp`, replacing the two hardcoded `ends_with` calls in `task_base_len`, and exposed to the rider, so the classifier and the rider cannot drift. A future key family is a table row, not a wire change.
- **Writer:** every send enumerates every suffix, absent ones as `PSTOR_NIL`, inside the existing `write_task_pstor_var` collect.
- **Reader:** each entry goes through `xrr_pstor_apply_host_value` unchanged (table merge for `""`, overwrite for scalars). `PSTOR_NIL` is a no-op for every suffix, as it is for the single value today: `pstor_apply_actor_var` refuses nil (`xrr_pstor_serialize.cpp:203`), and nothing on the host ever clears `<tid>_fetch` while a task runs, so a delete would have no trigger.
- **Ordering:** unchanged; the rider still applies before `OnPlayerTask` runs `give_task`.
- **Join:** unchanged. `JOIN_ACTOR_PSTOR` already carries the family.
- **Protocol:** an existing payload changes, so `XRR_PROTOCOL_VERSION` 143 → 144. No table row; Lua handlers unchanged.

Rejected: a periodic host→peer diff of essential pstor keys. It costs a host-side Lua diff every period, against the no-host-garbage rule.

### 2. `multifetch_data` joins the world m_data manifest

`xrr_world_mdata.script` is the existing channel for "WORLD-class m_data keys the host owns and peers only read": C++ diffs each manifest key on a rotation, `TouchWorldMData` sends one at once, `xrr_world_mdata_send_join` covers joins, and `on_apply` serves a mod that reads its key only in `load_state`. Anomalous Stash already rides it (`xrr_patch_anomalous_stash.script:23,164`). `tasks_multifetch` is exactly that case: `_M` is restored only by `load_state` (`_M = m_data.multifetch_data or {}`).

- **Manifest:** add `"multifetch_data"`.
- **Peer:** `xrr_world_mdata.on_apply("multifetch_data", …)` calls `tasks_multifetch.load_state(alife_storage_manager.get_state())`, rebinding `_M` to the delivered table. That is vanilla's own path for a machine that never ran the offer.
- **Host:** wrap `xr_effects.multifetch_on_job_descr` (in `xrr_patch_quests.script`, gated on `XrrHosting` so solo play stays vanilla): run the original, then `tasks_multifetch.save_state(alife_storage_manager.get_state())`, then `XrrWorld():TouchWorldMData("multifetch_data")`. The `save_state` call is required: its body is `m_data.multifetch_data = _M`, and after a host load with the key missing `_M` is a fresh table that m_data does not hold, so the rotation would read the key as absent and ship a delete. The wrapper covers every host-side run (the host's own dialog, the taskboard, and `capture_offer_message` serving a peer).

Nothing runs on the peer but `load_state`, so no offer news is posted and nothing needs muting. The two vanilla multifetch tasks (`army_south_mechan_mlr_task_4`, `mil_smart_terrain_7_10_freedom_trader_stalker_task_5`) are the only ones in GAMMA; `G.A.M.M.A. Quests Rebalance` and `G.A.M.M.A. Hip quest rewrite` override the same ids.

### 3. A peer's task verdict comes only from FORCED_TASK

Found in the first test: with both payloads delivered on join, the peer still showed no marks. Every dynamic task carries `condlist_0 = {!task_giver_alive(<tid>)} fail`, and the peer's `check_task` wrapper suppressed only the status functor, so the condlists still ran locally. A peer world holds only the host's online creatures (world rows filter every creature and squad), so a giver who is off-level or out of online range has no CSE there. `task_giver_alive` (`xrr_patch_quests.script`) then returns false and latches `last_check_task = "fail"` on every check. The peer's `task_fail` override (`xrr_patch_client.script`) correctly refuses to fail the task, so it stays in the PDA, but every reader of `last_check_task` sees it as failed: `fetch_item_icon` and Catspaw's `utils_catspaw_taskmonitor.script` (Milspec PDA / Interaction Dot Marks). That is also why marks "sometimes" showed: only while the giver was online nearby.

- The peer branch of the `check_task` wrapper now swaps `self.condlist` for a shared empty table alongside `status_functor = nil`, then restores both.
- Tasks in `_G.xrr_local_tasks` (`task_placeable_waypoint`, `hide_from_surge`, `hide_from_psi_storm`) keep their condlists: the peer is their only authority, and FORCED_TASK is never sent for them.
- A peer's `last_check_task` is now set only by consuming a `forced_status` in `task_complete` / `task_fail`. The host sends FORCED_TASK from `task_callback` for every completion and failure, so a task the host completes by condlist still completes on the peer, one message later rather than on its own tick.

A separate change from parts 1 and 2: no wire change, peer-only.

## Not covered

- **Completed quests marked after a load.** Vanilla `CGeneralTask:load_state` does not restore `last_check_task`, and neither `<tid>_fetch` nor `_M[tid]` is ever cleared, so a stage-255 repeat-timeout record looks active to `fetch_item_icon` after any load or level change. Single-player has it too; the fix would be a dedicated `xrr_patch_*` for that mod's predicate.
- **Peer keeps `pstor[tid]` after completion.** `OnForcedTaskState` sets `on_complete = nil` (`xrr_net_client.script:266`), which skips vanilla's `save_var(id, nil)`.
- **Ghost tasks.** A completion missed by a peer that was mid-transition or away has no reconciliation path (none found; unverified in-game). Part 3 widens this slightly: a peer's own condlist can no longer complete a task whose FORCED_TASK it missed.
- **ADOPT never re-rolls.** `wrap_fetch_setup` adopts any existing `<tid>_fetch` while hosted, so a re-offered repeatable fetch keeps the previous instance's item.
- **`<tid>_target_id`** is essential by suffix but outside the task-id family; no peer reader needs it, since task targets are synced.
- **Multifetch description flood** (`xrr_world_connect_spawn_plan.md`, P3): may drop once `_M[tid]` exists on the peer; confirm from a peer log before calling it fixed.

## Test plan (host + 1 peer, plus a second peer for step 3)

1. Host accepts a fetch task: the peer's inventory marks the item, and the peer log shows the rider applying `_fetch`.
2. Multifetch (`mil_smart_terrain_7_10_freedom_trader_stalker_task_5`): the host log shows the touch, the peer's inventory marks the required items.
3. One peer accepts a fetch task: the other peer's inventory marks the item.
4. Peer rejoins mid-task (both kinds): marks still right.
5. Host loads a save with no `multifetch_data`, then offers a multifetch task: the peer still receives it (alias path).
6. Peer joins on a level other than the givers': marks show for every active fetch and multifetch task (part 3).
7. A task the host completes or fails (turn-in, giver killed) completes or fails on the peer too; a peer-local surge-hide task still completes on its own.

After implementing: `check-cpp.ps1`, then the `netproto-reviewer` agent on TASK_UPDATE.
