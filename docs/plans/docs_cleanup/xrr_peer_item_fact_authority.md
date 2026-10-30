# Ledger: docs/designs/peer-authority/xrr_peer_item_fact_authority.md

Package W1 (group G4), target `docs/guides/world_sync_objects.md` "Item facts". This ledger also carries the
check of every claim in that section, "What the peer saves" and the item known gaps (§10), and the §6 rows
package I handed W1. `IFH` = `src/xrGame/xrRazom/sync/xrr_item_facts_host.cpp`, `IFP` =
`…/sync/xrr_item_facts_peer.cpp`, `IIS` = `…/net/xrr_item_intent_send.cpp`, `POS` = `…/sync/xrr_possession.cpp`.

## 1. Verdict

**FOLD, split: the move verb → already in `item_sync.md` (ABSORBED there); the parented-spawn and
park rules → `world_sync_objects.md` "Item facts".**

Steps 1–4 and the death-eject retirement are built. The verb half (§2, §4: no-op before liveness, `m_bOnline`
keying, `InFlight`, the CSE arms, `alife_add_online_child`, `CanTakeItem` first, `ITEM_REMOVE` wherever it
sits) is in `item_sync.md` "How a peer applies host moves" — package I folded it. What world_sync_objects lacks
is the fact-handler side: the parented `ITEM_SPAWN` into an offline holder (step 3), the park/supersede rules
around it, the host's reject re-test, and the pin as a host fact. The header's evidence link to
`audits/item_fact_authority_triage_2026-09-14.md` goes with the delete (it is deleted).

## 2. Facts to fold

