---
description: Summarize commits since a given ref (tag/hash) into player-facing release notes — a few headline features plus plain, non-technical bullets grouped by area. The public version of /tester-changelog.
---

Produce **release notes for players** covering the commits in this release. Plain language, short bullets, no jargon — this is what ships next to the download, not the tester brief. $ARGUMENTS says where the range starts (and may name the version or a target language).

## Step 1 — Resolve the commit range

Parse $ARGUMENTS:

- A tag or commit hash (`v1.0`, `573df799b`) → range is `<ref>..HEAD` on the current branch.
- "last N commits" → `HEAD~N..HEAD`.
- A branch name → `<branch>..HEAD`.
- A version number for the *heading* (`v1.1`) may appear alongside the range — use it as the title; it does not change the range.
- Anything else (dates, a language request like "in Russian") → interpret it and state your interpretation in one line before the notes.
- **Empty** → default range to the latest release tag: `git tag --list 'v*' --sort=-v:refname | head -1` (upstream date tags like `2026.6.28` are NOT releases — ignore them). If no `v*` tag exists, ask. For the heading version, read `XRR_MOD_VERSION` from the working tree (`src/xrGame/xrRazom/net/xrr_net_handshake.cpp`).

Verify the ref resolves (`git rev-parse <ref>`) before proceeding; if it doesn't, say so and stop. Call the range's start tag `<prev>` below.

## Step 2 — Gather the material

```bash
git log --format='=== %h %s%n%b' <range> | cat
```

**Commit bodies are the source, never the subjects alone.** A subject says what was touched; the body says for whom, under what condition, and what was not run. Never open diffs to add detail; if a body is too terse to state a player-visible effect, that change probably has none — drop it (see Step 3).

**Name the mods.** Detect them the same way as `/tester-changelog` Step 2: `git diff --name-status <range> -- xrRazom/gamedata/scripts/ | grep -i patch` (each added `xrr_patch_<mod>.script` names its mod in the file header), plus mods named in commit bodies. Use the **MO2 folder name** a player sees (under the `Mo2` root from `build.local.ps1`), not the patch's or the mod script's module name — they drift. When a mod ships as a copy inside another mod (GAMMA's Psy rework, Voiced Actor and Cooking Overhaul all carry copies of other mods' scripts), name the original the fix targets.

**Sort each mod: new support, or a fix?** Look it up as it stood at `<prev>`:

```bash
git grep -n -i "<mod>" <prev> -- docs/gamma/SUPPORT_STATUS.md docs/release
```

- Not listed, untested, or a known gap at `<prev>`, and it works as a whole now → **Mods now working**.
- Already supported or already in a previous release's notes, or only part of the mod now works → **Mod fixes**, with what changed. Listing it as "now working" again tells a player the last release was wrong.
- Content xrRazom bundles (the animation pack) is xrRazom's own change, not a mod fix — it goes in its area.
- A vanilla quest or mechanic is not a mod even when a commit is scoped `gamma`.
- Work that only shows with a mod installed goes under that mod, never as a general improvement. When the commits don't make the side clear, ask the user.

