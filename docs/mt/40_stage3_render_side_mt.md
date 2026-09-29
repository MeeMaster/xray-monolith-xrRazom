# Stage 3 — Render-side MT (selective upstream adoption)

Status: not started. Blocked by: Stage 2 complete.
Risk: medium (upstream-proven code, but a real port + soak effort).
Co-op: every piece cvar-gated and force-off in sessions (Spike 2.3 framework).

## Objective

Harvest the upstream xray-monolith MT branch's render/asset-side wins — the
"30–50 % if CPU-bound" half (feasibility §2.1) — without touching AI lifetime,
the scheduler, or Lua. This tree is the non-MT branch, so each piece is a
**port** (cherry-pick + adapt), not a flag flip.

> **Deep-dive follow-up:** the full code-level architecture review of the MT
> branch (frame topology, safety mechanisms, fragility assessment, port
> consequences) is in
> [`80_upstream_mt_architecture_review.md`](80_upstream_mt_architecture_review.md).
> Its §4 refines this stage's scope — read it before starting any piece.

## Upstream reconnaissance (verified 2026-07-03, blobless clone)

- Branch: `themrdemonized/all-in-one-vs2022-wpo-mt`, tip `29181062` — a merge
  of `all-in-one-vs2022-wpo` (`78d398f0`, same-day tip) into the MT line, so
  the branch is **actively kept in sync** with our base and the tree-vs-tree
  diff is the pure MT delta. Use tree diffs (`git diff-tree -r`), not commit
  archaeology — the branch has ~2000 commits.
- **Footprint: ~1014 changed files** (500 xrGame, 223 Layers/xrRender, 65
  xrEngine, 55 xrCore, 22 xrCDB, plus luabind-internal edits). This
  empirically confirms the feasibility doc's "substantial rebase tax."
- **Architecture is bigger than "helper jobs":** new `EngineThreading.h`
  declares dedicated named threads — `PreRenderThread`,
  `PreRenderPostTransformsThread`, `CalculateBonesThread`, and a **`GameThread`**
  — i.e. upstream split game update from render onto separate threads, plus
  new infra (`RingBuffer.h`, `xr_delegate.h`, `ParticlesAsyncManager`,
  `r__dsgraph_manager`, restructured sun/light render). Consequence: the
  per-piece cherry-pick assumed below will drag in shared scaffolding —
  expect piece 1 (loading) to be the most separable, and re-scope this stage
  if bones/particles turn out to be welded to the GameThread split.
- Cvar names upstream: `mt_Scheduler`, `mt_SchedulerRT`, `mt_calc_bones`,
  `mt_ph_commander`, `mt_TaskManager`, `mt_ui`, `mt_particles`.
- `CObjectSpace` was **restructured, not locked**: the shared `Lock`/`xrc`/
  `r_temp`/`r_spatial` fields (`// MT: dangerous`) are deleted outright;
  `ISpatial` moved to `intrusive_ptr` lifetime management (feeds Stage 2.2 and
  Stage 4).
- Investigation recipe (sandbox-friendly, ~200 KiB):
  `git clone --depth 1 --single-branch -b all-in-one-vs2022-wpo-mt
  --filter=blob:none --no-checkout <repo>` then targeted `git diff` per path
  (blobs lazy-fetch per file).

## Scope discipline (what is IN vs OUT)

IN (touches no AI state):

1. MT resource loading — textures, models, CFORM build (load-time only;
   lowest risk, biggest QoL: level-load times).
