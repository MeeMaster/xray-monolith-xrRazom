# Plan 1 — Instrumentation: zones, counters, co-op baseline

Status: **counters implemented 2026-07-04 (uncommitted)** — section B is in
(`core/xrr_perf_stats.h`, `[xrr-stats]` line every 10 s in-session) plus the
corpse MISSED soak. Optick zones (A) and formal captures (C) are DEFERRED:
per 2026-07-04 decision, validation runs feel-first in a real remote-peer
session (friend session), which also sidesteps the Sandboxie confound; the
zone/capture ladder remains available if the session results surprise.
Prerequisite for: plans 2–4 (their go/no-go gates read these numbers).

## Goal

Make xrRazom's frame cost *visible and attributable*, then capture one co-op
baseline that quantifies the co-op-vs-solo host delta. Today the Stage-0
Optick captures attribute zero time to xrRazom — every cost claim in the
audit is code-reading, not measurement.

## Evidence / why

- `XrrNetManager::update` (`xrr_net_manager.cpp:560`) fans out to ~25
  subsystems per tick with no profiler zones anywhere under it.
- The only existing probe is `XRR_PROBE_AI_PERF`
  (`xrr_ai_broadcast.cpp:55`) — compile-time, off, AI-broadcast-only.
- The MT Stage-0 harness already exists: `PROF_EVENT` (`xrCore/profiler.h`,
  Optick backend under `XRCORE_PROFILER == PROFILER_OPTICK`), ProfiledDX11
  build, `.opt` parser `multithreading/assets/opt_analyze.py`.

## Design

### A. Profiler zones (ProfiledDX11 builds only, zero cost otherwise)

One `PROF_EVENT("xrr: <name>")` per child of `XrrNetManager::update`, at these
granularities (not per-function spam — zones cost, and opt_analyze wants
stable names):

| Zone | Wraps |
|------|-------|
| `xrr: update` | whole `XrrNetManager::update` body |
| `xrr: dispatch` | `m_rpc.dispatch_pending(L)` |
| `xrr: mirror drains` | the 6 `m_mirrors.drain_*` + `m_npc_inv_queue.drain` |
| `xrr: tick fanout` | the `xrr_tick_*` block (`xrr_net_manager.cpp:716‑732`) |
| `xrr: ai bcast` | `m_ai_broadcast.on_host_tick` |
| `xrr: phys bcast` | `m_phys_broadcast.on_host_tick` / `on_peer_tick` |
| `xrr: corpse bcast` | `m_corpse_broadcast.on_host_tick` |
| `xrr: player sync` | `xrr_player_sync_tick` + `poll_equipped` + quickslots |
| `xrr: inbound apply` | inside `xrr_apply_npc_state_bulk` (peer-side cost) |

Naming convention `xrr: ` prefix so `opt_analyze.py` can bucket them with one
prefix filter (mirror the "callback-zone split" approach from Spike 0.2 /
`script_callback_ex.h`).

### B. Always-on counters (all builds, ~zero cost)

A tiny static struct in `xrr_net_manager.cpp` (or a new
`core/xrr_perf_stats.h`, header-only), logged at 0.1 Hz through the existing
Msg throttling pattern, gated on `is_session_active()`:

