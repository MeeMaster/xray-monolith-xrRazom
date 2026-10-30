# Ledger: docs/handoffs/xrr_step2_decoupling_grounding_task.md

Package C, target `docs/guides/code_architecture.md`. Task spec for the three-wave grounding pass that
produced `xrr_step2_netmanager_decoupling.md`.

## 1. Verdict

**HISTORY → delete.** Ran and delivered (2026-09-01); the output doc and everything after it landed. No
live instruction. Two process decisions are worth one line each in the guide's decisions (§3); the
constraints overlap the step-2 ledger §3 and should be folded once, from there.

## 2. Facts to fold

None (its fact base is the datapack's §0, superseded).

## 3. Decisions worth keeping

- **Split by state ownership, never by architectural layer** (Anti-patterns: "a layer split is an imported
  vocabulary — Option B under a new name"). The codebase splits by domain everywhere. Still honoured
  (`XrrLink`, `XrrHostTransition`, domain senders). Fold once, via the step-2 ledger.
- **Success is not line or method count**; it is whether each cluster's state and logic can be named and
  whether the split makes a defect class impossible. Fold once.
- **"A migration that is also a fix is neither"**: behaviour-neutral moves, fixes in their own commits.
  Fold once (step-2 ledger §3).
- **Negative results are required output**: a cluster map with no rejected clusters means the analysis fit
  the data to a conclusion (Acceptance 3). Process advice for design docs; belongs in a design-doc
  checklist, not the code guide. Drop unless the user wants it.
- **Not to keep:** the one-off "Fable orchestrates" override of CLAUDE.md's subagent rule, explicitly
  "for this task only"; CLAUDE.md's standing rule (never Fable) stands.

## 4. Open items

None.

## 5. Contradictions

- **C3-18** Fact base / "Why this exists": "~197 method definitions across 8 TUs", header 1,244 lines vs
  code: ~86 defs across 4 TUs (`xrr_net_manager.cpp`, `xrr_net_level_change.cpp`,
  `xrr_net_send_level.cpp`, `xrr_net_script.cpp`), 355-line header. History.

## 6. Code comments

None.

## 7. Suspected code defects

None.

## 8. Questions for the user

None.
