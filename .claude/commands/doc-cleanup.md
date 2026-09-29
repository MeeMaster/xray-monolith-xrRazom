---
description: Review one or more docs for AI-generated bloat — filler phrasing, self-invented terminology, buried or restated content — verify their terms and claims against the tree, then clean the wording. Report first; content-affecting cuts need confirmation.
---

Review the doc(s) named by $ARGUMENTS for AI-generation artifacts and clean them up. This command edits **wording and structure only** — it never changes what a doc claims, and it never touches source code.

## Step 0 — Resolve targets

$ARGUMENTS is a file path, a partial name/topic, a directory (e.g. `docs/gamma/`), or empty:

- Path → that file. Directory → every `.md` directly under it (recurse only if asked).
- Partial name/topic → best match under `docs/`; on multi-way ambiguity, list candidates and ask.
- Empty → ask which doc(s); do not sweep all of `docs/` unprompted.
- `fix` anywhere in $ARGUMENTS → apply all edits without the Step 4 confirmation (unverifiable-claim flags still only get flagged, never deleted).

**Never touch `docs/archive/`** — that tree is history, excluded even when a directory sweep would include it.

Before judging a doc, classify it, because the standard differs:

- **Living reference** (`docs/gamma/HOOK_SURFACE.md`, `docs/guides/`): must be current and terse; stale claims are findings.
- **Plan / journey doc** (`docs/designs/`, `docs/mt/`, `docs/perf/`, `docs/audits/`, `docs/journeys/`): chronology, dates, verdicts, and rejected alternatives are the *point* — never strip the record. Cut only the narration around it.

## Step 1 — AI-tell scan

Read the whole doc, then flag concrete instances (with line numbers) of:

- **Filler vocabulary**: comprehensive, robust, seamless(ly), leverage, utilize, delve, crucial, pivotal, holistic, elegant, battle-tested, cutting-edge — and vague quantifiers (significantly, dramatically, greatly) with no number behind them.
- **Throat-clearing**: "It's important/worth noting", "In summary/conclusion", "Overall,", "Essentially,", a closing section that restates the doc.
- **Empty rhetoric**: "not just X, but Y" symmetry; rule-of-three adjective chains ("fast, reliable, and maintainable"); every section ending in a one-line mini-summary.
- **Formatting tells**: bold bullet-labels that restate their own sentence; emoji or ✅/❌ decoration; tables holding prose; heading nesting deeper than the content warrants; the same fact stated in overview, body, and summary.
- **Overpromising**: "this ensures/guarantees" about behavior the doc itself marks untested; certainty language on unverified claims.
- **Session narration** (non-plan docs only): step-by-step "we then discovered…" accounts, pasted log lines, run-numbered measurements — that belongs in plan docs and git history.

The flag list is illustrative, not exhaustive — the test is always "does this sentence carry information, or texture?"

## Step 2 — Terminology audit

Extract every term the doc treats as a proper noun of the system — Capitalized Coinages, "quoted names", `backticked identifiers`, Stage/Wave/Phase labels. For each, verify against reality (Grep `src/xrGame/xrRazom/`, `xrRazom/gamedata/scripts/`, engine files, and other docs):

- **Real** — exists in code (type, function, message, file) → keep, and prefer the exact code spelling.
- **Established vocabulary** — not a code identifier but used consistently across docs/memory (mirror, avatar, dummy, host/peer, pstor…) → keep.
- **Coined here** — appears only in this doc → finding. Replace with the concrete mechanism name from the code, or a plain description.
- **Stale** — names a function/file/message that no longer exists in the tree → finding; docs have carried stale "X exists" claims before, so never assume, always grep. Flag it; the *fix* (update vs delete the claim) is the user's call unless the correct current name is unambiguous.

Also spot-check the doc's concrete claims — file paths, `XrrMsgType` names, protocol details — the same way. A claim you can't verify is flagged, never silently kept or deleted.

## Step 3 — Clarity check

- **Lede first**: within the first few lines the reader should know what this doc is, why it exists, and (for plans) its status. If that's buried under background, that's the top finding.
- **One home per fact**: merge sections that restate each other; a doc shouldn't need cross-referencing against itself.
- **Actor named**: in this codebase "the state is applied" is a bug waiting to happen — host or peer must be explicit. Flag passive constructions that hide which side acts.
- **Resolvable references**: "it/this/the above" with an ambiguous referent; internal shorthand (C1/G4/doc-85 labels) used without a nearby definition.
- **Sentence load**: multi-clause sentences that need re-reading — split them.

## Step 4 — Report, then edit

Per doc, output either `### CLEAN — <path>` (one line, why) or `### Findings — <path>`: a numbered list, most damaging first, each with line ref, category (tell / terminology / stale claim / clarity), and the proposed rewrite or cut.

Then split the findings:

- **Safe** (wording, filler, restatement, formatting — meaning unchanged): apply directly with the Edit tool.
- **Content-affecting** (deleting a section, resolving a stale/unverifiable claim, renaming a term used by other docs): confirm first — AskUserQuestion when there are several independent calls. With `fix` in $ARGUMENTS, apply these too, except unverifiable claims, which stay as flags in the report.

Edit rules: Edit tool only — never `sed` (it strips CR from CRLF files on this machine). Shorter is the goal, but never at the cost of a recorded fact, date, or verdict. Do not commit.
