# Contradictions: package C

Index of every contradiction the C check agents found. The doc-says / code-does pairs are in
`contradictions_C_1.md` (ADR-001, the manager audit, CLAUDE.md), `contradictions_C_2.md` (separation plan,
cleanup plan, container split, world-items audit) and `contradictions_C_3.md` (step 2, datapack, handoff, the
385427c39 session). **Rule for all of them:** `guides/code_architecture.md` states only what the code does.

## Settled by the code (the guide follows the code)

| Ids | Short form |
|---|---|
| C1-1, C1-2 | Message table: `.h`, no value column, no retired rows, the compiler numbers rows; reordering is safe through the HELLO fingerprint (supersedes "stable numbers as policy") |
| C1-3, C3-14 | The rank/rep/stats/condition cluster went to `sync/xrr_peer_report.*`, not `xrr_relation_sync` |
| C1-4, C2-8 | `XrrNet()` was split (`XrrMcm()`, `XrrPda()`, teleport and blobs on `XrrPlayers()`); separation plan's "C4 open" is done |
| C1-7, C1-8, C3-13, C3-18 | All measured figures are history; the intent-clear drift is fixed (`xrr_item_facts_clear` on both paths) |
| C1-10, C1-11, C1-12, C1-13 | Audit flaws closed: `XrrLink`; role objects; no `OnLoadLevel` round trip; teleport host-gated |
| C2-1, C3-8 | No Lua-state cache at all |
| C2-2 | `end_session` guard uses `m_link.has_parked_lost_conn()`; the eco tier reset is in `XrrWorldEntry::reset` |
| C2-3, C2-4, C3-15 | `XrrHostTransition` is a file static behind `xrr_host_transition()`, not a member; `begin()` takes no argument |
| C2-5, C2-6 | Grenade / NPC-hit writers are bridge entry points; mutant-loot writers are in `sync/xrr_mutant_loot_sync.h` |
| C2-7, C3-1, C3-11 | Senders were re-filed (the step-2 "relocation killed" verdict was reversed); seven stay with no private-state reason (known gap) |
| C2-9 | The world-entry Lua round trip is gone; only the explicit-phase redesign is unbuilt (user: future improvement if shown beneficial) |
| C2-10 | `peers()` carries no host-only comment; the teleport guard is host-gated first |
| C2-11 | Six access blocks, not ten; the NPC inventory queue is gone |
| C2-12 | Four guard scopes, not "one mechanism" (two apply scopes, two news depth scopes incl. `XrrNewsBroadcastShare`) |
| C2-13, C2-18, C2-19 | `xrr_world_items.cpp` is gone (split, then shrunk by rows) |
| C2-14, C2-15, C2-16, C2-17 | The container snapshot channel was removed (fc4c07578); open → ready only; four tickers; facts-host includes container_sync; `s_pending_props` is still never cleared (code-issue row) |
| C3-2, C3-3, C3-4, C3-5 | Step 2's "stays on the manager" list is stale: link, transition, world entry and the guards all left |
| C3-6, C3-7, C3-9, C3-10 | Step 2 §7 findings closed |
| C3-12 | CLAUDE.md's naming rule (domain-first; `xrr_send_<domain>_*` equally fine) is the live one |
| C3-16 | `xrr_gns_lane_separation.md` already speaks of `XrrSendChannel` in the past tense |
| C3-17 | Datapack's public members and raw `send_to_host_*` are gone |
| C3-19, C3-20, C3-21 | 385427c39 fixes superseded by rows and the no-mint rule |
| C3-22 (ledger, found by the writer) | Step-2 ledger §2 "Container-sync split" says container_sync keeps the snapshot channel and reconcile; `CONTAINER_SNAPSHOT` / `xrr_reconcile_set` have no hit in `src/`. The guide follows the container-split ledger |

## CLAUDE.md wording (proposals in closeout_C (f))

| Id | Doc says | Code does |
|---|---|---|
| C1-5 | "Adding a message" step 3: reader = "`dispatch_one` switch case" | `dispatch_one` wraps `dispatch_typed`: pre-gates, six domain dispatchers, a residual switch |
| C1-9 | "`xrr_engine_bridge.h` (the *only* header engine files include)" | `xrEngine/x_ray.cpp` also includes `net/xrr_net_init.h` (decl-only, commented) |

## Open → settled by the user (2026-10-30, one batch)

| Id | Question | Answer | Where it went |
|---|---|---|---|
| C1-6 | ADR Step 3 "proven feasible", no artifact | "potentially investigate later, harness is main" | guide Known gaps, "Later investigation" |
| — | ADR Step 1 | "highly outdated, retire" | dropped; F6 etc. stay as known gaps; step-1 design doc: governing session (closeout (b)) |
| — | The ADR as a whole | delete | deleted; decisions → guide, open items → Known gaps |
| — | D4 "no dual-model flag" | fold | guide "Migrations are hard cut-overs" |
| — | Seven stateless senders | "not sure ADR still stands" → recorded as a known gap | guide Known gaps |
