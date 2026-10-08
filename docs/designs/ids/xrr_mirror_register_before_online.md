# Register the mirror before it goes online

Status: **rev 6, implemented.** Rev 5 was tested in-game in two GAMMA runs; rev 6
is not yet tested. 2026-10-08.
Rev 2–4 were reviewed (sound with fixes each time). Rev 5 folds in what the
implementation reviews forced, and rev 6 what the PR review found; each such point
is marked *(rev 5)* / *(rev 6)*. What remains is the §8 in-game gates.
Issue: [Riabkov/xray-monolith-xrRazom#89](https://github.com/Riabkov/xray-monolith-xrRazom/issues/89).
Grounded by code reading only; §8 lists what to verify in-game.

## 1. Problem

A joining peer parks each host NPC's inventory set (kind=Npc `CONTAINER_SNAPSHOT`)
and applies it seconds later, after item facts it predates. Seen on GAMMA: a set
captured 19:33:32, received 19:33:45.920, applied 19:33:54. Two failures:

- **Resurrection.** The host detached and removed a prop 24 ms after the set. The
  remove found no item and was dropped (`ItemState id=48713 mask=0x1000 … refused`);
  the stale set then re-created the bread, attached, in an NPC's hand for good.
- **Wrong release.** Items the host created after the capture (`kolbasa`,
  `stick_bred`) were released by the stale set (`surplus release …
  why=not-in-host-set`).

## 2. Mechanism

The peer does not create the mirror when it hears about it:

1. `ALIFE_ONLINE_BULK` / `ALIFE_ENTITY_ONLINE` only queue a `PendingMirrorSpawn`
   ([`xrr_rpc_alife.cpp:119-154`](../../../src/xrGame/xrRazom/net/xrr_rpc_alife.cpp:119)).
2. `drain_pending_mirror_spawns` creates the CSE **and** onlines it in one step,
   gated on precache ([`xrr_mirror_spawn.cpp:169-287`](../../../src/xrGame/xrRazom/mirror/xrr_mirror_spawn.cpp:169),
   gate at `:176`).
3. The host flushes the bulk before the join inventories
   ([`xrr_peer_proxy.cpp:371-374`](../../../src/xrGame/xrRazom/player/xrr_peer_proxy.cpp:371)),
   and every message shares one reliable FIFO. Stream order is right; the peer
   discards it.
4. The set finds no CSE, so `xrr_npc_snapshot_arrived` parks it in
   `XrrNpcInventoryQueue` ([`xrr_trade_sync.cpp:199-211`](../../../src/xrGame/xrRazom/sync/xrr_trade_sync.cpp:199)),
   which applies it once the CObject exists — after facts that arrived meanwhile.
5. Facts on missing entities are lost: `ITEM_REMOVE` returns on no entity
   ([`xrr_item_facts_peer.cpp:725`](../../../src/xrGame/xrRazom/sync/xrr_item_facts_peer.cpp:725)),
   `ITEM_STATE` is refused.

## 3. Why not the issue's direction

The issue proposed shipping each child's `Spawn_Write`/`UPDATE_Write` pair inside
the online message (an extension of
[`xrr_mirror_spawn_cse_blob.md`](xrr_mirror_spawn_cse_blob.md)). That doc's §4.3
still builds the mirror **in the drain**. A remove arriving between dispatch and
drain would still find nothing, and the bundled blobs would resurrect the item.
Blob vs field record is orthogonal to the ordering. Once the CSE exists at
dispatch, the existing set already lands in order, and the children need no new
wire shape.

## 4. What vanilla does, and what already works

Vanilla keeps "server entity exists" and "client object online" separate: the
CSE lives in the registry offline, and `add_online` brings its inventory children
online with it ([`alife_trader_abstract.cpp:199-221`](../../../src/xrGame/alife_trader_abstract.cpp:199)).

Peers already hit a registered-but-offline mirror every time one goes offline by
distance, and every downstream path handles it:

| Arrives while the mirror's CSE is offline | Path |
| --- | --- |
| Inventory set | `xrr_reconcile_offline_npc` → `reconcile_cse_items`: a child matching a host entry by id and section is kept and re-baked, the rest released, missing ones adopt host ids ([`xrr_container_sync.cpp:368-453`](../../../src/xrGame/xrRazom/sync/xrr_container_sync.cpp:368)); needs `!m_bOnline` and `is_mirror(id)` |
| `ITEM_SPAWN` into it | offline-holder branch, CSE child ([`xrr_item_facts_peer.cpp:443-458`](../../../src/xrGame/xrRazom/sync/xrr_item_facts_peer.cpp:443)); holder class from the CSE ([`xrr_item_facts.cpp:45-54`](../../../src/xrGame/xrRazom/sync/xrr_item_facts.cpp:45)) |
| `ITEM_REMOVE` | `fact_entity` finds the CSE child, `xrr_release_entity` |
| `ITEM_STATE` | `xrr_apply_item_state` refreshes the CSE ([`xrr_possession.cpp:1789-1815`](../../../src/xrGame/xrRazom/sync/xrr_possession.cpp:1789)) |
| `NPC_DIED` | offline branch: teleport + health 0 ([`xrr_rpc_alife.cpp:233-247`](../../../src/xrGame/xrRazom/net/xrr_rpc_alife.cpp:233)) |
| Online again | `reonline_mirror`: `can_switch_online(true)` → teleport → `switch_online` → setup ([`xrr_mirror_spawn.cpp:315-351`](../../../src/xrGame/xrRazom/mirror/xrr_mirror_spawn.cpp:315)) |

Holding it offline is one flag: `try_switch_online` refuses when
`can_switch_online()` is false ([`alife_dynamic_object.cpp:164`](../../../src/xrGame/alife_dynamic_object.cpp:164)),
and mirrors are otherwise exempt from the peer's creature online block
([`xrr_mirror_registry.cpp:473-485`](../../../src/xrGame/xrRazom/mirror/xrr_mirror_registry.cpp:473)).

## 5. Design

Scope: dispatch-time registration (§5.1–5.3) covers every non-dummy entry
(stalkers, monsters, crows). Avatars (`planner_state == 254`) are still created
and pinned in the drain, but their id goes through the same §5.1a step, so the
no-mint rule covers them too. A delayed avatar is harmless:
`register_player_dummy` runs only after its spawn
([`xrr_net_manager.cpp:970-986`](../../../src/xrGame/xrRazom/net/xrr_net_manager.cpp:970)),
and its deferred `PLAYER_EQUIPPED` is netid-keyed and applied at setup. The
avatar items' own park (`s_pending_parented`, `retarget_parked_spawn`) is the
same class of problem as #89 and a separate follow-up.

### 5.1 Split the drain's create step out

Extract the non-dummy create half of `drain_pending_mirror_spawns` (lines
194-250, plus the `add(cid)` / `set_script_anim` arm at 261-265) — adopt probe,
`spawn_item`, yaw/visual/name/community patches, `flCanSave = FALSE` — into
`MirrorRegistry::register_mirror(const PendingMirrorSpawn&)`, ending with
`can_switch_online(false)`. No new behaviour inside it. The dummy arm
(`on_player_dummy`, pinning) stays in the drain.

As built, three private steps, all in
[`xrr_mirror_spawn.cpp`](../../../src/xrGame/xrRazom/mirror/xrr_mirror_spawn.cpp):
`claim_host_id` (§5.1a), `create_mirror_cse` (`spawn_item` at the claimed id +
the patches; the avatar arm uses it too, so the patch block exists once) and
`register_mirror` = claim → create → `add` + `set_script_anim` →
`can_switch_online(false)`.

It returns a `MirrorClaim`: `Adopted` (created now), `Present` (this entity
already holds the id, §5.1b), `Retry` or `Drop`. *(rev 5: a bool cannot carry
retry vs drop.)* `spawn_item(…, registration=true)` registers without onlining —
`register_object` only adds to the registries; onlining happens only in the
a-life update's `try_switch_online`, which checks `can_switch_online()` first — so
the flag set in the same call is in time.

### 5.1a A mirror never takes a peer-minted id

Before this change an adopt refusal minted a pool id and spawned an identity-less mirror
([`xrr_mirror_spawn.cpp:194-198`](../../../src/xrGame/xrRazom/mirror/xrr_mirror_spawn.cpp:194)).
Every host-keyed message then misses it. The host's use of the id wins, so the
create step takes the id or creates nothing.

`xrr_adopt_host_id` cannot be the probe: every refusal logs `minting
identity-less` and feeds the `WORLD-BUILD DIVERGENT` alarm, which a retrying
entry would trip after 32 frames ([`xrr_mirror_map.cpp:49-95`](../../../src/xrGame/xrRazom/sync/xrr_mirror_map.cpp:49)).
A silent classifier runs first, as the world seed already does
([`xrr_world_seed.cpp:431`](../../../src/xrGame/xrRazom/sync/xrr_world_seed.cpp:431)),
and the adopt is called only once `xrr_id_is_free` holds:

| Occupant | Action |
| --- | --- |
| Nothing | Adopt. |
| This peer's actor or own inventory (`xrr_release_squatter`'s `ours` test, [`xrr_entity_release.cpp:195-196`](../../../src/xrGame/xrRazom/sync/xrr_entity_release.cpp:195)) | Not released: own items are peer-authoritative and leased ids are never host-minted. A broken id invariant: drop the entry with a loud `[idspace]` error, create nothing. |
| A stale mirror, corpse or avatar (§5.1b) | `MirrorRegistry::teardown_registered(id)` — registry removal, entity release, `release_player_dummy` — then adopt. It never touches `m_pending_spawns`, so it is safe inside the drain's `remove_if`. `xrr_teardown_mirror` is not: it erases queued entries for that id, including the one being drained ([`xrr_mirror_spawn.cpp:62-75`](../../../src/xrGame/xrRazom/mirror/xrr_mirror_spawn.cpp:62)). The queued-entry drop stays in the RPC handlers (§5.4). |
| Any other entity, alife or server-only (an NPC bolt) | `xrr_release_squatter`, then adopt. If it keeps the occupant (the registries disagree), drop the entry loudly instead of retrying every frame *(rev 5)*. |
| An unused id in this peer's lease pool | New `xrr::idspace::peer_pool_withdraw(id)`: erase it from the pool, `FreeID` it only when `s_pool_world_gen == s_world_gen`, then adopt. Required, not optional: `peer_clear_lease_pool` frees every pool id at unload ([`xrr_id_space.cpp:641-646`](../../../src/xrGame/xrRazom/core/xrr_id_space.cpp:641)), so a mirror on an un-withdrawn pool id would be double-freed. A middle erase is safe: draw pops the back, refill compares `size()`. The class is real: `host_reserve_lease_records_after_load` drops leased ids already taken, after which the host can mint them ([`xrr_id_space.cpp:509-526`](../../../src/xrGame/xrRazom/core/xrr_id_space.cpp:509)). |
| Reserved, no entity, not in the pool | Nothing frees it. Retry up to ~5 s, then drop the entry with a loud `[idspace]` error. Never mint. The bound stays well under the avatar gear fallback, `MATERIALIZE_TIMEOUT_MS = 15000` ([`xrr_possession.cpp:1827`](../../../src/xrGame/xrRazom/sync/xrr_possession.cpp:1827)). |

