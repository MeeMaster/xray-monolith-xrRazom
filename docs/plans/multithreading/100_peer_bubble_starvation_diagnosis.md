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

## 6. SESSION 2 RESULT (2026-07-05): BOTH scheduling hypotheses disproven

Captured host+peer logs, `rs_stats 1` / `xrr_perf_probe 1`, scenario = load save
(peer >400 m from host) → run up to a boar squad, circle it (no reaction) → kill it
→ run to a bandit squad, loiter, kill one → host teleports to peer. **User confirms:
symptoms fully reproduced this session** (mutants ignored the peer; stalkers dull).

Decoding `[xrr-stats]` per `xrr_perf_stats.h`: `sched=` is `sched_bubble_hits`
(accum/10 s, `shedule_Scale` calls where peer distance beat the host camera);
`wedge=` is the forward-cone crow tier.

**H(§3a) "bubble not applied" — DISPROVEN.** Host log, near-squad window:

| host time | crow(core/wedge) | sched_bubble_hits/10 s |
|---|---|---|
| 22:13:21 | 7 (4/2) | 900 |
| 22:13:31 | 7 (4/2) | 1006 |
| 22:14:01 | 4 (0/3) | 1037 |
| 22:14:21 | 6 (1/4) | 1002 |

~100 bubble-wins/s, wedge crows present continuously. The 07-04 push-model crow
set + PeerView cache worked at runtime.

**H(§2) "scheduler saturation" — DISPROVEN.** Host `rs_stats` sheduler ran **~5 ms
mean** all session (3.9→7.2→5.x), max ~20 ms (one 46 ms load-in spike @22:13:19);
`aiThink` **1.5–2.9 ms** mean. `fShedulerLoad ≈ 8 %` vs the 66 ms clamp — never
bound. Since each bubble-hit is an NPC *actually serviced*, ~100/s over the ~11
near NPCs = **~9 Hz think each** (≈ the 113 ms bubble target). The near-peer NPCs
were thinking plenty. (SchedulerLog/`xrr_rpc stats` not needed — the hit rate
already proves NPCs reach the scheduler.)

### New prime suspect: PERCEPTION, not throughput

If NPCs think at ~9 Hz and vision runs inside `shedule_Update`
(`Exec_Visibility` → `memory().update`, CustomMonster.cpp:377-378 — **think path,
not UpdateCL**) at half that (two-phase `eye_pp_stage` ping-pong), and vision range
(`update_range_fov`) is irrelevant point-blank, then a point-blank NPC ignoring the
peer is **not a sim-rate problem**. The starvation framing (doc 97/100 §1-2) was
chasing the wrong layer.

Re-reading the load-bearing clue with this lens: on host teleport, think rate did
**not** change (the bubble already had it). The only new thing teleport introduces
is *a perceivable target the host NPCs already engage — the real host actor
(`db.actor`)*. Verified non-causes: proxy host-side position is network-driven to
the peer's true remote location (`xrr_proxy_stalker.cpp:157`), so it stands **among**
the host boars — not a position bug; `CProxyStalker` is a full `CAI_Stalker`, so it
is a normal perceivable stalker.

**H3 (new): host AI does not spontaneously acquire the peer's `CProxyStalker` as a
visual enemy; the real actor masks this whenever the host is near.** The apparent
"degrades at >400 m" is an artifact of the actor being absent there, not a distance
term in the AI. Sub-candidates, mutants vs stalkers split cleanly:

- **Mutants (clearest symptom).** Monster aggression is largely *actor-targeted*
  (`db.actor` hunt schemes); the proxy is not the actor, so a wandering boar squad
  has no built-in reason to engage it. Near the host the real actor draws them;
  far, nothing does. No distance term, no render-gating required — fits "walk up
  unattacked" + "instant on teleport" exactly.
- **Stalkers (partial).** Faction/relation-driven (the elaborate community/personal
  goodwill overlay in `xrr_relation_sync.cpp`), so they *do* engage once triggered —
  matches "recently combated stalkers fine", "fresh ones dull".
- **Hits always work** (damage-memory path) — which is why "kill the squad" succeeds
  regardless; only *passive visual aggro* fails.

Secondary lead worth a look but not required by H3: `crow_core` repeatedly = 0 while
the peer stands inside a squad (22:13:41/22:14:01/22:14:41/22:14:51, wedge=3) — the
close-sphere crow tier isn't capturing the NPCs the peer is beside/behind (only the
forward wedge is). Relevant only if perception turns out to need render/crow
registration (P2/P3 below); irrelevant if H3 (target-designation) is the whole story.

### Decisive discriminator for next session (cheap, isolates the layer)

1. **Passive-acquisition test.** Host stays far. Peer stands point-blank facing a
   boar (and separately a fresh stalker) for ~5 s **without firing**.
   - Never reacts → passive visual acquisition of the proxy is broken (H3).
   - Reacts within ~1–2 s → acquisition works; the earlier "ignore" was motion-only
     (re-open the crow-core-0 lead).
2. **Actor-target check (mutants).** Does *any* host monster ever path toward / face
   the peer before a bullet lands, host far? Total indifference until hit = monster
   target-designation excludes the proxy (the mutant sub-candidate).

Do **not** implement a fix before (1): the fix locus differs entirely —
target-designation (make the proxy an actor-equivalent aggro target for
monsters / seed relation) vs perception-registration (crow/render gating) vs
nothing-scheduler. The scheduler knobs in §5 are now **de-prioritised**: the budget
never binds in this scene.

## 7. SESSION 3 RESULT (2026-07-05): scheduler saturation EMPIRICALLY dead; it's CROW COVERAGE

`SchedulerLog 1` captured for ~2.5 min (host log 22:47:30→22:49:57), scenario =
run around with peer far, then TP host→peer and kill a bandit before quit.

**§2 saturation — DEFINITIVELY DISPROVEN with the §4.1 instrument.**
- **20,624** SchedulerLog lines, **0** with `ItemsActuallyProcessed < ItemsBatch`.
  The host processes the entire overdue batch every step — never drops one item for
  the time budget.
- `Target`/`NewTarget` pinned at the **3.0 ms floor** the whole session (rises only
  on a budget-blown step, xrSheduler.cpp:381 — never happened). `fShedulerLoad ≈ 3`,
  the polar opposite of the predicted "pinned at 66". Host has **~95 % idle AI-sched
  headroom.** Near-peer NPCs get every think interval they request, instantly.

**Corrected symptom (user, session 3): it is REACTION LATENCY, not slow-motion.**
"Peer strafed, the bandit's gun followed late." Locomotion/animation full-speed;
the *decision to re-aim* arrives late. And the decisive code path:

