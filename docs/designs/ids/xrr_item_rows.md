# Items: what still travels outside the engine's row

Status: proposed. Nothing built. Everything below is from reading code; **†** marks a claim that
needs a run.

Fits under [xrr_network_architecture.md](../architecture/xrr_network_architecture.md), rule C3 and
migration step D3 ("each fact kind writes its record, `ITEM_STATE` first, with remaining uses and GL
rounds as the test"). This doc supplies the engine facts that step needs and names the one item
format that is still hand-rolled.

## Summary

The question was whether `ITEM_STATE`'s field codec should be replaced by the engine's update blob
(`CWeapon::net_Export` / `CSE_ALifeItemWeapon::UPDATE_Write`).

- **No.** The sparse delta keeps its field mask, and the engine's client import (`net_Import`) stays
  unused. Reasons below.
- **Most whole-item sends already use the engine's row**: the world cut, creature inventories and
  every saveable item the host creates mid-session (creation rows, `sync/xrr_creation_rows.cpp`).
- **What is left on the hand-rolled `XrrItemSnapshot` is the player's own inventory**, because its
  record is PeerDb, and PeerDb stores an item as a field list. That is the remaining second format,
  and it is a decision of its own.
- **Two record fields are wrong or missing in the engine** and block D3: loaded GL grenades and
  eatable remaining uses.

## What the engine has

Read in `Level_network.cpp`, `xr_object_list.cpp`, `xrServer.cpp`, `xrServer_process_update.cpp`,
`alife_object_registry.cpp`:

- **Client to server, every frame.** `CLevel::ClientSend` exports every local object with
  `net_Export`; `xrServer::Process_update` reads it into the server entity with `UPDATE_Read`.
  Nothing in xrRazom gates this, so it runs on a peer as well. †
- **Server to client, never.** `xrServer::SendUpdatesToAll` returns under `IsGameTypeSingle()`. No
  item's `net_Import` runs in Anomaly.
- **A row is a one-item save.** `CALifeObjectRegistry::save` writes `Spawn_Write(TRUE)` then
  `UPDATE_Write` per object. `Spawn_Write(TRUE)` includes `client_data`, the live object's own
  `save()`.

Where each item field lives:

| Field | Update blob | `STATE` | `client_data` |
|---|---|---|---|
| Condition | 8-bit, weapons, outfits and helmets only | float | float |
| Magazine count, ammo type, addon bits | yes | yes | yes |
| Fire mode, GL mode | yes | no | yes |
| Shotgun shell types | yes | no | no |
| Ammo box count | yes | yes | no |
| Scope index | no | yes | yes |
| Loaded GL grenades | no | yes, but never updated during play | count only |
| Upgrades | no | yes | no |
| Eatable remaining uses | no | no | yes |

The update blob alone is not a complete item. `STATE` plus fresh `client_data` is.

## Decision 1: the sparse delta keeps its codec

- **The mask isolates.** A condition tick changes condition. A whole blob also writes ammo, the
  weapon state byte and zoom into a copy that may be mid-burst. Vanilla's `CWeapon::net_Import`
  skips ammo while the weapon fires, reloads or switches for this reason.
- **The mask carries authority.** `CONTAINER_MUTATE` and the trade path accept only condition, uses
  and Lua data (`ALLOWED` in `net/xrr_rpc_npc_trade.cpp`). PeerDb merges by mask
  (`on_item_mutate`). A queued spawn merges by mask (`xrr_merge_pending_item_props`).
- **The blob is ambiguous in grenade mode.** `CWeapon::net_Export` writes `iAmmoElapsed` and
  `m_ammoType` raw, and in grenade mode those are the launcher's. `XrrItemSnapshot::from_item` reads
  both magazines through `GetCanonicalMagazines` for that reason.
- **Condition would lose range.** The blob holds it for three classes only, at 8 bits.
- **Nothing would be deleted.** The receiver would decode the blob into a server entity and then
  copy the permitted fields out by mask, which is the merge that exists today.

Vanilla's own answer to a sparse reliable change is the event (`GE_ADDON_CHANGE`,
`GE_INSTALL_UPGRADE`), one per fact. `ITEM_STATE` is that, as one message for all facts.

## Decision 2: `net_Import` stays unused

A change applied to a live item goes through `XrrItemSnapshot::apply_to`, as today. `net_Import`
would need every guard `apply_to` already has:

