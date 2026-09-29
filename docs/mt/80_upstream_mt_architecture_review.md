# Upstream MT branch — architecture review (code-level)

Date: 2026-07-03. Source: direct reads of `themrdemonized/all-in-one-vs2022-wpo-mt`
tip `29181062` via blobless clone (recipe in
[`40_stage3_render_side_mt.md`](40_stage3_render_side_mt.md)). Purpose: know
exactly how the MT branch works before porting anything — including where its
design is sound, where it is fragile, and what that means for Stage 3/4
decisions. This supersedes the README-level description in feasibility §2.1.

## 1. The frame, as it actually executes

Substrate: `xr_task_group = concurrency::task_group` (Microsoft PPL, not TBB),
one `Device.secondary_tasks` group, **one join point per frame**
(`secondary_tasks.wait()` after Present). Defaults: `mt_Scheduler=TRUE`,
`mt_SchedulerRT=FALSE`.

```
on_idle():
  seqParallelBeforRender                          main
  FrameMove()  → seqFrame                         main, serial:
      input, level OnFrame (Objects.Update/UpdateCL),
      GamePersistent::OnFrame → Sheduler.UpdateInit() + UpdateRT()
      (realtime objects — the actor — tick HERE, on main)
  UpdateParticles                                 main
  run(PreRenderThread)                            worker: rain items, particle cb
  matrices + camera snapshot (*_saved)            main
  run(PreRenderPostTransformsThread)              worker: seqParallelRender
  run(CalculateBonesThread)   [mt_calc_bones]     worker: see §3
  isRendering = true
  run(GameThread)                                 worker:
      g_hud->OnFrameMT; SoundEvent_Dispatch;
      Sheduler.UpdateDeferred() + UpdateFinalize()   ← ALL deferred NPC ticks,
                                                       including every Lua
                                                       binder/GOAP/callback call
      seqParallel; dispatch LuaGC task (loops ≤25 small GC steps
      while isRendering); seqFrameMT
  seqRender.Process(); End()/Present()            main, CONCURRENT with all above
  isRendering = false
  secondary_tasks.wait()                          join everything
```

**The key fact for Amdahl:** `UpdateDeferred` runs `ProcessStep()` — the whole
NPC batch — **serially on one worker**. The MT branch does *not* parallelize
AI/Lua at all; it *overlaps* the serial AI tick with the render/driver/GPU
window. The "30–50%" is render-hiding, not multicore AI. This confirms the
feasibility doc's ceiling analysis from the inside.

## 2. Safety mechanisms they actually built (the sound parts)

- **SRW locks on shared structures**: scheduler heap (`ItemsLock` — batch is
  collected under lock, executed outside it), `ISpatial_DB::db_lock`
  (reader/writer), `Feel_Vision` internal lists (`lock_query`/`lock_visible`).
- **`ISpatial` lifetime → `intrusive_ptr` with an atomic counter** and a
  compile-enforced protected-destructor policy (`intrusive_base_strict`).
  Workers hold `ISpatialShared` refs, so spatial objects can't be deleted
  under an in-flight query. Properly engineered.
- **Immortal interned strings** (`shared_str` refcount race removed by never
  deallocating — see Stage 2.1).
- **Camera state snapshot** (`mFullTransform_saved`, `vCameraPosition_saved`)
  for worker-thread consumption.
- **`destroy_queue` split** (normal + force) with deferred processing —
  destroys requested during the parallel window apply at a serial point.
- **Scheduler rework**: `ProcessStep` now batch-collects (default 256, cvar
  `SchedulerBatchSize`), has an adaptive time budget (`psShedulerTarget`
  feedback), and a k-vs-n heap-reinsertion heuristic.

## 3. The fragile parts (the honest review)

Ranked by how much they matter for a port:

1. **Lua VM safety is purely temporal, with no enforcement.** All script
   execution during the render window happens on the GameThread worker
   (scheduler ticks) or the LuaGC task; correctness requires that (a) nothing
   on the main thread enters Lua during `seqRender`, and (b) nothing in
   `seqFrameMT`/`UpdateFinalize` enters Lua concurrently with the GC task that
   GameThread has already dispatched. Neither invariant is asserted anywhere —
   no owner-thread check on `lua_State` entry. One scripted render callback or
   Lua-touching `seqFrameMT` handler away from heap corruption, and it would
   manifest as the branch's signature "rare crash on load/save/menu."
2. **No update/render double-buffer for object state — tearing is accepted.**
   Deferred NPC ticks mutate positions/animations/visuals while `seqRender`
   reads them. Only the camera is snapshotted. This is the structural cause of
   the branch's documented light/shadow flicker and animation glitches; the
   lifetime bugs were patched case-by-case (the changelog trail), but the
   tearing itself is a deliberate product tradeoff, not a bug they missed.
