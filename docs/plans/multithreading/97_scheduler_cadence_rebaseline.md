# Scheduler cadence × peer bubble — post-MT model + re-baseline plan

Date: 2026-07-05. Deep dive for doc 94 §A5/§B5. Two jobs: (1) pin down what
the merged batch scheduler actually changes about NPC think cadence and how
that composes with the xrRazom peer bubble / crow set / broadcast bands;
(2) define the measurement plan that replaces the dead pre-merge baselines
(MT Stage 0 numbers, 2026-07-03, and the perf-batch expectations in
[`../perf/batch_2026-07-04_test_plan.md`](../perf/batch_2026-07-04_test_plan.md)).

## 1. The cadence formula did NOT change — the machinery around it did

Verified against pre-merge (`fe8c12ed5^1`): the per-object interval math in
`ProcessStep` is byte-identical —

```
dwMin    = max(30, t_min);   dwMax = (1000 + t_max) / 2
scale    = shedule_Scale()          // xrRazom: dist to nearest of {host cam, any peer} / 200
dwUpdate = clamp(dwMin + (dwMax−dwMin)·scale, max(dwMin,20), dwMax)
```

With `CCustomMonster` values (`t_min=100`, `t_max=250` → 100…625 ms) the
think-rate ladder, which the peer bubble shifts by substituting the
nearest-peer distance for the host-camera distance:

| dist to nearest {host cam, peer} | interval | think rate |
|---|---|---|
| 5 m | ~113 ms | ~8.8 Hz |
| 25 m | ~166 ms | ~6 Hz |
| 50 m | ~231 ms | ~4.3 Hz |
| 100 m | ~362 ms | ~2.8 Hz |
| ≥200 m | 625 ms (clamp) | 1.6 Hz |

(The "~33 Hz → 1 Hz" folklore in the `CustomMonster.cpp` comment describes
generic `ISheduled` defaults (t_min 20/t_max 1000, e.g. weapons) — stalkers
and monsters run the 8.8→1.6 Hz ladder above. Same pre- and post-merge.)

What DID change, in cadence-relevant terms:

1. **Batch collection** — up to `scheduler_batch_size` (256; 65536 while
   `schedulerFlush`) due items are pulled per frame, filtered by
   `shedule_Needed()` at collect time, executed outside the lock.
2. **Budget clock scope shrank.** Pre-merge, `cycles_limit` started before the
   RT pass — the actor's RT tick ate normal-queue budget. Now
   `UpdateDeferred` starts the clock right before `ProcessStep`: the NPC
   queue gets the full `psShedulerCurrent` (EMA, clamped 3–66 ms) to itself.
   *Mild cadence improvement under load, for free.*
3. **Overrun handling**: budget checked at collect time and every 8th executed
   item (was every 3rd); overrun → `psShedulerTarget += 3·0.1` and break;
   **unprocessed batch items are re-pushed with their original due time** —
   they stay overdue and win the heap next frame (deadline-FIFO, no
   starvation; the failure mode is global dilution, not skipped NPCs).
4. **Execution context**: under `mt_scheduler 1` the whole normal queue runs
   on the GameThread worker during the render window. **Relative ordering vs
   xrRazom is unchanged** — pre-merge the scheduler also ran after
   `Objects.Update` (i.e. after `XrrNetManager::update`/broadcast) within the
   frame; the broadcast has always read the *previous* tick's think results.
   The MT move is cadence-neutral for our reads; what changes is *whose
   wall-clock the think cost lands on* (worker, hidden behind GPU/driver).
5. **Dilution saturates the sim.** `shedule_Update(Elapsed)` clamps Elapsed to
   `max(t_max, 1000)` ms — if the budget persistently binds and items run
   later than that, NPCs lose sim time (AI "slow motion"). This is the
   symptom to watch for, not crashes.

## 2. How the three xrRazom mechanisms compose (unchanged code, new backstops)

| mechanism | drives | cadence source | MT-merge effect |
|---|---|---|---|
| **schedule bubble** (`shedule_Scale` peer-min) | think rate (GOAP/combat/anim edges) | §1 ladder, per-NPC | more *due* items/frame near peers → now bounded by batch cap + budget instead of an open loop |
| **crow set** (`AlwaysTheCrow`/`xrr_peer_wants_crow_id`) | `UpdateCL` = locomotion/animation integration, **every frame**, main thread | frame rate | untouched by the scheduler rework (crow workload runs in `Objects.Update`); crow marking now CAS-safe |
| **broadcast bands** (`xrr_ai_broadcast.h`) | wire rate: 60/20/10/7.5 Hz by distance + TX cone + scope tier, `XRR_AMORT_CAP=20`/tick | host tick (main) | reads are one-tick-stale by design (§1.4) — unchanged |

Composition fact worth keeping explicit: **peer-visible smoothness is carried
by crow (UpdateCL) + NEAR-band 60 Hz, not by think rate** — an NPC thinking at
6 Hz but crowed walks smoothly on the peer's screen. The schedule bubble buys
*reaction latency* (target switches, combat decisions), the crow set buys
*motion continuity*. Budget pressure therefore degrades peer-visible combat
responsiveness first and motion smoothness ~never (different queue entirely).

## 3. Which meters survived the merge (counter validity table)

