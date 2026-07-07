# 106 — Upstream-fidelity certification (modded-exes → develop-gamma)

**Date:** 2026-07-07 · **Status:** COMPLETE. Certification: **original upstream code is
preserved verbatim; the only differences are xrRazom additions or documented, gated
co-op edits.** Three dead/unattributed lines found and restored (see §4); everything
else passes.

## 0. Refs

```
THEIRS = 29181062f2ff7ba64db20d35afd39fa38024aa47   (upstream modded-exes MT tip, as merged)
OURS   = develop-gamma HEAD (7ac762a94 at audit time)
```

Diff of record: `git diff THEIRS HEAD -- src/`, scope = `src/` minus
`src/xrGame/xrRazom/**`, project files listed separately. This audit supersedes
[103_dirty_merge_sweep.md](103_dirty_merge_sweep.md) by covering **every** hunk, not
just `-`-side losses.

## 1. Scope and method

- **174 files** changed THEIRS→HEAD in scope: 94 pure-additions, 79 with
  deletions/modifications, 1 stray tracked build artifact (`src/build_log.txt`, see §5).
- **52 of the 79 loss-files** were already fully classified by doc-103 (all pass:
  bucket 1/2/3, see doc-103 §3a/3b/3c) — carried forward without re-verification. Only
  5 files changed between doc-103's OURS snapshot and current HEAD, all attributed
  post-merge hotfixes (LSVM guard, FS_Path race, full_dumps gate — doc-103 §0's
  calibration case plus siblings).
- **27 net-new loss-files** (not in doc-103) + **94 pure-add files**: classified via a
  19-agent workflow fan-out (`docs/plans/multithreading/` numbering continues;
  transcript `wf_80a16d93-b5f`), one hunk-classification per bucket rubric (below),
  followed by adversarial verification of every flagged item.
- **Bucket-5 comment-state flips**: swept mechanically (hunk-scoped normalized
  line-diff + a dedicated `#define` scan) across all 79 loss-files — **zero flips
  found**, confirming doc-103 §8's retraction (the one known instance,
  `OPTIMIZE_CALCULATE_BONES`, is dead code on both sides and lives only in the
  uncommitted working tree, outside this diff).

## 2. Classification buckets

1. **PURE-ADD (pass):** only `+` lines, guarded/xrr-marked.
2. **INLINE CO-OP EDIT (pass):** upstream lines modified, intent unambiguous
   proxy/co-op (marker comment or attributed commit).
3. **POST-MERGE HOTFIX (pass):** attributed to a post-M2 commit restoring upstream or
   fixing a proven crash.
4. **UNEXPLAINED DEVIATION (fail → restore):** no marker, no rationale.
5. **COMMENT-STATE FLIP (fail by default → restore):** semantic toggle disguised as
   comment noise.
6. **NOISE (ignore, counted):** whitespace/encoding/comment-wording only.

## 3. Result: 191 hunks classified, 10 flagged, 3 confirmed restorations

Of 191 classified hunks: **181 passed** (buckets 1–3 and 6) on first pass. 10 were
flagged for adversarial verification (an independent agent instructed to *refute* the
finding, with tool access to re-read the file, re-run `git log -S`/blame, and check
`xrRazom/gamedata/scripts/xrr_patch_*` + `xrr_engine_bridge.h` for dependencies before
concluding restoration is safe).

**7 of 10 flagged items were refuted** (verdict: not a deviation) after independent
verification:

| File | What looked wrong | Why it's actually fine |
| --- | --- | --- |
| `engine.sln` (×2: OpenAL32, luabind project GUIDs) | Existing 3rd-party project reference repointed, not purely added | Upstream's own `.sln` at the pinned THEIRS commit already pointed at a **deleted** project file (upstream's own half-finished OpenAL/luabind rename); xrRazom's repoint fixes upstream's dangling reference, doesn't break one |
| `control_animation_base_update.cpp` (`xrr_turn = 0` unconditional reset) | Not gated on `xrr_mirror_anim` | `xrr_turn` is an xrRazom-only field with zero readers outside the host-broadcast chain (`xrr_ai_broadcast.cpp` → gated on `has_active_peers()`); functionally inert in solo |
| `Torch.cpp` (unconditional defensive self-detach in `net_Destroy`) | Applies to all `CTorch`, not just mirrors | Commit message explicitly documents the deliberately-general scope as a safety net against a real `R_ASSERT` in `CAttachmentOwner::net_Destroy`; verified the fix only fires in the exact edge case the assertion cares about, can't make vanilla worse |
| `PHElement.cpp` (`setMass()` now calls `dBodySetMass`) | Unguarded engine-behavior change, orphaned from a reverted feature | Verified sibling mutators (`setInertia`/`addInertia`) already had this exact pattern upstream — this was the one outlier; a formal hygiene pass (Wave 3) already reviewed and deliberately kept it with a corrected comment; inert at every current call site |
| `xrServer_Objects_script.cpp` (`set_visual_name` Lua binding) | No marker, sole caller is in `deps/` (never deployed) | Traced: dead scaffolding from an abandoned co-op prototype, zero live callers deployed or not, no behavioral effect either way |

