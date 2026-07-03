# Engine multithreading / multicore — feasibility study

Date: 2026-06-28
Scope: study only. No code changes. Assesses whether the X-Ray (xray-monolith /
Anomaly) engine, as it exists in **this** working tree, can be made to use
multiple cores well enough to stop "choking" on NPC-heavy locations — and what
it would cost, what the ceiling is, and the caveats that are specific to the
xrRazom co-op layer.

Evidence base: direct source reads of `src/xrEngine`, `src/xrGame`, `src/xrCDB`,
`src/xrCore`, `src/xrCPU_Pipe`; the upstream `README-modded-exes.md` changelog;
and external prior-art research (OpenXRay, IX-Ray, xray-monolith MT branch,
Naughty Dog GDC 2015, sol2/Lua threading docs). Unverified claims are flagged.

---

## 0. TL;DR / verdict

**Feasible, but with a hard ceiling that the part you actually care about sits
above.** The render/asset/skinning/grass/occlusion half of the engine
parallelizes well and *already has a working reference implementation* in the
sibling **xray-monolith MT branch** (this tree is the non-MT branch). That work
buys a documented **30–50 %** frame-time win and is the realistic, low-risk
target.

The thing that makes Anomaly choke on NPC-heavy maps is **not** rendering — it
is the **per-NPC Lua AI brain** running through a **single, non-thread-safe
LuaJIT state** on the main thread, plus a handful of **globally-shared, mutable,
explicitly-non-reentrant AI working buffers** (one A* node store, one collision
collider, one in-flight scheduler slot). None of those parallelize without a
near-rewrite of the simulation model, and **every serious X-Ray fork has
independently stopped at exactly that boundary.** Amdahl's law then caps the
realistic win on a crowded firefight at whatever fraction *isn't* serial Lua —
which is small.

For **xrRazom specifically** there is an extra, decisive caveat: multithreading
introduces non-determinism and data races into a host that is the authority for
peer state. That is a desync/crash risk surface on top of the engine risk, and
it argues for adopting only the **render-side** MT work and leaving the
simulation/AI path serial. Details in §9.

Recommendation: **§10.**

---

## 1. What this tree actually is (the baseline)

This matters because it changes the question from "can we build MT from scratch"
to "how much of an existing MT effort should we adopt."

- This working tree (`develop` off `all-in-one-vs2022-wpo`) is the **standard,
  non-MT** STALKER-Anomaly-modded-exes base. Confirmed:
  - [`mt_config.h`](../src/xrGame/mt_config.h) is the **original GSC** flag set
    (`mtLevelPath`, `mtDetailPath`, `mtObjectHandler`, `mtSoundPlayer`,
    `mtAiVision`, `mtBullets`, `mtLUA_GC`, `mtLevelSounds`, `mtALife`, `mtMap`).
  - [`xrSheduler.cpp`](../src/xrEngine/xrSheduler.cpp) is the **original
    single-threaded** scheduler — `ItemsRT` (realtime) + a binary-heap `Items`
    queue, both walked on the main thread. There is **no** `mt_scheduler`
    split, no task group, no batch size.
  - The `mt_scheduler` / `scheduler_batch_size` / `mt_calc_bones` /
    `mt_task_manager` cvars exist **only** in the README and in the Lua options
    script via `get_item_if_exists` (which hides them when the exe lacks them).
    They are **not registered** anywhere in C++.
- The engine's actual concurrency today, in this tree:
  - **One main thread** — `CRenderDevice::on_idle` runs `FrameMove`
    (`seqFrame` → gameplay/scheduler/ALife driver) then `seqRender` inline.
    [`device.cpp:369`](../src/xrEngine/device.cpp), render at
    [`device.cpp:506`](../src/xrEngine/device.cpp).
  - **One "secondary thread"** (`mt_Thread`, [`device.cpp:173`](../src/xrEngine/device.cpp)),
    gated by a two-critical-section ping-pong (`mt_csEnter`/`mt_csLeave`). It
    runs `seqParallel` (one-shot jobs) + `seqFrameMT` (persistent jobs)
    **concurrently with the render/Present phase only** — it is parked the rest
    of the frame. This is cooperative overlap, **not** sustained multicore use.
  - **`ttapi`** ([`src/xrCPU_Pipe/ttapi.cpp`](../src/xrCPU_Pipe/ttapi.cpp)) is a
    real fork-join pool (`hardware_concurrency()-1` workers) used for **exactly
    one thing: parallel `skin4W` vertex skinning**, and only on meshes with
    ≥ `nWorkers·64` 4-weight vertices. Largely vestigial.
  - **TBB** is vendored (`src/3rd party/tbb/`) but used in **one** place:
    `tbb::parallel_for_each` for sound-file loading
    ([`SoundRender_Core_SourceManager.cpp:70`](../src/xrSound/SoundRender_Core_SourceManager.cpp)).
  - A few utility threads (freeze watchdog, Discord, Steam pump) that touch no
    game state.
