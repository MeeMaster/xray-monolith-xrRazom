# Handoff prompt — upstream MT-delta AI-quality investigation (modded-exes normal → MT)

> **2026-07-08 — RESOLVED, see doc-108 §6.** This handoff's premise (cause lives in
> upstream's own MT diff) was correct, but the specific candidate it led to
> (ALife-switch/squad-pointer race, doc-108 §3) was falsified in-game. The actual root
> cause — `EngineThreading.cpp`'s `CalculateBonesThread`, host-camera-only bone query
> with zero peer-awareness — was found the following session by re-reading "bound to
> actor" literally after six threading/cadence candidates were exhausted. Kept for the
> record; the method (deterministic diff keyword sweep + multi-agent triage) is reusable
> for future upstream-merge regressions even though this specific candidate wasn't it.

Paste the block below into a fresh session. Self-contained.

---

## TASK

Find what upstream's own MT branch changed — relative to their own non-MT branch,
**not** relative to anything xrRazom did — that could explain the still-open
peer-far NPC dullness regression (`docs/plans/multithreading/100_peer_bubble_starvation_diagnosis.md`
§9, memory `bug_peer_ai_dull_is_perception_not_scheduler`). doc-106 just certified
that xrRazom's own delta on top of upstream-MT is clean (three unrelated dead-code
items restored, none explain the bug) — so if the cause is code-level at all, it has
to live in upstream's MT refactor itself, inherited by us verbatim. This is a
**code-archaeology / candidate-ranking investigation, not a restoration** — we don't
own this delta, so the deliverable is a ranked list of suspects plus, for the winner,
a proposed xrRazom-side guard (same shape as the already-shipped step_manager
footstep fix or the shelved SkeletonRigid bones-LOD exemption), not a revert.

## GROUND TRUTH — do not re-derive

- Symptom: NPCs near a far-from-host peer behave "dumber/slower/simpler" — established
  as **host-camera-anchored, not proxy-specific** (doc-100 Test 1: NPC-vs-NPC combat
  near a far peer is ALSO dull, with no proxy/player involved at all). Think-rate ladder
  exonerated (§9.2 verdict), wire/broadcast exonerated (§9.3(b)/Test 2 — periodic
  low-rate broadcast produces a different artifact, teleporting, not this), proxy
  aim-target-resolve fix shipped but insufficient (`7ac762a94`) since body motion still
  rides the wire and combat sight is object-typed only while visible.
- doc-105/106 (upstream-fidelity restoration): certified develop-gamma faithfully
  preserves the upstream MT tip. Only 3 unattributed deviations existed (2 dead ALife
  registry includes, 1 unguarded physics-damage-info reset) — none touch
  perception/scheduling/camera-anchoring. **This rules out "our own accidental
  deviation" as the explanation.**
