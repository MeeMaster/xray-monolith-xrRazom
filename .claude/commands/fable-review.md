---
description: Senior review of an implementation against its original request. Run only when the user invokes it, never proactively.
---

Act as a senior reviewer validating an implementation produced by another model (Opus/Sonnet) against the original issue/request. $ARGUMENTS describes the original request and (optionally) the change scope. Do NOT fix anything — review and report only, unless the user explicitly asks for fixes afterwards.

## Step 0 — Establish the two inputs

A review needs exactly two things. Pin both down before reading any code:

1. **The original request.** Take it from $ARGUMENTS. If $ARGUMENTS points to a file (plan doc, issue, memory entry), read it. If the request is missing or too vague to enumerate requirements from, ask the user for it — do not reconstruct it by guessing from the diff, because "the diff is what was asked for" is the exact assumption this review exists to test.
2. **The change set.** Default: uncommitted working-tree changes (`git status` + `git diff` + untracked files). If $ARGUMENTS names a commit range, branch, or "last N commits", use that instead (`git diff <range>`, `git log -p`). State explicitly which scope you chose.

## Step 1 — Requirements checklist

Enumerate every requirement from the original request as a numbered list before reading the diff. Include:
- explicit asks (features, behaviors)
- constraints and negatives ("don't touch X", "keep compatible with Y", "only for host")
- implied scope limits (what a reasonable reader would consider out of scope)

This list is the contract. Every later finding maps back to an item or is filed as "beyond the request".

## Step 2 — Read the implementation for real

Read the full diff, then open every touched file and read the changed regions **with surrounding context** — callers of changed functions, the other side of any writer/reader pair, the vanilla code path the change is grafted onto. Do not review from the diff hunks alone; most implementation bugs live one screen away from the hunk.

For wide mechanical sweeps (find all callers, find all other sites with the same pattern), you may spawn Explore agents — always with explicit `model: sonnet`. Never spawn Fable subagents. Do the actual judgment yourself.

## Step 3 — Validate the approach, not just the code

Before hunting line-level bugs, judge whether the chosen *way* is right:

- **Vanilla alignment (project rule):** does the sync/feature do markedly more than vanilla does for the same visible effect — spawning/destroying where vanilla flips a flag, hand-rolled state machines the engine already runs, a second source of truth for one engine concept? That's an architectural mismatch, not a style nit. Flag it as a major finding even if the code "works".
- **Simplicity:** would a senior engineer call it overcomplicated? Speculative abstractions, unrequested features, guard/retry/defer layers papering over a wrong model — all findings.
- **Right layer:** heavy sync logic in Lua that belongs in C++; DLL→Lua→DLL round-trips; logic in an engine file that should be a `xrr_engine_bridge.h` free function.
- **Placement:** is the change where the codebase's existing pattern for this kind of thing lives, or did the implementer invent a parallel mechanism?

## Step 4 — Project-specific correctness sweep

Check each item that applies to the diff (skip inapplicable ones silently):

- Each engine-file edit is one of CLAUDE.md's three kinds: a co-op hook gated by `xrr_engine_bridge.h` predicates (`xrr_is_host()`, `xrr_peer_world()`, `xrr_is_npc_mirror(obj)`, `xrr_is_remote_authored(obj)`, `xrr_is_player_dummy(id)`, session-active), or an ungated engine fix / feature in its own commit with a row in `docs/engine/upstream-divergence.md`. An ungated solo change with no row is a finding; so is a format change that spends an upstream version number.
- No `Local()` / `Remote()` used to detect mirrors/dummies.
- New/changed net message: 4-point symmetry (enum in `xrr_net_rpc.h`, writer, reader in `dispatch_one`, Lua handler), writer/reader field order identical, enum entry appended at the end of its section, `XRR_PROTOCOL_VERSION` bumped in `xrr_net_handshake.cpp` on any wire change. For this, spawn the `netproto-reviewer` agent (with explicit `model: sonnet`) and fold its findings in.
- No u64 through luabind as `lua_Number`/`double` — decimal-string helpers from `xrr_lua_call.h` only.
- Script edits in repo `xrRazom/gamedata/scripts/`, never an install's `gamedata`; `deps/` untouched.
- Host/peer asymmetry: does each new branch run on the right side? (`XrrIsConnected` is peer-only; host-with-peers is `XrrIsHosted()`.)
- Save/load and join-replay: does new state survive save-load and reach a late-joining peer, or is that gap acknowledged?
- Lifecycle/teardown: new per-peer or per-mirror state cleaned up on disconnect, level transition, and session end?

## Step 5 — Gap and bug hunt

With the checklist from Step 1 in hand:

- Walk each requirement and find the code that satisfies it. "No code found" = dropped requirement — a major finding even if everything present is correct.
- Edge inputs, error paths, nil/dangling-object cases on every changed function.
- Behavior changes outside the request's scope (accidental vanilla-behavior change is the cardinal sin here).
- Concurrency/ordering: GNS poll thread vs main tick, async GE_DESTROY, first-update gating.

Rank findings by whether they'd break the feature or the game, not by how easy they are to describe.

## Step 6 — Report

Output exactly this structure:

### Verdict
One paragraph: does the implementation satisfy the original request, and is the approach sound? One of: **approve**, **approve with fixes**, **needs rework** (approach-level problem).

### Requirement coverage
Table: requirement → covered? (yes / partial / no) → where in the diff, one line each.

### Findings
Numbered, most severe first. Each: severity (blocker / major / minor), file:line, what's wrong, concrete failure scenario. Approach-level findings (Step 3) go here too, marked as such. If nothing survived scrutiny, say so plainly.

### Unverified
What this review could not check without running the game or building — name it honestly (e.g. "field-order symmetry verified by reading; runtime behavior unverified, no build was run"). Per global rules, never imply runtime correctness from reading alone.

Do not implement fixes, commit, or run builds. If the user wants fixes applied, they'll ask after reading the report.
