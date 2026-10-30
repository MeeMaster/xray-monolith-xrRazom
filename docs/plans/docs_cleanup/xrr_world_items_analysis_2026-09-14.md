# Ledger: docs/audits/xrr_world_items_analysis_2026-09-14.md

Package C, target `docs/guides/code_architecture.md` (the item-fact module split: which file owns
what). Paths relative to `src/xrGame/xrRazom/`.

## 1. Verdict

**HISTORY confirmed.** `sync/xrr_world_items.{h,cpp}` no longer exists. The split landed as
cb8305485 (2026-09-15, "The world-item channel becomes four modules, and eleven of its facts stop
lying"), and since then the join/rows work removed whole concerns the audit describes: the
ground-item join bulk and the explosive authoritative reconcile (1238a7dce, stage 3), the
online-edge announcements and `s_spawn_fixed` (976f8fa55, stage 7b-2, replaced by creation rows
and `xrr_queue_client_flags`). **No §1 finding and no §5 row still stands** in the current tree
(checked below). Nothing to fold but the module map (§2) and two shape decisions (§3). The doc's
own status line ("implemented, uncommitted, not yet run in-game") is stale; the code shipped.

## 2. Facts to fold (module map, item-fact channel)

- **`sync/xrr_item_facts.{h,cpp}` — shared vocabulary.** Header: "The host states what happened to
  an item entity — ITEM_SPAWN, ITEM_MOVE, ITEM_REMOVE, ITEM_STATE — and every peer lands the fact
  on its own copy, which lives at the same id." Holds `XrrHolderClass` / `XrrHolder` /
  `xrr_classify_holder(u16)` (one parent classifier, alike on both machines),
  `xrr_container_kind(CObject*)`, `XrrItemPlacement`, `xrr_item_snapshot_of_se`, `xrr_item_shell`,
  the frame-clocked queue shape `XrrDeferred` + `xrr_drain_deferred`, `xrr_log_budget`, and the one
  clear `xrr_item_facts_clear(reason)` (host clear + peer clear + `xrr_intent_clear_all_inflight`).
- **`sync/xrr_item_facts_host.{h,cpp}` — the host's emit side.** Header: every entry point is a
  no-op off-host, outside a session, or with no world (one preamble, `host_session()`). Owns the
  suppression ledger (`xrr_suppress_world_item`, `xrr_world_item_route`, `spawn_only` entries
  swallow only a duplicate ITEM_SPAWN), the quest-consume window (`xrr_arm_quest_consume_window`,
  `removal_cause_for`), channel membership (`xrr_item_rides_world_channel`), the engine seams
  (`xrr_on_world_item_reject` / `_online` / `_taken` / `_offline` / `_destroy`,
  `xrr_on_item_created_in_parent`, `xrr_on_host_alife_item_release`,
  `xrr_on_container_item_arrived`, `xrr_on_item_shell_frozen`), the one ITEM_SPAWN writer
  `xrr_write_item_spawn`, `xrr_broadcast_item_state` / `xrr_forward_item_state`,
  `xrr_restate_item_to_sender`, `xrr_creation_row_flags`, and its ticker
  `xrr_item_facts_host_tick`.
- **`sync/xrr_item_facts_peer.{h,cpp}` — the peer's apply side.** Header: "Ids are the host's on
  both machines, so a copy that cannot take a fact is kept rather than replaced." Owns the fact
  handlers (`xrr_handle_item_remove`, the ITEM_STATE / MOVE / SPAWN handlers), parent resolution
  (`resolve_fact_holder`), ground copies (`xrr_place_ground_item`,
  `xrr_release_ground_item_copy`), parented spawns and their park queue
  (`xrr_park_parented_spawn`), physics placement (`xrr_queue_world_item_fixup`,
  `xrr_queue_client_flags`), the in-flight move queue, and the verb call `apply_item_move` →
  `xrr_move_item`.
- **`sync/xrr_item_join.{h,cpp}` — only player inventories now** (`xrr_send_join_player_items`).
  Every other object reaches a joiner as save rows (`sync/xrr_world_rows.*`) and, mid-session, as
  creation rows (`sync/xrr_creation_rows.*`).
- **Neighbours in the item domain** (one line each, for the map): `sync/xrr_possession.*` (the
  parent-transfer verbs `xrr_transfer_item` host / `xrr_move_item` peer; owns `flCanSave`),
  `sync/xrr_item_snapshot.*` (`XrrItemSnapshot`, `xrr_spawn_item_with_snapshot`),
  `sync/xrr_item_se_data.*` (per-item Lua state that travels with an item),
  `sync/xrr_entity_release.*` (online-safe teardown: `xrr_release_entity`,
  `xrr_destroy_client_object`), `sync/xrr_container_intent.*` / `sync/xrr_container_sync.*`
  (containers; see that ledger), `net/xrr_item_intent_send.*` (peer ITEM_INTENT writers).
- `XrrItemRemoveReason` (`net/xrr_net_rpc.h`): `DESTROY = 0`, `RETIRE = 2`, `CONSUME = 3`; "every
  reason releases the local copy" — the receiver (`xrr_handle_item_remove`) does exactly that and
  logs the byte; CONSUME's effect is the host dropping the PeerDb record at the emit.

Most of this belongs in the item-sync guide; package C needs the file map and the one-line role of
each, and should link to `docs/guides/` item sync for mechanism.

## 3. Decisions worth keeping

- **One concern per module, sided by file**: emit (host), apply (peer), shared vocabulary, join.
  The audit's root finding was one unsided file with one unsided tick and twin clears; the split
  answers it with a host tick, a peer tick and one `xrr_item_facts_clear`.
- **One parent classifier on both ends** (`xrr_classify_holder`), so the host's "will I emit for
  this parent" and the peer's "will I accept it" are one question.
- **One queue shape** (`XrrDeferred` + `xrr_drain_deferred`: waits one frame, retried per tick,
  dropped loudly at its deadline) and **one log budget** (`xrr_log_budget`: routine verdicts are
  capped, never silent).
- **A peer keeps a copy that cannot take a fact** (verb refusal logs and keeps; the host's next
  fact lands on it) instead of releasing and re-minting.

## 4. Open items

None from this source. (§1 findings: 1, 10 subject removed with the join explosive reconcile; 2
`s_spawn_fixed` gone; 3 refusal keeps the copy, `apply_item_move`; 7 creation drain pops the
suppression entry, `apply_pending_creation`; 9 refusals no longer consume `s_state_lines`; 11 the
ledger now has writers in `net/xrr_rpc_player_sync.cpp`, `sync/xrr_possession.cpp` and a reader in
`sync/xrr_creation_rows.cpp`; 4 `spawn_item_into_parent` re-parents a same-section copy through
`xrr_move_item`; 5 the verb no longer poses a world move, only the console spike in
`sync/xrr_possession.cpp` queues its own fixup ("Posing a world move is the fact handler's job");
6 `link_existing_copy` takes the `XrrItemPlacement` and applies it via `apply_placement_to_copy`;
8 `broadcast_item_spawn_to` has no null guard, but every caller passes an `se` already tested
non-null or through `xrr_item_rides_world_channel`, which rejects null.)

## 5. Contradictions

See `contradictions_C_2.md` C2-18 … C2-19.

## 6. Code comments

None wrong found in the files checked.

## 7. Suspected code defects

None.

## 8. Questions for the user

None. (In-game status of cb8305485 is not recorded in the doc; the later item-fact authority work
shipped in v1.4 per memory, so no † question is worth asking for a HISTORY doc.)
