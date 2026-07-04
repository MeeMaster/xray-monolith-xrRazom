# Plan 3 — Retire the 1 Hz full object-list scans

Status: **step B implemented + MISSED soak armed 2026-07-04 (uncommitted)**.
Physics scan: cheapest-first reorder + amortized cursor (`m_scan_cursor`,
chunk per 60 Hz emit tick, no cvar — unconditional; the 1 Hz accumulator now
drives only the telekinesis-grab poll). Corpse scan: unchanged cadence but
instrumented — `[xrr-corpse-scan] MISSED` lines (cull re-adds excluded via
`m_culled`) + visited/added counters. Corpse demotion (A.2/A.3) waits for a
clean soak.
Gate: Plan 1 counters (`scan1hz_*_visited/added`) confirm the scans visit
thousands of objects while adding ~0 per pass in steady state. (Expected;
the gate exists to catch a surprise dependency before removal.)

## Goal

Remove the two once-per-second walks of ALL of `Level().Objects` — physics
prop discovery and corpse discovery — or, where a scan must remain, make it
spike-free. Steady-state discovery should be event-driven; scans become
join-time / transition-time one-shots at most.

## Evidence / why

Audit item 2.

- Physics: `xrr_physics_sync.cpp:711‑748` — per second, per object:
  `m_tracked.count` → `is_physics_prop` (`:91`, chain of 4–5 `smart_cast`s +
  shell checks) → THEN the distance cull (`:728`). Cast chain runs before the
  cheap cull.
- Corpses: `xrr_corpse_sync.cpp:100‑117` (`scan_for_corpses`) — per second,
  per object: `m_corpses.count` → distance cull → `corpse_at` (`:60`,
  `net_Find` by id on an object we already hold, + `smart_cast<CEntityAlive*>`
  + shell checks). Its own comment says it exists for "corpses that existed
  before a peer joined, plus a safety net for any the death hook missed".
- `o_count()` on a busy level is thousands; both scans land their full cost
  in a single frame each, unsynchronized → two periodic spikes.

## Design

### A. Corpse discovery → death hook + join one-shot (remove steady scan)

Steady-state corpses are born exactly once: `CEntityAlive::Die` →
`xrr_on_entity_die` (bridge already exists and already feeds
`register_corpse` — the scan is a *safety net*). Plan:

1. **Instrument first (validation-first):** in `scan_for_corpses`, when the
   scan finds a corpse NOT already in `m_corpses` *and* the session has been
   active > 60 s (i.e. not the join backfill window), log
   `[xrr-corpse-scan] MISSED id=… sect=…`. Run several co-op sessions
   (fights, saves/loads, level transitions).
2. If zero MISSED lines: demote the scan to **one-shot triggers** — run once
   on session start, once per peer join (`OnClientReady` path), once after
   level transition settle (`m_broadcast_resume_at` gate reopening). Delete
   the 1 Hz accumulator.
3. If MISSED lines appear: fix the actual gap in the death-hook path (that's
   a correctness bug worth knowing), then do step 2.

Corpses that *left* the cull radius and are returned to (`CULL_RANGE_SQ`
erase at `:163‑167`) currently rely on the scan to re-add. Replace with:
don't erase on distance — keep the entry but mark it `dormant` (skip
`get_State` walk entirely while dormant; re-check distance at 1 Hz using the
already-fetched `ea->Position()` from the *entry list*, not a world scan).
The per-entry map is small (corpses near players), so this is cheaper than
the scan it replaces.

### B. Physics discovery → cheap-first ordering + amortized cursor
(keep a scan, remove the spike; event-driven is NOT attempted)

Unlike corpses, "prop becomes interesting" has no single clean engine event:
shell activation happens in many places, and the trigger condition is
"active shell AND near a player AND displaced" — genuinely a polling
predicate. Forcing it event-driven would mean new engine hooks — worse than
the disease (repo rule: align, don't reinvent). Instead:

1. **Reorder tests cheapest-first** inside the scan loop
   (`xrr_physics_sync.cpp:721‑745`): `m_tracked.count` → distance cull
   (`dist_sq_to_nearest_player` — pure math) → settled-position checks (map
   lookups) → `is_physics_prop` cast chain LAST. In steady state the distance
   cull rejects the overwhelming majority before any `dynamic_cast`.
2. **Amortize with a cursor:** visit `o_count()/8` objects per broadcast tick
   (wrap with `m_scan_cursor`), completing a full pass every ~8 ticks of the
   1 Hz scan window — i.e. same 1 s discovery latency bound, but the cost is
   spread over ~8 frames instead of one. `o_get_by_iterator` order shifts as
   objects spawn/despawn; a missed object is caught next pass — acceptable
   for a discovery path whose SLA is already "within a second".
3. Alife-position lookup (`alife->objects().object(...)` at `:739`) stays
   behind the distance cull by construction after the reorder.

### C. Shared pass (only if B is insufficient)

If Plan-1 numbers show the two scans together still spike after A+B, merge
corpse one-shot triggers and the physics cursor into one walker that
classifies once per object and feeds both consumers. Not expected to be
needed; recorded so nobody builds it prematurely.

## Steps

1. Add the MISSED instrumentation (A.1) — can land with Plan 1's counters.
2. Physics reorder + cursor (B) behind cvar `xrr_scan_amortize`
   (default on after A/B; the reorder itself is unconditional — pure win).
3. After MISSED soak comes back clean: corpse scan demotion + dormant-entry
   rework (A.2/A.3).
4. Stan: in-game tests per validation below; commit per sub-step.

## Validation

- Plan-1 counters: `scan1hz_*_visited` per-frame max should drop from
  ~`o_count()` to ~`o_count()/8` (physics) and to 0 steady-state (corpse).
- Frame p99 in the co-op Bar capture: the 1 Hz spike disappears from the
  frame-time histogram (visible in opt_analyze Q4 section).
- Correctness, physics: kick barrels/cans near host and peer; drop loot;
  blast a crate pile — everything still starts replicating within ~1 s and
  settles/retires as before (`settled_emit_count` path untouched).
- Correctness, corpse: kill NPCs host-side and peer-side; save/load; level
  transition with corpses near spawn; rejoin — corpses positioned correctly
  on peer in all cases, zero MISSED lines.

## Risks / rollback

- Corpse: a genuinely event-invisible corpse source (mod script spawning dead
  NPCs?) would surface as a MISSED line during the soak — that is the point
  of step A.1; do not skip the soak. Rollback: re-enable the 1 Hz scan (keep
  the code path until the soak has covered a full co-op campaign session).
- Physics cursor: discovery latency for a *just-displaced far* object can
  reach ~2 s worst case (cursor phase + 1 Hz window). The grace/settle
  machinery already tolerates seconds-scale latency; if a visible case
  appears (explosion at range), special-case explosions via
  `xrr_mark_planted_explosive`-style eager marking from the explosion hook.

## Done when

Steady-state co-op shows no full-list walk in any single frame; soak clean;
counters + captures recorded below.

## Results

*(fill after soak + A/B)*
