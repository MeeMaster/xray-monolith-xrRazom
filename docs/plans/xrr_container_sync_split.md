# Splitting `xrr_container_sync.cpp` — scope for issue #76

Investigation of the tree at `51c6f1b9b` (2026-09-26). The issue's inventory
is accurate; this doc records what the code adds to it, where the proposal
would break its own "no behaviour change, wire-identical" rule, and the plan
that keeps that rule.

## Verified against the tree

| Claim | Tree |
|---|---|
| 2218 lines, 33 includes, 21 banners, 19 including TUs | 2215 / 33 / 21 / 19 |
| six deferred queues with their own tickers | six, plus `xrr_tick_intent_takes` (a same-frame flush, not a deferral) — seven `xrr_tick_*` definitions in the file |
| `classify_container` file-local, needed by routing and the intent handlers | used at 8 sites across 5 sections; two more hand-rolled box/corpse tests elsewhere (`xrr_item_intent_send.cpp:408 xrr_container_held_item`, `xrr_alife_send.cpp:380` box-only) |
| kind byte documented only at the static | true; the reader `xrr_handle_container_intent` passes it through blind |
| `xrr_on_weapon_magazine_unloaded` forward-declared mid-file | line 1633, definition at 2184 |
| `xrr_drain_deferred` exists and the queues don't use it | true — but see pushback 3 |

Two things the issue does not list:

- `xrr_trade_sync.cpp:183 npc_item_by_id` is a body-identical copy of
  `container_item_by_id` (its own comment says "mirrors … exactly"). The split
  makes the resolver public, so the copy goes.
- `xrr_reconcile_set` reads `s_pending_props` at four sites (939, 954, 1002,
  1074): it counts in-flight spawns into the container as present, looks their
  section up, and refreshes a queued snapshot in place. The queue is the
  reconcile's ledger, not only a spawn helper's.

No public name changes are needed. Every engine seam in the file is declared in
`xrr_engine_bridge.h` (`xrr_suppress_if_container`, `xrr_notify_container_move`,
`xrr_route_transfer_item`, `xrr_route_ground_pickup`, `xrr_route_weapon_unload`,
`xrr_on_box_item_added`, `xrr_on_npc_item_added`, `xrr_on_weapon_magazine_unloaded`,
`xrr_request_container_open`) and every Lua-visible name is bound through a
wrapper in `xrr_net_script.cpp`. `docs/gamma/HOOK_SURFACE.md` names none of these
functions directly. Moves change definitions' homes only.

## Pushbacks on the proposal

1. **Step 1: the shared classifier must keep today's object-based semantics;
   `xrr_classify_holder` is not a drop-in.** A shared classifier already exists —
   `xrr_classify_holder(u16)` in `xrr_item_facts.h` — and it looks like the
   answer, but it answers `Player` for any peer dummy *before* it looks at
   liveness (the CONTAINER_MUTATE reader carries a `dead_avatar` branch for
   exactly this). `classify_container(CObject*)` answers Corpse for a dead
   avatar, which is what lets a peer loot a dead peer. Swapping would stop that
   routing. Keep today's body under one public name, `xrr_container_kind(CObject*)`,
   **beside `xrr_classify_holder` in `xrr_item_facts.h/.cpp`** (that TU already
   includes `InventoryBox.h` and `entity_alive.h`), with the dead-avatar
   difference documented there. Placement matters for dependency direction:
   `xrr_on_weapon_magazine_unloaded` (moving to facts_host) needs the classifier
   at 2198, and the new intent TU needs facts_host (`xrr_broadcast_item_state`,
   `xrr_item_rides_world_channel`); putting the classifier in the intent header
   would make the two include each other.

2. **Step 1: do not merge the intent kind with `XrrSnapKind`.** Two wire
   vocabularies share 0/1 and disagree on 2: `XrrSnapKind::Npc = 2` on
   CONTAINER_OPEN / CONTAINER_SNAPSHOT, ground = 2 on ITEM_INTENT UNLOAD.
   Name the intent one separately (`enum XrrIntentContKind : u8 { Box=0,
   Corpse=1, Ground=2, None=0xFF }`) beside `XrrItemIntentOp` in
   `xrr_net_rpc.h`. `xrr_item_facts.h` must not include `xrr_net_rpc.h` (it
   pulls the Steam headers through `xrr_transport.h`); forward-declare the
   fixed-underlying-type enum there. The `kind == 1 ? Corpse : Box` conversion
   in `xrr_schedule_deferred_box_send` is the one crossing point and stays
   explicit.

