# Ledger: docs/designs/peer-authority/xrr_live_npc_item_facts.md

Package W1 (group G4), target `docs/guides/world_sync_objects.md` "Item facts". `IFH` =
`src/xrGame/xrRazom/sync/xrr_item_facts_host.cpp`, `IFP` = `…/sync/xrr_item_facts_peer.cpp`, `CS` =
`…/sync/xrr_container_sync.cpp`.

## 1. Verdict

**SUPERSEDED in its model, FOLD for the few facts that survive → `world_sync_objects.md` "Item facts" /
"Boxes, corpses and traders"; torch part → `npc_mirror_sync.md` (package N).**

The design's target model is "snapshots seed a live NPC's inventory, facts maintain it". Every snapshot it
names is gone: `xrr_schedule_npc_snapshot`, `XrrNpcInventoryQueue`, `s_deferred_npc_snapshots`,
`xrr_npc_snapshot_pending`, `drop_npc_inventory`, `XRR_SNAP_STOCK`, the `kind=Npc` reconcile — zero grep hits.
Today an NPC's subtree reaches a peer with the creature's online edge (rows) or a creation row; facts maintain
it; `CONTAINER_OPEN` is preparation only and `CONTAINER_READY` carries no items. What the design built and still
stands: every holder class takes facts, the restock machinery is gone, the trader reply waits for convergence,
the NPC torch is the host's torch with a level-triggered light bit.

## 2. Facts to fold

- **Every holder class takes item facts.** `holder_takes_item_facts` (`IFH`) is `cls != None`; a live NPC is
  no longer excluded (the old `holder_takes_removals` / live-NPC drop arm is gone). **[missing]** — the guide
  never says which holders take facts. One line in "Item facts".
- **An offline static trader classifies as `LiveNpc`.** `xrr_classify_holder` (`sync/xrr_item_facts.cpp`):
  a `CSE_ALifeTrader` CSE with no live object answers `LiveNpc` ("A static trader is no creature on the server
  side"), so a release under a host-offline trader still sends `ITEM_REMOVE` (`xrr_on_host_alife_item_release`,
  `IFH`). **[missing]**.
- **Classifier rules in general** (`xrr_classify_holder`): Player = an avatar or this machine's actor; live
  object → Box (`CInventoryBox`) / LiveNpc / Corpse by `g_Alive()`; CSE only → Box (`CSE_ALifeInventoryBox`),
  Corpse/LiveNpc by `get_health() <= 0`, trader → LiveNpc. **[missing]**.
- **No restock machinery.** `xrr_host_restock_pending`, `s_pending_restocks`, `xrr_tick_restock_diffs`,
  `s_stock_recipients`, `xrr_host_defer_stock_send`: gone. A restock is ordinary creation rows + `ITEM_REMOVE`s.
  The peer-session early return in `buy_supplies` stays (`script_game_object3.cpp`, `xrr_is_peer_session()`):
  only the host restocks. **[in-guide: Boxes]** only implicitly ("a trader's restock" is host prep); the
  `buy_supplies` gate **[missing]** (one clause).
- **The trader reply waits for convergence.** `handle_container_open` Npc arm (`net/xrr_rpc_npc_trade.cpp`):
  NPC-lock check (`xrr_npc_lock_is_held_by`, else dropped and logged), `xrr_prepare_trader_stock` (Lua
  `trade_manager.update(npc, false)`: the resupply check, never the restock), then
  `xrr_npc_inventory_converged` (`CS`): no pending creations for the NPC, every `m_all` item is a CSE child,
  every CSE item child is in `m_all`. Converged → reply now; else `xrr_schedule_trader_ready` (one entry per
  npc + requester, `TRADER_READY_DEADLINE_MS` 3000) and `xrr_tick_deferred_trader_ready` replies on
  convergence or at the deadline, logging the first disagreeing item
  (`container_open: npc=… not converged at the deadline — item=…`). Only a vanished NPC or a gone requester
  drops the entry; an empty or dead NPC still answers. **[in-guide: Boxes]** ("at most 3 s"); the lock check,
  the both-directions test and the deadline log line **[missing]**.
- **Arrivals into a live NPC** go out through `xrr_on_world_item_taken` (`IFH`); `xrr_on_npc_item_added`
  (`sync/xrr_container_intent.cpp`) stays corpse-only, or every arrival would send two MOVEs. **[missing]**.
- **A REMOVE forgets a parked parented spawn first**: `xrr_handle_item_remove` (`IFP`) calls
  `drop_parked_spawn` (and `forget_parked_move`, `creationrows::peer_forget`, `forget_stash_object`) before its
  `!se` return, so a SPAWN parked for a holder not up yet cannot land later as a ghost. **[missing]**.
