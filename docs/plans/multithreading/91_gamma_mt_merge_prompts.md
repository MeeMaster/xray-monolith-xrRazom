# GAMMA MT merge — staged Claude Code prompts

Companion to [`90_gamma_mt_merge_strategy.md`](90_gamma_mt_merge_strategy.md).
One prompt per session, in order. Each stage ends with in-game verification by
the user before its merge commit — do not chain stages in one session.

Facts revalidated 2026-07-04: fork point `591b6f2b`; MT delta adds 32 new
`src/` files (incl. `src/xrEngine/EngineThreading.cpp`); both merge ranges
touch many `.vcxproj`/`.filters` + luabind; latest tag `2026.6.28` (GAMMA
ships `2026.5.15` — we target latest, decided in 90 §8).

Topology (revised 2026-07-04): M1 = `wpo` catch-up **into `develop`** first;
`develop-gamma` is then created from the updated `develop` and carries only
the MT delta (M2).

Progress: Stage 0 ✅ completed 2026-07-04. Next: Stage 1 (M1).

---

## Stage 0 — Preflight & conflict inventory (read-only)

```
Read docs/plans/multithreading/90_gamma_mt_merge_strategy.md (the plan) and
docs/plans/multithreading/80_upstream_mt_architecture_review.md §1+appendix
(upstream MT layout). We are preparing the staged merge described there.
This session is READ-ONLY with respect to source: no source edits, no merges,
no branch creation.

1. Confirm a clean working tree on develop (tip should be 8d7abee3 or newer).
   If dirty, stop and list what's uncommitted.
2. git fetch themrdemonized (remote already configured). Record the latest
   release tag (git ls-remote --tags themrdemonized | sort -V) — that tag is
   the M2 target.
3. Dry-run both merges without touching the worktree:
   git merge-tree --write-tree develop themrdemonized/all-in-one-vs2022-wpo
   git merge-tree --write-tree develop <latest-tag>
   From the output build the real hunk-level conflict inventories (the
   file-level estimates in doc 90 §2 are 39 and 92 files).
4. For every conflicted file, enumerate OUR insertions:
   git diff 591b6f2b develop -- <file>, and classify each hunk:
   (a) guarded xrr block / xrr_engine_bridge.h call site → resolution will be
   "take theirs, re-insert block"; (b) anything else → flag for manual review.
5. Write the inventory to docs/plans/multithreading/92_merge_conflict_map.md:
   two sections (M1, M2), per file: conflict summary, our hunks, planned
   resolution, risk flag. Also list the MT delta's 32 new src/ files
   (git diff --name-only --diff-filter=A themrdemonized/all-in-one-vs2022-wpo
   <latest-tag> -- src/) and which .vcxproj each must be added to.
6. Report: total files needing manual (non-mechanical) resolution for M1 and
   M2 separately, and any file where our edit is NOT a clean guarded block.

Do not build. Do not commit anything except the new 92_* doc (ask first).
```

## Stage 1 — M1: catch-up merge of `wpo` into `develop`

```
Read docs/plans/multithreading/90_gamma_mt_merge_strategy.md §3–5 and
docs/plans/multithreading/92_merge_conflict_map.md §M1 (conflict inventory
from Stage 0). Execute merge M1:

1. git switch -c merge/wpo-catchup develop
2. git merge themrdemonized/all-in-one-vs2022-wpo   (do NOT commit yet)
3. Resolve conflicts per the M1 inventory. Rules:
   - Our engine edits are guarded xrr blocks / xrr_engine_bridge.h call
     sites: take their version of surrounding code, re-insert our block
     exactly, preserving their refactors around it. The baseline (xrRazom
     inactive) code path must remain byte-identical to THEIR side.
   - luabind / .vcxproj / .filters / .sln: take theirs, then re-verify
     xrRazom.vcxproj is still referenced by engine.sln and that
     src/xrGame/xrRazom/** file lists are intact.
   - Anything flagged "manual review" in the inventory: show me the
     resolution diff before staging it.
4. After resolution: git diff --stat against both parents; sanity-check that
   no file under src/xrGame/xrRazom/ or xrRazom/gamedata/ was changed by the
   merge (their side never touches those paths).
5. Stop. I build with .\build.ps1 and smoke-test (solo + host/peer session)
   myself. Only after I confirm in-game do you commit the merge, message:
   "merge(upstream): catch up all-in-one-vs2022-wpo to <sha> (M1, doc 90)",
   then: git switch develop && git merge --ff-only merge/wpo-catchup

Never run build.ps1 or MSBuild yourself. If a conflict resolution is
ambiguous, stop and ask — do not guess.
```

## Stage 2 — M2: MT merge (latest tag) on new `develop-gamma`

