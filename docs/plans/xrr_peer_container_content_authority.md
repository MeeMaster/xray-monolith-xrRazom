# Peer container contents — from pull-on-open to a proximity-seeded model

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

## 2. Direction to evaluate

Replace open-triggered pull with a **proximity-seeded** content model, and
**retire pull-on-open for `kind=box`** — two mechanisms doing the same job is
the smell the repo keeps unwinding. Corpse and NPC kinds stay open-driven:
their open genuinely differs (deferred corpse loot generation, `NPC_LOCK`-gated
trader stock prep — see the `CONTAINER_OPEN` enum comment).

The reason proximity seeding may be *sufficient*, not just fresher (all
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

Put together: **seed a box once (by proximity) and the existing fact stream
keeps it current** — effective push-on-change for nearby containers, with no new
per-mutation wire. Today the seeding event is the open; the proposal moves it to
proximity and deletes the open trigger.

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

## 4. Open questions the investigation must answer

1. **Fact-channel completeness — the decider.** Does *every* box-content
   mutation on the host cross the ownership seam and emit a fact? Script-driven
   transfers, quest machinery filling a box, offline-box changes, the treasure
   roll itself, NPC AI stashing — any mutation that bypasses the seam is a
   permanent hole once the open-time re-pull (today's safety net) is retired.
   Inventory the host-side mutation surface before anything else.
2. **Seeding policy and cost.** Radius, hysteresis, per-tick solicit budget; N
   nearby boxes × snapshot size on every approach to a base. What does a
   HF-heavy base with dozens of boxes cost at walk-through?
3. **World treasures.** Seeding them needs a serve-without-loot-generation flag
   on `CONTAINER_OPEN` (one flag byte — anticipated in the stash doc's risk
   list) or an explicit exclusion, which re-creates the host/peer availability
   divergence for the nearby-stash mods.
4. **Offline boxes.** Proximity implies online, but the host's box can mutate
   while the peer's copy is offline; facts for offline-held children — does
   `xrr_move_item`'s both-ends-online gate drop them, and does re-onlining
   re-seed?
5. **What "nearby" anchors to.** HF workbench boxes sit 50 m below the fixture —
   range from the actor to the *box* excludes them; the registry (stash doc
   Design A) plus linked-box records must feed the candidate set, not raw
   spatial queries alone.
6. **UI paint timing.** The stash doc's barrier existed because the workshop UI
   paints enabled/disabled on first `UpdateItem`. With proximity seeding the
   data is normally resident before the UI opens, which may dissolve the barrier
   need entirely — verify, don't assume.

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