A release frees the id in the same call: a peer's `Level().Send` goes straight to
`Server->OnMessage`, through `entity_Destroy` to `vfFreeID`
([`Level_network.cpp:307-311`](../../../src/xrGame/Level_network.cpp:307)), and the
adopt already clears a lingering CObject. The hazard is onlining over that
CObject, and the drain runs in the same tick as dispatch. So creating is safe right
after an eviction; the drain skips onlining any entry whose id is
`xrr_release_in_flight` (two frames, [`xrr_entity_release.cpp:57-61`](../../../src/xrGame/xrRazom/sync/xrr_entity_release.cpp:57)).
That one gate covers squatter, stale-mirror and pool evictions.

As built *(rev 5)*:

- `claim_host_id` takes one eviction step, then re-probes `xrr_id_is_free`
  before the adopt. A pool withdraw across a world-gen mismatch erases without
  freeing, so the re-probe turns it into a retry.
- The own-actor test is `xrr_is_own_actor_or_item`, factored out of
  `xrr_release_squatter` so both use one definition.
- The ~5 s retry clock is a queue-only field on `PendingMirrorSpawn`
  (`claim_retry_since_ms`, not on the wire). It is stamped on the first retry
  the drain sees, past the precache gate. A dispatch-time retry never stamps
  it, because precache alone can hold the drain longer than 5 s.
