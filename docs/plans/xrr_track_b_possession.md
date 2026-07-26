# Track B — item possession refactor: staged implementation plan (Wave 2)

Status: DESIGN DRAFT — awaiting review, **no code**.
Parent: `xrr_shared_id_space.md` §4 (model), §7 Wave 2 (gate), §8 risks 4–6.
Prereqs shipped: Waves 0/0.5/1 (proto 60) — lease pool, `xrr_adopt_host_id`,
`spawn_item` requested-id passthrough, STATIC_RELEASED.

The one-line goal, restated against live code: **an item that exists in the
shared world is one host-id entity from mint to genuine destruction; every
possession change is a parent transfer of that entity; the four verb-channels
(world-item / container / trade / PeerDb) shrink to intents + one refresh
snapshot addressed by id.**

---

## 0. What the code audit corrected (2026-07-25, all flows read)

The §4 draft was written before the flows were re-read. Four premises moved —
they change stage scope, mostly favourably:

1. **The avatar weapon resolver is already vanilla-aligned.** There is no
   surviving mint/destroy `resolve_proxy_weapon`: `ensure_weapon`
   (`xrr_mirror_weapon.cpp:260`) never destroys on holster/switch (slot 0 =
   `Activate(0)`, weapon stays in inventory), `reconcile_active_weapon` only
   activates items already in `m_all`, and the **single** mint path is the
   `spawn_weapon_entity` fallback (line 156) — which on the host already
   enriches from PeerDb so the avatar corpse loots real state. §4.2's "replace
   resolve_proxy_weapon" reduces to: *replace the fallback mint with a real
   host-minted avatar inventory; the activation machinery stays as-is.*
   Corpse loot already works off the avatar's real `CInventory` (no
   xrRazom-specific death-drop code exists; `release_weapon` fires only on
   disconnect/teardown, never on death).
2. **PLAYER_ITEM_PICKUP already carries the host id** (`host_item_id` u32,
   0 = unmapped → host falls back to a 4 m section+position search). The
   pickup wire barely changes; the behavior change is host-side only.
3. **`peer_item_id` is already unstable, and the system already re-keys.**
   PeerDb's key is the peer's `CGameObject::ID()` — reassigned on every peer
   reload — and `pending_restore` already forces a full `PLAYER_INVENTORY`
   re-send after every restore to rebuild the map (`inv_force_send`,
   `xrr_pending_restore.cpp:310`). Re-keying to host ids therefore breaks no
   stability assumption; it *adds* one (the key becomes meaningful to the
   host).
4. **Container and trade are 100 % id-less on the wire.** All CONTAINER_* and
   TRADER_* payloads carry only `XrrItemSnapshot`s; matching is section +
   condition (±0.01 trade / ±0.02 stock / ±0.02 container-TAKE) with seven
   distinct suppression/dedup mechanisms in trade and six in container sync
   guarding the seams. These two channels are the deep end and go last.

Also confirmed: the dropper-side flCanSave toggles already exist at exactly
the two seams Track B needs (`xrr_on_actor_item_drop` sets FALSE at
`xrr_net_manager_send.cpp:1366`, `xrr_on_actor_item_take` sets TRUE at 1415),
and the pickup path today leaves a **stale mirror_map identity entry** behind
(nothing erases it on pickup — `xrr_world_items.cpp` §6 of the audit), which
is the concrete mechanism of the §4.1 leak.

## 1. Target model, concretized

### 1.1 Id classes on the peer (end state)

