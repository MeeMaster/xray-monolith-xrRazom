---
description: Summarize commits since a given ref (tag/hash) into a tester-facing changelog — plain language, compact Discord bullets, led by the mods the build makes work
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

**Name the mods.** The mod list is the section testers read first, so build it from evidence, not from the commit subjects alone:

```bash
git diff --name-status <range> -- xrRazom/gamedata/scripts/ | grep -i patch
```

Each added `xrr_patch_<mod>.script` names its mod in the file header. Then sweep the commit bodies for mods named in prose (an engine-side fix often lists the mods it unblocks), and for fixture/entity classes a mod creates. Resolve every name to its **GAMMA modlist folder** so the changelog uses the name and author a tester sees in MO2:

```bash
# <mo2> = the Mo2 of the default $XrrGammaEnvs row in build.local.ps1 — per-machine, never hardcode
ls "<mo2>/mods" | grep -i <keyword>
ls -d "<mo2>/mods"/*/gamedata/scripts/<script_name>.script | sed 's|/gamedata/.*||'
```

Design docs under `docs/designs/` and `docs/gamma/` often already carry a mod ↔ section-family table — check there before grepping. If a mod is inferred rather than stated in a commit, say so in one line above the changelog so the user can correct it.

**Detect required tester action** — anything the tester must do beyond installing the build: a script or config file deleted or renamed (a stale loose file keeps loading), a save-format change that needs a wipe, a file to delete by hand. A protocol bump alone is **not** one of these: everyone updating together is common sense and does not get a line.

## Step 3 — Write for testers, not developers

Hard rules:

- **No internals.** No file names, function names, message-slot hex, class names, or commit hashes in the body. Translate every change into what a player sees or does. ("Peers were seeing generic trader prices — bread sold for 45 on the peer vs 157 on the host", not "trade cfg now rides TRADER_STOCK_RESP".)
- **Symptom first, fix second.** Each item: what was broken as the tester would have experienced it → what's different now.
- **Compact above all.** This is a Discord post that has to survive a scroll. Every description is **one sentence**: a bold lead that states the symptom in a few words, then one sentence saying what is different now — never a second. The same cap holds for a mod-list clause, a `Known limitation` line and a `Before you test` action. If a commit body has three interesting details, keep the one a tester would notice and drop the rest. Merge related commits into a single bullet rather than listing each.
- **No test scenarios.** Do not write step-by-step "do X, expect Y" instructions. The symptom description already tells a tester where to look.
- **No log-collection boilerplate.** Testers know how to send logs; it does not go in every post.
- **Deferred/known limitations** from commit bodies become a `> **Known limitation:**` blockquote line under the relevant item — testers must know what NOT to file as a bug.
- Concrete numbers and examples from commit messages (counts, prices, task names) are gold — keep them.
- English by default; other language only if $ARGUMENTS asks.

## Step 4 — Output format (Discord)

The output is pasted straight into Discord. Use only what Discord renders:

- `##` for section headings. **No `---` rules** (Discord shows them literally), no tables, no `###` sub-nesting.
- Backticks for literal file paths and config names only.
- No preamble sentence, no closing commentary — start at the first heading.

```
## ⚠️ Before you test        ← ONLY when Step 2 found a required action
- One line per action: a file to delete, a save to wipe, a setting to reset.
  Omit this whole section otherwise — a protocol bump is not an action.

## Mods now working          ← lead with this whenever the range touches mod support
1) **<Category>:** Mod Name (Author), Mod Name (Author)… — one clause on what was
   broken, shared by the group.
2) **<Category>:** …
> **Known limitation:** …    ← under the entry it belongs to

## <Area> — e.g. Anomalies / Items & inventory / Quests & saving
- **Bold symptom, a few words.** What is different now, one sentence.
> **Known limitation:** … one sentence.

## Misc / under the hood
- One bullet per internal change a tester could notice (log contents, zip names,
  removed crash surface); silently drop pure refactors. Omit if empty.
```

The target length, from a real post:

```
## Mods now working
1) **Artefact perks & skills:** Perk-Based Artefacts (Demonized), Skill System (Haruka) — a peer's own belt perks and melee skill now work, and the host's belt no longer fires on a peer's kills.
> **Known limitation:** the host's own Dragon's Eye explosion is still invisible to peers.

## Combat
- **Mounted guns looked idle on peers.** The peer now sees the turret turn, flash and fire with the host's.
- **Turrets aimed at a peer's feet.** They now aim at chest height, and the host log spam (347 errors in five seconds) is gone.

## Stability
- **Peer crash when a mutant jumped or psy-hit.** Fixed, not yet confirmed in-game.
```

**Mod list shape:** numbered, one line per category, mods comma-separated with authors in parentheses, then a single shared clause covering what was broken for all of them. Categories come from the range (World fixtures / Hideout / Weapon parts / Audio & effects / Anomalies / Saving / Map…), ordered by how visible the breakage was. A mod that got its own dedicated fix can carry its own short clause; do not give each mod a paragraph.

**Areas:** pick 2–4 that fit the actual range and order them by tester impact. Anything already covered by a mod-list entry does not get repeated as an area bullet — the area sections are for engine-level changes that are not about one mod. If the range is tiny (1–3 commits), drop the headings and just list the bullets.

Output the changelog directly in chat. Do not write files, commit, or tag anything.
