# MT merge — items requiring attention for xrRazom co-op

Date: 2026-07-05. Companion to [`93_mt_merged_core_changes.md`](93_mt_merged_core_changes.md)
(the neutral change inventory). This doc ranks what those changes mean for the
co-op layer specifically. Ranked: **A = act before/at first co-op session on
this branch**, **B = audit soon**, **C = aware, no action expected**.

Baseline timing fact used throughout: `XrrNetManager::update` (RPC dispatch,
mirror/proxy apply, `m_ai_broadcast.on_host_tick`, crow-set rebuild) runs from
`CActor::UpdateCL` → main thread, inside `FrameMove` — *before* the GameThread
worker is dispatched each frame, and after the previous frame's
`secondary_tasks.wait()`. So xrRazom's own tick is temporally separated from
all worker-side AI mutation **as long as that ordering holds**.

---

## A1. DECISION (2026-07-05): the "mt_* OFF in session" rule is REJECTED — co-op runs the MT path

Doc 90's runtime rule (all `mt_*` cvars forced OFF while an xrRazom session is
active) is deliberately dropped. GAMMA ships and plays with the MT defaults
(`mt_scheduler=1`, `mt_calc_bones=1`, `g_mt_config` masks on, all exposed in
the Modded Exes options UI) — a clamp would make co-op the one configuration
nobody else runs, and every session would diverge from the performance and
timing profile the rest of the doc set is being validated against. xrRazom is
therefore tested and shipped **against the MT defaults**.

Consequence: doc 80 §4's warning applies at full force and is now the accepted
operating mode. With `mt_scheduler 1`, every deferred `shedule_Update` — host
NPCs, **`CProxyStalker` ticks** (normal-queue scheduled), peer-side **mirror
NPC ticks**, all their Lua binder/GOAP work, and the `mtALife` ALife tick (A2)
— runs in the render window on a worker. That converts the thread-affinity
audits below (A2, A3, B1–B4) from "nice to have behind a clamp" into the
actual safety mechanism, and makes the FrameMove-vs-GameThread ordering
invariant (header of this doc) something we must actively protect: xrRazom's
own tick must stay in `CActor::UpdateCL` / main-thread FrameMove, and no
xrRazom hook may be moved into worker-reachable code without an audit.

Per-cvar disabling (`mt_alife 0`, `mt_calc_bones 0`, …) remains available as a
**diagnostic fallback and last-resort mitigation** for a specific proven
hazard — not as a default posture.

## A2. `mtALife` now means "ALife tick on the worker, during render"

> Deep dive done: [`95_worker_side_hook_audit.md`](95_worker_side_hook_audit.md)
> resolves this section hook-by-hook. Headline: client-side `net_Spawn`/
> `net_Destroy` hooks are **main-thread** (net_Queue → ClientReceive), only the
> server-side switch edge runs on the worker; one hard finding (unlocked uid
> maps) + assertion plan.

`g_mt_config` defaults include `mtALife`; `CALifeUpdateManager::shedule_Update`
pushes `update` into `Device.seqParallel`, which post-merge executes on the
GameThread worker (93 §1, §4). The ALife tick performs switch online/offline →
server spawns/releases → **our lifecycle hooks (`xrr_on_object_net_spawn`,
artifact/heli registries) and any host→peer sends triggered by them fire on the
worker thread**, concurrent with seqRender and the LuaGC task.

Even pre-merge this ran on the old second thread, so it isn't strictly new —
but the surrounding concurrency (LuaGC task, bones thread, vision fan-outs) is.
**Important: `mt_scheduler 0` does NOT move this back to main** — `GameThread`
is dispatched unconditionally and seqParallel always drains there (93 §1). The
only main-thread path is `mt_alife 0` (then `CALifeUpdateManager::update` runs
inline in its schedule tick). Since we run the MT defaults (A1), the audit is
mandatory: every hook reachable from `CALifeUpdateManager::update` must be
checked for thread-affinity (Lua entry, GNS send calls, container/registry
mutation read by main-thread RPC handlers); `mt_alife 0` stays available as a
last-resort mitigation for a specific proven hazard. The same reasoning applies
to `mt_map`, `mt_level_sounds`, `mt_bullets`, `mt_update_weapon_sounds` —
their work sits on the worker regardless of `mt_scheduler`.

## A3. Deferred destroy queue shifts `net_Destroy` / `net_Relcase` by one frame