2. HOM occlusion tests on the worker.
3. Grass/detail rendering prep.
4. Rain/particles (needs the snapshot pattern — the disabled `if(0)` branch in
   `ParticlesObject.cpp:178` marks the known race; port upstream's resolution,
   don't re-derive it).
5. MT bone calculation (`mt_calc_bones`) — note upstream's repeated "lockup
   due to calculating bones in separate thread" fixes; port the *final* state
   of their code including all follow-up fixes, and pair with Stage-1.4 SSA
   culling if not already landed.
6. Idle-time parallel Lua GC — **no port needed: already in this tree and ON
   by default** (verified 2026-07-03: `psLua_ParallelGC = TRUE`,
   `device.cpp:211` steps `Device.LuaGC()` while `Device.isRendering`; plus
   the `mtLUA_GC` seqParallel path in `Level.cpp:1165`; README changelog:
   "Ported new GC procedure from MT branch"). The only open item is co-op
   policy: it is a timing-managed same-VM touch from another thread (luajit
   doc §1) — decide in Stage 2.3 whether to force `psLua_ParallelGC` off
   while a session is active, and note it has been running in all xrRazom
   testing to date without attributed incidents.

OUT (explicitly rejected for this stage, revisit only via Stage 4+):

- `mt_scheduler` split / `scheduler_batch_size` — puts Lua-ticking objects on
  a task group; collides with the single-VM wall and the xrRazom injection
  audit (feasibility §9.2).
- Feel/Vision MT — Stage 4's subject.
- `mt_level_call` (parallel `CreateTimeEvent`/`AddUniqueCall`) — touches Lua.

## Porting mechanics & upstreaming discipline (decided 2026-07-03)

**Port by final tree diff, never by cherry-picking commits.** The MT branch's
~2000 commits contain dead ends, reverts, and fix-of-fix chains; the end
state already folds in every crash fix. Per piece:

```
git diff wpo-base mt-tip -- <piece files> > piece.patch
git apply -3 piece.patch        # on the spike branch off develop
```

The 75-file xrRazom↔MT overlap is an aggregate number — per piece the
conflict surface is a handful of files (texture loading touches
`ResourceManager*`, which xrRazom doesn't modify at all; HOM is two files).

**Keep the history separable for upstream contribution.** If we ever PR our
improvements back to `themrdemonized/xray-monolith`, the PR is built by
applying our fix commits onto *their* MT tip — so the import method is
irrelevant to them, but commit hygiene on our side is everything:

1. **Port commits** — pure import of upstream code, no local changes,
   message citing the source: "ported from
   themrdemonized/all-in-one-vs2022-wpo-mt @ 29181062, files …". This is
   attribution + rebase bookkeeping in one.
2. **Fix commits on top** — the upstream-worthy improvements (the `lua_pcall`
   owner-thread assertion, atomic `isRendering`/`LuaGCDone`, bone-data
   guarding, …) as separate commits touching only the ported subsystem, with
   **no xrRazom-specific code mixed in**.
3. **xrRazom integration commits** — `xrr_mt_allowed` gating, session
   force-off, injection-audit adjustments — kept apart from both.

An upstream PR then = branch from their MT tip + apply category-2 commits
(they apply nearly clean, since the ported files started as their files).
The failure mode to avoid: entangling fixes with port-conflict resolutions or
xrRazom guards, which would force hand-extraction later. Note the fixes we
must write anyway (per the review doc §4) address exactly the branch's
documented crash class — the natural contribution loop.

## Method, per piece

1. Locate the piece in the upstream MT branch — the `themrdemonized` remote
   is already configured in this repo (`git fetch themrdemonized`, then find
   the MT/MT-TEST branch); record the upstream commit hash(es) in this file
   (rebase bookkeeping, overview rule 6).
2. Port with its **full known-issue fix trail** (the upstream changelog is a
   pre-paid QA report — feasibility §2.2 catalogues it; don't port a piece
   without its follow-up crash fixes).
3. Gate behind its cvar via `xrr_mt_allowed`.
4. Soak: level loads, save/load cycles (upstream's #1 instability was
   load/save), extended play, then a co-op session with the gate confirming
   force-off.
5. Measure with the Stage-0 harness — general-play scene AND the NPC-choke
   scene (expect the latter to barely move; that's per-design, not failure).

## Suggested order (refined by code inspection, 2026-07-03)

Loading (1) → HOM (2) → grass (3) → particles (4) → bones (5) last; Lua GC
(6) needs no port. Separability verified at code level:

- **Texture loading is fully self-contained**: its own dedicated
  `textures_load_tasks` task group + a `creationGuard` critical section in
  `ResourceManager_Resources.cpp` — needs only the `xr_task_group` typedef,
  none of the frame-thread scaffold. Confirmed cheapest entry point. (CFORM
  MT build was not located in `xrCDB.cpp` — find where it actually lives
  before counting it as part of piece 1.)
- **HOM is the best-engineered corner of the branch**: proper
  `std::atomic` acquire/release on `MT_frame_rendered` (fixing the base
  tree's `volatile u32`), a critical-section render guard, gated behind
  `R2FLAG_EXP_MT_CALC`, and hooked only via `seqParallelRender` — needs the
  `PreRenderPostTransformsThread` dispatch but nothing else. Second-cheapest.
- **Bones is the worst** (review doc §3.3) — mutates sector state and bone
  data from a worker with no guard; deliberately last.

## Exit review

Per-piece FPS deltas recorded; crash-free soak; co-op force-off verified.
Decide whether Stage 4 is wanted at all: it needs a profiled case where
perception (not Lua) is the remaining hot item — Stage 0 item 3 answers this.