- **Vestigial/dead** in this tree: `mtAiVision` is force-disabled —
  `if (false && g_mt_config.test(mtAiVision))` at
  [`CustomMonster.cpp:370`](../src/xrGame/CustomMonster.cpp) and
  [`ai_stalker.cpp:1368`](../src/xrGame/ai/stalker/ai_stalker.cpp). AI vision
  always runs inline on the main thread here.

**So: the engine is ~90–95 % single-threaded** (OpenXRay's own characterization
of the same lineage), with one helper thread that only overlaps rendering.

---

## 2. Prior art — most of the "easy half" is already done upstream

This is the single most important input to the decision: a sibling branch of the
*same* engine has already implemented the embarrassingly-parallel half, and the
whole X-Ray fork ecosystem has converged on the same boundary.

### 2.1 xray-monolith MT branch (the direct reference)

Per [`README-modded-exes.md`](../README-modded-exes.md), the **MT-TEST** build
(a separate archive, adapted from IX-Ray + OpenXRay) multithreads:

- Resource loading (textures, models, **CFORM/collision build**)
- HOM (occlusion visibility tests), grass rendering, rain, particles
- **Bone calculations** for models (`mt_calc_bones`)
- **Engine scheduler split**: realtime objects on main thread, the rest on a
  task group with a configurable per-frame batch (`scheduler_batch_size`,
  default 256; GAMMA users told to raise to 512+)
- **Feel and Vision for AI** (re-enabling and reworking the dead `mtAiVision`)
- A **Task Manager**, optionally on a second thread (`mt_task_manager`)
- Optional parallel `CreateTimeEvent` / `AddUniqueCall` (`mt_level_call`,
  off by default)
- Idle-time parallel Lua GC during the render window — **note: this piece was
  already backported into this (non-MT) tree and is on by default**
  (`psLua_ParallelGC = TRUE`, [`device.cpp:211`](../src/xrEngine/device.cpp);
  changelog: "Ported new GC procedure from MT branch")

Claimed result: **"30 %–50 % performance increase, higher if you were CPU bound
before."** This is the realistic, evidence-backed ceiling for a *bolt-on* MT
effort on this engine.

### 2.2 The MT branch's own known-issue list = the caveats, pre-discovered

The README and changelog are unusually honest and read as a catalogue of exactly
the hazards §5 predicts. Worth internalizing before adopting any of it:

- "Increased possibility to have a crash on loading the whole game or a savefile."
- "Longer pause on escaping to main menu or saving."
- Aggressive culling artifacts; light/shadow flicker; model-animation glitches.
- A long tail of crash-fix changelog entries clustered around the new MT paths:
  `feel_vision` running in a separate thread vs. object destruction
  (`CObject::net_Destroy` and `cNameVisual_set` made to **wait** until the feel-
  vision routine finishes), `CVisualMemoryManager::visible_object` nullptr
  guards, `CAgentManagerPropertyEvaluatorEnemy::evaluate` null derefs, "complete
  lockup of engine due to calculating bones in separate thread," `destroy_queue`
  processing deferred to next frame under `mt_scheduler`, "thread safety for
  `combat_members()` access," a refcount-race fix, etc.
- **Tellingly**, the biggest *NPC-combat* win in the whole changelog is **not**
  threading — it's `CEnemyManager::useful` **caching its Lua call results**
  ("up to 100 % in GAMMA" firefights). That is direct evidence that the
  NPC-heavy bottleneck is the **serial Lua call volume**, not C++ work that a
  thread could absorb (§4).

### 2.3 Other forks confirm the boundary

- **OpenXRay** (build 510 notes): parallelized "game materials, **some** stalkers
  logic, HOM and Details (grass)" — and states the engine is "still highly
  singlethreaded, with a ton of work to do."