| Class | Minted by | Id source | Present host-side? |
| --- | --- | --- | --- |
| Statics | all.spawn bootstrap | identity by construction | yes (same id) |
| Mirrors (ground/world/heli/grenade/stash/container/trade stock) | peer, on host message | adopt wire host id (Wave 1 + Stages 3–4) | yes (host's entity) |
| Peer gear at join/rejoin | **host**, from PeerDb (§4.4 flip) | host-minted, peer adopts via restore | yes (avatar-held entity) |
| Peer-local session mints (bolts, script spawns) | peer | lease pool draw (Wave 1) | reserved but **no entity** until promotion (§1.4) |

End state: every id the peer holds is host-reserved; every *shared* id names
the same entity on both machines. The mirror_map degrades to the fallback
telemetry channel (Wave 3/4 then collapses/deletes it).

### 1.2 The transfer helper (the §8-risk-5 fix)

One host-side function owns every possession change:

```cpp
// Host only. Transfers a live entity between parents via the vanilla event
// pipeline (GE_OWNERSHIP_TAKE / GE_OWNERSHIP_REJECT + position update), never
// destroy+re-mint. `refresh` (mandatory on any transfer OUT of an avatar) is
// applied to the CSE + live object before the transfer becomes visible.
// Owns the flCanSave discipline:
//   new parent is an avatar  -> flCanSave = FALSE
//   any other destination    -> flCanSave = TRUE
// Logs "![xrRazom][possess]" if the flag was already in the target state's
// opposite when expected otherwise (a missed toggle elsewhere), and never
// leaves the function without the flag matching the destination.
bool xrr_transfer_item(u16 item_id, u16 new_parent /*0xffff = world*/,
                       const Fvector* world_pos,
                       const XrrItemSnapshot* refresh);
```

All stage work routes through it; scattered flCanSave writes at the old arms
are deleted as each arm dies. This is the single place the §4.6 invariants
live, which is what §8 risk 5 asked for.

### 1.3 Dead-statics reconciliation (REDESIGNED 2026-07-25 after user review)

The original proposal here — a standing host-side mint window above the peer
frontier — was **rejected in review** (range-underuse concern; and it only
avoided the symptom). The root cause, confirmed by the Stage-0 gate logs, is:

**The peer's fresh world contains statics the host released long before any
co-op session existed.** STATIC_RELEASED (Wave 1) covers releases from the
session onward; *history* has no channel. Every deterministic adopt-fallback
observed so far fits this shape — `af_glass at 18785` means the host *minted*
18785, which means the host's original static there is long gone, while the
peer still carries its ghost. The ghost is both the id squat and a real
world-state divergence (peer sees objects that no longer exist).

**Mechanism — reconcile at join, keyed by spawn id (not alife id):**

- Host walks its alife once and sends the set of **live spawn-registry ids**
  (`m_tSpawnID` of every live object; `_SPAWN_ID` is u16 → an ~8 KB bitset as
  join bulk, noise next to the join stream).
- Peer walks its own alife: every local **non-creature** spawn-registry
  object (same class filter as STATIC_RELEASED) whose spawn id is NOT in the
  host's live set → release it (`xrr_release_entity`, online and offline
  alike, rate-limited like other join drains). Spawn-id matching sidesteps
  id-space comparison entirely — no fingerprint needed, `m_tSpawnID` cannot
  collide across the two worlds of one lineage.

After the reconcile, the peer's static set matches the host's, so **any id
the host generator hands out is free on the peer by construction** — no
window, no frontier semantics for host mints, zero range underuse. The
residual collision surface shrinks to peer-local fallback/starvation mints
(rare, self-healing via the map).

**Kept as-is:** the lease (peer-local mints are a different problem), and
Stage 0's `host_mint_possession_id` bounded mints for avatar gear — already
built, near-free insurance for the join-ordering window before the peer's
reconcile completes.

**Measure first:** a no-wire census (host + peer each log their live
non-creature spawn-registry static count at session start) sizes the
reconcile volume on real saves before the join-drain shape is fixed.

### 1.4 Lease-id promotion (peer-local mint enters the shared world)

A pool-drawn peer item (bolt, crafted item) has an id the host generator
already handed out — reserved host-side, but no host entity. When such an
item first crosses into the shared world (drop, container put, trade sell,
gift), the host must create its entity *at that id*. `Process_spawn`'s
`PerformIDgen(E->ID)` would assert (id not free). Primitive:

```cpp
// Host only. id is in peer `netid`'s lease record and has no entity.
// FreeID(id) + immediately spawn with xrr_requested_id = id (re-reserves it),
// remove id from the lease record (it now names a real entity).
CSE_Abstract* xrr_promote_leased_id(u64 netid, u16 id, const XrrItemSnapshot&,
                                    pos/lvid/gvid/parent);
```

The FreeID→reserve pair runs synchronously inside one call on the host main
tick — nothing can interleave. Guard: if the id is *not* in any lease record
(desync), log loudly and fall back to a fresh bounded mint + the peer
re-learns the id via the transfer echo (see Stage 2 note) — the only
remaining case that resembles today's LINK_LOCAL, kept as telemetry until
proven dead.

### 1.5 What "genuine destruction" means on the wire

`INV_ITEM_OP REMOVE` splits by reason (one byte, riding the Wave 2 bump):
`consumed / depleted / transferred`. `consumed`+`depleted` → host destroys
the avatar-held entity (releases the shared id in order on both sides).
`transferred` → bookkeeping only; the entity moved through
`xrr_transfer_item` on some other intent and must NOT be destroyed. Today's
seams already discriminate these cases (`xrr_on_actor_item_drop`'s
husk/ammo-box special cases, `xrr_on_alife_actor_item_release`) — they gain
the reason byte, they don't gain new logic.

## 2. Wire changes — all under ONE proto bump (61)

Per the parent plan's rule, Track B carries exactly one protocol bump. It
ships with **Stage 0.5** (the first stage that changes any wire — the
reconcile bulk); Stages 1–4 extend the wire *without further bumps* —
acceptable because both installs always run the same build during this wave
(dev-internal; the released state is "proto 61 = all of Wave 2"). Do not mix
mid-wave builds across machines.

