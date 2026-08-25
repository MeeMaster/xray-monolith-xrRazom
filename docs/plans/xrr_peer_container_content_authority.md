# Peer container contents — from pull-on-open to a seeded content model

Status: **investigation seed, no design yet.** Split out of
[xrr_peer_nearby_stash_reads](xrr_peer_nearby_stash_reads.md) (whose root cause B
§3 is the diagnosis of the triggering symptom): the verdict there was that
another prefetch layer on top of pull-on-open would be the fourth hand-rolled
instance of the same workaround, and the contents question deserves an
architecture re-imagining instead. Everything below marked *verified* is
code-read against the tree on 2026-08-25; nothing has runtime evidence.

## 1. The problem

A peer's copy of a container holds children only as of its last
`CONTAINER_OPEN` → `CONTAINER_SNAPSHOT` round trip
(`xrr_container_sync.cpp:1940`). A box the peer never opened reads empty; one it
has opened reads as of the last solicit. Vanilla has no such state — an online
box's children are simply online objects. Every consumer that reads a box
*without* opening it has needed a hand-rolled solicit + delay:

- `xrr_patch_hideout_furniture.script` — solicit + 0.1 s `CreateTimeEvent`
  before `OpenWorkshop`;
- `xrr_patch_common.script` — arena gear-box solicit + 3 s retry;
- Craft From Stashes (471) and the other nearby-stash readers — the third
  instance, unhandled.

## 2. Directions to evaluate

Replace open-triggered pull with a **seeded** content model — seed a box's
children, let the existing fact stream keep them current — and **retire
pull-on-open for `kind=box`** — two mechanisms doing the same job is
the smell the repo keeps unwinding. Corpse and NPC kinds stay open-driven:
their open genuinely differs (deferred corpse loot generation, `NPC_LOCK`-gated
trader stock prep — see the `CONTAINER_OPEN` enum comment).

The reason seeding may be *sufficient*, not just fresher (all
verified):

- **The fact channel already broadcasts every ownership-seam mutation to every
  peer.** `ITEM_MOVE` goes host → all, sender-excluded
  (`xrr_world_items.cpp:918`); `ITEM_SPAWN` / `ITEM_REMOVE` likewise. When
  another player takes from a box, everyone is told.
- **Facts about unheld children drop safely.** A peer that never seeded the box
  has no local entity at that id; `xrr_move_item` logs "no server entity" and
  returns false (`xrr_possession.cpp:358`) — no mint (`ITEM_MOVE` carries no
  snapshot to mint from, by design), no crash, fact discarded.
- **`CONTAINER_SNAPSHOT` is a destructive set reconcile** — spawn-before-destroy,
  surplus-release on the FINAL chunk — so one snapshot repairs any accumulated
  divergence wholesale.

Put together: **seed a box and the existing fact stream keeps it current** —
effective push-on-change for seeded containers, with no new per-mutation wire.
Today the seeding event is the open; what the investigation must pick is the
replacement seeding event. Three candidates:

- **A — peer-evaluated proximity solicit.** The peer solicits when a candidate
  box enters range: the existing `CONTAINER_OPEN` → `CONTAINER_SNAPSHOT` wire
  with only the *trigger* moved — no new message, host serve path unchanged.
  The spatial scan, budget and anchor questions (§4.2, §4.5) are peer-side.
- **B — host-evaluated proximity push.** The host ranges each avatar (whose
  positions it already holds) against the candidate set and pushes
  `CONTAINER_SNAPSHOT` unsolicited. One provider: no solicit overlap or TTL
  races, one loot roll serves every player identically, and the peer needs no
  new logic — the snapshot receive path already set-reconciles. `CONTAINER_OPEN`
  becomes corpse/NPC-only.