- Evictions, teardowns, withdrawals and drops each log
  `[xrRazom][idspace] mirror …` and are counted. The count prints once per world
  entry beside the adopt-fallback count
  ([`xrr_mirror_map.cpp`](../../../src/xrGame/xrRazom/sync/xrr_mirror_map.cpp),
  `mirror claims last world entry: …`).

**The evicted occupant's CObject outlives the release** by a frame or two
*(rev 5)*. The kind=Npc set usually arrives in the same dispatch batch as the
eviction. `xrr_reconcile_offline_npc` refused any id with a `net_Find` hit, so
the set went to the inventory queue. The queue then resolved the lingering
object through `resolve_obj` (now a mirror id) and consumed the set against it,
so the set was lost.

One lookup now treats such an occupant as absent *(rev 6)*: `xrr_live_object(id)`
is `net_Find` minus an object that is destroy-flagged, whose id is
`xrr_release_in_flight`, or whose section differs from the server entity now at
the id. The section test covers an echo that lags past the two-frame window.
`getDestroy` alone misses the eviction frame, because it is set only when the
GE_DESTROY echo is processed. Users:

- `xrr_reconcile_offline_npc` and `XrrNpcInventoryQueue::drain`;
- `xrr_classify_holder`, so an `ITEM_SPAWN` for the new mirror in the eviction
  batch takes the offline branch, not the dying squatter's live one with its
  2 s defer;
