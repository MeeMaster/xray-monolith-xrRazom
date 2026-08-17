# xrRazom perf work — plan index

Date: 2026-07-04. Derived from [`../xrr_perf_audit.md`](../xrr_perf_audit.md).
Each plan is self-contained: it carries its own evidence, design, steps,
validation method, and rollback. Read the audit first for the full ranking and
the "audited and fine" list (things deliberately NOT planned).

## Plan ladder

| # | File | What | Expected win | Gate to start |
|---|------|------|--------------|---------------|
| 1 | [`10_instrumentation.md`](10_instrumentation.md) | Profiler zones + always-on counters + co-op baseline capture | Numbers, not FPS | — (start here) |
| 2 | [`20_bubble_control.md`](20_bubble_control.md) | Peer sim bubble: precomputed crow set, per-peer cap, occlusion-aware wedge, frame-time scaling | ms-scale on host under load | Plan 1 co-op baseline exists |
| 3 | [`30_scan_registries.md`](30_scan_registries.md) | Kill/absorb the two 1 Hz full object-list scans (physics, corpse) | removes periodic ms spike | Plan 1 counters confirm spike |
| 4 | [`40_broadcast_micro.md`](40_broadcast_micro.md) | Hot-path caches in AI broadcast + phys tracked walk | steady µs→ms | Plan 1 zones confirm share |
| 5 | [`50_sender_hygiene.md`](50_sender_hygiene.md) | `poll_equipped` throttle, peerless-host sender gating | steady µs | none (trivial, self-evident) |
| 6 | [`60_peer_visibility_crow.md`](60_peer_visibility_crow.md) | Peer reports its real render-visibility; host crows exactly that (∪ core sphere) instead of the wedge+raytest | smaller crow set → less host UpdateCL + zero host ray cost | **DROPPED** (measured worse — see below) |
| 7 | [`70_perf_probe.md`](70_perf_probe.md) | **Reuse `rs_stats`** (frame/FPS/render + **live `aiThink`** — the NPC-think cost, already measured); build only the missing **stutter/hitch detector** + optional xrRazom phase lines via `pureStats` | the standing instrument; `rs_stats` answers think cost NOW | design done; run `rs_stats` first, then build stutter detector |
| 8 | [`80_steady_state_host_cost.md`](80_steady_state_host_cost.md) | **Investigation report** (2026-08-17 GAMMA capture with the Plan-7 probe): steady-state host cost with one peer = +5.3 ms/frame co-located; xrRazom zones 0.16 ms; two defects found (double `update()` per frame via the avatar's `UpdateCL`; AI-broadcast idle NPCs never leave eligibility) + ranked proposals | attribution, not FPS | done — findings gate the next fixes |
| 9 | [`81_host_optimization_ladder.md`](81_host_optimization_ladder.md) | **Host optimization ladder** (branch `perf/host-optimization`): report-80 findings as work rungs W1–W9, ordered by expected win (bubble control → render attribution → avatar inventory → Lua hygiene → frame guard → broadcast eligibility → squad scan → micro floor → pump-seam hygiene), with a separate landing order | ms-scale on host | 80 exists; frame guard (W5) lands before any measurement |

Plan 6 was **built, measured, and DROPPED** (2026-07): the peer's `hom_frame` is
a frustum+HOM "submitted to render" signal, not on-screen visibility, so it
over-crowed through non-HOM interior walls (measured ~2× the wedge, itself
already ~vanilla). Reverted in the cleanup; the crow lever is second-order (it
drives UpdateCL, the minor slice; NPC *think* dominates). Focus moved to steady
polls + the perf-probe tooling (Plan 7) to locate the real sustained cost.

Plan 6 was a **proposed successor**, not part of the 2026-07-04 batch: it
replaces Plan 2's host-side visibility approximation (wedge + `xrr_crow_occl`)
with the peer's actual HOM/frustum result, shipped over a new peer→host message.
It is the one plan that changes the wire (new feature → protocol bump).

Plans 2–4 are **validation-gated**: each begins with a measurement step that
can conclude "not worth it — stop". That is a legitimate outcome; record the
numbers in the plan file and close it. Plan 5 is small enough to skip gating.

**Batch 2026-07-04:** most of the ladder was implemented in one pre-session
batch (validation strategy switched to feel-first live testing). See
[`batch_2026-07-04_state.md`](batch_2026-07-04_state.md) (change inventory +
decisions log) and [`batch_2026-07-04_test_plan.md`](batch_2026-07-04_test_plan.md)
(the session script).

Ordering between 2–5 after Plan 1: any. They touch disjoint code except plans
3+4 (both touch `xrr_physics_sync.cpp`; land 3 before 4 or rebase trivially).

Deliberately NOT planned (audit item 8): inbound-queue allocation tuning —
per repo rule, no speculative refactor without a profiler showing it.

## Shared conventions (apply to every plan)

- **Vanilla constraint:** every change is inside xrRazom code or behind the
  existing `xrr_engine_bridge.h` predicates. Baseline single-player behaviour
  stays byte-for-byte identical; sessionless host path stays identical unless
  the plan says otherwise explicitly.
- **Build/test loop:** Stan builds (`build.ps1`) and runs in-game A/Bs; plans
  specify the scenario. Nothing is committed before in-game verification.
- **A/B scenario (canonical):** the Stage-0 Bar heavy-fight save
  (`docs/plans/multithreading/baseline_2026-07-03.md`), host + 1 Sandboxie
  peer. Metrics: host frame time (mean + p99), the Plan-1 counters, and the
  `.opt` capture diff via `multithreading/assets/opt_analyze.py`.
- **Sandboxie confound:** the peer shares the host machine, so co-op-vs-solo
  frame-time diffs include second-instance contention. Wall-time A/Bs are
  therefore **within-session cvar toggles**; volume claims use counters;
  cross-capture diffs are quoted against the contention-control baseline
  (Plan 1 §C capture B), never against plain solo.
- **Cvar-gating:** any change that alters co-op *behaviour* (bubble shape,
  scan cadence) ships behind a console cvar defaulting to the new behaviour
  OFF until A/B'd, matching the MT plan's risk model. Pure-refactor caches
  (Plan 4) need no cvar.
- **Wire compatibility:** none of these plans may change any wire format.
  If a step seems to need a protocol change, the step is wrong — stop.
- **MT roadmap interaction:** Plan 2 overlaps conceptually with MT Stage 1
  (serial NPC-tick cost). Keep A/Bs separate: never land a bubble change and
  a Stage-1 change in the same measurement window.
