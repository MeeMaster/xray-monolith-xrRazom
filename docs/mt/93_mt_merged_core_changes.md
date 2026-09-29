# MT merge — what actually changed in core engine mechanics (post-merge inventory)

Date: 2026-07-05. Measured against the merged tree on `develop-gamma`, not
upstream reads. Companion to [`80_upstream_mt_architecture_review.md`](80_upstream_mt_architecture_review.md)
(pre-merge architecture review — still accurate; this doc grounds it in the
diff we actually took) and [`92_merge_conflict_map.md`](92_merge_conflict_map.md).
Co-op-facing consequences live in [`94_mt_coop_attention_items.md`](94_mt_coop_attention_items.md).

Inputs:

| merge | commit | scope |
|---|---|---|
| M1 — `wpo` catch-up | `fe8c12ed5` | 234 files, +13 450 / −1 484 (mostly gameplay/modding features + script exports) |
| M2 — `wpo-mt` @ `29181062` | `86d2113c7` | 1 011 files, +25 987 / −26 244 (the MT rework + big mechanical refactors) |
| first post-merge fix | `51a1c6653` | peer-join fake_start regression (see 94 §6) |

Diff base for all "before/after" statements below: `fe8c12ed5^1` (pre-M1
`develop`) → `86d2113c7`.

---

## 1. Frame pipeline — the overlap model (`device.cpp`, `EngineThreading.cpp`)

The old X-Ray "second thread" (`mt_csEnter`/`mt_csLeave` handshake) is gone.
Replacement: one PPL task group (`Device.secondary_tasks`,
`xr_task_group = concurrency::task_group` in `xrCore/_thread_types.h`), forked
per frame, **single join** (`secondary_tasks.wait()`) after Present.

Per-frame order as merged (`device.cpp` ~380–535):

```
seqParallelBeforRender            main   ← deferred destroy queue drains here (§5)
FrameMove (input, Objects.Update/UpdateCL, GamePersistent::OnFrame
           → Sheduler UpdateInit+UpdateRT on main)        main, serial
UpdateParticles                   main
run(PreRenderThread)              worker: rain items, particle callback
matrices + camera snapshot        main   (vCameraPosition_saved, mFullTransform_saved)
run(PreRenderPostTransformsThread) worker: seqParallelRender
run(CalculateBonesThread)         worker  [mt_calc_bones, default ON]
isRendering = true
run(GameThread)                   worker: hud OnFrameMT; SoundEvent_Dispatch;
                                  Sheduler UpdateDeferred+UpdateFinalize (ALL
                                  deferred NPC ticks incl. Lua); seqParallel;
                                  dispatch LuaGC task; seqFrameMT
seqRender.Process / Present       main — CONCURRENT with all workers
isRendering = false; secondary_tasks.wait()               join
```

Key consequences:

- **`Device.seqParallel` moved threads.** Anything pushed there (mtALife,
  mtMap, mtLevelSounds, mtBullets, weapon-sound positions, monster sound
  players) now executes on the GameThread **worker during the render window**,
  serially after the deferred scheduler ticks. Note: `GameThread` is dispatched
  **unconditionally** — only the scheduler half is gated by `mt_scheduler`, so
  seqParallel/seqFrameMT consumers run on the worker even with
  `mt_scheduler 0`. The only way to get a seqParallel consumer back on main is
  to turn off its own `g_mt_config`/cvar gate so it runs inline.
- **`seqFrameMT`** likewise runs on the worker.
- New `Device.seqParallelBeforRender` runs on **main at the top of the next
  frame** — used for the deferred object destroy queue.
- `Device.isRendering`, `LuaGCDone` are plain (non-atomic) bools — doc 80 §3.5's
  verdict stands in the merged tree.
- `CalculateBonesThread` (`EngineThreading.cpp`): frustum + 250 m sphere query
  over renderable spatials from the *saved* camera, sorts by distance, calls
  `spatial_updatesector()` and `CalculateBones(TRUE)` on the worker.
  `CCustomMonster::Exec_Visibility` correspondingly no longer calls
  `V->CalculateBones()` itself (commented out).

## 2. Scheduler rework (`xrSheduler.cpp/h`, `GamePersistent.cpp`)

