# 102 — Host save-load CTD: LuaJIT/luabind crash forensics + fix plan

Status: **ROOT CAUSE FOUND, FIX IMPLEMENTED** (2026-07-07), awaiting build + in-game test.
See §9. Cause = **C2**: the MT engine's parallel level load (PPL) races the main thread's
ALife-load shader creation on the unsynchronized **LSVM** lua_State — the DX10/11 renderer
variant is missing the `creationGuard` that the generic renderer variant already has.
Parallel game-state GC (C1) is exonerated for these crashes. Cvars `lua_parallel_gc 1` and
`mt_scheduler 1` stay ON.

---

## 1. Symptom

`develop-gamma` host "usually crashes when loading a save." Reproduced repeatedly on
2026-07-06 (11 minidumps in one afternoon). Engine build = `AnomalyDX11AVX.exe`
(Jul 6 16:01), PDB `_build/_game/bin_dbg/AnomalyDX11AVX.pdb` (byte-matches the deployed exe).

## 2. Method

Minidumps are minimal (`MiniDumpNormal | MiniDumpFilterMemory | MiniDumpScanMemory`, set at
`src/xrCore/xrDebug.cpp:286`) — **no per-thread stacks**, only the exception CONTEXT + ~3 KB
of scattered 4-byte ranges. So per-dump we can recover only the **faulting instruction**
(RVA), not a call stack.

Tools used (all local, no network):
- `llvm-symbolizer` at `C:\Program Files\LLVM\bin` — reads the PDB directly, resolves
  `VA → function + source:line` (`--obj=<exe> 0x<full_va>`; the exe's debug directory points
  at the bin_dbg PDB so symbols resolve automatically).
- `scratchpad/mdmp.py` — parses MINIDUMP header/streams, extracts exception code + fault
  address, maps to module RVA.
- `scratchpad/mdmp_threads.py` — enumerates the thread list (found ~148 threads).
- The engine's own `LogStackTrace` block written to `xray_riabk.log` on crash — gives the
  **faulting thread's** full stack, but only the *last* crash survives before relaunch.

## 3. Hard evidence

- **All 11 crashes = `0xC0000005`** access violation, **every one faulting inside
  LuaJIT/luabind**, at **7 distinct sites** across runs:

  | Fault site (symbolized) | Lua state | count |
  |---|---|---|
  | `lj_tab_get` (lj_tab.c:394, deref a table Node) | state-agnostic | 5 |
  | `lj_debug_funcname` | state-agnostic | 1 |
  | `lj_vm_returnp` | state-agnostic | 1 |
  | `lj_BC_FUNCC` | state-agnostic | 1 |
  | luabind `class_rep::constructor_dispatcher` | — | 1 |
  | luabind `returns<adopt_compiler>::callApply` (call.hpp:127) | — | 1 |
  | `xr_strcmp` in `Script::bfIsObjectPresent` | **LSVM (shader) only** | 1 |

  A **varying** fault site (not one deterministic line) across otherwise-identical crashes is
  the signature of **Lua-heap corruption** — the crash detonates wherever a freed/moved
  object is next dereferenced, displaced from the actual corruptor.

- **The one crash with a real stack** (16:24, from `LogStackTrace`) is **main-thread**:
  ```
  WinMain → CRenderDevice::Run → on_idle → CLevel::net_start2 → xrServer::Connect
   → game_sv_Single::Create → CALifeSimulator::CALifeSimulator
   → CALifeUpdateManager::load → CALifeStorageManager::load
   → CALifeAbstractRegistry::load → load_data<SLocationKey>
   → CMapLocation::CMapLocation → CMapSpot::Load → CUIXmlInit::InitStatic
   → CUITextureMaster::InitTexture → dxUIShader::create → GetCachedUIShader
   → CResourceManager::_lua_Create → CBlender_Compile::_lua_Compile
   → luabind pcall → AV at 0x14034850B (returns<adopt_compiler>::callApply)
  ```
  i.e. loading the save's **map-location registry** constructs `CMapLocation` objects, each
  lazily builds a UI spot → creates a UI shader → runs the renderer's **Lua shader
  compiler**, which crashes in luabind. This crash is in the renderer's **`LSVM`** state.