3. **Step 3: folding onto `xrr_drain_deferred` is a behaviour change.** The
   template is frame-clocked (`Device.dwFrame`, `queued`/`deadline` in frames,
   drop after the deadline frame). All six container queues are ms-clocked
   (`Device.dwTimeGlobal`), and only two of the six have the vector+deadline
   shape at all: the UI refresh is a single slot, eager box loot is a budgeted
   `xr_set` with no deadline, the box send has poll-on-count readiness, the NPC
   snapshot a settle window. Folding means either changing the clocks (a
   frame-rate-dependent timing change, in a join window measured in seconds) or
   generalising the template first. This round: move, don't reshape.

4. **Step 3: the corpse / NPC-snapshot deferrals and the deferred box send
   stay in `xrr_container_sync.cpp`.** All three terminate in
   `xrr_send_container_snapshot` / `xrr_broadcast_container_snapshot` — they are
   the snapshot channel's own send scheduling, which the issue's own "done
   when" allows. `xrr_item_facts_host.cpp` does not include
   `xrr_container_sync.h` today (the dependency runs the other way); moving
   them there adds a new direction. Only the eager box loot (a Lua
   `xrr_ensure_box_loot` call that sends nothing) belongs in facts_host.

5. **Step 5: the deferred item-props queue stays with the reconcile.** Its
   four readers are inside `xrr_reconcile_set` (see above); moving it out costs
   two accessors (enumerate-by-container, refresh-by-id) for no gain. Only
   `xrr_spawn_item_with_snapshot` moves — it never touches the queue (its
   callers call `xrr_defer_item_props` separately).

6. **Step 5: `xrr_force_destroy_object(u16)` goes to `xrr_entity_release.cpp`**,
   not to an item-spawn file: entity_release includes `xrr_container_sync.h`
   solely for it (its no-CSE orphan fallback) and `xrr_mirror_map.cpp` is the
   other caller. Caveat: `xrr_engine_bridge.h:350` declares an unrelated
   `xrr_force_destroy_object(CObject*, const Fvector&)` and entity_release.cpp
   already includes both headers, so both overloads already share that TU — the
   same-TU overload set CLAUDE.md warns about. Rename the u16 one on the move
   (`xrr_destroy_client_object` or similar; three C++ call sites, the Lua name
   is bound to a wrapper and does not change).

7. **Naming: `xrr_item_intent_host.cpp` misdescribes the file.** It would hold
   peer senders too, and ITEM_INTENT's other ops (ADD/REMOVE/MUTATE/DROP/
   TAKE_GROUND/BUY/SELL/GIVE) are handled in `xrr_rpc_player_sync.cpp` and
   trade. Name by domain: `xrr_container_intent.*`. And keep the route seams
   and the four senders adjacent — `xrr_route_weapon_unload` calls
   `xrr_send_container_unload` directly; splitting them across a "route" file
   and an "intent host" file makes a peer seam call into a host-named file.

8. **The ~900-line target is not reached by the moves.** The moves below take
   ~1100 lines out, leaving ~1100. The remainder is the 423-line
   `xrr_reconcile_set` block plus the props queue it reads. Splitting the
   reconcile into its own TU is a separate decision; not this round.

## Hidden couplings the moves must carry

- `xrr_tick_container_refresh` drains `s_suppressed_items` (the 2 s expiry) as
  a side job, unconditionally and on both sides. The drain goes with the map
  as its own tick. It cannot ride `xrr_tick_intent_takes`: that tick returns
  on an empty batch and clears-and-returns on the host, so expiry would stop
  whenever nothing is pending and on the host always.
- `xrr_apply_container_put` writes `s_suppressed_items` directly (mark before
  the transfer, erase on failure). Both move into the same TU, so no new API;
  keep the map file-static there.
- `xrr_on_box_item_added` / `xrr_on_npc_item_added` gate on
  `xrr_is_container_transfer`, and the PUT arm's comment at 1356 cross-
  references them. They go with the suppression map (intent TU, host side),
  not to facts_host.
- Clears: `xrr_clear_synced_containers` and `xrr_item_facts_clear` (which
  calls `xrr_item_facts_host_clear`) are called back to back at the same two
  sites — `xrr_net_manager.cpp:1677/1679`, `xrr_net_level_change.cpp:149/157`.
  So the eager-loot set's clear simply joins `xrr_item_facts_host_clear`;
  `xrr_clear_synced_containers` keeps the four channel queues. Noticed gap,
  out of scope: `s_pending_props`, `s_pending_take_batches`,
  `s_suppressed_items` and the refresh slot are cleared by neither call.
- The suppression map is NOT the same ledger as `xrr_item_facts_host.cpp`'s
  `s_suppress` (sender-exclusion + spawn-only, same 2 s TTL). Different
  meaning; leave both.