- doc-103 §8 already flagged the right *shape* of hypothesis but only swept it
  partially: "category (b) — adopted upstream features whose single-viewer assumption
  co-op invalidates." It scoped a candidate grep (`vCameraPosition|CalcSSA|
  GetPerceivedDist|ViewBase|listener_position|OPTIMIZE_CALCULATE|IK_CALC`) across
  ~63 added lines / ~25–30 files, all render-output by inspection except
  `SkeletonRigid.cpp`'s bones-LOD (found, then RETRACTED as dead code — see
  memory). **That sweep was scoped to `xrr_engine_bridge.h`-visible surface bias and
  a render-centric keyword list — it was never re-run against the FULL upstream MT
  diff, and never included AI-decision keywords (perception/memory/danger/enemy
  selection) or thread-affinity race patterns.** This investigation is that missing
  sweep, widened and run properly.
- doc-94 (`mt_coop_attention_items.md`) A1: GAMMA ships with MT defaults ON
  (`mt_scheduler=1`, `mt_calc_bones=1`, `mt_alife` etc. all enabled) — so "is it
  compiled in" is mostly moot; the live question is "is it enabled by default and
  reached." A2 already flags that `CALifeUpdateManager::update` (switch online/offline,
  spawn/release) runs on a worker thread during render whenever `mt_alife` is on
  (default), concurrent with everything else — a **second, structurally different**
  hypothesis class from "single-viewer LOD math": a **race/ordering bug** in shared
  AI/perception state that only manifests with two independently-moving observers
  (host actor + peer bubble) hitting the same worker-mutated structures across frames.
- docs 80/93/94/95/97/98 already inventoried the MT frame pipeline and did
  thread-affinity audits **for xrRazom hook safety** (not AI-quality). Re-read them
  through the AI-quality lens instead of re-deriving "how MT executes" — e.g. doc-95's
  worker-side hook audit, doc-97's scheduler-cadence rebaseline, and doc-98's runtime
  cvar divergence are all candidate-relevant without new investigation.

## REFS (verified this session)

```
MODDED_NORMAL = 78d398f055211b4243d78e297d33edd597bd8bde   (tip of themrdemonized/all-in-one-vs2022-wpo — "BASE" in docs 103/105/106)
MODDED_MT     = 1c215b6e4e50121bdad4277818740a45a3017319   (tip of themrdemonized/all-in-one-vs2022-wpo-mt, immediately pre-catchup — 1st parent of THEIRS)
```

`MODDED_MT` and `MODDED_NORMAL` are the two parents of the merge commit
`29181062f2ff7ba64db20d35afd39fa38024aa47` ("THEIRS" in docs 105/106) — confirmed via
`git log -1 --format='%P'` and `git merge-base --is-ancestor` against both
`themrdemonized/all-in-one-vs2022-wpo` and `themrdemonized/all-in-one-vs2022-wpo-mt`.
Diff of record: `git diff MODDED_NORMAL MODDED_MT -- src/` — **1006 files changed,
+25747/−26232** (verified). This entirely predates xrRazom (no `src/xrGame/xrRazom/`
exclusion needed — it doesn't exist yet at this point in history) and is 100%
upstream's own authorship — nothing here is ours to restore, only to understand and,
if it's the cause, guard against from our side.

## SCOPE

All of `src/` (no xrRazom exclusion needed, see above). 1006 files is too large for
per-hunk classification (doc-106's method) — this needs **keyword-driven triage**, not
exhaustive hunk review.

## METHOD

1. **Deterministic keyword extraction first** (main session, not agents — this is
   mechanical). Run `git diff MODDED_NORMAL MODDED_MT -- src/` and grep the `+`-side
   for two keyword families, expanding doc-103 §8's list:
   - **Camera/single-viewer family** (doc-103 §8's original list):
     `vCameraPosition|CalcSSA|GetPerceivedDist|ViewBase|listener_position|
     OPTIMIZE_CALCULATE|IK_CALC|frustum|LOD`
   - **AI-decision/perception family** (new — this is the gap doc-103 §8 left):
     `EnemyMan|see_enemy|visible_now|is_useful|danger|memory|Perceiv|Salience|
     feel_vision|feel_sound|feel_touch|ISpatial|spatial_move|enemy_manager|
     ALife.*[Vv]isibility|GetPerceivedDist`
   - **Thread-affinity/race family** (new — doc-94 A2's structurally different
     hypothesis): `seqParallel|mt_alife|mtALife|GameThread|secondary_tasks|
     PreRenderThread|CalculateBonesThread|xrCriticalSection|_lock|atomic`
   For each hit, note file + line + which family. Expect noise (render-only hits are
   common per doc-103 §8's own finding that most camera-keyword hits were pure
   render-output) — don't filter by keyword alone, that's step 2's job.
2. **Classify every candidate file by the doc-104 three-class model** (camera-anchored
   / actor-singleton-anchored / actor-type-anchored) PLUS a fourth class this
   investigation adds: **worker-thread shared-state race** (mutates or reads AI/spatial
   state from a worker without a lock that single-threaded execution made moot).
   For each: is it (a) enabled by default per doc-94/98's cvar defaults, (b) reached by
   a code path that actually executes for NPCs/monsters (not pure render/particle/sound
   output), (c) consistent with the established symptom profile (host-camera-anchored,
   affects decision/aim/turn quality, NOT wire-rate-explicable, NOT proxy-specific).
   Rank candidates; don't stop at the first plausible one — doc-100's history is full
   of plausible-looking candidates (bones LOD, wire rate, think ladder) that were each
   individually falsified, so cross-check each survivor against the concrete symptom
   evidence in doc-100 §9.2–§9.8 before promoting it.
3. **Multi-agent fan-out is appropriate here** (same authorization basis as doc-105/106
   — user has authorized multi-agent orchestration for this investigation family) for
   step 2's per-candidate classification once the keyword extraction has produced a
   manageable shortlist (expect on the order of doc-103 §8's own estimate, ~25–40
   files, possibly more once the AI-decision and race families are added) — but do the
   keyword extraction and file-list generation deterministically in the main session
   first, exactly as doc-106 did, and only hand judgment calls to agents.
4. **For the top-ranked candidate(s)**, do NOT propose a code fix yet. Report the
   mechanism clearly enough that the user can design a targeted in-game test (per the
   doc-100 pattern: seeded NPC-vs-NPC fight, host-near vs host-far capture, diff a
   specific measurable signal) to confirm causality before any patch is written —
   doc-100's history shows every prior "found it" moment needed a measured test before
   it survived scrutiny.
5. Cross-reference: does the winning candidate depend on `mt_alife`, `mt_calc_bones`,
   `mt_scheduler`, or `mt_schedulerRT` specifically? If so, the never-yet-run runtime
   bisection from doc-100 §9.8/§11 (`mt_scheduler 0` / `mt_schedulerRT 1` /
   `lua_parallel_gc 0` A/B) becomes a fast confirmation test — mention it as the
   verification path if relevant, but don't require the user to run it before you've
   named a specific mechanism.

## OPEN PARALLEL LEAD (do not duplicate, coordinate instead)

A brain-input probe is already staged uncommitted (crowdbg instrumentation logging
`vis/nyv/snd/hit/dgr/ene/act` per near-peer stalker, needs build + a seeded NPC-vs-NPC
capture — memory `bug_peer_ai_dull_is_perception_not_scheduler`, doc-100 §9.6). That is
a runtime/measurement approach; this handoff is a code-archaeology approach. They're
complementary — if the probe capture happens first and shows e.g. a vision (`vis`) or
sound (`snd`) collapse specifically, that should immediately narrow this investigation's
keyword search (vision → `feel_vision`/`ISpatial`/`Feel_Vision`; sound →
`feel_sound`/`SoundEvent`/`listener_position`). Check whether the probe has been run
before starting a from-scratch keyword sweep — if there's a fresher capture, lead with
its signal instead of the blind keyword list in §METHOD step 1.

## CONSTRAINTS

- User triggers builds (never run build.ps1 unless told). No commits before in-game
  verification, and this investigation shouldn't reach a commit at all — it should end
  in a report + a proposed test, matching doc-100/104/106's own pattern of "diagnose
  fully before touching code." Read CLAUDE.md + MEMORY.md first.
