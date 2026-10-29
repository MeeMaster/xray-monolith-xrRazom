# World sync: how a peer gets the host's world

This guide describes how the objects and creatures of the host's world reach a peer, and how the
peer keeps them current. It gives the model and the shared rules; the detail is in two companions.

| Guide | Sections |
|---|---|
| [world_sync_objects.md](world_sync_objects.md): everything that is not a creature (statics, items, boxes, traders, world objects, anomalies, helis, stashes and beds) | [the cut](world_sync_objects.md#the-cut) · [the refresh](world_sync_objects.md#the-refresh) · [the stream](world_sync_objects.md#the-stream) · [the peer build](world_sync_objects.md#the-peer-build) · [creation rows](world_sync_objects.md#runtime-creations-creation-rows) · [releases](world_sync_objects.md#releases) · [the claim](world_sync_objects.md#the-claim) · [outside the rows](world_sync_objects.md#outside-the-rows) · [item facts](world_sync_objects.md#item-facts) · [boxes, corpses and traders](world_sync_objects.md#boxes-corpses-and-traders) · [special classes](world_sync_objects.md#classes-with-their-own-rules) · [what the peer saves](world_sync_objects.md#what-the-peer-saves) · [logs](world_sync_objects.md#log-lines-that-prove-it) · [known gaps](world_sync_objects.md#known-gaps) |
| [world_sync_creatures.md](world_sync_creatures.md): NPCs, monsters, corpses, squads, and the creatures that are not rows (the live layer, once a mirror exists: [npc_mirror_sync.md](npc_mirror_sync.md)) | [the edges](world_sync_creatures.md#the-edges) · [host](world_sync_creatures.md#host) · [peer](world_sync_creatures.md#peer) · [the online drain](world_sync_creatures.md#the-online-drain) · [what keeps a mirror passive](world_sync_creatures.md#what-keeps-a-mirror-passive) · [live state](world_sync_creatures.md#live-state) · [MirrorRegistry](world_sync_creatures.md#mirrorregistry) · [records, not rows](world_sync_creatures.md#records-not-rows) · [squads](world_sync_creatures.md#squads) · [logs](world_sync_creatures.md#log-lines-that-prove-it) · [known gaps](world_sync_creatures.md#known-gaps) |

The measurements and the design decisions are in
[xrr_world_connect_spawn.md](../designs/architecture/xrr_world_connect_spawn.md). The stage-by-stage
record of how the design was built and tested is in
[xrr_world_connect_spawn_plan.md](../designs/architecture/xrr_world_connect_spawn_plan.md). This guide
describes only how the system works now.

Paths are relative to `src/xrGame/xrRazom/` unless stated otherwise.

## The model

**The peer's world is the host's a-life registry.** Vanilla MP works the same way. The server owns
every entity and mints every id. On connect it sends each entity as `Spawn_Write` + `UPDATE_Write`,
parent first, and the client creates its objects from those packets at the server's ids. An alife
save stores the same rows in the same format.

xrRazom's peer is not a vanilla MP client: it runs a full single-player a-life of its own. So
"holds an object" means that the peer has an a-life record at the host's id, built from the host's
row. The peer's own a-life then brings that record online and offline.

There are two regimes, because the two kinds of object live differently.

| | Non-creatures | Creatures |
|---|---|---|
| What the peer holds | The host's whole registry, every level | Only what the host has had online while the peer was on that level |
| How it arrives | The [**cut**](world_sync_objects.md#the-cut) when the peer builds a world, then [**creation rows**](world_sync_objects.md#runtime-creations-creation-rows) | The host's a-life [**online edge**](world_sync_creatures.md#host), and a bulk at `CLIENT_READY` |
| Online / offline on the peer | The peer's own a-life, by its own actor's distance | Only on the host's edges; the record is pinned in between |
| Deleted by | A host release ([table](world_sync_objects.md#releases)) | A host release (`ENTITY_RELEASED`) |
| Saved by the peer | Yes, with the host's flags ([details](world_sync_objects.md#what-the-peer-saves)) | Never (`flCanSave` cleared on the record) |

Creatures follow the vanilla client rule (it holds an object only while the server has it online),
because the host's offline a-life moves, kills and re-equips them. A frozen copy of every creature on
the map would always be stale. Non-creatures barely change while offline, so the peer holds them all.
Squads ride the creatures' edges: the peer holds a squad whenever it holds at least one of its members
([squads](world_sync_creatures.md#squads)).
This is what lets a peer walk into a level the host has not visited and find its boxes, stashes and
ground items already there.

**Not rows,** each for a stated reason:
- **The host's actor and the peer avatars.** Players are per-machine and have their own channels
  (`PLAYER_STATE`, `PLAYER_EQUIPPED`, the PeerDb record, `ITEM_SPAWN` for their inventories).
- **Crows and psy-dog phantoms.** They keep the hand-built mirror record (`XRR_ONLINE_RECORD`;
  [records, not rows](world_sync_creatures.md#records-not-rows)).
- **Break debris and unsaved world objects.** They have their own channel, `WORLD_OBJECT_SPAWN`. The host
  decides whether a debris piece is saved only after the piece exists, so a row would arrive with the
  wrong save flags ([outside the rows](world_sync_objects.md#outside-the-rows)).
- **Unsaved and redundant ground items.** These go through `ITEM_SPAWN` at the host's online edge
  ([outside the rows](world_sync_objects.md#outside-the-rows)).

## Rules every path follows

**Host ids, always ("identity or nothing").** A peer never creates a host object under an id of its
own. Every site that materialises a host object first calls `xrr_claim_host_id`
(`sync/xrr_mirror_map.cpp`). The claim evicts a stale local occupant, withdraws the id from the
peer's lease pool, adopts it, and refuses when the id holds the peer's own actor or items, a mirror
or an avatar. A refusal leaves the object absent. A duplicate at a fresh id is never the fallback. The steps and the
callers are in [the claim](world_sync_objects.md#the-claim).
The peer mints ids only for its own actor's items, from its lease
([xrr_shared_id_space.md](../designs/ids/xrr_shared_id_space.md)).

**A row is a save row.** Each row is `u16 len + Spawn_Write(TRUE)` and `u16 len + UPDATE_Write`, the
format `CALifeObjectRegistry::save` writes. Children follow their parent, by the save walk's rules.
Before an online object is written, its live state is saved into the row exactly as a save would save
it (`net_Save` → `se->load`; see [the refresh](world_sync_objects.md#the-refresh)). The host's own entity is
restored afterwards, unchanged. A row therefore carries what a save made at that moment would carry:
`client_data` (binder logic, remaining uses, fire mode), physics bones, car damage and the live pose.

**One rule for who announces existence.** `xrr_rows_carry_root` (`sync/xrr_world_rows.cpp`) names
the parentless objects that the cut and the creation rows carry. The old online-edge announcements
(`ITEM_SPAWN`, `WORLD_OBJECT_SPAWN`) fire only for its complement. So no object reaches a peer
through two channels.

**One voice per removal.** Each kind of release has exactly one message (the
[release table](world_sync_objects.md#releases)). A child of a released root rides its root's release, because the peer's own release
takes the children with it.

**Reach: a fact goes only to a peer that can hold its object.** Every world send picks one of three
reaches (`XrrReach`, `net/xrr_net_manager.h`):

| Reach | Peers | Used for |
|---|---|---|
| `Ready` | Marked ready at `CLIENT_READY`, just before its join bulk is sent | Creature edges and state, player state, item state for items under a creature or a player |
| `World` | Subscribed since their cut was sent, ready or not | Non-creature facts: creation rows, releases, item facts, fixture state, logic sections |
| `Connected` | Every connection | The join flow itself |

A peer between its cut and its `CLIENT_READY` holds the non-creature world but nothing else. So a
World fact keeps its world current, and a Ready fact would find nothing to land on. `item_state_reach`
(`sync/xrr_item_facts_host.cpp`) applies this per item: an item whose root the rows skip (the actor,
a creature, an avatar) gets Ready reach ([item facts](world_sync_objects.md#item-facts)).

The peer holds every non-join-flow message until its world is live, then applies them in order. A
cross-level `LOAD_LEVEL` drops undispatched messages that preceded it. The World families are exempt
(`is_world_family`, `net/xrr_net_rpc.cpp`): they apply after the reload, to the same persisted world.
**Every message sent with `send_rpc_world` must be in that list.**

**One ordered stream.** All reliable traffic goes on one GNS lane, so the order in which messages are
sent is the order in which they are applied. Several mechanisms rely on that. The row chunks precede
`WORLD_CREATE`, so seeing `WORLD_CREATE` means the cut arrived. The creation rows of a restock precede
the trader's `CONTAINER_READY` reply. A creature's row precedes every item fact about its inventory.

**The host decides what is the host's.** On the peer, `host_owns` (`sync/xrr_entity_release.cpp`)
counts as host-owned anything parented to something other than the peer's actor, and a parentless
object only if a channel voiced it there: a row-built non-item, a world-seed fixture, a mirror, a
corpse, a squad or an avatar. The peer's own Lua release of a host-owned object is refused. A host-dropped
ground item is deliberately not covered, so a peer script may still release it.

**Solo play and a host without peers are unchanged.** Every engine edit is a bridge call
(`core/xrr_engine_bridge.h`), and each one returns at once without a peer session.

## A join, end to end

1. **Host: [the cut](world_sync_objects.md#the-cut).** When the host sends `WORLD_CREATE`, in the
   same call, it drains its pending creation rows, writes its registry minus the actor, creatures,
   squads and debris, compresses it, and sends `WORLD_ROWS` `BEGIN`, the chunks and `END`
   ([the stream](world_sync_objects.md#the-stream)). From that moment the peer is world-subscribed.
2. **Peer: [the await step](world_sync_objects.md#the-await-step).** On the loading screen, before
   `net_start1`, the peer takes the queued `WORLD_ROWS` messages out of its inbound queue, assembles and
   crc-checks them. No Lua runs.
3. **Peer: [the build](world_sync_objects.md#inside-new_game).** Vanilla `new_game` runs. Inside it,
   the peer creates only its own actor from all.spawn, then registers every row at the host's id
   (`xrr_peer_build_rows`). The rest of `new_game` (the `on_register` loop, Lua `STATE_Read`, binders)
   then runs as on a save load.
4. **Peer: the world goes live.** The World facts queued since the cut apply in order.
5. **Peer → host: `CLIENT_READY`.**
6. **Host: the join bulk** (`handle_client_ready`, `net/xrr_rpc_join.cpp`):
   - the id lease;
   - `sync_join_all`, which marks the peer ready, then Phase A (tasks, world m_data, markers),
     `JOIN_PRE_COMPLETE`, and Phase B (time, weather, emission, squads, map marks, interactables, zone
     states, the player items, vehicles, artefact paths, destroyed objects…);
   - `xrr_proxy_emit_join_sync_to`: every creature the host has online, as rows (`ALIFE_ONLINE_BULK`),
     then every online squad (kind 2), plus the kind-0 records (crows, avatars, the host actor). See
     [the join bulk](world_sync_creatures.md#host) and, on the peer,
     [creation and refresh](world_sync_creatures.md#peer);
   - the avatar spawn for the joining peer, then Lua `OnClientReady` (the joined tip, restrictor
     sounds, radio);
   - `JOIN_BULK_COMPLETE`, the peer's world-ready signal.
7. **From then on:** [creature edges](world_sync_creatures.md#the-edges),
   [creation rows](world_sync_objects.md#runtime-creations-creation-rows),
   [releases](world_sync_objects.md#releases) and [item facts](world_sync_objects.md#item-facts).

**When a cut is made.**

| Boot | Cut? | Where the host cuts |
|---|---|---|
| A first join, or another peer joining mid-session | yes | `xrr_level_send_world_create`, from `PEER_CHARACTER_SELECT` |
| The host loads a save (DETACH) | yes | after the host's own a-life load, so the cut is the save just loaded |
| A same-level ChangeLevel on the host | yes | before the host's own save and reload |
| A cross-level transition, a `CLIENT_READY` redirect, the peer's own level changer | no | the peer reloads its own autosave, which holds the host's registry |

The no-cut boots work because the peer saves the host's non-creature registry. World facts that arrive
while it reloads are kept (see Reach). Creatures come back through the next join bulk.

## Message map

| Message | Reach | Carries | Details |
|---|---|---|---|
| `WORLD_ROWS` | join flow | The cut: `BEGIN` (codec), `CHUNK`s, `END` (sizes and crcs) | [the stream](world_sync_objects.md#the-stream) |
| `WORLD_CREATE` | join flow | The id lease and the host clock; follows the cut | [inside new_game](world_sync_objects.md#inside-new_game) |
| `WORLD_FIXTURE` | World | `DELTA`: creation rows. `SE_MUTATE`: a fixture's `se_object` changes | [creation rows](world_sync_objects.md#runtime-creations-creation-rows) |
| `STATIC_RELEASED` | World | A non-creature release, by id + section; also a squad the host sent an entry for | [releases](world_sync_objects.md#releases), [squads](world_sync_creatures.md#squads) |
| `ITEM_SPAWN` | World | What creation rows don't carry: player inventories, unsaved items, items the registry never holds (the NPC bolt, an item spawned into a monster) | [outside the rows](world_sync_objects.md#outside-the-rows) |
| `ITEM_MOVE` / `ITEM_REMOVE` / `ITEM_STATE` | World (`ITEM_STATE`: Ready when its root is a creature or player) | Parent changes, removals with a cause, field changes | [item facts](world_sync_objects.md#item-facts) |
| `WORLD_OBJECT_SPAWN` / `_REMOVE` | World | Break debris and unsaved world objects | [outside the rows](world_sync_objects.md#outside-the-rows) |
| `CONTAINER_OPEN` → `CONTAINER_READY` | to the requester | The reply to opening a box, corpse or trader: flags, money, trade profile; never items | [boxes, corpses and traders](world_sync_objects.md#boxes-corpses-and-traders) |
| `ALIFE_ENTITY_ONLINE` | Ready | One creature's online edge: kind 1 = rows + tail, kind 0 = record; kind 2 = a squad's row + its online flag, at the squad's edges | [host](world_sync_creatures.md#host), [records](world_sync_creatures.md#records-not-rows), [squads](world_sync_creatures.md#squads) |
| `ALIFE_ONLINE_BULK` | to the joiner | The same entries for every creature online at `CLIENT_READY`, then the online squads | [host](world_sync_creatures.md#host), [squads](world_sync_creatures.md#squads) |
| `ENTITY_RELEASED` / `NPC_DIED` | Ready | Creature release and death | [the edges](world_sync_creatures.md#the-edges) |
| `ENTITY_OFFLINE` | every peer | Creature offline. Not gated on ready: a rejoining peer may already hold the creature | [the edges](world_sync_creatures.md#the-edges) |
| `SQUAD_REGISTRY` | Ready | Squad upserts with member ids, moves and removes | [squads](world_sync_creatures.md#squads) |
| `HELI_STATE` / `HELI_LIFECYCLE` | Ready | A heli's pose, combat and dead flags; the explosion edge | [special classes](world_sync_objects.md#classes-with-their-own-rules) |

## Where the code lives

| Module | What it does | Described in |
|---|---|---|
| `sync/xrr_world_rows.*` | The cut: root filter, refresh, row writer, transport, the peer assembler and `xrr_peer_build_rows` | [the cut](world_sync_objects.md#the-cut), [the peer build](world_sync_objects.md#the-peer-build) |
| `sync/xrr_creation_rows.*` | Runtime creations: the host record point and drain, the peer park and apply | [creation rows](world_sync_objects.md#runtime-creations-creation-rows) |
| `sync/xrr_host_row.*` | One row on the wire: read, create, read-in-place, the claim wrapper | [the claim](world_sync_objects.md#the-claim) |
| `sync/xrr_mirror_map.cpp` | `xrr_claim_host_id`, `xrr_adopt_host_id` | [the claim](world_sync_objects.md#the-claim) |
| `sync/xrr_entity_release.*` | Online-safe release, squatter eviction, the destroy-window checks, `host_owns` | [the claim](world_sync_objects.md#the-claim), [the online drain](world_sync_creatures.md#the-online-drain) |
| `sync/xrr_alife_send.cpp` | The creature online / offline / release hooks, `STATIC_RELEASED`, `xrr_peer_build_begin` | [host](world_sync_creatures.md#host), [releases](world_sync_objects.md#releases) |
| `sync/xrr_online_bulk.*` | The creature online entry (rows + tail) and the join bulk accumulator | [host](world_sync_creatures.md#host) |
| `mirror/xrr_mirror_spawn.cpp` | The peer's creature create / refresh and the online drain | [peer](world_sync_creatures.md#peer) |
| `sync/xrr_item_facts_*` | Item facts (move, remove, state) on both sides | [item facts](world_sync_objects.md#item-facts) |
| `sync/xrr_container_sync.*` | `CONTAINER_OPEN` / `CONTAINER_READY` | [boxes, corpses and traders](world_sync_objects.md#boxes-corpses-and-traders) |
| `sync/xrr_squad_rows.*` | Squad rows: the host's dirty set and flush, the peer's create, refresh, link and parked rows | [squads](world_sync_creatures.md#squads) |
| `sync/xrr_squad_sync.*` | `SQUAD_REGISTRY` and the member index | [squads](world_sync_creatures.md#squads) |
| `player/xrr_peer_proxy.cpp` | The join emit (`xrr_proxy_emit_join_sync_to`) | [host](world_sync_creatures.md#host) |

The engine seams are `alife_surge_manager.cpp` (the build), `alife_simulator_base2.cpp` (the creation
record point), `alife_switch_manager.cpp` (the creature edges), `alife_dynamic_object.cpp` (the peer's
online gates), `alife_online_offline_group.cpp` (the squad edges and the peer's squad gates) and
`alife_simulator_base.cpp` (the release hook).

## Debugging

- Logs anchor on `[xrRazom][rows]`, `[xrRazom][creation]` and `[xrRazom][idspace]` (claims, releases).
  Each guide ends with the lines that prove its paths ran.
- **Online and offline edges are hard to see in-game.** The a-life bubble is the union of every
  player's bubble, so an object goes offline only when every player is far from it. Use
  `xrr_goto <id>` (it puts the actor 2 m from an object) on both machines to force edges, and read the
  logs instead of trusting what is on screen.
- Dev console vars: `xrr_rows_codec` (0 = `rtc`, the default; 1 = `rtc9`) and `xrr_rows_drop_chunk`
  (skip one chunk of the next cut, to test the abort). Both persist in `user.ltx`: a stale value there
  changes every later cut.