3. **`CalculateBonesThread` mutates from a worker**: calls
   `spatial_updatesector()` (sector/DB mutation) and `CalculateBones(TRUE)`
   (writes bone instances) concurrently with GameThread moving objects and
   render reading bones. `db_lock` covers DB structure, nothing covers bone
   data. Their repeated "lockup calculating bones in separate thread" fixes
   live here.
4. **`feel_vision_update` is fanned into the same task group from inside
   `shedule_Update`** with no join before consumers; destroy-vs-in-flight-
   vision was patched with ad-hoc waits (per changelog) rather than a
   protocol. Feel_Vision's internal lists are SRW-guarded, but the object
   graph it walks is not.
5. **Plain `bool` cross-thread flags.** `Device.isRendering`, `LuaGCDone` are
   non-atomic, written on main and polled in worker loops — formally UB data
   races (x86-benign in practice, but symptomatic of the rigor level; MSVC
   volatile semantics are being leaned on implicitly at best).
6. **`static` locals as scratch in thread functions** (ViewBase, snapshot
   vectors in `CalculateBonesThread`; `ItemsBatch` in `ProcessStep`) — safe
   only because each runs at most once per frame; brittle under any future
   re-entry.
7. Non-issue we feared: the **luabind edits are C++17 modernization**
   (`std::type_info` etc.), not threading changes.

**Overall craftsmanship verdict:** pragmatic overlap-concurrency by a capable
non-specialist. The lifetime layer (intrusive_ptr, SRW, immortal strings) is
genuinely good; the concurrency model is "fork everything into one task group,
join at frame end, fix what crashes." No memory-model rigor, no enforced
invariants, correctness-by-timing for the VM. It ships because X-Ray's frame
has a long GPU/driver tail to hide work behind, and because visual tearing is
tolerable in a shooter. It is NOT a foundation to extend toward parallel AI.

## 4. Consequences for our plan

- **Stage 1 gets a new candidate:** the upstream scheduler rework
  (batch-collect under lock, adaptive budget, reinsertion heuristic) is
  separable from threading — with `mt_Scheduler` off it still runs the
  improved serial path on main. Port it as a serial-side win.
- **Stage 3 scope refined:** every render-side piece hangs off the
  `EngineThreading` + `secondary_tasks` + camera-snapshot + `ISpatialShared`
  scaffold. The minimal coherent port unit is: `xr_task_group`/threading
  headers + intrusive_ptr ISpatial + `db_lock` + camera snapshots — then
  pieces on top. Resource loading remains the only piece separable from that
  scaffold. Budget accordingly.
- **`mt_Scheduler` ships ON upstream — we must ship it OFF.** For xrRazom the
  deferred-NPC-ticks-during-render overlap moves ALL host AI mutation into the
  render window, concurrent with anything that reads NPC state — including
  our own per-tick delta encoder if it ever runs off the main sequence. The
  feasibility §9 determinism argument applies at full force; this piece stays
  excluded (per Stage 3 OUT list) regardless of its solo-play value.
- **If we adopt any Lua-adjacent piece, add the guard upstream skipped:** a
  debug-build owner-thread assertion at `lua_pcall` entry
  (`CScriptEngine::lua()` accessor) so temporal VM safety becomes checkable
  instead of assumed. Cheap, and it protects us from the class of bug in §3.1.
- **Bones (piece 5) is riskier than the Stage-3 table implied** (§3.3): treat
  it as the last render-side piece, not a mid-list one, and pair it with a
  bone-data snapshot or accept upstream's glitch profile knowingly.

## Appendix — anchors on the MT branch (tip 29181062)

| What | Where |
|---|---|
| Thread bodies | `src/xrEngine/EngineThreading.cpp` (GameThread ~line 124) |
| Frame orchestration | `src/xrEngine/device.cpp` (~380–535: dispatches, isRendering, wait) |
| Scheduler split | `src/xrEngine/xrSheduler.cpp` (`ProcessStep` ~331, `Update*` family ~480–551); main-thread RT half in `src/xrGame/GamePersistent.cpp` ~720 |
| Task group | `src/xrCore/_thread_types.h` (`concurrency::task_group`) |
| ISpatial lifetime + lock | `src/xrCDB/ISpatial.h/.cpp` (`db_lock`, `ISpatialShared`), `src/xrCore/intrusive_ptr.h` |
| Vision fan-out | `src/xrGame/CustomMonster.cpp` (`feel_vision_update` via `secondary_tasks.run`), `src/xrEngine/Feel_Vision.*` (SRW) |
| Immortal shared_str | `src/xrCore/xrstring.h` (comment: "All str_value will persist…") |
| Cross-thread flags | `src/xrEngine/device.h` (`bool isRendering` — non-atomic) |
