# E phase 2 — `docs/engine/alife-objects-ids.md` write report

## What changed, per section

- **Contents:** the "Deferred and id-keyed queues" line now names the deadline rule.
- **Ids:** tail block = 255 ids (`0xFF00..0xFFFE`, row 5); new paragraph on stamps (`TimerAsync()` vs
  `FreeID(id, 0)`), lowest-index tie-break, LIFO within a block, vanilla's reliance in
  `CALifeSimulator__create`, xrRazom's `FreeID(id, 0)` callers (row 1); "online ↔ offline keeps the id"
  gains the restamp side fact (row 1); new "two asserts mean different things" + `HOST_ID_RESERVE`
  paragraphs (row 1); "the peer mints ids only for its own actor's items" replaced — every fresh peer
  mint draws the lease (actor items, `mint_local_bolt`, task shadows, squad beacons) (row 4 / E-S3);
  link to `world_sync_creatures.md#records-not-rows` under the stand-in bullet (row 4).
- **Create, spawn, register:** one-line pointer from "`OnClient()` protects nothing" to
  `networking.md#the-game-type-stays-single` (single-game-type audit).
- **Release and destroy:** new `! ERROR on rejecting: entity not found` paragraph — vanilla code, a
  reject for an already-destroyed id, sender untraced, X12 link; no "noise" (row 3 / E-S2). "Only the
  avatar's local bolt is minted" → "An NPC mirror never gets a minted weapon" + pointer to §Ids (row 4 /
  E-S3). New vanilla `_ALIFE_UNREGISTER` → `server_entity_on_unregister` paragraph with the observe-only
  decision (modding-book), and the known gap that `_G.alife_release` never raises it (vanilla-substitution
  H1).
- **Online and offline:** link to `world_sync_creatures.md#the-engine-facts-squads-rest-on` (row 4);
  "zones never switch offline" and "`client_data` survives only where `keep_saved_data_anyway()` is true"
  with the corrected class list (row 5 / E-S1).
- **Saving:** smart-terrain job state rides the row; statics have no persisted pstor (mechanism);
  `se_actor_on_STATE_Write/Read` carries no bytes (row 5, modding-book decision).
- **Items:** modular-scope `m_cur_scope` STATE byte, vanilla re-roll + xrRazom sync (row 2).
- **Deferred and id-keyed queues:** the frame-deadline rule (with the `PendingParentedSpawn` frame shape
  as its example) + pointer to `threads-timing.md#frame-time-during-a-join`; mirror setup (no deadline,
  bounds, load-hold by design); mirror weapon change (no deadline, `cancel_pending_arm` bounds); deferred
  item props (wall-clock, 120 s while the holder is awaited, † on the join-stall clause); why props keep a
  deadline; one-line pointer to `../audits/deferred_state_timer_audit_2026-08-29.md`.

## Ledger facts deliberately not written

- Measured stall frames (30410 / 11335 ms, 15.7 s window) → threads-timing.md writer.
- `networking.md` join-flow pointer (deferred audit) and the "game type stays single" section → other writers.
- A5–A7 + the three unclassified parks (creation-row, mirror claim retry, squad-row) → the rewritten
  audit doc; A7 grenade "raise, never remove" decision belongs there, not here.
- The audit's (c) settle-cap list and (b) diagnostics: no durable value (ledger).
- A1 "reason 3" (reconcile counts pending entry as present): moot, code gone.
- `CScriptGameObject::Weapon_SetCurrentScope`: no binding, no caller.
- Row 2 "solo change signed off as ungated SP edit": row T's, not E's; only the behaviour ("solo keeps the
  optic across offline") is stated.
- Modding-book O6 (DLTX) → `ui-dxml-fonts.md` per lead decision; no other "Facts for other engine docs"
  row is routed here.
- Vanilla-substitution H2–H7, M2, M7–M9, L1 and their code_issues rows; `actor-avatar-npc.md` E-VS1 and
  the two known gaps there → other writers / close-out.

## Close-out items

- code_issues row: `_G.alife_release` never raises `server_entity_on_unregister` (H1, solo too) — the doc
  states it as a known gap only.
- E-S2 unsettled: whether the reject line is harmless or X12's double release needs a log trace.
- The squad engine-facts block is vanilla and belongs in `engine/` by the docs rule; linked, not moved —
  move it at the structure step with the guide's owner.
- Memory note `project-deferred-timer-fix-round.md`: repoint to this section (proposed text in the
  deferred ledger).
- X12 has no heading anchor; the link targets the file.