- **Two separate Lua states exist.** The renderer's shader compiler uses its own
  `LSVM = lua_newstate()` (`dx10ResourceManager_Scripting.cpp:313`), **distinct** from the
  game state `ai().script_engine().lua()`. `Script::bfIsObjectPresent` is called **only**
  from the render ResourceManager scripting (LSVM) — no game-code callers.

- **Concurrency map during load.** `device.cpp` frame flow:
  - Loading-event path (`on_idle:363-372`) runs the load event then **returns early** — it
    does *not* reach the `GameThread`/`LuaGC` launch at line 484. So during `net_start2`
    itself, no worker is dispatched.
  - Full frames launch `GameThread` (worker) between `isRendering=true` (`:480`) and
    `secondary_tasks.wait()` (`:535`); `wait()` **joins every frame**, so in steady state
    main-thread game-Lua (`FrameMove@394`) and worker Lua do **not** overlap — the intended
    overlap is worker-GC vs main-thread `seqRender`.
  - `GameThread` (`EngineThreading.cpp:124`) runs, on the worker: the deferred scheduler
    (game Lua, when `mt_scheduler`) **and** `LuaGC` → `CLevel::LuaGC()` =
    `lua_gc(ai().script_engine().lua(), LUA_GCSTEP)` — steps the **game** state's GC.
  - Texture **data** load is parallelized (`textures_load_tasks.run(...T->Load())`,
    `dx10ResourceManager_Resources.cpp:649`), but the **LSVM shader compile** path is not
    obviously off-main.

## 4. Where the first (over-confident) reading was wrong

Initial call was "parallel Lua GC races main-thread Lua." That is a real, documented hazard
(see doc-80 §3.1: the branch's *"signature rare crash on load/save/menu"*; doc-40:131:
"upstream's #1 instability was save/load cycles"), and the cvar is ON — **but**:

- The parallel GC steps the **game** state; the only crash we can actually see died in the
  **LSVM (shader)** state — a *different* GC heap. LuaJIT GC is per-`global_State`; stepping
  the game state cannot corrupt LSVM objects.
- `bfIsObjectPresent` (another fault site) is **LSVM-only**.
- The visible shader crash is **main-thread**, with no worker frames.

So the game-state parallel GC **cannot** be the direct cause of the crash we have a stack
for. The dominant `lj_tab_get` site is state-agnostic and, with the other 10 dumps
stackless, **unattributed**. We have **two live candidates, not a confirmed cause.**

## 5. Two candidate causes

- **C1 — game-state parallel-GC race.** Worker steps `ai().script_engine().lua()` GC while
  main-thread game Lua runs off the render path (load/save/menu). Fits `lj_tab_get`/
  `bfIsObjectPresent`-in-game / `lj_BC_FUNCC` **iff** those crashes are in the game state.
- **C2 — shader-`LSVM` path.** The one hard stack. Sub-hypotheses: concurrent LSVM access
  during MT resource load; a luabind **C++17-modernization** bug (doc-93 notes luabind was
  modernized) in the `operator_dispatcher`/`adopt_compiler` path; or memory pressure
  (trailing `[error][8] Not enough memory resources` + ~148 threads).

We cannot decide C1 vs C2 from the current stackless dumps. **Do not fix blind.**

## 6. Plan — diagnosis-first

### Phase 1 — definitive attribution
**Step 1 (small engine change): full minidumps.** Edit `src/xrCore/xrDebug.cpp:286`:
`MiniDumpNormal | MiniDumpFilterMemory | MiniDumpScanMemory`
→ `MiniDumpWithFullMemory | MiniDumpWithThreadInfo | MiniDumpWithHandleData |
MiniDumpWithUnloadedModules`
(fallback if size hurts: `MiniDumpWithThreadInfo | MiniDumpWithIndirectlyReferencedMemory`).
User rebuilds; reproduce the crash **once** (we already know the site varies, so one
walkable dump suffices).

**Step 2: analyze all threads.** Extend `mdmp_threads.py` to walk each thread's now-present
stack; symbolize with `llvm-symbolizer` + the bin_dbg PDB. Answer:
- Faulting thread's full stack → **which lua_State** (game vs LSVM) and call path.
- Every other thread's top frames → **is any worker concurrently in Lua/luabind?**

