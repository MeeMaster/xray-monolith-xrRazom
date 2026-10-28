# Item sync: the items players hold, move and loot

How an item keeps one identity and one state across machines while players carry, drop, give, trade
and loot it. Read [world_sync_objects.md](world_sync_objects.md) first: it covers how every
non-creature item reaches a peer (rows, creation rows, item facts, `CONTAINER_OPEN` /
`CONTAINER_READY`). This guide starts where that one stops: what an item carries, how a peer acts on
items, and how the peer's own inventory survives. Engine and vanilla item rules (condition
authorities, upgrades, addons, ammo order) are in
[alife-objects-ids.md](../engine/alife-objects-ids.md#items) and are not repeated here. Mod authors
want [modding_guide.md](modding_guide.md) §4.6 and §5.7.

Paths are relative to `src/xrGame/xrRazom/` unless stated otherwise. Lua scripts are in
`xrRazom/gamedata/scripts/`.

**In short:** an item has one id, the host's, for its whole life. The host holds every item,
including each peer's inventory, which sits on the peer's avatar. A peer never changes a host item by
itself: it sends an `ITEM_INTENT`, and the host moves or changes the real entity, which then reaches
every peer as an item fact. Wherever an item is created from data, it is built from an
`XrrItemSnapshot`, baked into the spawn first and finished after it comes online.

## Contents

- [Identity](#identity) — host ids, the peer's lease, ids kept across rejoin and load
- [What an item carries](#what-an-item-carries) — `XrrItemSnapshot`, bake then apply, ammo, the
  grenade launcher, se data and m_data riders, parts
- [The peer's own inventory](#the-peers-own-inventory) — reports, PeerDb, restore
- [Peer actions on items](#peer-actions-on-items) — the intent ops, takes, drops, gifts,
  container-held writes
- [Containers and loot](#containers-and-loot) — stash reads, contents across the offline switch,
  corpse loot, mutant loot, traders
- [Rules](#rules)
- [Logs and debugging](#logs-and-debugging)
- [Known gaps](#known-gaps)

## Identity

**One id per item, minted by the host.** A peer mints ids only for items it creates in its own
inventory, and only from a block the host leased to it.

**The lease.** The host leases each peer a block of `LEASE_INITIAL` (512) ids (`core/xrr_id_space.h`).
The peer asks for a refill when its pool falls to half. All three hand-out paths go through
`host_mint_into_lease`:
- `host_grant_lease`, at `CLIENT_READY`;
- `host_mint_lease_inline`, inside the level send;
- `host_refill_lease`, on the peer's request.

A lease is freed when its peer disconnects and when the session ends. At an a-life load the host
re-takes every leased id in the rebuilt id generator (`host_reserve_lease_records_after_load`,
`core/xrr_id_space.cpp`).

**Peer-held items keep their ids** across rejoin, host save load and level transition. The PeerDb
record stores each item's id, and the host keeps those ids reserved while the peer is away:
1. At the peer's disconnect, `xrr_reserve_gear_ids_at_disconnect` re-takes its recorded ids.
2. At every a-life load (`xrr_reserve_gear_ids_after_load`, `sync/xrr_possession.cpp`), the host
   reserves the recorded ids of every peer in the sidecar. Connected peers come first, then the
   others by `last_seen`, newest first.
3. It stops reserving when free ids would fall below the floor, `xrr_gear_reserve_floor()` =
   (max players + 1) × `LEASE_INITIAL`. A skipped peer is named in the log; its items get new ids
   when it next joins.
4. At `CLIENT_READY`, `xrr_reserve_recorded_gear_ids` runs before the lease grant, so the grant
   cannot hand out a recorded id.
5. `xrr_materialize_avatar_inventory` then creates the avatar's items at their recorded ids. An id
   the loaded world already owns is left in PeerDb only.

Why the marks are never freed across a generator, and what happens to bolts, is in
[alife-objects-ids.md](../engine/alife-objects-ids.md#ids). The design and its measurements are in
[xrr_stable_peer_item_ids.md](../designs/ids/xrr_stable_peer_item_ids.md).

**No path mints a fresh id for an item that already exists.** A peer's drop, sale or gift moves the
host's entity. The host spawns an item for a peer only when no entity stands behind the id: an item
the peer made itself and has not reported yet. `xrr_promote_leased_id` spawns it at the peer's id,
leased or free, never at a new one, and returns nothing when the id is taken.

## What an item carries

### The snapshot

`XrrItemSnapshot` (`sync/xrr_item_snapshot.h`) is the one description of an item's state. Every
channel that hands over a whole item uses it: intents, gifts, PeerDb records, restores, container
writes. Most of its fields have an `InvFieldMask` bit (`net/xrr_net_rpc.h`) that carries the same
field as a delta.

| Field | Bit | Source on the item |
|---|---|---|
| `condition` | `INV_F_CONDITION` | `CInventoryItem` condition |
| `ammo_count` | `INV_F_COUNT` | a `CWeaponAmmo` box's stack |
| `ammo_elapsed`, `ammo_type` | `INV_F_AMMO_ELAPSED`, `INV_F_AMMO_TYPE` | a weapon's loaded rounds and `m_ammoType` |
| `remaining_uses` | `INV_F_REMAINING_USES` | an eatable's uses |
| `addon_state`, `scope_index` | `INV_F_ADDON_STATE` | addon flags, `m_cur_scope` |
| `gl_grenades` | `INV_F_GL_GRENADES` | the underbarrel launcher, packed `type << 6 \| count` |
| `upgrades` | `INV_F_UPGRADES` | the installed upgrade list |
| `se_data_blob` | `INV_F_SE_DATA` | the item's Lua data (below); always last on the wire |
| `attached` | `INV_F_ATTACHED` | bone-attached to its owner; peer mirrors only |
| `fire_mode`, `gl_mode` | none | the weapon's fire mode and launcher mode |

The delta has three bits with no snapshot field: `INV_F_SLOT`, `INV_F_PLACE` (where the owner keeps
the item) and `INV_F_FIXED` (a pinned physics shell).

Two constructors matter. `from_item(itm)` captures everything, the Lua blob included.
`matcher_of(itm)` captures without the blob, for an item this machine does not hold. Only the item's
holder may send its blob. The blob's m_data part is a complete set, so a blob captured on another
machine would delete the entries that machine lacks.

### Bake, then apply

An item built from a snapshot is finished in two steps (`xrr_spawn_item_with_snapshot`,
`sync/xrr_item_snapshot.cpp`):

1. **Bake.** The engine fields that `net_Spawn` reads go into the server entity before the item comes
   online (`bake_into_cse`): condition, upgrades, ammo, ammo type, addon flags and scope. With an
   offline or absent parent, the item is spawned with `spawn_item` and baked. With an online parent, a
   temporary entity is baked, written into one spawn packet and spawned with `Process_spawn`, the way
   vanilla spawns into an online parent.
2. **Apply.** `xrr_defer_item_props` (`sync/xrr_container_sync.cpp`) first writes the Lua blob to the
   server entity, before the item's binder can run. After the item is online it calls `apply_to`,
   which re-applies every field. That is what sets the fields only the client object holds:
   remaining uses, the launcher's grenades, fire mode and launcher mode.

Callers: the peer's parented `ITEM_SPAWN` (`spawn_copy`, `sync/xrr_item_facts_peer.cpp`), the gift
recipient (`xrr_spawn_gift_into_actor`, `sync/xrr_send_to_peer.cpp`), avatar materialisation and
leased-id promotion (`sync/xrr_possession.cpp`). The rejoin restore
(`XrrPendingRestore::inject_at_world_create`, `player/xrr_pending_restore.cpp`) bakes by hand the same
way.

**Why bake at all.** Anything that captures the item between its spawn and the deferred apply sees
section defaults. For example, the recipient's `ADD` would record a gifted weapon without its scope
and upgrades, and the next rejoin would restore it that way. A baked item is complete before any
callback can read it.

### Ammo and the grenade launcher

**The loaded ammo type rides with the count** on every path: snapshot, delta, PeerDb, and the
mirrors' magazines (`CWeaponMagazined::RefillMagazineForMirror` refills from `m_ammoType`). The
order rule (type before count) is in [alife-objects-ids.md](../engine/alife-objects-ids.md#items).

**A reload reports the count and the type together.** On a peer, `xrr_on_weapon_reload`
(`net/xrr_item_intent_send.cpp`) sends one mutate with `AMMO_ELAPSED | AMMO_TYPE`, a second one with
`GL_GRENADES` for a weapon with a launcher, and a `COUNT` mutate for the ammo box it drew from. On
the host it broadcasts one `ITEM_STATE` with all three weapon bits. A reload commits a pending ammo
switch, so the type can change there.

**The launcher's round is reported on load and on fire.** Firing bypasses the reload seam, so
`CWeaponMagazinedWGrenade::LaunchGrenade` calls `xrr_on_gl_grenade_change` right after it consumes the
round. On a peer that sends a `GL_GRENADES` mutate; on the host it broadcasts `ITEM_STATE`.

**Capture the launcher by mode.** In grenade mode the engine swaps the two magazines.
`GetCanonicalMagazines` returns them in fixed roles, and every capture uses it.

**The launcher is never baked.** The single-player branch of `CWeaponMagazinedWGrenade::net_Spawn`
sets the round count but never fills `m_magazine2`, so a baked count gives a launcher that reads
loaded and cannot fire. `apply_to` instead refills `m_magazine2` with `SetAmmoType2` +
`SetAmmoElapsed2` after the weapon is online, when its size differs from the snapshot's count.

**An emptied stack is a removal.** When a peer drops an empty ammo box or an empty eatable,
`xrr_on_actor_item_drop` reports a `REMOVE` (`DEPLETED` or `CONSUMED`) instead of a drop, so the host
never spawns a full box from the husk.

### Lua item data: se data and m_data riders

Mods keep per-item state in two Lua places. Both ride in the snapshot's blob
(`sync/xrr_item_se_data.cpp`).

**`se_object[id]`.** The whole sub-table that `se_save_var(id, …)` writes travels with the item. Known
keys: `parts`, `info` (a PDA's contents), `unpatched` (an armour disguise), `healing_charge`. Only the
key `name` (`se_save_var`'s own metadata) is stripped, together with values that are not plain data.
Tables nest up to 6 levels. The blob is applied to the server entity right after spawn, which works
before the item is online because `se_save_var` needs only the server entity.

**Declared m_data keys.** Some mods keep `m_data.<key>[item_id]` tables instead. A declared key rides
as one extra pair, `"m_data"`, in the same blob (`write_item_mdata_pair`). Declaring a key, its rules
and its `apply` hook are in [modding_guide.md](modding_guide.md) §5.7. `xrr_item_mdata.script` owns
the capture (`xrr_item_mdata_capture`) and the apply (`xrr_item_mdata_apply`). Its
`declare_builtins` covers the mods xrRazom supports out of the box; `xrr_patch_mags_redux` and
`xrr_patch_toxic_air` declare their own keys.

Three timing rules keep the riders correct:
1. **The prime runs only from `actor_on_update`.** It fires the mods' `save_state` to read their
   tables, and many `save_state` bodies need a live world. A joining peer applies blobs before its
   first update. So the prime must never run inside a capture or an apply.
2. **The host holds a joiner's `CLIENT_READY` until its own prime is done** (`xrr_item_mdata_ready`,
   at most 30 s). After the ceiling it serves the join without riders and logs it.
3. **Change detection is a once-a-second content poll** of the local actor's inventory. A content
   signature is used, not table identity: some mods mutate the same table in place. Powered Exos
   rewrites its power every 400 ms, so a worn exo voices one mutate per second.

### Parts

Weapon Parts Overhaul keeps each part's condition in `se_object[id].parts`, so parts ride the blob.
What needs a rule is *who rolls them*, because vanilla rolls on first look and a second roll changes
the numbers.

- **A peer rolls only items its own actor holds.** `xrr_patch_client.script` wraps
  `item_parts.evaluate_parts` and calls the original only when the item's parent is the peer's actor.
- **The host rolls for a peer's look.** When it builds a `CONTAINER_READY` reply,
  `xrr_mint_parts_on_look` (`sync/xrr_container_sync.cpp`) rolls every item in that box, corpse or
  trader, and the result goes out as `SE_DATA`. Items an avatar holds are skipped: they are the
  peer's.
- **Roll on look, never at capture.** A capture is world state going out. An item's condition is not
  settled right after it spawns, and WPO freezes the first roll for good.
- **Applying is silent.** The machine that moves an item records the move; the machine that applies a
  host-issued move does not echo it back. `xrr_verb_applying()` (`sync/xrr_possession.cpp`) marks that
  window, and a peer's condition and container-write seams check it.

The design is [xrr_parts_ownership.md](../designs/peer-authority/xrr_parts_ownership.md).

## The peer's own inventory

The peer is the authority on its own inventory. It reports, and the host records.

1. **The peer reports** each change as an `ITEM_INTENT` op (wire layout in
   [xrr_sync_reference.md](xrr_sync_reference.md#item_intent-wire-layout)): `ADD` with a full
   snapshot, `REMOVE` with a reason, `MUTATE` with a field mask.
2. **The host records** it in PeerDb (`player/xrr_peer_db.cpp`; saved beside the host's save as
   `<save>.xrr_peers`) and applies it to the avatar's copy of the item.
3. **The host forwards a `MUTATE` as received** (`xrr_forward_item_state`), to every other peer. It does
   not re-read the item, so the diff the peer sent is the diff they get.
4. **A `MUTATE` for an id the host does not know** logs `MUTATE for unknown pid` and asks the peer to
   resend its inventory (`REQUEST_INVENTORY`), at most once per 5 s per connection.

**Restore.** On a rejoin the host serves the peer its recorded gear at the recorded ids, and the
peer's world build creates it baked (`inject_at_world_create`). The peer's own save is never the
source: the host's record is.

**Vitals ride the same record.** Hunger, thirst, sleep, boosters, radiation and wounds are a
Lua-built blob (`xrr_collect_condition_blob`, `xrr_net_client.script`). The peer's Lua rebuilds it
every 5 s, and C++ sends it as `PEER_CONDITION` only when it changed (`sync/xrr_peer_report.cpp`).
The host stores it in the peer's record and sends it back when the avatar spawns.
`OnPeerConditionRestore` sets the saved levels exactly and re-baselines the thirst and sleep
checkpoints, so the restore causes no catch-up jump. See also
[xrr_peer_vitals_via_cse.md](../designs/avatar/xrr_peer_vitals_via_cse.md).

## Peer actions on items

A peer never moves or changes a host item locally. It sends an `ITEM_INTENT` op, and the host acts on
the real entity. The move then reaches everyone, the sender included, as an ordinary `ITEM_MOVE`
from the ownership seam.

| Op | What the host does |
|---|---|
| `TAKE_GROUND`, `TAKE` | `xrr_peer_take_item`: the take seam, then the transfer to the avatar |
| `DROP` | moves the avatar's item to the ground (below) |
| `PUT` | moves it into the container |
| `BUY`, `SELL` | moves the item between the avatar and the trader (`sync/xrr_trade_sync.cpp`) |
| `GIVE` | moves the item to the recipient's avatar and tells the recipient |
| `DETACH_ADDON`, `UNLOAD`, `DISASSEMBLE` | acts on a container-held or ground item |
| `CONTAINER_MUTATE` | applies a field write to a container-held item (below) |

The transfer itself (`xrr_transfer_item`, `sync/xrr_possession.cpp`) uses the vanilla ownership
events ([xrr_sync_reference.md](xrr_sync_reference.md#possession-transfer-events)). It also updates
PeerDb for both avatars at the moment of the move.

### Takes

A peer's take fires no `actor_on_item_take` on the host, because a reparent fires no engine take
callback. Host scripts that track items by id would never hear of it. So `xrr_peer_take_item` runs a
seam first:

1. It resolves the live item (`net_Find`). Without one, there is no seam and no take.
2. It snapshots the item (`from_item(itm, false)`).
3. It fires the Lua callback `xrr_on_peer_item_take` (through `xrr_host_on_peer_item_take`,
   `xrr_net_server.script`) while the item is still the host's.
4. It snapshots again. A difference (`xrr_inv_fields_diff`) goes out as `ITEM_STATE` and also rides
   the transfer as a refresh, applied before the move is visible.
5. It transfers the item to the avatar.

Handlers: `xrr_patch_game_setup` (the condition roll), `xrr_patch_anomalies`, `xrr_patch_drx_da`,
`xrr_patch_rf_packages`, `xrr_patch_radio`, `xrr_patch_release_item_manager`.

**Never replay `actor_on_item_take` on the host for a peer.** Many of its handlers act on the host's
own screen, input or inventory; a survey of GAMMA's is in the design's §3.
`item_weapon.ammo_aggregation`, for one, would release the peer's item and recreate it in the host's
actor. Host bookkeeping gets a small adapter on the seam instead.

**Write a roll synchronously** (`set_condition`, `set_remaining_uses`, `ammo_set_count`). A roll
queued through `alife_process_item` applies a tick later, after the peer already owns the item.

When a GAMMA value differs between host and peer, check first whether the mod reads it from the item
at all: a Lua table in actor `m_data` is the more likely owner.

The design is [xrr_peer_item_take_seam.md](../designs/peer-authority/xrr_peer_item_take_seam.md); the
handler API is in [modding_guide.md](modding_guide.md) §4.6.

### Drops

1. **Peer:** `xrr_on_actor_item_drop` sends `DROP` with the position, the shared id and a full
   snapshot, then `REMOVE` with reason `TRANSFERRED`.
2. **Host** (`xrr_handle_player_item_drop`, `net/xrr_rpc_player_sync.cpp`), in this order:
   - the avatar holds the id: transfer it to the ground, at the same id;
   - the host has some other entity at the id: tell the peer the truth
     (`xrr_restate_item_to_sender`);
   - otherwise the id is a leased one: `xrr_promote_leased_id` spawns it baked, at that id.

A sale to a host trader takes the same three arms (`xrr_host_process_sell`).

### Gifts

A "Send To" gift moves the real item. The host's `GIVE` handler transfers it from the giver's avatar
to the recipient's, and that transfer updates both PeerDb records. On the recipient,
`xrr_spawn_gift_into_actor` (`sync/xrr_send_to_peer.cpp`):
- when `ITEM_MOVE` has already brought the item in, only queues the snapshot as a refresh
  (`xrr_defer_item_props`);
- otherwise claims the host id ([the claim](world_sync_objects.md#the-claim)) and spawns the item
  baked. A claim that must wait parks the spawn.

The giver marks the item (`xrr_mark_send_to_peer_transfer`), so its own drop seam reports a
`REMOVE TRANSFERRED` instead of a drop.

**Section-only gifts** are the host handing a peer a fresh item, as a use-intent pickup does:
`XrrPlayers():SendGiftSection(netid, section, condition)` → `xrr_item_intent_gift_section`. It sends
a snapshot with no id and an empty sender nick, which makes it a quiet grant with no notice. Only the
recipient's own `ADD` records it. It carries section and condition only, so use it for simple items.

### Container-held writes: the chain window

Workshop, cooking and repair dialogs change items that sit in a box: a toolkit's charge, a part's
condition. On a peer these writes would stay local. So:

1. **`xrr_patch_workshop.script`** wraps `InitCallBacks` of the craft, repair and upgrade dialogs,
   cooking and item repair (and the artefact melter, if installed). After the original, it re-adds the
   button callback so that on a peer it runs the dialog's method inside the **peer chain window**.
   It never overrides the class methods, so mods that hook those methods after us still run inside the
   window.
2. **The window** (`XrrNet():SetPeerChainWindow`, `XrrNetManager::peer_chain_window`) lets the same Lua
   chain run on the peer as on the host. Inside it:
   - the peer's create gate lets item creates through;
   - a host-owned release is forwarded to the host instead of refused (`alife_release`,
     `xrr_core.script`);
   - a write to a container-held item is forwarded (`xrr_peer_container_mutate_parent`).
3. **The forward is a report, not a request:** `CONTAINER_MUTATE` (`xrr_send_container_mutate`,
   `sync/xrr_container_intent.cpp`) with condition, remaining uses or se data.
4. **The host** (`xrr_handle_container_intent`, `net/xrr_rpc_npc_trade.cpp`) accepts only those three
   fields, and only when the item's parent is the named container: a box, a corpse or a dead avatar.
   It applies the write, re-reads the item and forwards `ITEM_STATE` to the other peers.

A parts re-roll queued inside the window keeps that fact (`in_window`), so its later `SE_DATA` is
forwarded too.

**A uses write to an item the host holds offline is dropped**, with a log line. Remaining uses are not
on the server entity, so a silent apply would lose the charge.

## Containers and loot

What `CONTAINER_OPEN` prepares and what `CONTAINER_READY` carries is in
[world_sync_objects.md](world_sync_objects.md#boxes-corpses-and-traders). The sections below cover
what sits on top.

### Stash reads: the world m_data mirror

Some mods read a whole world registry in `m_data` to find stashes near the player. A peer has no such
table, because a peer never saves the host's `m_data`. `WORLD_MDATA` mirrors a short manifest of keys
(`xrr_world_mdata.script`): `player_created_stashes`, `workshop_stashes`, `anomalous_hidden_stash`,
`anomalous_stashes`, `multifetch_data`.

The rotation, the immediate push (`XrrWorld():TouchWorldMData`) and the apply are described for mod
authors in [modding_guide.md](modding_guide.md) §5.6. Two rules sit on top:

- **The host's join push must leave the broadcast byte cache alone** (`xrr_world_mdata_send_join`,
  `sync/xrr_world_mdata.cpp`). That cache records what the already-connected peers hold; refreshing
  it at a join would leave them on stale bytes.
- **A key joins the manifest only if every whole-table reader is safe to run on a peer.**
  `harvester_stashes` fails that test: `bind_artifact_harvester` walks the whole table, and a peer
  running it duplicates artefacts.

`WORLD_MDATA` is not a join-flow message, so the peer applies the join push after its first update.
The design is [xrr_peer_nearby_stash_reads.md](../designs/peer-authority/xrr_peer_nearby_stash_reads.md).

### Container contents across the offline switch

The peer does not save its container children: their `flCanSave` is off, so the host's world stays
the source. Vanilla's offline switch releases unsaved children, which would delete them on the peer.
Two engine guards keep them:
- `CSE_ALifeInventoryBox::add_offline` (`alife_dynamic_object.cpp`) skips the release under
  `xrr_is_peer_session()`;
- the trader and NPC version (`alife_trader_abstract.cpp`) skips it for a remote-authored entity or a
  corpse (`xrr_is_remote_authored_or_corpse_se`).

The design is [xrr_peer_container_content_authority.md](../designs/peer-authority/xrr_peer_container_content_authority.md).

### Corpse loot

**Corpse loot is generated at the first open, by vanilla, on the host.** That keeps every mod wrapper
on `death_manager.create_release_item` in the chain (Haruka's Scavenging XP, FDDA body search,
Ironman).

1. **Peer → host: `CONTAINER_OPEN`** with kind corpse.
2. **Host:** `handle_container_open` (`net/xrr_rpc_npc_trade.cpp`) calls Lua `xrr_ensure_corpse_loot`
   (`xrr_net_client.script`). It sets `_G.xrr_looting_for_peer`, so a wrapper can tell the looter is a
   peer (`xrr_patch_skills` reads it), runs `create_release_item`, then
   `item_money.actor_on_loot_money`.

**On a peer, only the leaves are muted.** `xrr_patch_client.script` turns off the functions that mint
items (`death_manager.create_item`, the `try_spawn_*` family, money, treasure, random loadouts) and
keeps `create_release_item` itself, so mod wrappers on it still run. `guaranteed_loot`'s `npc_on_use`
is unregistered on the peer.

The design is [xrr_corpse_open_signal.md](../designs/peer-authority/xrr_corpse_open_signal.md).

### Mutant loot

Mutant parts are virtual. Vanilla `ui_mutant_loot` rolls the table on first open, caches it in the
corpse's pstor (`loot`), and spawns straight into the looter. Monsters are not inventory owners, so
container sync cannot carry it. `MUTANT_LOOT` (`sync/xrr_mutant_loot_sync.cpp`) has four sub-actions:
`REQUEST`, `STATE`, `CLOSE`, `LOOTED`.

1. **Peer → host: `REQUEST`.** The peer's wrap of `ui_mutant_loot.start` sends it and opens nothing
   yet.
2. **Host** (`OnMutantLootRequest`, `xrr_net_server.script`): takes the per-corpse lock, sets the
   `looted` flag, and replies `STATE` with a verdict:

   | Verdict | Meaning |
   |---|---|
   | 0 | granted; the stored remainder of a part-looted corpse follows |
   | 1 | nothing to loot |
   | 2 | decayed (`mutant_loot.ltx`, default 7200 s) |
   | 3 | in use by another player |
   | 4 | granted; nothing stored yet |

3. **Peer:** on 0 or 4 it opens vanilla's own UI. On 4, vanilla `FillList` rolls the loot **on the
   looter**, so the looter's skill XP, hunt-kit bonus and kill tracker all fire on the peer.
4. **Peer → host: `CLOSE`**, with what remains. The host stores it (a nil table stores nothing: an
   empty table would read as "rolled, empty"), releases the lock and broadcasts `LOOTED`.

**The lock has no timeout.** Only `CLOSE` or the peer's disconnect releases it.

**FDDA's animation re-enters `start`.** The wrap passes a call carrying `ea_flag` through
synchronously, because FDDA reads `ui_mutant_loot.GUI` right after it, and only defers the first
call. If the request cannot be sent (the corpse is not mirrored), it falls back to a local open.

**The host must not roll for a peer.** The roll's tail (XP, voice lines, kill tracker) is
looter-centric; on the host it would credit the wrong player. It is the same mistake as replaying the
take callback.

### Traders

A peer's trader mirror runs no `xr_logic`, and vanilla `trade_init` would read the spawn's `[logic]`
rather than the host's live one. So the peer would price with the wrong trade profile. The trade UI
is Lua, so the peer's local `trade_manager` entry is the whole pricing truth.

1. The host's `CONTAINER_READY` for a trader carries the trader's live trade cfg path, read by Lua
   `xrr_get_trader_cfg`.
2. The peer applies it before the window opens: `apply_trader_profile`
   (`sync/xrr_trade_sync.cpp`) → Lua `xrr_apply_trader_profile`, which stores it in
   `XrrTraderProfiles[id]` and re-inits trade.
3. `xrr_patch_client.script`'s `trade_init` wrap substitutes the stored profile, so a later generic
   re-init cannot undo it, and its `trade_manager.update` keeps the profile without restocking.

No vanilla trader changes its cfg at runtime, so one profile per open is enough. Buying and selling
are intents; see [xrr_sync_reference.md](xrr_sync_reference.md#trade-has-no-message-slots).

## Rules

- **Never mint a fresh id for an existing item.** Move it, restate it, or refuse.
- **Bake before online.** Never let a callback capture an item that is still at section defaults.
- **Only the holder states an item's Lua blob.** Use `matcher_of` for anyone else's item.
- **Never run actor-centric vanilla for a peer on the host** (the take callback, the mutant roll).
  Give host bookkeeping an adapter on a seam instead.
- **Roll on the looker or the looter,** not at capture and not on a machine that substitutes for
  them.
- **The machine that moves an item records it; the machine that applies a move stays silent.**

## Logs and debugging

Host:
- `[xrRazom][idspace] host session start …`: the id census (`log_high_water`), four lines ending in
  `offline gear reservations=N floor=F free=M`. It runs once per session start, before the session's
  growth.
- `[xrRazom][INV] MUTATE for unknown pid=…`: a peer reported an item the host does not record.
- `[xrRazom][ItemMData] prime still pending after N ms — serving …`: the m_data hold hit its
  ceiling.
- `offline on host — uses write dropped`: a container write to an item whose box is offline on the
  host.

Peer:
- `[xrRazom][ItemMData] primed on […]`: the declared keys, once per session.
- `[xrRazom][srm] refused host-owned`: the peer's `safe_release_manager` refused a host id.

Warning signs: repeated `MUTATE for unknown pid` lines, and `ItemState … refused` outside the first
seconds after a load.

**Reproducing an offline-box bug on GAMMA.** GAMMA's Alife optimization takes a box offline when it
is more than 495 m from every player, and widens the switch radius to 1250 m for 10 s after every
level load and sleep (through vanilla's `auto_switch` mechanism, `xr_patch.script`). So a repro needs
the box far away *and* some minutes on the level; otherwise the box never goes offline and the test
silently reads as "no bug".

## Known gaps

The gaps shared with all non-creature sync (state before a row lands, client-only fields on a
still-spawning item, the item props timer) are in
[world_sync_objects.md](world_sync_objects.md#known-gaps).

- **A gifted or looted weapon may record an empty launcher.** The recipient's `ADD` captures the
  launcher before `apply_to` refills it, so its PeerDb record can say 0 rounds.
- **The host's `safe_release_manager` is vanilla.** The id + section check on deferred releases is
  installed on peers only (`xrr_patch_client.apply()`). On the host, a release queued by a stored id
  releases whatever holds that id when the queue drains. A mod that stores an item's id across a
  rejoin is exposed (NTA's stash tasks queue such a release).
- **`remaining_uses == 0` cannot be stated** in a snapshot: `apply_to` treats zero as "not set".
- **Peer trades never change the host trader's money.**
- **A host save while a peer holds a mutant-loot lock** leaves that corpse locked.
- **A dead avatar's inventory cannot be looted.** Vanilla's loot window does not recognise the
  avatar's class, so it shows empty. This is deliberate, see
  [xrr_wave6_reparent_verb.md](../designs/peer-authority/xrr_wave6_reparent_verb.md).