- `crow_forced` — NPCs force-crowed by `xrr_peer_wants_crow` this frame
  (increment at the `return true` sites, reset per frame — this is the direct
  successor of the probe's `probe_crow`).
- `sched_bubble_npcs` — NPCs whose `shedule_Scale` was reduced by the peer
  bubble (increment in `CCustomMonster::shedule_Scale` when
  `peer_sq < nearest_sq`; this is an engine-file edit, one guarded line).
- `bcast_npc / bcast_eligible / bcast_emitted / bcast_scan_us` — promote the
  four `XRR_PROBE_AI_PERF` values to counters and delete the compile-time
  probe.
- `scan1hz_phys_visited / scan1hz_phys_added`, `scan1hz_corpse_visited /
  scan1hz_corpse_added` — per scan pass (feeds Plan 3's gate).
- `dispatch_msgs / dispatch_deferred` — per frame from `dispatch_pending`.

Output: single line, e.g.
`[xrr-stats] crow=14 sched=22 bcast=78/31/20 scan_us=180 phys_scan=2400/1 corpse_scan=2400/0 disp=12/0`.

### C. Co-op baseline capture

**Confound to control for:** the peer runs in Sandboxie on the SAME machine,
so any co-op capture includes a second full engine instance contending for
cores, GPU, memory bandwidth, and thermal headroom. A raw `co-op − solo`
frame-time delta measures xrRazom + contention, not xrRazom. Methodology
rules that follow from this:

- **Wall-time claims come from within-session toggles**, not cross-capture
  diffs: flip the relevant cvar (or have the peer turn toward/away from the
  NPC crowd) mid-capture and compare the two halves — contention is
  identical on both sides of the toggle. Plans 2–5 A/Bs must use this form
  wherever a cvar exists.
- **Volume claims come from the counters** (section B): `crow_forced`,
  `sched_bubble_npcs`, eligible/emitted, per-NPC scheduler intervals —
  workload counts are contention-immune.
- Cross-capture comparisons are only for the coarse picture, with the
  contention control below and capture hygiene: peer at minimum render
  settings + fps cap, fixed CPU affinity for the peer instance, host plugged
  in on a fixed power plan, thermals monitored (no throttling between
  captures), ~60 s captures, interleaved A/B/A to detect drift.

Captures, with A+B built into ProfiledDX11:

1. **A — solo:** re-capture the Bar scenario (same save as
   `baseline_2026-07-03.md`) — confirms zone overhead is negligible and
   refreshes the comparison point on current `develop`.
2. **B — contention control:** host solo in the same save while the
   Sandboxie instance runs the same level in *single-player* (not
   connected), standing at the equivalent spot. `B − A` ≈ pure
   same-machine contention cost.
3. **C — co-op overlapped:** host + 1 connected peer standing with the host,
   facing the same way. `C − B` ≈ xrRazom cost, overlap case.
4. **D — co-op split/turn:** peer walks the Bar perimeter / turns through
   the crowd. Within this capture, note timestamps of toward/away facing
   phases for the within-session comparison.
5. Run `opt_analyze.py` on all four; append a "co-op delta" section to the
   Stage-0 baseline report: total `xrr:*` self time, engine-side bucket
   shifts (perception/Lua/planner, scheduler intervals), quoting `C − B` and
   `D − B` — never `C − A` — as the xrRazom numbers.

If any second physical machine is ever available (even a weak laptop — the
peer barely needs to render), one remote-peer session repeating C/D removes
the confound entirely and calibrates how much the control (B) undercounts
real contention (an active peer renders more than a standing one).

## Steps

1. Add `PROF_EVENT` zones (section A). Pure additive; no logic change.
2. Add counter struct + increments (section B). The two engine-file
   increments (`shedule_Scale`, crow returns) sit behind the existing session
   checks — sessionless cost is one branch already being taken.
3. Delete `XRR_PROBE_AI_PERF` and its probe block (`xrr_ai_broadcast.cpp:55,
   907‑925, 1019‑1026, 1090‑1097`), replaced by counters.
4. Stan: build ProfiledDX11 + normal config, verify counter line appears in
   co-op and NOT in solo-no-session, capture per section C.
5. Write the co-op delta numbers into this file (Results section below) and
   into the gates of plans 2–4.

## Validation

- Zone overhead: solo capture frame mean within noise of the 2026-07-03
  baseline (42 ms ± jitter).
- Counter overhead: not measurable (a dozen integer increments/frame).
- Correctness: none of this changes behaviour; diff review is the check.

## Risks / rollback

Near-zero. All additive. Rollback = revert one commit. The only engine-file
touches are two one-line counter increments inside already-xrRazom-gated
branches.

## Done when

Co-op delta numbers exist in this file; plans 2–4 gates can quote them.

## Results

*(fill after capture)*
- solo (re-capture): …
- co-op overlapped: …
- co-op split/turning: …
- xrr:* self-time share: …
