# World sync: creatures

How NPCs, monsters and corpses reach a peer, and what a peer does with them. It also covers squads,
and the creatures that do not ride rows: avatars, crows and psy-dog phantoms. Read
[world_sync_overview.md](world_sync_overview.md) first. Paths are relative to `src/xrGame/xrRazom/`
unless stated otherwise.

**In short:** the peer follows the host's a-life edges, as a vanilla MP client follows the server.
When the host brings a creature online, it sends the creature's rows: the creature, then its
inventory. The peer creates the record, or refreshes the one it kept from an earlier online, and
switches it online through the engine's own `switch_online`. When the host takes it offline, the peer
does the same and keeps the record, frozen. Only a release deletes it. On the peer, a creature is
called a **mirror**: it is drawn and animated from the host's stream, and its own AI does not run.

## The edges

| Host event | What the peer does |
|---|---|
| **Online** (a-life `add_online`) | No record yet: create one from the rows, root first, then the inventory, parent first. A record kept from before: refresh it in place from the rows. Then queue the online |
| **Offline** (`remove_online`) | `ENTITY_OFFLINE`: the engine's own `switch_offline`. The record and every id stay, pinned and frozen |
| **Death** | `NPC_DIED`: the mirror's per-id state goes (`on_mirror_died`), then it dies locally inside `XrrHostDeathScope` |
| **Release** | `ENTITY_RELEASED`: the only delete |
| **`CLIENT_READY`** | `ALIFE_ONLINE_BULK`: the same entry for every creature the host has online |

Ids are freed only by a release: `remove_online` keeps the root's id and every child's reserved. So an
offline/online flicker never re-creates anything at an id that is still in use. The non-creature cut
carries no creatures at all.

**Why not ship every creature in the cut, as the objects are shipped?** The host's offline a-life keeps
changing creatures. Offline combat changes rank and kills; squads move their members; smart terrains
reassign them; scripts kill them offline or add items to them. A peer holding hundreds of frozen
offline copies would hold stale ones, and would need a reconcile layer to fix them. Holding a creature
only while the host has it online, and refreshing it from fresh rows at every online, needs no
reconcile.

## Host

**The online hook.** `xrr_on_alife_npc_online` (`sync/xrr_alife_send.cpp`) is called from
`CALifeSwitchManager::add_online` (`alife_switch_manager.cpp`), right after `object->add_online`. At
that point the whole subtree is online, because children come online in the same call. It runs:
- only on the host, in a session, for a creature that rides rows, and only when at least one peer is
  ready;
- on the a-life thread under mtALife, as the offline hook does. That thread never overlaps
  `FrameMove`, where dispatch and every xrRazom tick run. Squad `register_member` also onlines
  members from the main thread. Either way the edges reach the wire in a-life order.

