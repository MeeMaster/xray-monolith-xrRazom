# GAMMA / Modded-Exes MT — merge strategy

Date: 2026-07-04. Status: proposed, not started.

## 1. The finding and what it changes

GAMMA ships the Modded Exes **MT-TEST** exe (log banner: `Modded Exes MT-TEST
version 2026.05.15`). Confirmed source: `themrdemonized/xray-monolith`, branch
`all-in-one-vs2022-wpo-mt` (version string lives in
`src/xrServerEntities/script_ini_file_script.cpp`; releases are dated tags,
latest `2026.6.28` = branch tip `29181062`).

Consequence: the exe lineage GAMMA users run — and that GAMMA's gamedata is
tested against — is the MT branch. For GAMMA support our fork should be *based
on* that lineage, not selectively port pieces of it. This supersedes the
"port pieces, don't adopt" posture of
[`80_upstream_mt_architecture_review.md`](80_upstream_mt_architecture_review.md)
**for the codebase question only** — doc 80's safety verdict (§3) and the
"`mt_Scheduler` OFF during xrRazom sessions" rule (§4) stand unchanged and
become runtime policy on the merged branch (§6 below).

Two distinct needs, one merge each:

1. **GAMMA compat** needs the ~3 months of `all-in-one-vs2022-wpo` we're
   missing (script exports, DLTX, fixes GAMMA gamedata may rely on) — needed
   even if MT didn't exist.
2. **MT parity** needs the `wpo-mt` delta on top.

## 2. Ground truth (measured 2026-07-04)

- Our `develop` forked from `themrdemonized/all-in-one-vs2022-wpo` at
  `591b6f2b` (2026-04-13).
- Since then: our `develop` +565 commits; their `wpo` +297 commits touching
  209 `src/` files, **39** of which we also modified.
- `wpo-mt` = long-lived MT line, maintained by periodically merging `wpo`
  into it (last: 2026-06-28, so its tip contains current `wpo`). MT delta vs
  current `wpo`: 1005 `src/` files, **92** overlapping our engine edits —
  including heavy rewrites of `device.cpp`, `xr_object_list.cpp`, `Level.cpp`,
  `xrSheduler.cpp` (frame orchestration; see doc 80 §1).
- Our engine edits outside `src/xrGame/xrRazom/`: 170 files, almost all small
  guarded xrr blocks or `xrr_engine_bridge.h` call sites → file overlap
  overstates real conflict pain; most resolutions are "take theirs, re-insert
  our guarded block".
- Local branch `develop-mt` is **our own** profiling/Stage-1 branch, unrelated
  to their MT (naming collision — see §7).

## 3. Options

**A — branch from `develop`, merge their MT in.** Keeps our history, our
remotes, our PR flow. Git records the merge, so future pulls (both directions)
are incremental. Conflicts land in the ~92+39 overlap files, on our turf,
where we know every xrr block.

**B — branch from `wpo-mt`, replay our work on top.** Replaying 565 commits
(with merge commits) across a foreign base is a multi-day rebase with the same
conflicts as A but resolved from the *unfamiliar* side; squash-applying instead
destroys history and makes every future `develop` pull a hand-diff. Strictly
worse than A in both update directions. **Rejected.**

**C (recommended) — A, split into two staged merges.** Separate "upstream
drift" conflicts from "MT restructure" conflicts, each independently testable
in-game:

1. Merge `themrdemonized/all-in-one-vs2022-wpo` **into `develop` itself** →
   39-file overlap. `develop` needs these modded-exes updates for GAMMA compat
   regardless of MT, and the result is a *non-MT* exe testable against
   existing xrRazom sessions. Do the merge on a short-lived branch, verify
   in-game, then fast-forward `develop`.
2. Then create `develop-gamma` from the updated `develop` and merge
   `themrdemonized/all-in-one-vs2022-wpo-mt` (latest release tag) → conflicts
   concentrated in the 92-file MT intersection, with step-1 noise already
   resolved on `develop`.

This is also exactly the maintenance model themrdemonized uses for `wpo-mt`
itself (recurring merges of `wpo`), so we inherit a topology known to work.

## 4. Branch topology

```
themrdemonized/wpo ────┐
develop ───────────────M1──●──●───────▶   (mainline, now current with wpo)
                            \  \  (merge develop, repeatedly)
develop-gamma                ●──M2──●─▶   (new long-lived MT integration branch)
                                /
themrdemonized/wpo-mt ─────────┘   M1 = wpo catch-up INTO develop
                                   M2 = MT merge (latest tag) on develop-gamma
```

- `develop` stays the non-MT mainline, now tracking `wpo`; feature work
  continues there.
- `develop-gamma` is created from the *updated* `develop` and is
  **merge-only**: it carries exactly one delta — MT. No feature development
  on it — features go to `develop`, then merge across. This keeps every
  future merge trivial (shared recent base) and keeps `develop` shippable
  without MT.

**Ongoing update flows:**

- *Our fresh work:* `git merge develop` into `develop-gamma` — routine, do it
  after every landed feature. Conflicts only where a new feature touches
  MT-rewritten files.
- *Fresh MT releases:* `git fetch themrdemonized && git merge <new-tag>` on
  `develop-gamma`. Incremental — only their new commits since M2.