`CSheduler::Update()` split into `UpdateInit` / `UpdateRT` / `UpdateDeferred` /
`UpdateFinalize`. Placement is cvar-driven (`GamePersistent::OnFrame` ~732,
`EngineThreading.cpp` GameThread):

| mt_scheduler | mt_schedulerRT | RT queue (actor) | normal queue (NPCs) |
|---|---|---|---|
| 0 | — | main | main (old serial path, new batch code) |
| 1 (default) | 0 (default) | main | **worker, during render** |
| 1 | 1 | **worker** | **worker** |

`ProcessStep` itself is rewritten regardless of threading:

- Items heap is guarded by `xrSRWLock ItemsLock`; a batch (default 256, cvar
  `scheduler_batch_size`, 32–65536) is collected **under lock**, executed
  outside it, then reinserted under lock with a k-vs-n heuristic (push_heap
  per item vs bulk `make_heap`).
- Adaptive time budget: `psShedulerTarget` walks down by `psShedulerReaction`
  every step, jumps up ×3 when the batch overruns `cycles_limit` (checked every
  8th item); `psShedulerCurrent` is an EMA of the target, clamped 3–66 ms.
- `Level().schedulerFlush` (Lua: `level.scheduler_flush(bool)`) raises the
  batch cap to 65536 — a script-visible "drain everything" switch.
- `m_bTerminating` aborts mid-batch on shutdown; `Item.dwPadding` gone;
  `ItemsProcessed` is now a function-static scratch vector.

Practical effect even with `mt_scheduler 0`: NPC `shedule_Update` cadence is
now governed by batch size + adaptive budget rather than the old
one-pass-until-out-of-time loop.

## 3. AI perception & behaviour

- **`CCustomMonster::Exec_Visibility`** (`CustomMonster.cpp` ~660):
  - Eye/vision far plane changed from environment `far_plane` to
    **`ai().alife().online_distance()`** when ALife exists (upstream `#pragma todo`
    marks it deliberate: cheaper and "more logical"). NPC vision range is now
    coupled to the ALife switch distance.
  - **`feel_vision_update` is forked into `Device.secondary_tasks`** from
    inside the (already worker-side) schedule tick — vision raycasts overlap
    with everything else; no join before consumers.
  - The old `mtAiVision` seqParallel path was deleted (it was already
    dead-gated with `false &&`); `Exec_Visibility` body runs inline.
- **`Feel_Vision`** (`xrEngine/Feel_Vision.*`): internal lists SRW-guarded
  (`lock_query`, `lock_visible`); holds `ISpatialShared` (intrusive) refs; adds
  `pure_relcase_visual`; defensive clear when `feel_visible` exceeds 0xffff;
  new `g_ai_enhanced_vision` cvar (default 0).
- **`visual_memory_manager.cpp`**: new `g_ai_vision_speed_boost` multiplier
  (default 1.0) applied to visibility accrual; duplicate-insert guard in
  `add_not_yet_visible_object`; null-`m_objects` guards.
- **`enemy_manager.cpp`** (behavioural, from M1/wpo): enemy-selection scoring
  reworked — the last-hit-attacker bonus changed from actor-keyed (−1500 if
  player, −500 otherwise) to distance-keyed (−5 inside 30 m, −100 beyond), the
  `m_pfVictoryProbability` term is dropped, and the `ENEMY_INERTIA_*`
  constants became mutable globals. Host NPCs pick targets differently than
  pre-merge.
- **`CCustomMonster::shedule_Update`** now calls
  `CScriptEntity::process_sound_callbacks()` up front; stalker
  `update_object_handler` runs inline (its `mtObjectHandler` seqParallel path
  deleted) — fine, since the whole tick already sits on the worker.
- Stalkers got anomaly-detection state (`m_anomaly_detect_*`, M1) and the
  `g_ai_unlimited_ammo` cvar (default 1 = vanilla infinite NPC ammo).
- `Feel_Touch` switched to `erase_fast` (swap-with-back) — enter/leave callback
  *ordering* for zones is no longer stable.

## 4. ALife & level loading

