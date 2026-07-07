# 108 — Upstream MT delta: AI-quality regression candidate report

**Date:** 2026-07-07/08 · **Status:** RESOLVED — root cause found and fix confirmed in-game (2026-07-08).

## §6. RESOLUTION (2026-07-08): root cause confirmed, fix verified in-game

Root cause: `XRay::Engine::CalculateBonesThread()` (`EngineThreading.cpp:51-119`, a
brand-new file/function introduced by the upstream MT merge) computes bone matrices
only for objects within `fog_distance` of `Device.vCameraPosition_saved` — the HOST's
own camera — with a hard cull for anything off-screen and beyond 250m. This has zero
peer-awareness: unlike the crow system (which xrRazom hooked via
`xrr_peer_wants_crow_id`), nothing ever taught this pass that a peer's presence should
count. Any NPC near a far peer gets **zero bone-matrix updates from this pass, every
frame, unconditionally** — frozen eye/aim bones, stale IK-driven root motion — entirely
independent of think-rate, crow status, ALife threading, or any of the other six
candidates tested and falsified in §4a/§4b/§4c and the crow-coverage/path-building
tests that followed. Compounding factor: `CCustomMonster::eye_pp_s0()` had its own
explicit `V->CalculateBones()` call removed in the same MT diff, so the AI's own
vision/eye-bone read now depends entirely on this camera-gated pass with no fallback.