`CObjectList` now drains the normal `destroy_queue` at the **top of the next
frame** (via `seqParallelBeforRender`) when `mt_Scheduler` is on; only
`force_destroy_queue` is same-tick (93 §5). Affected xrRazom paths:

- `net_Destroy`-driven hooks: `CMissile::net_Destroy` (grenade send erase),
  `CArtefact::net_Destroy` (registry), `CHelicopter::net_Destroy` — all fire
  one frame later than the GE_DESTROY that caused them (still on main, at the
  top of the next frame).
- Host-side ID release → respawn: a host id can be "destroyed" in our RPC
  stream while the client object still exists locally for one more frame.
  Mirror-map (`xrr_mirror_map`) and player-dummy id↔netid bookkeeping assume
  destroy ordering — audit for a stale-id window (host reuses an id for a new
  spawn before the peer's local destroy drains).
- Our own deferred-destroy patterns (mirror release, GE_DESTROY under live
  objects) now stack on top of an engine-level deferral — watch for
  double-defer surprises in the join/leave and level-change paths.

Since co-op runs with `mt_scheduler 1` (A1), the one-frame deferral is the
normal operating mode — the stale-id-window audit above is required, not
optional. (`mt_scheduler 0` restores the vanilla same-tick path and is useful
to bisect whether a destroy-ordering bug is deferral-induced.)

## A4. NPC vision range is now the ALife online distance — audit against peer-bubble combat

`CCustomMonster::update_range_fov` (93 §3) computes the NPC's effective view
range as

```
new_range = start_range * min(far_plane_factor * current_far_plane, eye_range) / eye_range
                        * 1 / (1 + fog_density_factor * fog_density)
```

and `current_far_plane` changed from the weather `far_plane` to
**`ai().alife().online_distance()`** — a single global scalar
(`switch_distance * (1 − switch_factor)`, e.g. 135 m at Anomaly's default
150 m / 0.1). Consequences, in order of co-op impact:

- **Hard cap on NPC eyesight, set by a sim knob.** Whenever
  `online_distance < eye_range`, every NPC's view range is cut
  proportionally, everywhere, all the time. GAMMA exposes `switch_distance`
  to users — that slider now silently doubles as an **AI perception slider**.
  Long-range engagements (snipers, open-map overwatch) cap at the online
  distance regardless of weather.
- **NPCs around a distant peer — verified host-position-independent.** The
  value is a global constant, *not* measured from the host actor, so NPCs
  that our peer bubble keeps simulating near a remote peer get exactly the
  same vision range as NPCs next to the host — no host-distance falloff. But
  this must be re-verified if we ever touch switch distances per-session, and
  the interaction deserves an explicit in-session test: NPCs inside a peer
  bubble but outside the host's vanilla online radius are precisely the
  population xrRazom adds that upstream never tested this formula against —
  confirm they acquire/engage the *peer* at expected ranges (the peer avatar
  is a `CProxyStalker`, seen through this same formula).
- **Weather decoupling.** Fog *density* still shrinks vision (second term),
  but the far-plane term no longer grows in clear weather or shrinks with the
  fog distance — expect "NPCs see through fog they shouldn't" / "NPCs myopic
  on clear days" class reports, on both host and peer identically.
- Host/peer behaviour parity is safe (host-authoritative results streamed to
  peers) — the risk is gameplay-visible range changes, not desync.

## A5. Peer-bubble crow set & scheduler rework interactions

> Deep dive done: [`97_scheduler_cadence_rebaseline.md`](97_scheduler_cadence_rebaseline.md)
> — cadence model (interval formula unchanged; batch/budget mechanics and
> execution context changed), counter-validity table, and the Phase M0–M4
> re-baseline plan for the friend session. Also covers §B5.

Our perf-branch hooks survived the merge intact (`CCustomMonster::AlwaysTheCrow`
/ `shedule_Scale` peer-bubble, `CWeapon::shedule_Scale`,
`xrr_peer_wants_crow_id`, crow-set rebuild in `XrrNetManager::update`) — but
their execution context changed:

- Under `mt_scheduler 1`, `shedule_Scale` / `AlwaysTheCrow` are called from
  `ProcessStep` on the **worker**; they read the crow set rebuilt on main
  earlier the same frame. Safe only via the frame ordering (rebuild happens in
  FrameMove, before GameThread dispatch) — document as an ordering invariant;
  breaks if anything ever calls `ProcessStep` outside GameThread.
- The batch scheduler (256/batch + adaptive 3–66 ms budget) changes *how many*
  NPC ticks actually land per frame. Peer bubbles deliberately shorten
  schedule intervals for more NPCs; under load the adaptive budget will
  now push overflow ticks to later frames instead of overrunning the frame.
  Net effect on broadcast freshness (`xrr_ai_broadcast` bands assume the host
  "actually advances these targets per-frame") needs an A/B look during the
  next friend-session — watch `xrr_stat_sched_bubble_hit` + broadcast-band
  staleness counters against the 07-04 baselines.
- `MakeMeCrow` is now interlocked-CAS'd and crow-list dedup dropped — our
  forced crows go through the same path; no change needed, verified compatible.

## A6. Async level load already bit us once — treat the loader as MT-owned

> Deep dive done: [`96_join_levelload_vs_mt_loader.md`](96_join_levelload_vs_mt_loader.md)
> traces join / level change / rejoin against the single async loader, with
> distilled rules (seed-never-re-target, alife-load window constraints,
> scheduler_flush pairing) and the join smoke-test checklist.

Upstream folded level geometry loading into
`CALifeGraphRegistry::setup_current_level()` on a dedicated task group,
bReady-latched (93 §4). The peer-join flow broke exactly there (`fake_start`
stranding) and was fixed by seeding the actor's start vertex before the first
load (`51a1c6653`). Remaining exposure:

- Any future xrRazom flow that expects to call `Level().Load()` a second time
  (level change, rejoin, host migration experiments) will silently no-op
  against the bReady latch — route everything through the single
  setup_current_level path, as the fix did.
- Phase A join (bulk snapshots) can now overlap the worker-side geometry load;
  the first-update gate (`JOIN_PRE_COMPLETE`) ordering vs `level_load.wait()`
  should be watched in the next join smoke test on this branch.

## B1. Raw `CParticlesObject*` held across frames (monster-ability effects)

> **Audit done (doc 95 §6): real bug.** `xrr_cleanup_monster_ability_effects`
> has no callers, and `destroy_particles(false)` on level unload / game load
> frees the timed particles while `s_timed_particles` holds raw pointers —
> UAF if an ability effect fires within ~5 s of a transition. Fix: intrusive_ptr
> in `TimedParticle` + wire the cleanup into `reset_level_state`.

The merge adapted `xrr_rpc_monster_ability.cpp` to
`Particles::Details::Create(...).get()` — the object is kept alive by
`ps_active_deffer`/`ps_active` (intrusive refs), and dies when `m_NeedDestroy`
is set. Our `TimedParticle`/gravi-wave lists store the **raw pointer across
frames** and call `Particles::Details::Destroy` later. That is safe only while
nothing else flags the instance (`bAutoRemove=FALSE` for the timed ones — good;
the `TRUE` ones are fire-and-forget — good). Audit once: no path may set
`m_NeedDestroy` (level unload, `destroy_particles(all)`) while an entry is
still in `s_timed_particles` — if it can, the later Destroy touches a freed
object. Consider switching the stored member to `intrusive_ptr` for closure.

## B2. Nameplate/tag `CalculateBones` vs `CalculateBonesThread`

`xrr_nameplates.cpp` / `xrr_tag_render.cpp` call `K->CalculateBones()` from
render-side code (`CLevel::OnRender` path, main thread) while
`CalculateBonesThread` may be running `CalculateBones(TRUE)` on the same
kinematics on a worker (`mt_calc_bones` default ON). Bone data has no lock
(doc 80 §3.3). Worst case is a torn matrix for one frame on a nameplate anchor
— cosmetic — but it is a real data race. With the MT defaults accepted (A1),
either accept it knowingly (matching upstream's glitch profile) or snapshot the
anchor bone's matrix instead of recalculating; `mt_calc_bones 0` is the
diagnostic fallback if nameplate jitter reports appear.

## B3. Lua entry points during the render window

With MT on, scheduler ticks + seqFrameMT + LuaGC all enter Lua from the
GameThread worker, and correctness is temporal only (doc 80 §3.1). xrRazom's
Lua surface — RPC → Lua callbacks (`dispatch_pending`), MCM, patches — runs on
main in FrameMove, which is *currently* disjoint. Two cheap defenses, both
already recommended in doc 80 §4:

- Add a debug owner-thread assertion at `CScriptEngine::lua()` /
  `lua_pcall` entry so a violation is a crash-with-name instead of heap
  corruption.
- Never add engine→Lua callbacks that fire from render/worker context (our
  DLL→Lua→DLL ban already covers the loop case; this covers the thread case).

Upstream's modded-exes gamedata was checked (2026-07-05) for MT-side Lua
utilities: **nothing thread-related ships in script**. What it does ship, all
on main-thread callbacks: `aaaa_script_fixes_mp.script` calls
`level.scheduler_flush(true)` on `actor_on_first_update` and `(false)` on
`on_loading_screen_dismissed` (drains the full scheduler backlog behind the
load screen — note the co-op join path fires `actor_on_first_update` too, so
a joining peer scheduler-flushes during Phase A/B; trace in doc 96), plus a
`luagc_cleanup` double-`collectgarbage` on the load screen. The `mt_g` in
`_g_patches.script` is just a `_G` metatable, not threading. Re-run this check
when merging new upstream tags — a future tag adding script-side MT helpers
would land silently in root `gamedata/scripts/`.

## B4. Feel_Vision fan-out vs mirror/proxy destruction

`feel_vision_update` tasks are forked per-NPC into the frame task group with no
join before consumers; destroy-vs-in-flight-vision was patched upstream
case-by-case (doc 80 §3.4). Our mirror NPCs and proxies participate as both
queriers and targets. Mirror release and proxy despawn happen in main-thread
RPC handling (FrameMove — workers idle), so today the windows don't overlap;
the risk appears only if any xrRazom destroy path ever runs inside the render
window (e.g. from a deferred engine queue — see A3 interaction). Keep
release-paths strictly in the RPC/main phase.

## B5. Scheduler-cadence change is an implicit protocol-behaviour change

Independent of threading — even at `mt_scheduler 0` — the scheduler now runs
the new batched ProcessStep (93 §2). Tick-interval distribution for NPCs shifts
(batch cap + budget EMA vs old loop). Things tuned against old cadence:
broadcast band rates, mirror prune ticks (`xrr_mirror_apply` "between
shedule_Update prune ticks"), corpse-discovery amortization, perf-probe phase
baselines (MT Stage 0 numbers from 07-03 are pre-merge and **not comparable**).
Re-baseline perf counters on develop-gamma before drawing conclusions in the
07-05 friend session.

## C1. Behavioural AI diffs to expect in reports (host-authoritative, no desync)

Enemy-selection scoring rework, `g_ai_vision_speed_boost`, anomaly detection
for stalkers, movement-manager restriction-rebuild smoothing, `Feel_Touch`
`erase_fast` ordering. All host-side and streamed to peers as results — no
sync mechanism is affected, but "NPCs behave differently since the merge" is
expected, not a regression.

## C2. Checked and clean

- **STYPE renumbering** (93 §7): no xrRazom or script numeric use of spatial
  type bits; our code only calls `spatial_move()`.
- **`SpatialComponent` refactor**: all xrRazom call sites compile against the
  new accessors (merge already adapted engine files).
- **`smart_cast` → `fast_dynamic_cast`**: transparent to our code.
- **Immortal `shared_str`**: our per-tick wire strings are section/name
  constants — bounded set, no growth concern. Avoid minting unique
  `shared_str`s per tick in future code (they now leak by design).
- **`xrr_rpc_monster_ability.cpp`** particle-API adaptation compiles the new
  interface (lifetime question tracked separately as B1).
- **Root `gamedata/scripts` upstream additions** (modded-exes options UI,
  `xr_combat_ignore`, `sim_squad_scripted`, …): deployed identically to host
  and peer installs by `build.ps1`, and covered by the HELLO config
  fingerprint — a mismatched peer still hard-rejects cleanly.

## Suggested next actions (in order)

1. One-pass thread-affinity audits — now the primary safety mechanism (A1):
   mtALife hook reachability (A2), destroy-ordering / stale-id window (A3),
   particle lifetime (B1), Lua owner-thread assertion (B3).
2. Join smoke test on develop-gamma with the MT defaults ON: fresh peer join,
   level change, leave/rejoin (A6, A3 paths), plus the A4 peer-bubble vision
   check (NPCs far from host engaging a peer at expected ranges). Use
   `mt_scheduler 0` / per-cvar disables only as a bisection tool when
   something breaks.
3. Re-baseline perf counters (B5) before the friend-session A/B.
