---
description: Summarize commits since a given ref (tag/hash) into player-facing release notes — a few headline paragraphs plus plain, non-technical bullets grouped by area (same areas as /tester-changelog). The public version of /tester-changelog.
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

Verify the ref resolves (`git rev-parse <ref>`) before proceeding; if it doesn't, say so and stop.

## Step 2 — Gather the material

```bash
git log --format='=== %h %s%n%b' <range> | cat
```

Commit bodies explain the symptom and the fix — that's your source. Never open diffs to add detail; if a message is too terse to state a player-visible effect, that change probably has none — drop it (see Step 3).

**Name the mods.** Newly-supported mods are often the most player-visible part of a release. Detect them the same way as `/tester-changelog` Step 2: `git diff --name-status <range> -- xrRazom/gamedata/scripts/ | grep -i patch` (each added `xrr_patch_<mod>.script` names its mod in the file header), plus mods named in commit bodies. Use the display name (and author) a player sees in MO2 — resolve against the modlist folder under the `Mo2` root from `build.local.ps1` when unsure.

Detect a **compatibility bump** the same way as the tester changelog: grep subjects/bodies for `proto NN` (take the highest) and cross-check `git diff <range> -- src/xrGame/xrRazom/net/xrr_net_handshake.cpp` for `XRR_PROTOCOL_VERSION`; likewise the peer sidecar version if `.xrr_peers` / `xrr_peer_db` was touched. This only decides whether the "everyone updates together" line appears — it is not itself a bullet.

## Step 3 — Write for players, not testers

Hard rules:

- **Drop what a player can never notice.** Diagnostics, logging, refactors, build tooling, guards against crashes that never shipped — cut them. But "notice" includes feel, not just features: performance work, hitches removed, smoother remote players, faster joins are all player-visible — state them by their effect ("other players move smoothly instead of stuttering"), never their mechanism. When genuinely in doubt, include it — the draft is pruned by the user, not by silent omission.
- **Classify every item first: base fix, or mod support?** Work done to make a mod behave — or that only manifests with that mod installed — is presented under the mod (in "Mods now working" or a bullet naming it), never as a general improvement the base game gained. When the commits don't make the side clear, ask the user; don't guess.
- **One outcome per bullet, one line.** State the result in the player's world, not the symptom→fix story. "Trader prices now match between host and peer." — not a paragraph, no repro, no test hint.
- **No internals, ever.** No file/function/class names, no message-slot hex, no commit hashes, no "host/peer" plumbing terms beyond what a player already thinks in (they know "host" and "peer"/"friend").
- **Merge related commits.** Several commits on one feature or one bug = one bullet describing the finished result. Merging stops there: never bind distinct fixes into an invented shared cause or theme — three desyncs are three bullets, not one "it all came from one gap" story.
- **Mark brand-new features with a `**New:**` prefix** on the bullet, so a whole new capability still stands out inside its area. Everything else (fixes, improvements) is a plain bullet — do not label it.
- **Keep concrete, human specifics** (a task name, a weapon, a place) when they make a bullet vivid — but keep it short.
- **Plain, warm, honest tone.** No hype, no "epic". Don't claim a fix you can't see in the messages.
- **Match the ModDB voice.** `docs/moddb/content.en.html` is the register to imitate: a solo maintainer talking to players — first person where natural, caveats inline in the same bullet as the claim ("not thoroughly tested"), bold lead word + hyphen + one-line explanation, dry rather than literary. If a sentence would look out of place on that page, rewrite it.
- **No invented numbers or package claims.** No totals or counters ("34 mods", "230 changes") unless the user asks for one — and then state how it was counted. Anything about the release package itself (what it contains, what an upgrade must delete) is read from the release tooling (`release.ps1`, `lib\`), never assumed.
- **Draft broad; the user prunes.** The first version deliberately over-includes: keep borderline items in rather than silently dropping them — a redundant line is cheap for the user to cut, an omission is invisible. No closing commentary or sign-off — end at the last bullet.
- English by default; translate only if $ARGUMENTS asks.

## Step 4 — Output structure

Group by **area** (the same kind of area headings as `/tester-changelog`), not by change-type. Pick the areas that fit the actual release from a player's vocabulary — e.g. Quests, rewards & trading / Looting & inventory / Joining & your character / World & saved games / Interface & controls / Crashes fixed. Don't force this exact set.

```
# xrRazom <version>

<Optional one-line intro only if the release has a theme — otherwise omit.>

**Everyone in a co-op session must update to this version.**   ← ONLY if proto/sidecar bumped

## <Headline change>             ← 0–3 sections, the release's biggest changes
<Short paragraph, 2–4 sentences.>

## Mods now working              ← ONLY when the release adds mod support
- Mod Name (Author), Mod Name (Author) — now work in co-op.

## <Area>
- Plain one-line outcome bullet.
- **New:** brand-new feature bullet (only when it's genuinely new).

## <Area>
- …
```

Grouping rules:

- **Headline paragraphs, then bullets.** The release's few biggest changes (0–3) each get a short titled paragraph before the areas — 2–4 sentences, ModDB voice, under the same discipline as a bullet: real effects only, one change per section, never several distinct fixes narrated as one cause. Everything else is bullets under areas; no tagline or sign-off.
- **2–6 area headings**, ordered by how much a player would care (biggest gameplay area first). Order bullets within an area the same way.
- **Mods lead.** When the release makes new mods work, "Mods now working" is the first area: mod names with authors as MO2 shows them, comma-separated, one line per natural group, no breakage story — players need the names, not the mechanism. A fix to a mod that already worked is an ordinary bullet in its area instead.
- A dedicated **Crashes fixed** area at the end is fine and reassuring when there are several stability fixes — one short line each.
- **Omit an area** that has nothing in it; don't invent filler.
- If the whole release is tiny (1–3 items), drop the area headings and give a single short bullet list.

Output the notes directly in chat. Do not write files, commit, or tag anything.
