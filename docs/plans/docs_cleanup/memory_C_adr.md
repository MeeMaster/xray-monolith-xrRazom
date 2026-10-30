# Memory check: package C (architecture ADR)

Notes checked: `project-architecture-adr.md`, `project-step1-lifecycle-design.md` (user memory dir). Paths
relative to `src/xrGame/xrRazom/`. Home: **G** = guide `code_architecture.md`, **A** = ADR remainder, **M** =
stays in memory, **X** = drop.

## project-architecture-adr.md

| Fact | Status | Home |
|---|---|---|
| ADR rejects layered/DI patterns (one impl per interface, virtual dispatch on per-tick paths, fights the engine) | confirmed (decision, `xrr_architecture_direction.md`) | G (decisions) |
| "instead three invariants: lifecycle contract, NetManager shrink, test seam" | stale: the ADR names **four** (adds the message table) | X (the ADR itself says it) |
| Step 4 shipped as the compiler-numbered message table (b4a39007f, PR #52) | confirmed in tree: `net/xrr_msg_table.h`, no value column, `xrr_msg_table_fingerprint` in HELLO. Commit/PR refs not checked (not tree-verifiable) | G (mechanism) / M (refs) |
| Step 2 implemented | confirmed: 2a/2b/2c landed; `net/xrr_net_manager_send.cpp` gone; `XrrLink`, `XrrWorldEntry`, `XrrHostTransition` extracted. Residue: seven stateless senders still on the class (`rpc_sleep_request`, `rpc_sleep_begin`, `send_peer_quicksave_request`, `send_peer_load_last_save_request`, `broadcast_game_saved`, `send_client_ready`, `send_peer_goodwill`) | G (what moved) / A (residue) |
| Step 1 designed, proposed only | confirmed: no `core/xrr_subsystem.h`, no `XrrSubsystem` / `XrrGuard` | A |
| "the cleanup round may not land in one update; design should hold as code changes" | intent, not checkable | M |
| Wire-symmetry audit still owed (AiStateMask bit × width; writer vs reader across the seven dispatch files) | confirmed owed. "Seven dispatch files" is stale shape: `dispatch_typed` + six `xrr_dispatch_*_msg` in `net/xrr_rpc_*.cpp` + residual switch, writers now in domain modules (`xrr_net_manager_send.cpp` gone) | A |
| Whether step 3 was built beyond the proof is not recorded | settled: **not built** (no test vcxproj, no `*test*.cpp`; `AiStateMask` still in `net/xrr_net_rpc.h`). `tools/xrr_test` is the in-game Lua harness, a different seam | A; update memory |
| Step 1 is net line-positive (+150–250); justify on one declared scope per module | design estimate, unbuilt; not re-measurable | A |
| Four lifecycle scopes, level scope two-phase (`on_level_objects_removed` after `net_Stop`) because emptying mirror maps in phase 1 crashes | confirmed: `XrrNetManager::reset_level_state` (phase 1, `m_mirrors.begin_level_teardown`) / `on_level_objects_removed` (phase 2, `m_mirrors.clear`); header comment states the crash reason. Nuance: extra seams exist — `set_game_loaded(false)`, `XrrWorldEntry` / `XrrHostTransition` `reset_for_level` | G (two-phase teardown) / A (seam list) |
| "`update()`'s ~40 ticks run under nine different guards, so a flat registry loop is wrong" | stale shape: `update()` is now `service_session_lifecycle` + named steps, each owning its guard. Guards today: `game_live`; host && live && peers; same && not settling (`run_host_broadcasts`); !host && live && connected (`run_peer_physics`); live && !pending_world_sync && role reach (`run_player_streams`, `tick_peer_world_entry`); live && (host \|\| connected); `is_session_active()`; unconditional (PDA/squad, health). Conclusion (no flat loop) still holds | A (if Step 1 is kept) |
| Step 3 proven: console exe linked against prebuilt `xrCore.lib`, `mem_initialized=0` | **claim only** — no artifact in the tree; cannot be re-verified | A (as a recorded probe result) / M |
| Link to `gotcha-subagent-returned-stub-output` | memory-only | M |

## project-step1-lifecycle-design.md

| Fact | Status | Home |
|---|---|---|
| Designed and grounded 2026-08-31, deferred the same day; doc status `proposed` | design doc exists (`docs/designs/architecture/xrr_step1_lifecycle_contract.md`); deferral is history | M (dates) / A (status) |
| "teardown has no live issues" | still consistent: audit F2/F3/F4 (the live/narrow teardown defects) are fixed by the role objects | M |
| Design details (one central table, rows as reset units, `SS_EARLY` anchored on the socket close, session order ≠ level order, exception list) | in the design doc, not built | A (pointer only) |
| Revisit only if a teardown leak bites | intent | M |
| "intent-clear drift exemplar (level-only cascade in `xrr_world_items.cpp`) is deliberately unfixed by 1a" | **stale**: `xrr_world_items.cpp` does not exist; `xrr_intent_clear_all_inflight` is now cascaded from `xrr_item_facts_clear` (`sync/xrr_item_facts.cpp`), which runs on both the level path (`clear_level_sync_state`) and the session path (`reset_session_modules`). The drift is fixed | X (update memory) |

## Memory updates to propose

- `project-architecture-adr`: four invariants not three; Step 3 not built (probe left no artifact); Step 2
  residue = seven senders; wire audit anchors changed.
- `project-step1-lifecycle-design`: drop the intent-clear sentence (fixed); add "premise shifted — role objects
  `XrrWorldEntry` / `XrrHostTransition` and the named `end_session` steps landed first".
