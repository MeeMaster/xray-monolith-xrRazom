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
| `XrrItemSnapshot` | **SHIPPED Stage 3:** gained leading `u16 item_id` (0xFFFF = identity not shared). One struct, all channels inherit it; populated by `from_item` so no writer can drift. Every reader tolerates the sentinel, so consumers light up one channel at a time. Proto stays 61 — the wave's single bump covers it, and both installs always run the same build. |
| `LOAD_LEVEL` | **SHIPPED Stage 1:** no shape change — the existing per-item `u32 peer_item_id` is re-pointed to the host-minted shared id. The bundle stays on this message because the peer needs the ids before its world is built (see Stage 1 "As built"). |
| `INV_ITEM_OP` | **SHIPPED Stage 1:** key semantics `peer_item_id` → **shared id**; writers unchanged (they already sent `object().ID()`). REMOVE gained the trailing reason byte (§1.5). |
| `PLAYER_ITEM_DROP` | **SHIPPED Stage 2:** shape unchanged; the `peer_local_id` field is re-pointed to the shared id. No LINK echo anymore. |
| `PLAYER_ITEM_PICKUP` | **SHIPPED Stage 2:** shape unchanged; the field is the shared id — the peer sends its OWN object id, and `0` means "identity is not shared for this item, resolve by position and destroy". |
| `WORLD_ITEM_LINK_LOCAL` | **DELETED Stage 2.** Enum slot retired in place as `XRR_RETIRED_0x60`, no renumbering. |
| `STATIC_LIVE_SET` (new) | host→peer join bulk: bitset of live spawn-registry ids (§1.3 reconcile). Ships with Stage 0.5. |
| `CONTAINER_REQUEST/CONTENTS/DELTA` | **SHIPPED Stage 3:** snapshots carry ids; DELTA actions 0–3 address the item by id, snapshot demoted to refresh payload. CONTAINER_REQUEST itself is unchanged (it names a container, not an item). |
| `TRADER_STOCK_RESP/BUY/SELL/DELTA` | **Stage 3 WRITES the id** (inherited from the struct) but no reader consumes it — Stage 4 is a reader-only change. |
| `ALIFE_NPC_INVENTORY` | Same: id written, not read. §6 keeps NPC-mirror inventory snapshot-driven. |
| `PEER_GIVE_ITEM` (gift) | **SHIPPED Stage 3:** carries the shared id; host transfers avatar → avatar / avatar → host actor, recipient adopts. |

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

#### As built (2026-07-26, commit `e4c9eb336`) — four decisions and three engine corrections

**Decisions that differ from the draft above:**

1. **The pickup wire key is the peer's OWN object id**, not a translated host id.
   Under the shared-id model those are the same number whenever identity holds,
   and when they differ the translation is exactly what must NOT be sent: the
   host would transfer an entity into the avatar under an id the peer will never
   use again (every later `INV_ITEM_OP` keys by `object().ID()`), leaving a
   phantom. The peer detects that case from its own mirror map and sends `0`.
2. **Id resolution and position resolution are disjoint, never chained.** A named
   id is answered by that id alone — free-standing + item class + section must
   match, else the host does nothing. The 4 m search is reachable only through
   `0`, and its match is always destroyed, never transferred. Chaining them (the
   obvious reading of "fallback") was actively harmful: the peer names ~640 ids
   the host has not materialised on every world entry as its restore refills the
   actor, so each one paid a full 34 k-object scan *and* gave the matcher a
   chance to destroy a bystander ground item of the same section.
3. **`xrr_promote_leased_id` adopts an unleased-but-free id.** §1.4 only described
   the leased case and a fresh-mint fallback. A peer item can legitimately hold an
   id that is free host-side (its own all.spawn copy after a legacy-destroy
   pickup), and identity there is worth keeping. Only a *taken* id renumbers.
4. **The renumber case emits the transfer echo §1.4 promised.** When the id cannot
   be preserved, the host sends the dropper a targeted `WORLD_ITEM_REMOVE` for its
   stale id and leaves the SPAWN unsuppressed, so it retires the phantom and
   re-adopts as an ordinary mirror. The first implementation suppressed that echo
   and would have leaked one untracked local item per renumber.

**Engine corrections — each cost a gate cycle, all the same mistake as Stage 1's
four (building on what the design asserted rather than what the engine does):**

- **Parentage must be read from the CSE, never `CObject::H_Parent()`.**
  `Process_event_ownership` / `Process_event_reject` rewrite `ID_Parent`
  synchronously (`CLevel::Send` → `Server->OnMessage` is inline), but the client
  object unlinks only when the broadcast event drains from the game-event queue a
  frame later — and a peer's `PLAYER_ITEM_DROP` and the `INV_ITEM_OP REMOVE`
  behind it are handled in the SAME dispatch drain. §1.5's parent test asked the
  lagging side and destroyed the item the drop had just transferred to the ground.
  This is deferred-state seam #5; recorded in `engine_deferred_state_seams`.
- **An item's CSE placement is never refreshed in this game type.** `GE_CHANGE_POS`
  moves only the physics shell; the engine's detach copies the *parent's*
  placement onto the item; and `CInventoryItem::net_Export` returns immediately
  under `IsGameTypeSingle`, so `CSE_ALifeInventoryItem::UPDATE_Read`'s
  `o_Position` write is unreachable. `write_item_fields` broadcasts exactly those
  fields and a host save serialises them, so `xrr_transfer_item` writes
  `o_Position` / `m_tNodeID` / `m_tGraphID` itself on the world branch. (Creature
  CSEs *do* track, which is why the avatar's position was right and its graph
  vertex was the level-entry one.)
- **`CInventory::Take` places an item before notifying its owner**, so
  `MUTATE(SLOT|PLACE)` reaches the host ahead of the ADD that registers the item.
  Every drift-recovery firing ever measured was that false positive, each costing
  a full ~640-item inventory dump.

**Two gaps the gate found, fixed in the same commit:**

- **A picked-up item never entered the possession record**, so it died with the
  avatar at a cross-level transition and the equip channel fallback-spawned a
  duplicate. The tell was an asymmetry: a *rejoin* kept mid-session acquisitions
  (that path re-mints from PeerDb) while a *transition* lost them (that path
  re-reserves from the record — `send_load_level` passes `same_level ? pd :
  nullptr`, so no gear re-mint happens there). `INV_ITEM_OP` ADD now writes the
  record, but only when the avatar physically holds an entity at that id, so
  container/trade/gift ADDs stay ignored until Stage 3; REMOVE erases it.
- **MUTATE now refreshes the record too**, reusing PeerDb as the merge engine.
  PeerDb cannot serve that role at materialise time instead: its lifetime is the
  *world*, so a host level change clears it and rebuilds it from the sidecar under
  arbitrary per-item keys — which is why Stage 1 made the record the id authority.

*Gate result (four sessions + a control run):* **PASS, except the three-player
leg.** One id across peer-pickup → peer-drop → host-pickup, with the peer
resolving the final REMOVE through its section-verified identity path — the job
LINK_LOCAL used to do, now redundant by construction. A peer-cooked
`meat_bloodsucker` promoted at its own leased id, then host-picked-up and released
by identity. Transition while holding picked-up items: `640 − 1 drop + 1 pickup =
641` re-reserved with `0 already taken`, `0 id fallbacks`, **0 fallback weapon
spawns**. Zero LINK bytes, zero fuzzy matches, zero renumber echoes, zero
drift-recovery firings, zero flCanSave mismatches, `0 starved mints`, zero crashes
either side.

**Residuals carried forward:** the CLIENT_READY→materialise window (below);
`MirrorRegistry::release_weapon` now destroys a *real* gear entity at teardown and
broadcasts a REMOVE naming a shared id — structurally blocked by the peer's
free-standing class guard, fix is a "minted by us" flag, belongs with Stage 5's
deletion of the avatar fallback branch; the peer's first ~16 mints of every world
entry are its bolts at local ids 301–682, drawn before the lease grant arrives, so
those specific ids collide with campaign entities; and throwing a bolt does not
exercise the drop path at all (`CMissile::Throw` launches `m_fake_missile` through
the grenade channel and the inventory item never fires `OnItemDrop`).

#### The CLIENT_READY→materialise window — CLOSED, no work needed (re-analysed 2026-07-26)

Feared: a drop landing between the host accepting `CLIENT_READY` and the avatar's
items existing promotes against a **gear reservation** (an id neither leased nor
free), so promotion renumbers it — and materialisation then creates the avatar's
copy as well. One item, two entities.

**That duplicate cannot happen, and the reason is the ADD/REMOVE record write
added above rather than anything aimed at this window.** In the drain, `REMOVE`
follows `DROP` and calls `xrr_forget_avatar_item`, erasing the record entry;
`xrr_tick_possession` runs materialisation *after* `dispatch_pending` in the same
frame, so it reads a record that no longer lists the item and does not create it,
and the orphaned reservation is freed by the leftover loop at the end of
materialise. No interleaving can put materialisation *between* a DROP and its
REMOVE. If materialisation happened to run first, arm 1 simply finds the entity
and it is an ordinary transfer.

What actually remains is one degraded case: **identity is lost for that item** —
it re-enters the world at a fresh id, and the dropper retires its local copy and
re-adopts through the §1.4 echo. Consistent, self-healing, and loud (`in no lease
record and TAKEN`), which makes it its own detector: that line appearing right
after a world entry is the evidence the window is reachable at all.

Reachability is close to nil regardless — the player would have to drop something
in the fraction of a second between their loading screen releasing and the host
materialising. **Decision (2026-07-26): build neither fix.** Recorded here because
the mechanism is non-obvious and the window will look alarming to anyone who finds
it cold.

The window itself is real and worth understanding, since it bounds anything else
that assumes "the avatar's inventory exists once the peer is ready". It is not a
peer-side timing accident: the peer sends `CLIENT_READY` from
`on_local_actor_net_spawned`, i.e. at actor `net_Spawn` during load, and the
engine's loading gate then holds its first update — which is where the ~640-item
restore burst comes from. Meanwhile the host defers that `CLIENT_READY` for
`XRR_TRANSITION_SETTLE_MS = 750` and then needs a few more frames for the avatar's
client object (`switch_online` only queues it). Measured: deferred 31.504 →
replayed 31.743 → materialised 31.807, with the peer's burst at 31.769–31.795. So
materialisation lands *after* the peer's gate released, by design rather than by
accident, and no peer-side gate can close it — the window begins at the peer's own
"I am ready".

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

#### As built (2026-07-26) — awaiting gate

