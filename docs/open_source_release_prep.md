# Open-source release prep — history scrub & identity rewrite

> **Status:** planning. Nothing executed yet.
> **This doc itself is internal** — it lists local paths and the scrub plan.
> Delete it (or exclude it) before the public push.

## Goal

Publish xrRazom as open source with:

1. Commit author/committer **email replaced** with a public one.
2. **Local machine paths** removed (deploy dirs, Sandbox log path, user home).
3. **STogether** research traces removed (or at least decided on).

Keep upstream Anomaly/monolith author attribution **intact** (license + courtesy).

---

## Survey findings (as of 2026-06-28, branch `develop`)

### Identity in history
- **3101** total commits. Only **515** are yours
  (`Riabkov <riabkov.stanislav@gmail.com>`, author) / **507** as committer.
- The other ~2586 are legitimate upstream authors (DEMONIZED-PC, ProfLander,
  Anomaly maintainers, etc.) — **do not rewrite these**.
- Your email is on every one of your commits as **author and committer** →
  the email change **requires a history rewrite**. No working-tree shortcut.

### STogether traces (165 hits — almost all docs/tooling, not code)
- `docs/legacy/` — deliberate research archive: `stogether_sync_reference.md` (57),
  `stogether_animation_analysis.md` (21), `overview.md` (15), `unported_scripts.md` (12),
  plus `_stash/` script copies.
- `.claude/agents/stogether-diff.md` (12) + minor hits in other agent files.
- `docs/glossary.md` (5), various other `docs/*.md`.
- **Exactly one source comment:** `src/xrGame/xrRazom/net/xrr_rpc_pda.cpp:30`
  — `// formerly task_mid (STogether artifact, hard-zeroed)`.
- **14 of your commit messages** mention it — several are literally
  "purge STogether Lua naming" / "drop STogether mentions". Code is already
  de-STogethered; what remains is research notes + commit-message archaeology.
- Note: STogether is a **public mod name, not a secret**. Removal is about not
  shipping internal notes, not legal necessity.

### Local paths (working tree + therefore history)
- `build.ps1` (8), `CLAUDE.md` (4), `README.md` (2), several `docs/*.md`,
  `.claude/commands/log-*.md`, `.claude/agents/peer-session-triager.md`.
- Strings: `D:\Games\Anomaly xrRazom\`, `D:\Games\Anomaly xrRazom Peer\`,
  the Sandbox peer log path, `C:\Users\riabk`, `D:\Playground\...`, `xray_riabk.log`.
- `MEMORY.md` lives in `~/.claude/`, **NOT** in the repo → won't publish. Good.

---

## Tooling

Use **`git filter-repo`** (not `filter-branch` — deprecated/slow; not BFG — files/secrets only).

```bash
pip install git-filter-repo      # or scoop install git-filter-repo
```

Always operate on a **fresh clone** — filter-repo changes every hash from your
first commit forward and strips the `origin` remote by design.

---

## Plan

### Step 1 — scrub the working tree (cheap, do regardless)
- `build.ps1`, `README.md`, `CLAUDE.md`: replace deploy/log paths with
  placeholders or env vars. Consider **dropping** `CLAUDE.md`,
  `.claude/agents/stogether-diff.md`, `peer-session-triager.md` (internal tooling).
- `src/xrGame/xrRazom/net/xrr_rpc_pda.cpp:30`: reword the one comment.
- `docs/legacy/`: keep-or-drop decision (Step 3).

### Step 2 — one combined `filter-repo` pass for history

**`mailmap.txt`** (rewrites author + committer, only your identity):
```
Riabkov <new@email.com> <riabkov.stanislav@gmail.com>
```

**`paths.txt`** (`--replace-text` / `--replace-message` format, literal `==>`):
```
D:\Games\Anomaly xrRazom Peer\==>./
D:\Games\Anomaly xrRazom\==>./
C:\Sandbox\riabk\AnomalyClient\drive\D\Games\Anomaly xrRazom Peer\==>./
C:\Users\riabk==><HOME>
D:\Playground\prison\xray-monolith-xrRazom==>.
xray_riabk.log==>xray.log
```

**`messages.txt`** (optional — only if scrubbing STogether from the 14 messages;
arguably unnecessary):
```
STogether==>legacy reference
```

Run:
```bash
git clone --no-local . ../xrRazom-public && cd ../xrRazom-public
git filter-repo \
  --mailmap mailmap.txt \
  --replace-text paths.txt \
  --replace-message paths.txt \
  --replace-message messages.txt
```

### Step 3 — drop `docs/legacy/` from all history (optional)
Add to the same pass to delete the research archive everywhere:
```
--path docs/legacy --invert-paths
```

### Step 4 — publish to a NEW empty remote
Every hash changed → push to a brand-new repo, not over an existing one:
```bash
git remote add origin git@github.com:you/xrRazom.git
git push -u origin --all && git push origin --tags
```

---

## Two decisions to make first

1. **Full history (rewritten) vs. snapshot.**
   - *Rewrite* keeps the 515-commit dev story, scrubbed (the plan above).
   - *Snapshot* = orphan-branch a clean tree, one/few commits on the Anomaly
     baseline authored with the new email. Zero scrubbing — nothing to clean.
     Loses the development narrative. **Lean snapshot if the commit-by-commit
     story isn't valuable publicly.**

2. **Upstream attribution** — keep the 2586 upstream commits as-is. The mailmap
   above is scoped to your email only, so this is already handled.

---

## Pre-publish checklist
- [ ] Working tree scrubbed (paths, the one comment, CLAUDE.md / .claude decisions)
- [ ] `docs/legacy/` keep-or-drop decided
- [ ] This doc removed/excluded
- [ ] Decide full-history vs snapshot
- [ ] `git filter-repo` run on a fresh clone with `mailmap.txt` (+ optional path/message/legacy)
- [ ] Verify: `git log --all --format='%an <%ae>' | sort -u` shows new email, upstream intact
- [ ] Verify: `git grep -i stogether $(git rev-list --all)` and path grep return only what you intended
- [ ] Add a LICENSE (match upstream xray-monolith licensing — required given inherited code)
- [ ] Push to a fresh empty remote
```
