# Stage 2 — Threading prerequisites (infrastructure hardening)

Status: not started. Blocked by: the decision to do ANY threading (Stage 3+).
Risk: low-medium (touches load-bearing primitives, but with no intended
behaviour change). Co-op safe: yes — these are correctness fixes, not
concurrency features.

## Objective

Fix the shared-state hazards that make *every* threading change unsafe, before
any threading change lands. All are pre-identified in feasibility §5.3–§5.5.
Doing them first means Stage 3/4 diffs stay about their feature, not about
chasing latent races.

## Spikes

### Spike 2.1 — Atomic `shared_str` refcount

- `str_value::dwReference` is a plain `u32` mutated with `--`/`++` outside the
  intern-table lock (`xrstring.h:70`) — a use-after-free race the moment two
  threads copy/destroy the same interned atom (feasibility §5.4). Upstream MT
  shipped exactly this fix.
- **Upstream's actual fix (verified 2026-07-03) is simpler than atomics:
  immortal interned strings.** Their `xrstring.h` removes refcount-driven
  deallocation entirely — comment: "All str_value will persist in
  str_container, make counter non atomic, change if there will be erase
  functionality." No dealloc → no destroy race → counter can stay plain.
  Trade: the intern table only grows over a session (strings are section/
  material names — bounded in practice, but confirm with a long-session
  memory measurement).
- Decide between: (a) upstream's immortal-string model (simpler, proven,
  zero per-op cost), or (b) `std::atomic<u32>` refcounting (keeps
  reclamation, small per-op cost). Default to (a) unless the memory
  measurement objects.
- Verify: full playthrough smoke test either way, since `shared_str` is
  everywhere; for (a) track intern-table size over a long session.

### Spike 2.2 — `BoxQuery` lock fix

`CObjectSpace::BoxQuery` mutates the shared `xrc` collider without taking
`CObjectSpace::Lock` (`xr_area_query.cpp:9`; raypick paths do lock —
`xr_area_raypick.cpp`). Latent hazard today, live race the moment any Stage-3+
work issues queries off-thread. Take the lock (matching the raypick pattern)
or give `BoxQuery` its own collider scratch. One-file change; do it early.
(Upstream reference, 2026-07-03: the MT branch made this moot by deleting the
shared `Lock`/`xrc`/`r_temp`/`r_spatial` from `CObjectSpace` entirely —
per-call/per-thread scratch. That full restructure is Stage-4 material; for
this spike the minimal lock fix suffices.)

### Spike 2.3 — Cvar gating + co-op force-off framework

- One helper, used by every subsequent MT feature:
  `xrr_mt_allowed(feature_flag)` = cvar enabled **and** no xrRazom session
  active. Lives in xrRazom code (e.g. next to `xrr_engine_bridge.h`
  predicates), so engine call sites stay one-line guards, consistent with the
  existing injection pattern.
- Decide the exact session predicate (session_active vs is_host — a *peer*
  could arguably keep render-side MT on; decide per-feature, default to
  strictest: off for host AND peer while connected).
- MCM entry mirroring upstream's cvars where names match
  (`mt_calc_bones`, etc.) so GAMMA-style guidance transfers.

### Spike 2.4 — xrRazom injection-surface thread-audit checklist

Not a code change — a documented audit (feasibility §9.2). Enumerate every
xrRazom structure reachable from engine hooks (`MirrorRegistry`, netid↔proxy
maps, inbound RPC queue, `xrr_mirror_map`, pstor, the AI broadcast encoder)
and record for each: which thread touches it today (answer: main, plus the GNS
poll thread for the inbound queue), and what would break if the calling hook
moved off-thread. Output: a table in this folder that Stage 3/4 spikes must
consult before moving any call site.

### Spike 2.5 — (Deferred until Stage 4) transform/render snapshot discipline

The general update→render double-buffer (feasibility §5.5) is only needed when
object *update* work moves off-thread. Render-side Stage-3 pieces use the
engine's existing per-feature patterns (crow-list double buffer, bullet
snapshot). Keep this spike parked; activate it only if Stage 4 proceeds.

## Exit review

All of 2.1–2.4 landed and soak-tested in normal play + a co-op session with
zero behaviour change observed. Only then does Stage 3 open.