```
Prereq: M1 merged into develop and verified in-game. Read
docs/plans/multithreading/90_gamma_mt_merge_strategy.md §5–6,
92_merge_conflict_map.md §M2, and ALL of
docs/plans/multithreading/80_upstream_mt_architecture_review.md — it maps the
MT branch's frame orchestration, thread bodies, and fragile spots; you need
it to resolve device.cpp / xrSheduler.cpp / xr_object_list.cpp / Level.cpp.

1. git switch -c develop-gamma develop   (develop already contains M1)
   git merge <latest-tag>   (recorded in Stage 0; do NOT commit yet)
   Note: since M1 landed after Stage 0, refresh the M2 inventory first:
   git merge-tree --write-tree develop <latest-tag> — conflicts already
   resolved by M1 will have dropped out; update 92_merge_conflict_map.md §M2.
2. Resolve per the M2 inventory, same rules as Stage 1. Extra care:
   - device.cpp / xrSheduler.cpp / xr_object_list.cpp / Level.cpp /
     GamePersistent.cpp are restructured (doc 80 §1 + appendix). Take their
     structure wholesale; re-locate our xrr call sites into the equivalent
     position in the new flow (e.g. anything we hooked in Level/object update
     must stay on the MAIN thread sequence, not migrate into
     UpdateDeferred/GameThread). Flag every such relocation to me explicitly.
   - CustomMonster.cpp: their feel_vision fan-out + our xrr_is_mirror_npc
     guards coexist — keep both, ours on the serial path.
3. Build system: ensure the 32 new src/ files (list in 92_*, incl.
   src/xrEngine/EngineThreading.cpp) are in the right .vcxproj/.filters, and
   new headers (_thread_types.h task group, intrusive_ptr changes) resolve.
   Check xrRazom.vcxproj still builds against changed engine headers
   (ISpatial.h, xrstring.h — doc 80 appendix).
4. Post-resolution audit (before I build):
   a. grep our sync/ai code for reads of NPC state that could now race
      (doc 90 §6) — report findings, do not fix yet.
   b. Verify XrrNetManager::update / dispatch_pending is reachable ONLY from
      the main-thread sequence, not from Sheduler.UpdateDeferred (GameThread).
   c. Confirm upstream default mt_Scheduler=TRUE survived the merge (we
      handle session gating in Stage 3, not by changing their defaults).
5. Stop. I build and test: solo with MT on, solo with mt_Scheduler off, and a
   host/peer session. After my confirmation, commit:
   "merge(upstream): all-in-one-vs2022-wpo-mt <tag> (M2, doc 90)".

Never build yourself. Ambiguity → stop and ask.
```

## Stage 3 — xrRazom MT runtime policy

```
Prereq: M2 committed and verified. Read
docs/plans/multithreading/90_gamma_mt_merge_strategy.md §6 and doc 80 §3–4.
Implement the in-session MT policy on develop-gamma:

1. Session gate: while an xrRazom session is active (host or peer), force
   mt_Scheduler, mt_SchedulerRT, mt_calc_bones OFF; restore the user's values
   on session end. Hook at session start/end in XrrNetManager (C++, not Lua).
   Solo play must keep upstream defaults untouched — this is the behavioural
   constraint from CLAUDE.md applied to MT: inactive xrRazom = their exe.
2. Debug-build owner-thread assertion at Lua entry (CScriptEngine lua()
   accessor or lua_pcall wrapper): assert current thread == the thread that
   owns the VM per doc 80 §1 frame model. Debug-only; zero cost in release.
3. Audit findings from Stage 2 step 4a: for each flagged race, either show it
   is main-thread-only under "session ⇒ mt_* off", or propose a fix.
4. Keep it minimal — no speculative locking, no re-architecture. The blanket
   session gate IS the design; per-cvar relaxation is future work, per-audit.

I build and test: session start/end toggles the cvars correctly (check
console), solo unaffected, debug build's Lua assert silent in a normal run.
Commit after my confirmation.
```

## Stage 4 — Deferred follow-ups (separate, later)

```
Only after develop-gamma is stable in real sessions. Read doc 90 §7. Pick ONE
per session:

A. Re-apply Optick zone commits from develop-mt onto develop-gamma (Stage 0/1
   zones) to profile the upstream MT frame with our tooling. Cherry-pick,
   don't merge the branch.
B. Reconcile develop-mt: the Stage 1 scheduler port is superseded on
   develop-gamma (upstream's rework arrived via M2). Decide keep-for-develop
   vs archive per the archive-then-revert convention; rename develop-mt →
   perf-spikes to end the naming collision.
C. Ongoing-update drill: merge develop → develop-gamma (routine after each
   landed feature) or merge the next themrdemonized release tag. Both are
   incremental; conflict surface = files touched since last merge only.
```