- `xrr_tick_pending_item_props`.

`resolve_obj` and `xrr_resolve_host_id` are unchanged. The lookup is not
peer-gated. On the host, too, an object stops counting as live for the two frames
after a host-initiated release:
- `xrr_classify_holder` falls through to the server entity, which still exists while
  its children are destroyed;
- a host pending-props entry for an item the host releases in that window logs
  `EXPIRED` instead of applying to the dying object.

Single-player is unaffected: releases are tracked only in a session.

### 5.1b One id, one mirror

Two mirrors never share an id, and the host releases an id before re-minting it,
on the same ordered stream. So a mirror, corpse or avatar already on the entry's
id is either this entity (a re-online) or a leftover whose release this peer
missed. It is this entity when the section matches; anything else is stale.
Liveness is not part of the test: a host kill during the peer's load turns this
entity into a corpse under an `alive=1` entry (`NPC_DIED`,
[`xrr_rpc_alife.cpp:189`](../../../src/xrGame/xrRazom/net/xrr_rpc_alife.cpp:189)),
and §5.3's corpse branch must keep it. `register_mirror` and the drain's
registered branch share the test (`holds_entity`). Before this change the drain
treated any registered id as a re-online, so a stale leftover of another class
was re-onlined in place of the new NPC.

Avatars all share the section `xrr_avatar`, so for a `planner_state == 254`
entry the test also requires `dummies().peer_netid(id) == owner_netid`
*(rev 5)*. One limit remains: a peer that reconnects and is given its old id
again matches on both checks.

### 5.2 Call it at dispatch

Both dispatch cases call `register_mirror` for a non-dummy entry that is not
already this entity (§5.1b), when `g_pGameLevel`, `Level().Server` and the a-life
exist, then enqueue the entry as today. World-gated dispatch only guarantees the
a-life ([`xrr_net_rpc.cpp:862-863`](../../../src/xrGame/xrRazom/net/xrr_net_rpc.cpp:862)),
and without `Level().Server` the adopt probe refuses silently
([`xrr_mirror_map.cpp:76-77`](../../../src/xrGame/xrRazom/sync/xrr_mirror_map.cpp:76)),
which under §5.1a would read as a retry rather than a fault.
An entry not registered at dispatch falls through to §5.3, which registers it
itself. A `Drop` at dispatch is not enqueued *(rev 5)*.

**Newest entry wins** *(rev 5, widened in rev 6)*. `enqueue_spawn` first erases
any queued entry with the same host id, avatar or not, and only then registers.
So a `Drop` still clears the older entry, and an older NPC entry cannot tear down
a newer avatar for the same id. The registration moved into `enqueue_spawn`. Without
the erase, a stale pair loops forever:

1. Entry A (sA) registers at dispatch.
2. Entry B (sB) for the same id dispatches and tears A down.
3. The queue now holds [A, B]. Every drain frame A tears B down and B tears A
   down.
