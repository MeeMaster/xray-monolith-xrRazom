# World sync: objects

How everything that is not a creature reaches a peer: statics, items, boxes and traders, world
objects, anomalies, helis, stashes and beds. Read [world_sync_overview.md](world_sync_overview.md)
first. It has the model, the rules shared with creatures, and the join sequence. Paths are relative to
`src/xrGame/xrRazom/` unless stated otherwise.

**In short:** at every world build the peer gets the host's whole non-creature registry, as save
rows (**the cut**). After that, each object the host creates arrives as a **creation row**, and each
release as a **release message**. In between, the peer's own a-life brings these objects online and
offline by its own distance, exactly as a single-player game does with its own save. **Item facts**
(move, remove, state) keep held items current, and **`CONTAINER_OPEN` / `CONTAINER_READY`** tells
the host to prepare a box, a corpse or a trader before the peer looks inside.

## The cut

### What goes in

`build_cut` (`sync/xrr_world_rows.cpp`) walks `alife->objects()` the way `CALifeObjectRegistry::save`
does: parentless roots, then each root's children recursively, skipping a child that
`!can_save()`. Three rules differ from a save:

- **Roots that are filtered out** (`filter_root`): the actor (id 0), every creature (avatars too),
  every squad, and break debris. Creatures and squads are covered in the creatures guide. Debris has
  its own channel (see "Outside the rows").
- **Unsaved zones are kept.** Mods spawn anomaly zones with `flCanSave` off, and a peer still needs
  them. Their flag rides in the row, so the peer's save matches the host's.
- **Redundant roots are skipped,** as the save walk does.

`xrr_world_rows_skips_root` exposes the filter, and `xrr_rows_carry_root` exposes the whole rule
(parentless, not filtered, not redundant, saveable or a zone). The creation drain applies the same
tests (the filter, then its own `redundant()` and `can_save()` checks), and the item and world-object
channels announce only the complement of `xrr_rows_carry_root`. So the peer holds the same set however
an object reached it.

### The refresh

An online object's CSE does not hold its live state. Connect spawn clears its `client_data`,
`RestoreNetState` clears a physics shell's saved bones, and single-player `net_Export` never updates
an item's pose. A save fixes this with `ClientSave`. The cut does the same per object, in
`refresh_for_row`:

1. Gate: the CSE is online, `net_Find(id)` is live and not being destroyed, and
   `net_SaveRelevant()`.
2. Snapshot every field that `se->load` overwrites (`LoadTouched`): `client_data` and the pose, plus
   `_flags`, saved bones and `source_id` on a `CSE_PHSkeleton`, plus doors, wheels and health on a car.
3. `go->net_Save(pkt)`, then `se->load(pkt)`. If `r_tell != w_tell`, restore and write the old row.
4. A parentless item also takes its pose from the live object.
5. `Spawn_Write`, then restore the snapshot. **The host's own entity is never changed by a cut.**

Saveability is decided after the refresh, as the save walk decides it after `ClientSave`. An object
whose refreshed flags fail `can_save()` is skipped with its subtree. That is an object just destroyed
or exploded, which has turned `flNotSave` on.

A Lua error in a binder `save` during the refresh is fatal in Release, the same exposure as any save.
There is deliberately no guard.

A DETACH cut needs no refresh: every row is offline, since the registry is the save just loaded.

### The stream

One byte stream per cut, compressed whole:

```
u32 n_rows, n_rows × (u16 len + Spawn_Write(TRUE), u16 len + UPDATE_Write)   — parent first
u32 n_se,   n_se   × (u16 id, se blob field)                                 — the se_object sidecar
```

The sidecar is `m_data.se_object[id]` for every written row that has one, plus an item's declared
m_data riders (`xrr_capture_item_se_blob`).