**Detect files a manual install must delete.** A loose file the new version no longer ships stays in an install and keeps loading. Compare the shipped loose trees (`xrRazom/gamedata`, repo-root `gamedata`) at `<prev>` and `HEAD` by their *deployed* path, with script subfolders flattened (`mod_patches/x.script` deploys as `scripts/x.script`, so a move into a subfolder is not a removal); also check `release.ps1` / `lib\` for an archive that changed from packed to loose or was dropped. Each survivor becomes an "Updating an existing install" line under the update line, naming the files and where they sit, with the reason in a clause.

Detect a **compatibility bump** the same way as the tester changelog: grep subjects/bodies for `proto NN` (take the highest) and cross-check `git diff <range> -- src/xrGame/xrRazom/net/xrr_net_handshake.cpp` for `XRR_PROTOCOL_VERSION`; likewise the peer sidecar version if `.xrr_peers` / `xrr_peer_db` was touched. This only decides whether the "everyone updates together" line appears — it is not itself a bullet.

## Step 3 — Write for players, not testers

Hard rules:

- **Drop what a player can never notice.** Diagnostics, logging, refactors, build tooling, guards against crashes that never shipped — cut them. But "notice" includes feel, not just features: performance work, hitches removed, smoother remote players, faster joins are all player-visible — state them by their effect, never their mechanism. When genuinely in doubt, include it — the draft is pruned by the user, not by silent omission.
- **Say whose machine changed.** Words: **host**, **client** (the joining player — never "peer" or "friend" for that role), **friend** only for "any other player, host included" ("a friend can ride along"), **you** for whoever reads. Most co-op fixes change only the client's side: write "a client's grenades…", "on a client's screen…", not "grenades…". A claim about everyone needs a commit that changed it for everyone.
- **Claim no more than the body says.** Before writing a bullet, read its commit body for:
  - *scope* — client side only, host only, or both;
  - *conditions* — "only while another enemy is known", "only in a session", "only for the copy GAMMA loads";
  - *reach* — a hook only one mod patch calls is that mod's fix, not a general feature ("lights you wear show for others" when one patch calls it);
  - *what the bug actually was* — "a client's money was stale after a host save load" is not "money survives a rejoin".
  Words like every, all, any, the whole party, like vanilla need the body to back them.
- **One outcome per bullet, one line.** State the result in the player's world, not the symptom→fix story. Two unrelated changes from one commit are two bullets in their own areas (an NPC-aim fix and a downed-player rule do not share a bullet). Merge several commits on one feature into one bullet; never bind distinct fixes into an invented shared cause.
- **One home per fact.** A fact appears once: a crash fix sits under Crashes fixed, not also in its area; a car detail sits under the Cars feature, not again in another area; a mod's fix sits under its mod, not again as a general bullet.
- **Tell players how to reach a new feature.** The click or menu that opens it, and where a key is bound — especially a key that ships unbound. Copy menu paths from the game's own UI strings (`configs/text/eng/`), not from the guides.
- **No internals, ever.** No file/function/class names, no message-slot hex, no commit hashes. A console command a player must type is fine, in backticks.
- **Mark brand-new features with a `**New:**` prefix** on a bullet. Headline sections carry no label; they are new by definition.
- **No untested markers.** A fix the commit or docs record as not run in-game still gets its plain bullet. List those bullets for the user *outside* the notes, so they decide whether each ships, stays, or waits.
- **Keep concrete, human specifics** (a task name, a weapon, a place) when they make a bullet vivid — but keep it short.
- **Plain, warm, honest tone.** No hype. Match the ModDB voice (`docs/moddb/content.en.html`): dry, bold lead + ` - ` + one-line explanation. ASCII hyphens, no em dashes in the notes.
- **No invented numbers or package claims.** No totals ("34 mods") unless the user asks — and then state how it was counted. Anything about the release package itself is read from the release tooling (`release.ps1`, `lib\`), never assumed.
- **Draft broad; the user prunes.** Keep borderline items in rather than silently dropping them. No closing commentary or sign-off — end at the last bullet.
- English by default; translate only if $ARGUMENTS asks.

## Step 4 — Check every claim

Before showing the draft, check each bullet against its commits for the overclaims Step 3 lists: scope, missing conditions, one-mod hooks written as general features, wrong mod names, "every/all". For a large release, split the doc into two or three parts and give each to a subagent (opus) with that checklist; spot-check what they report against the commit bodies before applying it. Keep what was corrected and the untested list for the chat report in Step 6; neither goes in the notes.

## Step 5 — Output structure

```
# xrRazom <version>

**Everyone in a co-op session must update to this version.**   ← ONLY if proto/sidecar bumped

**Updating an existing install:** <files to delete, and where>.   ← ONLY if Step 2 found any

## <Headline feature>             ← 0–4 sections, the release's biggest changes
<2–4 plain sentences: what you can do now, and how to reach it.>
- <Detail bullet: a condition, a key, a mod interaction.>

## Mods now working              ← ONLY mods that had no co-op support at <prev>
- Mod Name (Author)
- Mod Name (Author)

## Mod fixes
- **Mod Name (Author)** - what changed, one line.

## <Area>
- Plain one-line outcome bullet.
- **New:** brand-new feature bullet.

## Single player                 ← ONLY when xrRazom fixed bugs it caused in solo
These were bugs xrRazom caused in solo games too.
- …

## Crashes fixed
- One short line each.
```

Rules:

- **Headlines read like a person describing a feature.** Lead with what the player can now do, in a short paragraph; move every condition, edge case and mod interaction into bullets under it. A headline that tries to carry every detail in prose reads as machine-written.
- **Mods now working:** one mod per line, name and author as MO2 shows them, no trailing "now work in co-op" (the heading says it). **Mod fixes:** one bullet per mod; several mods share a bullet only when one fix covers them all.
- **A heading names what all its bullets share.** No catch-all heading ("Your character") that collects leftovers, and no "X and Y" heading whose halves have nothing in common — split it. Reread each heading after moving bullets into it. Take areas from the release, in a player's vocabulary — e.g. Joining and the shared world / NPCs, monsters and combat / Quests and rewards / Rescue / Animations / Interface / Hosting / Engine updates from upstream. As many as the content needs, ordered by how much a player would care.
- **Single player** collects the bugs xrRazom caused in solo, which a solo-only player would otherwise never find.
- **Omit an area** that has nothing in it. If the whole release is tiny (1–3 items), drop the headings and give a single short list.

## Step 6 — Write the file

Write the notes to `docs/release/<version>/release_notes_<version>.md`, with `<version>` as the heading uses it (`v1.5`). If that file already exists, the user may have edited it by hand: read it, and ask before replacing it. Add a row for a new file to the `docs/release/` block of the `docs/README.md` status index, in the shape of the rows above it (`in-progress` until the release ships). The ModDB `.html` version is not generated here.

In chat, give the file link, what Step 4 corrected, and the untested list. Do not commit or tag anything.
