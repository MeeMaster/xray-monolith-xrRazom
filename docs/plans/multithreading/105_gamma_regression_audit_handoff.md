# Handoff prompt — upstream-fidelity audit & restoration (modded-exes → develop-gamma)

> **2026-07-08 — historical:** the AI-dullness bug this audit was motivated by is
> RESOLVED (see doc-108's §6). This audit's own restorations (§4, 3 hunks) were correct
> and are unrelated to the actual root cause — kept as the standing fidelity baseline
> per its own §7, not superseded.

Paste the block below into a fresh session. Self-contained.

---

## TASK

Audit **every deviation** between the modded-exes upstream we merged and the current
`develop-gamma` tree, and **restore upstream code wherever the deviation is not
justified**. The end state to certify, once and for all:

> **Original upstream code is preserved verbatim; the only differences are xrRazom
> additions.**

The pass criterion is strict, in the user's words: *any engine change without the
bridge is suspicious; the only pass is when it is very clearly made to support
proxies / co-op.*

This is deliberately NOT a bug hunt. There is a known unexplained AI-quality regression
on develop-gamma (doc-100 §9.5–§9.8: NPCs near a far-from-host peer are dumber; absent
on develop). Restoring upstream fidelity wholesale is the strategy: if the regression is
an accidental deviation, it dies without being individually diagnosed. (If the symptom
survives full restoration, fall back to doc-100 §9.8's runtime bisection notes:
`mt_scheduler 0` / `mt_schedulerRT 1` / `lua_parallel_gc 0` A/B — never yet tested.)

## REFS (verified hashes — from doc-103 §0)

```
BASE   = 78d398f055211b4243d78e297d33edd597bd8bde   (M2 merge-base)
THEIRS = 29181062f2ff7ba64db20d35afd39fa38024aa47   (upstream modded-exes MT tip, as merged)
OURS   = develop-gamma HEAD (current — includes post-M2 fixes)
```

Diff of record: `git diff THEIRS OURS -- src/` (NOT BASE..OURS — upstream's own delta
from BASE is wanted content). Use BASE only for three-way attribution of a disputed hunk.

## SCOPE

`src/` minus `src/xrGame/xrRazom/**` (ours by definition). Include: xrEngine, xrCore,
xrGame (non-xrRazom), Layers/**, xrPhysics, xrCDB, xrSound, xrNetServer, xrCPU_Pipe,
xrServerEntities, luabind, luajit build scripts. Exclude: docs, gamedata, project files
(list .vcxproj changes separately — additions of xrRazom files are fine, anything else
is suspect). Doc-103 measured the shape: 316 raw changed files, ~161 code-relevant, 72
with `-`-side losses. This audit covers ALL hunks, not just losses.

## CLASSIFICATION — every hunk lands in exactly one bucket

1. **PURE-ADD (pass):** only `+` lines; guarded by `xrr_*` predicates / includes
   `xrr_engine_bridge.h` (or a documented decl-only boot header like device.cpp's
   xrr_steam include) / commented as xrRazom. Verify the vanilla path is byte-identical
   when no session is active (guard polarity!).
2. **INLINE CO-OP EDIT (pass, listed):** upstream lines modified, but intent is
   unambiguously proxy/co-op: `xrr` marker comment, or `git log -S` attributes it to an
   xrRazom-prefixed commit whose message explains it. If it changes SOLO behavior (not
   gated on session/mirror/dummy predicates) → downgrade to bucket 4 unless the commit
   message explicitly accepts that.
3. **POST-MERGE HOTFIX (pass, listed):** attributed to a post-M2 commit with a clear
   fix message that RESTORES upstream or fixes a proven crash — e.g. `a510199b6` (LSVM
   creationGuard restore), `7bdc80889` (restore 4 upstream features lost in dx10sampler
   rewrite), `8c21404f6` (FS_Path race). Do not revert these.
4. **UNEXPLAINED DEVIATION (fail → restore):** upstream content changed or deleted with
   no xrRazom marker and no co-op rationale. Includes: pre-merge "reference-copy
   rewrites" (the a7af67769 archetype), stray edits, half-merged hunks, deletions the
   three-way merge silently kept. **Deliverable: a restoration diff back to the THEIRS
   version, with any entangled xrRazom additions re-applied on top.**
5. **COMMENT-STATE FLIP (fail by default → restore):** code that upstream keeps
   COMMENTED OUT but is ACTIVE in ours — or upstream-active code we commented out.
   These are semantic toggles disguised as comment noise (`#define`s, disabled calls,
   whole blocks — the `//#define OPTIMIZE_CALCULATE_BONES` class). Treat exactly like a
   code change: pass ONLY with a strong, attributable co-op/proxy or documented-hotfix
   reason (buckets 2/3); otherwise restore upstream's comment state. The extractor must
   detect these explicitly — pairs of `-`/`+` lines differing only by leading `//` /
   `/* */`, and any diff touching a line that contains `#define`, a call, or a
   statement behind comment markers. Do NOT let whitespace filtering or "comment-only"
   heuristics swallow them.
6. **NOISE (ignore, counted):** whitespace/encoding or pure comment-TEXT wording
   changes (`git diff -w` empty, or prose-only comment edits). Exception: a DELETED
   upstream comment that documents an invariant (threading, ordering, "don't do X")
   gets listed — losing the warning is how the next dirty merge happens.

## METHOD (learn from doc-103's execution)

1. **Deterministic extraction first, agents second.** Doc-103's haiku triage
   under-reported badly and was discarded; its deterministic re-extraction worked.
   Generate the per-file hunk inventory mechanically (`git diff THEIRS OURS -- <file>`
   per file; `--numstat` + `-w` to pre-filter noise), THEN use capable agents only for
   per-hunk classification judgment, with the bucket rubric verbatim in the prompt.
   Run a SEPARATE mechanical pass for bucket-5 comment-state flips BEFORE the `-w`
   noise filter (it hides them): scan raw diff for `-`/`+` line pairs equal after
   stripping comment markers, and for any `#define`/statement whose commented-ness
   differs between THEIRS and OURS.
2. **Attribution is mandatory for buckets 2–4:** `git log -S"<lost/changed line>" --all`
   and `git show <merge> --cc` for conflict-resolution hunks. A hunk nobody can
   attribute is bucket 4 by default — restoration is the safe direction.
3. **Adversarial pass on every bucket-4 candidate before restoring:** does restoring it
   break an xrRazom feature stacked on top? Check `xrRazom/gamedata/scripts/xrr_patch_*`
   and the xrr bridge for dependencies on the deviated behavior.
4. **Verify-compiled-in rule (doc-103 §8 lesson):** when a deviation is claimed to have
   runtime impact, confirm the code is inside active `#ifdef`s and enabled defaults —
   and conversely, don't skip restoring a deviation just because it's currently dead
   (dead deviations still violate the fidelity invariant; restore them too, cheaply).
5. **Restoration output:** one commit per file or per theme, each message naming the
   THEIRS hash and what was restored, cherry-pickable, NO functional xrRazom changes
   mixed in. Stage → user builds and tests co-op + solo smoke → then commit (repo rule:
   no commit before in-game test).
6. **Final certification:** after restorations, re-run the full diff and publish the
   residual as a table — every remaining hunk must cite bucket 1/2/3 with its guard or
   commit attribution. That table becomes the standing fidelity baseline for the next
   merge (doc-103 §8 process rule).

## KNOWN CONTEXT (do not re-derive)

- Doc-103: category-(a) loss sweep (keyword-filtered: locks/guards/VERIFY) is DONE and
  clean — but it only examined `-`-side lines matching a keyword list plus multi-line
  losses; it did NOT certify all hunks. This audit strictly supersedes it.
- Doc-104: inventory of actor/camera-anchored vanilla behavior (conversion backlog) —
  not deviations, out of scope here.
- The dullness regression (doc-100 §9.5–§9.8): motivating symptom; absent on develop.
  If a bucket-4 restoration plausibly touches AI behavior, flag it as a regression
  candidate for the user's next in-game test.
- Working tree currently carries uncommitted xrRazom instruments and staged fixes
  (crowdbg probes, step_manager peer audibility, SkeletonRigid peer exemption inside the
  dead OPTIMIZE_CALCULATE_BONES block — KEEP, user decision). Audit against HEAD; keep
  the working tree intact.

## CONSTRAINTS

- User triggers builds (never run build.ps1 unless told). No commits before in-game
  verification. Restoration commits must be separate from any xrRazom feature work.
- Read CLAUDE.md + MEMORY.md first. Multi-agent orchestration is expected for the
  per-hunk classification (user-authorized for this audit); keep the deterministic
  extraction in the main session.