| Message | Change |
| --- | --- |
| `XrrItemSnapshot` | gains leading `u16 item_id` (0xFFFF = none). One struct, all channels inherit it. Written/read symmetrically; every reader tolerates the sentinel so Stages 2–4 can light consumers up one at a time. |
| `LOAD_LEVEL` | **SHIPPED Stage 1:** no shape change — the existing per-item `u32 peer_item_id` is re-pointed to the host-minted shared id. The bundle stays on this message because the peer needs the ids before its world is built (see Stage 1 "As built"). |
| `INV_ITEM_OP` | **SHIPPED Stage 1:** key semantics `peer_item_id` → **shared id**; writers unchanged (they already sent `object().ID()`). REMOVE gained the trailing reason byte (§1.5). |
| `PLAYER_ITEM_DROP` | keeps position + snapshot (the §4.5 refresh); `peer_local_id` field becomes the shared id (semantic change; no LINK echo anymore) |
| `PLAYER_ITEM_PICKUP` | unchanged shape; `host_item_id` becomes mandatory-in-practice (0-fallback path retained, measured, then deleted in Stage 5) |
| `WORLD_ITEM_LINK_LOCAL` | **deleted** (Stage 2). Enum slot retired in place (renamed `XRR_RETIRED_0x60`), no renumbering. |
| `STATIC_LIVE_SET` (new) | host→peer join bulk: bitset of live spawn-registry ids (§1.3 reconcile). Ships with Stage 0.5. |
| `CONTAINER_REQUEST/CONTENTS/DELTA` | snapshots carry ids (Stage 3); DELTA actions 0–3 address the item by id, snapshot demoted to refresh payload |
| `TRADER_STOCK_RESP/BUY/SELL/DELTA` | snapshots carry ids (Stage 4); BUY/SELL address by id |
| `SEND_ITEM` (gift) | carries the shared id (Stage 3) |

## 3. Stages

Ordering follows the user-fixed migration order — pickup/drop first, then
container/trade — with a primitives stage in front and the join-gear flip
before pickup/drop because pickup-into-a-real-inventory needs the avatar
inventory to exist.

### Stage 0 — host-side primitives + verification spikes (no wire, no bump)

Build: `xrr_transfer_item` (§1.2), `xrr_promote_leased_id` (§1.4),
session-frontier bounded mint wrapper (§1.3), lease-record lookup by id.

Two things must be *proven in-engine* before Stage 1 commits to the model
(§8 risk 4 — this is the blast-radius control):

- **Spike A — transfer-in:** host-side `GE_OWNERSHIP_TAKE` of an existing
  ground item into a `CXrrPeerAvatar` (a CActor-derived entity that is not
  the local player) runs the full `OnH_A_Chield → inventory().Take` chain
  without player-only side effects (HUD/sound/UI). `spawn_weapon_entity`
  already parents items into avatars via spawn packets, but a *transfer* of
  a live online object is a different path — verify it, including the
  m_pInventory/slot bookkeeping, before betting the wave on it.
- **Spike B — transfer-out:** `GE_OWNERSHIP_REJECT` + position update out of
  an avatar produces a well-formed ground item (physics shell, position) and
  fires the existing `xrr_on_world_item_reject` host hook → the standing
  `WORLD_ITEM_SPAWN` broadcast machinery — i.e. Track B's transfer-out gets
  peer visibility **for free** from the vanilla event the hook already
  wraps. This is the vanilla-alignment claim made concrete; if it holds, no
  new broadcast code is needed for drops.

Gate: both spikes logged working in a live co-op session. Nothing else
changes.

*Implementation note (2026-07-25, Stage 0 built):* primitives live in
`sync/xrr_possession.cpp` (+ lease lookup/consume + `host_mint_possession_id`
in `core/xrr_id_space.cpp`; `xrr_spawn_item_with_snapshot` gained the
defaulted requested-id passthrough, both parent branches). Spikes are host
console commands **`xrr_spike_take`** (nearest free online item within 10 m
of the first peer avatar → into its inventory) and **`xrr_spike_drop`**
(spiked/first ruck item → ground 1 m ahead of the avatar), registered next to
the other xrr cvars in `console_commands.cpp`; both log under
`[xrRazom][possess]`. Promotion is built but exercised first in Stage 2 (its
caller is the drop flow) — Stage 0's gate covers the two transfer spikes
only.

### Stage 0.5 — dead-statics reconciliation (§1.3)  **[proto → 61]**

Two commits, each gated:

1. **Census (no wire):** host + peer each log their live non-creature
   spawn-registry static count at session start (`[xrRazom][idspace] static
   census`). The host−peer difference ≈ ghost volume. Gate: numbers from one
   real co-op session on the mature save.
2. **Reconcile:** `STATIC_LIVE_SET` join bulk (host live spawn-id bitset) +
   peer-side release drain (non-creature filter, rate-limited). Runs BEFORE
   the world-item/world-object join sweeps so their adopts see the freed
   ids. Gate: the deterministic adopt-fallback lines (`af_*`, backpack
   class) are GONE from a full co-op session on the same save; no
   scripted-object errors on the peer from released ghosts (watch the first
   sessions for Lua complaints about missing statics — the class filter may
   need a section blacklist the way TREASURE_SPOTS has one).