- A stalker's aim (`sight().update()` + `Exec_Look`) runs **per-frame in UpdateCL**
  (ai_stalker.cpp:1249-1257) — but UpdateCL is per-frame **only for a crow**. A
  non-crowed NPC re-points its gun at **think rate**.
- Combat NPCs are **not** shielded: `CAI_Stalker::shedule_Scale` returns the fast
  `0.f` only under `sniper_update_rate` (a sniper-only flag, default false;
  ai_stalker.cpp:1694). The doc's earlier "combat NPCs keep near-front deadlines"
  claim (§2 table) was WRONG — normal combatants ride the same distance ladder:
  5 m→22 Hz, 20 m→11 Hz, 30 m→8 Hz (dwUpdate = 30 + 595·(d/200), xrSheduler.cpp:394).
- Peer crow set = **25 m core sphere (any angle) + 100 m/140° forward wedge**
  (xrr_mirror_registry.cpp:661-685). A bandit engaging the peer at 25-100 m is crowed
  only while it sits in the *forward wedge*. Strafe/circle → it leaves the cone →
  UpdateCL drops to think-rate → aim lags → face it again → snaps tight.

**Teleport clue, finally clean:** TP puts the host camera by the squad → they crow
via the host's own any-angle 30 m / rendered-60 m rules → whole squad gets per-frame
UpdateCL regardless of where the *peer* looks → instant smooth reactions. No CPU
change, no perception change. (Retract §6's `crow_core=0` "smoking gun" — that field
is a once-per-10 s snapshot, i.e. the peer was simply >25 m from every NPC at that
instant; not evidence of a broken tier.)

**Confirmed mechanism (by elimination + verified UpdateCL crow-gating):** reaction
latency = engaged NPCs intermittently leaving the peer crow set → per-frame aim
falls to the 8-11 Hz think ladder. NOT scheduler, NOT network, NOT perception-
acquisition (these engaged NPCs already acquired the peer).

### Fix direction (scheduler has the headroom — request more)