- **`mtALife` still routes `CALifeUpdateManager::update` through
  `Device.seqParallel`** (on by default in `g_mt_config`) — but seqParallel now
  means *GameThread worker during render* (§1). The whole ALife tick — switch
  online/offline, spawns, releases — runs there under MT.
- **Async level geometry load**: `CALifeGraphRegistry::setup_current_level()`
  spawns `Level().Load(levelid)` on a dedicated `xr_task_group level_load`;
  `alife_update_manager` `level_load.wait()`s before proceeding. This made
  `setup_current_level` the *sole* level loader (bReady-latched) — the change
  that broke peer join (fixed in `51a1c6653`, see 94 §6).
- **`alife_switch_manager.cpp`**: offline-switch child filtering changed from
  "drop non-savable inventory children" to "drop anything with
  `m_bALifeControl == false`" (client-only children, e.g. an online NPC's
  bolt), applied to *all* objects, not just trader-abstracts.
- `alife_online_offline_group` update wrapped in try/catch with null-commander
  guards (M1, defensive only).

## 5. Object list, crow set, destroy queue (`xr_object_list.cpp`, `xr_object.cpp`)

- **Crow bookkeeping reworked**: `MakeMeCrow` dedupes via
  `_InterlockedCompareExchange` on `dwFrame_AsCrow` (thread-safe — crows can
  now be marked from workers); the per-frame sort/unique of the crow vector is
  gone; workload copy is taken once, then every entry gets
  `IAmNotACrowAnyMore()` + `dwFrame_AsCrow = -1` before `SingleUpdate`.
  Semantics (crow = full-framerate `UpdateCL`, non-crow = schedule-rate) are
  unchanged; only the mechanism.
- **Destroy queue split + deferred**: `destroy_queue` and `force_destroy_queue`.
  Force drains immediately in `Objects.Update`; the normal queue, under
  `mt_Scheduler`, is pushed as a delegate into `seqParallelBeforRender` — i.e.
  **client-object `net_Destroy` + `net_Relcase` now happen at the top of the
  NEXT frame** (main thread) instead of the same tick. With `mt_scheduler 0`
  it drains synchronously as before.

## 6. Lua / scripting

- **Parallel Lua GC**: `CLevel::Load` binds `Device.LuaGC`; GameThread
  dispatches a task that loops small `lua_gc` steps (`lua_parallel_gcstep`,
  default 75) while `isRendering`, up to `lua_parallel_gc_call_amount` (25).
  Gated by `lua_parallel_gc` (`psLua_ParallelGC`); when on, the serial
  `CLevel::script_gc` step is skipped. (The cvars predate the merge in our
  tree; the GameThread dispatch point is new.)
- **All script execution during the render window lives on the GameThread
  worker** (scheduler ticks → binders/GOAP/callbacks, seqFrameMT). VM safety is
  temporal only — no owner-thread assertion exists (doc 80 §3.1 unchanged).
- **`smart_cast` is now `#define smart_cast fast_dynamic_cast`** — the
  template-registry implementation (`smart_cast_impl*.h`) is deleted; hot
  classes grew `cast_*()` virtuals on `CObject`/`CGameObject`.
- luabind: C++17 modernization + allocator changes (not threading).
- `script_engine`/`script_storage`: modernized, `xr_delegate` replaces
  `fastdelegate` engine-wide.

## 7. Lifetime substrate

- **`ISpatial` → `intrusive_base_strict`** (atomic refcount, protected dtor
  enforcement); workers hold `ISpatialShared` (`intrusive_ptr<ISpatial>`).
  `ISpatial_DB` queries fill `xr_vector<ISpatialShared>` under an SRW
  `db_lock`. The `spatial` member moved into a `SpatialData` struct accessed
  via `SpatialComponent` (the `ISpatial* self = smart_cast<...>` dance is gone).
- **STYPE bits renumbered**: `STYPE_RENDERABLESHADOW`(9), `STYPE_PARTICLE`(10)
  are new, `STYPE_FEELVISIONIGNORE` moved 9→11, `STYPE_GLOW`(12) new,
  `STYPEFLAG_INVALIDSECTOR` removed. (Audited: no xrRazom or script-side
  numeric use.)