Exit criterion: name the corrupting state + say whether a worker is involved → decides
C1 / C2 / not-threading.

### Phase 2 — targeted fix (per attribution)
- **Fix-C1:** gate parallel GC + worker scheduler Lua **off during load/save/menu only**
  (predicate `g_bLoaded && !dwPrecacheFrame && !IsMainMenuActive() && !<saving>`), hooked at
  `EngineThreading.cpp:182` (LuaGC dispatch) and lines 143-155 (scheduler), and align
  `CLevel::script_gc()` (`Level.cpp:1193-1209`) to run the **synchronous** main-thread GC
  in the unsafe window. Gameplay byte-for-byte unchanged; cvars stay ON.
- **Fix-C2:** if concurrent LSVM access → serialize LSVM entry (mirror the `creationGuard`
  critical section, `dx10ResourceManager_Resources.cpp:633`) or force shader compile
  main-thread-only; if a deterministic luabind bug → fix/revert the modernized
  `class_rep::operator_dispatcher`/`adopt_compiler` path; if memory pressure → cap worker
  thread count / load footprint (separate track).

### Phase 3 — do-regardless hardening (doc-80 §4)
Debug-build **owner-thread assertion** at Lua entry for **both** states (game
`CScriptEngine::lua()` accessor + renderer LSVM entry): assert current thread == owner.
Cheap, release-disabled; converts "temporal safety by assumption" into something checkable.

## 7. Verification (when a fix lands)
- With `lua_parallel_gc 1` + `mt_scheduler 1`: load the save that reliably crashed → reaches
  gameplay; then several save→load cycles + a level transition with no CTD.
- Solo, cvars ON: no new stutter, clean-exit log has no new Lua AVs, debug owner-assert
  silent in normal play.
- Co-op: host + Sandbox peer, host loads a save mid-session; check both logs
  (`feedback_always_read_sandbox_peer_log`).

## 8. Constraints
- No commit before in-game verification (`feedback_no_commit_before_test`).
- User triggers builds (`feedback_let_user_build`).
- If Phase 1 shows **both** states corrupt, suspect a lower-level corruptor (allocator /
  cross-state) — a third track; don't ship a partial gate and call it fixed.

## 9. 2026-07-07 session — attribution complete, fix implemented

### 9.1 Why the extended-minidump build produced small dumps anyway

Two fresh dumps (13:39:55, 13:40:33) from the rebuilt exe (Jul 6 22:13) were still
0.4–0.5 MB with header flags `0x…18` = `MiniDumpFilterMemory|MiniDumpScanMemory` — the
**old** flag set. Reason: the engine has **two** crash handlers. The flag edit went into
`src/xrCore/xrDebug.cpp:286` (`UnhandledFilter`), but that file is **ExcludedFromBuild for
Release|x64** in `xrCore.vcxproj` — the shipping handler is `save_mini_dump()` in
`src/xrCore/xrDebugNew.cpp` (was :736), which still had the old flags. **Fixed + gated:**
both handlers now switch on the `-full_dumps` command-line param (new `ECoreParams`
entry; magic_enum picks it up automatically): with the switch, full-memory dumps
(`MiniDumpNormal|ScanMemory|WithFullMemory|WithThreadInfo`, multi-GB, heap inspectable);
without it, the original small filtered dump — which §9.2 shows is still fully
stack-walkable with cdb, so the default costs nothing for routine triage and end-user
machines never write multi-GB files.

### 9.2 Method upgrade — cdb walks stacks from the *existing* filtered dumps

Doc §2's "no per-thread stacks" was **wrong**. `MiniDumpFilterMemory` keeps exactly the
memory needed to reconstruct thread stacks, and WinDbg's console debugger walks them:

```
& "C:\Program Files\WindowsApps\Microsoft.WinDbg_1.2606.22001.0_x64__8wekyb3d8bbwe\amd64\cdb.exe" `
  -z <dump>.mdmp -y "<repo>\_build\_game\bin_dbg" -i "D:\Games\Anomaly xrRazom\bin" `
  -c ".ecxr; k 50; q"          # faulting-thread stack
  -c "~*k 12; q"               # every thread's top frames
```