Vanilla force-crows whatever the *host player* fights (it's on-screen). Give the peer
the same guarantee, cheaply, since the budget floors at 3 ms:

1. **Crow any host NPC whose current enemy is a peer proxy** (enemy == a player
   dummy). Keeps combatants per-frame regardless of the peer's facing — directly
   kills the "gun follows late". Primary fix.
2. Optional: floor the think interval for peer-near/engaged NPCs (extend the
   `sniper_update_rate` idea to "engaged with a peer") so even non-crowed awareness
   is snappier. Secondary.
3. Not needed: any scheduler-clamp change (§5.1) — the budget never binds.

**Still inferred, not measured:** that the lagging bandit is actually absent from
`s_crow_set` mid-strafe. One cheap confirmation before/after: add crow-membership +
enemy id to the existing AI trace (xrr_ai_broadcast.cpp trace_npc_state), watch one
strafing engagement.

## 8. SESSION 3 DEEP-DIVE (2026-07-05): pipeline mapped, TWO distinct mechanisms, one open

User clarifications this session (in-game, not inferred), each of which killed a theory:

- **"Reaction latency, not slow-motion."** Bandit tracks a strafing peer late — the gun
  swings correctly but the *decision to re-aim* arrives late. Locomotion full-speed.
- **"Stuck idle NPCs, no host, no aggro."** Separate from aim: bandits/zombies stand /
  tiny-step in place when far from host, not in combat. (aim ≠ locomotion — two bugs.)
- **"Mostly stalkers"** for the stuckness (not the monster path-build race).
- **"Instant recovery at a range"** on host teleport (hard distance threshold, not gradual).
- **"Peer WAS within 25 m"** of the stuck NPCs — so the 25 m any-angle Core crow *should*
  have applied. → the failure is crow set-but-ignored, not coverage.

### Verified pipeline facts (read from code, not theorized)

- **Scheduler is NOT the limiter.** SchedulerLog: 20,624 samples, 0 with
  `ItemsActuallyProcessed < ItemsBatch`; `Target` floored at 3 ms all session (§7).
  Host has ~95 % idle AI-sched headroom; it honors every requested interval.
- **Think interval ladder** (xrSheduler.cpp:394): `dwUpdate = 30 + 595·(d/200)`,
  d = `min(host camera, nearest peer)`. 5 m→45 ms, 20 m→90 ms, 30 m→119 ms. The peer
  term wins near the peer (`sched_bubble_hits ≈ 100/s`), so think *is* boosted there.
- **Combat NPCs are NOT think-rate-protected**: `CAI_Stalker::shedule_Scale` returns the
  fast `0.f` only under `sniper_update_rate` (sniper-only flag, ai_stalker.cpp:1694). The
  doc §2 claim otherwise was wrong.
- **Aim** = per-frame `sight().update()`+`Exec_Look` in `UpdateCL` (ai_stalker.cpp:1249,
  gated `!mirror && !dummy`) — but it tracks the *memorized* enemy position, refreshed by
  `Exec_Visibility`/`memory().update()` in **`shedule_Update` (think path)**,
  CustomMonster.cpp:377. So even a crowed bandit re-aims at a think-rate-stale point →
  lag at 8–11 Hz combat range.
- **Locomotion is `UpdateCL`-driven** (crow-gated): `UpdateCL` → `UpdatePositionAnimation`
  (gated `Local() && !mirror && g_Alive()`, CustomMonster.cpp:572) → `movement().on_frame`
  → `move_along_path`, scaled by `client_update_fdelta`.
- **The 100 ms clamp** (CustomMonster.cpp:469, inside `UpdateCL`):
  `m_client_update_delta = min(now - last_UpdateCL, 100)`. Crowed → `UpdateCL` every frame
  → delta ≈ 7 ms → full speed. Non-crowed → `UpdateCL` once per think; if think interval
  > 100 ms (i.e. > ~24 m from both anchors) the delta is clamped to 100 ms and the excess
  real time is **silently dropped** → tiny steps / crawl.
- **"Instant at a range"** = host camera `CROW_RADIUS` = 30 m, any-angle
  (xr_object.cpp:393). Cross it → NPC host-crowed → per-frame `UpdateCL` → clamp stops
  biting → snap. This is the "range from the actor" gate; the proxy doesn't provide it.

### Crow mechanism under MT — checked per user request, UNCHANGED

- `get_crows()` thread-split (`m_crows[0]` main / `[1]` worker) is **baseline Anomaly
  2019** (`d404b95d9`), not the merge.
- `UpdateCL` self-sustain (`AlwaysTheCrow()→MakeMeCrow`, xr_object.cpp:388) and the
  `shedule_Update` floor (line 410) are baseline, untouched.
- The one thing wpo-mt rewrote — `CObjectList::Update` (demonized, 2025) — is
  **functionally equivalent** (`_alloca` array → reused vector; same merge→copy→clear→
  reset→UpdateCL sequence). No rate change.
- `Objects.Update` (crow loop) runs on the **main thread** (IGame_Level::OnFrame ←
  seqFrame ← FrameMove, device.cpp:394/723); worker scheduler is dispatched later
  (device.cpp:484) and **joined** at `wait()` (535) before the next frame — no cross-frame
  overlap on `m_crows`.
- Crow set builder (`xrr_crow_set_rebuild`, mirror_registry.cpp:703) runs **every frame**,
  correct order (`refresh_sched_peer_views` then rebuild, xrr_net_manager.cpp:770), 25 m
  any-angle Core tier, scanning `alive_npcs()` — the **same registry** that broadcasts
  these NPCs to the peer, so they can't be missing from it.

### Dead theories this session (with the killer)

| Theory | Killed by |
|---|---|
| Scheduler saturation (§2) | SchedulerLog: 0/20624 backlogged, Target floored 3 ms |
| Bubble not applied (§3a) | sched_bubble_hits ~100/s, wedge crows present (§6) |
| Broadcast/network latency | user: actions themselves late, not presentation |
| Perception-only (proxy not acquired) | engaged NPCs *do* track — it's latency, not blindness |
| Crow *coverage* (25 m + wedge too narrow) | user: peer WAS within 25 m → should be Core-crowed |
| Crow *mechanism* changed by MT | git-verified unchanged; self-sustain reads correct |
| `monster_stuck_fix` async-path race | monsters-only + not distance-gated; stuck ones are stalkers |

### The contradiction (open)

By the verified code, a within-25 m NPC → in `s_crow_set` → `AlwaysTheCrow` true →
self-sustains per-frame `UpdateCL` → smooth locomotion. **Observed: it's stuck.** So
per-frame `UpdateCL` is not happening despite crow membership — "set and ignored" — and
static reading can't localize it (the logic as written is correct). This is a runtime/MT
failure that must be **measured**, not read.

### Instrument added (this commit) — `[xrr-crowdbg]`

In `xrr_crow_set_rebuild`, throttled ~2 s, for NPCs within 30 m of any peer, log:
`{id, dist_to_peer, in_s_crow_set?, client_update_delta(ms), frames_since_UpdateCL, name}`.
Toggle: file-static `XRR_CROW_DEBUG` (mirror_registry.cpp). Decisive read next session:

- `in_set=1, ucl_delta≈7–16, frames_since≈0–1` → crow works; stuckness is elsewhere.
- `in_set=1, ucl_delta≈100, frames_since≫1` → **crow set but not per-frame UpdateCL**;
  bug is in the `Objects.Update`/`MakeMeCrow` plumbing under MT (user's suspicion).
- `in_set=0 despite dist<25 m` → the set *builder* has a hole (stale peer views / proxy
  position / classification); fix the rebuild.

### Fix directions (contingent on the instrument)

- If think-rate is the aim limiter: floor near-peer / peer-engaged NPC think interval
  (extend `sniper_update_rate` to "engaged with a peer"). Affordable — scheduler 95 % idle.
- If crow set-but-ignored: fix the MT crow→UpdateCL plumbing so membership yields per-frame
  `UpdateCL`.
- If builder hole: fix `alive_npcs()` / peer-view freshness feeding the rebuild.
- Not a fix: scheduler-clamp changes (§5.1) — budget never binds.

## 9. RESOLVED (2026-07-05, session 4): it's the THINK-RATE LADDER, bubble works

`[xrr-crowdbg]` instrument built + run (peer walking <25 m among a bandit squad on
Zaton, then host TP to peer). **Crow→UpdateCL is confirmed FINE and is discarded as a
cause:** every near-peer stalker/bandit read `in_set=1, ucl_delta=4–10 ms,
frames_since_ucl=1` — per-frame `UpdateCL`, full-speed locomotion integration. (Lone
outlier: dog id=25455 `in_set=1` but `frames_since_ucl≈9000` — crowed yet never
UpdateCL'd; a single mutant, filed as a separate oddity, not the stalker pattern.)

So the stutter is **think rate** (`shedule_Update`), which crowdbg's first version didn't
measure. User's controlled A/B (Zaton, long session) is decisive:
- >500 m: a controller reacted properly; stutters rare → the bubble IS holding think rate.
- Fight mercs in the far corner, TP host to peer → think rate rose.
- Spawn 2×10 military, TP host away → their tick rate dropped; TP back → rose.
- Vision detects the peer but responds **late**; stalkers show slower direction changes
  when host far (mutant locomotion interp hides it); path "small steps" is *inconsistent*.

**Arithmetic correction (supersedes §7/§8 numbers).** `CCustomMonster::Load` sets
`shedule.t_min=100, t_max=250` (CustomMonster.cpp:869) for stalkers AND monsters. So in
the scheduler (xrSheduler.cpp:394): `dwMin=max(30,100)=100`, `dwMax=(1000+250)/2=625`,
`dwUpdate = 100 + 525·scale`, `scale = min(host_cam,peer)_dist/200`, clamped **[100,625] ms
= [10 Hz, 1.6 Hz]**. Earlier §7/§8 used `dwMin=30` (→ bogus 22 Hz at 5 m). The real ladder:
0 m→10 Hz, 20 m→6.6 Hz, 30 m→5.6 Hz, ≥200 m→1.6 Hz. **A stalker never thinks faster than
10 Hz, even at the host's feet.**

**Conclusion: the peer bubble works correctly and is NOT a bug.** `xrr_nearest_peer_dist_sq`
(mirror_registry.cpp:587) reads the same peer views the crow set uses, is thread-safe
(main-thread refresh at frame start, worker joined before next frame), and
`sched_bubble_hits ≈ 120/s` confirms the peer term wins. The ladder is **symmetric** —
peer@20 m == host@20 m == 6.6 Hz — so TP-ing the host in raises think rate only because the
host ends up *closer* than the peer was (point-blank ~10 Hz). Squads slow on host-TP-away
because the host was the closer anchor. The bubble is doing its job (holding ~6 Hz vs a
1.6 Hz collapse); it just tracks distance and tops out at vanilla's 10 Hz cap.

Symptom → mechanism (all one root = 5–7 Hz think at typical 20–30 m near-peer range):
- vision "delayed" = `Exec_Visibility`/`memory().update()` refresh at think rate.
- stalker slower direction changes = GOAP/path decisions at think rate.
- inconsistent small-steps = think-rate *variance* across a wandering squad (near members
  ~7 Hz, far ~3 Hz); + possibly the `monster_stuck_fix` async path race (monsters-only).

### Discarded theories (final)
scheduler saturation (SchedulerLog 0/20624) · bubble-not-applied (120 hits/s) · network
latency · vision-blind (detects, just late) · crow coverage (peer <25 m, Core-crowed) ·
crow mechanism / MT plumbing (crowdbg: per-frame UpdateCL) · perception/target-designation
(engaged NPCs do track).

### Fix (enhancement, not bug — scheduler is 95 % idle, SchedulerLog-proven)
The bubble gives *vanilla parity* (peer@D == host@D). To make peer-near AI feel
host-point-blank everywhere in the bubble, **floor the effective near-peer distance**: in
`shedule_Scale`, when a peer is the nearest anchor and within a combat-core radius (~30–40 m),
return `scale ≈ 0` → `dwUpdate ≈ t_min = 100 ms` (10 Hz) regardless of exact distance. Cheap,
gated, vanilla-shaped (host at 0 m already returns ~0). Optionally push further by lowering
`t_min` for peer-engaged NPCs (>10 Hz, beyond vanilla) since headroom allows — but 10 Hz
matches host best-case and is the conservative target. Validate via `[xrr-crowdbg]` `dwupd`
(now logged): should drop to ~100 ms for near-peer NPCs after the floor.

### Open side-items
- dog id=25455: crowed but `frames_since_ucl≈9000` — why does a crowed mutant never get
  `UpdateCL`? Separate MT/crow oddity, low priority.
- `monster_stuck_fix 1` A/B for the inconsistent monster path "small steps".

## 9.1 CORRECTION (2026-07-05): §9 "bubble works" is FALSIFIED — asymmetry confirmed

§9 asserted "host lands closer than the peer" to keep the no-bug conclusion. That was an
**unfounded gameplay assumption**, and the user's answers falsify it:

- Host TP'd **co-located** with the peer (same distance to the NPCs) — yet think rate rose.
- In the spawn-2×10 test the **peer was <25 m** from the squads — yet their tick dropped
  when the host TP'd away, and rose when it returned.

`shedule_Scale` uses `nearest_sq` regardless of which anchor supplied it, so host@D and
peer@D are identical **by code**. Both observations therefore CONTRADICT the code: at equal
distance the peer term is NOT delivering the think rate its distance implies, and think is
**host-dominated even with the peer close**. So the peer bubble is under-performing — a real
bug — despite `sched_bubble_hits ≈ 120/s`. §9's "resolved" is retracted; still open.

The prior instrument logged a *computed* `dwupd` (reproducing the formula), which is
worthless if the formula isn't what the NPC actually gets. Replaced with a **measured**
think interval: `m_xrr_dbg_think_ms` = real ms between `CCustomMonster::shedule_Update`
calls (CustomMonster.cpp, after the mirror early-out; member in CustomMonster.h), logged by
crowdbg as `think=…ms` beside `calc=…ms` (the ladder prediction) and `peer_d`/`host_d`.

Decisive next run (walk peer <25 m among NPCs, host far, then TP host in):
- `think ≫ calc` at small `peer_d` → **peer bubble not reaching this NPC** (the bug); then
  `think` drops when `host_d` shrinks on TP → confirms host-dominated. Localizes to
  `xrr_nearest_peer_dist_sq` worker read / `sched_peer_views` freshness on the worker /
  which NPCs `sched_bubble_hits` actually covers.
- `think ≈ calc` and it tracks `min(peer_d,host_d)` → ladder really is symmetric; then the
  co-located rise must be a non-`shedule_Update` path and I look there.

Do NOT propose a fix until `think` vs `calc` is read. No more gameplay assumptions.

## 9.2 SESSION 5-6 RESULT (2026-07-06/07): stalker probe fixed; ladder IS symmetric — think rate exonerated

**Session 5 (2026-07-06): the instrument was blind to stalkers.** `m_xrr_dbg_think_ms` was
written only in `CCustomMonster::shedule_Update`. Monsters route through it
(`CBaseMonster::shedule_Update` → `inherited::`, base_monster.cpp:397), but
**`CAI_Stalker::shedule_Update` (ai_stalker.cpp:1368) calls `inherited::inherited::` —
skipping `CCustomMonster` entirely** — so every stalker logged `think=0ms(0.0Hz)`, an
artifact. The §9.1 decisive test had never actually run for stalkers (the class the bug is
about). Valid monster data from that run (flesh 27254/27255): think≈calc, flat across a
host TP (host_d 1007→15 left think≈114 ms) — symmetric for monsters even at 1 km.
Probe relocated to the top of `CAI_Stalker::shedule_Update`; rebuilt.

**Session 6 (2026-07-07, host log 15:41–15:46, MARK_ tagged): the decisive stalker capture.**
Timeline: host_solo 15:41:20 → peer_joined :48 → peer_tp_to_far_away_squad 15:42:03 →
peer_close_to_squad :26 → peer_over_25m 15:43:06 → peer_less_25m_squad :34 →
host_spawn_squad_close_to_him 15:44:02 → host_tp_to_peer :48 → host_less_25m 15:45:18 →
host_tp_out :53 → END 15:46:14. Two squads at the peer site (`sim_default_military_*` at
peer_d 2–8 m, `sim_default_killer_*` + zat_stancia mercs at 9–19 m), host_d ≈ 1030 m.

Per-window stats (n = crowdbg samples, bucket = min(peer_d, host_d)):

| window                      | bucket | n   | think avg | calc avg | ratio | think max |
|-----------------------------|--------|-----|-----------|----------|-------|-----------|
| peer_close_to_squad         | 10-25  | 199 | 152 ms    | 133 ms   | 1.14  | 207 |
| peer_less_25m_squad         | 10-25  | 223 | 156 ms    | 140 ms   | 1.12  | 234 |
| peer_over_25m               | 10-25  | 185 | 165 ms    | 141 ms   | 1.17  | 274 |
| host_spawn_squad_close      | 10-25  | 290 | 161 ms    | 139 ms   | 1.16  | 275 |
| host_tp_to_peer             | 10-25  | 135 | 147 ms    | 136 ms   | 1.08  | 212 |
| host_less_25m               | 10-25  | 132 | 144 ms    | 138 ms   | 1.05  | 185 |
| host_tp_out                 | 10-25  |  81 | 140 ms    | 130 ms   | 1.08  | 177 |

**Verdict — §9.1 branch 2: `think ≈ calc` everywhere; the ladder is symmetric and the peer
bubble delivers host-parity think rates to STALKERS too.** Stalkers 2–8 m from the peer with
the host at 1 km think at 8–9 Hz (think 108–122 ms vs calc 103–111 ms) — exactly the ladder.
When the host later stood <25 m from its own squad the ratio was the *same* (1.05–1.08 vs
1.12–1.17 peer-side; the small residual tracks squad *freshness*, not anchor —
host_spawn_squad_close at 1.16 matches the peer windows). Host TP in/out moved nothing.
Only outlier: first sample after the peer TP (think max 642 ms) = the pre-TP far interval
carrying over once — expected transient. All-NPC synchronized spikes to ~175–275 ms
(e.g. 15:42:30.898 across both squads at once) look like frame hitches, not starvation.

**Consequences:**
- `shedule_Update` frequency is EXONERATED as the dullness mechanism. The §9.1 user
  observation "think rose when host TP'd in" was a *perceived liveliness* change; measured
  think did not move. Whatever improves near the host is a **non-`shedule_Update` path**.
- Broadcast wire checked (xrr_ai_broadcast.h): distance bands are **peer-anchored**
  (entity↔peer), in-cone <50 m = every tick (~60 Hz), out-of-cone floor 12 ticks (~5 Hz).
  Not obviously the mechanism for an in-view NPC either.
- Candidate host-anchored layers to discriminate next (need user observations, not code
  guesses): Lua scheme/logic gating on `db.actor` distance (xr_logic `on_actor_dist_*`,
  danger/combat conditions), stalker perception of the *proxy* vs the *actor* as a target,
  peer-side mirror presentation (out-of-cone 5 Hz floor + interpolation), sound/hit danger
  propagation from peer weapons.
- OPEN QUESTION to settle with the user before any code hunt: in *this* capture did the
  dullness actually reproduce, and is it detection-of-peer, NPC-vs-NPC combat, or idle
  behaviour that looks dull? How was "actions late, not presentation" (§ settled list)
  originally established, given these NPCs are only ever *seen* through the mirror stream?

## 9.3 NEW PRIME SUSPECT (2026-07-07, s6): broadcast amortization saturation — measured

**User discrimination answers (s6):** dullness DID reproduce in this capture; it is
specifically **mid-combat aim/turning** (slow tracking, few direction changes) — NOT
detection/aggro latency, NOT idle motion; it affects NPCs **dead-center in the peer's
view** (not an out-of-cone artifact); the historical "host TP made AI lively" was judged
from the **peer's screen**. So the dull thing is what the peer *renders* for engaged NPCs.

**Measured (host log `[xrr-stats]`, `bcast=npc/eligible/emitted`): `emitted` is PINNED at
`XRR_AMORT_CAP = 20` for the entire session**, from peer-join to END, while `eligible`
runs 22–76 and `npc_count` 98–161:

- Peer 1 km away: npc jumps 98→157-161 (second alife bubble online), eligible 44–76.
- Host TP'd to peer (15:45): npc drains 157→131 (old bubble going offline), eligible 40–54
  — still over cap.

Mechanics (`xrr_ai_broadcast.cpp on_host_tick`): eligible NPCs are served round-robin,
max 20 per 16 ms tick (`XRR_AMORT_CAP`, tied to `XRR_BULK_CHUNK_BYTES` by static_assert).
A near-peer in-cone NPC is *due every tick* (band says ~60 Hz) but gets **visited only
every ceil(eligible/20) ticks ≈ every 48–64 ms**, with extra jitter because the cursor
indexes a per-tick-rebuilt array (identity slippage → stochastic 100 ms+ gaps).

Why that is exactly the symptom: mirror **gun/head aim** is per-frame target-tracked
locally (`m_xrr_aim_target_host_id` → SetPointLookAngles, ai_stalker.cpp:1115) so aim
proper is wire-rate-independent — but **body yaw + position** ride `NET_Last` bracket
interpolation from the wire, and engine NET interp needs **packet interval < 50 ms**
(NET_Latency = 50 ms — see engine_npc_refresh_rate_model). 48–64 ms + jitter = stepping /
held extrapolation = "turns slowly, fewer direction changes", worst mid-combat when body
yaw actually changes fast. Detection/reaction (host-side AI) measured fine — consistent.

Why it correlates with host↔peer distance: separation > switch-distance ⇒ **two online
alife bubbles ⇒ ~2× online NPCs ⇒ eligible ≫ cap**. Co-located ⇒ one bubble. The
historical "lively on host TP" would be the bubble-merge draining npc_count over the
following ~minute — not the TP itself.

**Tension to resolve (asked of user):** in s6 the cap stayed saturated even in the
host-co-located windows (eligible 40–54) — prediction: the peer should have seen the squad
STILL dull-ish at 15:45:18–15:45:53. If the user instead saw an instant improvement on TP,
amortization is not the (whole) mechanism.

**Next instrument (needs build):** per-NPC actual send interval to the peer (ms since last
`write_state_wire` for that host_id↔peer) logged in crowdbg beside think/calc — direct
ground truth of wire starvation per watched NPC.

**Fix directions (do NOT implement until send-interval is read):** two-class amortization
(in-cone near-band NPCs exempt from / prioritized within the cap; far NPCs share the
remainder), or emit multiple chunks per tick to raise the cap, or age-priority ordering
(serve largest `m_tick - last_sent_tick` first). All wire-neutral (no proto bump).

### 9.3.1 Second look after user answers: THREE compounding mechanisms, one code-certain

User answers to the follow-up: in s6 the peer saw **instant, clear improvement** the
moment the host arrived (15:45 window) — while `[xrr-stats]` shows the amortization cap
still saturated there (eligible 40–54). So the cap alone cannot explain the perceived
swing. Deeper dig found three compounding mechanisms, all degrading the peer's
*presentation* of engaged NPCs:

**(a) AIM-TARGET RESOLVE GAP — code-certain, explains "instant on host arrival".**
`xrr_resolve_aim_target` (xrr_mirror_apply.cpp) resolves an `AI_AIM_TARGET` host id via
(1) mirror registry, (2) player-dummy registry, (3) identity `net_Find`. The receiving
peer's **own proxy** resolves through NONE of these: the join bulk deliberately skips it
(xrr_peer_proxy.cpp:241 — "the peer doesn't need a mirror of itself") and nothing ever
registers it in the peer's local dummy registry. Consequence: an NPC aiming **at this
peer** never gets the per-frame `SetPointLookAngles` tracking path — it renders with
wire angles at the starved bulk rate — while NPCs aiming at any *other* target (another
NPC's mirror, the host's avatar dummy) track smoothly per frame. This is exactly "NPCs
track ME sluggishly"; and the moment the host walks in, engaged NPCs whose sight action
retargets to the host actor / other resolvable objects snap to smooth per-frame tracking
= the instant improvement. (The identity fallback may even return an unrelated local
object with a colliding id.) Note the resolver does not log failures — the header comment
claiming a WARN was stale (fixed); s6 logs can't confirm/deny directly.

**(b) Amortization saturation (§9.3, measured):** per-NPC bulk sends ~15–27 Hz instead of
60 while eligible ≫ cap. Degrades body-yaw / position cadence (fallback path that (a)
lands on, and body yaw always — body yaw is never target-tracked by design).

**(c) Peer-side coalescer drops DISJOINT chunks — measured.** `dispatch_pending`
(xrr_net_rpc.cpp:776) keeps only the LAST `ALIFE_NPC_STATE_BULK` per sender per dispatch
tick. That "newer supersedes older" assumption is wrong under round-robin amortization:
consecutive chunks carry *different* 20-NPC subsets, so every coalesce discards a whole
chunk's updates. Peer log s6 (`xrr_rpc_stats` was ON): `AI_STATE_B:…(-N)` = 1–13 dropped
per 5 s steady-state (~1–4 %), bursts of −51/−88. Stretches the tail of (b)'s intervals.

**Priority of investigation: (a) first** — it is code-certain, matches every observation
(mid-combat tracking, dead-center, instant host effect, peer-far correlation = peer is
the only resolvable-target-free enemy around), and is cheap to fix. Candidate fix shapes
(NOT implemented — needs user decision): host-side per-peer substitution in the bulk
writer (when `aim_target_host_id` == the receiving peer's own proxy id, write a sentinel
e.g. 0xFFFE = "YOU"; peer resolves the sentinel to its local `Actor()`), or teach the
peer its own proxy host id during join and add a step 2.5 to the resolver. The sentinel
variant keeps all knowledge host-side and is backwards-degradation-safe.

**Instruments staged this session (uncommitted, NEED BUILD):**
- crowdbg `send=age/last/max` — actual per-NPC bulk send cadence to the peer
  (`dbg_send_stats` on XrrAiBroadcast; fields on PeerSentState; update_cache records).
- Console cvar `xrr_bcast_period` (0 = auto, 4–66 forces the broadcast tick period) —
  A/B knob: 33/66 should REPRODUCE dullness host-co-located if wire cadence matters;
  note the accumulator fires at most once per host frame, so values below the host
  frame time saturate at frame rate, and the receive-side coalescer (c) bounds the
  peer's consumption to one chunk per peer frame regardless.

## 9.4 SESSION 7 (2026-07-07 16:56–17:00): fix (a) SHIPPED but insufficient; (b) is next

Fix (a) implemented + committed as **7ac762a94** (`XRR_AIM_TARGET_SELF` 0xFFFE sentinel:
host bulk writer substitutes per receiver when the aim target is that peer's own proxy;
peer resolver maps it to local `Actor()`; wire-shape neutral, no proto bump). Both host
and peer verified running the new build (xrCore build 10012 Jul 7, session 16:55 after
the 16:33 deploy).

**Capture read (MARK_ 16:56:50–17:00:02, `send=` instrument live):**
- RED HERRING RESOLVED: the merc/station squad (21432–21468) shows `send=never` +
  `ucl=0` because they are **corpses** (peer log `MirrorSetup corpse` at join; user
  confirms dead bodies on peer screen; host-side static). `g_Alive()` correctly excludes
  them from the bulk; crowdbg watching corpses is just noise (think probe still ticks on
  dead stalkers — scheduler keeps scheduling them, ladder-tracking `think` on a corpse
  is expected). Optional cleanup: filter `!g_Alive()` out of crowdbg.
- Alive military squad (30530–30572, peer_d 3–6 m): `send last=15–119 ms, max 114–255 ms`
  typical — the measured §9.3(b) amortization deficit (eligible 43–82 vs cap 20,
  emitted pinned at 20 all session again). Static NPCs show exact 2400 ms gaps =
  HEARTBEAT_TICKS×16 ms — correct delta behaviour, not starvation.
- Combat vs the peer DID occur pre-host-TP (peer log: NPC_SHOTS ramp 16:57:55,
  NPC_HIT_P from 16:58:15; host_tp_in 16:58:26) → fix (a) path was exercised.

**User verdicts (s7):** merc squad = dead bodies (correct); military aggro after
~10–20 s exposure at <25 m (delayed detection — OPEN side item, relations confirmed
correct: hostile faction, red crosshair); **aim tracking of the peer STILL SLUGGISH**
with fix (a) active on both sides.

**Why (a) alone can't be enough (code-confirmed):** stalker combat sight is object-typed
(`CSightAction(enemy, true, true)`) only while the enemy is currently VISIBLE
(stalker_combat_actions.cpp:275/485/652/1094); the moment visibility drops it switches to
`eSightTypePosition` with a memorized position (:492/667/777/894/1045) — no object, no
AI_AIM_TARGET, aim angles ride the wire. And the BODY yaw + position ride the wire
ALWAYS (SetPointLookAngles only overrides head/torso). A strafing NPC tracking the peer
reads as sluggish through its body motion at 48–255 ms update gaps regardless of how
smooth the head bone is. → the perceived symptom is dominated by **(b) wire starvation**.

**NEXT (proposed, not yet implemented): fix (b) — near-band priority in the amortizer.**
In Phase A.5/B: NPCs whose relevance skip == XRR_SKIP_NEAR (in-cone, <50 m of a peer)
are served EVERY tick ahead of the round-robin; the remaining budget (cap − hot count)
round-robins the rest. Keeps the 20-entry chunk invariant, wire-neutral. Expected: near
NPC state at 60 Hz (16 ms gaps, under the 50 ms NET-interp threshold) instead of 48–255 ms.
Optional companion instrument: `aimself=N` counter in [xrr-stats] to quantify how often
AI_AIM_TARGET(SELF) actually fires during combat.

**Open side item (new, separate):** ~10–20 s aggro delay against the peer at <25 m in
plain sight (relations correct). Not think-rate (measured fine). Candidate layers:
vision value accumulation for non-actor targets, enemy-manager evaluation cadence,
combat_ignore safe-zone/story gates. Needs its own instrumented pass — do not conflate
with the presentation bug.

## 9.5 TEST 2 RESULT (2026-07-07): WIRE EXONERATED as the perceived symptom — fix (b) SHELVED

A/B with `xrr_bcast_period 66` (stream deliberately starved to ~15 Hz): the peer saw
**stuttering stalkers with latency-like periodic teleports** — a *different, recognizable
artifact*. The actual bug is the opposite texture: **motion is smooth, but the NPCs are
"dumber/slower/simpler"** (user's words). Conclusion: the measured §9.3(b) amortization
deficit is real but its artifact is NOT what the user perceives — wire cadence and mirror
presentation are exonerated for this symptom. Fix (b) (near-band amortizer priority)
is SHELVED for this bug (may still be worth doing someday for the teleport-stepping
texture under load, but it will not fix the dullness).

**Surviving hypothesis: host-side BEHAVIORAL reduction** — NPCs near a proxy-only player
genuinely make fewer/simpler decisions than NPCs near the actor, with instant recovery
when the actor arrives. Think rate measured fine, so the reduced layer sits between
"thinks at 8 Hz" and "acts smart": candidates include NPC perception of the proxy
(visual-memory accumulation, sound-danger from proxy fire — note proxy shots DO run the
full host weapon state machine via fire_mirror_shells, but bullets are cosmetic
host-side; hit danger arrives only via PEER_NPC_HIT), enemy/danger evaluation, squad
AgentManager inputs, or animation-advance gating for unrendered NPCs.

**DECISIVE NEXT STEP — Test 1 (NPC-vs-NPC control), host-seeded:** host TPs to peer,
spawns two mutually hostile squads, TPs out 1 km; peer waits ~30 s (spawn settle), then
watches the NPC-vs-NPC fight.
- Fight LIVELY on peer screen → presentation confirmed fine AND general near-peer
  simulation fine → dullness is specific to NPC-vs-PROXY interaction → instrument host
  perception of the proxy (sound memory, visual memory, danger manager entries).
- Fight ALSO dull/simple → not proxy-specific → host-side global degradation for
  NPCs far from the host camera that think-rate doesn't capture (animation advance,
  bone/anim-gated action completion, agent-manager inputs) → instrument there.

## 9.6 TEST 1 RESULT (2026-07-07, user had already observed): NPC-vs-NPC IS ALSO DULL

Branch 2 of §9.5: the dullness is **not proxy-specific** — the whole simulation near a
far-from-host peer behaves "dumber/slower/simpler", NPC-vs-NPC combat included, while
think rate (8–9 Hz) and UpdateCL cadence (per-frame) are measured-healthy. Something
host-camera-anchored degrades NPC *inputs or decisions* despite healthy loop cadences.

Chased and NOT (yet) guilty by code-reading (all checked this session):
- AI sound events: `Event_Propagade` fires in ALL non-stopped emitter states including
  `stSimulating` (inaudible-to-listener), SoundRender_Emitter_FSM.cpp:299-303; emitters
  are not distance-culled at creation; `SoundEvent_Register` (IGame_Level.cpp:280)
  queries by SOUND position, not listener. One unexplored corner: the `//v2v3v4`
  fork hack in `i_start` (SoundRender_Core_StartStop.cpp:36) cancels emitters whose
  START is beyond max_distance from the listener — but that path only runs when
  update_culling PASSED, so far sounds should route to stSimulating first.
- CAgentManager (squad combat coordination): updates from stalker shedule_Update at a
  1000 ms self-throttle (ai_stalker.cpp:1355) — think-cadence, not camera-anchored.
- CSoundPlayer::play: no camera/distance gate in xrGame sound_player.cpp.

**Code-reading exhausted — switched to measuring the brain directly. New crowdbg
brain-input probe (uncommitted, NEEDS BUILD), xrr_mirror_registry.cpp:** per alive
near-peer stalker, appended to the crowdbg line:
`vis=U nyv=U snd=U hit=U dgr=U ene=ID act=ID`
(visual memory count / not-yet-visible accumulator count / sound memory / hit memory /
danger memory / selected enemy id / GOAP current action id). Corpses now filtered out of
crowdbg (g_Alive guard) — kills the send=never noise.

**Capture protocol:** host seeds two mutually hostile squads at the peer, TPs 1 km out;
peer watches the dull fight ~60 s (MARK), host TPs in ~60 s (MARK). Diff the brain
columns between windows for the SAME NPC ids:
- `snd` ≈ 0 host-far but > 0 host-near during gunfire → AI sound events ARE
  listener-gated somewhere → deafness confirmed, hunt the gate with that certainty.
- `vis`/`nyv` collapsed → vision/visual-memory starved (also would explain the 10–20 s
  aggro delay against the peer).
- All inputs healthy but `act` static across samples host-far, changing host-near →
  decision/execution layer (planner/animation-gated action completion) — probe there.

## 9.7 ACTOR-ANCHOR SWEEP (2026-07-07): full inventory in doc-104

A multi-agent sweep of engine C++ + vanilla Lua + modded-exes scripts for every
actor/camera-anchored behavior gate is consolidated in
**104_actor_anchor_inventory.md** (also the blast-radius baseline for the proxy-actor
architecture question). Headline for THIS bug: no single critical gate; dullness is
likely a SUM — top candidates: **step_manager.cpp:165** (footstep sounds gated <50 m
of HOST CAMERA → NPCs near a far peer are movement-deaf; also explains the 10–20 s
aggro delay; testable via the §9.6 `snd=` probe), xr_logic `on_actor_dist_*` scheme
dormancy, `NPCsLookAtActor` host-only idle tracking, xr_danger killer-witness
escalation host-only, and host-anchored repopulation/sim-targeting. Fix order and
class model (camera vs singleton vs type-check) in doc-104.

*(Superseded for THIS bug by §9.8: the user found the symptom does NOT reproduce on
`develop` — a develop-gamma regression, so the vanilla-common doc-104 inventory can't
be the primary cause. Doc-104 stands as conversion backlog / proxy-actor blast radius.
The step_manager fix stayed in as a nice-to-have; user saw no long-range improvement
from it.)*

## 9.8 ~~ROOT CAUSE FOUND~~ **RETRACTED** (same day): bones LOD is DEAD CODE — `OPTIMIZE_CALCULATE_BONES` is not defined

**RETRACTION (user caught it):** the entire CalculateBones LOD block analyzed below sits
under `#ifdef OPTIMIZE_CALCULATE_BONES`, and the define is **commented out** —
`src/xrEngine/device.h:25: //#define OPTIMIZE_CALCULATE_BONES` — on develop-gamma AND in
upstream THEIRS itself. The LOD never runs in any build; it cannot be the regression.
The staged SkeletonRigid.cpp peer-exemption is **KEPT (user decision)** as
future-proofing: it is inert while the define is off, and the moment anyone enables
OPTIMIZE_CALCULATE_BONES (a plausible perf toggle) it prevents the exact co-op
regression analyzed below from going live silently. The analysis below is kept for the
record — the *reasoning* about what stale bones would do was sound; the code just never
executes today. **NEW AUDIT RULE from this failure: never claim causality
without verifying the code is (1) compiled in — check every enclosing #ifdef and project
define, (2) enabled — check cvar defaults, (3) actually reached — add a probe if in
doubt.** The bug remains OPEN; the develop↔develop-gamma branch discriminator remains
the ground truth. Continuation: doc-105 (gap-closing audit handoff).

**Branch discriminator (user):** the dullness does NOT reproduce on `develop` — only on
`develop-gamma` → a GAMMA/MT-merge regression, not vanilla actor-anchoring. Symptom
details that localize it: mutants visibly less affected than stalkers; boar melee
attacks "don't land"; controller psy-attack instant; pseudogiant stomp works at 1 km;
user "can't tell if it's distance or camera/visibility" that smooths it out.

**Mechanism — `CKinematics::CalculateBones` camera LOD (SkeletonRigid.cpp:23,
`OPTIMIZE_CALCULATE_BONES`, "demonized" modded-exes feature merged in M1/M2; develop's
CalculateBones is the vanilla mutex version — 91-line diff):**
- `update_rate_k = max(1, IK_CALC_SSA / CalcSSADynamic(...))` — bone update interval
  multiplied by screen-space-area factor **relative to the HOST camera** (at 1 km the
  factor is enormous → bones refresh seconds apart).
- Out of the host frustum AND `perceived_dist >= IK_ALWAYS_CALC_DIST` (20 m!):
  **`bForceExact = FALSE` — even when the CALLER passed TRUE**. AI code passes TRUE
  exactly when it needs fresh matrices.
- Third branch (`r__optimize_calculate_bones`, default 1, cvar-gated): small-SSA
  objects also lose bForceExact.

**Why this is the bug:** every bone-derived AI input for NPCs the host camera isn't
looking at goes stale — the stalker EYE matrix position (vision ray origin), fire/aim
bone positions, monster MELEE contact checks, visibility boxes (CalculateBBox). Think
runs at full measured rate on garbage inputs = "smooth but dumber/slower/simpler".
Explains every observation: stalkers (vision+aim = all-bones) hit hardest; melee whiffs
(boar); position-based abilities unaffected (controller psy, gigant stomp); instant
recovery when the host approaches (enters frustum/20 m); the fuzzy
"distance-or-visibility" boundary (it's frustum OR 20 m OR SSA threshold); develop
clean (no such LOD). The §9.6 brain probe would have shown healthy snd/vis counts with
static/DUMB act — inputs poisoned below the memory layer.

**FIX STAGED (uncommitted, needs build): peer-aware bones LOD.** SkeletonRigid.cpp:
compute `xrr_peer_near = xrr_nearest_peer_dist_sq(sphere.P) < IK_CALC_DIST²` (100 m,
tunable via ik_calc_dist) only when the LOD would degrade; near-peer objects keep
`update_rate_k = 1`, pass visibleCheck, and skip the SSA branch. Decl-only extern into
the xrRazom static lib (same exe — precedent: device.cpp → xrr_steam_tick). Returns −1
with no session → vanilla LOD byte-identical. Same worker-thread read pattern as
shedule_Scale (sched_peer_views per-frame cache).

**Related same-family sites (not yet touched):** EngineThreading.cpp bones pre-warm
pass (camera q_sphere, frustum-or-250 m) — near-peer NPCs now compute exact bones
on-demand instead (develop behavior); CharacterPhysicsSupport/IKLimbs frustum gates
(cosmetic). If perf near peers matters later, extend the pre-warm with peer spheres.

**Dirty-merge sweep note (doc-103):** this is the second silently-adopted modded-exes
behavior change with co-op impact (first: LSVM creationGuard deletion → a510199b6).
CalculateBones LOD should be added to doc-103's checklist of merge-audit candidates.

## 10. RESOLVED (2026-07-08, doc-108): root cause found and fixed — user-verified in-game

The §9.8 SkeletonRigid LOD theory above was correctly retracted (dead code), but the
**"related same-family sites (not yet touched)"** note right above this section named
the actual culprit a session early: `EngineThreading.cpp`'s bones pre-warm pass
(`XRay::Engine::CalculateBonesThread`, new-to-the-MT-merge). Full investigation in
`docs/plans/multithreading/107_upstream_mt_delta_ai_investigation_handoff.md` and
`108_upstream_mt_ai_race_candidate_report.md`.

**Root cause:** `CalculateBonesThread`'s `g_SpatialSpace->q_sphere` query is centered
purely on `Device.vCameraPosition_saved` (the HOST camera) with radius `fog_distance`,
plus a hard cull for off-screen objects beyond 250m — zero peer-awareness anywhere,
unlike the crow system. Any NPC near a far peer got **zero bone-matrix updates from
this pass, every frame, unconditionally** — frozen eye/aim bones, stale IK-driven root
motion — independent of think-rate, crow status, or ALife/scheduler threading (which is
why six separate threading/cadence candidates tested along the way — §9.3's
amortization cap, the ALife-switch race, the whole scheduler/bones-dispatch/lua-gc
architecture, `CEnemyManager::useful()` caching, the scheduler batch cap, and
distributed path-building — all came back negative in-game: none of them touch this
radius query). Compounding: `CCustomMonster::eye_pp_s0()`'s own explicit
`V->CalculateBones()` call was removed in the same MT diff, so AI vision/eye-bone reads
depend entirely on this camera-gated pass with no fallback.

**Fix (shipped, user-verified in-game):** `xrr_peer_positions()` (new bridge function,
host-only, reuses the existing `sched_peer_views()` cache) gives `CalculateBonesThread`
a list of active peer positions; it now runs an additional `q_sphere` per peer (radius
= `IK_CALC_DIST`, 100m — the same constant the §9.8 SkeletonRigid fix already used),
deduped, admitted unconditionally. No session → 0 peers → block skipped → vanilla
byte-identical. This is a *different* function from the §9.8 LOD (which stays dead,
still kept as future-proofing) — both fixes are complementary, not redundant.

Both symptoms resolved: the mirror-NPC walk-animation-vs-actual-translation mismatch
(§ this investigation's decisive discriminator, since it survived every cadence-based
test including standing inside the crow bubble) and the general decision-rate
dullness.
