# Stage 0 — Profiling baseline & measurement harness

Status: not started. Blocks: all other stages.
Risk: none (measurement only, no behaviour change).

## Objective

Turn "chokes on NPC-heavy locations" into numbers: a reproducible scenario, a
per-frame cost breakdown, and a ranked list of serial Lua hotspots. Every later
stage cites this baseline; without it, Stage 1 targets are guesses.

## Why Optick — and how it's wired (verified 2026-07-03)

Optick is vendored (`src/3rd party/optick-git/`) and wired through
`xrCore/profiler.h`: `PROF_EVENT`/`START_PROFILE` compile to Optick zones only
when `XRCORE_PROFILER` is defined, which happens **only in the
`ProfiledDX11|x64` build configuration** (already supported:
`.\build.ps1 -Config ProfiledDX11`, maps to `AnomalyDX11.exe`; user triggers
the build per project rule). In all normal configs the macros compile to
nothing — so new zones added in Spike 0.2 are automatically zero-cost outside
the profiled build; no cvar gating needed. The feasibility doc's cost ranking
(§4) was static analysis — this stage validates it dynamically.

## Spikes

### Spike 0.1 — Reproducible NPC-heavy scenario

- Pick/build a save with a dense firefight (e.g. a warfare-style multi-squad
  engagement, target ≥40 online NPCs actively in combat). Store the save +
  setup instructions under `docs/plans/multithreading/assets/` (or document a
  console-spawn recipe if a save is too install-specific).
- Define the measurement window: 60 s of sustained combat, camera fixed.
- Record hardware + config fingerprint of the test machine.

Exit: anyone can reproduce the scenario and get frame times within ~10 % of the
reference run.

### Spike 0.2 — Instrument the AI tick

Add Optick zones (build-gated via `XRCORE_PROFILER`, see above) around:

- `CSheduler::Update` / `ProcessStep` — total + per-object-class buckets
  (`xrSheduler.cpp`).
- `CCustomMonster::shedule_Update` sub-phases (`CustomMonster.cpp:354`):
  `ProcessScripts`, `Exec_Visibility`, `Think()`/brain update, `memory().update`.
- The Lua entry points: binder tick (`script_binder_object_wrapper.cpp:85`),
  GOAP `execute` (`script_action_wrapper.cpp:37`), callback fires
  (`CScriptCallbackEx`), `CEnemyManager::useful` Lua predicate
  (`enemy_manager.cpp:98`).
- `ai().graph_engine().search` (A\* — count + duration histogram, since spikes
  matter more than averages).
- `CObjectSpace` raypick lock hold time (`xr_area_raypick.cpp` Lock
  Enter/Leave pairs) — contention baseline for Stages 4–5.

Exit: a captured Optick trace of the Spike-0.1 scenario with all zones present.

### Spike 0.3 — Baseline report

Produce `baseline_<date>.md` in this folder answering:

1. Frame-time breakdown: FrameMove vs render vs Present in the choke scenario.
2. Within FrameMove: % scheduler, % ObjectList Update, % ALife.
3. Within the NPC tick: % Lua (binder + GOAP + callbacks + useful) vs %
   perception vs % planner vs % pathfinding vs % memory. **This is the number
   that arbitrates the whole plan** — it validates or corrects feasibility §4's
   ranking and sets the Amdahl ceiling for every threading stage.
4. Scheduler-starvation evidence: `ProcessStep` budget-bail frequency, per-NPC
   actual update intervals vs `t_min=100/t_max=250` — quantifies the "AI
   responsiveness degrades" symptom (feasibility §3).
5. Top-10 individual Lua costs by inclusive time (feeds Stage 1 target list).
6. Cache-off A/B: re-run with `g_enemy_manager_useful_cache_time -1` (cvar
   exists in-tree, `console_commands.cpp:2661`) to measure the raw `useful`
   Lua predicate cost — a direct, free measurement of how much one caching
   win is worth on this scenario, calibrating expectations for Stage 1.1.

Exit: report reviewed; Stage 1 target list extracted from item 5.

## Non-goals

No fixes in this stage, however tempting. Findings go in the report; changes go
in their stage.