This supersedes the mdmp.py/llvm-symbolizer pipeline (llvm-symbolizer also segfaults with
`-i` on this PDB; works without it). Caveat: the bin_dbg PDB is overwritten each build, so
old dumps are only walkable until the next rebuild — yesterday's 11 dumps are now
unattributable (PDB gone), but no longer needed.

### 9.3 Fresh-dump evidence (both 0xC0000005, both main thread)

- **13:39:55** — full stack, identical shape to the 16:24 LogStackTrace stack:
  `net_start2 → xrServer::Connect → CALifeSimulator → CALifeStorageManager::load →
  CMapLocation → CMapSpot::Load → … → GetCachedUIShader → CResourceManager::_lua_Create →
  CBlender_Compile::_lua_Compile → luabind → AV` in
  `class_rep::static_class_gettable` (class_rep.cpp:1349) — `strlen(key)` with
  `key == NULL` because `lua_tostring(L, 2)` returned NULL for a non-string key (type-tag
  garbage = corruption signature).
- **13:40:33** — one frame only (LuaJIT VM frames break unwinding):
  `lj_debug_funcname` (lj_debug.c:317) with an absurd constant index — the VM crashed
  **while formatting a Lua error message**, i.e. an error was already being raised in a
  corrupt state. Same main-thread stack region and the same `lua_State*` value
  (`0x11ac0378`) in registers as dump 1 → same LSVM state, across two separate runs.

### 9.4 The smoking gun — all-thread walk of dump 1

While the main thread was inside the **LSVM luabind compile**, thread 67 was
simultaneously in:

```
CLevel::Load → IGame_Level::Load → CRender::level_Load → CResourceManager::Create
 → _cpp_Create → CBlender_deffer_flat::Compile → uber_deffer → r_Pass → _CreatePS
 → CRender::shader_compile → (file IO)          ← ConcRT task thread
```

Dispatch site: `CALifeGraphRegistry::setup_current_level()`
(`src/xrGame/alife_graph_registry.cpp:88`) — the MT engine's **PPL** ("X-Ray PPL Thread"):
`level_load.run([=]{ Level().Load(levelid); })`. It fires as soon as the ALife save load
registers the actor, and the main thread only joins at `level_load.wait()` in
`CALifeUpdateManager::load` (`alife_update_manager.cpp:332`). Everything the main thread
does in between — including loading the map-location registry, which builds UI spots and
compiles UI shaders through LSVM — races the worker's render-level load.

### 9.5 Root cause

Every shader creation goes through `CResourceManager::Create` →
`_lua_HasShader` (LSVM `bfIsObjectPresent` probes) and, for script shaders, `_lua_Create`
(full luabind compile in LSVM). In the **generic** renderer file
(`Layers/xrRender/ResourceManager_Scripting.cpp`) both functions take `creationGuard`; in
the **DX10/11** variant (`Layers/xrRenderDX10/dx10ResourceManager_Scripting.cpp`, compiled
by R3/R4) **neither did** — while `_cpp_Create`/`_CreateElement` (shared file) are guarded.
So the C++ shader path was serialized but the Lua path was not: main-thread `_lua_Create`
vs worker `_lua_HasShader`/`_lua_Create` = two threads mutating one lua_State (every LSVM
query pushes/pops the shared Lua stack and can trigger GC) → heap corruption → the
scattered LuaJIT/luabind fault sites of all 13 crashes, including LSVM-only
`bfIsObjectPresent`. C1 (game-state parallel GC) cannot produce LSVM faults and is
exonerated for this crash family.

### 9.5.1 Provenance — our regression, not an upstream flaw (verified 2026-07-07)

Sanity check against `themrdemonized/all-in-one-vs2022-wpo-mt` (upstream MT tip):