- **Interned strings are immortal**: `shared_str` values are never freed
  (refcount-race removal). Unbounded growth for churning unique strings.
- **Particles**: `CParticlesObject` is created via
  `Particles::Details::Create(...) → intrusive_ptr<CParticlesObject>`, kept
  alive by `g_pGamePersistent->ps_active_deffer`/`ps_active` until
  `m_NeedDestroy`; it is **no longer an `ISheduled`** (`Update(u32)` instead of
  `shedule_Update`); per-frame updates go through `CParticlesAsync`
  (`xrParticles/ParticlesAsyncManager.*`) + `Device.ParticleWorkerCallback` on
  the PreRender worker. `mt_particles` (psDeviceFlags) gates the async path.

## 8. Physics, weapons, sound, UI, net

- **Physics**: `physics_step_time_callback` removed from `IPHWorld`;
  `mt_physics` / `mt_sound` / `mt_network` device-flag cvars registered.
  `PHCommander` update moved under `mt_level_call` (`mt_ph_commander`) into
  `CLevel::script_gc`'s section. ODE/step mostly mechanical.
- **Weapons**: `mt_update_weapon_sounds` (default ON) pushes
  `UpdateSoundsPositions` to seqParallel (worker), after forcing
  `get_LastFP()` on the caller thread. Misc wpo weapon features (cycle-down
  burst, etc.).
- **Sound**: `SoundEvent_Dispatch` runs on the GameThread worker (§1).
- **HUD/UI**: `CHUDManager::OnFrameMT` (worker) runs `GameTaskManager
  ().UpdateTasks()` under `mt_task_manager` (default OFF) and
  `pUIGame->OnFrame()` under `mt_ui` (default OFF, guarded by a critical
  section). `renderable_Render` gained an `IDSGraphManager*` parameter
  engine-wide.
- **Render**: dsgraph rebuilt as `r__dsgraph_manager` (context object);
  R2/R3/R4 sun/lights/sector-detect files consolidated into shared
  `Layers/xrRender` implementations; `HOM`, occlusion, wallmarks
  (`r_wallmarks_static/dynamic/ssa_k`), `Light_DB` etc. reworked. Render-only —
  not inventoried further here.
- **xrNetServer / MP files**: mechanical modernization (delegates, types);
  dormant paths for us.

## 9. New/changed console variables (engine-mechanics set)

| cvar | default | gates |
|---|---|---|
| `mt_scheduler` | 1 | deferred NPC scheduler on GameThread worker |
| `mt_schedulerRT` | 0 | RT queue (actor) also on worker |
| `scheduler_batch_size` | 256 | ProcessStep batch cap |
| `mt_calc_bones` | 1 | CalculateBonesThread worker |
| `mt_update_weapon_sounds` | 1 | weapon sound positions via seqParallel |
| `mt_level_call` | 0 | ph_commander + level script processor placement |
| `mt_task_manager` | 0 | GameTask updates on worker |
| `mt_ui` | 0 | pUIGame->OnFrame on worker |
| `mt_particles` | psDeviceFlags | async particle updates |
| `mt_sound`, `mt_physics`, `mt_network` | psDeviceFlags | subsystem flags |
| `lua_parallel_gc` (+`_gcstep`, `_call_amount`, `_debug`) | on/75/25 | render-window Lua GC |
| `g_ai_enhanced_vision` | 0 | Feel_Vision extras |
| `g_ai_vision_speed_boost` | 1.0 | visibility accrual multiplier |
| `g_ai_unlimited_ammo` | 1 | NPC infinite ammo |
| `dump_cvar`, `vid_monitor`, wallmark cvars, … | — | M1 modding/QoL |

`g_mt_config` defaults unchanged (`mtLevelPath | mtDetailPath | mtObjectHandler
| mtSoundPlayer | mtAiVision | mtBullets | mtLUA_GC | mtLevelSounds | mtALife |
mtMap`) — but every seqParallel consumer of it changed threads (§1).

Upstream also ships script-side option panels for all of this
(`gamedata/scripts/options_modded_exes_optimizations.script` — mt_scheduler,
scheduler_batch_size, mt_calc_bones, etc. appear in the Modded Exes MCM UI, so
**GAMMA users can toggle them at runtime**).
