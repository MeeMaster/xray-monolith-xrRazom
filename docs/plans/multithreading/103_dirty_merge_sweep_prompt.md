# 103 — Prompt: sweep for other silent upstream-MT regressions ("dirty merge smells")

Paste everything below the line into a fresh Claude Code (Fable) session in this repo.

---

Use a workflow to orchestrate this investigation, running the scan stages on cheaper
models (haiku for triage, sonnet for verification) — reserve your own reasoning for
scoping, dedup, and final synthesis. This is a read-only investigation: no source edits,
no builds, no commits. The only file you may write is the report doc named at the end.

## Background — the calibration case (already fixed, do NOT re-report)

This repo (`develop-gamma`) carries an upstream MT engine merged from
`themrdemonized/all-in-one-vs2022-wpo-mt` in merge commit `86d2113c7` (M2;
merge-base `78d398f055211b4243d78e297d33edd597bd8bde`, upstream parent `86d2113c7^2`).

Archetype found 2026-07-07: our commit `a7af67769` (2026-04) rewrote part of
`src/Layers/xrRenderDX10/dx10ResourceManager_Scripting.cpp` using a **non-MT copy of the
file as reference** and silently deleted two `xrCriticalSectionGuard guard(creationGuard);`
lines that upstream had added for thread safety (upstream commit `b17add686`). The M2
three-way merge preserved the deletion **without any conflict**: the merge-base had the
lines, upstream hadn't touched them since the base, our side had deleted them → deletion
wins silently. Result: two threads raced the renderer's LSVM `lua_State` during save load
→ heap corruption → host CTD (full forensics: `docs/plans/multithreading/102_*.md` §9).
The guards are already restored in the working tree — exclude this file's `_lua_HasShader`
/ `_lua_Create` guards from findings.

**Goal: find every OTHER instance of this class** — upstream-MT code (especially
thread-safety and defensive code) that our commits removed or clobbered and the merge
silently kept removed.

## Git mechanics every agent must use (read-only)

Fixed refs (resolve `THEIRS` to a hash once and pass it to agents):

```
BASE   = 78d398f055211b4243d78e297d33edd597bd8bde     # M2 merge-base
THEIRS = 86d2113c7^2                                  # upstream MT tip as merged
OURS   = develop-gamma                                # current branch (committed state)
```

Per-file recipe:
1. `git diff <THEIRS> <OURS> -- <file>` → collect **`-` lines** (content upstream has,
   we don't). Pure `+` lines (our additions) are out of scope unless they *replace* a
   deleted safety construct.
2. Signature check — was the lost line in the merge-base?
   `git show <BASE>:<file>` and search for the exact line.
   - In BASE and THEIRS, absent in OURS → **silent pre-merge deletion** (the archetype).
   - In THEIRS only (upstream added post-base), absent in OURS → merge should have brought
     it in; if missing, a post-merge commit of ours removed it — also report.
3. Attribution: `git log --oneline develop-gamma -S "<distinctive substring>" -- <file>`
   → identify the removing commit; read its message with `git show <hash> --stat` and the
   relevant hunk. Intentional xrRazom engine edits are almost always marked with an
   `// xrRazom` comment or gated behind `xrr_*` predicates — an unmarked, unmentioned
   deletion inside an otherwise-unrelated commit is the smell.

## Scope

File list: `git diff --name-only <THEIRS> <OURS> -- src/` then filter:
- **Include:** `src/xrEngine/`, `src/xrCore/`, `src/xrGame/` (minus `src/xrGame/xrRazom/`),
  `src/Layers/`, `src/xrPhysics/`, `src/xrCDB/`, `src/xrSound/`, `src/xrNetServer/`,
  `src/xrCPU_Pipe/`.
- **Exclude:** `src/xrGame/xrRazom/**` (our own subsystem), `docs/`, project files
  (`*.vcxproj*`, `*.sln`), and `src/3rd party/**` **except** luabind and luajit-2 (those
  two stay in scope — the crash family lives there).

Expect many differing files — most diffs are intentional xrRazom injections. That's what
the cheap triage pass is for.

## Suspicion heuristics

**High** — lost lines containing any of: `xrCriticalSection`, `Guard`, `Lock`, `mutex`,
`atomic`, `Enter()`/`Leave()`, `TryEnter`, `wait()`, `join`, `task`, `thread`,
`Interlocked`, `volatile`; removed null/validity checks (`if (!p) return`, `VERIFY`,
`R_ASSERT`, bounds checks); anything touching `lua_State`, `lua_gc`, GC steps, or the
LSVM; event/sequence registration (`seqFrame`, `seqRender`, `seqFrameMT`).

**Medium** — lost lines near MT cvars (`mt_*`, `psDeviceFlags`, `ppl`, `parallel`),
changed function signatures that dropped a synchronization parameter, deletions inside
files the MT branch's own history churned (check `git log --oneline <THEIRS> -- <file>`
for lock-related commit messages).

**Benign (drop):** whitespace/formatting, comment-only, luabind API modernization
(`return_reference_to<1>()` style), our `// xrRazom`-marked edits, pure additions,
encoding artifacts.

## Orchestration shape

- **Phase 1 — triage (haiku, effort low):** batch the file list ~8 files per agent. Each
  agent runs the per-file recipe steps 1–2 only and returns structured hunks:
  `{file, lost_lines, in_base: bool, category, suspicion: high|medium|benign, rationale}`.
  Use a schema; `.filter(Boolean)` the results.
- **Phase 2 — verify (sonnet, effort medium):** one agent per high/medium finding, running
  recipe step 3 plus an **adversarial pass**: try to prove the deletion was intentional
  (commit message says so, replacement mechanism exists, code is unreachable, xrRazom
  marker present). Only findings that survive refutation move on. Pipeline Phase 2 off
  Phase 1 per batch — no barrier needed except a final dedup.
- **Phase 3 — synthesis (you):** dedup (same lost construct can surface in several hunks),
  rank by blast radius (thread-safety > defensive checks > behavior drift), and write the
  report. If Phase 1 returns nothing suspicious at all, say so plainly — do not manufacture
  findings.

## Report

Write `docs/plans/multithreading/103_dirty_merge_sweep.md`. Per confirmed finding:

- `file:line` (ours) — lost construct, upstream content vs ours
- BASE state (silent pre-merge deletion vs post-merge removal)
- Removing commit hash + whether its message shows intent
- Concrete risk: what breaks, under what conditions (MT load? gameplay? co-op only?)
- Proposed restoration diff (**do not apply it**)

Separate section for behavior-drift findings (non-safety) — flag, don't propose fixes
(vanilla-alignment rule). End with a coverage statement: how many files scanned / skipped
and why, so silent truncation is visible.

## Constraints

- Read-only. User triggers all builds; nothing gets committed before in-game testing.
- Do not re-report the calibration case.
- If you find evidence of a *bad conflict resolution inside the merge commit itself*
  (`git show 86d2113c7 -- <file>` differing from both parents in a suspicious way),
  report it in its own section — that's a different failure mode than the archetype.