**The audit corrected the Delete list on two of five entries** (§3's list above
was a starting point, not an audit result):

- **`s_pending_release` SURVIVES.** Its comment is right that an id-addressed
  TAKE cannot re-select, but four other users are untouched by Stage 3: the
  0xFFFF fuzzy fallback still destroys; the **peer relay** of another player's
  take still destroys (a third machine's mirror); and the detach + unload paths
  use it as a peer-side multiclick guard (`xrr_container_sync.cpp` :917/:1048)
  around their optimistic local release.
- **`find_matching_container_item` SURVIVES behind the 0xFFFF key** — and needed
  a new guard, see the engine correction below.
- Correctly deleted: nothing yet. The tolerance semantics and the fuzzy path
  stay until their telemetry reads zero (Stage 5), which is the discipline every
  prior stage used.

**Decisions that differ from the draft above:**

1. **`from_item` populates the id, not the call sites.** The Stage 2 identity
   rule ("our own object id IS the shared id, except when the mirror map says
   this local id is a remap") lives in `XrrItemSnapshot::from_item`, so all
   thirteen writers inherit it and cannot drift apart. The map is empty on the
   host, so it costs one lookup and nothing else there.
2. **Every writer sends a real id; consumption is per-stage.** Trade
   (`TRADER_*`) and NPC-mirror inventory (`ALIFE_NPC_INVENTORY`) now carry ids
   that no reader acts on. That makes Stage 4 a reader-only change and gives
   free telemetry meanwhile. `PLAYER_INVENTORY` is untouched — it hand-writes
   its fields and never calls `write()`.
3. **The container TAKE keeps a fallback, and it is NOT chained.** Stage 2's
   "never chain resolve-by-id into resolve-by-position" holds, but a container
   take that silently no-ops is a dupe (the peer already took it locally), where
   a pickup that no-ops is harmless. So: a named id is answered by that id alone;
   when it cannot be honoured the host sends the peer a **corrective contents
   send** — the recovery detach/unload already own — instead of guessing. The
   section matcher is reachable only through 0xFFFF. Volumes differ by three
   orders of magnitude from the pickup case (a deliberate click vs ~640
   restore-sweep ids per world entry), and the fallback's scan is bounded to one
   container instead of the 34 k-object table.
4. **Two booleans, not one.** `on_host` (this machine owns the entity) and
   `can_move` (…and the sender's avatar exists) are separate. A peer whose
   avatar has not materialised lands on `on_host && !can_move`: the take is
   still id-resolved, it just degrades to the pre-Stage-3 destroy instead of
   being mistaken for a peer relay.
5. **The gift ordering is inverted.** `send_peer_give_item` used to destroy
   locally and then send. Under possession that destroys the very entity the
   gift moves: `xrr_release_entity`'s GE_DESTROY is processed inline
   (`CLevel::Send` → `Server->OnMessage`, Level_network.cpp:305) →
   `xrr_on_alife_actor_item_release` → `INV_ITEM_OP REMOVE`, which reaches the
   host **ahead of** `PEER_GIVE_ITEM` and finds the item still in the giver's
   avatar. Now it sends first and tears down after — the same ordering Stage 2
   established for drop, and the reason §1.5's parent test is a no-op here.
6. **Host-as-giver transfers instead of destroying**, so a host→peer gift is one
   entity too and the recipient can adopt its id. Falls back to the destroy when
   the recipient's avatar is not live.

**Engine corrections — the same class as Stage 1's four and Stage 2's three:**

- **`getDestroy()` stopped being the "already gone" signal.** A container item
  taken by a peer is now transferred, not destroyed, so `find_matching_container_item`
  would happily re-select an item already sitting in someone's avatar:
  `CInventoryBox::m_items` is only erased when the broadcast event drains
  (InventoryBox.cpp:70) while `Process_event_reject` rewrites `ID_Parent`
  inline (:76), and a burst from one peer is handled in a single dispatch
  drain. Both the matcher and the reconcile's content capture now test
  `CSE_Abstract::ID_Parent == container`. Deferred-state seam #5 in a new place.
- **`GE_TRADE_BUY` routes to `Process_event_ownership`** (xrServer_process_event.cpp:88),
  which fires `xrr_on_world_item_taken` **before** it writes the new parent
  (xrServer_process_event_ownership.cpp:86). Between the SELL and the BUY the
  item is free-standing, so every owner→owner transfer emitted a
  `WORLD_ITEM_REMOVE` for an item the world-item channel never announced. Peers
  block it structurally (`release_ground_item`'s free-standing guard) — it was
  latent, not fatal — but Stage 3 would have fired it on every take, put and
  gift. `xrr_transfer_item` now suppresses the world-item channel for the
  duration of its owner→owner branch only: transfer-OUT still wants its SPAWN
  (Spike B), and a ground pickup still wants the REMOVE to reach the non-picking
  peers.
- **`Process_event_ownership` validates BOTH ends on the sv-client**
  (:43/:51), so a container take needs the box item AND the avatar to be live
  client objects. The container channel already requires the container online
  host-side (`xrr_send_container_contents` bails otherwise) and box/corpse items
  are always online objects, so this adds no new constraint — but it is why the
  transfer has a legacy-destroy fallback rather than an assert.

**Automatic consequences, worth stating because they are not visible in the diff:**

- A container acquisition now enters the **possession record**. `INV_ITEM_OP` ADD
  calls `xrr_record_avatar_item` only when the avatar physically holds an entity
  at that id (Stage 2's guard); the transfer makes that true, so container and
  gift acquisitions survive a level transition without any new code. Trade ADDs
  stay ignored until Stage 4, by exactly the same guard.
- **§4.1 death settlement becomes live.** Corpse loot of a dead avatar is now an
  id-addressed transfer, so `xrr_note_avatar_item_reject` sees the item survive
  its frame and erases the PeerDb entry. This is what makes the corpse-dupe
  window close, and it is untested until this gate.

**Behaviour change flagged explicitly: corpse looting is opened.**
`UIInventory:IsInvOwner` (ui_inventory.script:693) is wrapped in
`xrr_patch_inventory.script` to accept a peer avatar. Vanilla `IsStalker`
(_g.script:2838) tests clsid against script_stalker/script_actor/stalker/actor,
and `CXrrPeerAvatar` registers its own `xrr_avatar` clsid
(object_factory_register.cpp:260), so `ParseInventory` returned `{}` and a dead
peer's corpse came up empty. Scope is exactly the avatar class
(`XrrPlayers():IsPlayerDummy`), session-gated, everything else answers vanilla.

**Stage 6 carry-forward, implemented:**

- `xrr_note_possession_contended` counts every id-addressed intent that arrives
  for an entity which already moved; `xrr_dump_possession_telemetry` logs the
  breakdown at session end, **zero included**. Host-only — it is the only
  machine where the parent is authoritative. Section is checked before parent so
  an id collision is not miscounted as contention.
- No per-channel arbitration was added. `s_pending_release` is unchanged and did
  not grow a claim.
- Nothing new makes a peer-side take irreversible. **But the audit found one that
  already is**: `actor_on_item_take` → `item_weapon.ammo_aggregation`
  (game_setup.script:533 → item_weapon.script:317) merges same-section ammo
  boxes one frame after any take, rewriting counts and `alife_release_id`-ing the
  surplus. It stays *correct* under Stage 3 (the released id's REMOVE destroys
  the avatar copy, the survivor's MUTATE updates its own), but it means ammo
  takes cannot be revoked, and ammo is precisely what two peers loot from one
  stash. `CInventory::Take` itself does **not** merge (Inventory.cpp:129-230) —
  the engine is clean, the Lua layer is not.
  **UPDATE (2026-07-26, after Stage 6 was replaced by the routing model): this
  stops being a blocker.** It only mattered because revocation needed the taken
  item to still be a distinct removable entity. Under the routing model the peer
  never takes locally, so `actor_on_item_take` — and the aggregation behind it —
  only runs once the host has confirmed. Still worth knowing it exists.

**Why the peer RELAY of another player's take still releases instead of
transferring (asked 2026-07-26).** Under the "one entity everywhere" ideal it
should transfer, and eventually it will — but there is no destination for it
today. On peer B, the destination would be B's mirror of peer A's avatar, and
that mirror's inventory is **snapshot-driven, not delta-driven**: it is populated
only when someone opens its corpse (`CONTAINER_CONTENTS` →
`xrr_reconcile_container(is_corpse=true)`, which resolves because
`register_player_dummy` puts avatars in MirrorRegistry —
`xrr_net_manager.cpp:1150`). Nothing else on B reads it. Transferring now would
add a SECOND writer for that inventory alongside the corpse reconcile — the
two-sources-of-truth smell — and concretely, `CInventory::Take` auto-places
(Inventory.cpp:150-205), so a transferred weapon can slot itself into the
mirror's active slot and fight `ensure_weapon`/`reconcile_active_weapon`, which
is the duplicate-weapon class the Stage 1 gate already caught once.
The cost of releasing is real but bounded: B frees an id the host still holds, so
B's id space diverges from the host's (the §4.1 leak class in miniature), bounded
because B's own mints draw the lease pool above the frontier rather than that
freed campaign-range id.
**Trigger to flip it:** §2.1's channel collapse — when the four verb-channels
become one generic parent-change delta that every machine applies identically,
the mirror follows the entity by construction, there is one writer again, and
this release deletes itself. Not before.

**Named residuals (accepted, each self-healing and logged):**

1. **The relay carries the sender's id, not the host's resolved one.**
   `handle_container_delta` re-broadcasts before it applies, so if a PUT's
   promotion had to renumber (id taken host-side), a third peer adopts an id the
   host does not use for that entity. Its next `CONTAINER_CONTENTS` reconcile
   pairs it through the pass-2 fuzzy fallback and logs it; a TAKE in between
   earns a corrective send. Expected frequency is zero — Stage 2 measured zero
   renumber echoes — and relaying after the apply would mean re-serialising the
   host's outcome, which is Stage 4/5 work.
2. **Container mirrors enter `xrr_mirror_map` only on adopt failure.** Identity
   items record nothing. A fallback entry means a later `WORLD_ITEM_SPAWN` for
   that host id would refresh the peer's *box* item instead of spawning a ground
   one; the next reconcile corrects it. Entries are erased when the item enters
   the peer's own inventory, so `xrr_mirror_map_release_all()` at session end can
   never destroy something the player is carrying.
3. **A gift whose id the recipient cannot adopt** leaves the host's avatar
   holding an entity the recipient keys differently — cosmetic until the next
   transition tears the avatar down. Structurally near-impossible in a 2-player
   session (both peers' ids come from the one host generator and cannot collide),
   loud when it happens.

#### Gate round 1 (2026-07-26) — one CTD, one dupe, both root-caused

**CTD on opening a 1293-item stash — NOT a Stage 3 defect, but Stage 3 made it
reachable.** Six diagnostic cycles; three hypotheses killed by data before the
right one landed. Chain:

1. The peer's own new game runs `game_setup`, which queues every object in the
   `[remove_objects]` config list for **deferred** release
   (game_setup.script:419) — keyed by RAW ID, never validated.
2. The host removed those same objects long ago via *its* `game_setup`, so they
   are absent from its live spawn set. `STATIC_LIVE_SET` therefore classifies
   them as ghosts and releases them **immediately**, freeing their ids.
3. Stage 3's container sweep adopts those freed ids for box mirrors.
4. The still-pending `game_setup` entries resolve the raw ids, find the
   brand-new items, and `switch_offline` them (safe_release_manager.script:30) →
   `Perform_reject` → detached from the box.
5. `s_pending_peer_destroys` sees free-standing items next frame and releases
   them for good. Twelve items vanished from the stash every run; the box then
   re-spawned them at open and the reject storm hit
   `m_items.erase(end())` (InventoryBox.cpp:70 — its `VERIFY` compiles out).

**Two independent subsystems removing the same objects, one deferred and keyed
by an unvalidated id.** Vanilla is safe only because nothing in solo recycles
ids that aggressively.

*Fix (peer-only, session-only, `xrr_patch_client`):* the deferred queue is now
id+section fingerprinted — an id that resolves to a different section, or to
nothing, drops the entry instead of destroying a stranger. Same discipline
`xrr_handle_world_item_remove` already uses, for the same stated reason.
Deliberate divergence: `pending` is not persisted into alife_storage_manager
state (vanilla persists it); on a peer the world is rebuilt every entry and the
queue drains within frames.
*Result:* box 2011 reconciles `kept=1293 spawned=0 released=0 fuzzy=0
adopt_fail=0`, no crash — the container leg passing on its worst-case input.

**Dupe on mirror-NPC corpse loot — a genuine Stage 3 defect.** Stage 3 wrote the
id onto `ALIFE_NPC_INVENTORY`'s wire but never consumed it, so
`apply_inventory_payload` kept minting fresh local ids with **no mirror_map
record** — and "no record" is exactly what `from_item` reads as "identity
holds". The peer therefore named a local id as shared when looting that NPC's
corpse (`container-take: id 39857 (bandit_patch) unresolved … corrective send`),
the host refused it, and the peer kept an item the host still had on the corpse.
*Fix:* `apply_inventory_payload` adopts the wire id and records the translation
on a failed probe. The channel stays snapshot-driven (§6) — it just stops
throwing identity away. Also erases the mirror_map entry when it releases the
NPC's old items.

**The generalisable rule this produced — check it for every remaining channel:**
*any channel that mints without recording makes `from_item` lie.* `TRADER_*`
still has that shape (id written, unconsumed), so Stage 4 inherits it, and until
then peer-side trade takes can be refused the same way.

**Also observed:** contention telemetry fired correctly and for real
(`CONTENDED container-take: money_500_600(18211) expected parent 63788, has 74`,
session-end `1 contended intents`); PUT works
(`transfer wpn_l96a1m(57088): parent 74 -> 2011 (refreshed) flCanSave=1`); the
0xFFFF path works (bolts correctly declared not-shared).

**Note for Stage 0.5:** most of the 584 "ghosts" are the `[remove_objects]` set
— objects the peer's own `game_setup` was going to delete anyway. The reconcile
substantially re-does vanilla's new-game cleanup. That also explains the
430-vs-584 count drift recorded there: it is a race between two removers, so the
split varies per run.

#### Structural limitation surfaced by the gate: minted ids are protected, inherited ids are not

`host_mint_possession_id` mints join gear **above the peer's bootstrap frontier**,
so those ids are free on that peer *by construction* (§1.3). Every **acquired**
item — gift, container take, ground pickup — instead keeps its original host id,
which is typically low (campaign range) and carries no such guarantee. It works
only because a probe succeeds, which in turn depends on Stage 0.5's reconcile
having freed that id first.

Two faces, both real:

- **Host-side (measured, gate round 2):** after the host changes level its
  reloaded world can legitimately own that id again, so
  `xrr_reserve_recorded_gear_ids` finds it taken and materialise falls back —
  `re-reserved 643 … (2 already taken)` → `645 item(s), 2 id fallback(s)`, both
  gifted weapons (`wpn_m98b` 8822, `wpn_bm16` 63790).
- **Receiver-side (user observation, 2026-07-26):** peer A → peer B puts a host
  id inside **B's bootstrap static range**, where B may still hold a live static.
  B's probe fails and identity is never established at all. This is the default
  shape for any low host id — it only works today because the ghost reconcile
  runs first. Multi-peer makes it routine rather than incidental.

**Not a Stage 3 defect** — a limitation of the id model that Stage 3 exposed by
carrying identity further than anything before it. The failure is graceful: loud,
counted, the item survives, only identity is lost.

**Fixes considered and rejected for now:**

- *Re-key on acquisition to a frontier-protected id* — destroy-and-re-mint under
  another name, i.e. exactly what Track B exists to delete.
- *Re-key at the transition fallback* (use `host_mint_possession_id` instead of a
  plain fresh mint, so an item that loses identity once cannot lose it again) —
  tidy host-side, but the peer keeps its old local id, so the two diverge and
  every later `INV_ITEM_OP` phantoms. Needs the §1.4 transfer echo; Stage 5/6.
- *Reserve the peer's ids before the host's world loads* — impossible;
  reservations die with their generator (deferred-state seam #2).

**Decision: measure before building.** Stage 5's telemetry gains one number —
acquired-item identity losses per transition, and (once multi-peer testing
exists) per peer-to-peer transfer. Build against that, not against this.

*Measured (gate round 4, the extreme case): **9 of 1294 acquired items ≈ 0.7%***
after taking a whole 1293-item stash and transitioning. All nine were low
campaign-range ids. Expect the peer-to-peer figure to be materially worse, since
the receiving peer's bootstrap statics occupy exactly that range.

#### Gate round 4 (2026-07-26) — FULL PASS

Take-all of the 1293-item stash, gift both directions, transition:

- **1295 transfers, zero failures, zero flCanSave pre-state mismatches**
- box 2011: `kept=1293 spawned=0 released=0 fuzzy=0 adopt_fail=0`
- peer: fuzzy 0, unresolved 0, crashes 0
- transition: `re-reserved 1924 (9 already taken)` → `1933 item(s), 9 id fallback(s)`
- contention telemetry: `0 contended intents`
- **Arithmetic exact — 640 gear + 1293 taken + 1 gift-in − 1 gift-out = 1933**,
  which is what proves the gift record leak closed.

Leg 4 is the headline: a take-all burst over a stash of duplicates executed as
1293 individual id-addressed transfers, with no fuzzy matching, no re-selection,
and no `CInventoryBox` CTD. That is the exact case the section+condition matcher
could never get right, and it is now trivially correct by id.

Still untested: three-player remove/spawn (carried residual).

**Trap for Stage 4 and anything later (netproto review, 2026-07-26):** three
channels hand-roll the same ~12-field item shape instead of routing through
`XrrItemSnapshot::write()/read()` — `PLAYER_INVENTORY`
(`xrr_player_sync.cpp:1145` ↔ `xrr_rpc_player_sync.cpp:751`), the `LOAD_LEVEL`
gear bundle (`xrr_net_send_level.cpp:70` ↔ `xrr_rpc_join.cpp:271`), and the
PeerDb sidecar (`xrr_peer_db.cpp:361`). All three are internally consistent and
were correctly left alone by Stage 3, but "just add the field to the struct" does
NOT cover them: the next field added to `XrrItemSnapshot` has six more
manually-mirrored sites to remember.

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
(*Corrected 2026-07-27: "restock while a peer has the trade window open" is
UNREACHABLE — the NPC lock is symmetric and excludes every other player,
host included. See the Stage 4 gate notes below.*)

#### As built (2026-07-26) — awaiting gate

**The defect was reproduced first, on the unmodified build, with no code.** Peer
bought `wpn_mk14`(36797) and `wpn_remington700`(36805) from trader mirror 39416,
then transitioned. Four lines tell the whole story:

- `reconcile_trader: npc=39416 kept=527 destroyed=1 spawned=0` — a *join-time*
  trader, so its stock already carried host ids via `ALIFE_NPC_INVENTORY`
  (adopted since `55d811c52`). The buy could have resolved by id.
- peer: `WorldItemRemove: unmapped host=36797 — identity verified` →
  `BLOCKED … parent=0 — not a free-standing item`. The host **destroyed its
  entity** at that id (`detach_and_destroy_item`) and announced it; the peer
  declined because the item is in its hands. Identity broken at that instant.
- peer, next world entry: `lease grant: id 36797 already taken locally —
  dropped` (both ids). The host re-minted the freed ids into the peer's lease
  pool. **One leaked host-band id per bought item, permanently** — §4.1's leak
  class, live.
- host: join `640 item(s), 0 id fallback(s)` → transition `re-reserved 640 …
  (0 already taken)` → `640 item(s)`. Two items bought in between and the avatar
  carries **640, not 642**: `xrr_record_avatar_item`'s "avatar physically holds
  it" guard declined both, silently. Corpse-looting that avatar showed nothing.

So the plan's framing needed one correction: on the `TRADER_*` wire the defect is
**latent** (nothing consumed the id, so no intent was ever refused *there*). It
was live on the channels that already consume ids — the possession record, and
any container/corpse the item later entered.

**The audit corrected the Delete list on 2 of 3 entries** — the same way Stage
3's was wrong on 2 of 5, and for the same reason:

- **`find_tradable_item` and both condition tolerances SURVIVE** behind the
  0xFFFF key. A peer still legitimately reports "identity not shared" (its own
  bolts, any adopt-failed mirror). Deleting them is Stage 5's job, at zero.
- Correctly deleted: nothing. The pending-stock section surgery became id-keyed
  but kept a section arm for 0xFFFF.
- The audit also found a **tenth** mechanism the §0 count of seven missed, and it
  is **dead code**: `s_trade_capture` / `xrr_trade_capture_item` /
  `xrr_trade_commit`. `CUIGameSP::StartTrade` returns at UIGameSP.cpp:184 because
  `ui_inventory.script:62-67 init_mode` sets `flags.ret = true` unconditionally
  (`enable_feature = true`, :16), and `mmTrade` is set only at UIGameSP.cpp:191 —
  past that return. The vanilla C++ trade window never opens in Anomaly, so
  `OnBtnPerformTradeBuy/Sell`, its only callers, are unreachable. The live path is
  `UIInventory:TMode_Buy/Sell` → `On_Item_Exchange` → `npc:transfer_item` →
  `CScriptGameObject::TransferItem` → `xrr_notify_trade_transfer`, one item at a
  time. Left in place (it is not identity glue); flagged for Stage 5.

**Decisions:**

1. **`npc_item_by_id` mirrors `container_item_by_id` exactly**, including the
   section-before-parent order (an unrelated entity wearing this id is an id
   collision, not contention, and counting it as contention would poison the
   number Stage 6 is built against).
2. **BUY = `xrr_transfer_item(item, buyer's avatar)`** — a trade buy, a container
   take and a ground pickup are now literally the same call. The `on_host` /
   `can_move` split is inherited from Stage 3: a buyer whose avatar has not
   materialised still gets its buy honoured, degraded to the legacy destroy.
3. **A named id the host cannot honour earns a corrective STOCK send, never a
   guess.** Same reasoning as the container's corrective contents send: a trade
   take that silently no-ops is a dupe (the peer already took it locally), where
   a pickup that no-ops is harmless. This needed a wire affordance — the peer's
   `STOCK_RECONCILE_COOLDOWN_MS` would have swallowed the correction — so
   `TRADER_STOCK_RESP`'s `flags` byte gained **bit1 = corrective**, a bit that
   was provably always zero before. No shape change, no slot, no proto bump.
4. **SELL: `can_move` gates only the transfer arm.** Promotion needs an id and a
   parent, not an avatar — and "no avatar" is by definition arm 2's precondition.
   The first implementation gated the whole block on `can_move` and dropped that
   case into the fresh-mint fallback, orphaning a shared id with no mirror_map
   record: the "mint without recording" defect, reintroduced by the very stage
   that removes it. Caught by the netproto review.
5. **The host re-stamps the id it actually used** before broadcasting
   (`broadcast_trade_delta_id`). Because the trade deltas are *built* rather than
   relayed verbatim, this closes the container channel's residual #1 for free —
   a third peer adopts the host's id, never a sender's proposal that a promotion
   renumber invalidated.
6. **Pass 2 records the translation.** A section match pairs two entities with
   different ids; without a `xrr_mirror_map_record`, `from_item` reads "no entry"
   as "identity holds" and the peer names an id the host cannot resolve. Rare in
   practice — see the trader-class table below — but the failure mode when it
   fires is the refused-intent dupe.

**Engine facts this stage rested on (each checked at the line, per the method):**

- **`find_tradable_item` needed the CSE parent test** — deferred-state seam #5,
  third occurrence. It used `getDestroy()` as the "already gone" signal
  (:277 pre-change), but a bought item is transferred now, and
  `CInventory::DropItem` erases `m_all` only when the broadcast drains while
  `Process_event_reject` rewrites `ID_Parent` inline. A multi-item buy is handled
  in ONE dispatch drain, so the second item would re-select the first.
- **The destroy scaffolding does not survive the transfer arm.** `GE_TRADE_SELL`
  → `CAI_Stalker::on_ownership_reject` (ai_stalker_events.cpp:97) →
  `CInventory::DropItem` (Inventory.cpp:276-338) already clears
  `m_slots[CurrSlot()]`, calls `Activate(NO_ACTIVE_SLOT, true)` when it was
  active, erases `m_belt/m_ruck/m_all`, nulls `m_pInventory` and calls
  `H_SetParent(nullptr, dont_create_shell=true)`. `drop_slot_before_destroy` and
  the manual container filters exist only because `xrr_force_destroy_object` is
  async; they stay on the legacy arm only.
- **Pass 3 spawns BEFORE the surplus release**, matching `xrr_reconcile_container`:
  GE_DESTROY frees the server id inline but the client object dies a frame later,
  so releasing first would let an adoption land on a dying id — the
  ADOPT-OVER-RELEASED class behind the Stage 3 box-2011 CTD.
- **The peer index must scan `m_all`, the release set must stay `m_ruck`.**
  Advertised stock is ruck-only (:192), but the join `ALIFE_NPC_INVENTORY` spawns
  the trader's items with host ids and `CInventory::Take` auto-places them, so a
  host-ruck stock item can legitimately sit in the mirror's *slot*. A ruck-only
  index would miss it and pass 3 would spawn a duplicate at a taken id. Matched
  non-ruck items are counted (`slotted`) and left strictly alone — refreshing or
  moving them would fight the mirror-weapon stream.
- **`s_restock_snapshots` is now fingerprinted (id + section).** It stored raw ids
  and acted `RESTOCK_DIFF_DELAY_MS` later; inside that window a peer's buy frees a
  host id that `buy_supplies` can immediately re-mint, and the new item would then
  read as "already there" and never be broadcast. `engine_deferred_id_keyed_queues`
  applied. (`s_trade_suppressed_items` has the same shape but is *not* exposed:
  the id it names just moved INTO an inventory and is alive for the whole window.)
- **Traders are stock-less on the peer, so pass 3 is the dominant path.**
  `xrr_patch_client.script:340-350` wraps `trade_manager.update` to seed
  `resupply_time`, so the self-gate never lets `buy_supplies` run, and
  `xr_logic.create_items`/`spawn_items` are NOP'd. Which pass a trader takes:

  | Trader class | Peer's stock source | Pass |
  | --- | --- | --- |
  | `CAI_Trader` statics (Sidorovich) | join `traders()` sweep only — EmitJoinSync Phase 2 filters `CAI_Stalker`, so no inventory payload | trader empty → **pass 3 adopts all** |
  | Stalker traders (barman, Ashot) | `ALIFE_NPC_INVENTORY` at join + stock resp on first open | **pass 1 by id** |
  | Mid-session mirror traders | stock resp only | **pass 3 adopts all** |

  Residual autosaved stock self-heals: it was spawned by a previous session's
  reconcile *at adopted host ids*, so a rejoin pairs it in pass 1 with no churn.

**Latent bug fixed for free:** stock is advertised ruck-only but
`find_tradable_item` searched `m_all`, so a buy could select the trader's
*equipped* weapon. Id-keying makes that unreachable; the same class existed in
`xrr_apply_trader_delta` action 0 against the mirror's equipped weapon.

**Reviews:** netproto-reviewer PASS (0 ERROR; bit1 provably always-zero before,
set on every chunk, re-stamp is data-only, all five TRADER_* four-point
symmetric) — its one WARN became decision 4. Adversarial review clean, no
BUG/RISK. NIT carried to Stage 5: `cse_child_of` / `npc_item_by_id` are
near-verbatim duplicates of the container pair; §2.1's channel collapse is where
they merge or delete, so they were left unshared rather than abstracted now.

**Residuals carried forward:**

1. **The `xrr_on_actor_item_take` map erase widens the fallback desync.** On a
   trade take the seam erases the mirror_map entry (xrr_net_manager_send.cpp:1442)
   so session-end `release_all` cannot destroy a carried item — but for an
   *adopt-failed* item that erase also deletes the proof that identity was never
   shared, so `from_item` reports the local id afterwards. Pre-existing (Stage 3
   set it for containers); Stage 4 routes more traffic through it. Same family as
   the Stage 5 MUST-FIX.
2. **Trader money is unchanged by peer trades** — the host's trader never debits,
   and the delta broadcast carries the host's stale figure back. Pre-existing,
   untouched, named here because the gate will see it.
3. **Three-player delta exclusion is untested**, as on every prior stage.

#### Gate round 1 (2026-07-26) — buy/sell PASS, restock FAILED

Everything id-keyed passed on the first run. `reconcile_trader: npc=41372
kept=527 spawned=0 spawn_fail=0 fuzzy=0 adopt_fail=0 slotted=0` — every one of a
527-item stock paired by id. Both directions executed as transfers:

```
transfer equ_military_pack(33774): parent 19758 -> 74 flCanSave=0     BUY
transfer wpn_mk14(36797):          parent 19758 -> 74 flCanSave=0     BUY
transfer kit_hunt(44911):          parent 74 -> 19758 (refreshed) flCanSave=1   SELL
```

`wpn_mk14(36797)` is the same item that leaked its id in the reproduction run —
it is now one entity moving between two parents. `0 contended intents`, no
crashes, no fuzzy, no unresolved.

**Restock failed: the peer kept the old stock and never saw the new.** Root
cause is not in Stage 4 — it is that our restock sync was built for the wrong
shape of restock. `buy_supplies` → `CPurchaseList::process` **begins** with
`owner.sell_useless_items()`, which `DestroyObject()`s the trader's existing ruck
(purchase_list.cpp:20), and only then spawns the new stock (:68). A restock is a
**wholesale replacement**. Two consequences, both pre-existing:

- `xrr_tick_restock_diffs` was **add-only** — it broadcast `TRADER_DELTA` action 1
  for items missing from its snapshot and never action 0 for the destroyed ones,
  so the peer kept the old stock by construction.
- `xrr_host_restock_schedule`'s fast check bailed when
  `se->children.size() <= snapshot_count`, which assumes growth. With
  destroy-then-respawn that is not guaranteed, and the peer log shows **zero**
  `apply_trader_delta action=1`, so the resync was most likely swallowed there
  and nothing was emitted at all.

**Fix (user decision 2026-07-26): a restock is a RESYNC, not a delta stream.**
The delta machinery is replaced by a full corrective stock resend to exactly the
peers holding a mirror of that trader (`s_stock_recipients`, populated in
`xrr_send_trader_stock`, pruned on peer disconnect because connection handles
recycle). This is strictly better than fixing the diff in place: the id-keyed
reconcile pairs survivors, adopts the new items and releases the surplus in the
**spawn-before-destroy** order a delta batch cannot guarantee — a re-minted id in
a REMOVE-then-ADD batch would be adopted while its old object was still being
torn down, the ADOPT-OVER-RELEASED class. Deleted with it: the add-only diff, the
`children.size()` growth check, `RestockSnapshot` and its id+section fingerprint
(added earlier this stage for a diff that no longer exists), and one of the two
engine hooks — `xrr_host_restock_snapshot` is gone from `script_game_object3.cpp`
and from `xrr_engine_bridge.h`. The growth check needed no replacement:
`trade_manager.update` already returns before `npc:buy_supplies`
(trade_manager.script:137-154), so reaching the hook means a real restock ran.

**A latent CTD found while wiring that up, fixed in the same change.**
`get_active_box_ui` (xrr_net_client.script) gates on `gui.mode ~= "loot"`, so the
trade window never received the debounced UI refresh. Anything that destroys a
mirror stock item under an open trade window therefore leaves Tronex's cells
holding freed `PIItem` pointers, and the next click hits a freed object.
`on_container_ui_refresh` now accepts trade mode and dispatches to
`TMode_RefreshInventories`; both `reconcile_trader_inventory` and
`xrr_apply_trader_delta` schedule it. Reuses the container channel's existing
mechanism rather than adding a parallel one.

**Reachability of that hazard, corrected (user, 2026-07-26).** Not via restock:
for a stalker trader `trade_manager.update` is called from `xr_motivator.script:426`,
inside the **`use_callback`** — it fires when someone talks to the NPC, not on a
timer — and the NPC dialog lock exists to stop the host doing that while a peer
trades. (`CAI_Trader` statics differ: `bind_trader.script:38` ticks periodically.)
Players also cannot sleep with the UI open, so the sleep scenario cannot produce
it at all. **The reachable path is `xrr_apply_trader_delta` action 0** — it has
always called `detach_and_destroy_item` on the mirror when the *other* player
buys from the same trader, so the hazard is pre-existing and unrelated to the
resync; the resync merely made it visible. Gate it that way (peer's window open,
host buys from the same trader), not by trying to time a restock.

**Residual:** a peer that changes level leaves a stale entry in
`s_stock_recipients` until the host's own level change clears it, so one wasted
corrective send can reach a peer whose trader mirror no longer exists. It lands
in `s_pending_stocks` and is dropped by the peer's next `xrr_trade_sync_clear`.

#### Gate round 2 (2026-07-26) — resync PASS, one defect of mine

Buy and sell are unambiguously working, including in bulk: a 19-item ammo
purchase executed as 19 transfers in a single frame (`21:00:43.410`) and a
multi-item sell in the next (`21:00:44.258`), all with correct `flCanSave`.
Across the whole session: **zero** `host_process_buy: item not found`, zero
`unresolved`, zero `id collision`, zero `adopt_fail`, `0 contended intents`, no
crashes. Every trade intent resolved by id.

The restock resync fired exactly as designed:

```
host  send_trader_stock: npc=19758 items=515 chunks=20 (corrective)
host  restock_resync: npc=19758 -> 1 peer(s)
peer  reconcile_trader: kept=472 destroyed=79 spawned=43 fuzzy=471 adopt_fail=0
```

**But `fuzzy=471` of 515 is a defect in this stage's own pass 2.** A restock
destroys the host's entities and mints new ones, so every snapshot named an id
in a range the peer had never seen (50076+ against the peer's 29xxx/30xxx
mirrors). Pass 1 could pair nothing — correctly — and pass 2 then section-matched
471 items onto stale mirrors and recorded each as a mirror_map fallback,
permanently demoting them to `0xFFFF` for every later intent. The stock *content*
was right; the *identity* was thrown away wholesale, which is the one thing this
stage exists to prevent.

Root cause is a rule this stage's own audit quoted and then broke: **never chain
"resolve by id" into "resolve by section"** (Stage 2). A named id the peer cannot
find means *new entity*, not *find something similar*. Pass 2 is legitimate only
for `item_id == 0xFFFF`, which is what it was written for — the mistake was
letting named ids fall into it.

*Fix:* pass 2 skips any snapshot carrying a real id; those go to pass 3, which
spawns them and adopts the host id. The mirror_map record added to pass 2 in the
initial build goes with it — for an unnamed item there is no host id to translate
to, so `from_item` already reports `0xFFFF` by the same path the host used.
Expected shape next run: a restock reconciles as `kept≈1 spawned≈514
destroyed≈526 fuzzy=0`, with `adopt_fail` reporting how many of the host's new
ids the peer could not take (the known inherited-id limitation, a Stage 5 input,
not a new defect).

**Note for Stage 5:** `xrr_reconcile_container` pass 2 has the identical
unrestricted shape. It measured `fuzzy=0` because container contents are never
wholesale-replaced, so it has never been exercised — but the rule violation is
the same and should be closed there too.

#### Gate round 3 (2026-07-26) — identity PASS; a 3-minute peer freeze that was the DIAGNOSTICS

The pass-2 restriction did exactly what it was supposed to:

```
peer  reconcile_trader: kept=1 destroyed=529 spawned=499 spawn_fail=0 fuzzy=0 adopt_fail=0
```

**fuzzy 471 → 0, and `adopt_fail=0`** — every one of the host's 499 freshly minted
restock ids was free on the peer and adopted. A restock now preserves identity
end-to-end instead of demoting the whole stock to mirror_map fallbacks.

But the peer froze for ~3 minutes afterwards (host-side marks:
`restock_resync` 21:12:30 → `MARK_PEER_STILL_IN_FADE_IN` 21:13:29 →
`MARK_PEER_FINALY_AWOKE` 21:15:18). **Cause: 536 full symbolised stack traces in
the peer log**, not the entity churn. `xrr_on_alife_entity_release`
(`xrr_alife_send.cpp:702`) emitted an **uncapped** `LogStackTrace` for every
released entity whose id had been adopted this world-entry — each one a stack
walk resolved against a 27 MB PDB.

That tap is XRR_DIAG from the Stage 3 box-2011 investigation, and its own comment
claimed it "fires only for adopted ids, so it is quiet unless it is the answer".
That was true when an adopted id meant a container mirror and nothing released
those in bulk. Stage 4 adopts a trader's entire stock and then legitimately
releases it on the next restock, so the tap went from silent to 529 walks in one
frame. It also explains the milder freeze the user reported in round 2, where
only 79 items were destroyed.

*Fix:* cap it at 4, exactly like the reject tap already does
(`xrr_world_items.cpp:450`). The one-line `Msg` stays uncapped — it is cheap and
still names every release. This keeps the instrumentation (which is deliberately
retained until every stage is done) while removing the pathology; the first few
stacks are all the tap was ever for.

**Generalisable:** the two XRR_DIAG stack taps were written when the events they
watch were rare. Every stage that makes an event common must re-check the
diagnostics attached to it, not just the logic — a diagnostic whose cost scales
with a newly-bulk operation is a performance defect in the feature that made it
bulk.

#### Gate round 4 (2026-07-26) — PASS

```
host  send_trader_stock: npc=19758 items=513 chunks=20 (corrective)
host  restock_resync: npc=19758 -> 1 peer(s)
peer  reconcile_trader: kept=1 destroyed=516 spawned=512 spawn_fail=0 fuzzy=0 adopt_fail=0
host  avatar 148 given a real inventory: 640 item(s), 0 id fallback(s)     [join]
host  re-reserved 647 recorded gear id(s) … (3 already taken)              [transition]
host  avatar 11582 given a real inventory: 650 item(s), 3 id fallback(s)
host  contention telemetry (session end): 0 contended intents
```

- **Restock preserves identity end-to-end**: a 513-item wholesale replacement
  reconciled with `fuzzy=0 adopt_fail=0`.
- **The original defect is closed.** The reproduction run was `640 → 640` with two
  bought weapons silently dropped from the possession record; it is now
  `640 → 650`, so trade acquisitions survive a level transition.
- Stack traces 536 → 8; the ~3-minute peer freeze is gone (user-confirmed).
- Zero `unresolved`, zero `id collision`, zero `item not found`, zero flCanSave
  pre-state mismatches, no crashes either side.

**The 3 id fallbacks are the known inherited-id limitation.** 3 of ~10 acquired
items here, against 9 of 1294 in Stage 3 — and that Stage 3 figure came from a
take-all of a 1293-item stash, so the class is **any acquired item, not trade
specifically** (user, 2026-07-26). Trade is simply a second confirmed source, not
a worse one; the two rates are not comparable at these sample sizes and nothing
here says trader ids are more exposed than container ids. What Stage 5 needs is
the mechanism (an acquired item keeps its original low host id, which has no
frontier protection), which both channels demonstrate equally.

**`xrr_reconcile_container` pass 2 fired twice** (`wpn_val_1p29` host 38979 →
local 42704, `ammo_7.62x25_p_bad` host 49765 → local 51212, both in container
40214). It is the same unrestricted shape Stage 4 just fixed in trade, and it is
no longer measuring zero — closing it is now a live Stage 5 item, not a
theoretical one.

**The trade-window refresh leg is UNREACHABLE, at ANY player count — corrected
2026-07-27.** The original note here (user, 2026-07-26) said the NPC lock stops
the *host* opening a trader a peer is using, and concluded that the paths which
destroy a mirror stock item under an open trade window therefore "need a third
player". The first half is right; the conclusion is **wrong**, and a third player
does not unlock it either. The lock is symmetric and universal, verified at the
call sites: the host checks `xrr_talk_host_is_locked` and returns before opening
dialog, then takes the lock itself via `xrr_talk_host_lock`
(`actor_communication.cpp:149-155`); peers go through the same exclusive
`xrr_npc_lock_try`; and `xrr_npc_lock.h` states the contract outright —
"Prevents two players from talking to the same NPC simultaneously. Covers both
trade and quest dialog." **No two players, in any combination, can hold one
trader's window open at the same time.**

So what the refresh guards is a **race**, not a reachable steady state: player A
closes the window (lock released), B opens it, and A's still-in-flight
`TRADER_DELTA` action 0 lands while B's window is up, leaving Tronex cells
holding freed `PIItem` pointers. That cannot be staged deliberately — do not
spend a gate session trying. It ships as defence-in-depth; if a crash-on-click
near a trader ever appears, this is the first suspect.

**Still untested:** three-player remove/spawn exclusion (the broadcast
sender-exclusion logic has never run, since with two players "everyone else" and
"the other player" are the same set), peer-to-peer transfers, and the relay
paths — to be covered in one dedicated session. The trade-window refresh is NOT
on that list any more, per the correction above.

**Diagnostics cost, measured for the strip decision:** peer log 31 k lines, of
which `peer-destroy` 6707, `ADOPTED-ENTITY RELEASED` 558, `census` 69,
`ADOPT-OVER-RELEASED` 54. The first two answer questions that Stage 3 closed and
now merely narrate bulk operations; the last two are still detectors. Recommended
strip scope is those first two only, in a commit of its own with no behaviour
change in it.

### Stage 5 — glue removal + measurement (no wire)

**MUST NOT BE SKIPPED — carried from Stage 3's gate (2026-07-26).** The
materialise fallback for an inherited id that the host's reloaded world re-took
is worse than "identity lost, item survives", and the gate measured it at
**9 of 1294 acquired items (0.7%) on one transition**. What actually happens
(`xrr_possession.cpp` ~:506-529): the host fresh-mints and **re-keys its own
record to the new id**, and the peer is never told. The mirror map is NOT
involved — that is peer-side and empty on the host. So the pair desynchronises
permanently:

- the peer keeps addressing the item by the OLD id, so `INV_ITEM_OP`
  MUTATE/REMOVE both resolve to nothing and **no-op forever** — the avatar's copy
  never updates and is never destroyed;
- the record holds an entry the peer can never address, so it re-materialises on
  every later transition and can collide again;
- **corpse loot of that avatar shows a stale item the peer may no longer own** —
  looting it duplicates a real item into the world. That surface only exists
  because Stage 3 opened corpse looting, so it is new.

Two options, in increasing cost:

1. **Don't materialise on collision** (one line): skip the spawn and drop the
   record entry instead of minting at an unaddressable id. The avatar then simply
   lacks those items rather than holding stale ones — no dupe surface, nothing
   lost that was not already lost (the peer keeps its item, PeerDb still carries
   it, so a rejoin restores it and §4.1 softcore semantics hold). Strictly better
   than today and needs no new mechanism.
2. **Re-key AND tell the peer** via a §1.4-style transfer echo — correct, but
   wire work, and it is the only option that actually preserves identity.

Decide against the measured number; do not let it fall off the list.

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

#### As built (2026-07-27) — the audit turned the stage inside out

**The deletion list was wrong on four of six**, the same way Stage 3's was
wrong on two of five and Stage 4's on two of three, and again by naming things
that must SURVIVE. Measured, not reasoned:

| candidate | telemetry | verdict |
| --- | --- | --- |
| pickup 4 m fuzzy fallback | `pickup FUZZY` 0 | **SURVIVES** — reachable via `wire_id = 0`, and the race is live: 171 adopt fallbacks in the measurement session |
| drop legacy mint path | — | **ALREADY GONE** — Stage 2 deleted it; what remains is `xrr_promote_leased_id`'s last-resort renumber |
| `spawn_weapon_entity` avatar branch | `FALLBACK weapon spawn for avatar` 0 across a light and a heavy session | **DELETED** (`83e0fedc0`) |
| container fuzzy fallback | `container-take FUZZY` 0 | **SURVIVES** — same 0xFFFF class |
| trade fuzzy + `find_tradable_item` + tolerances | 0 | **SURVIVES**. One sub-case IS provably unreachable (the peer-side delta apply needs the HOST to send 0xFFFF, and `broadcast_trade_delta_id` re-stamps a real id) — but that rests on "the host's mirror map is always empty", and `handle_player_grenade_link` records into it with **no host guard**. Unproven invariant, so not deleted |
| world-item STALE MAP guards | 0 | **SURVIVES** — the plan's justification is factually wrong. Their comments say "host id recycled while its old remove was suppressed or lost"; host ids still recycle on genuine destruction, so the race is live |

So the stage is overwhelmingly **fixes**, not deletions — and the fixes it
produced were nowhere in the plan. Every one came from the same root: something
crossing a boundary in the wrong order.

**The MUST-FIX, resolved differently than either option on the table.** The
plan offered (1) don't materialise, or (2) re-key + echo. A third option won,
because instrumentation showed *why* the id was taken: at the alife-load seam
**0 of 5278** recorded ids were taken, while **69** had been taken by
CLIENT_READY. The host's own level start was minting into the free list in
between. Reservation moved to `xrr_on_alife_load`, the instant
`CALifeStorageManager::load` returns — the generator's allocated set is exactly
the save's ids (`alife_storage_manager.cpp:157`) and nothing else has minted
(`Level().OnAlifeSimulatorLoaded()` is the next statement). Option 1 stayed as
the residual handler for the save-resident case: the item is not created, and
the PeerDb entry is kept **at the id the peer keys by**, so a rejoin re-mints it.
Option 2 was rejected on CLAUDE.md grounds — its only implementable forms are
destroy-and-respawn in the player's hands, or a host-side alias table, i.e.
`mirror_map` re-invented on the host.

**Ordering defects found and fixed, in the order they were found:**

1. `dispatch_pending_join` re-queued held messages BEHIND everything that
   arrived during the drain (`b4a4bd460`). Also the real reason the ghost count
   drifted 430 vs 584 between identical joins — it depended on thread timing.
2. That fix did **not** move the static number (27 → 31), so `STATIC_LIVE_SET`
   was made join-flow (`7f0d4f7c5`): the ordering the plan always required is now
   structural instead of hoped-for. Static-class fallbacks **31 → 0**.
3. Gear ids re-taken at the alife-load seam (`5a477e2a4`).
4. Container reconcile pass 2 restricted to unnamed ids (`4f2949864`) — the same
   rule Stage 4 fixed in trade, no longer measuring zero.
5. Avatar weapon fallback deleted (`83e0fedc0`) — a hard prerequisite for 6.
6. Materialise drops an unaddressable item instead of minting one (`643dc6c0a`).

**A save load loads two DIFFERENT worlds, and that cost a CTD to learn**
(`1a118acb6` records it). Deferring the bundle mint to the host's loaded world
was implemented, blew up (1236 `Object with ID already exists`, adopt fallbacks
171 → 1286, peer CTD), and was reverted: the host loads the target save while
the peer reloads its own autosave, so ids free in one are occupied in the other.
It only became correct once the peer ALSO took the fresh path (`7771e6a89`) —
`fresh_rejoin = same_level || auth_replace` — which restores the one guarantee
`host_mint_possession_id`'s frontier bound actually makes: that it describes an
all.spawn world. **The two are one mechanism and the header says so.**

That reintroduced a ~2.8 s window where the peer kept playing a discarded world,
closed by splitting LOAD_LEVEL into detach + bundle (`f56da1823`, proto → 62,
`XrrLoadKind` on the byte that was a bare auth-replace bool). netproto-reviewer:
0 ERROR, 3 WARN, all addressed — including a real latent trap, `rd.good()` being
`p <= end` and therefore true on an exhausted reader, so a bundle-less message
ran the whole optional block and called `set_pending_restore` with an empty
inventory AND `auth_replace = true`.

**Two teardown deletions that turned out not to be cleanup** (`420ae25fa`,
`b8bd1d9d3`). `xrr_mirror_map_release_all` and `destroy_session_mirrors` both ran
at `end_session`, which every path reaches a frame or two before the peer is
kicked to the menu — so the engine destroys those entities anyway, exactly as at
every level teardown. The second was also **actively wrong**: it released
asynchronously (GE_DESTROY) while clearing `m_mirrors` immediately, which is the
precise pattern `reset_level_state` was restructured to avoid after the
2026-07-13 CTD. `end_session` was the last place still doing it backwards.
Consequence: the `xrr_on_actor_item_take` map erase has lost one of its two
justifications, and the survivor is a defect (see §remaining).

**The dominant id consumer was scaffolding, not items** (`9cae96f98`). The engine
has no "spawn into an already-online parent" call, so both online-parent paths
build a temp CSE, write its packet and destroy it. The temp was spawned WITHOUT a
requested id and overwritten afterwards — so on a peer it drew from the lease pool
(`PerformIDgen(0xffff)` → `xrr_lease_draw`) while the packet carried the host's id,
and `FreeID` returned it to the engine generator, never to `s_peer_pool`.
**One leased id lost per ADOPTED item**, invisible in every counter because the
item's identity came out perfect: the better adoption worked, the faster the pool
drained. `spawn_item` has taken `xrr_requested_id` since Wave 0 and the OFFLINE
branch three lines above already passed it. Also fixed a name/id mismatch —
`set_name_replace` bakes the id into the name *before* the old overwrite.

This is the finding that killed the "third source" theory. The mint census read
as NPC inventory sections (`monolith_patch` ×197, `device_pda` ×47, ammo, parts)
because each throwaway temp is created from the item's own section. They were
never loadouts: `CSE_ALifeHumanAbstract::spawn_supplies` already returns early on
a peer (`alife_human_abstract.cpp:86-88`).

#### Gate — full pass (2026-07-27)

Heaviest session run: 8 world entries, 193 mirror spawns, stash take-all
(1293 spawned), 211 container reconciles, 12 corpse loots, a 476-item restock,
**1517 possession transfers**, avatar inventories to 1952 items, trade both
directions, transitions and save loads at several points.

| metric | before this stage | after |
| --- | --- | --- |
| Identity lost per transition | 553 | **0** |
| Identity lost per save load | silent + permanent | **0** |
| Starved peer mints | 897 / 853 | **0** |
| Peer session mints | 3583 | **352** |
| Lease-grant drops | 677 | **0** (no refill ever requested) |
| Adopt fallbacks | 171 | **9** |
| Static-class fallbacks | 27–31 | **0** |
| `reconcile FUZZY` | 5 | **0** |
| `container-take` / `trade-buy FUZZY` | 0 | **0** |
| `taken_at_ready` / `not_materialised` | 553 | **0 / 0** |
| Contended intents | 0 | **0** |
| Peer spawn collisions / crashes | — | **0 / 0** |

`taken_at_load` also went 2330 → 0 (`ca3a3d93e`): a save load re-mints the whole
bundle moments later, so re-reserving the outgoing world's ids was work undone
immediately AND counted every coincidence as a collision — an alarming number
next to `not_materialised=0`, in the one counter Wave 3/4 is judged on.

**§2.1 re-audit — the melt has NOT happened, and that is the honest result.**
`xrr_container_sync.cpp` 1454 → 1822 (+25 %), `xrr_trade_sync.cpp` 1141 → 1432
(+26 %), because every stage added the id-keyed path *alongside* the fuzzy one and
kept the latter until its telemetry read zero — the discipline that just told us
five of six candidates must survive. The identity-arbitration subset Stage 5 could
delete is ~126 lines (6.9 %), ~216 (11.9 %) counting deferred-state and TTL
machinery. Not a third. §2.1's figure counted the broadcast-scheduling machinery
Stage 3 explicitly ruled out of scope. **The melt is Stage 6's channel collapse.**

#### Remaining before Wave 3/4 can delete `mirror_map` — ALL CLOSED 2026-07-27

**STAGE 5 IS CLOSED.** Every item this section listed as open is done, and the
number Wave 3/4 is judged on — adopt fallbacks per session — now measures **0**.

1. ~~**Pre-grant peer mints (8 of 9 fallbacks, all `bolt`).**~~ **DONE exactly as
   proposed**: the starter pool moved onto `LOAD_LEVEL` (`280c143c2`, **proto 63**).
   The lease is minted inline and stashed on receipt, then reserved at
   `net_start2` before the peer's first update, so nothing mints pool-less any
   more. Measured: the CLIENT_READY grant used to arrive 463 ms *after* the peer's
   world went live; fallbacks 1757 → 2, starved 0 on every entry.
2. ~~**`mlr_strelok_item_01` (1 per session) — recommend accepting.**~~ **Not
   accepted — fixed** (`edc3e9e0f`). It was never a quest-item special case but
   one instance of a whole class: `spawn_supplies` children carry
   `m_tSpawnID = -1`, so `STATIC_LIVE_SET`'s spawn-id bitset was structurally
   blind to them, and a mature host recycles those ids while the peer rebuilds
   them from all.spawn every entry. The `[spawn]`-children sweep releases them at
   the same seam; the class is gone.
3. ~~Dead C++ trade-capture path~~ — **DELETED** (`62e2fd969`); no references to
   `s_trade_capture` / `xrr_trade_capture_item` / `xrr_trade_commit` remain.
4. ~~`xrr_on_actor_item_take` mirror-map erase~~ — **RESOLVED** (`ae69dfdb3`): the
   row is now KEPT, with the reasoning at the seam. For an adopt-failed item that
   row is the only record that identity was never shared, and erasing it made
   `from_item` report the local id as shared for every later intent.

**Everything else the 2026-07-27 wave found and closed** (none of it predicted by
this plan — all surfaced by gate runs): the peer lease dying with the host's
generator on its own alife load (`be907da32` — re-take, never free, the same
seam-rule gear already had); the non-alife engine NPC bolt, invisible to every
id-keyed lookup because it has a server entity but no registry entry
(`a0e72d8c7` — `xrr_server_entity`); a stale `host_directed_level_change` arm on
the save-load bundle that made a peer's scripted travel transition ALONE
(`ac1affd8a`); an unchecked `vfFreeID` into a rebuilt generator (`392911561` —
pool world-generation stamp); dynamic anomalies, the last position-matched
channel and the only remaining place a peer minted a *persistent* world entity
from its own generator (`faf950e58`, **proto 64** — host id + `flCanSave=FALSE`);
and the `all.spawn` fingerprint at HELLO (`c7abce989`, **proto 65**), closing the
last unverified input to the id space.

**Final numbers (heaviest gate + the anomaly gate):** adopt fallbacks **0**,
starved mints **0**, contended intents **0**, `not materialised` **0**, `fuzzy`
**0**, crashes **0**. Lease grants `2048/2048`; lease-grant drops down to ~2 per
session (the peer's own carried-over world, harmless at 0 starved).

**The invariant the wave establishes: no channel mints a persistent world entity
from the peer's own generator.** Verified by audit, not assumption — only three
`xrr_create_direct` bypass sites exist (shadow NPCs, non-persistent;
level_changer/explicit-id, which adopts; dynamic anomalies, now fixed), and
`alife():create` / `spawn_item` are gated on a peer.

**One known, quantified, deliberately-unfixed residual:** `randF()` is inclusive
of 1.0, so the `[spawn]` handler's `randF(1.f) < p` skips an item 1-in-32768 even
though no `[spawn]` block in `all.spawn` uses `prob=` at all — ~0.29 % per world
build, and a skip shifts every later id. Fix is one condition but is
unconditional and touches solo behaviour; user declined for now. Mitigated by the
per-entry divergence alarm (`WORLD-BUILD DIVERGENT` at ≥32 fallbacks), which this
failure would trip in the hundreds.

**Wave 3/4 entry criterion is therefore MET for two players.** The remaining gate
is the three-player session — see `xrr_multipeer_log_analysis_prompt.md`.

#### Three-machine gate — DONE 2026-07-28 (host + 2 peers, three sessions)

Two defects found and fixed, both multi-peer-only, both re-gated
(`a3961a880` join `is_ready` gate, `500103bbc` own system PDA + colocation
guard; no proto bump). Session 3 added NPC kills/looting and a deliberate lease
drain attempt: 10 deaths → 10 corpse reconciles per peer all
`adopt_fail=0 fuzzy=0`, 79 box reconciles per peer, 1784 possession transfers,
9 peer→peer gifts all `moved=1`, contention 0, gear census all 0, 0 crashes.

**One fallback class survives: a stale-mirror ORDERING defect.** On NPC death the
engine ejects the NPC's items; non-weapon items are re-parented back into the
corpse and **the active weapon legitimately stays on the ground** (vanilla — see
the comment at `xrr_world_items.cpp:456`, and the one-frame broadcast defer that
exists to filter the items which do go back). So the host is right to broadcast
`WORLD_ITEM_SPAWN` for the weapon. The peer cannot adopt that host id because
**its own stale copy — the mirror NPC's inventory item at the same id — is still
parented to the mirror**, and the only thing that releases it is the corpse
reconcile, which runs **262 ms later**. Destroy-after-adopt: the inverse of the
spawn-before-destroy ordering every reconcile depends on. The fallback-minted
entity is not a phantom — it is the ground weapon wearing a fallback id.
Deterministic (both peers, same host id, same millisecond), 1 per
corpse-with-active-weapon.

**Proof, and a correction worth keeping.** An earlier version of this section
called it a "redundant delivery" and prescribed host-side suppression of the
spawn. That was wrong, and the fix would have **deleted the weapon from both
peers' worlds**. What settled it was not more code reading but one log line:
next world entry the same weapon arrives in the `JOIN_WORLD_ITEMS` bulk (bare
`[LSS] Spawning object [wpn_sig55019741]`, no `census`, no `spawn #N … into=`)
and adopts its host id **cleanly**, because by then no stale occupant exists.
Ground path, not container path — the corpse never had it. Third
confidently-argued wrong theory in this refactor; same lesson as the first two.

**The fix is Wave 6's verb in its detach-to-world direction** — move the existing
entity from the mirror NPC to the world — so Waves 3+4 sit *behind* Wave 6, not
in front of it. The narrow alternative (release the stale occupant inside
`spawn_ground_item`, then adopt) would zero the counter without the verb, and is
deliberately rejected: one more guard on a hand-rolled substitute for an
ownership change.

**The lease could not be dried out, for a structural reason:** peak draw 251 of
2048 (12.3 %), 0 starved, no refill ever requested, and the pool is **cleared
and re-granted at every world unload** — so every transition or save-load resets
the drain. Draining needs ~2048 mints inside ONE world entry. The refill path
and the lease sender-identity checks therefore remain unexercised.

### Stage 6 — peer actions become requests: the vanilla routing model

> **ORDERING, 2026-07-28: Stage 6 is LAST, and it now has a hard prerequisite —
> Wave 6, the peer-side re-parent verb** (see `xrr_shared_id_space.md` §7).
> Stage 6's whole mechanism is that the originator stops acting locally and
> receives the result through the same broadcast everyone else gets — *you just
> stop excluding the sender*. If the receive path is still destroy+create, that
> turns every peer take into an entity-churn event, where today acting locally
> moves the entity correctly. **Stage 6 built before the verb is a regression,
> not merely an early one.** With the verb in place, the receive path becomes
> equivalent to what local action already does and Stage 6 reduces to pure
> routing.

**Supersedes the original Stage 6 (first-wins arbitration + revocation), user
decision 2026-07-26.** That design tried to make a speculative local action
*undoable*. Vanilla never speculates, so it never needs to undo — and the CLAUDE.md
rule is that a hand-rolled substitute for a mechanism the engine already has is
the smell, not the cost of the feature. Revocation was the substitute.

#### The rule

**On a peer, an action targeting an item the peer does not own is an intent, not
an act.** It is forwarded to the host; the host performs the *vanilla* operation
on its authoritative entity; the peer's world changes only when the result
arrives on that domain's existing channel.

One predicate decides it, and the codebase has already discovered it three times
independently — `xrr_patch_client.script`, all three testing `parent:id() ~= AC_ID`:

| Feature | Line | What it does today |
| --- | --- | --- |
| `utils_item.detach_addon` | :154 | **forwards** the intent (CONTAINER_DELTA 2), local otherwise |
| `UIInventory.Action_Unload` | :173 | **forwards** the intent (CONTAINER_DELTA 3), local otherwise |
| `item_parts.func_disassembly` | :185 | **refuses** — "take it into your inventory first" |

Three features, one predicate, written out three times; and the third one is a
**capability gap wearing a UX message**, because there was no generic mechanism
to forward it to. That is §2.1's growth law showing up in a second dimension: not
"one seam per mutation type in a container", but "one bespoke forward per action
type a peer can perform on something it does not own". Take/put/pickup/drop are
the same class — they just do it backwards (act locally, then signal) because the
peer's own in-process server answers its own request.

The precise line is **ownership, not distance**: an item in the peer's own
inventory stays fully local (§4.3 — the peer owns the *state* of what it holds;
only its *possession* is host-owned). Everything else — box, corpse, NPC stock,
another player's hands — is host-owned and routes.

#### The taxonomy this collapses

| Action | Channel today | Today's shape | Under the model |
| --- | --- | --- | --- |
| Ground pickup | `PLAYER_ITEM_PICKUP` | act → signal | intent → apply on answer |
| Ground drop | `PLAYER_ITEM_DROP` | act → signal | intent → apply on answer |
| Container/corpse take | `CONTAINER_DELTA` 0 | act → signal | intent → apply on answer |
| Container/corpse put | `CONTAINER_DELTA` 1 | act → signal | intent → apply on answer |
| Trade buy / sell | `TRADER_BUY/SELL` | act → signal | intent → apply on answer |
| Gift | `PEER_GIVE_ITEM` | act → signal | intent → apply on answer |
| Detach addon in container | `CONTAINER_DELTA` 2 | intent **+ optimistic local mutation + corrective send** | intent → apply on answer |
| Unload weapon in container | `CONTAINER_DELTA` 3 | intent **+ optimistic local mutation + corrective send** | intent → apply on answer |
| Disassemble in container | — | **refused** | intent → apply on answer (**feature gap closes**) |
| Repair / upgrade of a container item | — | untested / likely refused-or-broken | same shape, for free |
| Any future mutation type | — | one new seam each (§2.1's growth law) | **already covered** |

The last row is the real prize: the growth law stops. A new mutation type on a
host-owned item costs nothing, because the peer never performs it — it asks, and
the host runs the untouched vanilla code.

#### The answer channels already exist

Every possession channel already broadcasts its result — and today deliberately
**excludes the originator**, precisely because the originator already acted:
`send_rpc_all_except(sender, …)` in `handle_container_delta`, and
`pop_world_item_exclude` / the sender-scoped `xrr_suppress_world_item` on the
world-item channel. Under the routing model you simply **stop excluding them**.
The confirm is the broadcast. No new message type, and a whole suppression layer
retires with it.

#### What deletes

- Stage 6's revocation machinery — never built, now never needed.
- The optimistic-local-mutation + corrective-send pair in detach
  (`mark_pending_release` + `container_release_item` + the failure-path
  `xrr_schedule_deferred_box_send`) and in unload (`UnloadMagazine(false)` + the
  same corrective send).
- `s_pending_release`'s multiclick-guard role: a second click is just a second
  intent, and the host no-ops it (the CSE parent already moved). Its
  async-destroy-reselection role dies with the fuzzy destroy paths in Stage 5.
- The disassembly refusal and its `ui_xrr_disassemble_take_first` string.
- The sender-exclusion half of the possession suppression layer (above).
- Peer-side `xrr_suppress_if_container` / `s_suppressed_items`: with no local
  move there is no local `OnItemDrop`/`OnItemTake` to suppress. The **host** half
  stays (it still moves its own items).

#### What does NOT change

- Peer authority over the state of items it holds (§4.3). Reload, condition
  decay, addon changes on its own weapon, consumption — all stay local and ride
  `INV_ITEM_OP MUTATE`.
- The host's own actions. The host *is* the server; it acts directly, as now.
- Solo. Every reroute is peer-session-gated; byte-identical when inactive.

#### Costs and risks, honestly

- **RTT-visible latency on every take, put and loot.** Vanilla budgets a full
  second of feel-deny for exactly this. A "Take All" burst becomes N round trips
  unless the intent is batched — batching is probably mandatory, not optional.
- **Failure UX is "the item didn't move."** Acceptable and self-explanatory for a
  contested take; needs thought for a *silent* refusal caused by a bug.
- **Targeted, not general.** The peer's local server does far more than
  possession; rerouting it wholesale would break everything from grenades to
  crafting. Only the ownership/trade events for host-owned items move.
- **Ordering audit.** Every flow that assumes "my take already happened" must be
  re-checked: `xrr_on_actor_item_take` vs `INV_ITEM_OP` ADD, quest fetch
  counters, the container UI refresh seams. Most get *more* correct (the ADD now
  genuinely follows the entity move), but they must be walked.
- **Harder than vanilla in one specific way:** a vanilla MP client has no local
  alife, whereas our peer has a full local world whose box/corpse mirrors are
  local entities — so "the host confirms" must be replayed as a local event
  against local ids. **Stages 2–4 are the prerequisite that makes that
  translation trivial**, because they are what make those ids shared. This is why
  the stage stays last despite being the model everything else should have been
  built on.

#### Sequencing

Still last, and still gated on Stages 3/4 landing first — but now for a
*structural* reason rather than a measurement one: the reroute needs the shared
ids to replay the host's answer locally. The contention telemetry Stage 3 ships
keeps its value under the new model, measuring how often a take gets refused —
which becomes a UX question (how often does a player watch an item not move)
rather than a correctness one.

Gate: two peers taking the same ground item, the same box item and the same
corpse item within one RTT — the winner gets it, the loser's world simply never
changed, and neither PeerDb nor the possession record ever held a phantom;
detach / unload / disassemble of a container item all work from a peer with no
optimistic local mutation and no corrective send; "Take All" on a large stash
completes in acceptable time.

#### Prior audit, kept — it is the evidence for the model

**State of the seams as audited 2026-07-26 (they disagreed, and both disagreements
are symptoms of speculating locally):**

- **World pickup is already first-wins** — the second peer's request finds
  `se->ID_Parent != 0xffff` and returns — but it returns *silently*, and the
  loser's engine already took the item locally (peers take first, notify second).
  So the loser keeps a copy the host has no entity for, and its `INV_ITEM_OP ADD`
  writes it into PeerDb where it survives a rejoin. Silent duplication.
  Note the signal already reaches the loser: the winner's pickup broadcasts
  `WORLD_ITEM_REMOVE` to all-except-winner. The loser *declines* it, because
  `release_ground_item` blocks anything not free-standing and its copy is now in
  its inventory — the same guard that correctly blocks the `release_weapon`
  teardown REMOVE. **Under the routing model this whole knot is absent**: the
  loser never took anything, so there is nothing to tell it apart from a stale
  REMOVE.
- **Container TAKE has no arbitration at all** — `handle_container_delta` is a
  RELAY (re-broadcast to other peers, then local apply through the fuzzy
  `find_matching_container_item`). `s_pending_release` is *not* a claim table: its
  own comment says it guards "Take All" burst re-selection across the
  async-destroy window.

#### Engine evidence for the model (verified 2026-07-26)

A vanilla MP client never takes anything locally — it only *asks*:

- `game_cl_GameState::SendPickUpEvent` (game_cl_base.cpp:435) sends
  `GE_OWNERSHIP_TAKE` and nothing else.
- The actual `inventory().Take()` runs in `CActor::OnEvent` (Actor_Events.cpp:36-69),
  driven by the server's `SendBroadcast` at the end of `Process_event_ownership`
  (xrServer_process_event_ownership.cpp:94).
- The tell that the round trip is deliberate rather than incidental:
  `SendPickUpEvent` covers it with `Level().m_feel_deny.feel_touch_deny(O, 1000)`
  (game_cl_base.cpp:437) — one second of "stop offering me this item" so the
  player cannot spam-take something that has not moved yet. Vanilla explicitly
  budgeted for the latency.

**And our peer is already doing request→confirm — it just asks the wrong
server.** `CLevel::Send` (Level_network.cpp:302) takes the `psNET_direct_connect`
branch on a peer, calling `Server->OnMessage` inline, because the peer runs its
own in-process `xrServer`. So the peer's take *is* server-authorised and
broadcast-applied exactly like vanilla MP; the server that authorises it is its
own. The gap is not a missing protocol — the engine has the protocol. The gap is
**routing**.

So the change is: while an xrRazom session is active on a peer, route possession
events to the HOST's server instead of the local one, and apply locally when the
host's answer arrives. Seams are few — `Game().SendPickUpEvent`,
`move_item_from_to` (UIActorMenuDeadBodySearch.cpp:22), and
`CScriptGameObject::TransferItem` (script_game_object_inventory_owner.cpp:615).

**What it buys:** rules 1, 3 and 4 below stop being work. There is nothing to
revoke because nothing happened locally; a refused take is simply an item that
did not move. The stackables blocker (§7 risk 2 / the `ammo_aggregation`
finding in Stage 3's as-built) also evaporates — aggregation fires from
`actor_on_item_take`, which would only run after the host confirmed.

**What it costs, honestly:**

- RTT-visible latency on every take, put and loot. Vanilla budgets a full second
  of feel-deny for it; the Tronex UI would show the item not moving for the round
  trip, and a "Take All" burst becomes N round trips unless the intent is batched.
- The peer's local server does far more than possession. This must be a *targeted*
  reroute of the ownership/trade events, not a general one.
- Every flow that assumes "my take already happened" needs an audit:
  `xrr_on_actor_item_take` ordering vs `INV_ITEM_OP` ADD, quest fetch counters,
  ammo aggregation timing, and the container UI refresh seams.
- One thing that is genuinely harder than vanilla: a vanilla MP client has no
  local alife, whereas our peer has a full local world whose box/corpse mirrors
  are local entities — so "the host confirms" has to be replayed as a local event
  against local ids. **Stages 2–4 are the prerequisite that makes that
  translation trivial**, because they are what make those ids shared. Attempting
  this before the shared id space would have been much harder.

**Surviving rules from the original design.** Two of the five were about the
speculation and die with it (3 "a loser must be told, actionably", 4 "revocation
needs a defined failure mode"). Three are still load-bearing:

1. A possession intent is a **request, not a statement** — now literally true
   rather than aspirational.
2. **The CSE parent IS the claim.** No side claim table.
   `Process_event_ownership` already enforces `0xffff != ID_Parent`
   (xrServer_process_event_ownership.cpp:64), and Stage 3's
   `container_item_by_id` enforces the container equivalent.
5. **Late and duplicate intents are clean no-ops**, never a fallback search.

**Carry-forward constraints on Stages 3/4, re-evaluated under the new model:**

- **Log the loser** — still wanted, meaning changed: it now measures refusal
  frequency (a UX input) rather than revocation frequency (a correctness input).
  Shipped in Stage 3.
- **No per-channel arbitration** — still holds, and gets easier: there is no
  claim to register anywhere.
- **Do not make peer-side takes irreversible** — **this constraint is retired.**
  It existed only because revocation needed the loser's copy to still be a
  distinct removable entity. With no local take there is nothing to reverse, so
  the `ammo_aggregation` merge-on-arrival found in Stage 3's audit
  (game_setup.script:533 → item_weapon.script:317) stops being a blocker: it runs
  from `actor_on_item_take`, which under this model only fires *after* the host
  has confirmed. Recorded here so the Stage 3 as-built note is read with this
  correction.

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

**MEASURED 2026-07-27 (Stage 5 gate, heaviest session: 8 world entries, 193
mirror spawns, 1293-item stash take-all, 476-item restock, 1517 transfers).
These are Wave 3/4's entry criteria, and they are met except where noted:**

| Wave 1 counter | then | now |
| --- | --- | --- |
| Adopt fallbacks per session | 171 | **9** — 8 `bolt` (pre-grant mints), 1 `mlr_strelok_item_01` |
| Starvation counter | 897 / 853 | **0** |
| Lease-refill drops after QuickLoad | 677 | **0** — no refill was requested at all; ~650 of 2048 drawn in the busiest entry |
| Peer session mints | 3583 | **352** |
| Deterministic static-class fallbacks | 27–31 | **0** |
| Acquired-item identity loss per transition | 553 | **0** |
| …per save load | silent, permanent | **0** |

The three big movers were not the ones this section anticipated: the ordering of
`STATIC_LIVE_SET` against the join sweeps, moving the gear reservation to the
alife-load seam, and — dominating everything — the temp-CSE id leak, which cost
one leased id per ADOPTED item and so scaled with how *well* adoption worked.

**Still non-zero, and the only structural item left:** peer mints that happen
before the lease grant arrives (the grant answers `CLIENT_READY`, which the peer
sends at actor `net_Spawn`). Proposed fix is a starter pool carried on
`LOAD_LEVEL` — see Stage 5 §Remaining.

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
this branch (`refactor/shared-id-space-refactor`, renamed 2026-07-27 from
`refactor/shared-id-space-wave-0`), each stage is a separate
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
