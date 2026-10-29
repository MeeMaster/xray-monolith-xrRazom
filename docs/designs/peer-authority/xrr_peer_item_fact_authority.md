# Peer item-fact authority — plan

**Status:** all of it committed on `fix/peer-follows-host-item-facts` (`fcea9c396`,
`040505979`) after one GAMMA host + peer session: G1, G6, G8, G10, G11, G13 pass on the
log, G12 never triggered, G7's "open the corpse later" half was blocked by the corpse
gate below. Two additions beyond the text: a newer ITEM_MOVE for an id supersedes its
parked entry, and a destination holder whose own spawn is in flight defers the same way
the copy does. **Follow-ups found by that session, uncommitted, untested:** the peer's
online gate admitted only live mirrors, so a corpse the peer had offlined by distance
never came back (`xrr_peer_blocks_online` now takes corpses too), and `NPC_DIED` now
carries the resting spot so an offline corpse CSE onlines where the NPC fell rather than
where the peer last had it — proto 104. Rewritten 2026-09-14 after the refusal census (triage §3) and the decision
that the goal is an id-perfect peer, not a peer that detects divergence; design-reviewed
the same day (in-flight spawns, the `entity_Destroy` step, the peer death-eject queue —
§4).
**Evidence:** [`docs/item_fact_authority_triage_2026-09-14.md`](../../audits/item_fact_authority_triage_2026-09-14.md).
**Classification:** general gap — a class of host fact the peer drops. Fixed in xrRazom
proper. **No wire change**; `XRR_PROTOCOL_VERSION` stays 103.

## The through-line

Under shared ids the host is the sole authority on whether an entity exists and where it
sits, and the peer's copy is meant to be id-perfect: every id the host holds, the peer
holds, with the same section under the same parent. Every host fact must therefore land
here, live or not. Today three of them do not:

- ITEM_REMOVE was second-guessed from the peer's laggier view (step 1, done).
- ITEM_MOVE refuses any copy with no live object (step 2 for the already-true ones, step 4
  for the real ones).
- Parented ITEM_SPAWN resolves an offline holder only when it is a box (step 3).

The consequence of a dropped fact is never local. A move the peer drops leaves its copy
under a parent the host has left, and another player's avatar mirror short one item for
the rest of the session — other avatars' inventories reach a peer only through the join
bulk (`xrr_send_join_player_items`) plus deltas; nothing resyncs them. The copy then
squats an id the host will recycle, which is the collision class of triage §2.

## 1. ITEM_REMOVE — done (`fcea9c396`)

`xrr_handle_item_remove` classified the holder before obeying: avatar mirror or
box/corpse only, and never our own actor for a plain `DESTROY`.