4. Each claim returns `Adopted`, so the 5 s bound never fires and the join load
   screen never releases.

`enqueue_spawn` is called only from the two dispatch cases, never from inside
the drain.

### 5.3 The drain onlines

The drain keeps its precache gate. Per entry, keyed on the host id, "registered"
meaning the §5.1b same-entity test (a stale occupant goes to `register_mirror`,
which tears it down):

- registered mirror → `reonline_mirror` (its teleport also overwrites any drift
  from the peer's offline a-life update during the hold, so it always runs,
  first online included);
- registered corpse → `can_switch_online(true)` only, no setup: a-life onlines
  it, and it comes up dead (`NPC_DIED` set health 0). A dead creature's
  `can_switch_offline()` is false, so `try_switch_online` onlines it at once,
  with no distance test — hence the corpse waits on `xrr_release_in_flight` too
  *(rev 5)*. Before this change the branch returned with nothing, which would
  leave a died-before-online mirror offline for good. Safe to leave to a-life:
  the offline `NPC_DIED` branch sets
  health without `on_death`, so `m_game_death_time` stays 0 and
  `CSE_ALifeMonsterAbstract::redundant()` never releases it
  ([`alife_monster_abstract.cpp:254-255`](../../../src/xrGame/alife_monster_abstract.cpp:254));
- unregistered → `register_mirror`; when it registers, the same online step;
  on a retry the entry stays for the next frame, on a terminal case it is dropped
  (§5.1a);
- any entry whose id is `xrr_release_in_flight` waits a frame before onlining
  (§5.1a);
- dummies → unchanged, except that the id goes through `claim_host_id` and the
  in-flight wait sits between the claim and `create_mirror_cse`.

**First onlines wait for `JOIN_BULK_COMPLETE`** *(rev 5)*. The precache gate is
the drain's only other hold, and precache can be over by the time the bulk
dispatches. The bulk is sent at `CLIENT_READY`, after the peer's level load. The
bulk handler's inline registrations can also overrun the 4 ms dispatch budget,
which pushes the sets that follow to later frames. Without a hold, the drain
onlines mirrors before their kind=Npc sets arrive, and those sets park again —
#89 for that NPC.

So while `xrr_world_entry().pending_world_sync() &&
!join_bulk_received()`, ids that have never been online wait. Avatars and
re-onlines are not held. "Never online" is a set in `MirrorRegistry`
(`m_never_onlined`):

- `register_mirror` inserts the id;
- the first online, `remove_client`, `move_to_dead` and `clear` erase it.

The same set picks the log line: `MirrorSpawn: host → client` for a first online,
`MirrorReOnline` + `mir_reon` for a re-online.

The hold cannot deadlock:

- **The load screen already waits on the same flag.** It is released by
  `world_sync_ready()` = `join_bulk_received() && !has_pending_spawns()`.
- **The flag never waits on a mirror.** `join_bulk_received` is set only by the
  `JOIN_BULK_COMPLETE` handler. The host sends that message after the join
  inventories ([`xrr_rpc_join.cpp:1115`](../../../src/xrGame/xrRazom/net/xrr_rpc_join.cpp:1115)),
  and the peer dispatches it in wire order with no gate on spawns.
- **Every world sync gets one.** Every `LOAD_LEVEL` branch that sets
  `pending_world_sync` ends in a `CLIENT_READY` and the host's
  `JOIN_BULK_COMPLETE`.

`has_pending_spawns()` keeps holding the join load screen until every entry has
drained ([`xrr_net_manager.cpp:1218`](../../../src/xrGame/xrRazom/net/xrr_net_manager.cpp:1218)).
Every wait is bounded:

- the claim retry: 5 s;
- the in-flight gate: 2 frames;
- the online budget: refills every frame;
- the first-online hold: ends at `JOIN_BULK_COMPLETE`.

### 5.4 Despawn edges drop the queued entry in every branch

