# Ledger: docs/designs/architecture/xrr_container_sync_split.md

Package C, target `docs/guides/code_architecture.md` (the container-sync split, which file owns
what in the item/container domain). Paths relative to `src/xrGame/xrRazom/`.

## 1. Verdict

**FOLD confirmed, but most of the doc describes a file that no longer exists in that shape.** The
split landed (83f170b83, 2026-09-26) as planned. Then fc4c07578 (2026-10-21, "host objects exist
on peers at the host's id or not at all", stage 7b-3) **removed the whole snapshot channel** that
§6 says `xrr_container_sync.cpp` keeps: `CONTAINER_SNAPSHOT`, chunk reassembly,
`xrr_reconcile_set` and its statics, the corpse and NPC snapshot deferrals. Opening a container is
now `CONTAINER_OPEN` → `CONTAINER_READY` (flags, money, trade cfg, never items); item content
rides rows and item facts. Fold the split as built **today** (§2) and the decisions that still
bind (§3); drop the pushback narrative, line refs, the verification plan and everything about the
reconcile/snapshot channel.

## 2. Facts to fold (who owns what, now)

- **`sync/xrr_container_sync.{h,cpp}` — the container-open channel, peer request to host
  answer.** `xrr_request_container_open` (bridge seam), `xrr_request_container_contents`,
  host `xrr_send_container_ready` (+ `xrr_schedule_deferred_box_send` /
  `xrr_tick_deferred_box_send` for a box whose spawn is still landing, and
  `xrr_schedule_trader_ready` / `xrr_tick_deferred_trader_ready` / `xrr_npc_inventory_converged`
  for a trader), peer `xrr_receive_container_ready`, the UI refresh queue
  (`xrr_schedule_container_refresh` / `xrr_tick_container_refresh`), synced-container TTL
  tracking (`xrr_mark_container_synced` / `xrr_is_container_synced`), the open-partner refresh
  (`xrr_note_open_partner` / `xrr_refresh_open_partner_on_arrival`), the deferred item-props
  queue (`xrr_defer_item_props`, `xrr_defer_child_props`, `xrr_merge_pending_item_props`,
  `xrr_tick_pending_item_props`), and `xrr_clear_synced_containers`.
- **`XrrSnapKind` (`Box=0, Corpse=1, Npc=2`)** is the `CONTAINER_OPEN` / `CONTAINER_READY` kind
  byte (`sync/xrr_container_sync.h`); `CONTAINER_READY` flag bits `XRR_READY_TREASURE`,
  `XRR_READY_NONEMPTY` are declared there. Wire layout belongs to the item/container guide, not
  package C.
- **`sync/xrr_container_intent.{h,cpp}` — everything that originates or applies a container
  ITEM_INTENT op.** Peer: the suppression map (`xrr_suppress_if_container`,
  `xrr_is_container_transfer`, `xrr_tick_container_suppression`), routing seams
  (`xrr_route_transfer_item`, `xrr_route_ground_pickup`, `xrr_route_weapon_unload`), take
  batching (`queue_container_take`, `xrr_tick_intent_takes`: a Take-All becomes one message per
  container), the PUT sender `xrr_notify_container_move`, and `xrr_send_container_detach_addon` /
  `_mutate` / `_unload` / `_disassemble`. Host: `xrr_held_item_by_id` + `XrrItemResolve` (shared
  with `sync/xrr_trade_sync.cpp`), `xrr_apply_container_take` / `_put`,
  `xrr_host_container_detach_addon` / `_unload` / `_disassemble`, `xrr_on_box_item_added` /
  `xrr_on_npc_item_added`. The engine seams among these (`xrr_suppress_if_container`,
  `xrr_notify_container_move`, the three `xrr_route_*`, `xrr_on_box_item_added`,
  `xrr_on_npc_item_added`, and `xrr_request_container_open` in container_sync) are declared in
  `core/xrr_engine_bridge.h` (grep-verified).
- **`XrrIntentContKind` (`XRR_CONT_BOX/CORPSE/GROUND/NONE`)** is a separate enum from
  `XrrSnapKind`, declared in `net/xrr_net_rpc.h` beside `XrrItemIntentOp`, forward-declared with
  its fixed underlying type in `sync/xrr_item_facts.h` and `sync/xrr_container_intent.h`.
- **`xrr_container_kind(CObject*)`** (`sync/xrr_item_facts.{h,cpp}`) is the one container
  classifier for live objects, beside `xrr_classify_holder(u16)`; used by
  `net/xrr_item_intent_send.cpp` and `sync/xrr_item_facts_host.cpp`.
- **`sync/xrr_item_facts_host.cpp`** owns `xrr_on_weapon_magazine_unloaded` (ITEM_STATE push) and
  the eager box loot (`xrr_mark_box_pending_loot`, `xrr_tick_pending_box_loot`).
- **`sync/xrr_item_snapshot.cpp`** owns `xrr_spawn_item_with_snapshot`.
- **`sync/xrr_entity_release.{h,cpp}`** owns `xrr_destroy_client_object(u16)` (the renamed
  `xrr_force_destroy_object(u16)`); the Lua global stays `xrr_force_destroy_object`, bound to the
  gated wrapper `lua_gated_force_destroy_object` (`net/xrr_net_script.cpp`).
- Every container/intent ticker is called from `XrrNetManager::run_frame_polls` region of
  `update()` (`net/xrr_net_manager.cpp`: `xrr_tick_container_suppression`,
  `xrr_tick_container_refresh`, `xrr_tick_intent_takes`, `xrr_tick_deferred_box_send`,
  `xrr_tick_pending_box_loot`, `xrr_tick_deferred_trader_ready`, `xrr_tick_pending_item_props`).

## 3. Decisions worth keeping

- **Two kind vocabularies, never merged.** `XrrSnapKind::Npc = 2` and `XRR_CONT_GROUND = 2` mean
  different things on different messages; the one conversion point is explicit
  (`xrr_tick_deferred_box_send`: `kind == 1 ? Corpse : Box`).
- **`xrr_container_kind` is not `xrr_classify_holder`.** The holder classifier answers `Player`
  for a peer dummy before liveness; the container classifier answers Corpse for a dead peer avatar,
  which is what lets a peer loot a dead peer (comment on `xrr_container_kind` says so).
- **`xrr_item_facts.h` does not include `net/xrr_net_rpc.h`** (it would pull the Steam headers
  through `xrr_transport.h`); it forward-declares the enum. The `.cpp` includes it.
- **Classifier sits in item_facts, not in the intent header**, so facts_host and the intent TU do
  not include each other.
- **Container ms-clocked deferrals are not folded onto the frame-clocked `xrr_drain_deferred`
  template** (`sync/xrr_item_facts.h`, entries `XrrDeferred`; used by the item-fact host/peer
  queues and `sync/xrr_destroyable_sync.cpp`): changing the clock is a frame-rate-dependent timing
  change in a join window. The container queues stay per-queue, ms-clocked.
- **The suppression map and `xrr_item_facts_host.cpp`'s sender-exclusion `s_suppress` are
  different ledgers** with the same 2 s TTL; keep both.
- **The suppression expiry is its own tick** (`xrr_tick_container_suppression`), not part of
  `xrr_tick_intent_takes`, which returns on an empty batch and clears on the host.
- **Bridge function and same-named implementation must not share a TU** — the
  `xrr_force_destroy_object` overload pair was renamed on the move. [CLAUDE.md] states the rule.

## 4. Open items

| Item | Code confirms open? | Home |
|---|---|---|
| `s_pending_props` (`sync/xrr_container_sync.cpp`) is cleared by neither `xrr_clear_synced_containers` nor `xrr_item_facts_clear`; entries live up to 120 s across `end_session` / level change. Guarded by the drop on missing CSE and the section-mismatch drop, so only a same-section re-mint inside the window could take a stale apply | yes | code_issues row (low) |
| The never-cleared `s_pending_take_batches` / `s_suppressed_items` noted by the doc are self-draining (`xrr_tick_intent_takes` clears when not a peer session; 2 s expiry) and the refresh slot is now cleared | closed | drop |
| `xrr_container_sync.cpp` "~900-line target" / splitting the reconcile | moot: reconcile deleted | drop |

## 5. Contradictions

See `contradictions_C_2.md` C2-14 … C2-17.

## 6. Code comments

- `sync/xrr_container_sync.h`, above `xrr_request_container_contents`: "kind: 0 = box, 1 =
  corpse." — the byte is an `XrrSnapKind`, which also has `Npc = 2`. Incomplete, minor; check
  callers before calling it wrong.

## 7. Suspected code defects

| Issue | Where | Status | Found by |
|---|---|---|---|
| The deferred item-props queue survives `end_session` and level change (no clear calls it). An entry waits up to 120 s; a re-minted id of the same section inside that window would get the previous session's client-only fields | `sync/xrr_container_sync.cpp` `s_pending_props`, `xrr_tick_pending_item_props`; `net/xrr_net_manager.cpp` `reset_session_modules` | read in code only; mitigated by section check. Low | C |

## 8. Questions for the user

1. † The split's in-game gate (box / corpse loot, unload in container and on ground, detach,
   disassemble, field strip, Autolooter, trader buy, **loot a dead peer avatar**) — the doc records
   no run. The README marks it "implemented". Was the dead-peer-avatar loot seen working after
   83f170b83 (and after fc4c07578, which rewrote the open path)?
