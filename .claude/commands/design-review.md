---
description: Critically review a design/plan doc for root-cause correctness (not a band-aid) and, if mod/GAMMA-related, fit with the mod-support architecture rules. Reports pass or flaws; edits the doc only after the user confirms decisions. No code changes.
---

Critically review the design/plan document identified by $ARGUMENTS. Report only — do not touch any source file (`.cpp`/`.h`/`.script`) at any point in this command, and do not edit the doc itself until Step 4 says so.

## Step 0 — Identify the target doc

$ARGUMENTS names a file path, a partial name, or a topic. Resolve it:
- If it's a path, read it directly.
- If it's a partial name/topic, search `docs/designs/`, `docs/mt/`, `docs/perf/`, `docs/gamma/`, and any path the user mentioned for the best match.
- If $ARGUMENTS is empty or ambiguous between multiple candidates, list the candidates and ask which one — do not guess on a multi-way ambiguity.

Read the full doc before judging anything in it — not just the summary/TL;DR section if it has one.

## Step 1 — Root cause vs band-aid

This is the core check. For the problem the doc says it's solving:

- **Is the root cause actually identified?** The doc should name the mechanism (code path, call chain, or protocol gap) that produces the symptom — not just describe the symptom and jump to a fix. If the doc never traces symptom → cause, that's a finding by itself.
- **Does the fix target the root cause, or does it patch a downstream effect?** Red flags, straight from this project's own history of unwinding exactly this mistake:
  - another guard / retry / strip / defer layered on top of an existing hand-rolled workaround, rather than fixing the workaround's premise
  - suppressing a symptom (nil-checks, error swallowing, "just don't crash here") instead of preventing the state that causes it
  - a fix that would need to be repeated at every other call site touching the same underlying state, instead of being fixed once at the source
- **Architecture alignment (project rule):** does the proposed solution do markedly more than vanilla does for the same visible effect — spawn/destroy where vanilla flips a flag, hand-roll a state machine the engine already runs, force state instead of using the natural show/hide or slot-switch path? If so, that's an architectural mismatch, not an acceptable implementation detail — flag it as a major finding even if the plan is internally consistent.
- **Simplicity:** is this the minimum change that solves the stated problem? Watch for unrequested abstractions, speculative flexibility, or scope creep beyond the actual bug/gap.

## Step 2 — Mod / GAMMA fit (only if the doc is mod- or GAMMA-related)

Detect applicability from the doc's path (`docs/gamma/`, a plan naming a specific mod) or content (references a third-party mod, GAMMA compat, a path under the MO2 root's `mods\`). If it doesn't apply, skip this step entirely and say so in the report.

Check the doc against the project's GAMMA mod-issue triage rules:

1. **Investigate before classify.** Does the doc name the actual offending mod and the specific mechanism in its source (or in our hook surface) that causes the failure? A classification without a named mechanism is a finding.
2. **Correct classification** — mod-specific patch vs general gap:
   - **Mod-specific** is right only when the behavior is something only that mod does.
   - **General gap** is right when several mods could plausibly trigger the same failure through the same structural hole — in that case a per-mod patch is the wrong fix even if it would "work"; flag it and point at the structural alternative.
3. **Fix shape matches the classification:**
   - Mod-specific → one dedicated `xrr_patch_*.script` / config override, scoped to that single mod. Folding multiple mods into one shared patch file is a finding.
   - General gap → a structural change in xrRazom proper, planned as its own clean commit, not mixed with any mod-specific patch.
4. **Protocol changes generalize.** If the doc proposes a new RPC or wire message for mod compat, check it isn't a narrow one-off: does it reuse an existing message (sentinel flag, sub-action byte) or otherwise cover the whole *class* of mod behavior rather than minting a slot that only this one mod will ever use? A new slot for a single mod's single quirk is a finding — name the general mechanism it should have extended instead.

Cross-reference `docs/gamma/HOOK_SURFACE.md`, `docs/gamma/INVESTIGATION_RESULTS.md`, and `docs/gamma/BLOCKER_PLAN.md` if the doc's claims about prior investigation or verdicts can be checked against them.

## Step 3 — Supporting correctness sweep

Check whatever applies to the doc's content; skip what doesn't:

- Engine-file edits sorted into the [three kinds](../../CONTRIBUTING.md#engine-edits): co-op hooks gated by `xrr_engine_bridge.h` predicates (never `Local()`/`Remote()`); ungated engine fixes / features planned as their own commits with a `docs/engine/upstream-divergence.md` row; no format change that spends an upstream version number.
- New/changed net message: does the doc read the next-free slot and `XRR_PROTOCOL_VERSION` from source (`xrr_net_rpc.h` / `xrr_net_handshake.cpp`) rather than assuming a cached number? Does it plan the writer/reader/enum/Lua-handler symmetry, or hand-wave one side?
- Save/load and join-replay: does new state survive a save-load round trip and reach a late-joining peer, or is that gap explicitly acknowledged as deferred?
- Host/peer asymmetry: is each new branch assigned to the correct side?
- Does the doc honor its own stated constraints and any "don't touch X" the user gave for this piece of work?

## Step 4 — Report

Output one of two shapes.

**Pass:** a `### PASS` heading, one paragraph stating why the solution is root-cause-correct and (if applicable) correctly classified/scoped for mod support. Stop — no further action.

**Flaws found:** a `### Flaws` heading with a numbered list, most severe first. Each item: what's wrong, why (tie back to Step 1/2/3), and — where you have one — a concrete better alternative (not just "reconsider this"). Do not silently mix in nitpicks; if something is a nitpick, say so and rank it last.

After reporting flaws, stop and get the user's decision on each one (accept the flaw and a specific resolution, reject it with reasoning, or pick between alternatives you offered — use AskUserQuestion if there are several independent decisions to pin down). Only once every flaw you raised has an explicit resolution may you edit the doc — and only the doc under review, to reflect the agreed resolutions. Never touch source code as part of this command, and do not commit.