- **C — join-time bulk seed.** Phase A ships box contents wholesale;
  session-created boxes are already announced to everyone by the creation seams
  (`xrr_world_items.cpp:711`). No spatial machinery at all — §4.2 and §4.5
  vanish — at the price of join payload on a mature save and an all-at-join
  treasure roll (strictly worse than §4.3's per-approach version). A hybrid is
  worth weighing: join-seed registry-known non-treasure boxes, proximity for
  the rest.

## 3. Established facts (verified 2026-08-25)

- **There is no join-time container content sync.** `JOIN_ENTITIES_BULK` ships
  only `(id, kind, looted-flag)` harvested from `se_save_var`
  `*_loot_dropped` / `*_death_dropped` keys (`xrr_join_sync.cpp:340`) — loot-roll
  suppression markers, zero contents. `JOIN_WORLD_ITEMS` is free-standing ground
  items only. Contents cross the wire exclusively as `CONTAINER_SNAPSHOT`.
- **Desync from missed facts is bounded and self-healing**: invisible until the
  peer reads the box, repaired by the next snapshot. That invariant ("nothing
  reads unopened boxes") is exactly what the nearby-stash mods broke.
- **The solicit path TTL-debounces**: requests inside `CONTAINER_SYNC_TTL_MS`
  (5 s) are dropped silently (`xrr_container_sync.cpp:1957`); `xrr_is_container_synced`
  is the queryable side of it. Any awaiting caller must treat a debounced box as
  satisfied.
- **Host serve has a side effect**: the box-open handler runs
  `xrr_ensure_box_loot` (`xrr_rpc_npc_trade.cpp:107`), rolling pending treasure
  content. Proximity-soliciting world treasures would pre-roll loot for boxes
  players merely walk past.

## 3b. The snapshot rule and the player-inventory mirror (verified 2026-08-25)

Follow-up sweep on the "avatar receives ownership of an item the observing peer
never held" scenario (host or peer 2 takes from a box peer 1 never opened).

**The stated invariant and its one known violation.** The model is vanilla-MP's:
every peer holds real entities for every other player's inventory — declared at
`xrr_world_items.cpp:1541`, established by the join dump
(`xrr_send_join_player_items`, `:1591`) and maintained by the creation seams,
which announce every session-created item into boxes, corpses, and players to
all peers (`:711` names boxes/corpses as "the two container classes whose
contents every peer mirrors as real entities"). The violation: **pre-session
container children** (host-save contents) reach only the peer whose
`CONTAINER_SNAPSHOT` solicited them. A routed take of such an item is confirmed
to everyone by snapshot-less `ITEM_MOVE`
(`xrr_apply_container_take` → `xrr_transfer_item`,
`xrr_container_sync.cpp:1353`), which a non-holding peer drops — from then on
its mirror of that avatar's inventory is missing the entity.

**Why it never surfaces — the snapshot rule.** Snapshot-less facts (`ITEM_MOVE`,
`ITEM_STATE`) are only ever exchanged between machines assumed to hold the
entity; every edge that can *first-expose* an item to a machine carries a full
snapshot, deliberately:

- drop to ground → `ITEM_SPAWN` with `XrrItemSnapshot` (link-or-spawn fork on
  receivers); `broadcast_item_move` has only container and avatar arms
  (`xrr_world_items.cpp:1310`, `:1349`) — no snapshot-less world drop exists;
- gift → belt-and-braces: `ITEM_MOVE(DEST_SELF)` re-parents the copy if held,
  and a snapshot-carrying message behind it spawns fully-formed when it wasn't
  (`xrr_spawn_gift_into_actor`, `xrr_send_to_peer.cpp:42-77` — the missing-copy
  case is explicit in its comment);
- death / trade → corpse and trader `CONTAINER_SNAPSHOT` set-reconciles;
- visible gear → `PLAYER_EQUIPPED` is section-driven
  (`xrr_rpc_player_sync.cpp:214`), needs no entity.

**The peer→host inventory channels never relay to other peers.**
`PLAYER_INVENTORY` is PeerDb bookkeeping only (`xrr_rpc_player_sync.cpp:745` —
parse, store, nothing spawned). `ITEM_INTENT ADD` carries a full snapshot but
has two dispositions (`:883-886`): entity exists → record-only (the post-take
confirmation; `xrr_promote_peer_item_into_avatar` refuses a taken id,
`xrr_possession.cpp:1489`); entity absent (peer-crafted) → promote spawns it
host-side and the creation seam announces to all other peers (`:1464-1467`).

**Avatar inventory on a client is seed-once-per-build, facts thereafter.** The
seeding events are the join dump and every host-side avatar materialization
(level transition, respawn, rejoin — `xrr_materialize_avatar_inventory` at
CLIENT_READY, announced through the creation seam, owner excluded). There is
**no continuous reconcile channel**: no heartbeat, no re-broadcast (rejected by
design — `xrr_world_items.cpp:1621-1625`), and no pull path for live avatars
(`CONTAINER_SNAPSHOT` kinds are box/corpse/npc only). A dropped fact therefore
persists until the next avatar rebuild or a snapshot-carrying surfacing edge —
bounded in practice by how often transitions/respawns re-seed.

Runtime signature of the benign window, if evidence is ever wanted:
`![xrRazom][possess] move: host N -> local N has no server entity` on a peer
right after another player loots a container that peer never opened.

**Implications for the seeded model — the second decider.** The fact channel is
structurally incapable of seeding (`ITEM_MOVE` carries no snapshot, by design) —
seeding is always a separate mechanism: `CONTAINER_SNAPSHOT` for box children,
the join dump + materialization re-seed for avatars. And the violation above
**propagates into seeded boxes**: a pre-session child taken by one player (fact
dropped by every non-holding peer) and later deposited into a box another peer
*has* seeded leaves that seeded copy permanently wrong. §4.1's host-side
inventory cannot find this hole — the fact was emitted correctly and dropped
receiver-side. Resolution couples to the §2 candidate choice: a cadence that
re-seeds on proximity re-entry (A/B) retains today's "next snapshot repairs"
self-heal and bounds the damage as before; a seed-once path (C, or A/B with
once-per-session semantics) makes the **snapshot-carrying take-confirm** the
direction — extend the gift's belt-and-braces shape
(`xrr_send_to_peer.cpp:42-77`) to routed container takes, which also closes the
avatar-mirror hole above at its root. Retiring pull-on-open must leave every
snapshot-carrying edge above untouched, and avatars stay outside the seeded
model entirely (seed-plus-facts, no pull), which raises the stakes on fact
completeness (§4.1) for anything that can end up player-held.

## 4. Open questions the investigation must answer

1. **Fact-channel completeness — the decider.** Does *every* box-content
   mutation on the host cross the ownership seam and emit a fact? Script-driven
   transfers, quest machinery filling a box, offline-box changes, the treasure
   roll itself, NPC AI stashing — any mutation that bypasses the seam is a
   permanent hole once the open-time re-pull (today's safety net) is retired.
   Inventory the host-side mutation surface before anything else.
2. **Seeding cadence — correctness before cost.** The cadence doubles as the
   repair mechanism (§3b): seed-once loses today's "next snapshot repairs"
   invariant, re-seed on proximity re-entry keeps it. Pin the semantics first —
   once per session per box, or every entry edge — then cost the choice:
   radius, hysteresis, per-tick solicit budget; N nearby boxes × snapshot size
   at a HF-heavy base walk-through. Note a peer's save persists its spawned
   children, so a formerly-seeded box reads *stale*, not empty, next session —
   seeding state must stay session-local (as the synced-flag is today) so every
   session re-seeds.
3. **World treasures.** Seeding them needs a serve-without-loot-generation flag
   on `CONTAINER_OPEN` (one flag byte — anticipated in the stash doc's risk
   list; a payload change, so a proto bump read from `xrr_net_handshake.cpp` at
   implementation time) or an explicit exclusion, which re-creates the
   host/peer availability divergence for the nearby-stash mods. Candidate B
   sidesteps the flag entirely — the host decides serve-without-roll itself.
4. **Offline boxes.** Proximity implies online, but the host's box can mutate
   while the peer's copy is offline; facts for offline-held children — does
   `xrr_move_item`'s both-ends-online gate drop them, and does re-onlining
   re-seed?
5. **What "nearby" anchors to.** HF workbench boxes sit 50 m below the fixture —
   range from the actor to the *box* excludes them; the registry (stash doc
   Design A) plus linked-box records must feed the candidate set, not raw
   spatial queries alone. Applies peer-side under candidate A, host-side under
   B; the registry feed is needed either way.
6. **UI paint timing.** The stash doc's barrier existed because the workshop UI
   paints enabled/disabled on first `UpdateItem`. With seeding decoupled from
   the open, the data is normally resident before the UI opens, which may
   dissolve the barrier need entirely — verify, don't assume.

## 5. What retires if this lands

- Pull-on-open for `kind=box` (`xrr_request_container_open`'s box arm, the
  `xrr_callbacks.script` `physic_object_on_use` solicit).
- `xrr_patch_hideout_furniture.script` pre-open solicit + 0.1 s defer.
- `xrr_patch_common.script` arena gear-box solicit + 3 s retry.
- The would-have-been `PrefetchStashReads` seam from the stash doc — never
  built.

## 6. Verification gates (carried over from the stash doc)

- **G4** — peer opens a workbench beside a never-opened nearby stash; component
  counts on the first paint match the host's for registry-known stashes (test
  clear of unfound world treasures, or expect the §4.3 divergence), and the
  craft button is enabled on both.
- **G5 (regression, no code)** — peer crafts consuming an ingredient from a
  nearby stash: it disappears from the peer's copy **and** the host's box, and
  does not return after a save/load — the release-forwarding path re-checked
  through a new caller.