**Transport** (`xrr_world_rows_send`), on `WORLD_ROWS`, by leading `u16` sentinel:
- `BEGIN` (`0xFFFF`): the codec byte, and whether `rtc9`'s dictionary file is present.
- `CHUNK` (`0xFFFC`): `u16` index + 64 KB of packed bytes.
- `END` (`0xFFFB`): chunk count, packed length and crc, raw length and crc.

The codec is `rtc` (LZO1X-1, the save's codec) by default. It compresses a 6 MB cut in about 15 ms of
host frame, against about 500 ms for `rtc9`, for roughly 17 % more bytes. xrCore's PPMd cannot be
used: it is the 32-bit variant and corrupts its own heap on x64. A typical aged GAMMA cut is 25–30k
rows, about 6 MB raw and 1.3–1.5 MB packed. It reaches a peer in about a second at the 4 MiB/s send
rate.

**The cut is checked before anything is sent.** If pending + packed + 256 KB would overflow the
16 MiB send buffer, the cut is not sent: GNS drops an overflowing send silently. Any failed send
closes the connection with a reason, because the peer cannot build a world from a partial cut.

**Two cuts in one frame** (a DETACH flush, or a same-level ChangeLevel with several peers) reuse the
first one inside an `XrrWorldRowsBatch`. Outside a batch, every cut is rebuilt.

**Pending creations are drained first** (`xrr_creation_rows_host_tick` at the top of the send), so
peers that already hold a world get them as rows, and the joiner gets them in its cut.

## The peer build

### The await step

Before `net_start1`, on the loading screen, `XrrRpcDispatcher::take_boot_cut` removes every
`WORLD_ROWS` message ahead of the first `WORLD_CREATE`, `LOAD_LEVEL` or `SESSION_RESET` from the
inbound queue and feeds it to the assembler (`xrr::worldrows::peer_handle`). That is pure C++: no
Lua runs. The assembler checks the packed crc before decompressing (the LZO decoders are the
unchecked variants), then the raw crc, then walks the whole stream framing.

A building boot whose `WORLD_CREATE` arrives without a verified cut **aborts to the menu** with a
reason. The peer has no all.spawn build to fall back on. A `WORLD_ROWS` that arrives behind a held
`LOAD_LEVEL` is deferred with it, so a newer boot never resets the current boot's assembler.

### Inside `new_game`

Vanilla `CALifeUpdateManager::new_game` runs unchanged. Bridge calls around vanilla's
`spawn_new_spawns` in `CALifeSurgeManager::spawn_new_objects` (`alife_surge_manager.cpp`) change what
it builds; `xrr_peer_build_end` closes the window after step 3:

1. **`xrr_peer_build_begin`** keeps only the creature spawn points, which on a fresh world means the
   actor. It prepares the lease (`peer_prepare_world_ids`). It moves the a-life clock to the host's,
   because rows carry host-timeline `CTime` fields.
2. **`spawn_new_spawns`** (vanilla) creates the peer's actor at id 0 through vanilla `create()`. The level
   registry exists from then on, and every later `on_register` needs it.
3. **`xrr_peer_build_rows`** registers the rows, using the middle of `CALifeStorageManager::load`:
   - **Pass 1, stream order:** `CALifeObjectRegistry::get_object`. Then drop the row, with its
     subtree, if its section is unknown, its parent was dropped, its id is taken, or its story id is
     already held. A duplicate story id asserts in the story registry. Otherwise `PerformIDgen(id)`
     and `objects().add`.
   - **Pass 2, by id:** `register_object(obj, false)` for every kept row.
   - **The sidecar:** `se_object` keys are written now, before `new_game`'s `on_register` loop reads
     them. An item's m_data rider is deferred to the world (`xrr::worldseed::defer_blob`), so that mod
     `apply` hooks do not run inside the a-life constructor.

`objects().load` itself cannot be used: it clears the registry and would drop the actor. The buffer
`load` cannot be used either: it needs an actor in the stream, a spawn file on disk, and a registry
chunk.

New_game's own `on_register` loop then runs, actor first, as on a save load. The engine itself drops
`client_data` for objects off the actor's level, by vanilla's `keep_saved_data_anyway()` rule, so the
host does not filter it.

The build keeps two peer-side sets:
- **`s_row_owned`**: parentless non-items the build (or a later creation row) registered. They count
  as host-owned (`xrr_world_rows_peer_owns`), so a peer script cannot release a host static. The set
  is section-fingerprinted, because ids recycle.
- **`s_row_data_kept`**: ground items on the actor's level that came with `client_data`. A failed
  switch-online clears `client_data` (`on_failed_switch_online`), and the peer's first switch pass runs
  right after the build. Without this set, an eatable far from the peer would come up with full uses.
  The set lasts until the next boot, or until a move of that item.

## Runtime creations: creation rows

### Host

- **Record point.** `CALifeSimulatorBase::register_object(…, add_object = true)` calls
  `xrr_on_alife_object_added`. Every new a-life entity passes this exactly once: `spawn_item`, all three
  `create` overloads, `Process_spawn`, spawn-id creates. A load registers with `add_object = false`,
  so it never trips it. The hook records only `{id, section}`, because every mint site finishes the
  entity after this point.
- **Drain** (`xrr_creation_rows_host_tick`). It runs first in the host's per-frame polls, and at every
  cut. For each recorded id, it climbs to the top of what was created in the same pass, so a box and
  its contents go as one entry. Then it skips:

  | Skip | Why |
  |---|---|
  | creatures, squads | the creature online edge carries them |
  | items whose root is the actor or an avatar | player inventories ride `ITEM_SPAWN` |
  | items whose root is an offline creature | that creature's next online edge carries them |
  | roots the cut filters, redundant roots | another channel, or nothing, carries them |
  | an unsaved top or root | the cut never gave a peer that root, so its contents have nowhere to land |
  | withheld sections, suppressed echoes | the suppression ledger keeps the host's echo of a peer's own drop away from that peer |

- **Write** (`xrr_write_creation_rows`): the top and its subtree by the cut's rule, each live one
  refreshed first. A condition, an ammo count or a freeze set after the mint therefore rides the row.
- **Send:** at most 128 roots per tick, in batches of up to 128 KB. An entry over 480 KB is logged and
  not sent: one over GNS's 512 KB message limit would close the connection. Nothing is sent when no peer
  is world-subscribed. A peer between connect and its cut gets these objects in its cut.

The creature online edge also drops its own subtree from the queue
(`xrr_creation_rows_forget_subtree`), so a creature created and onlined in one Lua call is not sent
twice.

### Wire

`WORLD_FIXTURE`, sub-action `XRR_FIXTURE_DELTA`: `u16 n_entries`, then each entry is `u16 n_rows`,
the rows (`u16 id`, the two packets, the se blob field), and one `u8` of client-only flags per row:
- `XRR_ROW_FIXED`: a ground item with every physics element `Fix()`-ed (a mod pin);
- `XRR_ROW_ATTACHED`: a stalker's bone-attached prop (a head torch).

### Peer

`xrr::creationrows` (`sync/xrr_creation_rows.cpp`). Entries are parked in arrival order and applied
from `peer_tick`, only while the world is ready (an a-life, a level, no precache frame).

| The row's situation | What the peer does |
|---|---|
| A non-item while the world has not settled (120 frames after a load) | Waits, with no clock running. A light whose client object is born before the settle stays dark all session |
| Same id and same section already held | **Never overwritten**: the copy may be the peer's own newer prediction. A fixture's se blob still lands. Missing children are registered under an offline held root. A parent mismatch is logged |
| Parent not held | Waits while the parent's own entry is still parked, otherwise dropped. Nothing is lost: in the creature model, an absent parent is a creature the peer does not hold |
| Parent online on the peer | Vanilla's spawn into an online parent: every row is claimed first (`spawns_online`), then each is spawned with one `Process_spawn` packet. Never registered first and onlined later: if the parent went offline in between, the engine asserts on the unknown child |
| Otherwise | Claim the id (`xrr_host_row_claim_id`), register the record, store the se blob, queue the flags, register the children. A parentless non-item joins `s_row_owned` |

A claim that must wait (the id is still being freed) keeps the entry parked. **An entry still waiting
after 10 s is dropped and logged**: its id stays held by whatever occupies it. Records keep the host's
`flCanSave`, so the peer saves them.

`ITEM_MOVE` for any id inside a parked entry waits for the entry (`peer_parked`), bounded by the same
park time. `STATIC_RELEASED` drops a parked entry for its root (`peer_forget`).

## Releases

Each release has one voice. The peer handles each by id **and section**, so a stale message can
never release a successor that the host minted at a recycled id.

| What the host releases | Message | Sent from |
|---|---|---|
| A parentless non-creature released offline; anything with a spawn id; a script-created world fixture (runtime helis included) | `STATIC_RELEASED` | `xrr_on_alife_entity_release` (`sync/xrr_alife_send.cpp`) |
| An item destroyed online, on the ground or in a holder that takes item facts | `ITEM_REMOVE` with its cause | `xrr_on_world_item_destroy` |
| An item released inside an offline box, trader or creature | `ITEM_REMOVE` `DESTROY` | `xrr_on_host_alife_item_release` |
| A world object destroyed online | `WORLD_OBJECT_REMOVE` | `xrr_on_world_object_destroy` |
| A child of any of these | none | its root's release takes it on the peer |
| A creature | `ENTITY_RELEASED` | see the creatures guide |

Squads send nothing, because the peer holds none. The release logs are budgeted at 16 lines a second
per side: a trader restock destroys thousands of items in two short windows.

On the peer, `STATIC_RELEASED` also forgets everything queued against the id: a parked creation row,
a pending fixture mutation, zone state, the heli interpolation state, a parked stash spot.

## The claim

`xrr_claim_host_id(id, section, site, spawns_online)` (`sync/xrr_mirror_map.cpp`), in this order:

1. `0xFFFF`: **Refused**. No server: **Wait**.
2. If the id is taken: a local occupant with a server entity is released through
   `xrr_release_squatter`, which **refuses** for this peer's own actor or items, a mirror or corpse,
   or an avatar. A lease-pool id is withdrawn from the pool.
3. `xrr_adopt_host_id(id)`. It also destroys an orphan client object at the id. If the id is still not
   free (mid-destroy): **Wait**.
4. Only then, when `spawns_online`: if an old client object still holds the id
   (`!xrr_client_slots_clear`): **Wait**. Tested before the adopt, an orphan would keep this true for
   good.
5. **Claimed.**

A release on the peer is synchronous on the server side: `CLevel::Send` runs the local server inline
(`/single` sets direct connect), so the server id is free in the same frame. Only the old *client*
object lingers, until a later destroy pass, and step 4 waits for it.

The claim has no "present" outcome. Every caller first runs its own same-section link (the ground
`link_existing_copy`, the parented `fact_entity` + move, the gift's early-out, the stash link). So the
claim only ever meets an absent id, or an occupant of another section.

| Caller | `spawns_online` | On Wait |
|---|---|---|
| Creation rows (`xrr_host_row_claim_id`) | only into an online parent | the entry stays parked |
| Parented `ITEM_SPAWN` (`spawn_copy`) | when the holder is live | parks in the parented queue |
| Ground `ITEM_SPAWN` | yes | refused, logged |
| `WORLD_OBJECT_SPAWN` (before a split) | yes | refused, logged |
| A peer grenade | yes | no visual (the damage is the host's) |
| A gift with a host id | yes | parks under the peer's own actor; the gift notice still shows |
| A creature row | no (the online drain waits separately) | falls back to the hand-built record (see the creatures guide) |
| A mirror record (avatars, crows, phantoms, that fallback) | no | retried for 5 s, then dropped |

`xrr_host_row_claim_id` adds one rule for rows: a story id the peer already holds is cleared from the
row, and the row registers without it.

**Out of scope, by design:**
- **Gear restore** (`player/xrr_pending_restore.cpp`) mints the peer's *own* gear from its PeerDb
  record. It is the one caller that may still log `minting identity-less`.
- **Task shadows** (`xrr_create_shadow_npc`): local marker anchors, never a copy of a host object.

## Outside the rows

**`ITEM_SPAWN`** keeps what the register seam or the rows never see:
- items in the host actor's or an avatar's inventory, with the actor-relative parent encoding, plus the
  join's player items;
- registered but unsaved items (a scripted `alife():create` of a bolt), and unsaved or redundant ground
  items at their online edge (`xrr_on_world_item_online`);
- items the a-life registry never holds: the NPC bolt (`InventoryOwner.cpp` relies on it), and an item
  spawned into an online monster.

**`WORLD_OBJECT_SPAWN` / `_REMOVE`** (`sync/xrr_world_objects.cpp`): break debris, unsaved physics
props, and lamps whose `flCanSave` is clear. These are announced at the host's online edge and taken
back at its offline edge. A split piece names its source and split bone. Debris stays off rows because
the host decides per piece whether it is saved, and does so only later. A peer's copy carries
`CSE_PHSkeleton::flNotSave`, which every physics class reads (lamps read `flCanSave`). So the copy never
enters the peer's level-change save, and never squats an id the host recycles. The host's timed destroy
reaches the peer as `WORLD_OBJECT_REMOVE`.

## Item facts

Once an item exists on both sides, facts keep it current (`sync/xrr_item_facts_host.cpp` /
`_peer.cpp`):

- **`ITEM_MOVE`**: a parent change. The ground arm carries a placement.
- **`ITEM_REMOVE`**: a removal, with its cause.
- **`ITEM_STATE`**: a field mask plus values (condition, ammo, uses, addons, se data, attach,
  fixed…).

**Reach.** Moves and removes go World. A state goes World unless the item's root is one the rows
skip, in which case it goes Ready (`item_state_reach`). A world-only peer has nothing to apply it to,
and the join bulk that later brings the item already carries its live value. Parking such a state
would put an older value back.

**Who voices a discrete state change: `host_voices_item`** (`net/xrr_item_intent_send.cpp`). It covers
items the host owns, items in a box or corpse, items held by a companion, and items in the ruck of a
live NPC (`xrr_npc_ruck_item`). Every discrete host seam asks it: condition when `discrete` (per-shot
wear is not sent), addon change, upgrade, remaining uses and the parts re-sync. An NPC's slotted weapon
is left to the mirror-weapon stream.

**Ammo** has its own hook, `xrr_on_item_ammo_set`. It is called from the script entries
(`CScriptGameObject::SetAmmoElapsed`, the `cast_Weapon():SetAmmoElapsed` export and `AmmoSetCount`),
never from `CWeapon::SetAmmoElapsed` itself, which reloads call constantly. It covers ground, box,
corpse and NPC-ruck items. The host actor's own weapons ride the player channel.

**Correcting a peer.** When a peer acts on an item the host does not hold where the peer thinks it does,
`xrr_restate_item_to_sender` sends that peer the truth. If the host has no entity at the id, or one of
another section, it sends `ITEM_REMOVE RETIRE`. If the host has the same section under another parent,
it sends an `ITEM_MOVE` to where the host has it. A contended take stays silent: the winner's broadcast
move already converges the loser.

**Client-only flags.** `fixed` and `attached` cannot live in a CSE. They go to one per-id queue on the
peer (`xrr_queue_client_flags`), which applies them once the copy is online. The queue is
section-fingerprinted, and its deadline counts online frames only.

## Boxes, corpses and traders

The peer already holds every item through rows and facts. What it asks the host for is *preparation*:
loot generated on first open, a trader's restock, treasure, money.

1. **Peer → host: `CONTAINER_OPEN`**, with a kind (box, corpse, trader).
2. **Host:** runs the vanilla prep: the restock check, box listeners (with the peer's avatar as the
   actor), treasure pre-spawn, corpse loot and money-to-item. Its products are creations, moves and
   releases, which go out as rows and facts **ahead of** the reply, on the same ordered stream. The box
   and corpse reply waits for that box's pending creations (at most 1 s). The trader reply waits for its
   inventory to converge (at most 3 s). Parts minted on look (`xrr_mint_parts_on_look`) run in the reply
   sender and voice themselves as `SE_DATA`.
3. **Host → peer: `CONTAINER_READY`**: `u8 kind`, `u8 flags` (`TREASURE`, `NONEMPTY`), `u32 id`, then
   money for a corpse or trader, then the trade profile cfg for a trader. **Never items.**
4. **Peer:** applies money and the profile, latches a 5 s "synced" TTL (it debounces the double open),
   fires the treasure callback when `TREASURE && NONEMPTY`, and for a pending trade opens the window
   the next frame.

The loot panel never waits for the reply. A trade does: its first open sends `CONTAINER_OPEN` and
opens the window only when `CONTAINER_READY` arrives (`xrr_trade_open_after_lock`,
`sync/xrr_trade_sync.cpp`). Inside the 5 s TTL the window opens at once. Items whose client object
lands after a panel opens are added by an **arrival refresh**: the peer's
`xrr_on_object_net_spawn` refreshes the panel when an inventory item spawns inside the container or
trader that this peer opened last (`xrr_note_open_partner`).

`NONEMPTY` is decided by the host. A peer-side count would include the peer's own predicted put, and
taking it back out would clean the map spot of a treasure that never existed.

## Classes with their own rules

- **Helis** ride rows. A heli is born with `flSwitchOffline` off. Its a-life onlines it at any range
  while its level is current, and never offlines it by distance. So a heli row on the peer comes
  online and goes offline exactly when the host's does. On the peer every heli is a passive mirror
  (`xrr_is_mirror_heli` is `xrr_is_peer_session()`), driven by `HELI_STATE`. That message carries the
  dead flag as state, so a joiner learns about a shot-down hull. `HELI_LIFECYCLE` carries the explosion
  edge. Its release is the ordinary `STATIC_RELEASED`. On the peer, `patch_peer_heli_binder`
  (`xrr_patch_common.script`) mutes `xr_logic`, the smart-terrain setup and `heli_alife`: rows carry
  the heli's custom data, and its story logic must run only on the host.
- **Beds and stashes.** Tents and sleeping bags ride rows like any object. A PDA stash spot reaches
  the peer before the deployed object's row, because the host sends the spot inside the deploy's Lua
  call, while the row waits for the next drain. So the peer's anchor is **link or wait**
  (`sync/xrr_pda_stash.cpp`). It links to the same id and section, of any class, or parks the spot in
  `s_parked_adds` until the object lands, the spot is removed, the id is released, or the session
  ends. **The peer never spawns or claims a stash object.** The host's join bulk prunes spots whose
  object is gone or changed section.
- **Doors, restrictors and other logic objects** come up in the host's section from the row's
  `client_data`. Live changes ride `LOGIC_SECTION` (World). Restrictor logic runs only on the host,
  which replicates the section (`xrr_patch_restrictor_logic.script`).
- **Anomaly zones.** The zone layers come from `ANOMALY_ZONES_SYNC`, World-reach. The host sends it
  3 s after an emission ends and 2 s after every arrival, because an arrival re-rolls the layers. Live
  zone phases keep their join bulk (`ZONE_STATE`).
- **Lamps and cars** keep their `JOIN_DESTROYED_OBJECTS` entry: a broken lamp re-lights from its saved
  health, and a car keeps `b_exploded`. Cars also keep their join state (engine and lights have no CSE
  field). `VEHICLE_DAMAGE` edges are World.

## What the peer saves

The peer's saves hold the host's non-creature registry, with the host's flags. That is what lets a
cross-level transition skip the cut.

- Items in boxes, on the ground and in other non-player holders are saved. The peer's own moves
  keep `flCanSave` on (`sync/xrr_possession.cpp`). A copy is not saved only if it failed to adopt the
  host's id.
- Never saved: mirror and corpse records (and so their inventories), avatars and their gear,
  `WORLD_OBJECT_SPAWN` copies (`flNotSave`), and grenade copies.

## Log lines that prove it

Host:
- `[rows] cut for peer N: R rows + S se blobs, raw … -> rtc … B; serialize … ms, compress … ms`, then
  one line per level, `filtered roots: …`, and `refresh: N live objects in X ms, 0 load/save
  mismatches; largest row B (section)`.
- `[creation] sent N roots (R rows, B B); skipped: …`, once a second during activity.
- `[idspace] STATIC_RELEASED: id=… section=…`.

Peer:
- `[rows] rx BEGIN: codec=rtc`, then `rx complete: … crc ok`.
- `[rows] peer build: N of N rows registered (0 unknown section, 0 orphaned, 0 ids taken, 0 story
  duplicates) …`.
- `[creation] created: id=… parent=…`, `created online: … into …`, `already held — kept`.
- `[idspace] STATIC_RELEASED: n/m applied`.

Warning signs: `rx FAILED`, `WORLD_CREATE without a complete cut`, `still waiting after 10000 ms —
dropped`, `not taken — …`, a non-zero `ids taken` or `story duplicates` in the build line,
`ItemState … refused` outside the first seconds after a load.

## Known gaps

Each needs rare conditions. None has been seen to cause a visible problem in a test session.

- **Item state before its row lands.** A state sent while the item's creation row is still parked on
  the peer (inside the precache hold) is refused and lost. That is a handful per load: `SE_DATA` on
  loot, or an NPC's `ATTACHED` prop. The fix, a per-entry park replayed when the row lands, is designed
  but deferred.
- **State for an item whose client object is still spawning** writes only the CSE side. Client-only
  fields (remaining uses, GL rounds) are lost. The `applied, no client object` diagnostic counts only
  fields that can be lost.
- **When the drain skips a queued row,** the state the host held back for it is never sent.
- **The pending item props timer** (`xrr_defer_item_props`) has not fired since creation rows landed.
  Its replacement lifetime rules are written down in the plan in case it does.
- **An se blob over 64 KB** breaks the whole cut: its length field is a `u16`.
- **A pin set by `fix()` on the host is not in the cut,** and the peer's client-flags queue is cleared on
  a cross-level `LOAD_LEVEL`.
- **The drain at the cut sends at most 128 roots,** like any tick. The rest go out after the cut,
  in later ticks.
- **A pickup's `ITEM_MOVE` does not wait for a pending creation row.**
- **A peer drop at a host-held id of another section** destroys the dropper's item.
- **A peer squatter eviction erases a parked stash spot,** because the forget runs before the host
  gate.
- **A door's `LOGIC_SECTION` parked while the door is offline on the peer** is lost at a cross-level
  transition.
- **A quest spot on an item an NPC carries** loses its marker on the peer when that item is released
  there. It comes back at the next join.
- **A phantom item on the peer** (one the host does not hold) is no longer swept when the box opens. It
  is corrected only when the peer acts on it.
- **A host se var write on an item held offline** never leaves the host.
- **A joiner sees no debris** from a break that happened before the join, and no hull and no wreck of a
  heli that exploded before it.
- **A heli's pending explosion or death edge can be lost** on the peer (cosmetic). An online peer heli
  has never been tested under a host teleport.
- **`CONTAINER_READY` is still listed in `is_world_family`,** although it goes only to the requester.
  This is a harmless leftover.
- **A ground `ITEM_SPAWN` whose claim must wait** is dropped rather than parked.
- **A host-actor item put into a box between the cut and `CLIENT_READY`** may be missing on the joiner.
- **Peer trades never change the host trader's money.** The reply's money value hides this.