- **Step 1, REMOVE wherever it sits** (`xrr_handle_item_remove`, `IFP`): a ground copy →
  `xrr_release_ground_item_copy`; a parented item → released wherever, own inventory included (logged
  `OUR OWN inventory — host-stated`); a non-item at the id → logged, kept. **[in-guide: item_sync "How a peer
  applies host moves"]**. world_sync_objects: one cross-link only.
- **Step 2/4, the verb** (`xrr_move_item`, `POS`): **[in-guide: item_sync]**. Do not duplicate.
- **Step 3, parented `ITEM_SPAWN` into any offline holder** (`spawn_item_into_parent`, `IFP`):
  - a holder resolves through `resolve_fact_holder`; an offline one is any CSE with `!m_bOnline` (not the host
    actor's mirror: a miss there means "not ready", park);
  - same section already at the id: under that holder → `xrr_defer_child_props`; elsewhere → `xrr_move_item`
    (InFlight → park; Refused → logged, copy kept);
  - otherwise `spawn_copy` (the claim; a `Wait` parks) on the offline CSE, then `xrr_defer_child_props`
    (`sync/xrr_container_sync.cpp`): holder queued to come online (`mirrors().awaiting_online`) → defer 120 s;
    live holder → defer 2 s; plain offline holder → `bake_into_cse`, client-only fields dropped, any older
    deferral for the id erased. Log `ItemSpawn(parent): id=… -> OFFLINE holder N (deferred to its online | CSE
    apply)`;
  - a bolt into an offline holder parks instead (the host's bolt lives one online of its holder; the mirror
    is about to come online).
  **[missing]**.
- **Parking and supersede** (`IFP`): an unresolved parented spawn parks in `s_pending_parented` for
  `PARENTED_WAIT_FRAMES` = 3600, then logs `never landed — fact dropped`. A newer fact supersedes it: a ground
  `ITEM_SPAWN` or a `REMOVE` drops it (`drop_parked_spawn`); an `ITEM_MOVE` retargets it
  (`retarget_parked_spawn`: a new parent, or a ground placement); an `ITEM_STATE` merges into it
  (`merge_into_parked`, logged `merged into a parked spawn`). An in-flight move parks in `s_pending_moves` for
  `MOVE_WAIT_FRAMES` = 120 (host-actor destination: 3600), re-armed while the item's creation row is parked
  (`creationrows::peer_parked`), then `online with no client object after N frames — fact dropped, this is a
  divergence`. A newer move replaces a parked one (`forget_parked_move`). **[missing]** except the one line
  "`ITEM_MOVE` … waits for the entry (`peer_parked`)" under creation rows.
- **Host reject re-test** (`xrr_on_world_item_reject` → `s_pending_rejects`, drained next frame in
  `xrr_item_facts_host_tick`, `IFH`): an item a creature ejects (NPC death, a drop) that is free-standing a
  frame later goes out as a ground `ITEM_SPAWN`, World reach ("the rows drop creature subtrees, so an item
  leaving one is new to a joiner"). An offline item leaving a Player holder is skipped (the offline hook stated
  it). **[missing]** in "Outside the rows" and the overview's message map (`ITEM_SPAWN` row).
- **No peer sweep of ejected items.** The reject seam is `host_session`-gated; a peer leaves a mirror's
  ejected copy where the engine put it and the host's next fact (ground `ITEM_SPAWN` → identity link in
  `link_existing_copy`, or a `MOVE`) re-homes it. **[missing]** (Decisions).
- **The link arm** (`link_existing_copy`, `IFP`) for a ground `ITEM_SPAWN`: same section at the id → bake
  condition, ammo, addon/scope (no upgrades, uses, GL magazine) and pose; parented → the verb re-parents to the
  ground first, a refusal leaves the copy untouched (`Blocked`, logged, no second spawn); a different section →
  `NoEntity`, and the spawn's claim evicts it. Census `worlditem-link census`. **[missing]**.
- **The pin is a host fact**: `cphysics_shell_scripted::freeze` / `unfreeze` (`physics_shell_scripted.cpp`) →
  `xrr_on_item_shell_frozen` (`IFH`) → `ITEM_STATE INV_F_FIXED` for a ground item on the world channel; the
  peer pins on the first tick with a shell (`apply_item_pinned` → `s_client_flags`), an offline copy takes
  the pose into its CSE, a pinned item skips the +0.15 anti-sink lift. **[in-guide: "Client-only flags"]** for
  the peer queue; the host seam and the lift **[missing]**.
- **CSE → world keeps the angle**: `apply_item_move` calls `apply_placement_to_copy` after every non-refused
  ground move (a no-op too: "a local eject beat the fact"), which writes `o_Angle` and `o_Position` on an
  offline copy. The memory's "CSE→world writes no `o_Angle`" gap is closed. **[missing]**, one clause.

## 3. Decisions worth keeping

- **An id-perfect peer, not a divergence detector.** Every host fact lands or logs a divergence; no section on
  `ITEM_MOVE` (bandwidth spent on diagnosis). **[in-guide: item_sync Rules]** — don't repeat.
- **No peer-side sweep of ejected items** (retired death-eject queue): releasing the peer's ejected copy is
  what made the host's next fact miss. Items a mirror's own local AI drops become visible peer-only ground
  items instead; that is the mirror-runs-AI gap, not a reason for a sweep. → world_sync_objects Decisions.
- **Rejected: narrowing the host creation gate to "peers that mirror this NPC"** — moot now (creation rows carry
  every saved item; there is no live-NPC drop). Drop.
- **The verb keys on `m_bOnline`; `entity_Destroy` before `Process_spawn` in the CSE→live arm** — in item_sync /
  `engine/alife-objects-ids.md`. Drop here.

## 4. Open items and where each goes

| Item | Code confirms open? | Home |
|---|---|---|
| Step 1 follow-up: `forget_weapon_item` before the release | moot: `forget_weapon_item` does not exist; `on_mirror_died` erases `m_weapons`, and the binding is a lookup hint (live-NPC ledger) | drop |
| PR 70 review gates never run: loot in place on a dead peer's corpse; a host-pinned item spawns pinned; an `ITEM_SPAWN` link refusal leaves the copy; ejected item lands at the host's spot | code paths exist (`dead_avatar` branch, `apply_item_pinned`, `link_existing_copy` `Blocked`, reject re-test) | ask user; then `†` or drop. Note: the dead avatar's loot window is deliberately empty (`item_sync.md` "A dead player's body"), so gate 1 cannot run as written |
| "Not settled: an earlier pin at the `net_Spawn` seam was reported to work" | the code pins from the tick drain, not `net_Spawn` | drop (history) |
| Skipped by choice: `PEER_LIVE` timeout, latched restore for a dead actor, `RETIRE` in the gear window, pending-creations swallow, live/ready enum | not re-checked | drop, or `session_lifecycle`/`item_sync` owners if they want them |
| Mirror-AI peer-only drops (G13 class) | yes: nothing sweeps them | `npc_mirror_sync.md` known gaps (package N) |

## 5. Contradictions

- **IF7** Doc §7 PR 70 review: "a dead peer avatar refused as a `CONTAINER_MUTATE` container". Code:
  `xrr_handle_container_intent` (`net/xrr_rpc_npc_trade.cpp`) accepts it: `dead_avatar = holder.cls == Player
  && holder_ea && !g_Alive()`, allowed alongside `is_container()`. Settled by code (accepted). item_sync
  already says so ("`CONTAINER_MUTATE`'s acceptance of a dead avatar stay in the tree").
- **IF8** Doc §3: the offline-holder spawn bakes "with the same `flCanSave = FALSE`". Code: `spawn_copy` sets
  no flag (the copy keeps the section default, saved). Settled by code.
- **IF9** Memory: "CSE→world writes position/node/gvid but not `o_Angle`". Code: `apply_placement_to_copy`
  writes `o_Angle` after the move. Settled by code (gap closed).

## 6. In-game test status

- Memory/doc: G1, G6, G8, G10, G11, G13 pass on one GAMMA session; G12 never triggered; G2–G5, G7 (open-later
  half), G9 not recorded. PR 70 review gates not run. Ask the user in one batch (§4).

## 7. Drop list

Status header, the triage link, §1–§5 rationale and line refs, the transition matrix (in item_sync), §6, §7
gates, §8 risks (the `OnItemDrop` best-item guard is engine/npc_mirror material and already in code).

## 8. Code findings

(a) Wrong code comments:
- `inventory_item.cpp`, `CInventoryItem::ChangeCondition`, xrRazom block. Was: "xrr_on_item_condition_set has a
  per-item baseline rate-cap (1% threshold) and an actor-owned filter, so wire traffic stays bounded and NPC
  items are skipped." Proposed: "xrRazom: per-shot / per-hit wear, hot. xrr_on_item_condition_set caps it at 1%
  per item and voices only own, ground and box/corpse items; NPC and companion wear stays theirs."
- `script_game_object.cpp`, `CScriptGameObject::SetCondition`. Was: "Bridge filters to actor-owned items."
  Proposed: "The bridge decides who voices it; a discrete write also covers companion and NPC-ruck items."

(b) Suspected defects: none.

## 9. Stale claims in other docs

- `docs/guides/world_sync_overview.md` message map, `ITEM_SPAWN` row: lacks "an item leaving a creature onto
  the ground (the reject re-test)". Add.

## 10. Check of world_sync_objects "Item facts", "Boxes", "What the peer saves", item known gaps

| Claim | Verdict | Code |
|---|---|---|
| Moves and removes go World | ok | `broadcast_item_move` / `broadcast_item_remove` → `send_item_fact(…, World)` (`IFH`) |
| State World unless the root is one the rows skip → Ready (`item_state_reach`) | ok; also Ready when the root CSE is missing | `item_state_reach` |
| `host_voices_item` covers items the host owns, box/corpse, companion, NPC ruck | **guide wrong (incomplete)**: "owns" = the host actor's items **and live free-standing items** (`xrr_host_free_standing_item`, host only): vanilla `bind_item`'s first-update restore writes a ground item's condition after peers already got the spawn from the CSE | `host_voices_item`, `xrr_own_item_to_voice`, `xrr_host_free_standing_item` (`IIS`) |
| Companion: | add: any place, slotted too (`xrr_companion_held_item` keys on `npcx_is_companion`, the peers' companion UI reads these items) | `IIS` |
| "condition when `discrete` (per-shot wear is not sent)" | **guide wrong**: host side, own items (host actor, free-standing) and box/corpse items go out on **every** write; companion / NPC-ruck items only on a discrete write. All under a 1 % per-item cap, section-fingerprinted (`s_item_condition_sent`, cleared by `xrr_item_condition_cap_clear`) | `xrr_on_item_condition_set` (`IIS`); callers `CInventoryItem::ChangeCondition` (false), `CScriptGameObject::SetCondition` (true) |
| Every discrete seam asks it: addon, upgrade, uses, parts re-sync | ok; the parts re-sync also sends for an item on the world channel (`xrr_item_rides_world_channel`) | `xrr_on_weapon_addon_*`, `xrr_on_item_upgrade_installed`, `xrr_on_remaining_uses_changed`, `xrr_tick_pending_parts_resync` |
| NPC slotted weapon → mirror-weapon stream | ok (`xrr_npc_ruck_item` requires `eItemPlaceRuck`) | `IIS` |
| Ammo: `xrr_on_item_ammo_set` from the script entries, never `CWeapon::SetAmmoElapsed` | ok: `CScriptGameObject::SetAmmoElapsed` (`script_game_object.cpp`), `weapon_set_ammo_elapsed_script` (`WeaponAK74.cpp`, the `cast_Weapon` export), `AmmoSetCount` (`script_game_object3.cpp`, after `xrr_script_ammo_write_refused`) | `IIS` |
| Ammo covers ground, box, corpse, NPC-ruck; host actor's ride the player channel | ok; ground only when on the world channel | `xrr_on_item_ammo_set` |
| `xrr_restate_item_to_sender`: no entity / other section → `REMOVE RETIRE`; same section → `MOVE` to the host's place | ok (same section → `MOVE` regardless of parent; callers call it only on a mismatch). Callers: drop, container take/put/unload/disassemble, trade buy/sell | `IFH` |
| A contended take stays silent | ok | `xrr_apply_container_take` (`sync/xrr_container_intent.cpp`) |
| Client flags: one per-id queue, section-fingerprinted, deadline in online frames | ok; 600 online frames (`CLIENT_FLAGS_WAIT_FRAMES`), then logged `no client object or shell … dropped`. Fed by creation rows, ground pins, `ITEM_STATE` attach/detach | `xrr_queue_client_flags`, `xrr_item_facts_peer_tick` |
| Boxes 1–4, 5 s TTL, waits 1 s / 3 s, `TREASURE`/`NONEMPTY`, money, cfg, never items | ok; TTL detail and floors in the content-authority ledger. `NONEMPTY`/`TREASURE` are box-only (corpse/trader flags are 0) | `xrr_send_container_ready`, `xrr_receive_container_ready` (`sync/xrr_container_sync.cpp`) |
| Boxes step 2: the trader prep is "the restock check" | **imprecise**: `xrr_prepare_trader_stock` runs `trade_manager.update(npc, false)`, the resupply check, never the restock; the restock is `buy_supplies`, peer-gated (`script_game_object3.cpp`) | `xrr_net_server.script`, `net/xrr_rpc_npc_trade.cpp` |
| `xrr_trade_open_after_lock` opens on `CONTAINER_READY`; inside the TTL at once | ok (`xrr_trade_request_stock_if_needed`, `TRADER_SYNC_TTL_MS` 5000, `STOCK_REQUEST_RETRY_MS` debounce; `xrr_schedule_trade_open` → next tick) | `sync/xrr_trade_sync.cpp` |
| Arrival refresh via `xrr_on_object_net_spawn` + `xrr_note_open_partner` | ok: `xrr_refresh_open_partner_on_arrival` keys on the CSE parent | `sync/xrr_alife_send.cpp`, `sync/xrr_container_sync.cpp` |
| `NONEMPTY` decided by the host | ok | `xrr_send_container_ready` |
| Parts minted on look voice themselves as `SE_DATA` | ok, via the `se_save_var` wrap → `xrr_enqueue_parts_resync` (item_sync "The runtime voice of se data") | `xrr_mint_parts_on_look` (`sync/xrr_item_se_data.cpp`) |
| What the peer saves: box/ground/non-player items saved; peer moves keep `flCanSave` on | ok | `xrr_move_item` (`POS`) |
| "A copy is not saved only if it failed to adopt the host's id" | **guide wrong (no anchor)**: a failed claim spawns nothing; the gear restore's identity-less mint (`player/xrr_pending_restore.cpp`) sets no flag. Drop the sentence | — |
| Never saved: mirrors/corpses, avatars + gear, `WORLD_OBJECT_SPAWN` copies, grenades | ok for mirrors (`mirror/xrr_mirror_spawn.cpp`), avatar gear (`POS` materialize/promote), world objects (`sync/xrr_world_objects.cpp`), the host's relayed grenade (`net/xrr_rpc_player_sync.cpp`); peer grenade copy not re-traced | — |
| Gap: state before its row lands is refused and lost | ok: `merge_into_parked` covers only parented spawns, not parked creation rows | `xrr_handle_item_state` |
| Gap: state for an item whose client object is still spawning writes only the CSE | ok (`online_without_client`, `applied, no client object`) | `IFP` |
| Gap: a skipped queued row's held-back state is never sent | ok: `item_state_target` returns nothing while `xrr_creation_rows_pending` | `IFH` |
| Gap: pending item props timer "has not fired since creation rows landed" | **ok in the logs, not in code** — see `memory_W1_item_facts.md` (X10) | `xrr_tick_pending_item_props` |
| Gap: `fix()` pin not in the cut; client-flags queue cleared on `LOAD_LEVEL` | ok: the cut writes no per-row flags (only `xrr_write_creation_rows` does); `xrr_item_facts_peer_clear` clears `s_client_flags` | `sync/xrr_world_rows.cpp` |
| Gap: a host se var write on an item held offline never leaves the host | ok: `host_voices_item` needs a live object, `xrr_item_rides_world_channel` a parentless one | `xrr_tick_pending_parts_resync` |
| Gap: `CONTAINER_READY` in `is_world_family` | ok | `net/xrr_net_rpc.cpp` |
| Gap: peer trades never change the host trader's money | ok (no `set_money` on the host trade path) | `sync/xrr_trade_sync.cpp` |
| U-row: creation rows have no level filter | ok: `xrr_on_alife_object_added` records every add; `skip_reason` has no level test | `sync/xrr_creation_rows.cpp` |