- a GL mode change there runs `SwitchMode`, which spawns a fake grenade and plays the HUD animation;
- zoom is gated on `H_Parent()->Remote()`;
- `InitAddons` must run only on a real addon change (`apply_to` records why).

## Decision 3: no serializer change

The update blob is written into save files. Adding a field to it, or to `STATE`, is a
`SPAWN_VERSION` step and a standing conflict with upstream on the next change there. A missing
record field is fixed by writing an existing field (below), not by adding one.

## The two record fields D3 needs

| Field | State today | Fix |
|---|---|---|
| Loaded GL grenades | `CSE_ALifeItemWeapon::a_elapsed_grenades` exists and is saved, but only multiplayer code writes it. The live count rides `client_data` | The live weapon writes it into its server entity on launcher fire and reload, as `CWeapon::sync_cur_scope_to_server` does for the scope index. One unguarded edit in `WeaponMagazinedWGrenade.cpp`; needs the relaxed engine rule |
| Eatable remaining uses | No server-entity field. Only `client_data` holds it | Open, see below |

**Remaining uses has no record field, and decision 3 rules out adding one.** Two ways to give D3 its
"fact applied to an offline copy" behaviour:

- **Write it into `client_data`.** The fact handler patches the uses byte inside the stored
  `client_data`, which the item's `load()` reads at online. It needs the byte's offset in
  `CEatableItem::save`'s output, which depends on every base class's `save`.
- **Keep it a rider.** The rows already carry it that way
  ([item_sync.md](../../guides/item_sync.md#known-gaps), "an offline host item's uses ride only the
  rows' rider"). A fact for an offline copy parks until the copy is online. That is the second park
  C3 wants to avoid, kept for one field.

Recommendation: the rider. One field does not justify parsing `client_data` by offset.

A related defect, same source: with a weapon in grenade mode the per-frame export puts the
launcher's count into `a_elapsed`, and `xrr_item_snapshot_of_se` reads that as the primary magazine
when the item has no live object. †

## What is still a second format

| Whole-item send | Format | Why not a row |
|---|---|---|
| World cut, creature inventories, saveable items the host creates | Row | — |
| `ITEM_SPAWN` for an unsaved item (debris, a promoted bolt) | Snapshot | `xrr_write_creation_rows` writes nothing for an unsaveable root |
| `ITEM_SPAWN` for an item created into a player, and the join items held by players | Snapshot | Rows skip actor-class roots |
| `ITEM_INTENT` `ADD`, gifts, avatar materialise, rejoin restore, `WORLD_CREATE` | Snapshot or `PeerInventoryItem` | The item's record is PeerDb, which stores fields |

So the snapshot survives where the item belongs to a player. Its record there is not a server
entity: the avatar is destroyed at every transition and save load, and PeerDb outlives it
([item_sync.md](../../guides/item_sync.md), "Decisions that stand").

**The remaining convergence is PeerDb holding a row per item** in place of `PeerInventoryItem`'s
field list. It would remove:

- the three PeerDb-to-snapshot converters and the sidecar's own field order (the guide's "adding a
  snapshot field" checklist);
- bake-then-apply for materialise, restore and gifts: a row spawns through the load path.

It would cost:

- a sidecar format change, with the version floor that implies;
- `on_item_mutate` applying a masked change to a stored row, which means decoding it into a
  temporary server entity and re-encoding;
- every reader of a PeerDb item field (the party HUD's armour, quest item counts, `WORLD_CREATE`)
  going through that decode.

Not proposed here. It is worth doing only if the converter checklist keeps producing defects; the
guide's known gaps list two from that family today (an empty launcher recorded on gift, uses of
zero).

## What it means for the gear split

Fire mode and GL mode are per-item facts with no carrier except `PLAYER_EQUIPPED` and the weapon
edge. With decision 1 standing, they become two `ITEM_STATE` fields. The snapshot already holds
both; only the mask bits and the codec lines are new. No engine hook exists for either; the equip
sample already notices a change on the weapon in hand and is the trigger.

## Checks

For the GL grenades edit, host and one peer, base Anomaly:

1. Fire the launcher, then put the weapon in a box without saving. The peer takes it: the launcher
   is empty on the peer.
2. Load the launcher, drop the weapon, let it go offline (walk away), come back: the count is kept.
3. Single-player, xrRazom inactive: save and load with a loaded and an emptied launcher; both
   survive as before.