- *Fresh `wpo` (non-MT) releases:* periodically merge `wpo` into `develop`
  (repeat of M1, small) so `develop` doesn't drift behind the baseline again.
  MT tags embed current `wpo`, so `develop-gamma` gets them via M2-style
  merges either way.
- *Optional later:* if `develop-gamma` proves stable for months, decide then
  whether to fold it into `develop` (make MT lineage the mainline). Not now.

## 5. Execution plan (run on Windows, repo checkout — sandbox git is too slow)

```powershell
git fetch themrdemonized
# 0. Dry-run to size the real (hunk-level) conflict set before committing to the plan:
git merge-tree --write-tree --name-only develop themrdemonized/all-in-one-vs2022-wpo
git merge-tree --write-tree --name-only develop themrdemonized/all-in-one-vs2022-wpo-mt

# 1. M1: wpo catch-up into develop (via short-lived branch)
git switch -c merge/wpo-catchup develop
git merge themrdemonized/all-in-one-vs2022-wpo      # M1: resolve ~39 files
# build, smoke-test host+peer session, THEN commit the merge, then:
git switch develop && git merge --ff-only merge/wpo-catchup

# 2. M2: create develop-gamma from updated develop, merge MT — use the LATEST
#    release tag at merge time, not GAMMA's shipped cut (2026.6.28 as of
#    writing; check `git ls-remote --tags themrdemonized` first)
git switch -c develop-gamma develop
git merge <latest-tag>                               # M2: resolve ~92 files
# build, smoke-test, verify solo + xrRazom session, THEN commit
```

Conflict-resolution defaults: for engine files where our change is a guarded
xrr block → take theirs, re-apply the block (grep for `xrr` / `xrRazom` in
`git diff 591b6f2b develop -- <file>` to enumerate our insertions per file).
For `xrSheduler.cpp` / `device.cpp` / `xr_object_list.cpp` expect manual work;
doc 80's appendix table maps their layout. Project files
(`xrGame.vcxproj`, `engine.sln`): regenerate/merge by hand; check they didn't
add files our solution misses (`EngineThreading.cpp` is new — must enter the
build).

Each merge is one commit; do not commit until the corresponding in-game
verification passes (commit discipline as usual).

## 6. Runtime policy on the merged branch (the real work)

The merge is mechanical; xrRazom correctness under MT is not. Doc 80 §4
applies verbatim:

- **`mt_Scheduler` defaults ON upstream — we force it OFF while an xrRazom
  session is active** (host and peer). One guard at session start/end; solo
  play keeps upstream defaults. Deferred NPC ticks during the render window
  would otherwise run all host AI mutation concurrent with our per-tick delta
  encoder and mirror-apply.
- Same review for the other cvars before allowing them in-session:
  `mt_calc_bones` (worker mutates bone data + sectors — doc 80 §3.3),
  `mt_SchedulerRT` (default off upstream; keep off). Start with the blanket
  rule "session ⇒ all mt_* off", relax per-cvar only after an audit of what
  our sync reads concurrently.
- Add the debug-build **owner-thread assertion at Lua entry** (doc 80 §4) —
  upstream's VM safety is temporal-only, and xrRazom adds new Lua entry
  points (RPC → Lua handlers) that must never fire from a worker.
- GNS poll thread → `enqueue()` → `dispatch_pending()` on main tick is
  unaffected *as long as* `dispatch_pending` stays on the main sequence —
  verify it is not reachable from `Sheduler.UpdateDeferred()` (GameThread
  worker) after the merge.

## 7. Impact on existing MT work (`develop-mt`, Stages 0–6) — deferred follow-up

None of this blocks M1/M2; reconcile `develop-mt` later, as a follow-up after
`develop-gamma` is stable:

- **Stage 1 scheduler port (code-complete, uncommitted):** superseded on
  `develop-gamma` — the merge brings upstream's scheduler rework wholesale.
  Keep the port for `develop` (serial-side win with `mt_Scheduler` off) only
  if A/B still shows it pays there; otherwise archive per the
  archive-then-revert convention.
- **Optick instrumentation (Stage 0/1 zones):** orthogonal and valuable —
  re-apply the zone commits onto `develop-gamma` after M2 to profile *their*
  MT frame with our tooling.
- **Stages 3–6 (our own render-MT / parallel perception plans):** on
  `develop-gamma` they collapse into "audit + harden what the merge brought"
  (doc 80 §3 fragile list) instead of building the scaffold ourselves.
- The `develop-mt` branch name now collides confusingly with the MT lineage —
  consider renaming it `perf-spikes` when convenient.

## 8. Risks

- **The 2134-commit MT delta includes their whole dev history** — the merge
  takes its *tree*, which is the same code GAMMA ships, but known-fragile
  (doc 80 §3: tearing accepted, temporal Lua safety, non-atomic flags). We
  inherit their crash profile in solo MT play; that's the price of parity,
  mitigated in-session by §6.
- **Divergence tax is permanent:** every future feature pays a second, small
  merge into `develop-gamma`. Merge-only discipline keeps it small.
- **GAMMA's cut (`2026.5.15`) vs latest:** decided — target the **latest tag
  at merge time**. Eight releases of MT crash fixes landed after GAMMA's cut;
  gamedata compat is additive (script exports/DLTX only grow); GAMMA will bump
  its exe anyway; and the latest tag already contains current `wpo`, keeping
  M1/M2 consistent. Exact-build parity is not required — our host/peer both
  run our exe; only gamedata expectations matter.
