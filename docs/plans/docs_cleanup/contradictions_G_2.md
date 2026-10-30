# Contradictions — package G, check group 2 (PDA Taskboard, GAMMA session triages, triage memory)

Ledgers: `xrr_pda_taskboard_coop.md`, `gamma_session_triage_2026-10-04.md`,
`gamma_session_triage_2026-10-13.md`, `memory_G_triage.md`. All settled by code unless marked OPEN.

| # | Source | Doc says | Code / tree does | Settled? |
|---|---|---|---|---|
| G2-T1 | Taskboard §1 | modlist lines: 478 = 131, 463 = 132, 293 = 539 | 140 / 141 / 548 (`+` all three); order unchanged | by tree (drift) |
| G2-T2 | Taskboard §1 | `optimized_time_events.script` winner = 293 | the flattened peer matches `G.A.M.M.A. Arti Recipes Overhaul` | by tree |
| G2-T3 | Taskboard §7 | scanning range is per-machine MCM, no sync needed | `xrr_mcm_authority.script` `declare("pda_taskboard", "host")` (f28c19611) — host-authored | by code |
| G2-T4 | Taskboard §6 Part C item 2 | peer `prepare_task` never runs `trigger_fetch_func`; `details_id` stays nil | `xrr_patch_pda_taskboard.script` `prepare_task` calls `xrr_peer_render_fetch_preview` (9355b4ba9); `get_details` asks the original first when a `details_id` exists (a9fb8c619) | by code |
| G2-T5 | Taskboard §6 B2 | long description via `get_fetch_task_description` / `get_task_job_description` | `xrr_peer_task_long_description` reads `task_manager.task_ini` keys; for `*mechanic_task*` this differs from the mod's own board text (suspected defect in the ledger) | by code |
| G2-T6 | Taskboard §4 | 128 Guide Tasks Fix, 477 Tasks Guide Spot, 403 New Tasks are in the off-dialog availability class | none of the three calls `generate_available_tasks` (grep of `D:\GAMMA\mods`) | by tree |
| G2-T7 | Taskboard status line vs `gamma/SUPPORT_STATUS.md` 478 row vs a9fb8c619 | gates 2 partial, 5–7 not exercised / "directly user-verified" / "verified in-game on host + one peer" | — | **OPEN** — ask the user |
| G2-T8 | `gamma/SUPPORT_STATUS.md` 293 row | 293 "user-verified … mod 293 by name", players take tasks from 293's tab | 293's `ui_pda_taskboard_tab.script` / `z_taskboard_overrides.script` are shadowed by 478; 293 supplies only `a_taskboard_utils` and the MCM page; the patch is gated on 478's `pda_taskboard` module | by tree; rewrite the row as "library for 478" |
| G2-T9 | `gamma/INVESTIGATION_RESULTS.md` 478 and 293 rows | REVIEW: does the accept replicate; patch-target collision on `GetTalkingNpc` | resolved: baf3fd5b5 + 5df884710; wrap order settled in `HOOK_SURFACE.md` | by code |
| G2-T10 | `xrr_patch_quests.script` comment above the peer `generate_available_tasks` override | snapshot "refreshed only on dialog (re)open" | also refreshed by every board refresh (`xrr_request_task_availability`) | by code — wrong comment |
| G2-A1 | 10-04 triage F5 | settlement should not run once a host load starts (open) | fixed differently: c8dc6d3f7 server-entity test + `xrr_possession_drop_settles` | by code |
| G2-A2 | 10-04 triage F4 | fix = `flush_se_mutations` skips fixtures not in `s_host_seeded`; two "not covered" sites | `s_host_seeded` gone (rows rework); both sites now reach `xrr_claim_host_id` | by code |
| G2-A3 | 10-04 triage F6b | four giver sites incl. `OnTaskSyncWith` | `OnTaskSyncWith` removed; three sites use `giver_or_nil` | by code |
| G2-A4 | 10-04 triage F4 | "NPCs Die in Emissions for Real" is in the profile | `-265-…` disabled (modlist line 567) | by tree |
| G2-B1 | `guides/quest_task_sync.md` known gaps | `debug_mode_flag_on` latch at join is "known noise" | from a `-dbg` peer it reaches and is saved on a non-debug host (hardcore achievement gate); absent from `kLocalInfoPortions` | **OPEN** — fix the code or fold the consequence into the guide |
| G2-B2 | 10-13 triage F4 | NPC snapshots sent twice on save-load joins (open) | the seed-snapshot queue is gone (fc4c07578) | by code (superseded) |
| G2-B3 | 10-13 triage §8 | `ADOPT-OVER-RELEASED` and `corrective snapshot` lines need fixing | neither line exists any more | by code (moot) |
| G2-M1 | `CLAUDE.md` "GAMMA mod-issue triage" step 3 vs memory `feedback-peer-mutes-share-one-patch` + `xrr_patch_peer_world_init.script` | "One dedicated patch per mod — never fold several mods into a shared patch file" | one shared mute file with rows for several mods, by a standing memory rule | **OPEN** — user decides whether CLAUDE.md states the exception |
| G2-M2 | memory `project-gamma-session-2026-10-14-triage` | `debug_mode_flag_on` leak "harmless when the host also runs -dbg" | true only then; see G2-B1 | by code |