**Which creatures ride rows** (`xrr_creature_rides_rows`, `sync/xrr_online_bulk.cpp`): parentless
creatures, except the actor, crows, `CSE_ALifeCreaturePhantom`, and a monster with a spec object (a
psy-dog phantom, whose row would bind it to the dog's mirror). Crows, psy-dog phantoms and the avatars
use the record kind below. A-life `CSE_ALifeCreaturePhantom`s get no mirror at all.

**The entry** (`xrr_write_creature_online_entry`):

```
u8 kind = XRR_ONLINE_ROWS (1)
u16 n_rows, then n_rows × RowEntry   — root first, then its inventory parent-first
Tail                                 — the live state a row does not carry
RowEntry: u16 id, u16 len + Spawn_Write(TRUE), u16 len + UPDATE_Write, se blob field
```

- **The root row** has its `client_data` stripped (stalker logic is not in it under marshal anyway)
  and no se blob.
- **The children** follow the save walk's rule: skip `!can_save()` and actor-class children. At the
  join bulk the children are live, so each gets the objects' refresh. At the edge they are not: no
  client object exists yet, and the last offline cleared their `client_data`.
- **A foreign game vertex is fixed in the row.** A squad member can come online still holding a game
  vertex of another level: `synchronize_location` keeps the old vertex while the position stays inside
  its level node. The row then carries the vertex that the cross table gives for that node. The host
  entity's own vertex is swapped back after the write.
- **The tail** is `PendingMirrorSpawn::write_tail`: yaw, active weapon slot and section, body and
  mental state, movement type, flags, invulnerability, npc flags, and the front script animation. At
  the edge the yaw comes from the server entity as `-o_torso.yaw`. Export writes the yaw and spawn
  negates it, so a row taken as-is would spawn the creature facing the mirrored direction. At the join
  bulk the tail is read from the live object.
- **Size:** an entry over 480 KB is logged and not sent. The bulk flushes before an entry would push a
  message past that. There is no compression. A GAMMA stalker is 5–30 KB with its inventory.

The edge goes to every ready peer. The hook also drops the creature's subtree from the creation-row
queue, so its loadout is never sent twice.

**The join bulk.** `xrr_proxy_emit_join_sync_to` (`player/xrr_peer_proxy.cpp`) runs from
`handle_client_ready` in C++, before the joining peer's avatar spawns. It writes every row creature
the host has online, refreshing the children, then every online squad ([Squads](#squads)), plus the
record-kind entries: avatars of other peers, crows, and the host actor.

**Offline.** `xrr_on_alife_npc_offline` tests the creature class on the CSE, not on a client object,
so a creature whose client spawn is still held by antifreeze is covered too. `ENTITY_OFFLINE` goes to
every peer, ready or not: a rejoining peer may already hold the creature.

**Items added later.** An item created into a creature goes out as a creation row while that creature
is online in a-life. While the creature is offline, the item waits for the creature's next online
edge, which carries it in the rows. See the objects guide.

## Peer

### At dispatch, in stream order

`MirrorRegistry::apply_creature_rows` (`mirror/xrr_mirror_spawn.cpp`) runs when the message is
dispatched, not later. Item facts behind the entry on the stream then find the record.

1. Parse every row and the tail.
2. Drop a row whose game vertex is on another level.
3. **A record is already held** (mirror or corpse at that id):
   - **Same creature** means the same section, and the same story id (or the record has none
     because of a clash), and not a corpse record receiving an alive row. A name is not part of it,
     because mods rename NPCs.
   - Same creature, record offline: **refresh in place** (`refresh_from_rows`). Read the root row onto
     the record (`xrr_host_row_read_in_place` keeps the story id and the graph vertex, since registries
     index them). Re-pin it. Reconcile the inventory by id: a child the rows still list is read in
     place, a new one is registered, one the rows no longer list is released. A dead row runs
     `on_mirror_died`, which drops the mirror's per-id state.
   - Same creature, record online: nothing to refresh.
   - Another creature: tear the old record down, then create.
4. **Create** (`register_row`): claim the root's id, **adopt** it, register it, then register each
   child under a parent already kept. Adopting (`adopt_row`) sets the pins **before**
   `register_object`, so `on_register`'s mod hooks already see a host-owned id:
   - `flCanSave = FALSE`: the peer's saves never hold a host creature, or its inventory;
   - `can_switch_online(false)`: the peer's a-life never onlines it by itself;
   - `m_smart_terrain_id = 0xffff`.
5. Queue the online with the tail (`enqueue_spawn`; the newest entry for an id wins).

A root that cannot be claimed falls back to the **hand-built record** (`create_mirror_cse`): a bare
section spawn with the visual, name, community and pose from the row. That mirror arrives with no
inventory, which its next online fills from the rows. No test session has hit this path.

### The online drain

`drain_pending_mirror_spawns` runs every tick, outside precache frames, because an object onlined
during precache is never drawn.

- **The destroy window.** After an offline, the old client object stays in the object list until a
  later destroy pass, a frame or two. A spawn at the same id inside that window is refused by `CGameObject::net_Spawn`, which
  leaves the creature online on the server with no client object. So before every online, the drain
  requires `xrr_client_slots_clear(id)`: no client object, live or queued for destruction, holds the
  root or any child id, and antifreeze holds no postponed spawn for it. After 5 s it logs and onlines
  anyway, because a `GE_DESTROY` sent to a parented object is ignored and its id stays taken for good.
- **Budget:** 4 onlines per tick. `add_online` brings a whole inventory, and a join next to many bodies
  would otherwise online all of them in one pass.
- **`reonline_mirror`:** refuse a vertex on another level. Teleport the record to the row's pose
  (`teleport_object`, because the graph registry buckets by vertex). Write the tail yaw.
  `switch_online`. Then pin `can_switch_offline(false)`: only the host's edge takes a mirror offline.
  Corpses go through the same path, with the check and the budget.
- **Setup:** after the online, the stance, weapon and flags from the tail are applied once the client
  object exists (`drain_pending_mirror_setups`). A corpse gets no setup: its loadout came with the rows.

While the drain or the setup queue is non-empty, the join and transition load screen is held
(`has_pending_spawns`).

### What keeps a mirror passive

**Engine gates, all keyed on `xrr_is_peer_session()`:**
- `CALifeMonsterBrain::update` returns (`xrServerEntities/alife_monster_brain.cpp`), so an offline
  record stays where the host left it, instead of drifting under the peer's own offline a-life.
- `CSE_ALifeMonsterAbstract::redundant` returns false, so the peer's a-life never releases a host
  creature. `ENTITY_RELEASED` does.
- `CSE_ALifeHumanAbstract::spawn_supplies` returns: a mirror's loadout is the host's rows, never the
  profile's.
- `try_switch_online` blocks the peer's own non-mirror creatures and squads (`xrr_peer_blocks_online`),
  and waits out the destroy window for everything else (`xrr_peer_online_waits`).

**Lua, peer-only** (`xrr_patch_client.script`):
- `se_smart_terrain:register_npc` is a no-op: a host NPC must not take a job on the peer's copy of the
  smart terrain.
- `xr_motivator` and `bind_monster` `net_spawn` clear the mirror's vertex bookmarks
  (`db.offline_objects[id]`, `db.spawned_vertex_by_id[id]`). Otherwise `net_spawn` would snap the
  mirror to where it last went offline on the peer, over the position the host onlined it at.
- `xr_logic.try_switch_to_another_section` refuses stalkers and monsters. A mirror's section is the
  one it spawned into, because its binder never ticks while alive. Without the refusal, a corpse's
  dead tick, a `mob_death` switch or `=update_obj_logic` would replay the host's switches and their
  effects against the peer's actor.

**A mirror sets up its real `[logic]`.** Its smart terrain is cleared, so `net_spawn` reaches
`xr_logic.initialize_obj`. That reads the section's `custom_data` (the Bar arena, Warlab and Yantar
tunnel creatures, among others) or the row's `ini_string` (all.spawn story NPCs). A sim stalker's
`default_custom_data.ltx` activates nothing.

The logic is configured but never evaluated:
- trade setup and the generic schemes (meet, wounded, invulnerability) run;
- section switches do not.

`[death]` effects still run on the peer as well as on the host. They have no conditions in vanilla,
item spawns are muted on the peer, and an info portion the actor already has fires nothing
(`CInventoryOwner::OnReceiveInfo`), so nothing duplicates.

Story ids ride the row too. A story id that the peer already holds (a task shadow) is cleared from
the row rather than dropping it.

### Live state

The rows bring a mirror into existence. Everything that changes while it is online rides the live
layer:
- `ALIFE_NPC_STATE_BULK`, an unreliable per-tick delta of pose, movement, aim and flags (`AiStateMask`);
- the weapon, torch, lean and script-animation messages;
- `NPC_DIED`;
- item facts for its inventory, and for what the rows cannot carry: unregistered or unsaved children,
  such as the NPC bolt `spawn_supplies` mints at every online. Their creation fact reaches a joiner
  after its bulk (`xrr_send_unrowed_children_to`). A bolt fact waits for its mirror to come online,
  and its copy is released at the host's `ENTITY_OFFLINE` or `ENTITY_RELEASED` of the holder, a
  corpse's included, because the host's bolt frees its id there.

**The mirror's weapon** is the host's real item, which arrived in the rows. `reconcile_active_weapon`
switches to it the way vanilla's `CObjectActionShow` does: the slot's occupant goes to the ruck, the
item goes into the slot, and the slot activates. The tail's weapon section names *which* item, because
the root row strips `client_data`, which is where the active item lives. An NPC is never minted a
weapon. An addon state is written only when a caller states one (`XRR_ADDONS_UNSTATED` is the
default): the item keeps the scope, silencer and launcher flags it came with.

## MirrorRegistry

`MirrorRegistry` (`mirror/xrr_mirror_registry.*`) holds the spawn and setup queues and the per-mirror
state (weapon binding, torch, script anim, goodwill, input edges). **It keeps no list of mirrors.** On a
peer every creature is the host's except the peer's own actor, task shadows and psy-field phantoms, so
"is this a mirror?" is answered by a flag and the class:
- **`xrr_peer_world()`** is set in `xrr_on_alife_load` on a peer and cleared in
  `on_level_objects_removed`. It outlives the session, so no mirror is un-gated while its objects wait to
  be destroyed.
- **`xrr_is_npc_mirror(obj)`** = the flag and `CCustomMonster || CAI_Crow`. Inside a creature-class
  method the flag alone says it.
- **`xrr_is_host_creature_se(se)`** = the flag and `xrr_creature_is_mirrored(se)` (the host's own send
  rule, beside `xrr_creature_rides_rows`), minus task shadows. Shadows are the one set kept: created
  through `XrrAlife():CreateShadow`, marked before their registration callbacks, forgotten at any
  release.
- **Liveness is read, not stored:** `g_Alive()` on the object, else the record's health. A host-driven
  `Die()` runs inside `XrrHostDeathScope`, which every live check reads as dead and which suppresses the
  `PEER_NPC_KILLED` echo; `on_mirror_died` drops the per-id state first.
- **A corpse is still the host's.** Gates about ownership or authorship cover it: a corpse never
  throws, deals shot or frag damage, takes a local npcx_ info or invulnerable write, or runs a creature's
  local AI path. Only what needs a live body asks liveness: the binder tick, the Lua item callbacks,
  condition and animation updates, and the companion roster.
- **Avatars** are recognised by class (`CLSID_XRR_PEER_AVATAR`). The engine sites an avatar reaches ask
  a remote-authored form, so an avatar's throw, shot or condition loss never acts twice:
  - `xrr_is_remote_authored(obj)` = a live mirror or an avatar: `Bolt.cpp`, `Weapon.cpp`,
    `entity_alive.cpp`, `GameObject.cpp`, `InventoryOwner.cpp`;
  - `xrr_is_remote_authored_or_corpse(obj)`, or `_at(id)` for an explosive's initiator: `Missile.cpp`,
    `ShootingObject.cpp`, `Explosive.cpp`.

  The class, not `PlayerDummyRegistry`, because `end_session` clears the registry while avatar objects
  live on.

The class rule is a contract: a mod that spawns a creature of a mirrored class on the peer would get a
gated, frozen creature.

## Records, not rows

`XRR_ONLINE_RECORD` (kind 0) carries the hand-built `PendingMirrorSpawn`: section, pose, vertices,
alive, weapon, visual, name, community, stance, flags, and `owner_netid` for an avatar.
- **Avatars** (`CXrrPeerAvatar`, section `xrr_avatar`) are always records. Their owner is not in a row,
  and their gear is per-machine. They skip the 4-per-tick budget: there is one per peer, queued behind
  every NPC of the bulk.
- **Crows** and **psy-dog phantoms** are records.
- **The host actor** is sent as a record in the join bulk, so the peer can draw the host.

## Squads

**A peer holds a squad whenever it holds at least one of its members.** The squad is a host row like a
creature: a record at the host's id, pinned, refreshed in place, deleted only by the host's release. So
`get_object_squad(mirror)` answers on the peer, and `group_id` is set. The design, with the engine facts
it rests on, is [xrr_squad_rows.md](../designs/world/xrr_squad_rows.md).

**Host.** The seam `xrr_on_alife_squad_changed` (`alife_online_offline_group.cpp`, five calls: the
squad's online and offline switches, both exits of `register_member`, `unregister_member`) only marks the
squad dirty under a mutex, and only on a host in a session with peers. `xrr::squadrows::host_flush`
(`sync/xrr_squad_rows.*`) runs in `XrrNetManager::run_frame_polls` and sends the dirty squads:
- A squad that is online, or was sent online and is offline now, goes to every ready peer as a
  `XRR_ONLINE_SQUAD` (2) entry on `ALIFE_ENTITY_ONLINE`: one row entry (no se blob), then the host
  squad's `m_bOnline`. A squad never sent online and offline now sends nothing.
- The join bulk adds every online squad after the creature rows, so a squad links members that are
  already registered. `EmitJoinSync` ends `; N squads)`.
- `STATIC_RELEASED` is voiced for a released squad only if an entry was ever sent for it (online or
  offline, until its release): the host releases many sim squads no peer ever held.
- The host's squad sets are cleared with the creation-row queue (a host save load, the session's
  end) and at a peer's world begin.

**Peer.** In a peer world every squad but a task shadow is the host's (`xrr_is_host_squad_se`, counted by
`host_owns`), so the peer's own Lua release of one is refused.
- **Create:** claim the id, link the members the row lists that are host creatures here, pin the record
  (`flCanSave`, `can_switch_online` and `can_switch_offline` off, no story id), register it, copy the
  commander's position, and write `m_bOnline` from the row. The claim runs before the link. A row
  whose claim must wait is parked and retried each tick for 5 s, then dropped. A row with no member held
  creates nothing.
- **Link, not register:** `register_member` is a no-op on a peer, because it onlines members. The row's
  list is set by `xrr_peer_link_members`, which also takes a member out of any squad it was in.
  `m_group_id` always names the squad that lists the member.
- **Refresh:** unlink, read the row in place, link. A squad that lost its last held member stays, empty,
  until the host releases it.
- **Late members:** a creature that registers after its squad's row links from both creature create paths
  (`peer_member_registered`). Each member id has one owning squad.
- **Release:** `xrr_release_entity` releases a squad synchronously, since it has no client object to
  answer `GE_DESTROY`. Any release drops the id from the wanted lists and the parked rows.
- **Engine gates** keep the peer's a-life off it: `switch_online`, `switch_offline`, `register_member` and
  `force_change_position` return; `unregister_member` skips the registry re-adds; a peer teleport of a
  host-owned id is refused.
- **Lua** (`xrr_patch_client.script`): `update` follows the commander while online and never reaches the
  brain. `remove_npc`, `on_npc_death`, `set_squad_position`, `set_squad_relation` and `assign_smart` do
  nothing on a host squad. `on_register` skips the simulation board and the story id registration.

**`SQUAD_REGISTRY`** (`sync/xrr_squad_sync.cpp`) stays for what rows do not give: the peer's squad map
spots, the beacons, and offline squads. The host scans its squads every 2 s and sends upserts, moves and
removes. An upsert carries the member ids (up to 255), and the host re-sends it when the crc of the
member list changes. The peer anchors the spot on the commander's mirror and keeps a member → squad
index. Lua can query the index:
- `XrrAlife():SquadOfMember(id)` (65535 = untracked);
- `XrrAlife():IsTrackedSquad(id)`.

The index consumers are peer-only: handing in a simulation task to a squad member, the DRX
`drx_sl_dont_has_npc_task` check, and `xr_conditions.task_giver_alive` for a squad giver. Only the DRX
dialogs record a squad as the task giver. The normal job dialog records the NPC. `SquadOfMember` is
retired only once the tests show every online squad linked.

**Known differences from the host.** A squad's `npc_count()` and `commander_id()` count the linked
members only. Online they match the host's; offline, or with a dropped member row, the commander can
differ. An offline peer squad keeps the position it had when it went offline.

## Log lines that prove it

Host:
- `[xrRazom][rows] creature online: id=… sec=…, N B`, one per a-life online.
- `[xrRazom][rows] squad sent: id=… sec=… online|offline, N members, B B`, one per squad edge sent.
- `[xrRazom][Server] Client ready: id=…`, then `EmitJoinSync: N entities → peer … (M creatures as
  rows, B B; K squads)`, then `Spawned peer proxy`, then `JOIN_BULK_COMPLETE`.

Peer:
- `[xrRazom][rows] creature created: id=… alive|dead, N children (K dropped)`, the first time a
  creature is seen;
- `[xrRazom][rows] creature refreshed: id=… children kept=… registered=… released=… dropped=…`, on
  a re-online. A healthy session reads `registered=0 released=0` almost everywhere;
- `[xrRazom][rows] squad created: id=… sec=… online|offline, N of M linked`, then `squad refreshed: …`
  on every later edge; `squad <id>: late member <id> linked, N of M` when a member registered after its
  squad;
- `[xrRazom][Client] MirrorOnline`, one per online;
- `[xrRazom][Client] mirror online waiting: …`: the destroy window, caught. A later
  `stopped waiting … onlining anyway` means the 5 s escape fired.

Warning signs: `is on another level — dropped`, `not registered — …; it mirrors through the create
path`, `unreadable`, `over the message cap`, `MirrorSpawn failed`, `squad row id=… not registered — …`, and
`squad row id=…: the id was still taken after … ms — dropped`.

**Forcing edges.** A creature goes offline only when **every** player is far from it. Teleport both
players away with `xrr_goto <id>` to a far object, wait a few seconds, and teleport back. The proof is
the peer's `creature refreshed` lines. A flicker at the bubble edge cannot be provoked on purpose: any
`mirror online waiting` line in a long session is that window being handled.

## Known gaps

- **A creature's edge row is written inside the a-life `add_online`.** A script that renames or re-ranks
  a fresh squad member in the same call is missed until the next online.
- **A root whose claim must wait is treated as final** and falls back to the hand-built record, with no
  inventory until its next online.
- **Children of items are released and re-registered on every refresh.** Rare and harmless.
- **Creature rows carry no attach tail,** so a torch lit before a join may stay off for the joiner.
- **One reliable lane carries everything.** On a slow link a large join bulk delays the messages behind
  it. Not measured.
- **Squads:** the peer holds a squad only while it holds one of its members, and an offline membership
  change reaches it at the squad's next online. A member whose creature record is not held is not
  linked. Squads that `SQUAD_REGISTRY` skips are never indexed (monster and zombied squads, and
  communities outside its faction list), and its members past 255 are dropped. Squad story ids stay
  unregistered and `SIMBOARD.squads` stays empty on the peer.
- **`PLAYER_STATE: no avatar`** lines while the join bulk applies are noise: the host's avatar spawns a
  few seconds after the peer's world is ready.
