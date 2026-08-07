---
description: Summarize commits since a given ref (tag/hash) into a tester-facing changelog — plain language, Discord-ready bullets grouped by area, with protocol-compat warning
---

Produce a changelog for testers covering the commits included in the current build. $ARGUMENTS says where the range starts — or gives other scoping instructions.

## Step 1 — Resolve the commit range

Parse $ARGUMENTS:

- A tag or commit hash (`v1.0`, `573df799b`) → range is `<ref>..HEAD` on the current branch.
- "last N commits" → `HEAD~N..HEAD`.
- A branch name → `<branch>..HEAD`.
- Anything else (dates, "since the trade fix", a subset of areas, an output-language request) → interpret it and state your interpretation in one line before the changelog.
- **Empty** → default to the latest release tag: `git tag --list 'v*' --sort=-v:refname | head -1` (upstream date tags like `2026.6.28` are NOT releases — ignore them). If no `v*` tag exists, ask.

Verify the ref resolves (`git rev-parse <ref>`) before proceeding; if it doesn't, say so and stop.

## Step 2 — Gather the material

```bash
git log --format='=== %h %s%n%b' <range> | cat
```

Commit bodies are the primary source — they already explain symptom, cause, and deferred gaps. Only open code/diffs when a message is too terse to describe the player-visible effect; never paste code into the changelog.

Also detect a **protocol bump**: grep the subjects/bodies for `proto NN` and take the highest NN in the range. Cross-check with `git diff <range> -- src/xrGame/xrRazom/net/xrr_net_handshake.cpp` (look for `XRR_PROTOCOL_VERSION`). Same idea for the peer sidecar version (`.xrr_peers`, `xrr_peer_db`) if touched.

## Step 3 — Write for testers, not developers

Hard rules:

- **No internals.** No file names, function names, message-slot hex, class names, or commit hashes in the body. Translate every change into what a player sees or does. ("Peers were seeing generic trader prices — bread sold for 45 on the peer vs 157 on the host", not "trade cfg now rides TRADER_STOCK_RESP".)
- **Symptom first, fix second.** Each item: what was broken as the tester would have experienced it → what's different now.
- **Be concise.** One bold lead line plus **1–2 sentences**, never more. This is a Discord post, not a report — a wall of text does not get read. If a commit body has three interesting details, keep the one a tester would notice and drop the rest.
- **No test scenarios.** Do not write step-by-step "do X, expect Y" instructions. The symptom description already tells a tester where to look.
- **Deferred/known limitations** from commit bodies (usually a "Deferred:" paragraph) become a `> **Known limitation:**` blockquote line under the relevant item — testers must know what NOT to file as a bug.
- Concrete numbers and examples from commit messages (prices, task names, frequencies) are gold — keep them.
- English by default; other language only if $ARGUMENTS asks.

## Step 4 — Output format (Discord)

The output is pasted straight into Discord. Use only what Discord renders:

- `##` for area headings. **No `---` rules** (Discord shows them literally), no tables, no `###` sub-nesting.
- Every change is a `-` bullet, opening with a `**bold summary.**` then 1–2 sentences on the same line.
- Known limitations are `>` blockquote lines directly under their bullet.
- Backticks for literal file paths and config names only.
- No preamble sentence, no closing commentary — start at the first heading.

```
## ⚠️ Before you test          ← ONLY if proto/sidecar bumped
- Host and peer must both run this build. Protocol went X → Y; an old client is rejected at join. Expected, not a bug.
- [Same line for the sidecar version, incl. whether saves need wiping.]

## <Area> — e.g. Quests & tasks / Trading / Joining & character setup / UI & interaction
- **Bold one-line summary.** Symptom → fix, 1–2 sentences.
> **Known limitation:** …      ← when the commit deferred something

## Misc / under the hood
- One bullet per internal change (build tooling, diagnostics, logging).
  Include only if a tester could notice ANY effect (log contents, zip
  names, removed crash surface); silently drop pure refactors.

## What to send when reporting
- Host log: `D:\Games\Anomaly xrRazom\appdata\logs\xray_<name>.log`
- Peer log: `D:\Games\Anomaly xrRazom Peer\appdata\logs\xray_<name>.log`
- Both from the **same session**. Exit cleanly first (main menu → Quit, **not** Alt-F4) — the log only flushes on exit, and is wiped on every launch.
```

Grouping guidance: pick 2–5 area headings that fit the actual range — don't force the example set. Order areas by tester impact (biggest gameplay change first). If the range is tiny (1–3 commits), drop the area headings and just list the bullets.

Output the changelog directly in chat. Do not write files, commit, or tag anything.
