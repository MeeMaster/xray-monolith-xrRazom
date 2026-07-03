# Multithreading / NPC-density performance — implementation roadmap

Date: 2026-07-03
Status: plan, not started. Derived from
[`../../engine_multithreading_feasibility.md`](../../engine_multithreading_feasibility.md)
and [`../../luajit_blocker_solutions.md`](../../luajit_blocker_solutions.md).
Read both before executing any stage — every design decision below traces to a
section there.

## Goal

Stop the engine "choking" on NPC-heavy locations, and secondarily raise general
FPS headroom, without breaking xrRazom's core assumption: **the host mutates
authoritative state in a stable, single-threaded, observable order.**

## The one-paragraph strategy

The NPC-heavy choke is a **serial Lua volume** problem (feasibility §4, §8), so
the plan front-loads deterministic serial-cost reduction (Stage 1) — that is
where the ROI for the actual complaint is. Threading work follows only where it
is proven safe and already de-risked upstream: infrastructure hardening first
(Stage 2), then render-side MT (Stage 3). Perception MT (Stage 4) and parallel
A\* (Stage 5) are optional extensions past the upstream boundary. The Lua VM
wall (Stage 6) is a documented long-horizon item with explicit reopen criteria,
not a roadmap commitment.

## Stage ladder

| Stage | File | What | Risk | Co-op safe? | Gate to proceed |
|---|---|---|---|---|---|
| 0 | [`10_stage0_profiling_baseline.md`](10_stage0_profiling_baseline.md) | Optick baseline + measurement harness | None | Yes | — (start here, always) |
| 1 | [`20_stage1_serial_wins.md`](20_stage1_serial_wins.md) | Serial Lua/AI cost reduction (caching, jitter, C++/FFI promotion) | Low | Yes (deterministic) | Stage 0 numbers exist |
| 2 | [`30_stage2_mt_prerequisites.md`](30_stage2_mt_prerequisites.md) | Thread-safety infrastructure (`shared_str` atomics, `BoxQuery` lock, cvar gating, xrRazom audit) | Low-med | Yes (no behaviour change) | Decision to do ANY threading |
| 3 | [`40_stage3_render_side_mt.md`](40_stage3_render_side_mt.md) | Adopt upstream MT branch render-side pieces | Medium | Cvar-off in sessions | Stage 2 complete |
| 4 | [`50_stage4_parallel_perception.md`](50_stage4_parallel_perception.md) | Feel/Vision MT + frozen perception snapshots | High | Cvar-off in sessions | Stage 3 stable + profiled need |
| 5 | [`60_stage5_parallel_pathfinding.md`](60_stage5_parallel_pathfinding.md) | Per-thread `CGraphEngine` instances | High | Cvar-off in sessions | Stage 4 + A\* proven hot |
| 6 | [`70_stage6_lua_wall.md`](70_stage6_lua_wall.md) | Lua VM parallelism — non-goal record + reopen criteria | — | — | Explicit reopen decision |

Dependencies are strict downward: no stage starts before its gate. Stages 1 and
2 are independent of each other and can interleave. Stages 4–6 may reasonably
**never happen** — each stage's exit review decides whether the next is worth it.

Reference material:
[`80_upstream_mt_architecture_review.md`](80_upstream_mt_architecture_review.md)
— code-level review of how the upstream MT branch actually works (frame
topology, safety mechanisms, fragility ranking). Read alongside Stage 3/4;
its §4 feeds Spike 1.5 and the Stage 3 ordering.

## Branching model (decided 2026-07-03)

**All work branches from `develop`; MT material is ported in — never the
reverse** (i.e., do not rebase/merge xrRazom onto the upstream MT branch).
Evidence: 75 of the 135 engine files carrying xrRazom injections are also
modified by the MT branch — including every load-bearing one (`device.cpp`,
`CustomMonster.cpp`, `GameObject.cpp`, `Level.cpp`, `Level_start.cpp`,
`Actor_Network.cpp`, `GamePersistent.cpp`). Building on their branch would
mean: (a) a ~75-file conflict merge concentrated exactly in the files where
behaviour matters; (b) inheriting the full 1000-file MT footprint wholesale —
with `mt_Scheduler` ON by default — under an authoritative co-op host,
inverting the plan's selective, cvar-gated risk model; (c) re-paying that
merge on every upstream MT sync, forever; (d) developing all future xrRazom
features against a baseline that no co-op session has ever been stabilized
on. Porting from `develop` keeps each MT piece a reviewable diff, keeps the
"byte-identical when off" story provable, and keeps the tested co-op baseline
as the ground truth. Mechanics: one spike = one branch off `develop` (rule 4);
the blobless-clone recipe in the Stage 3 file is the porting source; Stage 1
work needs no MT material at all and lands directly.

## Cross-cutting rules (apply to every stage)

1. **Profile first, always.** No optimization lands without a Stage-0 harness
   number showing the targeted cost and a post-change number showing the win.
   Optick is already integrated — use it.
2. **Cvar-gate every threading change** (upstream MT branch pattern), default
   off, and **force-off while an xrRazom session is active**
   (`XrrNetManager::instance().session_active()` — exact predicate chosen in
   Stage 2). Serial Stage-1 wins need no gate: they are deterministic.
3. **Behavioural constraint from CLAUDE.md holds:** vanilla single-player
   behaviour must be byte-for-byte unchanged when a feature's cvar is off.
4. **One spike = one branch = one revertable unit.** Each stage file lists its
   spikes; a spike that fails its exit criterion is reverted, and the finding is
   appended to the stage file.
5. **No commit before in-game testing** (project rule). NPC-heavy test scenario
   is defined once in Stage 0 and reused everywhere.
6. **Rebase awareness.** Stage 3 pieces come from the upstream MT branch;
   record upstream commit hashes for every ported piece so future upstream
   merges can be reconciled.

## What this plan deliberately does NOT do

- No from-scratch job system / task graph (feasibility §7 — no parallel AI work
  exists to feed it while §5.1 stands).
- No scheduler split (`mt_scheduler`) adoption — it puts Lua-ticking objects on
  a task group and collides with §5.1 and with xrRazom's single-threaded
  injection surface (§9.2).
- No actor-model / per-NPC VM work (luajit doc §6, Tier 3 — recorded as
  infeasible in Stage 6).
