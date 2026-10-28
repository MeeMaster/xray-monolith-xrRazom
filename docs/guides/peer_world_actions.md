# Peer world actions: what a peer may change, and how

How a peer changes the shared world: places and picks up furniture, throws a glowstick, deploys a
bed, plants a mine, skips time, tunes the RF receiver. The host owns the world, so in every case the
peer does its own part and the host does the world's part. This guide lists each mechanism and its
traps. Items a peer carries, drops and loots are in [item_sync.md](item_sync.md). The use-intent API
for mod authors is in [modding_guide.md](modding_guide.md) §6, and the TIME_SYNC mechanics are in
[networking.md](../engine/networking.md#the-world-clock).

Paths are relative to `src/xrGame/xrRazom/` unless stated otherwise. Lua scripts are in
`xrRazom/gamedata/scripts/`.

**In short:** split every action into an **actor half** (the acting player's own inventory, screen
and sounds), which the requester runs locally, and a **world half** (create, release, change a world
object), which only the host runs. The peer asks; the host acts; the result reaches every player
through ordinary sync: creation rows, item facts, map spots, `TIME_SYNC`. A peer never fakes the
world half locally.

## Contents

- [Use-intent verbs](#use-intent-verbs) — the wire, dispatch, gifts back, the verb list
- [Hideout Furniture](#hideout-furniture) — place, pick up, lamps, linked stashes, showcases
- [Placed stashes](#placed-stashes)
- [Glowsticks](#glowsticks)
- [Beds](#beds)
- [Mines](#mines)
- [The world clock](#the-world-clock)
- [The RF receiver](#the-rf-receiver)
- [Known gaps](#known-gaps)

## Use-intent verbs

`xrr_use_intent.script` is the general carrier: a peer names a verb, the host runs the handler
registered for it.

1. **Peer:** `xrr_use_intent.request{verb, obj_id, state, args, …}` sends `WORLD_USE_INTENT`
   (`xrr_world_send_use_intent`, `net/xrr_rpc_world.cpp`): `str verb, u32 obj_id, u8 state,
   str args`, reliable, to the host only. It is never relayed.
2. **Host:** `handle_use_intent` passes it to Lua `OnWorldUseIntent` = `xrr_use_intent.dispatch`. An
   unknown verb is dropped with a loud log line; that is what happens when the host lacks the mod. A
   peer that receives one drops it.
3. **Handler:** runs the world half with the sender's netid. The result goes out as normal sync.

The handler and request API, deduplication and the rules for handlers are in
[modding_guide.md](modding_guide.md) §6. Three traps sit outside it:
- **`state` arrives as a raw number.** Compare `state ~= 0`; `0` is truthy in Lua.
- **Anomaly's `strformat` is not `string.format`.** It substitutes `%s` only and leaves every other
  specifier as literal text (`_g.script`). Build `args` with `tostring` and concatenation.
- **Deduplication covers only waiting requests.** The `inflight` set guards requests that have a
  `resolve` function. A fire-and-forget request (no `resolve`) is sent every time.

**Gifts back to the requester.** A pickup verb hands the item to the peer with
`XrrPlayers():SendGiftSection(sender_netid, section, condition)` (`xrr_item_intent_gift_section`,
`net/xrr_item_intent_send.cpp`). It is a quiet grant, carrying section and condition only; see
[gifts](item_sync.md#gifts).

Registered verbs, by patch:

| Verbs | Patch |
|---|---|
| `hf:place`, `hf:pickup`, `hf:lamp_toggle`, `hf:lamp_refuel`, `hf:workshop_stash` | `xrr_patch_hideout_furniture` |
| `hf:stove_stash` | `xrr_patch_hf_expansion` |
| `hf:harvester_stash`, `hf:showcase_mount` | `xrr_patch_hf_gadgets` |
| `hf:radio_power`, `hf:radio_volume`, `hf:radio_channel` | `xrr_patch_hf_radio` |
| `xrr:stash_pickup` | `xrr_net_server` (host half) |
| `gs:throw`, `gs:pickup` | `xrr_patch_glowstick` |
| `anomstash:place`, `anomstash:pickup` | `xrr_patch_anomalous_stash` |
| `campfire:place` | `xrr_patch_campfire_placeable` |
| `mags:eject`, `mags:unload`, `mags:drop`, `mags:eject_ground` | `xrr_patch_mags_redux` |
| `wpo:fieldstrip`, `wpo:replace_part` | `xrr_patch_wpo` |
| `pba:corpse`, `pba:bleed` | `xrr_patch_pba` |
| `drx_da:flash_time` | `xrr_patch_drx_da` |
| `aysd:advance` | `xrr_patch_aysd` |
| `gso:corpse_stash` | `xrr_patch_gso` |
| `skills:scavenge` | `xrr_patch_skills` |
| `autolooter:delete` | `xrr_patch_autolooter` |
| `dropper:spawn` | `xrr_patch_model_dropper` |
| `xrr_comp` | `xrr_patch_companions` |

The design and its review are in
[xrr_peer_use_intent_seam.md](../designs/peer-authority/xrr_peer_use_intent_seam.md).

## Hideout Furniture

### Placing

A peer cannot create the fixture, so `hf:place` sends everything the host needs
(`xrr_patch_hideout_furniture.script`).

1. **Peer:** two module functions are hooked.
   - `create_object` is the routed site. It forwards only while a source item is pending, so the
     mod's `spawns.ltx` pass, which runs on every machine, stays a no-op on the peer.
   - `func_place_item` keeps the item. The mod's key handler releases the item right after
     `create_object`, and that handler is a local function, so it cannot be wrapped. So the patch
     never passes the item's id to the mod. It releases the item itself in `on_ready` (step 4).
2. **Wire:** `args` = `section|x|y|z|ax|ay|az|lvid|gvid`, then `key=Tvalue` per mod data entry
   (`T` is `b`, `n` or `s`), condition included. The angles are euler, converted on the peer. Numbers
   are written with `tostring`.
3. **Host:** calls the mod's own `create_object`, then `update_data` with the payload. It does not
   fire `hf_on_furniture_place`: its listener opens a recording prompt on the host's screen.
4. **Peer:** resolves the new fixture near the position (`level.iterate_nearest`, same section, an id
   not seen before the send). It releases the held item in `on_ready`. On a timeout the item stays.

The fixture reaches peers as a creation row, carrying its light data.

### Picking up

`hf:pickup` covers every pickup site.

- **Peer entry sites:** the base wrapper's `pickup`, `placeable_furniture.pickup_obj` (radial and
  hold-F), the lamp, piano and radio dialogs, and the workbench's own `pickup` override and dialog.
  `_routable_pickup` names the pickup functions the patch may route. A mod subclass with its own
  unknown `pickup` keeps the vanilla path.
- **Host:** refuses an unresolved netid *before* releasing anything, checks the object, reads its
  condition, releases it, and gifts the item back. For a workbench it also tears down its
  `workshop_stashes` entry.
- **Empty first.** A fixture with a linked box is picked up only when the box is empty, and the host
  checks again. Vanilla would empty the box into `db.actor`, which on the host is the wrong player,
  and the gift carries section and condition only.

`se_object[id]` needs no cleanup: `alife_storage_manager` purges it when the entity unregisters.

### Lamps

- **`hf:lamp_toggle`** is fire-and-forget. The peer runs the vanilla actor half (tool wear, the
  message) and does not set `is_on` itself. The host updates the lamp's data; the change comes back as
  a fixture mutation.
- **`hf:lamp_refuel`**: the peer consumes the fuel and keeps vanilla's local `wrapper.fuel = 1.0`,
  because the lamp binder caches fuel and never re-reads the replicated value. The host sets the
  binder's fuel, or the stored condition when the lamp is not live.

### Linked stashes

A workbench, stove or harvester owns a box that the mod creates lazily on first use. A peer cannot
create it, so the request waits for an answer:

| Verb | Link read by the peer |
|---|---|
| `hf:workshop_stash` | the `workshop_stashes` world registry, mirrored ([stash reads](item_sync.md#stash-reads-the-world-m_data-mirror)) |
| `hf:stove_stash` | a bridge key on the stove, also copied into `stove_stashes` |
| `hf:harvester_stash` | a bridge key only |

**The host handler runs the mod's own create function.** Neither mod separates creating the box from
opening it, but the open is a named time event. So the host calls the mod function, then cancels the
open with `RemoveTimeEvent`. That beats copying the creation logic.

**Reading the link back differs per mod.** The stove writes straight into `stove_stashes`. The
harvester keeps a module-local table that only its own save hook aliases into `m_data`, so the host
calls `bind_artifact_harvester.harvester_save_state(m_data)` first. Never write `harvester_stashes`
from outside, and never mirror it to peers.

The peer opens the box with `xrr_use_intent.open_box_when_online`, which gives up after 10 s.
The stove dialog defers nothing onto itself: it deletes itself on close, so a pending callback would
fire on a dead object.

### Weapon showcases

`hf:showcase_mount` (`xrr_patch_hf_gadgets.script`, the Gadgets copy of `weapon_showcase`) mounts or
unmounts by `state`. `obj_id` is the *item*, not the case, so two mounts on one case do not
deduplicate each other. The displayed weapon is a second world entity created by the host next to the
case.

- **The host publishes the display map** into the case's `se_object` from both its spawn and remove
  functions, so its own mounts replicate too. On the peer the map is a mirror, and
  `respawn_weapon_displays` does nothing there.
- **The map must arrive before a pickup.** `actor_on_item_before_pickup` refuses only the displays the
  map names, so a late map lets a peer take the displayed gun. A `game_object_on_net_spawn` refresh
  (weapons within 5 m) closes that window.
- **Pose and pin are the host's.** The display arrives as a row with its euler angle and the
  `XRR_ROW_FIXED` flag; the peer applies them at spawn. Never re-derive a pin on the peer from the map.
  The mod's freeze fixes each physics element, so the pinned test is `CPhysicsElement::isFixed()`
  (`xrr_item_is_fixed`, `sync/xrr_item_facts_host.cpp`), not the physics object's active flag.

## Placed stashes

Picking up a placed stash (a vanilla backpack, a Hideout Furniture crate, a trash can) fires
`actor_on_stash_remove`, and the stash is listed in vanilla's `player_created_stashes`.
`xrr:stash_pickup` covers the class:

1. **Peer** (`xrr_patch_client.script`): cancels vanilla's pickup, refuses a non-empty box with a
   message, and sends the verb.
2. **Host** (`xrr_net_server.script`): requires a player-created stash that is online and empty, then
   removes its map spots (which tells the peers), releases it, and gifts the item back. An offline box
   is refused, and the peer can retry.

## Glowsticks

The Glowsticks mod does not throw an item: it releases the inventory `device_glowstick` and creates a
separate lamp object, `lights_glowstick`. On a peer the release would go through and the create would
not, so the stick vanished. `xrr_patch_glowstick.script` keeps the actor half on the peer and sends:
- **`gs:throw`**, `state` 1 for a throw and 0 for a drop. The host creates the lamp and, for a drop,
  releases the dropped item at its shared id.
- **`gs:pickup`**. The host refuses a burnt-out or untracked lamp, otherwise releases it and gifts the
  item back.

The lamp reaches peers as a creation row. The patch applies itself from its own `on_game_start`
(gated on the mod's MCM module, provided by `unlocalizer_xrr_glowstick.ltx`).

In GAMMA the live copy of the mod script is G.A.M.M.A. Starting Loadouts', not Glowsticks
Reanimated's. The two copies are nearly identical, so it is easy to read the wrong one.

## Beds

Sleeping bags (`ph_sleepbag`) and tents (`ph_tent`), from vanilla `item_tent.script`.

**The bed is a world object and rides creation rows.** Its PDA sleep spot rides the stash channel
(`sync/xrr_pda_stash.cpp`), which links the spot to the bed or parks it until the bed lands
([beds and stashes](world_sync_objects.md#classes-with-their-own-rules)).

**Deploy from a peer** (`xrr_patch_client.script`):
- **Sleeping bag.** Vanilla runs this branch inline, with no function to override, and dereferences
  the create's result. So the peer's `_G.alife_create` catches `ph_sleepbag`, sends
  `SendPeerStashDeploy` (`PEER_STASH_DEPLOY`), and returns a stub `{ id = 65535 }`. A wrap of
  `level.map_add_object_spot_ser` drops the spot vanilla then adds for that stub. It is keyed on the
  stub id, not the spot type, which vanilla's safe-house sleep zones share. Vanilla does the item
  transform itself: it consumes the bag and gives the compression bag.
- **Tent.** The `item_tent.itm_tent_func` override sends the deploy 3 m ahead and gives the
  `itm_tent_bag` locally, as vanilla does.
- **Host:** `OnPeerStashDeploy` creates the bed, adds the sleep spot and records it in `item_tent`'s
  tables.

**Pack up** (`patch_sleepbag_packup`, `xrr_patch_common.script`, both roles):
- **Peer:** `XrrAlife():StashHostId` finds the bed's host id (only once its spot has linked), sends
  `RequestEntityDespawn`, and swaps the item locally.
- **Host:** removes the map spot *first*, then releases the bed. Vanilla releases the bed without
  removing its spot through Lua, so the stash seam would never fire and peers would keep the bed.
- **Host, for a peer's request:** `OnEntityDespawnRequest` (`xrr_net_server.script`) removes the spot,
  clears `item_tent`'s tables and releases the bed.
- The peer overrides `get_nearby_tent` to look for the physical tent, because it never fills
  vanilla's `spawned_tents`.

**The sleep spot type is shared** with about 14 static safe-house and bunker sleep zones. So the stash
channel admits the sleep spot only for a bed section (`is_bed_section`, `sync/xrr_pda_stash.cpp`);
otherwise a peer would grow an anchor at every safe house.

## Mines

Proximity mines (`txr_mines`) are host-authoritative (`xrr_patch_mines.script`).

1. **Plant.** A peer's plant sends `PEER_MINE_PLANT` (`XrrWorld():SendPeerMinePlant`); the host
   creates the mine (`host_create_planted_mine`).
2. **Trigger.** `txr_mines.trigger_mine` and `mine_killer` do nothing on a peer. Vanilla's trigger loop
   runs from `npc_on_update`, which peer avatars never fire, because they have their own binder. So a
   host `actor_on_update` hook feeds each avatar (`XrrPlayers():GetPeerLocalIdAt`, 1-based) through
   vanilla `generic_on_update`.
3. **Blast.** The host explodes the mine; peers get it as `EXPLOSIVE_EXPLODE`.

## The world clock

**The host owns the clock.** The binding behind `level.change_game_time` (`level_script.cpp`) is the
chokepoint:
- **On a peer**, `xrr_time_advance_blocked` turns a local jump into a no-op and logs it.
- **On the host**, every jump calls `xrr_on_engine_time_advanced` afterwards, which sends `TIME_SYNC`
  to the peers.

`level.set_time_factor` has the same shape: blocked on a peer (`xrr_time_factor_blocked`), broadcast
from the host (`xrr_on_engine_time_factor_changed`). In vanilla only the emission and psi-storm
managers call it. Engine slow-motion (the `time_factor` and `freeze_time` console commands, which some
GAMMA mods drive) is refused while a session is active, on the host too
(`xrr_device_time_factor_blocked`, `console_commands.cpp`).

**A peer's own time cost goes through the host.** A patch arms the next jump with
`XrrWorld():ArmTimeForward(reason)`; the armed jump is sent as `TIME_ADVANCE_REQUEST` instead of being
blocked. Two patches arm: `xrr_patch_fasttravel` (fast travel) and `xrr_patch_wait` (Wait.script's
book skips). On the host:
1. `handle_time_advance_request` (`net/xrr_rpc_world.cpp`) passes the request to
   `xrr_time_advance_host_apply` (`net/xrr_time_authority.cpp`). It accepts known reasons only, caps
   the length, drops an identical request (same reason and length) from the same peer within 4 s, and
   applies the jump.
2. The handler then calls Lua `OnTimeAdvanced` (`xrr_patch_weather.script`), which fires the script
   callback `xrr_on_time_advanced`.
3. The clock change reaches everyone as `TIME_SYNC`.

**Group actions** (`xrr_group_action.script`) refuse an action until the party is gathered:
- **Book skips** (Wait.script) need every player within `xrr_gather_radius` metres (console
  variable, 5–250, default 10; the host's value wins when connected).
- **Fast travel** needs the same, but only while `xrr_party_fast_travel` is on. It is hooked at
  `pda.property_box_clicked` and, with Fair Fast Travel installed, at its `advance_trip_time` (which
  covers guide travel too), with an `on_try_fast_travel` veto.
- **Sleep** uses a fixed 4 m radius (`SLEEP_RADIUS`, `xrr_patch_weather.script`).

**Why block at the source.** `TIME_SYNC` moves a peer's clock forward only and has no periodic
heartbeat ([networking.md](../engine/networking.md#the-world-clock)). A peer that ran ahead of the
host could never be corrected, so every forward jump is stopped where it starts.

## The RF receiver

Vanilla's `detector_radio` (`item_radio.script`) is a client-side sensor. Each machine would roll its
own stash frequencies (`RF_stashes`), and quest targets (`RF_targets`) would never reach the peer.
`xrr_patch_radio.script` makes the host own both tables and keeps the vanilla scanner:
1. **Host:** wraps `item_radio.add_target` and `add_stash` and sends each change as an `RF_BIND`
   delta. It sends the whole table, as a replace, at each join. C++ carries the blob unread
   (`xrr_pda_send_rf_bind`, `net/xrr_rpc_pda.cpp`); its format is Lua's.
2. **Peer:** writes the vanilla globals directly. A target whose object the peer does not hold yet is
   parked and re-checked every 2 s.
3. **Removals.** A carried item is reparented, not unregistered, so vanilla would beep at it forever.
   The host clears a target when a player takes it (`host_clear_pocketed_target`, on both
   `actor_on_item_take` and `xrr_on_peer_item_take`), and drops targets whose object is gone. It does
   not clear on any reparent: a fate-task target may sit in a corpse.

The host half runs only when `XrrIsHosted()`. The peer half (applying `RF_BIND`, the 2 s
reconcile) runs on peers.

## Known gaps

- **A peer-planted mine credits the host.** `txr_mines`' `npc_on_before_hit` re-issues a mine's hit
  with `db.actor` as the draftsman, which on the host is the host player; its witness check also
  uses the host actor.
- **A burnt-out glowstick keeps glowing on peers** until the host despawns the lamp. The host's
  `turn_off` is a client-side lamp call with no message, and mirroring the burn-down would be a second
  simulation.
- **A peer's lamp fuel drifts** from the host's between binder re-inits, for every host-side fuel
  change.
- **`hf:place` across levels.** If the host is on another level, it never onlines the new fixture, so
  no row is sent; the peer times out and keeps its item while the fixture exists on the host. This is
  the chosen dupe-favouring outcome.
- **A modded bed section** (`placeable_section`) needs adding to `is_bed_section`.
- **Guide travel without Fair Fast Travel** is not covered by the time hooks.
- **A parked RF target can briefly match the wrong object** if its id is reused before the target's
  object exists on the peer. Reconcile corrects it.