`xrr_teardown_mirror` and `xrr_offline_mirror` call `queued_spawn_released` only
when the id is not a mirror yet ([`xrr_rpc_alife.cpp:44-56`](../../../src/xrGame/xrRazom/net/xrr_rpc_alife.cpp:44),
`:87-92`). With eager registration it already is, so a left-behind entry would
re-spawn a released mirror or re-online one the host offlined. Call it
unconditionally in both. This also closes the same leak today for a re-online
entry of a distance-offline mirror. Only these RPC handlers drop queued entries;
the drain-side teardown (§5.1a) never does.

In `xrr_offline_mirror` the drop sits after the `is_corpse` early return. For a
corpse, the queued entry is the only thing that flips `can_switch_online(true)`
back (§5.3), so dropping it would strand a never-onlined corpse offline. The
host never offlines a dead creature by distance, so that branch is defensive.

### 5.5 Cap onlines per frame

Today items spawn 2 NPCs per frame, because applying every set in one frame
exhausted the heap on a 33-stalker join (commit `1116abd47`,
[`xrr_npc_inventory.cpp:65-67`](../../../src/xrGame/xrRazom/mirror/xrr_npc_inventory.cpp:65)).
After the split, children come online inside `add_online`, so the drain would put
every NPC and its whole inventory on the client in one frame. The drain gets the
same kind of counter: at most N onlines per frame, the rest wait. Start N = 4 and
measure (§8).

As built (`MIRROR_ONLINES_PER_DRAIN`):

- Mirror onlines count against N. Corpses only flip a flag. Avatars are exempt:
  there is one per peer, and its entry sits behind every NPC of the bulk. With
  the cap, the first GAMMA join test spawned the host's avatar 6.3 s late, behind
  77 mirror onlines, and every `PLAYER_STATE` in that window was dropped
  (`no avatar`).
- Registration is never budget-gated. It creates no client object, and it is
  what keeps stream order.
- A budget wait never starts or advances the claim retry clock.

### 5.6 Keep `attached` for a mirror awaiting its first online

`reconcile_cse_items` and the offline-holder `ITEM_SPAWN` branch skip
`xrr_defer_item_props` because "no client object is coming". For a mirror
registered at dispatch one is coming, and `attached` is client-only — a CSE
cannot hold it. Without this, join sets lose the attach state they carry today
(step B of [`xrr_anim_prop_items.md`](../peer-authority/xrr_anim_prop_items.md)):
an NPC eating at join would hold nothing until its next edge.

Both sites defer the props, with the reconcile deadline, when the holder still
has a queued spawn entry (`MirrorRegistry::awaiting_online(id)`). Later
`ITEM_STATE` edges already merge into a pending entry
([`xrr_possession.cpp:1813`](../../../src/xrGame/xrRazom/sync/xrr_possession.cpp:1813)).
A distance-offline mirror is not awaiting and keeps today's behaviour, including
its known gap; deferring there too would expire an entry for every such child.
A second set before the online re-adopts released ids, which logs the capped
`ADOPT-OVER-RELEASED` diag ([`xrr_mirror_map.cpp:98-120`](../../../src/xrGame/xrRazom/sync/xrr_mirror_map.cpp:98)) —
expected noise, not a fault.

"Awaiting" also covers a host re-online edge for a mirror the host offlined: it
queues an entry, and a client object is coming. A mirror that went offline by
the peer's own distance switch has no entry and is unchanged.

As built *(rev 5)*:

