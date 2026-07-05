# Long-distance peer AI degradation — diagnosis (peer >400 m session, 2026-07-05)

Symptoms (develop-gamma, MT defaults ON, peer ~400 m+ from host):

1. Mutants unresponsive to peer presence — keep patrolling, peer can walk up unattacked.
2. Stalkers "dumber": fewer direction changes, slow reactions to the peer. Recently
   combated stalkers look roughly fine.
3. Some stalkers walk in tiny steps, barely moving.
4. Peer-side interpolation is correct, but the *input stream feels starved*.
5. Host teleporting next to a "stuttering" squad unsticks it.

## 1. Static audit result: the bubble hooks are all intact

Verified in code today — nothing was lost in the wpo-mt merge:

- `CCustomMonster::shedule_Scale` (CustomMonster.cpp:337) still takes
  min{host cam, nearest peer} via `xrr_nearest_peer_dist_sq`.
- `CAI_Stalker::AlwaysTheCrow` (ai_stalker.cpp:1727) and
  `CCustomMonster::AlwaysTheCrow` (CustomMonster.cpp:325) still consult
  `xrr_peer_wants_crow_id`; `CWeapon` pair intact (Weapon.cpp:1221/1242).
- Crow set rebuild + `refresh_sched_peer_views` still run per-frame from
  `XrrNetManager::update` (xrr_net_manager.cpp:767), main thread, before worker
  dispatch — the doc-94 ordering invariant holds at these call sites.
- Crow plumbing under MT is sound: worker-side `MakeMeCrow` (from
  `CObject::shedule_Update`, xr_object.cpp:410) lands in `m_crows[1]` (thread-id
  bucket, xr_object_list.h:107), merged into the main bucket next frame; once
  crowed, UpdateCL → `AlwaysTheCrow` → `MakeMeCrow` self-sustains the crow.
- ProcessStep's interval formula is byte-identical to pre-merge (doc 97 §1).

So the failure is **emergent, not a lost hook** — and doc 97 §1.5 predicted exactly
this failure mode: *"if the budget persistently binds … NPCs lose sim time (AI slow
motion). This is the symptom to watch for."* (H2 fail.)

## 2. Primary hypothesis: scheduler saturation neutralizes the bubble

The batch scheduler (xrSheduler.cpp:331) is a deadline min-heap with a per-frame
budget `psShedulerCurrent` (EMA, clamped 3–66 ms; overrun check every 8th item) and
a 256-item batch cap. Two properties compose into the observed behaviour:

**(a) Under backlog, deadline order collapses the think-rate ladder.**
The bubble works by giving peer-side NPCs short intervals (~113 ms at 5 m vs
625 ms far). But a processed item re-queues at `now + dwUpdate`, while a backlog
of *already overdue* items (due timestamps in the past) always outranks it in the
heap. Once sustained demand exceeds budgeted throughput, service degenerates
toward round-robin over the whole queue at rate ≈ throughput / N — **the interval
an NPC asks for stops mattering**. The peer bubble becomes a no-op precisely when
the bubble itself pushes the queue into saturation (it adds a second full-density
think population the pre-merge host never carried at 400 m separation, each tick
paying cross-map A*, vision raycasts, GAMMA Lua).

**(b) The Elapsed clamp converts lateness into lost sim time.**
`shedule_Update(clampr(Elapsed, 1, max(t_max,1000)))` (xrSheduler.cpp:400) —
stalker/monster t_max=250 → clamp at 1000 ms. Any think gap beyond 1 s is
silently discarded: movement/GOAP integrate 1 s of progress per N seconds of
wall time. That is literally "walks in tiny steps, barely moving" — AI slow motion.

Symptom mapping:

| symptom | mechanism |
|---|---|
| mutants ignore peer | monster vision/enemy-memory update runs inside `shedule_Update`; at ~0.3–1 Hz effective, detection latency is many seconds |
| stalkers dumber, few direction changes | GOAP/planner at diluted think rate |
| recently combated stalkers look fine | `CAI_Stalker::shedule_Scale` → 0 under sniper_update_rate, and combat memory keeps requesting near-front deadlines — combat NPCs still win heap slots under *moderate* backlog |
| tiny steps | Elapsed clamp (b) on NPCs outside the crow set (behind the peer, or beyond the 100 m/140° wedge) |
| peer input starved, interpolation fine | broadcast reads previous think results — host simply isn't advancing these NPCs; wire rate is fine, content is stale |
| host teleport unsticks squad | render / CROW_RADIUS path makes them crows (xr_object.cpp:385-398) → per-frame UpdateCL motion; host camera also drops their `shedule_Scale`, pulling deadlines forward |

