# ALife, objects, ids and items

Engine behaviour to know before you touch spawning, releasing, saving, ids, items or online/offline
switching, in vanilla X-Ray and in xrRazom. Each fact names the file and function it describes, so you
can re-check it against the tree. **Vanilla** marks engine or base-script behaviour; **xrRazom**
marks what this repo adds.

[world_sync_overview.md](../guides/world_sync_overview.md) explains how the peer gets the host's
world; this doc covers the engine underneath it. Where files live:
- A bare engine file is in `src/xrGame/`. Server entities such as `xrServer_Objects*.cpp` are in
  `src/xrServerEntities/`.
- `core/`, `net/`, `sync/`, `mirror/` and `player/` are under `src/xrGame/xrRazom/`.
- `xrRazom/gamedata/scripts/` is xrRazom's Lua. A bare `*.script` is vanilla (base archive).

## Contents

- [Ids](#ids) — the server's id generator, how freed ids return, reservations across a world
  rebuild, shared host ids, and what an id of 0 means.
- [Create, spawn, register](#create-spawn-register) — who may create entities, the peer's Lua spawn
  gate, registration, and what an object reads from its CSE at spawn.
- [Ownership and events](#ownership-and-events) — parenting, `GE_*` events that apply a frame or
  more later, death, invulnerability.
- [Release and destroy](#release-and-destroy) — tearing an entity down safely, online or offline.
- [Online and offline](#online-and-offline) — who switches what, on the host and on the peer.
- [World teardown and load](#world-teardown-and-load)
- [Saving](#saving) — what the save walk writes, `flCanSave`, bolts, what xrRazom never saves.
- [Items](#items) — item condition, parts, upgrades, addons, ammo, held items, item data kept in Lua.
- [Deferred and id-keyed queues](#deferred-and-id-keyed-queues) — queues that act on an id later, and
  how to survive id reuse.

## Ids

**Vanilla: one id space, owned by the server.** Every spawn request carries `ID = 0xffff`
(`game_sv_GameState::spawn_begin`, `CLevel::g_cl_Spawn`). `xrServer::Process_spawn` then mints the id
through `PerformIDgen`: `0xffff` asks for a fresh id, and a concrete value reserves exactly that id.
Clients see the server's numbering: `xrServer::Perform_connect_spawn` replays every entity to a joiner
at its server id. A connection has its own `ClientID` (u32), unrelated to the u16 entity ids;
`xrClientData::owner` links a connection to its player's CSE.

**Vanilla: "which entity is me" is a spawn flag, not an id.** `CSE_Abstract::Spawn_Write(bLocal)`
strips `M_SPAWN_OBJECT_LOCAL | M_SPAWN_OBJECT_ASPLAYER` for every receiver except the owner, and
receivers test the pair (`CLevel::g_sv_Spawn` → `SetControlEntity`, `CActor::net_Spawn` → `g_actor`).
A listen server force-sets `M_SPAWN_OBJECT_LOCAL` on everything it spawns (`OnServer()` in
`CLevel::g_sv_Spawn` and `CActor::net_Spawn`). Every xrRazom machine runs its own server, so on every
machine only `M_SPAWN_OBJECT_ASPLAYER` decides "this is me". xrRazom's avatar spawn strips that flag
(`player/xrr_peer_avatar.cpp`).

**Vanilla: the generator covers `[0, 0xFFFE]`, and id 0 is the actor.** `id_generator_type` in
`xrServer.h` is a `CID_Generator` (`id_generator.h`) over `[0, 0xFFFE]` in 256-id blocks; `0xFFFF` is
invalid. Id 0 is an ordinary id, and a new game burns it for the actor (`PerformIDgen(0x0000)` in
`CALifeUpdateManager::new_game`). So **the local actor is id 0 on every machine**.

**Vanilla: freed ids come back slowly.** `vfFreeID` stamps the id's block with the time of the free.
`tfGetID` takes the block with the lowest stamp (`std::min_element`), and a block never freed from has
stamp 0. So new ids come from untouched blocks until those run out, and a freed id is not the next one
minted.

**Vanilla: `vfFreeID` is unchecked.** It appends the id to its block's free list without checking that
the id was taken; the `VERIFY` and the DEBUG duplicate scan compile out in release. Freeing an id twice,
or into a generator that never issued it, pushes duplicates and then writes past the block's array. The
result is heap corruption that crashes far away, typically in `~CALifeObjectRegistry` on the next load.

**A reservation belongs to one generator instance: records of ids held across a world rebuild are
forgotten or re-taken, never freed.** The reason: every world creation (new game, save load, level
change) builds a new generator. xrRazom forgets or re-takes its records in `xrr_on_alife_ids_restored`
(`mirror/xrr_mirror_registry.cpp`, called from `CALifeStorageManager::load` and
`CALifeUpdateManager::new_game`):
- `xrr_forget_gear_reservations` drops the gear marks (the generator reservations PeerDb keeps for each
  peer's gear).
- On the host, `host_reserve_lease_records_after_load` re-takes each leased id in the new generator with
  `xrr_id_is_free` + `PerformIDgen`.

On the peer, `peer_clear_lease_pool` runs at world unload and at session end; it frees undrawn ids
only into the generator the pool was granted against (`core/xrr_id_space.*`). Any new code that reserves ids with no entity behind them needs the
same seam. Keep "reserved in the generator" apart from "id ↔ thing" bookkeeping: the two have different
lifetimes.

**Vanilla: reserving a taken id is a CTD.** `PerformIDgen(id)` on an id that is not in its block's free
list hits an `R_ASSERT` in `tfGetFromBlock`. Probe first: xrRazom adds the const probe
`xrServer::xrr_id_is_free` (`CID_Generator::bIsFree`) for this. The generator gains only const probes
(`bIsFree`, `uBlockCount`, `uBlockSize`, `uBlockUsedCount`, `uUsedCount`, `uUsedBlockTop`, exposed on
`xrServer` as `xrr_id_*`);
`xrr::idspace::log_high_water` (`core/xrr_id_space.cpp`) logs the occupancy at each host session start.

**xrRazom: a spawn at a requested id.** `CALifeSimulatorBase::spawn_item(…, u16 xrr_requested_id = 0xffff)`
(`alife_simulator_base.cpp`) sets `abstract->ID = PerformIDgen(xrr_requested_id)`: `0xffff` is the vanilla
fresh mint, any other value reserves exactly that id, which the caller has probed. Every peer spawn at a
host id uses it, e.g. `xrr_spawn_item_with_snapshot` (`sync/xrr_item_snapshot.cpp`),
`MirrorRegistry::create_mirror_cse` and the peer grenade (`mirror/xrr_mirror_spawn.cpp`), the world-object
spawn (`sync/xrr_world_objects.cpp`) and the gear restore (`player/xrr_pending_restore.cpp`).

**Vanilla: online ↔ offline keeps the id.** `CALifeSwitchManager::remove_online` destroys the server
entity and immediately re-reserves the same id. Only a real release (`entity_Destroy` → `vfFreeID`)
frees an id; a corpse keeps its id until its cleanup release.

**xrRazom: the peer uses the host's ids.** The peer's world is the host's registry at the host's ids. A
peer never creates a host object under an id of its own (`xrr_claim_host_id`, `sync/xrr_mirror_map.cpp`;
see [the claim](../guides/world_sync_objects.md#the-claim)). The peer mints ids only for its own actor's
items, and takes them from a pool the host leases to it:
- `xrServer::PerformIDgen(0xffff)` first calls `xrr_lease_draw` (`core/xrr_id_space.cpp`).
- In a peer session `xrr_lease_draw` pops a leased id. Otherwise it returns `0xffff`, and
  `PerformIDgen` falls through to the vanilla mint.
- When the pool is dry, the peer logs `lease pool DRY` and mints locally.

The lease itself: [item_sync.md](../guides/item_sync.md#the-lease).

**xrRazom: the host reserves the wire sentinels.** The generator can mint up to `0xFFFE`, so
`host_reserve_wire_sentinels` reserves `XRR_PARENT_HOST_ACTOR` (`0xFFFD`) and `XRR_ITEM_DEST_SELF` /
`XRR_AIM_TARGET_SELF` (`0xFFFE`) in the host generator, at session start and after each rebuild
(`core/xrr_id_space.cpp`; the constants are in `net/xrr_net_rpc.h`).

**xrRazom: a bare 0 has three unrelated meanings; classify it by where it came from, not by its
value.**
- **A local entity id 0** is this machine's actor. Host-side code that compares a local id to 0 is
  correct.
- **An entity id 0 off the wire** is never sent for the host's actor:
  - Item parentage uses `XRR_PARENT_HOST_ACTOR` instead.
  - The host actor's avatar travels under a minted stand-in id (`host_actor_wire_id`,
    `player/xrr_peer_proxy.cpp`). A peer finds the host's avatar only through
    `xrr_proxy_host_avatar_host_id(mgr)`, which returns 0 for "not known yet".

  A peer that decodes a wire 0 as an id lands on its own actor.
- **A netid (u64) of 0** is "the host" as a player identity
  (`w_u64(mgr->is_host() ? 0 : mgr->get_my_snetid())`, `sync/xrr_chat.cpp`).

Separately, lookups such as `mgr->dummies().host_id(netid)` and `XrrAlife():StashHostId` return 0 for
"not found", so `if (host_id == 0)` after one is a lookup guard.

The Lua `XrrPlayers():IsPlayerDummy(id)` takes a local id (`obj:id()`).

## Create, spawn, register

**Vanilla MP: clients cannot create entities.** `xrServer::OnMessage` runs `Process_spawn` only for the
client in the server's own process (`CL->flags.bLocal`). So engine code that spawns opens with
`if (OnClient()) return;` (`CWeapon::SpawnAmmo` among others). Even on the server it does not construct
the object directly: it builds a CSE with `ID = 0xffff`, calls `Spawn_Write`, and sends it with
`Level().Send`.

**xrRazom: the peer runs its own server, so `OnClient()` protects nothing.** Each machine runs a
single-player game with its own local `xrServer`, so `OnServer()` is true on the peer too.
Engine-internal C++ spawns (`CWeapon::SpawnAmmo`, `F_entity_Create` + `M_SPAWN`) therefore run on the
peer and create objects the host never sees. The peer's spawn gate covers only the Lua bindings (next
paragraph). Any new engine-internal C++ on the peer that creates or changes a host-owned item needs its
own seam.

**xrRazom: on a connected peer, the Lua spawn gate refuses world creates.** `alife():create`,
`create_ammo`, `create_on_level`, `register` and `release` are bound to `xrr_gated_*` wrappers
(`alife_simulator_script.cpp`). The wrappers refuse on a connected peer
(`xrr_client_alife_create_blocked`, `mirror/xrr_mirror_registry.cpp`), with three exemptions:
- A create parented to the local actor (`id_parent == 0`). `alife_create_item(sec, db.actor)` works; a
  parentless world spawn returns nil.
- The peer-chain window around a dialog click (`XrrNet():SetPeerChainWindow`).
- The ungated `alife():xrr_create_direct`.

`create_ammo` covers more than its name says: `ItemProcessor:Create_Item` routes any `AMMO_S`-class
section given `{ammo = n}` through it, crafting parts included.

Known gap: an ammo hand-over that splits a box loses the split part on a peer.
`item_weapon.relocate_ammo_from_actor` (repo-root `gamedata/scripts/item_weapon.script`) moves whole
boxes with `transfer_item`. When a box holds more than is still owed, it shrinks that box and creates the
difference on the NPC with `alife_create_item`. On a peer that create is parented to a host NPC, so the
gate refuses it and the NPC gets fewer rounds than asked. Its one caller is `dialogs_devushka.devushka_2_done`.

For releases, `xrr_peer_release_blocked_se` decides which ones the gate refuses. Separately, on the peer
`_G.alife_release` (`xrRazom/gamedata/scripts/xrr_core.script`) refuses a host-owned release before it
touches the script registries.

**Vanilla: an "unregistered" create registers anyway unless the parent is online.**
`CALifeSimulator__spawn_item3(..., id_parent, reg = false)` honours `reg = false` only when the parent
exists and is online. With no parent (`65535`) or an offline parent, it calls `spawn_item` with
`registration = true`. The entity is then already in `objects()`, the graph and the level registry, and
its Lua `on_register` has run. A following `alife():register(se)` (`reprocess_spawn`) breaks the
registries:
1. It does `FreeID` + `F_entity_Destroy` on the registered entity, leaving freed pointers in the
   registries.
2. The next `objects().add` at that key is silently skipped in release.
3. The game later crashes in `CALifeSwitchManager::switch_object`.

To spawn into the world from Lua, call `alife_create(sec, pos, lvid, gvid)` and then write to the
(offline) entity. Keep create-unregistered-then-register for online parents only. In a session,
xrRazom's `xrr_gated_register` refuses to re-spawn an entity that is already registered.

**Vanilla: `create()` and `spawn_item()` disagree on unsaveable objects.**
`CALifeSimulatorBase::create` (the online `M_SPAWN` path) does not register a `!can_save()` object; it
sets `m_bALifeControl = false` instead. `spawn_item(..., registration = true)` registers
unconditionally. In practice the object this hits is the bolt (`CSE_ALifeItemBolt::can_save` is always
false). `CALifeSwitchManager::remove_online` (`alife_switch_manager.cpp`,
`remove_non_alife_controlled_predicate`) drops from any going-offline holder's child list every child
whose server entity is missing or has `m_bALifeControl == false`. A bolt spawned into an offline
holder's CSE is registered instead, so it survives that holder's `remove_online` and outlives the
host's own non-a-life bolt as an id squatter. xrRazom: peer code that
spawns into an offline CSE skips sections for which `xrr_section_is_bolt` is true
(`sync/xrr_possession.cpp`; used in `sync/xrr_item_facts_peer.cpp`).

**Vanilla: `register_object` never onlines.** A CSE created by `spawn_item` is offline
(`CALifeSimulatorBase::register_object`, `alife_simulator_base2.cpp`). The switch manager onlines it
later, by distance. To hold an object online, pin it: `switch_online` + `can_switch_offline(false)`
(xrRazom: `mirror/xrr_mirror_spawn.cpp`).

**Vanilla: `switch_online` queues the client object.** The `CObject` arrives through the game-event
queue later in the frame, so `Level().Objects.net_Find(id)` is still null when the call returns. Code
that brings something online and then needs its object has to defer to a per-tick drain that waits for
`net_Find` (xrRazom's shape: `XrrDeferred` + `xrr_drain_deferred`, `sync/xrr_item_facts.h`).

**Vanilla: the CSE is read once, at `net_Spawn`.** Whatever the object takes from its server entity, it
takes then. Writing the CSE afterwards changes nothing in the live object, and the live object cannot be
written before it exists. So seed the CSE before the object comes online:
- `CWeapon::net_Spawn` reads `E->ammo_type`.
- `CCharacterInfo::Init(trader)` (`character_info.cpp`, called from `CInventoryOwner::net_Spawn`) takes
  community, rank and reputation from the CSE; the profile fills in only what is unset (xrRazom seeds
  `m_community_index` in `mirror/xrr_mirror_spawn.cpp`). In xrRazom a player's faction is stored twice
  on each machine: in its netid-keyed metadata (party HUD) and in its entity's community (crosshair,
  target UI).
- `CGameObject::net_Spawn` copies the CSE flags into the private `m_server_flags` cache. Clearing
  `flCanSave` on the CSE later leaves the cache stale, and `CGrenade::Useful` reads the cache, so an
  unsaved ground grenade becomes unpickable. xrRazom repairs the cache for peer items in
  `xrr_on_object_net_spawn` (`sync/xrr_alife_send.cpp`).
- `xrr_on_object_net_spawn` itself fires in the middle of `CGameObject::net_Spawn`, before derived
  classes finish: movement params still hold constructor values and the inventory is empty.

**Vanilla: the CSE is refreshed from the client only on save.** A value that a UI reads from the server
entity (the PDA ranking reads the SE rank and reputation) is stale on a machine that has not saved since
the value changed. A peer saves only at its own level transitions, so xrRazom writes those values for a
peer in `xrr_sync_actor_se_progress` (`sync/xrr_peer_report.cpp`).

**Vanilla: `XFORM` and `o_Angle` do not hold a creature's live heading.** The `XFORM` heading is stale
until the creature's first `UpdateCL` after `net_Spawn`. `o_Angle` is a state angle that gameplay never
refreshes; the live heading is in `o_torso`. To read a `CCustomMonster`'s heading, use
`movement().m_body.current.yaw` (xrRazom: `sync/xrr_online_bulk.cpp`). To write one:
`CCustomMonster::net_Spawn` sets the body yaw to `-E->o_torso.yaw`, so a spawn seeded from a live yaw
stores it negated (`o_Angle.y = -yaw`, `o_torso.yaw = -yaw`; xrRazom: `mirror/xrr_mirror_spawn.cpp`).

**Vanilla: zero enum values are not neutral.** `eBodyStateCrouch` and `eMentalStateDanger` are 0
(`ai_monster_space.h`): a zeroed default means crouched and in danger.

**Vanilla: `on_game_start` runs inside the `CALifeSimulator` constructor**, before `load()`
(`alife_simulator.cpp` calls `start_game_callback` first). At that point `alife()` is reachable but the
registry is not loaded: `alife():max_id()` faults natively, and `pcall` cannot catch it. Never touch
world state or call a mod's lazy factory from `on_game_start`; defer that work to
`actor_on_first_update`.

**Vanilla: `randF` includes 1.0.** `CRandom::randF()` is `randI() / 32767.f` (`src/xrCore/_random.h`), so
`randF(1.f) < p` with `p = 1` fails once in 32768 draws. `CSE_ALifeObject::spawn_supplies` rolls a
`[spawn]` item exactly that way (`alife_object.cpp`), so an item the config says always spawns is
occasionally skipped.

**Vanilla: story identity lives in Lua.** Every Anomaly consumer reads the Lua `story_objects` table,
not the CSE's `m_story_id`. An entity created from a section that carries `story_id` registers as that
story object, and `story_objects.register` refuses a second claim to the same story id. xrRazom's task
shadows (peer-created, permanently offline records of a task target) are created from the target's
section, so `xrr_create_shadow_npc` (`xrRazom/gamedata/scripts/xrr_net_client.script`) calls
`story_objects.unregister(id)` right after creating one. Otherwise the real NPC's mirror never binds.

## Ownership and events

**Vanilla MP: ownership is request, validate, echo.** A client never takes an item and then reports it.
Instead:
1. The client sends `GE_OWNERSHIP_TAKE` (`game_cl_GameState::SendPickUpEvent`). It also
   `feel_touch_deny`s the item for 1 s. There is no client prediction.
2. `xrServer::Process_event_ownership` refuses an item that already has a parent
   (`0xffff != ID_Parent`), so when two players race for one item, the first wins. Otherwise it rewrites
   `ID_Parent` / `children` and broadcasts the event to everyone, the sender included.
3. Every machine applies the broadcast in `CActor::OnEvent` (`H_SetParent` + `inventory().Take`).

Slot, belt and ruck moves are requests that the server only relays.

**Vanilla MP: the client never overrules the server.** When `CActor::OnEvent(GE_OWNERSHIP_TAKE)` finds
that the actor cannot take the item, MP only logs an error; single player instead sends
`GE_OWNERSHIP_REJECT` back (`Actor_Events.cpp`). Game-mode rules run on the server too:
- Deathmatch's occupied-slot rule and its forced weapon swap are `game_sv_Deathmatch::OnTouch`.
- A buy-menu purchase is a `GAME_EVENT_PLAYER_BUY_FINISHED` request; the server fulfils it by spawning
  the goods (`game_sv_Deathmatch::OnPlayerBuyFinished`).

**Vanilla: `ID_Parent` leads `H_Parent()` by a frame.** `CLevel::Send` hands a message to the local
server inline (`Server->OnMessage` / `OnMessageSync`), so `Process_event_ownership` and
`Process_event_reject` rewrite the CSE synchronously. The client object unlinks only later, when the
broadcast event drains from the game-event queue. When one drain handles two such messages, the second
sees a stale `H_Parent()`. Base parentage decisions on `CSE_Abstract::ID_Parent`, and use the `CObject`
only for liveness.

**Vanilla: a `GE_*` setter changes nothing until the event queue drains.** For example,
`CCustomZone::SwitchZoneState` only generates `GE_ZONE_STATE_CHANGE`. `m_eZoneState` changes in
`OnStateSwitch`, when `CLevel::ProcessGameEvents` runs a frame or more later. So `obj:disable_anomaly()`
followed by `obj:is_enabled_anomaly()` reads the old value. The same holds for every `GE_*` event. A
zone's own state machine also emits this event continuously, so a scripted write competes with it.
Confirm a write on a later pass, and find out who else writes the field. (xrRazom: the host owns zone
state, so on a peer `SwitchZoneState` returns at once, via `xrr_zone_state_is_remote`.)

**Vanilla: `CInventory::Activate()` completes over several ticks.** For a few frames a slot switch reads
as "not done". A single `false` from a state check therefore does not mean the item is absent; probe the
inventory before acting on it.

**Vanilla: death is a queued event.** `CEntity::Hit` applies health and calls `KillEntity`
synchronously, but `KillEntity` only sends `GE_DIE`. `Die()` and the death callbacks run when that event
drains. To test lethality synchronously right after `Hit()`, check `!g_Alive()` (that is,
`GetfHealth() <= 0`).

"Alive" means only that health is above zero, so a late health write revives the entity. xrRazom
therefore applies a streamed health value only while the mirror is still alive
(`mirror/xrr_mirror_apply.cpp`): an unreliable bulk can never undo a reliable `NPC_DIED`.

A dead stalker keeps its weapon while `CStalkerActionDead::fire()` holds (up to about 500 ms after
death); only then does `CStalkerActionDead` call `SetDropManual(TRUE)` (`stalker_death_actions.cpp`).
An inventory read in that window still sees the weapon; once `SetDropManual` has run, it does not. Do
not treat the weapon as an orphan and destroy it then: it is about to drop into the physics world, and
destroying it under the physics step has crashed in the collision sound callback (`play_object`,
`physics_game.cpp`).

**Vanilla: an entity can kill itself without a hit.** `CEntityAlive::shedule_Update` runs condition
decay and its own `KillEntity`, independent of `Hit()`. xrRazom: a remote-authored entity returns before
that (`xrr_is_remote_authored`), because its owner streams its health.

**Vanilla: `[logic] invulnerable` is one global flag per creature.** Vanilla evaluates it against the
local actor and rewrites it every logic tick (`stalker_generic.update_invulnerability`), so it cannot
express "invulnerable to one player". xrRazom:
- In a peer world `CCustomMonster::invulnerable(bool)` ignores writes; only `set_invulnerable_direct`
  sets the flag (`CustomMonster_inline.h`).
- Explosions whose initiator is remote-authored send no hits (`CExplosive`, `xrr_remote_initiator`),
  though their visuals still play.

## Release and destroy

**Vanilla: `CALifeSimulatorBase::release` frees only the server side.** It unregisters the entity and
calls `xrServer::entity_Destroy`, which returns the id to the generator. It does not destroy the live
`CObject`. Called on an online entity, it leaves a live object with no CSE, and the next spawn can reuse
that object's id. The results are `net_Find` collisions, object-list and physics corruption, and a crash
far from the cause.

**To tear an entity down, branch on `m_bOnline`.**
- Online: send `GE_DESTROY` through `Level().Send`. The engine rejects the inventory children, destroys
  them child first, then frees the CSE and the id.
- Offline: call `release(se, true)`, which releases the children recursively.

xrRazom encodes this rule once, in `xrr_release_entity(id)` (`sync/xrr_entity_release.*`). It also sends
`GE_DESTROY` for a live non-a-life entity (the NPC bolt from `spawn_supplies` has a server entity but no
registry entry). For an orphan (a client object with no server entity) it falls back to
`xrr_destroy_client_object`. Route every teardown through it; never call `alife():release` on something
that may be online.

**Online release is asynchronous.** The server frees the CSE at once, inside `Process_event_destroy`.
`CGameObject::OnEvent(GE_DESTROY)` only `setDestroy(TRUE)`s the object later, when the broadcast
drains, and does nothing while the object still has a parent. During that window the object:
- is still in its owner's `inventory().m_all`,
- keeps running `UpdateCL`,
- has no CSE,
- and reports `getDestroy()` false.

Consequences:
- A "find by section and destroy" loop in that window re-selects the same object and tears it down
  twice. The game crashes when the stale events process; the log shows
  `force_destroy_object: orphan path` just before. Skip released objects with `xrr_live_object`:
  `net_Find`, minus objects with `getDestroy()`, minus those `xrr_server_entity_lost` reports (a
  released or re-occupied id). `xrr_destroy_client_object` returns early on `getDestroy()`.
- Never destroy an object's physics shell at release time; it still updates for a frame.
- Hand-rolled inventory removal must clear `m_slots` the way `CInventory::DropItem` does for
  `eItemPlaceSlot`. `SetActiveSlot(NO_ACTIVE_SLOT)` changes only the active slot, and leaves the freed
  item in its slot for `ffGetTheBestWeapon` to read. Use `DropItem` (as the orphan path in
  `xrr_destroy_client_object` does).

**Vanilla: AI caches pointers to items it evaluates.** `CAI_Stalker::m_best_item_to_kill` and the
best-weapon evaluators hold the item. Ripping an equipped item out from under a live NPC, without the
engine's drop/relcase path, leaves them dangling. xrRazom: peers never mint a weapon for an NPC mirror.
An NPC's weapon is the host's item and arrives at the host's id; `MirrorRegistry::spawn_weapon_entity`
(`mirror/xrr_mirror_weapon.cpp`) refuses to mint one and logs. Only the avatar's local bolt is minted.

**Vanilla: a corpse holds its weapon's geoms.** The death ragdoll's `CreateShell` grafts the active
weapon's collision boxes into the corpse shell (`CCharacterPhysicsSupport::AddActiveWeaponCollision`),
each with `ph_ref_object` = the weapon. Vanilla removes them only when the weapon's own shell activates
while the weapon is still parented. Destroying that weapon without activating its shell leaves dangling
geoms. xrRazom strips them in `CEntityAlive::net_Relcase`: the destroy queue relcases every dying object
against the live ones before any `net_Destroy`.

**A release hook that needs the item's holder must run before `GE_OWNERSHIP_REJECT`.** `GE_DESTROY`
processing sends `GE_OWNERSHIP_REJECT` before `CALifeSimulatorBase::release` runs, so the catch-all
`xrr_on_alife_actor_item_release` in `release` already reads `ID_Parent == 0xFFFF`. Earlier places
where the holder is still known:
- the Lua binding `CALifeSimulator__release` (`alife_simulator_script.cpp`);
- on a peer, inside `xrr_release_entity`, before the `GE_DESTROY` send.

In a session, `_G.alife_release` (`xrRazom/gamedata/scripts/xrr_core.script`) sends item and prop CSEs
to `xrr_release_entity`, so Lua never reaches the `CALifeSimulator__release` binding. An engine hook
placed only in that binding therefore runs in solo play only.

**Vanilla: `safe_release_manager` is for creatures.** It defers a release until
`db.storage[id].object` is gone (`execute_destroy_callback`). Items never enter `db.storage`, so an item
CSE gets no deferral from it. Its queue, `objects_to_release`:
- is keyed by raw id and re-resolved every frame;
- is cleared only after a successful release;
- is saved in the game's `m_data`;
- is filled by `game_setup` at new game with the `[remove_objects]` set.

See [id-keyed queues](#deferred-and-id-keyed-queues).

## Online and offline

**xrRazom: the host's bubble is every player's.** `CSE_ALifeDynamicObject::try_switch_online` /
`try_switch_offline` (`alife_dynamic_object.cpp`), `alife_group_abstract.cpp` and
`alife_online_offline_group.cpp` measure distance with `xrr_nearest_actor_distance`: the smaller of
the host actor's distance and the nearest live peer avatar's distance. So the host does keep objects
online near a peer that is far from the host's actor, and an object goes offline only when every player
is far from it.

**Vanilla: the switch walk is bound to the host actor's level.** `CALifeUpdateManager` walks
`CALifeLevelRegistry` (`CALifeSwitchManager::switch_object`). `CALifeGraphRegistry::setup_current_level`
builds that registry from the level of `actor()->m_tGraphID`. A peer on another level is therefore
outside the walk: the host onlines nothing there.

**xrRazom: on the peer, a-life switches only non-creature records; host creatures follow the host.**
The peer's own a-life switches non-creature records by the distance to the peer's actor. Host creatures
come online and go offline only when the host switches them: their mirrors are pinned
(`can_switch_offline(false)`), so the peer's distance walk never switches them (see
[world_sync_overview.md](../guides/world_sync_overview.md#the-model)). `xrr_peer_blocks_online`
(`mirror/xrr_mirror_registry.cpp`) keeps the peer's own creature records (task shadows and a-life
phantoms) from going online at all.

The peer cannot infer "offline" from distance. On a host save load or level transition, the engine's
reconciliation onlines and then offlines entities inside the shared bubble. So offline is the host's
call: the host sends `ENTITY_OFFLINE` to every connection, without waiting for that connection to be
ready (the creature may have arrived with the join bulk).

**Vanilla: objects created during precache are not drawn.** A static `CObject` created while
`Device.dwPrecacheFrame > 0` is never registered by the renderer: it is present and flagged visible,
but never drawn. A moving one heals on its first real `spatial_move`. Engine lights born in that window
stay dead even across `turn_off` / `turn_on`; only recreating the object heals them. Two engine facts
make the window hard to avoid:
- The switch manager runs uncapped during precache (`update_switch` passes `dwPrecacheFrame > 0`), so
  "let natural onlining do it" still lands in the window.
- `dwPrecacheFrame` is still 0 while the world builds. `Device.PreCache(60)` is armed only afterwards,
  in `game_sv_single.cpp` and `Level_network_start_client.cpp`.

xrRazom therefore holds a peer's non-item creation rows until a post-precache settle counter runs out
(`XRR_SEED_SETTLE_FRAMES`, `sync/xrr_world_seed.cpp`).

## World teardown and load

**Vanilla: a same-level save load skips `net_Stop`.** `M_LOAD_GAME` for a save on the current level
raises `Game:QuickLoad`, and `CGamePersistent`'s handler calls `Level().remove_objects()` and
`restart_simulator()` directly. Both paths, `net_Stop` and this quick load, reach
`CLevel::remove_objects`, so hook cleanup for "the world just died" there. xrRazom's
`xrr_on_level_objects_removed` sits at its end (`XrrNetManager::on_level_objects_removed`,
`net/xrr_net_level_change.cpp`).

**xrRazom: teardown is two-phase.** First, `MirrorRegistry::begin_level_teardown` drops only tracking
and queues. Registry membership and the peer-world flag (`xrr_peer_world_end`) are cleared later, after
`remove_objects`, once no `CObject` is left. Clearing those two earlier leaves live objects un-gated:
the bridge predicates would no longer recognise them.

**Vanilla: delayed-object callbacks hang for ids missing from a save.** On load, an NPC's sound and hit
memory call `client_spawn_manager().add(K, npc)` for each id K they remember. When K is not in the
save, that entry hangs until the NPC dies or `remove_objects` runs. The entry is inert. Its only
symptom was a warning per key when the NPC's `~CCustomMonster` cleared it. Vanilla
`CClientSpawnManager::remove` ignored its `no_warning` flag; xrRazom makes it honour the flag, so
`clear()` no longer logs "There is no spawn callback" per hanging key.

**Vanilla: m_data scripts initialise in `load_state`.** Scripts that keep their state in m_data (for
example `tasks_defense.script`) set up their tables only in a `load_state` callback. Vanilla fires
`load_state` only when a save loads:
- A peer's fresh join builds a new game, so vanilla never fires it.
- A transition join reloads the peer's own autosave, so vanilla does fire it.

`load_state` fires before the engine loads any object: `CALifeStorageManager::load` calls the
script `CALifeStorageManager_load` before `objects().load` (`alife_storage_manager.cpp`). An item
id stored in m_data therefore names no object yet at `load_state`, and a check that drops entries
whose id is not found there wipes them all. Validate ids at the first update instead
(`xrr_patch_haru_quick_action_wheel.script`).

xrRazom also fires `load_state` on the peer from its m_data surrogate (the peer's own m_data keys,
carried in PeerDb instead of a save; `xrr_peer_mdata_apply`, `sync/xrr_peer_mdata.cpp` and
`xrRazom/gamedata/scripts/xrr_peer_mdata.script`). It does so only when the peer's record carries an
m_data blob. On a first join, which has none, an info portion or task synced into such a script still
finds its tables nil.

## Saving

**Vanilla: the save walk writes saveable roots, and children only through them.**
`CALifeObjectRegistry::save` (`alife_object_registry.cpp`) writes only parentless roots that pass
`can_save()` and are not `redundant()`. It writes children only through their parent, again filtered by
`can_save()`. So `flCanSave = FALSE` on a root excludes its whole subtree. The actor's inventory
children are filtered too, so restore `flCanSave` when an item enters the actor (xrRazom does this in
`net/xrr_item_intent_send.cpp`).

**Vanilla: `flCanSave` is also a lifetime verdict.** When a holder goes offline, `add_offline_impl`
(`alife_trader_abstract.cpp` for inventory owners, `alife_dynamic_object.cpp` for boxes) permanently
releases every child with `!can_save()`. So clearing `flCanSave` on a loadout to keep it out of a save
also strips the loadout on its holder's next offline. xrRazom exempts its own:
- in the trader branch, remote-authored holders and corpses (`xrr_is_remote_authored_or_corpse_se`);
- in the box branch, every box child in a peer session.

**Vanilla: physics objects ignore `flCanSave`.** `CSE_ALifeObjectPhysic::can_save` and
`CSE_ALifePHSkeletonObject::can_save` return `CSE_PHSkeleton::need_save()`, which tests only
`flNotSave` (`xrServer_Objects.h`). To keep a physic object, destroyable or piece of debris out of a
save, set `CSE_PHSkeleton::flNotSave`, or do what vanilla does for break debris
(`CPHDestroyable::NotificateDestroy` → `CPHSkeleton::SetAutoRemove` → `SetNotNeedSave`). xrRazom's
world-object copies set both flags, clearing `flCanSave` and setting `flNotSave`
(`sync/xrr_world_objects.cpp`). When you mean the `flCanSave` flag, test it directly, never through
`can_save()` (`sync/xrr_world_seed.cpp`).

**Vanilla: bolts are never saved.** `CSE_ALifeItemBolt::can_save()` is always false, on every machine.
Anomaly works around this in Lua: `itms_manager.save_state` counts the actor's bolts into
`m_data.bolts` / `bolt_slot`, and on load respawns them with `alife_create_item`. On a peer that channel
is dead. The peer's m_data does not round-trip through vanilla `save_state` / `load_state`; it rides
the PeerDb surrogate, whose manifest (`xrRazom/gamedata/scripts/xrr_peer_mdata.script`) has no `bolts`
/ `bolt_slot`. A peer's bolts survive only through its PeerDb inventory record, so they must stay in the
peer's inventory reporting.

`anim_item` is not a test for a transient prop. `[bolt]` sets `anim_item = true`, and so do
`device_torch` and `wpn_binoc`, but vanilla's only meaning for it is "do not spawn on corpses"
(`defines.ltx`).

### What xrRazom never saves

- The host never saves avatars or their inventories.
- The peer saves the host's non-creature registry, with the host's flags.
- The peer never saves creatures, squads, avatars or task shadows: each of those sets
  `flCanSave = FALSE` on its record (`mirror/xrr_mirror_spawn.cpp`, `sync/xrr_squad_rows.cpp`,
  `player/xrr_peer_proxy.cpp`, `xrr_task_shadow_on_added`).

Details: [what the peer saves](../guides/world_sync_objects.md#what-the-peer-saves).

## Items

**Vanilla: a degradable item's condition has three authorities**, lowest to highest:
1. The CSE's `m_fCondition`, copied in `CInventoryItem::net_Spawn`.
2. The `client_data` blob: `CGameObject::net_Spawn` loads it next and `CInventoryItem::load` overwrites
   the condition with the blob's value.
3. `bind_item.script`'s `item_condition[id]` / `item_uses[id]` (actor m_data). On its first update
   after every spawn, the binder calls `set_condition` / `set_remaining_uses` from these tables. It then
   refreshes them from the live object each tick and saves them. Devices go through
   `item_device.script`.

So a value that must survive the item's next spawn has to be written into both the table and the
entity; a live `set_condition` alone lasts only until the next spawn. Remaining uses persist only in
that table (and the blob). Ammo count is in neither: `CWeaponAmmo` has no `save` / `load`, so writing the
CSE is enough. When a host write "does not stick", suspect the binder tables first, then the blob.

**Vanilla: parts follow condition, one way.** On `actor_on_item_take`, `item_parts.evaluate_parts`
derives each part's condition from the item's condition. The only path from parts back to condition is
the workshop repair: `ui_workshop.script` sets the condition to the average of the parts, then sets the
parts. Nothing on load or spawn recomputes condition from parts, so a stale parts blob never drags
condition with it.

**Vanilla: `new_game_equippment` damages fresh gear.** 4 s after a new game's `actor_on_first_update`,
`itms_manager` sets every weapon, outfit, helmet and device to 75–85 %. It skips this only when the
`start_equippment_handled` info is set or the level is `fake_start`. A peer joins through `start ... new`
onto a real level, so the function would fire on every fresh join and clamp the peer's restored gear.
xrRazom replaces it on the peer with a function that only gives the info
(`xrRazom/gamedata/scripts/xrr_patch_client.script`).

**Vanilla: upgrades persist only in the CSE.** Saves and transitions carry
`CSE_ALifeInventoryItem::m_upgrades`; the client `CInventoryItem::save` has its upgrade write commented
out. `upgrade_install(..., loading = true)` sends no `GE_INSTALL_UPGRADE`, so an install made only on
the client object vanishes on save or transition. Mirror the final list onto the CSE with `clear()` +
`push_back`, because `add_upgrade` FATALs on a duplicate (xrRazom: `sync/xrr_item_snapshot.cpp`).

**Vanilla: `CWeapon::SetAddonsState` is a raw bitfield write** (its comment in `Weapon.h` says "for buy
menu only"). On its own it applies nothing:
- Addon-derived parameters load only in `InitAddons()`. For example, an attachable grenade launcher's
  launch speed comes from the addon's `grenade_vel` in `CWeaponMagazinedWGrenade::InitAddons`; without
  that call the grenade drops at the muzzle.
- Bone visibility needs `UpdateAddonsVisibility`.

Apply an addon state only when it actually changes. `InitAddons` re-registers geoms while the physics
worker iterates, and an unconditional call during a reconcile has left a dangling `ph_ref_object` that
crashed in `play_object`. Pattern: `XrrItemSnapshot::apply_to` (`sync/xrr_item_snapshot.cpp`),
`mirror/xrr_mirror_weapon.cpp`.

**Vanilla: set the ammo type before the count.** `SetAmmoElapsed` fills the magazine from
`m_ammoTypes[m_ammoType]` unchecked, and rebuilds the magazine only when its size changes. So set and
bounds-check the type first, and empty the magazine when only the type changed
(`XrrItemSnapshot::apply_to`). A weapon stores one `m_ammoType` plus a count, so a mixed magazine
collapses to one type. A reload commits a pending `m_set_next_ammoType_on_reload`.

**Vanilla MP: per-tick item state is for the item in hands only.** The server's periodic CSE stream
(`xrServer::MakeUpdatePackets`) skips anything whose `Net_Relevant()` is false.
`CSE_ALifeInventoryItem::Net_Relevant` is false as soon as the item has a holder
(`ID_Parent != 0xffff`); the exception is the active weapon (`CSE_ALifeItemWeapon::Net_Relevant`). In
the other direction, a client uploads only its control entity (`M_CL_UPDATE`, `CActor::net_Export`: no
per-item payload). Every client still holds a full copy of every other player's inventory, from the
unfiltered connect dump.

### Held and carried items

- **A carried a-life item is reparented, not unregistered.** Scripts that track world items by id never
  hear that one was picked up; vanilla `item_radio`, for example, keeps an `RF_targets` entry for it
  forever. xrRazom's host clears a target when a player takes it, not whenever it gains any parent (a
  fate-task target may sit in a corpse). It also drops targets whose CSE is gone
  (`xrRazom/gamedata/scripts/xrr_patch_radio.script`).
- **xrRazom: a peer-held item has no a-life object on the host across a world rebuild.** A host level
  change is an autosave plus a full load, and avatars are never saved. So on the host,
  `alife_object(id)` of a peer-held item is nil from the host's first actor update until the peer's
  rejoin re-materialises its inventory, and for as long as a peer is disconnected. Only the PeerDb
  `inventory` record remains. A mod that tracks a quest item by id and treats "missing" as failure
  needs `XrrAlife():PeerRecordHolds(id, section)`.
- **xrRazom: `xrr_on_peer_item_take` handlers always get a live item.** `xrr_peer_take_item`
  (`sync/xrr_possession.cpp`) fires `xrr_on_peer_item_take` only when `net_Find(item_id)` resolves. It
  fires before the transfer, while the item is still the host's. So handlers may use
  `level.object_by_id` without an offline fallback, and whatever they write travels with the transfer.
- **Mirror corpses on a peer are full objects with binders.** `CActor::ActorUse` calls
  `m_pUsableObject->use()` before `StartCarBody`, so `motivator_binder:use_callback` runs on the peer
  when its player opens a host corpse.

### Item data that lives in Lua

- **A lootable PDA's contents live in Lua.** The owner profile, journal and map hints are an
  `se_save_var(pda_id, nil, "info", {...})` entry in `alife_storage_manager`'s `se_object[id]`.
  `ui_pda_npc_tab.register_pda` writes it on NPC death, or when a PDA spawns in a stalker. Nothing in
  Anomaly reads the engine fields `CSE_ALifeItemPDA::m_specific_character`, `m_info_portion` and
  `m_original_owner`. xrRazom carries `se_object` entries along with their item, with nested tables
  up to depth 6 for this blob (`sync/xrr_item_se_data.cpp`).
- **Stash state is `treasure_manager.caches[id]`:**
  - a string: contents planned;
  - `true`: spawned (`try_spawn_treasure` sets it before its spawn loop);
  - `false` / nil: empty or looted.

  Gate lazy loot generation on it, as `xrRazom/gamedata/scripts/xrr_net_server.script` does.

## Deferred and id-keyed queues

**A queue that stores an id now and acts on it later is safe only while nothing reuses the id in
between.** xrRazom recycles ids much harder than solo play:
- The peer evicts local squatters at host ids (a stale local entity at an id the host just minted,
  `xrr_release_squatter`) and adopts the host's numbering.
- Host and peer id pools recycle independently.

The vanilla `safe_release_manager` shows the failure. Its `objects_to_release` entries are saved and
keyed by raw id, so they outlive their objects; later they switch offline and release whatever took the
id next. On a peer, xrRazom replaces both of its entry points with a queue that fingerprints each entry
by section and also refuses host-owned ids (`xrRazom/gamedata/scripts/xrr_patch_client.script`).

**Rule: fingerprint the entry.** Record the section when you queue the id, and require it to still
match when you act. An id that resolves to a different section, or to nothing, means your object is
gone, so drop the entry. `xrr_server_entity_lost` (`sync/xrr_entity_release.cpp`) is this test for a
live object.

xrRazom's deferred-fact queues share one shape: an id plus a frame deadline (`XrrDeferred`, drained by
`xrr_drain_deferred`, `sync/xrr_item_facts.h`). Their entries carry an `XrrItemSnapshot`, which holds
the section. Engine-side holders matter too: `CPHCommander` conditions keep ids across frames.