This is a *different* mechanism from the retracted `OPTIMIZE_CALCULATE_BONES` LOD
(doc-100 §9.8, dead code — `#ifdef` never compiled in) and from the already-staged
`SkeletonRigid.cpp` peer exemption (patches a spot inside `CalculateBones()` that's
never reached for these objects in the first place, since `CalculateBonesThread` never
calls it for them). Both fixes are complementary, not redundant — this one addresses
whether `CalculateBones()` gets called at all; the other addresses its internal LOD
once called (currently inert since the LOD's `#define` is off).

**Fix implemented and shipped (uncommitted, awaiting explicit commit instruction):**
`xrr_peer_positions()` (new, `xrr_engine_bridge.h` + `xrr_mirror_registry.cpp`,
host-only, reuses the existing `sched_peer_views()` cache) gives `CalculateBonesThread`
a list of active peer positions. The function now runs an additional `q_sphere` query
centered on each peer (radius = `IK_CALC_DIST`, 100m — shared constant with the
`SkeletonRigid.cpp` fix), deduped against the host-camera set, admitted unconditionally
(no off-screen/host-camera-distance cull — meaningless for a peer-anchored object). No
active session → `xrr_peer_positions` returns 0 → block skipped entirely → byte-identical
to vanilla.

**User-verified in-game 2026-07-08: fixed.** Both the animation/movement mismatch and
the general liveliness/decision-rate symptom resolved.

---

*(Sections below are the investigation history that led here — kept for the record.)*

## 0. Task recap

doc-107 asked: what did upstream's own MT branch change — relative to upstream's own
non-MT branch, not relative to xrRazom — that could explain the still-open peer-far
NPC dullness regression (doc-100 §9.5-9.8)? doc-105/106 already certified xrRazom's
delta *on top of* upstream-MT is clean, so if the cause is code-level, it has to live
in upstream's MT refactor itself, inherited verbatim.

```
MODDED_NORMAL = 78d398f055211b4243d78e297d33edd597bd8bde
MODDED_MT     = 1c215b6e4e50121bdad4277818740a45a3017319
```
Diff of record: `git diff MODDED_NORMAL MODDED_MT -- src/` — 1006 files, +25747/−26232,
100% upstream authorship, predates xrRazom.

**Parallel lead status:** the crowdbg brain-input probe (vis/nyv/snd/hit/dgr/ene/act,
doc-100 §9.6) is staged in the working tree but has **not been run** yet — no capture
exists beyond the retracted bones-LOD theory (§9.8). This investigation proceeded via
static code archaeology per doc-107, independent of that pending runtime capture.

## 1. Method executed

1. Deterministic keyword extraction (main session): grepped the full diff's `+`-side
   for three families — camera/single-viewer, AI-decision/perception,
   thread-affinity/race — reducing 1006 files to ~90 unique candidate files.
2. Four parallel agents each took a cluster of candidates for deep per-file diff
   reading (main session kept the extraction, agents did judgment):
   - Vision/task-group threading (`vision_client.cpp`, `EngineThreading.cpp`, `device.cpp`)
   - Combat decision logic (`enemy_manager.cpp`, `ai_stalker_fire/misc.cpp`,
     `sight_action.cpp`, `sight_manager_target.cpp`, `agent_manager_properties.cpp`)
   - Spatial/occlusion camera-culling coupling (HOM, sectors, dsgraph, ISpatial)
   - Monster/memory managers (base_monster_feel, bloodsucker, item/sound memory, etc.)
3. Main session followed up the one lead that survived triage with direct evidence:
   traced `set_squad_objects` call sites, the `xrr_mt_alife`/`g_mt_config` mechanism, and
   diffed `device.cpp`/`EngineThreading.cpp` in full to establish what's actually new.

## 2. Ruled out (with reasons)

- **Vision task-group starvation** (`vision_client.cpp`'s `feel_vision_update` now
  dispatched via `Device.secondary_tasks.run(...)`): `concurrency::task_group::wait()`
  is a hard fork-join barrier, called unconditionally every frame
  (`device.cpp:535`) — no task, including nested ones queued from inside `GameThread`,
  can be silently dropped or deferred past the current frame. **However this surfaced a
  real, separate, camera-independent bug**: `vision_client::shedule_Update` fires the
  async raycast then immediately calls `visual().update(dt)` in the same call without
  waiting on that specific task (`vision_client.cpp:69-73,99-108`; identical pattern in
  `CCustomMonster::eye_pp_s2`, `CustomMonster.cpp:732-748`) — pre-MT this was a
  synchronous call, so `update()` always consumed the current tick's trace. Now it's
  thread-*safe* (both `Vision`'s internal buffers are `xrSRWLock`-guarded) but
  consistently reads the *previous* tick's result — a uniform ~1-tick lag on every AI
  entity's visibility input, not scaled by distance to anything. Doesn't explain
  camera-anchoring; worth an independent small fix later (wait on the specific task
  before consuming, not part of this bug).
- **Spatial/occlusion camera coupling** (HOM, sectors, dsgraph, ISpatial): confirmed no
  coupling. `q_frustum`/`q_ray` are read-only octree walks with unchanged semantics;
  the renderer's HOM occlusion result is a local bool used only to skip a draw call,
  never written back onto the `ISpatial` node. AI's `feel_vision_query` builds its own
  frustum from the NPC's own eye position and never references `RImplementation`/HOM/
  sectors. Zero references to spatial DB in HOM.cpp, r__sector*.cpp, r__dsgraph_*.cpp.
- **Monster/memory managers** (base_monster_feel, bloodsucker_state_manager,
  item/sound/touch memory, object_manager_inline.h): dominant pattern is a mechanical
  `ISpatial` → `ISpatialOwner`/`SpatialComponent` indirection refactor, confirmed
  non-lazy (component created unconditionally in every owner's constructor) — no
  camera/render dependency introduced. The two files with real logic changes
  (sound_memory_manager's friend-sound filtering, bloodsucker's drag-jump gating) are
  species-scoped or camera-agnostic global rules.
- **sight_action.cpp / sight_manager_target.cpp**: upstream added an explicit,
  admittedly ugly camera-dependent hack (`"demonized: my edit, very ugly but it
  works"`, sight_action.cpp:166ff) that special-cases aim-target resolution for
  `CActor` using `cam_FirstEye()`/`cam_Active()`. This is real proof MT introduced a
  render/camera dependency into the aim pipeline — but it's scoped strictly to
  `object == actor`; generic stalker-vs-stalker targeting is untouched. Doc-100 Test 1
  already proved the dullness reproduces in pure NPC-vs-NPC combat with no actor/proxy
  involved, so this specific hack can't be the mechanism. Kept as a corroborating data
  point, not a cause.

## 3. The surviving candidate: ALife-switch / squad-object-pointer race, newly enabled by GameThread-as-worker-task

### 3a. What's genuinely new (confirmed by diff, not inference)

`src/xrEngine/EngineThreading.cpp` is a **brand-new file** in this diff (189 lines
added, 0 removed) defining `XRay::Engine::GameThread()`, `PreRenderThread()`,
`PreRenderPostTransformsThread()`, `CalculateBonesThread()`. `device.cpp` gained (221
lines changed) the calls that dispatch them:

```
device.cpp:474  secondary_tasks.run(&XRay::Engine::PreRenderPostTransformsThread);
device.cpp:476  secondary_tasks.run(&XRay::Engine::CalculateBonesThread);   // if mt_calc_bones
device.cpp:484  secondary_tasks.run(&XRay::Engine::GameThread);
   ... main thread runs seqRender.Process(rp_Render) here — the actual frame render ...
device.cpp:535  secondary_tasks.wait();   // join point
```

Pre-MT, none of this existed — the scheduler and ALife update ran synchronously,
inline, on the main thread. **This diff is what makes the AI scheduler pass and the
ALife switch pass run concurrently with the main thread's render work for the whole
frame**, joined only at `wait()`.

`GameThread()` itself (`EngineThreading.cpp:124-189`) is internally serial: it runs the
full NPC scheduler pass first (`Engine.Sheduler.UpdateDeferred/UpdateFinalize`,
lines 141-156), **then** drains `Device.seqParallel` (lines 158-163) — and
`CALifeUpdateManager::update()` (ALife online/offline switching, which calls
`register_member`/`unregister_member` on squad membership changes) gets queued onto
that same `seqParallel` list whenever `xrr_mt_alife` is on (`alife_update_manager.cpp:127-136`
— confirmed this specific deferral mechanism, and the `xrr_mt_alife`/`g_mt_config` cvar
plumbing, **pre-date the MT merge**; only the `FastDelegate0`→`xr_make_delegate` type
changed. It was safe pre-MT purely because its container ran on the main thread with
nothing else running concurrently).

### 3b. What upstream itself had to patch as a result (confirmed new-to-MT)

Squad-shared perception pointers (`m_objects` in `visual_memory_manager.cpp`, bound via
`group_hierarchy_holder.cpp:83-99` on squad join and **nulled** via
`set_squad_objects(0)` at `group_hierarchy_holder.cpp:148-150` on squad leave/death)
gained defensive null-guards that don't exist pre-MT:

- `ai_stalker_misc.cpp:187-188` — `process_enemies()`: `if (!memory().visual().objectsPtr()) return;` — **silently skips the entire enemy-list evaluation for that NPC this tick**, no signal.
- `visual_memory_manager.cpp:~682,~710` — `visible_object()`/`update()`: hard `VERIFY(m_objects)` (pre-MT, i.e. "this should never be null") replaced with a soft `if (!m_objects) return;`.
- `agent_manager_properties.cpp:48` — `CAgentManagerPropertyEvaluatorEnemy::evaluate`: adds `(*I) && (*I)->object().memoryPtr() &&` before touching `.memory().enemy().selected()`.

Converting an assert-guaranteed invariant into a silently-tolerated null path is
upstream admitting it found a real ordering hazard under MT where a squad member's
enemy-processing can observe its squad's shared object-list pointer mid-(re)bind — and
chose to swallow it rather than lock it.

### 3c. Why this fits the symptom better than anything else checked

- It only manifests as **skipped decision-evaluation ticks**, not a rate change —
  which is why think-rate (doc-100 §9.2) measured perfectly fine while decisions
  (aim/direction changes) still looked sluggish. A skipped `process_enemies()` call is
  invisible to a think-rate counter.
- It is **squad-churn-triggered**, not a hardcoded distance term — consistent with
  every other mechanism found in this whole investigation (none had an explicit
  distance-to-camera check; effects always turned out to be indirect). Squad
  registration/unregistration churn (`register_member`/`unregister_member`) fires on
  ALife online/offline switching — and a peer far from the host keeps a **second ALife
  bubble** active (doc-100 §9.3: `npc_count` visibly jumps when the peer splits off),
  meaning far more online/offline switch traffic is happening in exactly that region
  than anywhere near the host. More switch traffic → more squad-pointer rebind
  windows → more chances for another squad member's `shedule_Update` (running inside
  the same single `GameThread` pass, or reading state written by a prior frame's pass
  that overlapped a concurrent secondary_tasks/main-thread reader) to hit a transient
  null and silently skip.
- It explains **instant recovery on host teleport** without any camera code: once host
  and peer are co-located there is only one active simulation region, ALife
  online/offline switch traffic in that area collapses, and the race's trigger rate
  drops with it — not because anything detects the camera, but because the *event
  that causes the race* (bubble-splitting switch traffic) stops happening.
- It explains **NPC-vs-NPC dullness with no proxy involved** (doc-100 §9.6 Test 1):
  the affected squads are simply whichever NPCs are alive in the far bubble; the race
  doesn't care who they're fighting.

### 3d. What this does NOT yet prove

This is a **static, code-certain candidate**, not a measured one. I have not traced the
literal concurrent reader/writer instruction pair (which specific other secondary_task
or main-thread frame slice observes the null mid-rebind) — only that (a) the container
that used to be single-threaded is now genuinely concurrent with the rest of the frame,
and (b) upstream retrofitted null-tolerance exactly where a squad-shared pointer is
read, which does not happen for decorative reasons. Treat as the leading hypothesis,
not a confirmed root cause.

## 4. Proposed confirming test

**CORRECTION: vanilla `mt_alife` is NOT actually available in a release build.** Its
registration (`console_commands.cpp:2708`) sits inside `#ifndef MASTER_GOLD`
(2699-2710), and `src/xrCore/xrCore.h:5-7` unconditionally `#define MASTER_GOLD`
whenever `DEBUG` isn't defined — i.e. every release config, including the default
DX11-AVX build. This is vanilla/upstream behavior, not an xrRazom gate. User confirmed
the cvar doesn't exist in-game.

**Added instead (uncommitted, needs build):** `xrr_mt_alife`, mirroring the existing
`xrr_perf_probe`/`xrr_bcast_period` diagnostic cvars (which register outside the
`MASTER_GOLD` guard) — `console_commands.cpp`, right after `xrr_bcast_period`:
`CMD3(CCC_Mask, "xrr_mt_alife", &g_mt_config, mtALife)`. Same underlying flag as
vanilla `mt_alife`, just reachable in a release build.

Test protocol (needs the next build; no proto/wire change, engine-only cvar):

Repeat doc-100 §9.5/9.6's protocol with one addition:
1. Host seeds two mutually hostile squads at the peer's position, TPs 1 km out.
2. Peer watches the fight for ~30-60 s with **`xrr_mt_alife 1`** (default) — expect the
   already-confirmed dull fight.
3. Host TPs back in near the peer, types **`xrr_mt_alife 0`** in console, TPs back out
   1 km again, host seeds a *fresh* pair of squads (so the test squads join under the
   new setting), peer watches again for ~30-60 s with `xrr_mt_alife 0`.
4. Compare: if the fight is visibly livelier with `xrr_mt_alife 0` (more direction changes,
   snappier tracking) than the same scenario with `xrr_mt_alife 1`, that confirms this
   mechanism — ALife switch-thread churn, not perception/scheduling/wire, is the
   starved layer.

Caveat: `xrr_mt_alife 0` forces `CALifeUpdateManager::update()` to run synchronously inline
(`alife_update_manager.cpp:127`) instead of via `seqParallel`/`GameThread`, so it will
also change *when in the frame* ALife switching happens — if switching itself is heavy,
this could change frame pacing slightly. That's an acceptable confound for a first A/B;
if the result is positive, a cheaper instrument (log a counter of "process_enemies
skipped due to null objectsPtr" per squad, gated `xrr_mt_alife`) would nail it without any
behavior change.

## 4a. RESULT (2026-07-08): FALSIFIED

User ran the `xrr_mt_alife 0` A/B. **Dullness persisted with ALife switching forced
synchronous** — the squad-object-pointer race (§3) is not the (sole) mechanism.
Downgrading §3 to "a real, upstream-acknowledged race that exists, but isn't what's
producing this symptom." Not reverting the `xrr_mt_alife` cvar — it's cheap, harmless,
and may be useful for a future bisection.

**Next candidates (doc-100 §9.8 / doc-105's original fallback list, still never
tested) — all confirmed available in a release build right now, no build needed**
(checked `console_commands.cpp:3263-3268,2749` — none of these are behind
`MASTER_GOLD`):
- `mt_scheduler 0` — forces the ENTIRE scheduler (`Engine.Sheduler.Update()`) onto
  the main thread synchronously (`GamePersistent.cpp:732-736`), removing it from
  `GameThread`/`secondary_tasks` entirely. Default ON (`EngineThreading.cpp:13`).
  Broadest test: if the dullness disappears, the cause is somewhere in the
  scheduler-on-a-worker-thread architecture generally (not specifically the ALife
  path); if it persists, the scheduler's threading model is exonerated entirely and
  the cause is elsewhere (rendering-side MT, physics, or something not yet swept).
- `mt_schedulerRT 1` — switches the worker-side scheduler call from
  deferred/finalize to the RT variant (`EngineThreading.cpp:146-153` vs
  `GamePersistent.cpp:739-744` — note RT's init+RT step normally runs on the MAIN
  thread when `mt_scheduler` is on and `mt_schedulerRT` is off; flipping this changes
  which thread does what). Default OFF.
- `mt_calc_bones 0` — forces `CalculateBonesThread()` inline on the main thread
  instead of via `secondary_tasks` (`device.cpp:475-478`). Default ON. Same
  camera-anchored LOD family as the retracted bones-LOD theory (§9.8 in doc-100) but
  tests the THREADING side of it, not the dead `OPTIMIZE_CALCULATE_BONES` define.
- `lua_parallel_gc 0` — stops the background Lua GC stepping dispatched via
  `secondary_tasks` during render (`EngineThreading.cpp:182-183`). Default ON.

Recommend running these one at a time (same doc-100 §9.6 Test-1 protocol: seed
NPC-vs-NPC squads at the peer, TP host 1km out, watch, compare against baseline) rather
than guessing further from static code reading — four rounds of static analysis
(doc-105/106/107/108) have each produced a plausible, code-certain mechanism that then
didn't hold up in-game. Runtime bisection is now the more efficient path than more
diff-archaeology.

## 4b. RESULT (2026-07-08): mt_scheduler/mt_schedulerRT/mt_calc_bones/lua_parallel_gc all-disabled — ALSO no improvement

User disabled every scheduler/bones/Lua-GC threading toggle on host simultaneously
(`mt_scheduler 0`, `mt_calc_bones 0`, `lua_parallel_gc 0`, `mt_schedulerRT 1` — the
last is a no-op once `mt_scheduler 0` since `GamePersistent.cpp:732` takes the
synchronous branch regardless of `mt_schedulerRT`). **Dullness persisted.** This
exonerates the entire scheduler/bones/Lua-GC secondary_tasks architecture wholesale —
not just the ALife path. Two rounds of runtime bisection (§4a, §4b) have now each
independently ruled out a plausible, code-certain, "GameThread-as-worker-task"
mechanism. The cause is either in a part of the MT diff not gated by any of these
cvars, or isn't a threading/concurrency issue at all.

## 4c. FRESH CANDIDATE (2026-07-08): `CEnemyManager::useful()` Lua-result caching — missed by the original triage

Re-examining `enemy_manager.cpp` (one of the four agent-triaged files, originally
dismissed as "PROF_EVENT instrumentation + pure field/erase refactor, no logic
change") turned up a real hunk the agent skipped. Commit `73c101254` ("CEnemyManager::
useful: add short live caching of Lua call results, default 250ms... jitter cache time
based on entity_alive->ID") is present in the `MODDED_NORMAL..MODDED_MT` diff (line
68586 of the captured diff — confirmed an ancestor of `MODDED_MT`, NOT an ancestor of
`MODDED_NORMAL`, i.e. genuinely MT-branch-only, not backported to the non-MT line) —
this is exactly the doc-107 scope, just missed on the first pass.

**Mechanism:** `CAI_Stalker::useful()` (`ai_stalker_misc.cpp:82-88`) — the function
that decides whether a candidate entity counts as a valid enemy at all — calls
`memory().enemy().useful(object)`, i.e. `CEnemyManager::useful()`
(`enemy_manager.cpp:59-100`). Pre-MT this called straight into the (expensive, GAMMA
Lua-heavy) `m_useful_callback` every time. Post-MT it's cached **per observing-NPC,
per-candidate-entity-ID, for `enemy_manager_useful_cache_time` ms (default 200 at the
MT tip) ± an ID-based jitter of up to ±97 ms** — so any given NPC only re-evaluates
whether another entity is worth engaging once every ~100-300 ms, not every think tick.
This directly gates enemy-list membership for stalkers (`process_enemies`, the same
function §3's squad-pointer race also touches) and monsters
(`monster_enemy_memory.cpp:117,150,229`).

This is a **uniform per-NPC throttle**, not explicitly camera-anchored — same caveat
as the vision-lag finding in §2. Flagging it anyway because: (a) it's a genuinely new,
previously-unexamined, MT-only behavioral change (not a refactor) that directly gates
target-selection responsiveness — a strong fit for "sluggish tracking, fewer direction
changes" independent of camera-anchoring; (b) it's cheap to rule in/out.

**Test (no build needed):** `g_enemy_manager_useful_cache_time -1` on host — the code
explicitly supports this ("Disable caching if time is negative for testing",
`enemy_manager.cpp:84-85`) and the cvar is registered unconditionally
(`console_commands.cpp:2894`, outside any `MASTER_GOLD` guard — confirmed). Same
doc-100 Test-1 protocol.

## 5. If confirmed — fix direction (NOT implemented, needs your decision)

Two shapes, in increasing order of intrusiveness:
1. **Guard the squad-pointer rebind with a lock** matching the shape of the
   already-shipped LSVM guard (`a510199b6`) — wrap `set_squad_objects`'s write and
   `process_enemies`/`evaluate`'s read of the same pointer in a shared critical
   section/SRWLock, upstream-parity in spirit (they added thread-safety locks
   elsewhere in this same diff — Feel_Vision.cpp's `xrSRWLock` is the precedent).
2. **Don't fix upstream's file; guard from xrRazom's side** if locking upstream's
   squad code turns out to be invasive — e.g. detect and re-evaluate skipped
   enemies next tick instead of silently dropping them (a retry/dirty-flag pattern),
   though this cuts against the "align with vanilla, don't reinvent it" principle in
   CLAUDE.md and should only be considered if a genuine upstream lock is impractical.

Do not implement either until the xrr_mt_alife A/B in §4 confirms the mechanism.