Both halves removed. The host emits a parented removal only for a holder it already sees
as a container, so emission is where a removal is decided against, and it decides from
the authoritative view. The own-actor half protected nothing — refusing does not keep the
item, the host's record is already gone; it only leaves a ghost holding a live id.
`reason` is now descriptive: `CONSUME` keeps a host-side job (it is the only cause that
also drops the item from the avatar's recorded gear), not a receiver permission.

Residual by design: a removal naming a non-item locally is logged as a warning and kept —
the host can only ever remove items, so that is a live divergence, not a routine refusal.

Follow-up, unwritten: drop the mirror registry's tracked-weapon binding before the
release — `mgr->mirrors().forget_weapon_item(host_item_id)` ahead of
`xrr_release_entity`, the duty `xrr_move_item` already performs (`sync/xrr_possession.cpp:577`).
The binding is id-keyed and resolves "only that exact object", so a recycled id would bind
a different entity and the mirror's teardown (`release_weapon`) would release whatever
sits at that number. The death race step 1 fixes is exactly the case: a corpse weapon the
host's loot script destroys while this peer's mirror still holds it live. The engine's own
best-item cache is already covered (§8).

## 2. ITEM_MOVE — the no-op test moves ahead of the liveness check

### What the refusals were

The 166 `not a live inventory item` refusals were first read as "ITEM_MOVE has no offline
path". The census in triage §3 says otherwise. All 166 sit inside an NPC-death or peer-take
cluster on an *online* corpse; 100 are followed in the same world entry by a clean move of
the same id out of that corpse; 24 name stale copies the old ITEM_REMOVE code left in an
earlier entry (step 1's class); the 11-item stash burst names offline box copies already at
the stated parent. None is a distance-offline shared item whose parent differs from the
wire.

The mechanism is ordering inside the verb. The liveness check
(`sync/xrr_possession.cpp:366`, `!itm || obj->getDestroy()`) runs before the destination
resolve (`:421`) and the `cur_parent == want_parent` no-op test (`:456`), which reads the
CSE and needs no object. A host re-parent that lands while the peer's spawn of the same
item is still materialising — death loot is `alife_create_item` into the corpse and rides
ITEM_SPAWN, the engine's eject-and-re-attach rides ITEM_MOVE a frame or two behind — is
already true here and is logged as a refusal instead of a no-op. Same for a box copy the
offline-box arm placed at the right parent.

### Change

Resolve the destination and run the no-op test before the liveness check. What is still
refused after that is a genuine "no live object and the parent differs", which step 4 then
lands. The refusal line, for the cases step 4 leaves refused, says which: `getDestroy()`
(mid-destroy), an in-flight spawn that never landed, or no holder CSE at all, plus the CSE
parent.

The reorder also moves the no-op verdict ahead of the section cross-check and the torch
check. Nothing is lost: both need the CObject, so neither could run on a CSE-only copy
anyway. What stays ahead of it is unchanged — the item-class guard on the server entity and
the own-actor source gate. The `CanTakeItem` pre-check takes the live item and stays inside
the live-destination arm.

## 3. Parented ITEM_SPAWN resolves into any offline holder

`spawn_item_into_parent` (`sync/xrr_world_items.cpp:1724`) resolves an offline parent only
when it is a `CSE_ALifeInventoryBox` (`:1735-1741`); any other CSE-only parent parks the
fact for `PARENTED_SPAWN_TTL_MS` = 60 s and drops it. The spawn under it is class-agnostic:
`xrr_spawn_item_with_snapshot`'s offline branch (`sync/xrr_container_sync.cpp:645`) is
`alife->spawn_item(section, pos, lvid, gvid, parent_id, …)` for whatever parent id it is
given. Only the gate is box-shaped.

The scenario that motivates it: an NPC dies outside this peer's bubble (its mirror is
engine-offline here — CObject gone, CSE kept, `mirror/xrr_mirror_spawn.cpp:258-267`), the
host's `death_manager` creates loot into the corpse, the host sends parented ITEM_SPAWNs
(the corpse is live there, so `:1128-1132` emits). Here they park and die. The peer holds
none of that loot until it opens the corpse itself, and a take by another player in the
meantime is a move of an id this peer has no entity for — silently "nothing to move".

Change: the offline arm accepts any offline CSE holder — `CSE_ALifeDynamicObject` with
`!m_bOnline` that is a `CSE_ALifeInventoryBox` or a `CSE_ALifeCreatureAbstract`, the CSE
counterparts of the `CInventoryBox` / `CEntityAlive` test the live arm's
`resolve_fact_parent` runs (`:1696`) — with the same `flCanSave = FALSE`, the same
`apply_se_data_to_cse`, no deferred props. The host-side emit gate stays as it is: it
already covers "live on the host, offline here", which is the whole class.

## 4. ITEM_MOVE lands in every cell

### Why every cell

A move the peer cannot apply has no repair path (see the through-line). The design before
this rewrite refused both online-boundary crossings on a "double-add hazard" that does not
exist: the `children.push_back` in `Process_spawn` (`src/xrGame/xrServer_process_spawn.cpp:147`)
sits inside `if (!tpExistedEntity)` (`:137`), so an entity already in a-life is never
pushed twice. Vanilla itself never onlines an attached item on its own —
`CALifeSwitchManager::try_switch_online` returns for anything with a parent
(`src/xrGame/alife_switch_manager.cpp:175`) — so the boundary cells borrow the per-child
step vanilla runs when a holder comes online, rather than a primitive that does not exist.

### Transition matrix

Three states of a copy, keyed on the server entity's `m_bOnline`, not on whether a
CObject can be found:

- `live` — `m_bOnline`, has a CObject, `!getDestroy()`.
- `in flight` — `m_bOnline`, no CObject. A peer-side `Process_spawn` hands the M_SPAWN to
  the local client through the net queue (`src/xrGame/xrServer.cpp:802` →
  `Level().OnMessage`), and the CObject is created a frame later in `ProcessGameEvents`
  (`src/xrGame/Level.cpp:859`). Triage §3 says this is the bulk of the 166: the parented
  ITEM_SPAWN's object is still materialising when the move lands. The no-op test (step 2)
  already absorbs the equal-parent case; the rest **defer** (below), never act — an
  arm that treats this state as `CSE` re-runs `Process_spawn` on an entity whose first
  M_SPAWN is still queued and lands two CObjects at one id, and the registry rows would
  detach/attach an online entity whose bucket `add` skips
  (`src/xrGame/alife_graph_registry.cpp:190`).
- `CSE` — `!m_bOnline`. Server entity only, by the engine's own definition of offline.

| item copy here | destination here | arm |
| --- | --- | --- |
| live | live | existing event arm, unchanged |
| in flight | any (parent differs) | **defer**: the verb returns a distinct in-flight verdict and the reader parks the wire fields, re-running the verb each tick from `xrr_world_items_update` for at most `XRR_CREATION_PARENT_WAIT_FRAMES` (120, the host's own "not online yet is not offline" window at `sync/xrr_world_items.cpp:1121`). On landing it takes whichever row is then true. Past the window it is refused with a warning line: an online entity with no CObject after two seconds is a divergence, not a wait. The reader has no retry queue today (`:1880` says so for the host-actor sentinel); this adds one, shaped like `s_pending_parented` |
| CSE | CSE holder | `graph().detach(old, item, old->m_tGraphID)` if parented, then `graph().attach(new, item, item->m_tGraphID)` — `src/xrGame/alife_graph_registry.cpp:124`, `:143`, `alife_query = true`. The live vanilla users of that pair: `add_offline` attaches a holder's children on the way offline (`alife_trader_abstract.cpp:277`), `unregister_object` detaches on release (`alife_simulator_base2.cpp:64`) |
| CSE | world | `detach` with the **destination** gvid, then write the wire `o_Position`/`m_tNodeID`/`m_tGraphID` **after** the call (ordering below); a free-standing CSE just takes the coordinates |
| CSE | live holder | `attach`, then the per-child online step a holder runs for each child when it onlines (`add_online_impl`, `src/xrGame/alife_trader_abstract.cpp:189-213`). That step is `s_flags |= M_SPAWN_UPDATE`, **`server().entity_Destroy(child)`**, `o_Position`/`m_tNodeID` from the holder, `Process_spawn(P, clientID, FALSE, child)`, clear the flag, `m_bOnline = true`. The `entity_Destroy` is not optional: an offline id stays reserved (`remove_online` re-takes it, `alife_switch_manager.cpp:98`; `spawn_item` reserves at creation), `entity_Destroy` frees it (`xrServer.cpp:873`) and `Process_spawn` re-takes it (`xrServer_process_spawn.cpp:117`) — reserving a taken id is an `R_ASSERT` (`xrServer.h:207`). So the arm does not transcribe the loop body: the body is factored out of `add_online_impl` into one engine free function, `alife_add_online_child(holder, child)` or similar, which the vanilla loop calls unchanged — behaviour-preserving, no guard — and the arm calls the same function. One source of truth for "a child comes online under a live holder". The CObject spawns already parented, the way every NPC's gear appears when the NPC onlines |
| live | CSE holder | the engine detach the online arm already sends (`GE_OWNERSHIP_REJECT`, or the `GE_TRADE_SELL` half), which leaves a free-standing live item; then `item->switch_offline()` (`src/xrGame/alife_dynamic_object.cpp:66` → `remove_online`: `Perform_destroy` + `add_offline`, the id kept by `PerformIDgen(object_id)`); then `attach` to the holder |
| live | world | the existing world arm, unchanged. No `switch_offline()`: a dropped item stays online until the switch manager offlines it by distance (`alife_dynamic_object.cpp:204`), and the host's own OFFLINE removal (`ITEM_REMOVE` reason `OFFLINE`, "peer keeps entity AND id") already carries that state when it happens |
| `getDestroy()` | any | **refuse**, warning line. With the peer death-eject queue retired (below) the only destroys left on a peer are xrRazom's own host-stated releases, and the host does not move what it has destroyed — so a hit here is a live divergence, expected at zero (G11) |
| any | no holder CSE here | **refuse**, own log line — the peer never met this holder; not expected on a shared level |

Ordering for the world rows: `CALifeGraphRegistry::detach` buckets the item under the gvid
it is passed, then `CSE_ALifeDynamicObject::detach` copies the *holder's* position, node
and graph id onto the item (`alife_trader_abstract.cpp:134`). Pass the destination gvid
and re-set `m_tGraphID` afterwards, or detach with the holder's gvid and `change()` to the
destination; writing the wire coordinates before the call loses them, and leaving the
bucket and the field apart mis-files the item for the next `remove`.

Ordering for the registry rows: detach before attach, always. `attach` calls
`remove(item, gvid)`, which expects a bucket entry; `detach` is what puts one there. Vanilla
keeps the same order — `add_offline` adds the child to the bucket first
(`alife_trader_abstract.cpp:276`) precisely so the attach's `remove` finds it. The registry
`remove` on a missing entry is a `THROW2`, a no-op in Release; a DEBUG build stops.

### Retired: the peer death-eject destroy queue

The peer branch of `xrr_on_world_item_reject` enqueues every non-actor reject
(`sync/xrr_world_items.cpp:900`), and the drain releases whatever is still free-standing a
frame later (`:500`). Its comment — "local NPC-death drops duplicate the host's ITEM_SPAWN"
— predates shared ids. They do not duplicate: a mirror's ejected weapon *is* the host's
entity at the host's id, and the host's next fact about it (ITEM_SPAWN world → the
world-link arm's "present + free-standing → identity link"; ITEM_MOVE into the corpse or
the looter) lands on the peer's own ejected copy. Releasing it first is what puts that
id mid-destroy or free when the fact arrives — a move to a looter within the frame is
then "nothing at that id", and by the through-line the looter's avatar mirror is short
one weapon for the session. The `getDestroy()` cell of the matrix was that queue's
product. The `ours` entries never did work: an xrRazom-initiated release is gone before
the drain reads it (`kept (entity gone)`).

So the queue goes, with its exemption (`xrr_exempt_peer_destroy`, which existed only to
keep the verb's own detaches out of it) and its census. The peer leaves its ejected copies
where the engine put them and lets the host's facts move them — the id-perfect rule
applied to the peer's own death eject.

What the queue also swept, and no longer will: a free-standing item a mirror's *own*
locally-running AI drops (a bolt, a weapon change from `CAI_Stalker::Think` after a corpse's
brain re-enables). Those are peer-only ground items the host never had. They are a
mirror-runs-AI-locally problem the queue was hiding, not solving; G13 measures them.

### Constraints

- Stays inside `xrr_move_item`: the verb is the only parent-writing path, and a sibling
  function would break that. The arms split after the destination resolve and the no-op
  test (step 2), on the `m_bOnline` / CObject state of each end. The in-flight deferral
  lives in the reader, which only re-asks the verb; it writes nothing itself.
- Holder classes: `attach`/`detach` assert on a non-alife holder
  (`R_ASSERT2(!alife_query || dynamic_object, …)`), and the engine's NPC bolt is a real
  server entity with no registry row — a bolt is never a CSE-arm source or destination.
- The one engine-file change is the factoring of `add_online_impl`'s loop body into a
  free function the loop still calls. Byte-for-byte the same behaviour in vanilla, so it
  carries no `xrr_` guard; it is the mechanism the CSE → live row calls.
- `forget_weapon_item` on every arm, as the online arm does (`:577`).
- The post-hoc `se_abs->ID_Parent != want_parent` verify applies to every arm.
- `flCanSave = FALSE` on every destination but our own actor, same rule as the online arm.
  A CSE-only copy can never be bound for our own actor: the peer takes only from live
  containers, so `DEST_SELF` always meets a live source.
- Peer-only, session-gated, host ids throughout — unchanged.

## 5. Dropped: a section on ITEM_MOVE

An earlier revision carried the item's section on every move so the verb could refuse a
stale copy at a recycled id (the triage §1 sigaret). Dropped: the goal is an id-perfect
peer, and a section on the wire spends bandwidth diagnosing divergence rather than
removing it. Step 1 removed the producer of that stale copy; ITEM_SPAWN and the host's
container-take already alarm on a collision at the same id; and with steps 3–4 landing
every fact, a copy at a recycled id has no path left to arise. No proto bump.

## 6. Rejected: narrowing the host creation gate

`drain_pending_creations` drops item creations whose parent is a live NPC
(`sync/xrr_world_items.cpp:1130-1140`), 4..74 per world entry, 522 session-wide. The drop
is disjoint from the restock exclusion, which is checked and `continue`d one branch earlier
(`:1110`), so the "a fact stream over a wholesale replacement reopens ADOPT-OVER-RELEASED"
reasoning does not cover it.

Not narrowed anyway:

- The other half of its comment is load-bearing. An unresolvable parent parks the fact for
  `PARENTED_SPAWN_TTL_MS` = 60 s with a per-tick retry (`:157`). Emitting for every live
  NPC parks a fact for every NPC the peer does not mirror, and the host has no cheap "does
  this peer mirror N" predicate — there is no NPC-spawn message, mirrors are born from the
  `ALIFE_NPC_STATE_BULK` stream, so the only record is the per-(entity, peer) baseline map
  inside `XrrAiBroadcast`.
- It removes no divergence. If the peer's id is free, not knowing costs nothing — the later
  move finds nothing and the snapshot adopts cleanly. If the id is occupied, the damage was
  done by whatever occupied it.

The one variant still worth arguing for, unclaimed: emit a creation when the peer is
*currently holding that NPC's inventory* (open trade window). That is a live-freshness fix,
not an id fix.

## 7. Gates

Build and deploy host + one peer (`build_gamma.ps1`), then. Every gate also holds
`id fallback(s)` / `minting identity-less` at zero.

- **G1** (step 1) — Kill a GAMMA trader with stock (Dark Valley mechanic 21363 is the
  exemplar), loot its corpse and the corpses beside it. Peer log: zero
  `parented copy left to its owning channel`, zero `id collision, dropped`.
- **G2** (step 1) — Peer takes a crafting material from a box while the host consumes the
  same item server-side. Peer releases its copy; no ghost at that id afterwards.
- **G3** (step 1) — Quest turn-in consuming an item held by the peer. Still works, still
  logged as `CONSUME`, and the item does not return after a reload (the gear-bundle drop).
- **G4** (step 1) — Peer's own inventory is not silently emptied by anything during a
  normal session; `ItemRemove ... (OUR OWN inventory — host-stated)` lines correspond to
  real events.
- **G5** (step 1 follow-up) — A corpse weapon the host destroys while this peer's mirror
  still holds it: `forget_weapon_item` logs the binding drop before the release, and the
  later mirror teardown releases nothing at a recycled id.
- **G6** (step 2) — Kill several NPCs near the peer and loot the corpses. The death
  re-parents read `already parented … no-op` or apply; no `not a live inventory item`
  line at all in that cluster.
- **G7** (step 3) — Host kills an NPC well outside the peer's bubble. Peer log: one
  `ItemSpawn(parent) … -> OFFLINE holder` per loot item; when the peer later opens the
  corpse the snapshot reconciles `kept=N spawned=0`.
- **G8** (step 4, CSE → live) — Same setup, host takes one item from that corpse before
  the peer arrives. Peer log: the move lands on the CSE → live arm into the host-actor
  mirror; opening the corpse later releases no surplus at that id; the mirror's inventory
  matches the host's.
- **G9** (step 4, live → CSE) — Host stashes an item into a box far from the peer. Peer
  log: the move lands on the live → CSE arm; the host-actor mirror loses it now, and
  opening the box later reconciles `kept` for that id.
- **G10** (step 4, CSE → CSE / world) — An NPC dies far from the peer with adopted gear:
  weapons re-parent to the world and the rest into the corpse on the CSE arms; the peer
  walks over and finds both where the host has them.
- **G11** (step 4) — The refusal lines that remain (`getDestroy()`, in-flight expired, no
  holder CSE): expected zero in a normal session; any hit is logged with the CSE parent and
  investigated as a divergence, not tallied.
- **G12** (step 4, in flight) — Kill an NPC beside the peer and have the host loot the
  corpse the instant it drops. Peer log: the take's move parks (`in flight … deferred`),
  lands a frame or two later on the live → live arm, and the host-actor mirror holds the
  item; no second CObject at that id (no `net_Spawn` collision, no `id collision, dropped`).
- **G13** (retired queue) — Same NPC deaths near the peer. Peer log: no
  `peer-destroy ENQUEUE` / `DRAIN` lines exist any more; the ejected weapons are moved or
  identity-linked by the host's facts, and the `worlditem-link census` shows no growth in
  `free_standing` items the host does not also hold. Any peer-only ground item after a
  mirror death is the mirror-AI drop class named in §4, recorded for its own follow-up.

### Review round of PR 70 — gates not yet run

The review fixes (a dead peer avatar refused as a `CONTAINER_MUTATE` container, `link_existing_copy`
before the verb, `children` pre-checks before the release-active asserts, the pin as a host fact)
are check-cpp clean. Only the pin was confirmed by a tester (Hideout Furniture showcase guns).

- A peer loots in place on a dead peer's corpse (unload and repair inside it).
- A host-pinned item spawns pinned on the peer: a planted mine, any `fixed` world item.
- An `ITEM_SPAWN` link refusal leaves the peer's copy untouched.
- An NPC dies with both machines watching: the ejected item lands at the host's spot on the peer.

**The pin is a host fact.** `xrr_on_item_shell_frozen` raises `ITEM_STATE` `INV_F_FIXED`, and
the peer pins the item from its post-spawn drain on the first tick that has a physics shell
(`sync/xrr_item_facts_peer.cpp`). A pin at the `net_Spawn` seam cannot work: `CPhysicItem`
builds the shell after `inherited::net_Spawn`, and a mod's `freeze_item` runs later still, so the
spawn's `fixed` byte is 0 for every script-frozen item. Arming the mod's own freeze from Lua on
the peer is ruled out: the pin is host state, not mod work. A pinned item also skips the spawn's
+0.15 anti-sink lift, or it floats 15 cm high.

Not settled: an earlier pin at the `net_Spawn` seam was reported to work, although the engine
order above says the shell cannot exist there for a fresh inventory-item spawn.

Skipped by choice in that round: a `PEER_LIVE` timeout when the restore bundle misses the inject
seam (its trigger is not derivable); a latched restore for a dead actor (needs an in-game revive
path); `RETIRE` inside the gear-in-flight window (any local fix trades the destruction for a
different divergence); the id-keyed pending-creations swallow (pre-existing); a live/ready stage
enum (touches join semantics).

## 8. Risks

- Step 1 lets a host removal reach a mirror NPC's live inventory, including its active
  weapon. The known CTD on that path — a dangling best-item cache — is already guarded
  unconditionally in `CAI_Stalker::OnItemDrop`
  (`src/xrGame/ai/stalker/ai_stalker_fire.cpp:463`).
- Step 1 also lets a host removal reach a weapon the mirror registry tracks by id. Without
  the `forget_weapon_item` follow-up the binding dangles and the mirror's teardown releases
  a recycled id — the wrongful-destroy class of `engine-deferred-id-keyed-queues`.
- Step 1 also lets a host removal reach the peer's own inventory. That is the intent, and
  the peer's own release reports back up through `xrr_on_alife_actor_item_release`
  (`net/xrr_item_intent_send.cpp:777`), so the host's gear bundle self-corrects. A host-side
  bug that destroys a peer's gear now deletes the player's item rather than leaving a ghost
  — visible instead of silent, which is the trade taken.
- Step 2's reorder runs the destination resolve on a copy with no live object. The resolve
  reads only ids and `Level().CurrentEntity()`; nothing in it touches the missing object.
- Step 3 gives the peer a CSE for every loot item on every corpse the host kills on the
  level, whether or not this peer ever goes there. That is what the host holds; the cost
  is entities, not bandwidth — the spawns were already sent and parked.
- Step 4 writes a-life registry state and runs `Process_spawn` / `Perform_destroy` on the
  peer outside the engine's own switch walk. Every call is one vanilla makes on the same
  kind of entity; the peer reaches them in a situation vanilla never does (a re-parent
  dictated from outside). G8–G10 and G12 are the gates that matter; the state definitions
  and the two ordering notes in §4 are where an implementation goes wrong first.
- Retiring the peer death-eject queue removes a sweep, not only a guard. Items a mirror's
  own local AI drops (the `Think`-after-`move_to_dead` class the queue's header names)
  become visible peer-only ground items instead of vanishing a frame later. That is the
  honest state of the mirror-runs-AI-locally gap; G13 counts it, and it gets its own
  follow-up rather than a new sweep.
