# Ledger: docs/designs/session/xrr_dbg_pstor_patch.diff

Package S. Prefix `PS` (PS14+). Skimmed, not read line by line, per the brief.

## 1. Verdict

**HISTORY** (confirmed) — delete; git keeps it.

What it is: a single-file patch that *creates* `xrRazom/gamedata/scripts/xrr_dbg_pstor.script` (446 lines),
the Stage 0 measurement harness. Log-only: it walks the actor pstor and m_data, classifies each key with
a hand-mirrored copy of the C++ allowlist (`task_base`, `family_match`, `classify`, a local
`ESSENTIAL_LITERALS`), and wraps `axr_main.make_callback` to time one `save_state` fire. Globals
`xrr_pstor_dump`, `xrr_pstor_dump_enable`; log tags `[PstorDump]` / `[MDataDump]`.

Not applied code: the script is absent from the tree, and `xrr_pstor_dump`, `xrr_pstor_dump_enable`,
`PstorDump`, `MDataDump`, `xrr_dbg_pstor` have zero hits in `src/`, `xrRazom/gamedata/`, `gamedata/` or
any `.ltx` / `.ps1`. Referenced only from docs: the ownership design §3a, the stage-0 results header,
`docs/README.md:143`, the scope doc.

## 2. Facts to fold

None. It is tooling, not mechanism.

## 3. Decisions worth keeping

- Why it was removed (ownership design §3a): it was a second source of truth for the classifier that had
  to be re-synced by hand, and with `ENABLED = true` by default it wrapped `axr_main.make_callback` and walked
  all of m_data after every host save in shipped builds. The lesson ("no hand-mirrored copy of a C++ rule
  in a shipped script") is general; it needs no guide line unless the guide grows a tooling note.

## 4. Open items / known gaps

None. If a future measurement run is needed, the current diagnostics cover most of it without the harness:
`xrr_pstor_dump_dropped` (dropped essential names), `SyncJoinActorPstor` / `JoinActorPstor` counts,
`xrr_peer_mdata.dump_timing` / `dump_sends`.

## 5. Contradictions

- **PS14 "`git apply` it to bring the probe back" (ownership design §3a, stage-0 header).** The patch still
  applies (it only adds a file), but its classifier mirrors the 2026-08-14 rules and its m_data probe
  predates the sweep; a re-applied harness would measure against stale rules unless re-synced — the exact
  defect it was removed for. Treat the instruction as stale; do not carry it into the guide.

## 6. In-game test status

None claimed by the file itself (the runs are in the stage-0 results ledger).

## 7. Drop list

The whole file.

## 8. Code findings

(a) None. (b) None.

## 9. Stale claims in other docs

- `docs/README.md:143` row ("Appliable patch restoring the stage 0 actor-pstor measurement script") — goes
  with the file.