- **One policy for a child's props**, `xrr_defer_child_props(item, snap, holder,
  holder_live)` *(rev 6)*:
  - awaiting holder → 120 s defer;
  - live holder → default defer;
  - otherwise → the snapshot is baked into the item's offline CSE and any older
    pending entry for the item is dropped; client-only fields are lost.

  Callers: `reconcile_cse_items`, and the ITEM_SPAWN offline, same-parent and
  after-move branches. The same-parent and after-move branches used to defer with
  the 2 s default, which loses `attached` for a holder that is still offline. For
  a plain distance-offline holder they now bake the CSE instead of a 2 s defer
  that only expired. Dropping the older entry stops it from replaying pre-fact
  state if the holder comes back online within its 120 s.
- **Pending props stay clean** (the dedupe is peer only).
  Every defer site follows its CSE.
  - A new defer updates the existing entry for the same item id in place and keeps
    the later deadline *(rev 6)*. Otherwise a second set leaves two entries, and a
    reconcile update lands on the older one while the tick applies the newer one
    last. A short defer must not cut a 120 s one for a holder that is still
    awaiting.
  - The tick drops an entry whose server entity is gone (the item was released,
    so nothing will come online). Otherwise every prop removed during the hold
    logged `pending item props EXPIRED` 120 s later, and counted as present to its
    holder's reconcile meanwhile.
- **The offline set id-matches** (`reconcile_cse_items`), as the live reconcile
  does. The host sends each NPC's join set twice, and both now reach the offline
  CSE; a release-all apply released and recreated every child on the second one
  (up to 774 per join in a long GAMMA run). A child named by id and section is kept
  and re-baked; only unnamed children are released and only missing entries
  spawned. The log reads `OFFLINE CSE apply id= kept= released= spawned=`. Offline
  boxes share the path.

### 5.7 Unchanged

No wire change, no protocol bump. The join sets stay — they now land on the CSE
in stream order. `XrrNpcInventoryQueue` stays for stock sets and for a set that
meets an online-but-not-yet-spawned mirror. The scheduled snapshot after a runtime
online edge stays ([`xrr_alife_send.cpp:350-361`](../../../src/xrGame/xrRazom/sync/xrr_alife_send.cpp:350)):
it is captured at send time, so everything behind it on the stream is newer. The
NPC weapon arm needs nothing: NPC mirrors never spawn a weapon before the 6 s
deadline and check `held` first ([`xrr_mirror_weapon.cpp:331-345`](../../../src/xrGame/xrRazom/mirror/xrr_mirror_weapon.cpp:331));
re-online already exercises children arriving with the NPC.

## 6. What remains open

- **Mid-spawn window.** A set reaching a mirror whose CSE is online but whose
  CObject is still in the net queue parks, as today. Frames, not seconds, and
  mostly the runtime edge.
- **Earlier probe.** The adopt moves from after precache to dispatch, so
  §5.1a evicts whatever holds the id then, instead of whatever is left after
  precache. Under the host-wins rule that is the intended result; the gates count
  evictions so a systematic collision source shows up.
- **Item adopts still mint.** `reconcile_set`, `reconcile_cse_items` and
  `ITEM_SPAWN` keep a fresh mint on adopt refusal
  ([`xrr_container_sync.cpp:631-633`](../../../src/xrGame/xrRazom/sync/xrr_container_sync.cpp:631)).
  The same rule applies there; it is a separate change.
- **Host-named occupants.** World-seed statics and items parented to a mirror or
  avatar fall in the "any other entity" row and would be evicted silently,
  although such a collision signals the same id-space break as the own-actor row.
  Routing them to the loud-error class is cheap; no live case found.
- **Avatar drop.** A dropped avatar entry leaves `m_deferred_equipped[netid]`
  until `clear()`. Minor.
- **A set for an NPC that died before its first online still parks.**
  `xrr_reconcile_offline_npc` requires `is_mirror`, which is false for a corpse.
  *(rev 5)* The host's kind=Corpse broadcast, 250 ms after the death, can also
  arrive before a-life onlines the corpse and be dropped (`not found`). Opening
  the corpse re-requests its contents, so loot is right at open. Watch at gate 4.
- **One heavy dispatch frame on a dense join** *(rev 5)*. Every join set now
  lands on its CSE at dispatch with no per-frame throttle. That allocates only
  server entities, but it is on the order of 1000 creations in one frame. Watch
  at gate 3, beside N.
- **`EXPIRED` noise for a mirror the host offlines mid-join** *(rev 5)*. Its
  children's deferred props expire after 120 s with an error line each. This is
  harmless and accepted.

## 7. Relation to the CSE-blob design

Independent and complementary. The blob refactor fixes the baseline's fields
(rank, reputation, money, spec-char divergence); this fixes ordering. After the
split, the blob refactor changes only the body of `register_mirror`. The
children extension proposed in #89 is not needed and is dropped.

## 8. Verify, then gates

Code reading before building — **done, all three pass**:

1. **`is_mirror` / `is_mirror_or_corpse` / `resolve_obj` consumers.** Engine
   sites run on `this`, a live object. Every xrRazom site either null-checks
   `net_Find` / `resolve_obj`, works on the CSE, or only reads id-keyed maps;
   the Lua ones (`xrr_net_client.script:314,333,812`,
   `xrr_patch_client.script:702`) nil-check or run on a live object. One gain:
   `xrr_handle_npc_community_change` returns early for an id that is not a mirror
   ([`xrr_relation_sync.cpp:669`](../../../src/xrGame/xrRazom/sync/xrr_relation_sync.cpp:669)),
   so today a community change during the queue window is lost and the mirror
   spawns with the queued entry's stale community. Registered at dispatch, the
   change lands on the CSE.
2. **Teardown.** `register_mirror` sets `flCanSave = FALSE` in the same call, so
   a never-onlined mirror is equivalent to a distance-offline one. A cross-level
   transition is vanilla `change_level`: save, `unload()`, reload from the save
   ([`alife_update_manager.cpp:274-276`](../../../src/xrGame/alife_update_manager.cpp:274)),
   and the registry save skips `!can_save()` objects
   ([`alife_object_registry.cpp:74`](../../../src/xrGame/alife_object_registry.cpp:74)).
   A same-level reload or save load disconnects and rebuilds the world
   ([`xrr_rpc_join.cpp:596-627`](../../../src/xrGame/xrRazom/net/xrr_rpc_join.cpp:596)).
   `begin_level_teardown` clears `m_pending_spawns` and `on_level_objects_removed`
   clears the registrations
   ([`xrr_net_level_change.cpp:358-377`](../../../src/xrGame/xrRazom/net/xrr_net_level_change.cpp:358)).
3. **Join ordering.** On `CLIENT_READY` the host grants the lease, runs Phase B
   (`static_live_set` first, then `world_items`, `explosives_auth`,
   `destroyed_objects` + released statics), and only then calls `OnClientReady`,
   which emits the online bulk and the inventories
   ([`xrr_player_manager.cpp:104-135`](../../../src/xrGame/xrRazom/player/xrr_player_manager.cpp:104),
   [`xrr_rpc_join.cpp:1041-1100`](../../../src/xrGame/xrRazom/net/xrr_rpc_join.cpp:1041)).
   `STATIC_LIVE_SET` is even dispatched early, as join-flow, once the a-life
   exists ([`xrr_net_rpc.cpp:849-850`](../../../src/xrGame/xrRazom/net/xrr_net_rpc.cpp:849)),
   and the rest keep FIFO order. So every id-freeing sweep has run before the bulk
   dispatches; nothing frees an id between dispatch and the old drain point. A
   dispatch-time adopt sees the occupancy a drain-time one does, and gate 7's
   eviction count should match today's adopt-fallback count. Seed retries hold
   host ids of seed fixtures, never an NPC's. The world seed already runs the
   §5.1a pattern — section match is present, otherwise `xrr_release_squatter` and
   retry, give up loudly after a bound
   ([`xrr_world_seed.cpp:414-431`](../../../src/xrGame/xrRazom/sync/xrr_world_seed.cpp:414),
   `:643-651`) — so the mirror retry reuses that shape.

Stream order holds: the transport uses no GNS lanes, so bulk, sets and item
facts share one reliable FIFO per connection.

Gates (host + 1 peer):

1. GAMMA join with an NPC eating: prop shows at join; host finishes eating, prop
   goes away and stays gone. No `refused` ItemState for that NPC's items.
2. Item created on an NPC during the join window survives (no `surplus release …
   not-in-host-set` for it).
3. Dense join (30+ stalkers, the 1116abd47 scenario): no heap failure; join time
   not visibly worse. Tune N.
4. NPC killed by the host during the peer's load: corpse appears, lootable.
5. Host offlines an NPC during the peer's load: it does not appear on the peer.
6. Runtime online edge: NPC walks into range armed, inventory correct.
7. No `minting identity-less` line and no `WORLD-BUILD DIVERGENT` alarm from a
   mirror spawn; squatter evictions, stale-mirror teardowns, pool withdrawals and
   dropped entries logged and counted; no join stuck on a retrying entry.

Log anchors:

- Every mirror id event is a `[xrRazom][idspace] mirror …` line.
- The `mirror claims last world entry: …` count prints at the start of the
  *next* world entry, so a session's last entry never prints one.
- First onlines log `MirrorSpawn: host=… → client=…`, re-onlines
  `MirrorReOnline`.
- Every eviction also logs `ADOPT-OVER-RELEASED` (capped). That is expected.
