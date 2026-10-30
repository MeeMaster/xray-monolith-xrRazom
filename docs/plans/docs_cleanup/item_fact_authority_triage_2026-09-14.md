# Ledger: docs/audits/item_fact_authority_triage_2026-09-14.md

Package I, target `docs/guides/item_sync.md` (known gaps, if anything stays open). `FP` =
`src/xrGame/xrRazom/sync/xrr_item_facts_peer.cpp`; `PO` = `src/xrGame/xrRazom/sync/xrr_possession.cpp`.

## 1. Verdict

**HISTORY → delete.** The death-strip race is **not live**: the peer's `ITEM_REMOVE` handler no longer
classifies the holder (fixed in `fcea9c396`, shipped v1.4). Every §6 open item is either fixed in code
(the verb's refusal logging) or belongs to retired machinery (`reconcile_set`, `adopt_fail`, the
creation census). Nothing goes to item_sync's known gaps. One standing decision (facts carry no
detection payload; the peer applies, it does not re-judge) is worth a line in the guide's Rules, and
two engine-level claims are now wrong in other docs' territory (§9).

## 2. Facts to fold

- **The peer releases a removed item wherever it sits** (`xrr_handle_item_remove`, `FP`): ground copy
  → `xrr_release_ground_item_copy`; parented → `xrr_release_entity` "wherever it sits, our own inventory
  included: the host decided from the authoritative view". A removal naming a non-item is logged as a
  divergence and kept. **[in: world_sync_objects "Item facts"]** only as "`ITEM_REMOVE`: a removal, with
  its cause"; item_sync **[missing]** the rule → one line in "Rules": *the peer applies a host fact, it
  does not second-guess it from its own (laggier) view of the holder*.
- **The move verb's order** (`xrr_move_*` verb in `PO`): no-op test (`already parented — no-op`) runs
  *before* any look at the local copy; then `mid-destroy … refused … divergence`; then `online with no
  object yet … in flight, deferred` (parked); then the live-item and section self-consistency checks.
  This is the audit's §6 ask ("the refusal line has to say which, and print the CSE parent"), done.
  **[missing]** in item_sync; belongs in "Logs and debugging" (three lines) — or in world_sync_objects
  (W1), which owns item facts. Suggest item_sync "Logs and debugging", since a peer looting is where it
  shows.
- **NPC inventories are host-authored; peers never roll loadouts**: `CSE_ALifeHumanAbstract::spawn_supplies`
  returns on `xrr_is_peer_session()` (`alife_human_abstract.cpp`), and `CSE_ALifeObject::spawn_supplies`
  returns under `xrr_peer_world_build_active()` (`alife_object.cpp`). **[in: world_sync_creatures]**
  (the first); item_sync needs nothing.
- **The 12 `! ERROR on rejecting: entity not found` host lines are vanilla** (`alife_release` →
  `alife():release(se, true)` destroys the server entity under a live client object; the later drop
  fails in `Process_event_reject`). Reproducible in single-player. **[missing]** anywhere I checked;
  belongs in `engine/alife-objects-ids.md` (release and destroy) as a "vanilla noise" line — package E,
  not I. Not verified beyond the audit's reading (not re-traced here).

## 3. Decisions worth keeping

- **A peer-side fact handler lands the fact or alarms; it never drops it on its own liveness view**
  (memory `project-peer-item-fact-authority.md` "How to apply"). The audit is the evidence: the old
  peer-side holder classification discarded 1871 removals in one session. → item_sync Rules (or
  world_sync_objects decisions, W1).
- **No detection payloads on facts** (e.g. a section on `ITEM_MOVE`): the fix removes the producer of
  stale copies instead (memory note). `ITEM_MOVE` still carries no section (`PO` comment "Self-consistency
  only: a caller that knows the section checks it itself"). → same place, one clause.

## 4. Open items / known gaps

| Item | Code confirms open? | In-game status claimed | Home |
|---|---|---|---|
| Death-strip race (peer discards parented removals during a death) | **no — fixed** (`xrr_handle_item_remove`, `FP`) | v1.4 GAMMA session G1/G6/G8/G10/G11/G13 pass (memory) | none |
| Verb refusal cannot tell "not yet spawned" from `getDestroy()` | **no — fixed** (split messages, CSE parent printed, no-op first) | — | none |
| `adopt_fail` counted, never acted on | moot: no `reconcile_set` / `adopt_fail` in the tree | — | none |
| `live_npc_parent` creations no peer is told about | census gone (grep); whether creation rows / `xrr_on_item_created_in_parent` now cover items created inside a live NPC is W1's to confirm (world_sync_objects says the ruck is voiced) | — | W1 re-check, not item_sync |
| Teardown `ENQUEUE` log cap | gone (grep) | — | none |
| H1 peer log overwritten | n/a (forensics) | — | drop |

## 5. Contradictions (prefix VB)

- **VB24 `CSE_ALifeObject::spawn_supplies`.** Audit §4: "deliberately not guarded — suppressing it would
  shift world-build id allocation". Code: guarded under `xrr_peer_world_build_active()`
  (`alife_object.cpp`): the peer builds its world from the host's rows. Settled by code (connect-spawn,
  W1).
- **VB25 death-strip race.** Audit §2 describes the peer classifying the holder. Code: no
  classification (fixed). Settled by code (the audit itself records the fix).
- **VB26 refusal-before-no-op.** Audit §3: the liveness check short-circuits before the
  `cur_parent == want_parent` no-op. Code: no-op test first. Settled by code.

## 6. In-game test status

- README row: `reference` (no †).
- Memory `project-peer-item-fact-authority.md`: steps 1–4 + eject-queue retirement committed
  `040505979`, shipped v1.4, after one GAMMA session (G1/G6/G8/G10/G11/G13 pass on the log; G12 never
  triggered). NPC_DIED `drop_npc_inventory` committed, "untested in-game".
- **Questions for the user:** none for this source. (The memory note's quit-CTD gate and the
  `drop_npc_inventory` gate are package W1's / memory's, not item_sync's.)

## 7. Drop list

- Everything: log pairing method (the general rule — attribute each install by its `cwd` line — is
  already in `CLAUDE.md` "Logs"), the `sigaret_for_nps` icon story, all line-number evidence, the
  refusal census, §5 withdrawn bootstrap divergence, §6 forensics.

## 8. Code findings

(a) Wrong code comments: none found in `xrr_handle_item_remove` or the move verb.

(b) Suspected defects: none.

## 9. Stale claims in other docs

- Memory `project-peer-item-fact-authority.md` cites "evidence `docs/item_fact_authority_triage_2026-09-14.md`"
  (old path, and the doc is being deleted) and "plan `docs/plans/xrr_peer_item_fact_authority.md`"
  (now `docs/designs/peer-authority/xrr_peer_item_fact_authority.md`, W1's source). Close-out repoints.
- `docs/engine/alife-objects-ids.md` (E): check it does not repeat the audit's "`CSE_ALifeObject::spawn_supplies`
  is deliberately unguarded" (grep found no such sentence; the line at "spawn_supplies rolls a…" is about
  RNG). Nothing to fix found.