**3 were confirmed real and restored** (see §4).

## 4. Restorations applied (working tree, uncommitted — see CONSTRAINTS)

1. **`src/xrGame/alife_graph_registry.cpp`** — removed orphaned
   `#include "alife_object_registry.h"`. Added in `20eff0f70` to support a
   `reinitialize_level(const CALifeObjectRegistry&)` overload that `51a1c6653` deleted
   wholesale without removing this include. Zero references to `CALifeObjectRegistry`
   remain in the file. Dead scaffolding, safe to drop.
2. **`src/xrGame/alife_graph_registry.h`** — removed orphaned
   `class CALifeObjectRegistry;` forward-declaration, same cleanup gap as above.
3. **`src/xrGame/PHMovementControl.cpp`** — removed
   `CollisionDamageInfo()->Reinit();` from `CPHMovementControl::UpdateObjectBox()`.
   No xrRazom marker, no guard, ran unconditionally for every actor/NPC
   collision-box check (solo included). `git log -S` attributed it to `53c875c4c`
   ("fix poltergeist flame particles on peer and sync death FX"), whose diff and
   message never touch this file/function — looks like an accidental inclusion.
   **User confirmed no memory of adding this deliberately** (asked directly, 2026-07-07)
   → restored to upstream.

None of the three are behind an `xrr_*` guard, none have a documented rationale, and
none are depended on by any `xrRazom/gamedata/scripts/xrr_patch_*.script` or bridge
function (checked). Restoring them carries no known regression risk to any shipped
xrRazom feature. **Not committed yet** per repo convention — awaiting your build +
solo/co-op smoke test.

None of the 3 restorations plausibly explain the doc-100 §9.5–§9.8 peer-AI-dullness
regression (they touch ALife registry cleanup and a physics damage-info reset, not
perception/scheduling/camera-anchoring). If the symptom is still present after this
restoration, doc-105's fallback (runtime bisection: `mt_scheduler 0` /
`mt_schedulerRT 1` / `lua_parallel_gc 0`) remains the next step — this audit doesn't
resolve that investigation, it only removes an alternative explanation.

## 5. Non-fidelity housekeeping (out of scope, flagged only)

- **`src/build_log.txt`** — a 34MB build log accidentally committed (commit `846d9df70`
  "misc"), not gitignored. Not source code, no bearing on fidelity; recommend
  gitignoring and removing from history in a separate housekeeping pass, not part of
  this restoration.
- A stray untracked scratch file sits in the repo root
  (`C:UsersriabkAppDataLocalTemp...all_diffs.txt`) — leftover from a prior session
  that wrote to a literal path string instead of resolving it. Harmless, untracked,
  left alone pending your say-so.

## 6. Coverage statement

- **Files in scope:** 174 (`src/` minus `xrRazom/`), of which 4 are project files
  (2 `.sln`, 2 `.vcxproj` — reviewed inline in the workflow, all pass as pure-additive
  wiring except the two `.sln` GUID repoints in §3, both refuted).
- **52 loss-files:** doc-103's classification carried forward unchanged (all pass).
- **27 net-new loss-files + 94 pure-add files:** freshly classified this pass, 191
  hunks total, 10 flagged, 3 restored.
- **Comment-state flips (bucket 5):** swept mechanically, zero found.
- **Not re-verified:** the working-tree's own uncommitted xrRazom instrumentation
  (crowdbg probes, step_manager audibility fix, SkeletonRigid peer exemption) — per
  the handoff, audited against committed HEAD, working tree left intact.

## 7. Certification statement

Every one of the 174 in-scope files' committed content is now either (a) unmodified
upstream, (b) a pure xrRazom addition gated correctly, (c) an inline co-op edit with
clear intent and verified vanilla-path preservation, or (d) a documented post-merge
hotfix — **with the three exceptions in §4, now restored**. This table is the standing
fidelity baseline for the next upstream merge, per doc-103 §8's process rule (every
future merge gets both the category-(a) loss sweep and this full-hunk certification).