- **IX-Ray**: "some code was parallelized… but the engine is still highly
  singlethreaded."
- Original maintainers (xray-15 #8) explicitly **deferred** real MT and credited
  acceptable AI speed to **LuaJIT**, not threading.

**Conclusion:** four independent teams threaded the *same* set of things (assets,
skinning, grass, occlusion, particles, a coarse scheduler split) and left
gameplay + AI + Lua on the main thread. That convergence is not lack of effort —
it is the shape of the problem (§5).

---

## 3. The per-frame structure, and where it serializes

One frame, main thread, in order ([`device.cpp:369`](../src/xrEngine/device.cpp)):

```
on_idle()
  FrameMove()                       // seqFrame.Process(rp_Frame)  ── SERIAL
    Engine.Sheduler.Update()        // ALL AI ticks (xrSheduler.cpp)
    Objects.Update(false)           // ALL UpdateCL (xr_object_list.cpp)
    ALife driver, input, level update …
  [release secondary thread]        // overlaps render only
  Begin(); seqRender.Process();     // DX11 submit, single immediate context
  End()/Present()
  [re-park secondary thread]
```

Two serial loops drive everything AI:

- **`CSheduler::Update`** ([`xrSheduler.cpp:442`](../src/xrEngine/xrSheduler.cpp)) —
  `ItemsRT` every frame, then `ProcessStep()` drains the time-heap. The whole
  thing assumes **one object updating at a time**: `m_current_step_obj` is a
  single in-flight pointer ([`:366`](../src/xrEngine/xrSheduler.cpp)),
  `m_processing_now` guards re-entrant register/unregister
  ([`:273`](../src/xrEngine/xrSheduler.cpp)).
- **`CObjectList::Update` → `SingleUpdate`**
  ([`xr_object_list.cpp:198`](../src/xrEngine/xr_object_list.cpp)) — a flat
  single-threaded loop over the crow/active list. No spatial partitioning.

**How the engine copes today with NPC density — the key insight.** It does **not**
spread load across cores; it **starves** NPCs of update frequency. `ProcessStep`
([`xrSheduler.cpp:315`](../src/xrEngine/xrSheduler.cpp)):

- Each object reports `shedule_Scale()` ∈ [0,1]; next interval =
  `dwMin + (dwMax-dwMin)·scale`, clamped to ~[30 ms, ~1 s]
  ([`:359`](../src/xrEngine/xrSheduler.cpp)). Distant/less-important NPCs tick
  *less often*.
- The loop is **wall-clock budgeted** (`psShedulerCurrent`, 3–66 ms). Every 3rd
  object it checks `CPU::QPC() > cycles_limit` and **bails**, deferring the rest
  to next frame and nudging the budget up
  ([`:410`](../src/xrEngine/xrSheduler.cpp)).

So "choking" manifests as **AI responsiveness degrading** (NPCs reacting late,
pathing stalling) while the frame budget is held — the engine trades AI latency
for FPS. That is a symptom of a serial CPU bottleneck, and it is the thing a
crowded location hits.

---

## 4. Where the cycles actually go on an NPC-heavy map

Ranked, per NPC per AI tick (from `CCustomMonster::shedule_Update`,
[`CustomMonster.cpp:354`](../src/xrGame/CustomMonster.cpp)):

1. **The Lua AI brain.** In Anomaly almost every stalker runs script-controlled
   logic: `GetScriptControl()` → `ProcessScripts()`, and the binder tick
   `CScriptBinder::shedule_Update` → the entire `xr_logic` scheme / state-manager
   stack, all through the **one shared LuaJIT state**
   ([`script_binder.cpp:201`](../src/xrGame/script_binder.cpp),
   [`GameObject.cpp:1102`](../src/xrGame/GameObject.cpp)). Plus per-event Lua
   callbacks (`m_callbacks`, [`GameObject.h:318`](../src/xrGame/GameObject.h))
   fired from hit/death/use paths. **This is the dominant cost in dense scenes,
   and it is intrinsically serial** (§5.1). The `CEnemyManager::useful` Lua-cache
   win (§2.2) is the proof.
2. **Perception** — `Exec_Visibility` → `Feel::Vision`: a frustum spatial query
   plus per-visible-object raycasts into xrCDB. Scales with **NPC × objects-in-FOV**.
   Heavy, but **C++** and read-mostly → the most parallelizable of the heavy
   items (this is what the MT branch threaded).
3. **GOAP brain** (`Think()` → `brain().update()`, the `CStalkerPlanner` /
   object-handler planner) — C++, tracked as `AI_Think`.
4. **A\* pathfinding spikes** — `ai().graph_engine().search(...)`, cheap when the
   cached path is "actual," very expensive on rebuild. Globally serial (§5.2).
5. **Memory managers** (`memory().update`) — per-NPC vector churn, allocations.
6. **ALife offline sim** — same scheduler, throttled to `objects_per_update`
   (default 1) + a process-time budget
   ([`alife_update_manager.cpp:120`](../src/xrGame/alife_update_manager.cpp)).

The uncomfortable truth: items #2–#5 are C++ and (with work) threadable, but #1
gates them. You can park vision on another thread, but the planner and the Lua
brain that consume its outputs still serialize, so Amdahl caps the win (§8).

---

## 5. The hard blockers (ranked) — why the simulation half resists threading

Each is the kind of shared mutable state that makes "just run NPC updates on N
threads" unsafe. Ranked by how fundamentally they block.

### 5.1 One shared LuaJIT `lua_State` — *fundamentally serial* (the gate)

- There is exactly **one** `lua_State`: `CScriptStorage::m_virtual_machine`
  ([`script_storage.h:46`](../src/xrServerEntities/script_storage.h)), one `CScriptEngine`
  per process via `ai().script_engine()`.
- Lua 5.1 / **LuaJIT is not thread-safe per state** — a single `lua_State` cannot
  be touched from two threads (confirmed: sol2 / lua-users threading docs). The
  only sanctioned options are: (a) keep all script execution serial; (b) one
  `lua_State` per thread with explicit cross-state serialization; (c) move hot
  logic out of Lua into C++.
- Almost every NPC tick re-enters this VM (§4.1). A global `lua_lock` would
  serialize all scripted update anyway *and* tax GC — no speedup. Per-thread
  states would shard `_G`, every module, and the entire object↔Lua binding
  registry — that is the pattern xrRazom's own cross-script globals rely on
  (e.g. `_G.GameLoaded`, `_G.xrr_open_chat`, `_G.JoinTargetLevel`), so it would
  break the mod ecosystem wholesale.
- The MT branch's own concurrency: it pushes ALife `update()` onto the secondary
  thread under `mtALife`, and ALife calls into Lua on the *same* state the main
  thread drives — a **live race** they manage with guards, not a solved problem
  ([`alife_update_manager.cpp:127`](../src/xrGame/alife_update_manager.cpp)).

**Verdict: this is the wall.** Real AI parallelism requires getting NPC logic
*off* the shared Lua state — i.e., re-implementing Anomaly's scripted AI in C++,
or sharding into isolated VMs. Both are simulation rewrites, not engine patches.
The full solution space for this blocker — dead ends, the parallelize-around-the-VM
path, the serial-cost reductions, and why the actor model is infeasible for
Anomaly — is worked out in the companion
[`luajit_blocker_solutions.md`](luajit_blocker_solutions.md).

### 5.2 One global A* working store — *fundamentally serial, by assertion*

- A single `CGraphEngine` via `ai().graph_engine()`; every NPC path request
  shares its one open/closed list + vertex allocator.
- It is **explicitly non-reentrant**:
  `THROW2(!m_search_started, "Recursive graph engine usage is not allowed!")`
  ([`a_star_inline.h:92`](../src/xrGame/a_star_inline.h)). The engine *aborts* if
  a second search starts before the first finishes. Correctness relies entirely
  on "only one search runs at a time on one thread."
- Searches are invoked **inline and blocking** from the NPC's movement update.
- **Tractable in principle:** the underlying graph (game graph, level graph
  vertices/edges) is **read-only after load** and shareable. Parallel pathfinding
  needs **per-thread (or per-agent) graph-engine instances** — own heap, visited
  tags, allocator. That is bounded, well-understood work (the navmesh + per-agent
  scratch pattern), but it is real and touches a load-bearing subsystem.

### 5.3 One shared collision collider behind a global lock — *per-thread-able*

- All ray/box queries funnel through `CObjectSpace`'s single `xrc` collider +
  `r_temp` / `r_spatial` scratch, author-tagged **`// MT: dangerous`**
  ([`xr_area.h:30`](../src/xrCDB/xr_area.h)), serialized by one
  `CObjectSpace::Lock` ([`xr_area_raypick.cpp:213`](../src/xrCDB/xr_area_raypick.cpp)).
  (Note: `BoxQuery` mutates `xrc` *without* taking the lock —
  [`xr_area_query.cpp:9`](../src/xrCDB/xr_area_query.cpp), zero `Lock`
  references in the whole file — an existing latent hazard.)
- **The geometry itself is immutable after build** (`CDB::MODEL` trees,
  [`xrCDB.h:61`](../src/xrCDB/xrCDB.h)); `CDB::COLLIDER` is already a
  self-contained per-instance object. So concurrent raycasts against the shared
  read-only model are safe **if each thread gets its own COLLIDER + result
  vectors.** This is the standard "parallel raycasts vs. immutable collision"
  pattern (cf. Unity `RaycastCommand`). The MT branch threaded Feel/Vision
  exactly here.

### 5.4 Non-atomic `shared_str` refcount — *pervasive data race*

- `str_value::dwReference` is a plain `u32`; `_dec()`/`_set()` do
  `dwReference--/++` with **no interlocked op**, outside the intern-table lock
  ([`xrstring.h:70`](../src/xrCore/xrstring.h)). Two threads copying/destroying
  `shared_str` of the same interned atom (section names, material names — used
  everywhere, including from every `pSettings->r_string`) race; a lost decrement
  → use-after-free.
- The MT branch shipped a refcount-race fix and a reworked `shared_str` container
  precisely because of this. **Any** sharing of `shared_str` across threads
  requires this to be atomic or thread-local first.

### 5.5 No transform/render double-buffer — *currently a serial handoff*

- Object update writes render-visible state (xform, `CBoneInstance`, vis box/
  sphere); render reads it. Today this is safe **only** because update→render is
  serial on one thread. There is **no general double-buffer.** The engine solves
  it per-feature: the **crow list** uses a thread-keyed double buffer + atomic CAS
  ([`xr_object_list.h:98`](../src/xrEngine/xr_object_list.h)); the **bullet
  manager** snapshots `m_BulletsRendered = m_Bullets` before handing work to
  `seqParallel` ([`Level_Bullet_Manager.cpp:1216`](../src/xrGame/Level_Bullet_Manager.cpp)).
  The disabled `if(0)` particles MT branch
  ([`ParticlesObject.cpp:178`](../src/xrGame/ParticlesObject.cpp)) is a monument
  to this race being unresolved generally.
- Moving any object update off-thread converts this into an unprotected race
  unless the moved system snapshots (bullets show the pattern; MT bones is the
  upstream example, and note its repeated "lockup due to calculating bones in a
  separate thread" fixes).

### Not the blockers (good news)

- **Allocator**: `PURE_ALLOC` is set in every config, so `mem_alloc` is just the
  thread-safe UCRT heap ([`xrMemory_subst_msvc.cpp:57`](../src/xrCore/xrMemory_subst_msvc.cpp));
  no global heap lock. (One benign non-atomic `stat_calls++`.)
- **`pSettings` / CInifile / GMLib reads**: pure, read-only after load — except
  they return `shared_str` and so inherit §5.4.
- **xrCDB MODEL trees, game/level graph data, spatial DB traversal**:
  read-mostly, concurrency-friendly given per-thread scratch.

---

## 6. Tractable vs. intractable — the honest split

| Subsystem | Threadable? | Cost | Notes |
|---|---|---|---|
| Asset / texture / model / **CFORM** loading | Yes | Done upstream | Load-time, not per-frame; lowest risk |
| Vertex skinning (`skin4W`) | Yes | Already (`ttapi`) | Vestigial, but real |
| **Bone calculations** | Yes | Done upstream | Needs render double-buffer discipline; upstream hit "lockups" |
| Grass / detail / **HOM occlusion** | Yes | Done upstream | Pre-render compute on the secondary thread |
| Particles / rain | Yes | Done upstream | Needs snapshot (the `if(0)` branch is the warning) |
| **Feel / Vision (raycasts)** | Yes, with work | Done upstream | Per-thread COLLIDER vs. immutable MODEL; many nullptr/lifetime guards required |
| Coarse **scheduler split** (RT vs. batch) | Partially | Done upstream | Only safe for objects whose update touches no shared mutable AI state; collides with §5.1 the moment Lua is in the batch |
| **A\*** pathfinding | Yes, but real work | Not done anywhere | Per-thread graph-engine instances (§5.2) |
| **NPC Lua AI brain** | **No** (not without rewrite) | Prohibitive | Single LuaJIT state (§5.1) — the actual NPC-heavy bottleneck |
| GOAP planner | Maybe | High | Reads world state + may call Lua; entangled with §5.1 |
| ALife offline sim | Partially | Medium | Already throttled; calls Lua → §5.1 race |

The pattern: **everything above the NPC-Lua line is tractable and largely already
done; the line itself is the wall; below it is a rewrite.**

---

## 7. Best-practice patterns and how they map here

For reference, the modern playbook and its fit to X-Ray:

- **Task graph / job system** (Naughty Dog fibers, GDC 2015; Molecular Musings
  lock-free work-stealing). Fork-join (what the monolith MT scheduler split is)
  bottlenecks on the slowest task + the join barrier; work-stealing keeps cores
  busy under the *uneven* task sizes typical of AI. **Fit:** a proper job system
  is the right long-term substrate, but it only pays off once there is parallel
  work to feed it — which §5.1 currently prevents for AI.
- **Data-oriented design / ECS** as the enabler. X-Ray's `CObject::UpdateCL` /
  `shedule_Update` is the textbook "fat object mutates itself and the world"
  anti-pattern DOD warns against. Safe parallelism wants a read-phase (gather,
  parallel) + write-phase (apply, serial) split — i.e., most of an ECS rewrite.
  **Fit:** explains why retrofitting is so costly and why nobody has done the AI
  half.
- **Parallel raycasts vs. immutable collision + per-agent path scratch**
  (Unity `RaycastCommand`, read-only navmesh). **Fit: directly applicable** —
  this is precisely §5.2/§5.3, and the cleanest available win below the render
  line if one wants to push past the upstream MT branch.
- **Double-buffer game state + command-buffer / deferred mutation.** **Fit:**
  the engine already does this ad hoc (crow list, bullet snapshot); generalizing
  it is the prerequisite for moving any update off-thread (§5.5).
- **Scripting-VM concurrency**: per-thread `lua_State` or move logic to C++.
  **Fit:** the only real paths past §5.1, both very expensive in an addon-driven
  ecosystem.

---

## 8. Realistic ceiling (Amdahl) and the failure modes

- **Amdahl's law**: speedup is capped by the serial fraction. On an NPC-heavy
  firefight, the serial fraction *is* the Lua AI brain + global A* + the GOAP
  planner. Parallelizing render/vision/bones lifts the *floor* (the ~30–50 %
  upstream number, dominated by render-side wins), but does **not** remove the
  serial AI fraction that the crowded-map complaint is about. Expect the
  upstream-style gain in general play and a **much smaller** gain in the specific
  "100 NPCs fighting" scenario, because that scenario is Lua-bound.
- **The real wins for NPC-heavy maps have historically been serial-side**, not
  threading: Lua-call caching (`CEnemyManager::useful`, up to 100 % in GAMMA),
  bone-calc SSA culling, jittering updates across frames, the `shedule_Scale`
  time-slicing itself. These attack the serial fraction directly and are far
  cheaper and safer than threads.
- **Threading failure modes** to expect (the MT branch already hit all of these):
  non-deterministic crashes on load/save, object-lifetime races (destroy vs.
  in-flight feel-vision/bones), nullptr derefs in AI evaluators reading
  half-updated state, **false sharing** on structs never cache-padded (can be a
  net slowdown), and longer save/menu pauses. Amdahl ignores thread-management +
  NUMA overhead, so a naive retrofit onto 20-year-old structs can net **zero or
  negative** on the serial-dominated AI path.

---

## 9. Caveats specific to xrRazom (the decisive ones)

This is a co-op networking layer, not a solo engine. Multithreading interacts
with it in ways that don't exist in vanilla, and they dominate the decision.

1. **Host authority + determinism.** The host is the source of truth for ALife,
   NPC state, physics, and spawn/destroy, streamed to peers. Multithreading the
   simulation introduces **non-deterministic ordering** of exactly those mutations.
   Two hosts (or host vs. its own replay assumptions) could diverge; a race that
   is a rare solo crash becomes a **desync** that corrupts peer state. The whole
   xrRazom model assumes the engine mutates shared state in a stable, observable
   order (the per-tick `ALIFE_NPC_STATE_BULK` delta encoder, the spawn/destroy
   interception in `alife_update_manager`, the `xrr_engine_bridge` guards). MT
   weakens that assumption.

2. **Heavy engine injection surface.** xrRazom adds guarded branches and free-
   function hooks across `Level_start`, `Actor_Network`, `CustomMonster`,
   `entity_alive`, `alife_update_manager`, `CGameObject::net_Spawn`,
   `CEntityAlive::Die`, `CSoundPlayer::play`, etc. Every one of those is written
   assuming **single-threaded execution** (e.g. `MirrorRegistry`, the netid↔proxy
   maps, the inbound queue drained on the main tick). Moving object update
   off-thread would require auditing *all* of them for races — a large, error-
   prone surface that vanilla MT efforts don't carry.

3. **The MT branch's instability is a peer-desync amplifier.** Its documented
   "increased crash possibility on load/save" and lifetime races are merely
   annoying solo; in co-op a host crash drops everyone, and a mis-applied
   half-updated NPC state can propagate a bad delta to peers.

4. **Rebase cost.** This fork is the **non-MT** branch. Adopting the upstream MT
   work means a substantial rebase onto a fast-moving MT branch whose changes are
   entangled with renderer, scheduler, and AI lifetime — on top of xrRazom's own
   engine edits. That merge is itself a significant, ongoing maintenance tax.

5. **The peer already has spare cores.** Mirrors are render shells on the peer;
   the planner is gated off them ([`ai_stalker.cpp:1271`](../src/xrGame/ai/stalker/ai_stalker.cpp),
   per [`peer_cpu_investigation.md`](peer_cpu_investigation.md)). The peer's CPU
   pain is **packet-apply overhead**, not engine AI — and that is addressable
   with the cheap, serial, low-risk wins already catalogued there
   (lean-install dedupe, smart_cast caching, registry CObject* cache,
   newest-wins dedup). Threading does nothing for that.

---

## 10. Recommendation

A staged position, lowest-risk first. This is a recommendation, not a plan to
execute now — the goal here was the feasibility assessment. The staged
implementation plan derived from this study lives in
[`plans/multithreading/00_overview.md`](plans/multithreading/00_overview.md).

1. **Do not write a from-scratch MT layer for the simulation/AI path.** The wall
   (§5.1) is real, the ceiling on the NPC-heavy case is low (§8), and the
   xrRazom determinism risk (§9) is severe. Four forks stopped here for good
   reasons.

2. **Harvest the serial-side wins first — they are where the NPC-heavy ROI is.**
   Lua-call caching (the `CEnemyManager::useful` pattern), update jittering across
   frames, bone-calc SSA culling, tuning `shedule_Scale` / scheduler budget. These
   directly attack the serial fraction, are deterministic, carry no race risk, and
   are individually small. This is the highest value-per-risk work for "choking on
   NPC-heavy maps."

3. **If render-side FPS is the goal**, treat the **upstream xray-monolith MT
   branch as the reference** and consider adopting its *render-side* pieces
   selectively (MT loading, grass, HOM, bones, particles) — **not** the scheduler
   split or Feel/Vision MT, which touch AI lifetime and collide with xrRazom's
   single-threaded injection assumptions (§9.2). Gate every adopted piece behind a
   cvar (as upstream does) so it can be disabled in co-op sessions.

4. **The only sanctioned path to *actual* AI parallelism** is getting NPC logic
   off the shared LuaJIT state — i.e., per-thread VMs or a C++ reimplementation of
   the scheme stack — plus per-thread A* and collision scratch (§5.2/§5.3) and a
   general transform double-buffer (§5.5). That is a multi-month simulation
   rewrite with an ecosystem-breaking blast radius and, for a co-op fork, a
   determinism cost that likely isn't worth it. Document it as a known long-term
   item, not a near-term feature — consistent with the project's "fix critical,
   defer non-critical to a planned stage" rule.

**Bottom line:** multicore is feasible for the render half (and largely already
built upstream), worth ~30–50 % in general play, but the NPC-heavy choke is a
**serial Lua/AI** problem that threading cannot fix without a rewrite — and for a
co-op host, threading the simulation trades a solo stutter for a peer desync.
Spend the effort on serial-side AI-cost reduction and selective render-side MT.

---

## Appendix A — key file anchors

| Area | Anchor |
|---|---|
| Frame loop | [`device.cpp:369`](../src/xrEngine/device.cpp) (`on_idle`), render [`:506`](../src/xrEngine/device.cpp) |
| Secondary thread | [`device.cpp:173`](../src/xrEngine/device.cpp) (`mt_Thread`), CS handshake [`:469`](../src/xrEngine/device.cpp)/[`:526`](../src/xrEngine/device.cpp) |
| Scheduler | [`xrSheduler.cpp:442`](../src/xrEngine/xrSheduler.cpp) (`Update`), [`:315`](../src/xrEngine/xrSheduler.cpp) (`ProcessStep`, time-slice + budget bail) |
| MT flags | [`mt_config.h`](../src/xrGame/mt_config.h) (game), engine `psDeviceFlags` `mtSound/mtPhysics/mtNetwork` in `defines.h` |
| Object update | [`xr_object_list.cpp:198`](../src/xrEngine/xr_object_list.cpp) (`Update`/`SingleUpdate`) |
| NPC tick | [`CustomMonster.cpp:354`](../src/xrGame/CustomMonster.cpp) (`shedule_Update`) |
| Lua VM | [`script_storage.h:46`](../src/xrServerEntities/script_storage.h) (single `lua_State`); binder tick [`script_binder.cpp:201`](../src/xrGame/script_binder.cpp) |
| A\* non-reentrant | [`a_star_inline.h:92`](../src/xrGame/a_star_inline.h) (`THROW2 "Recursive graph engine usage is not allowed"`) |
| Collision lock | [`xr_area.h:30`](../src/xrCDB/xr_area.h) (`// MT: dangerous`), [`xr_area_raypick.cpp:213`](../src/xrCDB/xr_area_raypick.cpp) |
| shared_str refcount | [`xrstring.h:70`](../src/xrCore/xrstring.h) (non-atomic `dwReference`) |
| Double-buffer examples | crow list [`xr_object_list.h:98`](../src/xrEngine/xr_object_list.h); bullet snapshot [`Level_Bullet_Manager.cpp:1216`](../src/xrGame/Level_Bullet_Manager.cpp) |
| `ttapi` skinning pool | [`ttapi.cpp`](../src/xrCPU_Pipe/ttapi.cpp), bound in [`xrCPU_Pipe.cpp:30`](../src/xrCPU_Pipe/xrCPU_Pipe.cpp) |
| Upstream MT scope + caveats | [`README-modded-exes.md`](../README-modded-exes.md) |

## Appendix B — external sources

- OpenXRay "Differences from original X-Ray" (engine "90–95 % singlethreaded"):
  github.com/OpenXRay/xray-16/wiki
- OpenXRay release 510 notes (materials / some stalker logic / HOM / details
  parallel): github.com/OpenXRay/xray-16/releases/tag/510
- xray-15 issue #8 "Multi-threading" (maintainers defer MT; LuaJIT for AI):
  github.com/OpenXRay/xray-15/issues/8
- xray-monolith MT branch README (30–50 %, scope, cvars, known issues):
  github.com/themrdemonized/xray-monolith
- IX-Ray ("still highly singlethreaded"): github.com/ixray-team/ixray-1.6-stcop
- Naughty Dog, "Parallelizing the Naughty Dog Engine Using Fibers" (GDC 2015):
  gdcvault.com/play/1022186
- Molecular Musings, "Job System 2.0: Lock-Free Work Stealing":
  blog.molecular-matters.com
- sol2 / lua-users threading docs (single `lua_State` not thread-safe;
  one-state-per-thread): sol2.readthedocs.io/en/latest/threading.html
- Unity `RaycastCommand` (parallel raycasts vs. immutable collision):
  docs.unity3d.com/ScriptReference/RaycastCommand.html
- Mike Acton, "Data-Oriented Design and C++" (CppCon 2014)

> Note on precision: line numbers were captured against this tree on 2026-06-28.
> A few were paraphrased by research agents; the *structural* claims are verified,
> but re-confirm an exact `file:line` before quoting it in a commit message.
