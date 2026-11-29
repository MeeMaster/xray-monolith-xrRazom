# Profiling

Engine behaviour to know before you measure a frame, in vanilla X-Ray and in xrRazom: the engine's
built-in frame profiler and why its timers read 0, and how Optick registers threads in the profiled
build. Each fact names the file and function it describes, so you can re-check it against the tree.
**Vanilla** marks engine behaviour; **xrRazom** marks what this repo adds.

[threads-timing.md](threads-timing.md) covers which thread runs what in a frame;
[build-configs.md](build-configs.md) covers which configurations define what;
[rendering.md](rendering.md) covers visuals and the first-person camera. Where files live:
- `Stats.*` and `device.cpp` are in `src/xrEngine/`; `FTimer.h`, `profiler.h` and `xrCore.cpp` are in
  `src/xrCore/`; `ai/stalker/ai_stalker.cpp` and `CustomMonster.cpp` are in `src/xrGame/`.
- `net/` is under `src/xrGame/xrRazom/`.

## Contents

- [The frame profiler](#the-frame-profiler) — `rs_stats`, what it measures, why its timers read 0,
  extending it.
- [Optick threads in ProfiledDX11](#optick-threads-in-profileddx11) — why a pool thread registers
  once for its life, not per task.

## The frame profiler

**Vanilla: `rs_stats 1` turns on a full per-frame profiler.** The console command (or the ImGui debug
menu, File → Stats) shows the `CStats` overlay (`Device.Statistic`, `Stats.cpp`). It shows live:
- FPS, `EngineTOTAL`, `Sheduler`, `UpdateClient`, and the render split. `EngineTOTAL` covers only
  `ShaderBus::frame_latch` and `seqFrame` inside `CRenderDevice::FrameMove`: the render, the workers, the
  destroy queue and the join are outside it, so is `[xrr-frame] engineTOTAL=`;
- `aiThink: <ms>, <count>` — the real NPC think cost and how many NPCs thought this frame. It is fed
  from `CAI_Stalker`'s script and think update (`ai/stalker/ai_stalker.cpp`) and `CCustomMonster`'s
  (`CustomMonster.cpp`);
- the AI path, node and visibility timers.

`aiRange` is printed but never started, so it always reads 0.

**Vanilla: the timers read 0 unless the overlay is on.** `device.cpp` sets `g_bEnableStatGather` from
the `rsStatistic` flag every frame, and `CStatTimer::Begin` / `End` (`FTimer.h`) do nothing while it
is false. The overlay switch is the measurement switch. Two consequences:
- An always-on timer of your own must use its own `CTimerBase`, not `CStatTimer`.
- A `CStatTimer`'s `result` is smoothed: it jumps up and decays down. It has no history, minimum,
  maximum or percentile.

**Vanilla: extending the overlay needs no engine edit.** Derive from `pureStats`, add the object with
`Device.Statistic->seqStats.Add(this)`, and print lines with `OutNext` from `OnStats()`. They appear in
the overlay's right-hand column. Of the `TEST0`–`TEST3` timers only `TEST2` is free in the game build:
`TEST0` times the level's bullet events (the pair in `CPHWorld::OnFrame` is commented out), `TEST1` `CCustomMonster`, `TEST3` the
level's network code.

**xrRazom: frame history and stutter detection exist.** `net/xrr_perf_probe.cpp` keeps a frame-time
histogram and logs `[xrr-frame]` reports and `[xrr-stutter]` lines. Turn it on with the console
command `xrr_perf_probe 1`. A frame is a stutter when it exceeds the larger of `xrr_perf_stutter_ms`
and 2.5 × the rolling median frame time, or when it is more than 15 ms longer than the frame before
(`JUMP_MS`). A frame over 500 ms (`LOAD_FRAME_MS`) is a load stall, kept out of the window. It reads frame
time from `Device.dwTimeDelta`, not `fTimeDelta`, which is smoothed and hides spikes.

## Optick threads in ProfiledDX11

**Vanilla: the `PROF_*` macros (`src/xrCore/profiler.h`) reach Optick only where `XRCORE_PROFILER` is
defined.** That is `ProfiledDX11`, and the engine projects of `VerifiedDX11` (`xrRazom.vcxproj` defines it in
`ProfiledDX11` alone); elsewhere they compile to nothing. `engine.sln` builds xrPhysics as plain Release in
`ProfiledDX11`, so a capture has no zones from inside it. `PROF_THREAD` is a scoped
`Optick::ThreadScope`: it registers the thread and unregisters it when the scope ends.

**MT upstream registered task bodies per task**: `{ PROF_THREAD("X-Ray PPL Thread") }` in eight PPL
tasks, a scope that ends at once, and `PROF_THREAD("Secondary Task 1/1.1/2/3")` in the four
`EngineThreading.cpp` task functions, which `Device.secondary_tasks` runs on pool threads. In Optick 1.4
(`optick_core.cpp`) a per-task scope breaks a capture:
1. During a capture `Core::UnRegisterThread` only marks the record dead (`isAlive = false`). The
   thread's `Core::storage` still points at it, and `Event::Start` checks nothing but that pointer, so
   the thread keeps appending events.
2. On stop, `ThreadEntry::Activate(OFF)` skips dead records, so those pointers survive. `DumpFrames`
   then serializes buffers the workers are still appending to, with no lock between them.
3. `CleanupThreadsAndFibers` frees the dead records after the dump; the next event on that worker
   writes into freed memory.

Observed on `develop-mt`: one capture arrived intact, then 13 s later the game crashed in
`Optick::Event::Start` under `PreRenderThread`, on a freed "Secondary Task" record.

**xrRazom: a task body calls `PROF_WORKER_THREAD()`** (`xr_prof_worker_thread` in `xrCore.cpp`): one
`static thread_local` scope named "X-Ray Worker Thread", so each pool thread has one live record,
unregistered at thread exit. It skips the main thread, recorded at `xrCore::_initialize`, because a
`task_group::wait()` there can run a task inline. One pool thread runs every kind of task, so the task's
name is a `PROF_EVENT` on the timeline, not a thread name. `PROF_THREAD` stays for a thread whose whole
body is the scope (`thread_spawn` in `_math.cpp`, the logger).