*Gate result (2026-07-26, three sessions + occupant/census diagnostics):*
**PASS with one named residual.** Reconcile releases a stable 584 ghosts
(incl. the destroyable per-level-replay gap, now subsumed), stash adoption
fully identity (both directions, survives rejoin), zero peer script errors —
no blacklist needed. Two fixes fell out: the lease grant moved BEFORE the
join drain in `handle_client_ready` (it used to ride behind the whole bulk —
every drain mint ran pool-less; also fixed the refill-grant drops), and the
adopt-fallback log now names its occupant. The surviving fallbacks
(`af_*` ×4) are **the §6 peer-gear class, confirmed by mint census**: the
peer's `pending_restore` fresh-mints its whole inventory (642 items,
ids 18758..~19400) at actor-first-update — before any grant can exist — and
those ids collide with campaign-era host world items. Unfixable by ordering;
**dies in Stage 1** (host-minted gear ids, §4.4). Zero-fallback joins are
therefore a *Stage 1* exit criterion, not Stage 0.5's.

### Stage 1 — avatar real inventory + join-gear direction flip + INV_ITEM_OP re-key

The §4.4 flip, scoped by the audit:

- **Host, at peer join/rejoin** (`handle_client_ready` path, after the lease
  grant): mint the avatar's full inventory from PeerDb via bounded mints
  (§1.3), parent each item into the avatar through `xrr_transfer_item`
  (flCanSave=FALSE by construction), write the minted ids back into the
  PeerDb entries (PeerDb re-keys host-side, synchronously — no wire
  round-trip). `LOAD_LEVEL` ships the bundle with ids.
