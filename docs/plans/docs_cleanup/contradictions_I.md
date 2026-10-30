# Contradictions: package I

Index of every contradiction the I ledgers found. Per-group tables are in `contradictions_I_TB.md`
(track B), `contradictions_I_W6.md` (wave 6), `contradictions_I_ID.md` (ids and item data) and
`contradictions_I_VB.md` (verbs and loot); the full doc-says / code-does text is in each named ledger's
§5. **Rule for all of them:** the guide states only what the code does.

## Settled by the code (the guide follows the code)

| Ids | Ledger | Short form |
|---|---|---|
| TB1–TB9 | xrr_track_b_possession | "No code" status; fuzzy pickup retired; corpse looting re-closed; ids persist (stable ids); Take All batched; seam is `xrr_on_alife_ids_restored`; owner→owner uses `GE_TRADE_SELL/BUY`; a taken id is not promoted, not renumbered; entities are rebuilt at transitions, ids persist |
| W6-1–W6-9 | xrr_wave6_reparent_verb | Status; `CONTAINER_SNAPSHOT` and `JOIN_WORLD_ITEMS` superseded by rows; avatar-loot defect mechanism changed; `XrrMoveResult` not `bool`; an applied move sets `flCanSave` on; no `mirror_map` rows; restate replaces the corrective re-send; third sentinel `XRR_PARENT_OWN_ACTOR` |
| ID1–ID7 | stable ids, lease | Branch status; seam name and order; `bolts_await_report` added; function names; lease status; `new_game` seam reason; torch fix built by the anim-props model |
| ID8, ID10, ID12, ID13, ID15–ID17, ID20 | item mdata, parts, modular scope, anim props, memory | Apply writes straight into m_data; eight built-ins + patch keys; drain routing wider; mint in `xrr_send_container_ready`; scope status and `STATE_Read` length gate; torch pointer; mint timing |
| ID19 | memory_I_items | Memory: `xrr_peer_mdata.apply` fires `save_state`. Code: only `load_state`; the save fire is `xrr_peer_mdata_prime`. Memory line to go (closeout (d)) |
| VB1–VB26 | verbs and loot | Sender file; `SE_DATA` in the mask; host voicing wider; untracked test; stale comments fixed; free-standing voicing adopted; seam moved into `xrr_peer_take_item`; no-live-item take (VB8 was itself wrong: `xrr_transfer_item` refuses, so the old guide's "no seam and no take" stands; review R1); drop seam built; stash manifest five keys; C++ encoder; contents half withdrawn; corpse status; no `death_dropped` writer; no retired rows; grenade fresh-id fallback gone; destroy timer; bolt predicate renamed; take callback; money copy refreshed by `PEER_PROGRESS`; slot/proto; button gate; `spawn_supplies` guarded; death-strip race fixed; no-op first |

## Open (and where each went)

| Id | Ledger | Why open | Resolution |
|---|---|---|---|
| ID9, ID14 | xrr_item_mdata, xrr_parts_ownership | The docs contradicted their own test status | **User:** all tested in-game; no † |
| ID18 | xrr_anim_prop_items | The anim-props merge (`xrr_merge_pending_item_props`) is built; memory says X10 has "nothing implemented" | Different halves: the merge exists, the expiry is still open. X10 belongs to W1 / `mt/upstream/known_defects.md`; closeout (f) |
| W6-10 | xrr_wave6_reparent_verb | The player-dummy guard on the host's corpse-open arm was planned with the wrap removal and never added | Guide known gap; code-issue row (closeout (e)). **User:** a dead player's body was opened and the gear was fine |
