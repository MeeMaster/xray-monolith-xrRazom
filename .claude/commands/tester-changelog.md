---
description: Summarize commits since a given ref (tag/hash) into a tester-facing changelog — plain language, grouped by area, with test hints and protocol-compat warning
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
- **Every gameplay item gets a test hint** — `→ *Test:*` with a concrete in-game action and the expected result. Pull the scenario from the commit body's own repro description when it has one.
- **Deferred/known limitations** from commit bodies (usually a "Deferred:" paragraph) become a `> Known limitation:` blockquote under the relevant item — testers must know what NOT to file as a bug.
- Concrete numbers and examples from commit messages (prices, task names, frequencies) are gold — keep them.
- English by default; other language only if $ARGUMENTS asks.

## Step 4 — Output structure

```
Here's the tester-facing changelog … (<N> commits since <ref>).

## ⚠️ Before you test          ← ONLY if proto/sidecar bumped
Host and peer must both run this build. Protocol went X → Y; an old
client is rejected at join (expected, not a bug). [Same for sidecar.]

## <Area> — e.g. Quests & tasks / Trading / Joining & character setup / UI & interaction
**Bold one-line summary of each change.**
Symptom → fix, 2–4 sentences.
→ *Test:* …
> Known limitation: …          ← when the commit deferred something

## Misc / under the hood
One bullet per internal change (build tooling, diagnostics, logging).
Include only if a tester could notice ANY effect (log contents, zip
names, removed crash surface); silently drop pure refactors.

## What to send when reporting
Both logs from the same session:
- Host: …\Anomaly xrRazom\appdata\logs\xray_<name>.log
- Peer: …\Anomaly xrRazom Peer\appdata\logs\xray_<name>.log
Exit the game cleanly first — the log only fully flushes on exit.
```

Grouping guidance: pick 2–5 area headings that fit the actual range — don't force the example set. Order areas by tester impact (biggest gameplay change first). Within Misc, one line each. If the range is tiny (1–3 commits), drop the area headings and just list the items.

Output the changelog directly in chat. Do not write files, commit, or tag anything.