- **Peer, `pending_restore`**: spawn each bundle item with
  `xrr_requested_id = xrr_adopt_host_id(bundle_id, section)` (probe-guarded;
  a fallback here is telemetry, not breakage — the item still restores, the
  id just isn't shared). The additive/authoritative reconcile logic is
  untouched; only the mint call gains the id.
- **INV_ITEM_OP re-key**: writers switch to `object().ID()`-as-shared-id
  (which Stage 1 makes true for gear; already true for picked-up adopted
  mirrors; true for pool draws by lease construction). Handler + PeerDb key
  becomes the shared id. REMOVE gains the reason byte (§1.5) — host-side
  destruction of avatar-held entities on `consumed`/`depleted` starts here.
- **§4.5 refresh, first half**: `INV_ITEM_OP MUTATE` now ALSO applies to the
  avatar-held entity (resolve by id, `snap.apply_to`-style field writes),
  not just PeerDb.
- **Demote** `spawn_weapon_entity`'s PeerDb-enrichment block: with a real
  inventory, `reconcile_active_weapon` finds the weapon in `m_all` and the
  fallback should go silent for avatars. Keep the fallback + a loud log
  (measure; delete in Stage 5).

**Transition continuity rule** (new, makes §4.4 precise): on a cross-level
transition the peer's engine preserves its actor inventory and the avatar's
host-side entities persist — **no re-mint happens**; ids stay live and
identity holds across the transition. Re-mint from PeerDb happens only on a
true rejoin (disconnect/reconnect, host QuickLoad-forced rejoin), where the
peer world resets and the authoritative-replace path releases any stale
old-id copies the peer's autosave resurrected.

Deletes: nothing yet (old restore path IS this path — it's modified, not
duplicated).

Gate: fresh join, same-level rejoin, cross-level transition — gear restores
with shared ids both sides (log-verified id equality), avatar visibly armed
from its inventory without fallback-spawn logs, MUTATE (shoot / damage
armor) reflects on the host's avatar-held entity, peer-death corpse lootable
with real state, `.xrr_peers` sidecar round-trips.

#### As built (2026-07-26) — five decisions that differ from the draft above

1. **The peer's actor is CREATED carrying its gear**, rather than having items
   spawned into it after first update. `CLevel::net_start2` calls
   `xrr_override_actor_level()` *before* `Server->SLS_Default()`; at that point
   the actor CSE exists and is still offline, so `spawn_item(..., parent=actor)`
   registers each item into `parent->children` and the engine's own
   `add_online_impl` brings them online with the actor — the same path that
   gives an NPC its configured loadout. New bridge call `xrr_inject_peer_gear()`
   sits on that line. This is why the bundle stays on LOAD_LEVEL (below), and it
   is the §CLAUDE.md alignment rule applied to the restore itself.
2. **No new message.** The bundle keeps riding LOAD_LEVEL, its per-item `u32`
   key re-pointed from the peer's local id to the host-minted shared id. The
   peer needs those ids *before its world is built*, and LOAD_LEVEL is the last
   message that reaches it in time. The host therefore mints at LOAD_LEVEL send
   time — bare generator reservations, no entity — and materialises them into
   the avatar at CLIENT_READY. `XrrMsgType` is untouched; proto stays 61.
3. **Gear is spawned into the avatar, not `xrr_transfer_item`'d.** There is no
   live entity to transfer at join; spawn-with-parent IS the vanilla mechanism.
   The helper stays what §1.2 designed it for — moving entities that exist.
4. **Death settlement hooks `xrr_on_world_item_reject`, not `xrr_transfer_item`.**
   Both `GE_OWNERSHIP_REJECT` and `GE_TRADE_SELL` land in
   `xrServer::Process_event_reject`, so that seam catches a host player looting
   a corpse through the vanilla `transfer_item` path — which never enters our
   helper. Deferred one frame: the same reject fires for the GE_DESTROY cascade
   that tears an avatar down at rejoin, and there the item must NOT settle.
5. **REMOVE destroys on the entity's PARENT, not on the reason byte.** The byte
   is carried (telemetry + settlement input) but the decision is "is this entity
   still parented to the avatar". Correct now, and correct unchanged after
   Stages 2–4 re-home entities through real transfers.

**Ids are session-scoped, and nothing about them is persisted** (§4.4 said so;
the first implementation didn't listen). One in-memory record per peer holds
`inventory` (id ↔ item, survives the HOST's own world reloads — that is what
makes the transition-continuity rule work) and `reserved` (generator marks,
*forgotten never freed* at every alife load). The `.xrr_peers` sidecar keeps
**v10**: its per-item key is an arbitrary index the next join overwrites unread,
so Stage 1 does not touch the save format at all.

*Gate result (2026-07-26, four sessions):* **PASS.** Peer injects 640/640
bundle entries as actor children with **0 adopt-fallbacks**; host materialises
`640 item(s), 0 id fallback(s)` on fresh join and on both cross-level
transitions (`re-reserved 640 recorded gear id(s) … 0 already taken`); quickload
round-trips clean (`forgetting 640 gear reservation(s) after alife load — id
records kept for continuity`); **0 weapon fallback-spawns** across heavy weapon
switching; lease pool `0 starved mints` on every entry. Shared identity proven
end-to-end by behaviour: a peer-consumed stimpack resolved on the host as
`avatar 54480 drops stimpack_army(37670) — consumed`, i.e. the host found the
peer's id inside its own avatar's inventory.

Four defects were found by the gate and fixed, all worth remembering:

- **Heap corruption → CTD on host quickload.** `vfFreeID` (id_generator.h) has
  no allocated-check — its `VERIFY`s compile out in release — so freeing a
  reservation into a *rebuilt* generator appends past `m_tpIDs[tBlockSize]`.
  Wave 1 already solved this shape with `host_drop_lease_records()`; the gear
  reservations needed the same forget-don't-free seam.
- **Materialisation never ran.** `spawn_peer_proxy`'s `switch_online` only
  QUEUES the avatar's client object, so `net_Find` is null when
  `handle_client_ready` returns. Deferred to a per-tick drain.
- **The frontier capture was poisoned by our own injection.**
  `peer_capture_frontier` read `used_block_top` at world-ready, counting the
  adopted gear as peer-local allocation: the reported frontier ratcheted 213 →
  250 across sessions until the lease window collapsed and the pool starved
  (1110–1565 starved mints). Capture moved to `xrr_inject_peer_gear`, before any
  adopted id enters the generator; it now reports a stable block 74. The host's
  own bootstrap-static watermark (block 75) is the cold-start bound and proved
  accurate to one block.
- **Fallback weapon spawn = a literal duplicate.** `reconcile_active_weapon`
  returns false for several ticks after `Activate()` while the switch completes,
  and the drain read that as "not in inventory". Guarded: never mint when the
  avatar already holds the section.

Residuals carried forward: items the peer mints itself mid-session are not in
the avatar (the INV_ITEM_OP ADD gap — closes in Stage 2/3); ~1.8k lease-grant
drops per transition entry (Wave 1 ratchet class, harmless at `0 starved`,
re-measured in Stage 5); one world-item adopt fallback absorbed by mirror_map.

*§4.5 verified separately (2026-07-26, temporary instrumented build):* the
avatar-held entity tracks the peer's item across all three field families —
outfit condition chained 0.941 → 0.931 → 0.920 with each mutate's pre-state
equal to the last one's post-state (so the writes persist on the host entity,
they are not transient), weapon condition 0.984 → 0.983, 8 × reload
`AMMO_ELAPSED|AMMO_TYPE`, 2 × `REMAINING_USES`. The same measurement showed
**476 of 492 mutates were SLOT|PLACE** — the peer's post-restore equip sweep,
one per item — and those two fields are deliberately not applied to the avatar,
so the handler now early-outs on a mask with no applicable field instead of
running a full refresh per item at the busiest moment of the join.

Corpse looting is deliberately left closed (user decision 2026-07-26): the
avatar corpse holds the real loadout as entities but the loot window stays
empty, so §4.1 settlement ships correct-but-unexercised. Root cause of the empty
window is one predicate — `ui_inventory.script:693 IsInvOwner` → `IsStalker`,
which tests clsid against script_stalker/script_actor/stalker/actor while
CXrrPeerAvatar registers its own `xrr_avatar` clsid — so opening it later is a
one-line patch in `xrr_patch_inventory.script` plus re-running that gate leg.

### Stage 2 — pickup/drop become transfers; LINK_LOCAL dies

- **Pickup** (`handle_player_item_pickup`): resolve by id → `xrr_transfer_item(item, avatar)`
  instead of `xrr_release_entity`. The suppression entry stays (the
  ownership event replaces the destroy event as the thing being suppressed
  toward the picking peer). The 4 m fuzzy fallback stays but now logs as a
  distinct class (Stage 5 deletes it at zero).
  Peer side: erase the (previously stale) mirror_map entry at pickup — the
  id is now identity in the actor's inventory; `INV_ITEM_OP ADD` covers the
  bookkeeping.
- **Drop** (`handle_player_item_drop`): resolve the shared id →
  known avatar-held entity → apply snapshot refresh (§4.5 mandatory) →
  `xrr_transfer_item(item, world, pos)`. Unknown id + in-lease →
  `xrr_promote_leased_id` (§1.4). Unknown id + not-in-lease → loud log +
  legacy mint path (telemetry; expected zero).
  `WORLD_ITEM_SPAWN` to other peers fires from the existing reject-hook
  machinery (Spike B) — the mint+suppress+LINK arm is deleted.
- **Delete**: `WORLD_ITEM_LINK_LOCAL` (message, handler, sender), the
  proto-53 drop-mint machinery in `handle_player_item_drop` (the snapshot
  stays as the refresh payload), the drop-side `xrr_defer_item_props`
  +`xrr_suppress_world_item` pair for freshly-minted drops.
- Gift flow (`send_to_peer`) is *not* migrated here (Stage 3) — its
  suppression marks stay.

Gate (the parent plan's Wave 2 gate, first half): peer pickup → drop → host
pickup of the same item preserves ONE id end-to-end (grep both logs for the
id); other peers see remove/spawn correctly; consumed-item and
emptied-ammo-box paths destroy the avatar-held entity; no LINK_LOCAL in
either log; transition + rejoin with a possessed item keeps identity.

### Stage 3 — container/corpse channel id-keying (+ gift)

The container channel's entities on the host all have ids; the peer's
container mirrors can adopt them the moment the snapshot carries them:

- `CONTAINER_CONTENTS` / reconcile: snapshots carry ids; peer reconcile
  matches **by id first** (identity/adopted), section+condition fuzzy demoted
  to fallback-with-log for id 0xFFFF or probe-failed adoption. Surplus
  host→spawn adopts the id (`xrr_spawn_item_with_snapshot` gains the
  requested-id passthrough — the §6 audit's "not routable" row becomes
  routable *here*, by design). Id-keyed reconcile is naturally idempotent —
  the `pending_ids` double-spawn guard simplifies to an id-set check.
- `CONTAINER_DELTA` TAKE: peer sends the item id; host resolves directly —
  `find_matching_container_item` bypassed. Host-side action for a peer TAKE
  becomes `xrr_transfer_item(item, avatar)` (possession!) instead of
  release — a container take and a ground pickup become the same operation,
  which is the §2.1 channel collapse beginning to physically happen.
  PUT: peer sends id (+refresh snapshot); host transfers avatar→container.
  DETACH (2) / UNLOAD (3): address the weapon by id; the pre-detach
  release + corrective-send dance stays (authority intent), the matching
  doesn't.
- Corpse loot: same as boxes (corpse = the container variant of the same
  intents).
- **Gift** (`SEND_ITEM`): host transfers avatar A → avatar B; receiving peer
  spawns/adopts by id (or receives it as a normal restore-style add).
- Deletes: `find_matching_container_item`'s use in TAKE/DETACH/UNLOAD (kept
  only behind the 0xFFFF fallback), the condition-±2 % tolerance semantics,
  `s_pending_release` re-selection guard (id-addressed TAKE can't re-select),
  gift-side `xrr_spawn_gift_into_actor` mint (replaced by adopt-by-id).
- Explicitly kept: box dirty-push/debounce machinery (it's a *broadcast
  scheduling* concern, orthogonal to identity), `xrr_suppress_if_container`
  (it's routing — deciding which intent a physical move emits — not an
  identity patch; re-evaluate in Stage 5).

Gate: box + corpse loot in both directions incl. take-all bursts of
identical items (the fuzzy matcher's worst case — now trivially correct by
id), detach/unload, stash-box flows, gift both directions, zero
fuzzy-fallback logs in a normal session.

### Stage 4 — trade id-keying

Same shape as Stage 3 on the trade channel:

- `TRADER_STOCK_RESP`: stock snapshots carry ids; peer stock reconcile
  matches by id, spawns adopt. (Host trader-NPC items are ordinary host
  entities; nothing to mint specially. If §1.3's session-window decision is
  rejected, restock mints stay unbounded and stock adoption on mature saves
  will show a fallback rate — measure and revisit.)
- `TRADER_BUY`: peer sends the id of the NPC-held item; host resolves
  directly and — possession model — transfers NPC → avatar via
  `xrr_transfer_item` instead of `detach_and_destroy_item`. The engine's own
  trade transfer already moved the peer-side copy; the suppression marks
  (`s_trade_suppressed_items`) survive as routing.
  `TRADER_SELL`: peer sends its item id (+refresh); host transfers
  avatar → NPC (promotion path §1.4 for never-shared items).
  `TRADER_DELTA`: id-addressed add/remove; the pending-stock
  patch-by-section becomes patch-by-id.
- Deletes: `find_tradable_item`, both condition tolerances
  (`XRR_TRADE_COND_TOL_*`), section-matched pending-stock surgery.
- Kept: stock chunking, reconcile cooldown (materialization latency is
  real regardless of keying), restock-diff scheduling, request dedup.

Gate: buy/sell both directions incl. identical-section different-condition
weapons (the tolerance matcher's failure class), restock while a peer has
the trade window open, three-way session (two peers + host) delta exclusion.

### Stage 5 — glue removal + measurement (no wire)

- Delete, one by one, each mechanism whose protecting race died, with the
  justification in the commit: pickup 4 m fuzzy fallback, drop legacy mint
  path, `spawn_weapon_entity` avatar branch (+ PeerDb enrichment), the
  container fuzzy fallback if telemetry is zero, stale-map staleness guards
  in the world-item handlers that exist only because ids used to change at
  crossings.
- Re-run the Wave 1 telemetry gate: adopt-fallback count per session,
  starvation counter, lease-refill drops after QuickLoad. Publish the
  numbers into §5 below; they are Wave 3/4's entry criteria.
- Re-audit `xrr_container_sync.cpp` line count vs. the §2.1 claim ("a third
  of the file is channel arbitration") — the melt should be visible and is
  worth recording.

## 4. Save/load + rejoin reconciliation (§4.6, concrete)

- **Host saves during peer possession**: avatar + held items are
  flCanSave=FALSE → absent from the save. The `.xrr_peers` sidecar (v11)
  carries the possession record. Correct by the §4.3 timescale split.
- **Host QuickLoad**: existing Wave 1 seam drops lease records at
  `xrr_on_alife_load`; QuickLoad forces same-level peer rejoin → full
  re-mint of avatar inventories from the (sidecar-restored) PeerDb with
  fresh ids. Rollback semantics: an item the peer dropped after the save
  "returns" to its bag (PeerDb-in-sidecar still lists it) — same rollback
  the destroy model has today, not a regression.
- **Peer transition**: continuity rule (Stage 1) — no re-mint, ids persist
  on both sides. The peer's transition autosave contains its possessed
  items at their live shared ids; reloading that autosave *within the same
  host world-entry* re-reserves the same ids (requested path) which are
  still legitimately its own — the Wave 1 "autosaved leased-id items
  inflate the watermark" ratchet already accounts for this.
- **Peer same-level rejoin / reconnect**: peer world resets; pending_restore
  authoritative mode releases anything the autosave resurrected that the
  new bundle doesn't list, and the new bundle's ids are fresh host mints.
  Stale old-entry ids the peer's dead world held are gone with the reset.
- **Peer saves loaded solo later**: possessed items at host-band ids restore
  fine (requested path, vanilla). Harmless — same as Wave 1's answer.

### 4.1 Death settlement — the corpse-dupe class (2026-07-25 audit)

Current flow (audited): peer death → `PLAYER_DIED` (one-way, no revive
message) → the dead peer loads a save → same-level rejoin, where
`release_peer_proxy` GE_DESTROYs the avatar corpse (children cascade) and
the peer "respawns empty, bundle refill" from PeerDb
(`xrr_net_level_change.cpp:316`). **Gear survives death** — the restore is
PeerDb's death-time state; the peer's save-load is only the world-reset
vehicle. The dupe window is death→rejoin: an item looted off the corpse in
that window ALSO restores to the respawned peer. Today that window covers
the enriched fallback weapon; with a real avatar inventory it would cover
the whole loadout. Policy decision: **keep the softcore semantics**
(gear survives death; the wounded/rescue feature is the intended death
experience) and close the dupe with settlement:

1. **Loot-time PeerDb settlement**: any transfer OUT of a dead avatar
   (corpse loot) erases that item's PeerDb entry at transfer time — exact by
   construction once PeerDb is keyed by the item's shared id (Stage 1). The
   rejoin restore mints only what was not looted.
2. **Unlooted residue** keeps today's cleanup: the rejoin GE_DESTROY cascade
   destroys it and the restore re-mints those records at fresh ids — churn,
   never duplication.
3. **Double-loot race**: id-addressed corpse transfers are first-wins /
   second-fails-cleanly (Stage 3), where the section+condition matcher was
   the dupe-capable path.
4. A dead peer emits no `INV_ITEM_OP` (actor dead) — the PeerDb record is
   frozen between death and settlement; host saves during the window stay
   consistent (looted items live in the looter's own saved state and were
   settled out of PeerDb; the rest rides the sidecar).

Wiring: settlement hook lives in `xrr_transfer_item` (source parent is an
avatar whose peer is dead → settle), designed in Stage 1 with the re-key,
exercised by Stage 3's corpse-loot flows. Stage 3 gate gains: *loot a dead
avatar's corpse, peer rejoins → looted item exists exactly once, rest of
loadout restored.*

**Accepted as-is (user decision 2026-07-25):** the *existing* one-weapon
dupe window on today's code is tiny and stays — no interim fix, no
pre-Stage-1 machinery. Settlement ships only as part of Track B, where the
real inventory would otherwise widen the window.

## 5. Wave 1 residuals — elimination mechanics (and what to re-measure)

- **§4.1 pickup leak — eliminated by construction.** The host never frees a
  possessed id (transfer, not destroy), so it can never re-mint it while the
  peer holds the item; the stale mirror_map pickup entry is erased at the
  Stage 2 pickup seam. This is the class the leak telemetry was built to
  measure; expect its log line to go silent.
- **Post-QuickLoad refill-grant drops (~100–360/session)** — the host was
  re-minting ids that a *prior world-entry* leased and the peer's autosave
  still held. Under Track B: same-level rejoin resets the peer world (stale
  ids die with it), and possessed-item ids are live host entities (not
  free-list residue), so the re-mint collision surface disappears. Expect
  the drop counter near zero; residual transient = the window between peer
  world-load and restore-complete on rejoin (bounded, probe-guarded).
- **The deterministic adopt-fallbacks ("peer statics squatting host ids")**
  — RESOLVED to the ghost-static class by the 2026-07-25 gate logs (every
  observed case sits inside the peer bootstrap range at an id the host
  minted, i.e. the host's original static there is long dead). §1.3's
  dead-statics reconciliation (Stage 0.5) removes the class at the root:
  the peer releases its ghosts, the ids free, adoption succeeds. Stage 0.5's
  gate IS the measurement — the `af_*` fallback lines disappearing from a
  session on the same save. Anything that survives it is a new class and
  gets named before Wave 4 deletes the map.

## 6. What does NOT change

- Peer state authority over its held items (§4.3) — the avatar copy stays a
  refresh-driven mirror, not a simulation.
- PeerDb as the cross-session persistence record (its key changes, its role
  does not).
- Sync-uid / MirrorRegistry keying for NPCs; NPC-mirror *inventory* stays
  snapshot-driven (ALIFE_NPC_INVENTORY) — NPC-held items never cross into
  peer possession except through the corpse-container channel (Stage 3).
- The world-item SPAWN/REMOVE broadcast channel (it becomes the visibility
  layer for transfer events instead of destroy/mint events).
- Vanilla SP: every new primitive is host-session-gated; `xrr_transfer_item`
  wraps vanilla events; solo byte-identical (incl. the §1.3 window, which
  arms only in-session — flag this explicitly in review since it's the one
  place a standing in-session behavior difference is introduced host-side).

## 7. Risks / open questions

1. **Transfer-chain side effects on CActor-derived avatars** (Stage 0 Spike
   A/B exists to de-risk exactly this). If the vanilla Take/Reject chain
   misbehaves for non-local actors, the fallback design is spawn-packet
   re-parenting (the proven `spawn_weapon_entity` dance) behind the same
   `xrr_transfer_item` signature — model intact, mechanism uglier.
2. **Stackables/merging.** Engine-side count merges (ammo rounds into a
   part-filled box) mutate counts without entity churn — fine — but any
   flow that *splits* a stack mints a new entity outside our seams. Audit
   during Stage 3 (the unload flow is the known case and already has its
   seam hook); treat any found splitter as a promotion-style mint.
3. **flCanSave misses** — mitigated by centralizing in the helper with
   self-correcting logs (§1.2); the residual risk is transfers that bypass
   the helper. Grep-gate in review: no direct `flCanSave` writes outside the
   helper + the peer-side drop/take seams after Stage 2.
4. **Peer death/respawn semantics.** RESOLVED into §4.1 Death settlement
   (2026-07-25): softcore semantics kept, loot-time PeerDb settlement closes
   the corpse-dupe window that a real avatar inventory would otherwise widen
   from one weapon to the whole loadout.
5. **One-bump discipline across four wire-touching stages** — safe only
   while both installs always run the same build; the wave must land as one
   branch (no cherry-picking a middle stage to develop).
6. **LOAD_LEVEL growth** — +2 bytes/item, noise; listed for completeness.
7. **Multi-peer frontier** for §1.3 — max across connected peers; a peer
   joining *later* with a higher frontier than the session's minted ids is
   impossible (frontiers only vary within bootstrap noise, blocks ~74–88);
   assert-log if violated.

## 8. Branch / testing strategy (§8 risk 4)

Recommendation: **no dual-model session flag.** Both-models-behind-a-flag
doubles every seam in the mod's most-patched flows — the complexity §8
risk 4 warns about would be *caused* by the flag. Instead: the wave lives on
this branch (`refactor/shared-id-space-wave-0`), each stage is a separate
commit with its own in-game gate (above) before the next begins, and each
stage deletes its dead machinery in the same commit that replaces it (no
parallel paths lingering). Rollback unit = git revert of a stage commit.
The stage gates are chosen so the game is fully playable co-op after every
stage — there is no mid-wave state that requires the next stage to function.

Review decisions (2026-07-25, user): §1.3 original session-window proposal
REJECTED (range underuse) and replaced with dead-statics reconciliation per
the user's "look at static ids from a different angle" direction; §1.5
REMOVE reason byte APPROVED; Stage 1 transition-continuity rule APPROVED.
Stage 0 spikes PASSED same day (identity round-trip log-verified; grenade
adopt path unexercised by construction in 2-player sessions — passive gate).
