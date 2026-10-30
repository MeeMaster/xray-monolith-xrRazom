# Ledger: docs/designs/peer-authority/xrr_peer_container_content_authority.md

Package W1 (group G4), target `docs/guides/world_sync_objects.md` "Boxes, corpses and traders". `CS` =
`src/xrGame/xrRazom/sync/xrr_container_sync.cpp`, `NT` = `…/net/xrr_rpc_npc_trade.cpp`.

## 1. Verdict

**SUPERSEDED → `world_sync_objects.md` (decisions only) + `item_sync.md` (the engine guard, already there).**

The design's whole mechanism is a box snapshot: `SyncJoinContainers` / `XrrJoinSync::containers`,
`xrr_send_container_snapshot` with a CSE arm, `xrr_reconcile_set` / `reconcile_box_cse`, the solicited
`CONTAINER_SNAPSHOT`. None exists (grep: zero hits for `reconcile_set`, `xrr_send_container_snapshot`,
`SyncJoinContainers`, `drain_deferred_online`). The connect-spawn model replaced it: the cut carries every box
and its children on every level, creation rows and item facts maintain them (offline boxes included, because
`xrr_classify_holder` resolves an offline box from its CSE), and `CONTAINER_READY` carries no items. What
survives as built is §4.1 (the peer's `add_offline` keeps box children) and §9's retirements. §4.6 (the
open-request hash) is moot: there is no item list left to hash.

## 2. Facts to fold

- **Peer box children survive an a-life offline.** `CSE_ALifeInventoryBox::add_offline`
  (`alife_dynamic_object.cpp`) releases a `!can_save()` child only `&& !xrr_is_peer_session()`.
  **[in-guide: item_sync.md "Container contents across the offline switch"]** — do not duplicate in
  world_sync_objects. But that item_sync paragraph opens with a wrong reason (see IF4).
- **Offline boxes take facts.** Host: a release inside an offline box classifies as Box from its CSE
  (`xrr_classify_holder`, `sync/xrr_item_facts.cpp`) and sends `ITEM_REMOVE DESTROY`
  (`xrr_on_host_alife_item_release`); a creation into one rides a creation row (no live parent needed). Peer: a
  parented `ITEM_SPAWN` into an offline holder spawns on the CSE (`spawn_item_into_parent` offline arm,
  `sync/xrr_item_facts_peer.cpp`). **[in-guide: Releases]** for the host half; the peer half **[missing]**
  (it is in the item-fact-authority ledger, fold once).
- **The host box's own offline switch sends no per-child remove**: `Perform_destroy` rejects every child
  first, so `add_offline`'s release reaches `xrr_on_host_alife_item_release` with `parent_id == 0xffff`, which
  returns. **[missing]** (one line under Releases).
- **`CONTAINER_READY` for a box the host holds offline** answers from the CSE: `xrr_send_container_ready`
  (`CS`) counts `CSE_ALifeInventoryBox::children` for `NONEMPTY` and mints nothing ("the parts blob already on
  each child is what the peer has"). **[missing]**.
- **Eager box loot.** A box coming online on the host queues `xrr_mark_box_pending_loot`
  (`xrr_on_object_net_spawn` path, `sync/xrr_alife_send.cpp`), drained `EAGER_BOX_LOOT_PER_TICK` = 6 per tick
  by `xrr_tick_pending_box_loot` (`sync/xrr_item_facts_host.cpp`) → Lua `xrr_ensure_box_loot`
  (`xrr_net_server.script`: pre-spawns a planned treasure, `treasure_manager.caches[id]` a string). The
  `set_random_stash` wrap also runs it on the host. So treasure content exists before anyone asks, and rides
  creation rows. **[missing]** (guide only says "treasure pre-spawn" inside the open).
- **The box open on the host** (`handle_container_open` box arm, `NT`): `xrr_host_dispatch_box_open(box,
  avatar)` runs `xrr_ensure_box_loot` under its own pcall, then `physic_object_on_use_callback` with the
  peer's avatar as `who`, with `xr_sound.set_sound_play` muted and `xrr_host_box_open_for_peer()` true for mod
  patches. Then `xrr_schedule_deferred_box_send` (`CS`): a floor of 100 ms (box) / 250 ms (corpse), ready when
  the box has no pending creations and — for a treasure box or one with creations queued — `m_items` has grown
  to the pre-creation count + pending; deadline `BOX_SEND_DEADLINE_MS` 1000. Corpse arm: Lua
  `xrr_ensure_corpse_loot` (defined in `xrr_net_client.script`, exported to `_G`), then the same deferred send. **[in-guide: Boxes]** (prep list, "at most 1 s"); the
  floors, the count poll, the sound mute and `xrr_host_box_open_for_peer` **[missing]**.
- **Peer latch details** (`xrr_request_container_contents`, `xrr_receive_container_ready`, `CS`): the request
  marks the container synced at send time (one open can arrive through both `StartCarBody` and the Lua
  `physic_object_on_use` seam, `xrr_callbacks.script`); a box reply re-marks only when `NONEMPTY` (an empty
  treasure stays re-requestable once the request's own latch runs out); a corpse reply always marks and sets
  money. The trader has its own 5 s TTL (`TRADER_SYNC_TTL_MS`, `sync/xrr_trade_sync.cpp`). **[guide wrong]**
  in detail: "latches a 5 s synced TTL" on every reply → only on `NONEMPTY` box replies and corpse replies,
  plus at request time.
- **The only Lua solicit left** is `xrr_callbacks.script` (`physic_object_on_use`, `npc_on_use` →
  `XrrWorld():RequestContainerContents`). The Hideout Furniture pre-open solicit and the arena gear-box solicit
  are gone (grep). The HF mod's own 0.1 s `CreateTimeEvent` in `UseWorkshop` is the mod's and stays.
  **[missing]**; the HF fact belongs in `gamma/` (package G) if anywhere.

## 3. Decisions worth keeping

- **Seed once, maintain by facts; never re-announce a box on its online edge.** A re-announce re-sends the
  whole set every time a boundary box flips (hundreds of items, all unchanged) and needs per-peer bookkeeping.
  Under connect-spawn the cut is the seed. → `world_sync_objects.md` Decisions.
- **`flCanSave` is save policy, not a lifetime verdict.** The peer's offline switch must not read a
  `!can_save()` child as "release it". → already the reason for the item_sync guard; keep it there.
- **No parked seed waiting for a box to come online**: a parked set races later facts and leaves the peer blind
  until it walks up. Moot now (no seed), drop.
- **Peer-side proximity scanners / radii / anchors** to find boxes: rejected, the a-life switch is already the
  range gate. One line, optional.

## 4. Open items and where each goes

| Item | Code confirms open? | Home |
|---|---|---|
| G2: a host mutation of an offline box (scripted spawn / release) never exercised | the host path exists (classifier CSE arm + creation rows); never seen run | world_sync_objects known gaps, `†` on the line, or ask user |
| §4.6 open-request hash | moot: `CONTAINER_READY` carries no items | drop |
| Join payload on a settled level | moot (no box push; the cut carries everything) | drop |
| `remaining_uses` / `gl_grenades` lag on CSE-sourced boxes | the cut's refresh (`refresh_for_row`) writes client_data for online objects; an offline-on-host item has no client fields, as in a save | drop (vanilla save semantics) |
| `xrr_defer_item_props` across a park/unpark | see X10 (memory ledger) | `mt/upstream/known_defects.md` X10 |
| The `[spawn]`-children sweep's `can_save()` provenance proxy | not checked; no such sweep found by grep of `[spawn]` in `sync/` | drop unless the user knows it |
| "Stale comment": `xrr_container_sync.cpp:1594-1598` "KNOWN RESIDUAL" | gone (grep `KNOWN RESIDUAL`: no hits) | drop |

## 5. Contradictions

- **IF4** `guides/item_sync.md` "Container contents across the offline switch": "The peer does not save its
  container children: their `flCanSave` is off, so the host's world stays the source." Code: rows keep the
  host's `flCanSave` (`world_sync_objects.md` "Records keep the host's flCanSave", creation rows);
  `xrr_move_item` sets `flCanSave` TRUE wherever it lands (`sync/xrr_possession.cpp`, "Saved wherever it
  lands"); no peer site sets it FALSE on a box child (grep `flCanSave` set calls: only mirrors, avatar gear,
  squads, world objects, grenades). `world_sync_objects.md` "What the peer saves" agrees with the code. Settled
  by code: item_sync's sentence is wrong; the guard matters only for a host `!can_save()` child. Proposed
  item_sync text: "Vanilla's offline switch releases a child that `!can_save()`. A peer holds the host's items
  with the host's flags, so such a child is a host item, and releasing it would delete it on the peer. Two
  engine guards keep them: …". (item_sync is package I's, done; the governing session applies it.)
- **IF5** Doc §3/§4.3: "join seeds every box via `SyncJoinContainers`; the open repairs by destructive
  reconcile". Code: neither exists; the cut seeds, `CONTAINER_READY` has no items. Settled by code.
- **IF6** Doc §3: "peer copies never reach the peer's save (`flCanSave=FALSE`)". Code: they are saved (IF4).
  Settled by code.

## 6. In-game test status

- Doc: Stage 1 G1/G3/G8 pass, G2 unexercised, Stage 2 G6/G7 pass (2026-08-26) — all on the snapshot model.
  The connect-spawn model's own runs (2026-10-18…22 stage logs) supersede them. Nothing to carry except G2.

## 7. Drop list

Everything except §2's surviving facts and §3: §1–§2 (premise and falsification), §4.2–§4.6, §5 a-life switch
numbers (GAMMA config values; the engine half — `match_configuration`, `offline_distance = switch_distance ×
(1 + switch_factor)`, `xr_patch.script` auto-switch — would go to `engine/alife-objects-ids.md` online/offline if
package E wants it; it is not there now), §6 measurements, §7 plan, §8 corrections ledger, §10 gates, §11 risks.

## 8. Code findings

(a) Wrong code comment:
- `alife_dynamic_object.cpp`, `CSE_ALifeInventoryBox::add_offline`, the xrRazom block. Was: "flCanSave is save
  policy, not a lifetime verdict. On a peer every box child is host-mirrored, so releasing here emptied the box
  on every a-life offline. Same fix as alife_trader_abstract.cpp:269." Proposed: "xrRazom: flCanSave is save
  policy, not a lifetime verdict. On a peer every box child is the host's item, so it is kept." (drops the line
  ref, which is also stale: the trader guard is in `add_offline_impl`, `alife_trader_abstract.cpp`).

(b) Suspected defects: none.

## 9. Stale claims in other docs

- `guides/item_sync.md` "Container contents across the offline switch": the flCanSave sentence (IF4) and the
  link to this design. Repoint: the requested target `world_sync_objects.md#boxes-corpses-and-traders` covers
  only the open/ready exchange, not the offline guard the paragraph describes; better to drop the link line
  (the paragraph is the as-built mechanism) or point at `world_sync_objects.md#what-the-peer-saves`, which is
  what IF4's corrected sentence leans on. Governing session's call.