- **NPC torch** (route to `npc_mirror_sync.md`, package N — not "Item facts"):
  - Host: `AI_TORCH` is level-triggered: added on an edge in the delta mask and on every heartbeat entry for a
    stalker (`xrr_ai_broadcast.cpp`, "the bulk is unreliable: an edge-only bit is lost with its packet").
  - Peer: `MirrorRegistry::apply_npc_torch` (`mirror/xrr_mirror_torch.cpp`) switches the light only, on the
    mirror's own `CTorch` found by section `device_torch` (`head_torch`, as `sr_light` picks it); caches the
    state per mirror and re-checks the cached torch (online, parented, lit as stated). The attach is
    `ITEM_STATE` `INV_F_ATTACHED`. `on_mirror_died` → `put_out_npc_torch`; the inventory stays (corpse loot).
    Nothing is minted (`ensure_torch` / `m_torches` gone).

## 3. Decisions worth keeping

- **A live NPC's inventory is facts like any holder's.** Its creations were once dropped ("the snapshot
  channel owns it"); that forced a peer-minted torch (two identities for one object) and a restock mute +
  corrective snapshot. → `world_sync_objects.md` Decisions (one line).
- **Why a reused id is safe in a restock**: `REMOVE` goes out inside `Process_event_destroy`, a creation drains
  at least a frame later, and the id generator returns a freed block last. The generator half is already in
  `engine/alife-objects-ids.md` ("freed ids come back slowly"); the guide needs only the ordering sentence.
- **The `CONTAINER_OPEN` trader request stays even though it carries no stock**: it is the peer's restock
  trigger (vanilla restocks on dialog; the peer cannot), the parts-minting look, the carrier of trader money and
  the trade profile, and the barrier the peer's trade UI waits on. **[in-guide: Boxes]** partly; add the "why".

## 4. Open items and where each goes

| Item | Code confirms open? | Home |
|---|---|---|
| "GAMMA gates not run" | stale: `D:\Playground\xrr-logs\2026-09-29_live-npc-item-facts_gamma\` exists (a GAMMA host+peer run) | ask user: did it pass? then drop |
| Peer-side creation into a host-owned parent (`xrr_client_alife_create_blocked`); whether Streamlined Upgrades' `kit_binder` reaches `xrr_create_direct` or the chain window | gate exists (`mirror/xrr_mirror_registry.cpp`); the mod question is unanswered | `gamma/` triage (package G) or memory, not the guide |
| `state_mgr_animation` prop per eat/drink cycle: does each host cycle send an `ITEM_SPAWN` + `ITEM_REMOVE` to every peer? | now creation rows + `STATIC_RELEASED`/`ITEM_REMOVE`; anim-prop items are `item_sync.md`'s (package I folded `xrr_anim_prop_items`) | drop here; item_sync owns it |
| A corpse already dead at join shows a floating light if the host's torch is lit | not re-checked; `put_out_npc_torch` runs only on a death the peer sees | `npc_mirror_sync.md` known gaps, `†` |

## 5. Contradictions

- **IF1** Doc §Target model / C1: "snapshots seed (join, first online, on-open)". Code: no NPC snapshot exists;
  rows/online edge seed, `CONTAINER_READY` carries no items. Settled by code.
- **IF2** Doc header deviation: "`[device_torch]` has `anim_item = true` … the host emit exempts it under a live
  NPC". Code: `xrr_item_withheld_from_peers` (`IFH`) = `xrr_section_is_transient(section) || (parent ==
  0xFFFF && !xrr_section_has_cform(section))`; no `anim_item` test, no torch exemption. Settled by code
  (the doc's own "no longer open" paragraph agrees).
- **IF3** Doc C2: "`MirrorRegistry` torch state becomes avatar-only … the `AI_TORCH` arm slots the torch and
  `enable(true)`". Code: no `m_torches`/`ensure_torch` at all; `apply_npc_torch` only `Switch()`es; the attach
  is `INV_F_ATTACHED`. Settled by code.

## 6. In-game test status

- Doc: vanilla host + 1 peer verified; GAMMA gates open. A GAMMA run folder exists (2026-09-29). Ask the user.

## 7. Drop list

Header/status, deviations list (history), §Problem (describes removed code), C1/C2 change lists, test gates,
line-number refs (`xrr_mirror_apply.cpp:712`, `xrr_container_sync.cpp:966`, `alife_simulator_script.cpp:303`…).

## 8. Code findings

(a) Wrong code comment:
- `sync/xrr_item_facts_host.cpp`, above `holder_takes_item_facts`. Was: "Snapshots only seed a live NPC's
  inventory; every change after that is a fact." Proposed: "Every holder class takes facts: a live NPC's
  inventory reaches a peer with its rows, and every change after that is a fact."

(b) Suspected defects: none.

## 9. Stale claims in other docs

- None found beyond the target guide.