## 3. Discriminating observation for next session

When the host teleported in, did aggression/reactions recover **instantly**, or
only motion smoothness (with reactions catching up over seconds)?

- Only motion → confirms §2 (crow vs think split; bubble think starved).
- Instant full recovery of reactions too → think rate was *host-position-gated*,
  which §1 says shouldn't happen — would point instead at `sched_peer_views`
  being empty/stale in-session (check `sched_bubble_hits` == 0 in `[xrr-stats]`).

## 3a. DISCRIMINATOR ANSWERED (2026-07-05): reactions recovered INSTANTLY

User confirms aggression/reactions came back instantly on host teleport. This
**demotes the saturation hypothesis (§2)**: under global dilution, teleporting
adds no throughput, recovery would be gradual, and host-side NPCs would have
been equally dumb (they weren't). Instant recovery matches NPCs sitting on the
vanilla host-distance ladder (625 ms think) the whole time — teleport drops the
host-camera term of `shedule_Scale`, next tick lands ≤625 ms later.

**New primary hypothesis: the peer bubble was not applied at runtime.** Both
mechanisms (think bubble + crow set) share one dependency — `m_sched_peer_views`
and the push-model `s_crow_set` derived from it. Key context: the push-model
crow set + PeerView cache are the 07-04 perf-batch rewrite (uncommitted) and
**this session was their first live test**. Regression window is
{perf-batch rewrite × MT merge}, not MT alone. Candidate failure points, in
order: (1) rebuild gate at xrr_net_manager.cpp:767 silently failing;
(2) `ai_broadcast().alive_npcs()` registry missing/empty for the far-from-host
population (worker-side mtALife spawn hook mutation — doc 95 unlocked-uid-maps
finding); (3) `player_dummy_host_ids`/`net_Find` failing in
`refresh_sched_peer_views` (xrr_net_manager.cpp:535).

**Decisive without a new session**: today's host log already has periodic
`[xrr-stats]` lines. `crow_forced` ≈ 0 and `sched_bubble_hits` ≈ 0 while split
= chain never engaged. Healthy `crow_forced` but symptoms anyway = think-side
only. §2 remains the fallback explanation only if the counters look healthy.

## 4. Decisive checks (10 min, next session — doc 97 Phase M2 instruments)

1. `SchedulerLog 1` for ~60 s while split 400 m: **ItemsCount vs
   ItemsActuallyProcessed** — a growing/large gap = saturation confirmed.
2. `rs_stats`: `fShedulerLoad` pinned near 66 = budget binding (H2 fail).
3. `[xrr-stats]`: `sched_bubble_hits` > 0 (bubble evaluated at all) and
   `crow_forced` ≈ expected wedge population (crow set alive).
4. `aiThink` count/ms: per-item think cost — if avg > ~8 ms, 8 items blow the
   66 ms budget per step and throughput caps at tens of NPCs/s.
5. Bisect: `mt_scheduler 0` A/B on the same scene (diagnostic only, per doc 94 A1).
6. Secondary (mutant myopia only): A4 vision cap — `online_distance()` (~135 m
   default) now caps `update_range_fov` (CustomMonster.cpp:670). Global, not
   host-distance — cannot explain the teleport fix, but can compound mutant
   sluggishness at range. Check monster eye_range vs online_distance in-session.

## 5. Fix directions (contingent on §4 data — do not implement blind)

Ranked by alignment-with-vanilla:

1. **Raise throughput where the engine already lets us** — if `fShedulerLoad`
   pins at 66: the 66 ms clamp (`UpdateFinalize`, xrSheduler.cpp:534) is an
   upstream heuristic for a solo host; a co-op host with an active peer bubble
   has a worker-side render window that can absorb more. Host-only, session-gated
   raise of the clamp (or a floor on `psShedulerCurrent` while peers are split)
   is a one-line, vanilla-shaped knob.
2. **Reduce demand — adaptive bubble (plan 2 Stage D)**: widen bubble intervals
   when `fShedulerLoad` pins; peers need reaction latency ~200–300 ms, not 113 ms.
3. **Lateness-ratio ordering** (heap keyed by overdue/interval instead of absolute
   deadline) would restore the ladder under saturation — but that's a scheduler
   redesign; only if 1+2 measurably fail.
4. *Not* a fix: forcing more crows. Crow (UpdateCL) buys motion continuity only;
   the starved resource here is think (doc 97 §2).

Watch item (parity, low confidence): batch collect drops items whose
`shedule_Needed()` is false at collect time without re-queue (xrSheduler.cpp:353)
— relies on re-registration via processing enable, same contract as vanilla, but
worth remembering if an NPC ever "never thinks again" without dilution present.