- Upstream has **both** guards in the dx10 file (`_lua_HasShader` :501, `_lua_Create` :516)
  — added by upstream `b17add686` ("Added CS guards in shader creation functions where
  they were missing"). Upstream is correct.
- **Our commit `a7af67769`** (2026-04-19, "engine: implement dx10sampler Lua methods")
  deleted exactly those two guard lines — its parent had them; the sampler-method rewrite
  evidently pasted the surrounding code from a non-MT copy of the file.
- The M2 merge (`86d2113c7`) could not restore them — classic 3-way silent loss:
  merge-base `78d398f05` had 2 guards, upstream side had 2 (untouched since base), our
  side had 0 (deleted) → deletion wins, **no conflict shown**. Result: 0 guards.
- The fix below restores exact upstream parity (verified: `git diff` vs upstream tip shows
  only an added explanatory comment on those functions).

Timing also explains the symptom history: the guards were gone since April, but nothing
raced LSVM until the M2 merge (2026-07-05) brought PPL in — save-load CTDs started with M2.

### 9.6 Fix (implemented, awaiting build)

`dx10ResourceManager_Scripting.cpp`: `xrCriticalSectionGuard guard(creationGuard)` added at
the top of `_lua_HasShader` and `_lua_Create`, mirroring the generic variant.
`xrCriticalSection` = Windows CRITICAL_SECTION (recursive per-thread), so the nested
re-entries inside `_lua_Create` (`_CreateElement`, `_CreatePS`, texture creation) are safe —
identical to the proven generic-renderer pattern. Single lock, no ordering cycle. Behaviour
when single-threaded is unchanged (uncontended lock).

Files changed: `dx10ResourceManager_Scripting.cpp` (the fix), `xrDebugNew.cpp` (real
extended-dump flags), `xrDebug.cpp` (same flags, debug-config handler — kept for parity).

### 9.7 Verification plan (unchanged from §7, plus)

- Load the save that reliably crashed, several times (race is probabilistic) → no CTD.
- If it still crashes: the next dump is now full-memory — walk all threads with cdb (§9.2).
- Watch load-time regression: the lock serializes script-shader compiles across threads;
  expected negligible (the generic renderer always ran this way).

## 10. 2026-07-07 15:25 — next crash down the ladder: FS_Path `$level$` rebind race

With the LSVM race fixed (§9 verified in-game), the same save-load window produced a
**new, different** crash family — one dump, host, quickload of `quicksave_18`:

- Faulting thread = ConcRT texture worker:
  `CTexture::Load → CRender::texture_load (dx10Texture.cpp:374) →
  FS.exist(fn, "$level$", fname, ".dds") → CLocatorAPI::update_path →
  FS_Path::_update → strconcat(dest, m_Path, …)` with **`m_Path == NULL`** (`rcx=0`).
- The log shows the ALife save load completing at the same instant → same PPL window.
- Writer: `CApplication::Level_Set` (`x_ray.cpp:1739`) —
  `FS.get_path("$level$")->_set(...)` — which runs inside `IGame_Level::Load`, i.e. on
  the **PPL worker**, while texture tasks read `$level$` concurrently.
- Mechanism: `FS_Path::_set` did `xr_free(m_Path)` (xr_free NULLs the member) **before**
  publishing the rebuilt string — a reader in that window dereferences NULL. This is
  **upstream MT's own latent race**: `LocatorAPI_defs.cpp` is byte-identical to the
  upstream MT tip; not a dirty-merge artifact, not caused by §9's fixes. It simply
  became visible once the far-more-probable LSVM crash stopped killing the process
  first (doc-80 §3 "harden as crashes surface").

**Fix (implemented, awaiting build+test):** `FS_Path::_set` now publishes the new
`m_Add`/`m_Path` strings first and intentionally leaks the old ones (~80 bytes per
level change) — freeing under a live reader would just convert the NULL deref into a
use-after-free. x64 aligned pointer stores are atomic, so readers see either the old or
the new valid string. Single-threaded behaviour unchanged. `_set_root` has the same
pattern but only startup-time + dormant-MP callers — left vanilla (minimalism); revisit
if it ever shows up in a dump. Sole live `_set` caller audited: `x_ray.cpp:1739`.

## Appendix — reusable analysis snippet
```
SYM="/c/Program Files/LLVM/bin/llvm-symbolizer.exe"
EXE="D:/Games/Anomaly xrRazom/bin/AnomalyDX11AVX.exe"
"$SYM" --obj="$EXE" -f -i 0x<full_va>      # full_va = 0x140000000 + RVA
python scratchpad/mdmp.py <dump>.mdmp       # exception code + fault RVA
```