- `XrrItemResolve` has a second user, `xrr_trade_sync.cpp`; it moves with the
  resolver into the intent header, which trade_sync then includes.

## Plan

One PR, in this order. Wire-identical, log-text-identical.

### 1. `sync/xrr_item_facts.h/.cpp` gains

- `xrr_container_kind(CObject*)` — today's `classify_container` body, returning
  the forward-declared `XrrIntentContKind`. The enum itself lands in
  `xrr_net_rpc.h` beside `XrrItemIntentOp`, with the wire meaning of each value
  and the UNLOAD-only `Ground` documented there.
- `xrr_container_held_item` in `xrr_item_intent_send.cpp` uses it.

### 2. `sync/xrr_container_intent.cpp/.h` — new, ~850 lines

Everything that originates or applies an ITEM_INTENT container op.

Peer side:
- Suppression map: `s_suppressed_items`, `xrr_suppress_if_container`,
  `xrr_is_container_transfer`, its expiry drain as its own tick (registered in
  `XrrNetManager::update` where the refresh tick is today).
- Routing: `xrr_route_transfer_item`, `xrr_route_ground_pickup`,
  `xrr_route_weapon_unload` + `send_ground_unload`, `PendingTakeBatch` +
  `queue_container_take` + `xrr_tick_intent_takes`.
- `xrr_notify_container_move` (the PUT sender).
- `xrr_send_container_detach_addon`, `_mutate`, `_unload`, `_disassemble`.

Host side:
- `container_item_by_id` made public (`xrr_held_item_by_id`) with
  `XrrItemResolve`; `xrr_trade_sync.cpp` drops `npc_item_by_id` for it.
- `xrr_apply_container_take`, `xrr_apply_container_put`.
- `xrr_host_container_detach_addon`, `_unload`, `_disassemble`.
- `xrr_on_box_item_added`, `xrr_on_npc_item_added`.

Header: the routing / sender / apply / resolve declarations now in
`xrr_container_sync.h` lines 135–260. `xrr_rpc_npc_trade.cpp`,
`xrr_item_intent_send.cpp`, `xrr_net_script.cpp`, `xrr_possession.cpp`,
`xrr_trade_sync.cpp` switch includes.

### 3. `sync/xrr_item_facts_host.cpp` gains

- `xrr_on_weapon_magazine_unloaded` (ITEM_STATE push; its only calls are
  `xrr_broadcast_item_state`). Kills the forward declaration.
- `xrr_mark_box_pending_loot` / `xrr_tick_pending_box_loot` /
  `s_pending_box_loot`; its clear joins `xrr_item_facts_host_clear`.

### 4. `sync/xrr_item_snapshot.cpp` gains

- `xrr_spawn_item_with_snapshot`. Seven external callers switch includes
  (rpc_player_sync, pending_restore, item_join, trade_sync, send_to_peer,
  possession, item_facts_peer).

### 5. `sync/xrr_entity_release.cpp` gains

- `xrr_force_destroy_object(u16)`, renamed per pushback 6.

### 6. `sync/xrr_container_sync.cpp` keeps (~1100 lines)

CONTAINER_OPEN / CONTAINER_SNAPSHOT send + broadcast, chunk reassembly,
`xrr_reconcile_set` and its statics (`reconcile_box_cse`, `cse_child_of`,
`container_release_item`), the deferred item-props queue, the UI refresh slot
(minus the suppression drain), the three deferred snapshot sends (box / corpse /
NPC), synced-container tracking, the clear.

### 7. Project files

`xrRazom.vcxproj` + `.filters`: rows for `xrr_container_intent.cpp/.h`.
`check-cpp.ps1` picks the new TUs up through `--untracked-files=all`.

## Verification

Static, before any in-game run:
- `.\check-cpp.ps1` clean over every touched TU.
- Body diff of each moved function against `git show HEAD:src/xrGame/xrRazom/sync/xrr_container_sync.cpp`
  (the method the wire-shape refactor used): identical bodies, identical
  `Msg` text.
- `xrr_tick_*` definitions left in `xrr_container_sync.cpp`: five (refresh,
  item props, box send, corpse, NPC).

In-game, GAMMA, host + 1 peer, RPC-stats counts compared against a pre-split
run of the same script: box loot, corpse loot, unload in a container, unload
on the ground, detach, disassemble, field strip, Autolooter sweep, a trader
buy (the shared resolver) — and **loot a dead peer avatar**, the one case that
discriminates a wrong classifier choice (pushback 1).

## Out of scope, noticed

- Generalising `xrr_drain_deferred` to a ms clock and folding the three
  snapshot-send deferrals into one queue.
- Splitting `xrr_reconcile_set` (with the props queue) out — the path to the
  ~900-line target.
- The never-cleared queues listed under couplings.