| meter | post-MT meaning | valid? |
|---|---|---|
| `aiThink` ms + count (`rs_stats`) | NPC think cost + population, accumulated where think runs (worker) | ✅ the primary metric, same meaning |
| `EngineTOTAL` | main-thread FrameMove only — **no longer contains NPC think** under `mt_scheduler 1` | ⚠ NOT comparable to any pre-merge capture |
| `Sheduler` stat / overlay | `Begin` fires in `UpdateInit` (main), `End` in `UpdateFinalize` (worker) — spans the fork gap | ⚠ semantics changed; use `fShedulerLoad` + SchedulerLog instead |
| `fShedulerLoad` | `psShedulerCurrent` EMA (3–66 ms budget) | ✅ budget-pressure gauge; pinned-at-66 = binding |
| `SchedulerLog 1` | per-step line: Target / ItemsCount / ItemsBatch / ItemsActuallyProcessed | ✅ new, exactly the H1/H2 instrument |
| `UpdateClient_crows` / `_active` (rs_stats) | crow workload size, main | ✅ unchanged |
| `[xrr-stats]` crow_* , bcast_* , dispatch_* | produced/consumed on main | ✅ unchanged |
| `[xrr-stats]` `sched_bubble_hits` | now **written on the worker** (`shedule_Scale` in ProcessStep), read/reset on main | ⚠ plain u32 — rare lost/torn increments; fine as a trend gauge, don't chase ±1 anomalies |
| perf probe phase zones / stutter detector (plan 7) | main-thread phases — think left the main thread | ⚠ thresholds + phase shares need re-tuning; a "stutter" can now live on the worker chain invisible to main phases |
| MT Stage 0 shares (perception 35 / Lua 30 / planner 23) | pre-merge serial profile | ❌ dead; superseded by this re-baseline |

## 4. Re-baseline plan (friend session — extends `batch_2026-07-04_test_plan.md`)

All phases with MT defaults ON (per doc 94 §A1). Capture per phase: one
`SchedulerLog 1` window (~60 s), `rs_stats` overlay screenshot or log capture
(aiThink ms/count, fps, UpdateClient crows), the periodic `[xrr-stats]` lines.

**Phase M0 — solo host, MT on (the new absolute baseline).** Normal play +
one Bar-style fight. Record aiThink ms/count, fShedulerLoad steady value,
ItemsBatch typical size. This replaces Stage 0 for all future comparisons.

**Phase M1 — co-op overlapped** (peer near host): expect `crow_forced` small,
`sched_bubble_hits` ≈ 0 (host camera wins), aiThink ≈ M0. Confirms
overlapped play is near-free (plan 2 assumption) under the new scheduler.

**Phase M2 — split-up** (peer across the map, fighting): the money case.
Expect `sched_bubble_hits` climbing, aiThink.count up by the bubble
population, ItemsBatch up — and **main-thread frame time flat** (think is on
the worker). Watch fShedulerLoad: if it walks toward 66 and ItemsBatch hits
256, the budget is binding → capture and move on (H2 fail is data, not a
blocker).

**Phase M3 — turning/scoped stress** (peer spins in a crowd, then glasses a
distant fight): `crow_wedge_peak`/`crow_scope` spikes; checks the flush of
newly-due items after `shedule_Scale` drops (turning changes wedge
membership, not schedule distance — expect crow churn, NOT ItemsBatch churn;
divergence here means something new).

**Phase M4 — one A/B, 5 min:** same fight scene `mt_scheduler 1` → `0`.
Characterizes what the overlap actually buys on the host (main frame time
delta = the hidden think cost) and gives the bisection reference number for
future "is MT the culprit" questions. Not a shipping-config decision — doc 94
§A1 stands.

**Join spot-check (feeds doc 96 §2):** during one peer join, confirm in
SchedulerLog that batch size jumps to the flush cap and **returns to 256**
after the load screen dismisses (`scheduler_flush` window closes on the peer).

### Hypotheses this session confirms or kills

- **H1**: `ItemsBatch` < 256 in normal co-op play (cap only binds during
  flush). If false → raise `scheduler_batch_size` in our shipped defaults.
- **H2**: `fShedulerLoad` stays well under 66 with a full peer bubble. If
  false → think dilution is real; escalate to plan 2 Stage D (adaptive
  bubble) with this data.
- **H3**: aiThink.count scales with bubble population while main frame time
  stays flat (`mt_scheduler 1`) — the merge's overlap absorbs the bubble cost
  that plan 2 was budgeting for. If true, **plan 2 Stages C/D lose urgency**
  (the host has more think headroom than the pre-merge analysis assumed) and
  plan 6 (peer-authoritative crow) is re-motivated by UpdateCL/main-thread
  cost only.
- **H4**: peer-visible smoothness (friend's judgment, Phase 1 table of the
  batch test plan) is unchanged — broadcast staleness model held.

### Optional instrumentation (only if H2 fails)

One accum counter in `XrrPerfStats`: max overdue-ms observed at batch-collect
(`dwTime − Top().dwTimeForExecute` peak per log window). Directly measures
dilution; ~5 lines in `ProcessStep` under the existing stats gate. Not worth
adding speculatively — SchedulerLog's ItemsCount vs ItemsActuallyProcessed
gives a coarse version for free.

## 5. Standing conclusions (update after the session)

- The scheduler rework is cadence-*neutral* for xrRazom's read/write ordering
  and mildly *positive* for NPC cadence under load (§1.2). The risks are
  budget-binding dilution (measurable, H2) and meter drift (§3) — not
  correctness.
- Every future perf comparison starts from Phase M0 of this doc. Pre-merge
  numbers (Stage 0, 07-03/07-04 captures) may only be cited with a
  "pre-merge, main-thread-profile" qualifier.
