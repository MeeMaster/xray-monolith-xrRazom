# Shared ID space: peer adopts host alife IDs (kill the id-matching layer)

Status: DESIGN DRAFT v2 — not approved, not started.
Scope: two coupled tracks.
- **Track A — shared ID space**: peer reserves host IDs for dynamic mirrors
  (the `xrr_mirror_map` domain).
- **Track B — item possession refactor**: host stops destroying items when a
  peer takes possession; items *transfer* into the peer avatar's inventory
  and back. Track B is a **prerequisite** for extending Track A to any item
  that crosses into a peer's inventory (§4.1 explains why), and is the larger
  refactoring.

NPC mirrors (sync-uid domain) remain out of scope — see §9.

---

## 1. What the engine already gives us

The vanilla X-Ray netcode never had a client-id vs server-id distinction:
**one ID space, owned by the server, identical on every machine by
construction.** The machinery for that is intact in our engine and exercised
constantly:

- `CID_Generator::tfGetID(requested)` — `src/xrGame/id_generator.h:95`.
  Pass `0xffff` → fresh ID. Pass a concrete ID → reserves and returns
  **exactly that ID** (`tfGetFromBlock` removes it from the free-list).
  If taken: `R_ASSERT2("Requesting ID has already been used!")` (line 75).
- `xrServer::PerformIDgen(u16)` — `src/xrGame/xrServer.h:177` — thin wrapper.
- `xrServer::Process_spawn` honors a pre-set ID:
  `E->ID = PerformIDgen(E->ID)` — `src/xrGame/xrServer_process_spawn.cpp:112`.
  The spawn packet carries the ID (`Spawn_Write`/`Spawn_Read`), so whatever ID
  is in the packet is the ID the entity gets.
- Vanilla MP client adoption: `CLevel::cl_Process_Spawn` reads the packet
  (ID included) and `g_sv_Spawn → net_Spawn(E)` adopts it verbatim
  (`src/xrGame/Level_network_spawn.cpp:13`).
- The requested-ID branch is battle-tested in SP:
  - every save-load re-reserves every object's saved ID:
    `alife_storage_manager.cpp:157` (`PerformIDgen(id)` + `VERIFY(id == …)`);
  - every online→offline switch frees and immediately re-reserves the same ID:
    `alife_switch_manager.cpp:98`;
  - new game reserves `0x0000` for the actor: `alife_update_manager.cpp:277`.

Generator geometry (`xrServer.h:144`): range `0 .. 0xFFFE` (65535 usable),
block size 256 → 256 blocks. Fresh allocation picks the block whose free-list
is non-empty with the oldest `m_tTimeID`; at init all blocks carry time 0, so
allocation proceeds low→high through the virgin tail before recycling
oldest-freed holes.

## 2. Where our two ID spaces come from today

The peer runs its own full local `xrServer` + alife (Anomaly is SP-only), so
it has its own generator. Consequences:

- **Statics already match by ID.** Peer's world is a fresh new-game load of
  the same all.spawn; `spawn_new_objects` assigns IDs in deterministic file
  order, and the host's save-load re-reserves its original IDs forever. This
  is the "identity" state `xrr_mirror_map.h` documents and
  `xrr_resolve_host_id` already relies on (direct `net_Find` first). The
  config fingerprint in HELLO enforces that both sides run the same spawn
  content.
- **Dynamics diverge.** Every peer-side mint goes through
  `alife->spawn_item`, which hardcodes `PerformIDgen(0xffff)`
  (`alife_simulator_base.cpp:108`) — always a fresh peer-local ID. Host
  dynamics and peer dynamics both allocate from the same low virgin-tail
  region, so their IDs collide almost immediately. Hence
  `xrr_mirror_map` (items/objects) and the per-domain translation calls.
- **Item identity dies at every possession crossing.** The current item
  model is destroy-and-re-mint at each host↔peer boundary:
  - peer picks up a world item → host **destroys** its entity
    (`PLAYER_ITEM_PICKUP`; the enum comment at `xrr_net_rpc.h:121` states it:
    "the world-item channel (host materializes/destroys the ground item)");
  - peer drops an item → host **mints a new** entity from an
    `XrrItemSnapshot` (`PLAYER_ITEM_DROP`, proto 53), and the dropper has to
    re-learn the fresh host ID via `WORLD_ITEM_LINK_LOCAL` (0x60) — a message
    that exists *only because the ID changed*;
  - the peer's own inventory is tracked host-side as PeerDb snapshots keyed
    by **peer-local** item ids (`INV_ITEM_OP`, 0x37), a third id space;
  - the avatar's visible weapon is a cosmetic mint/destroy resolver
    (`resolve_proxy_weapon`), not a real inventory — the source of the
    "peer-death corpse is naked" bug class.

**The design, in one line: extend the proven statics identity invariant to
dynamics by reserving the host's ID at peer mint (Track A), and make that
identity lifetime-stable for items by transferring possession instead of
destroying and re-minting (Track B).**

### 2.1 Symptom study: the container seam inventory (2026-07-25)

The container-weapon unload fix (CONTAINER_DELTA action 3, proto 59) prompted
an audit of how many seams currently describe "an item moved into / out of /
changed inside a container". The result is the strongest evidence for Track B.

**Four channels can claim the same physical event**, selected by *how* the
move happened, because without shared identity a move cannot be stated
generically ("entity X → parent Y") and must be stated as a verb per
situation:

| Channel | Messages | Claims |
|---|---|---|
| World-item | `PLAYER_ITEM_PICKUP/DROP`, `WORLD_ITEM_*`, `WORLD_ITEM_LINK_LOCAL` | ground ↔ actor |
| Container | `CONTAINER_DELTA` 0/1 (take/put) + intents 2 (detach) / 3 (unload), `CONTAINER_CONTENTS` | actor ↔ box/corpse, script → container |
| Trade | `TRADER_BUY/SELL/…` | actor ↔ trader NPC |
| PeerDb inventory | `INV_ITEM_OP` | peer's own bag |

**Arbitration glue that exists only because these channels overlap** (all in
`xrr_container_sync.cpp` unless noted): `xrr_suppress_if_container` (2s window
so a container move doesn't double-fire the world-item channel),
`xrr_is_container_transfer` inside `xrr_on_box_item_added` (tracked move must
not re-trigger the content push), `s_suppressed_items` (delta-PUT spawn must
not re-trigger via GE_OWNERSHIP_TAKE), `s_recent_detach_boxes` (detach's own
removal must not read as "being looted"), pending-release marks (fuzzy matcher
must not select dying objects), the synced-container TTL, pending-item-props
container awareness (back-to-back reconciles must not double-spawn). Roughly a
third of the file is not sync — it is channels being reconciled with each
other.

**Push-trigger asymmetry**: boxes report item arrivals generically
(`CInventoryBox::OnEvent` → `xrr_on_box_item_added` → debounced push); corpses
have no add hook, so every host-side corpse mutation schedules its broadcast
by hand (death loot, detach, unload). Eventless mutations (ammo merging into a
part-filled box: `m_boxCurr` only) need dedicated seam hooks
(`xrr_on_weapon_magazine_unloaded`).

**The growth law**: detach cost 1 intent action + 1 suppression window + 1
explicit corpse broadcast (proto 55). Unload cost 1 intent action + 1 mutation
seam hook + 1 corpse broadcast (proto 59). Condition-settle (container-races
backlog item) will cost the same again. Every container-item mutation type
costs a fixed set of new seams — and **the mutation-type surface is unbounded
under mods**: any GAMMA-class mod that spawns into, removes from, or mutates
items inside containers adds rows we cannot patch per-mod. Linear seam growth
per mutation type is the CLAUDE.md definition of an architectural mismatch.

**What melts under shared identity**: the four channels collapse into one
generic parent-change delta (ground↔actor↔box↔corpse↔trade) plus one
id-addressed snapshot delta for mutations; the fuzzy matcher
(`find_matching_container_item`), its identical-item residuals, and the whole
suppression layer go with them; `WORLD_ITEM_LINK_LOCAL` (exists only because
ids change at possession crossings) is deleted outright. **What survives**:
authority intents — a peer still cannot spawn, so detach/unload remain
requests, but they address the item by id (no matching) and their results flow
back through the one generic channel. Mod-originated mutations on the host
side become visible to peers automatically via the generic delta, without a
per-mutation-type seam.

## 3. Track A — shared ID space

### 3.1 Reserve the host ID at mint time

Wire payloads are already host-canonical — every mirror-mint message carries
`host_id`. Instead of `fresh alloc + xrr_mirror_map_record(host_id,
local_id)`, the peer reserves `host_id` itself:

- **Online-parent path** (`xrr_spawn_item_with_snapshot`,
  `xrr_container_sync.cpp` ~line 535): the temp CSE's ID is already freed
  before `Process_spawn` re-reserves the packet ID. Change: after
  `FreeID(tmp->ID)`, set `tmp->ID = host_id` **before** `Spawn_Write` —
  `Process_spawn` then reserves `host_id`. This is exactly the vanilla MP
  client flow.
- **Offline path** (`alife->spawn_item` direct): add a requested-id
  pass-through (extra defaulted parameter or small variant) so
  `alife_simulator_base.cpp:108` becomes `PerformIDgen(requested)` when
  supplied. Vanilla call sites byte-identical (`0xffff` default).

All mint sites route through **one helper**:

```
CSE_Abstract* xrr_mint_mirror(alife, snap/section, pos, lvid, gvid,
                              parent_id, u16 host_id /* 0xffff = local */);
```

which internally: probe → reserve `host_id` on success → fresh + mirror_map
fallback on failure (§3.4).

### 3.2 Collision-safety primitive: `id_is_free`

The generator has no probe — a failed reservation is an `R_ASSERT` CTD. Add:

```cpp
// id_generator.h — const scan of the block's free-list, no state change
IC bool bIsFree(VALUE_ID tValueID) const;
// xrServer.h
IC bool xrr_id_is_free(u16 id) const { return m_tID_Generator.bIsFree(id); }
```

Rule: **peer never calls `PerformIDgen(host_id)` without probing first.**
Vanilla call sites untouched.

### 3.3 Space partition — make collisions ~never instead of ~rare

Probe+fallback alone is correct but would degrade to mirror_map constantly,
because peer-local fresh allocs land in the same low region host IDs come
from. Partition the u16 space:

- **Boundary `F`** — provisional `0xE000` (57344). Final value fixed after
  Wave 0 telemetry (host high-water measurement, §8).
- **Peer floor** (correctness-relevant): while a peer session is active,
  fresh allocs (`0xffff` path) pick only from blocks `>= F/256`. Requested-ID
  reservations are unrestricted (host IDs land below F, save re-reserve works
  anywhere). Note: after Track B, the peer's own gear is host-minted (§4.4),
  so the peer-local band shrinks to genuinely local objects (beacons,
  script-spawned visuals) — a few hundred IDs.
- **Host ceiling** (optimization only, never correctness): while hosting,
  fresh allocs pick only from blocks `< F/256`. A solo campaign that crossed
  F before hosting just means occasional fallback hits — the probe covers it.

Implementation shape: floor/ceiling live in `xrServer` next to the generator
(they must survive `clear_ids()` — the generator object is replaced wholesale
there), applied per-call in `PerformIDgen`'s fresh path via a bounded
`min_element` in a `tfGetID(id, block_lo, block_hi)` overload. Both default
to the full range → **vanilla behavior byte-identical when no xrRazom
session is active.**

### 3.4 Fallback: mirror_map demoted to safety net, then deleted

On probe failure:

1. loud log (`![xrRazom][idspace] host_id=%u taken locally by %s — falling
   back to mapped mirror`),
2. mint fresh (floored) local ID,
3. `xrr_mirror_map_record(host_id, local_id)` — the existing machinery.

`xrr_resolve_host_id` / `xrr_wire_id_from_local` keep their identity-first
logic and become pass-throughs in practice. Deletion of the map and the
per-domain translation calls is gated on telemetry showing zero fallback
hits across real sessions (§7, Wave 4).

### 3.5 Free / recycle flow

- Host releases entity `X` → existing release broadcast → peer destroys its
  mirror → peer's normal release path runs `FreeID(X)` → `X` is free for a
  future host re-mint of `X`.
- Ordering: mint-after-free is safe iff the release message and the later
  spawn message are delivered in order. Both are reliable GNS messages on the
  same connection — **verify single ordered reliable stream** (invariant
  check in Wave 1; if they can cross, the probe catches it and falls back —
  worst case a mapped mirror, not corruption).
- Stale *unreliable* packets referencing a recycled ID can hit the successor
  object — same hazard class as today (weak_points: stale tick ordering).
  Not made worse; not fixed here. This is exactly why **sync-uid stays** for
  creatures.

### 3.6 Peer lifecycle timing

The floor must NOT be active while the peer's local world populates —
statics must replay the deterministic low-range numbering identity depends
on.

- **Initial join:** connect → HELLO/fingerprint → peer loads local new game
  (`spawn_new_objects`, unfloored, statics 0..N identical to host's original
  numbering) → world-ready gate → **arm floor** → Phase A drain begins (all
  mirror mints and gear restore happen after this point).
- **Cross-level transition:** local vanilla ChangeLevel (autosave reload).
  Save-load re-reserves IDs via the *requested* path — unaffected by the
  floor; mirrors are `flCanSave=FALSE` so their host-range IDs are absent
  from the autosave and free again on reload. Disarm floor on level unload,
  re-arm at world-ready, mirrors re-reserve on rejoin drain.
- **Same-level rejoin:** disconnect + fresh rejoin — same as initial join.
- **Peer save loaded solo later:** high-band local IDs re-reserve fine
  (requested path, floor off, vanilla behavior). Harmless.

Arm/disarm hooks: the existing world-ready/first-update gate and level
unload / session teardown.

## 4. Track B — item possession refactor: transfer, don't destroy

### 4.1 Why Track A alone cannot cover inventory-crossing items

Under today's destroy-on-pickup model, suppose the peer reserved host ID `X`
for a ground-item mirror (Track A working as designed). The peer picks it
up:

- host destroys its entity and **frees `X`** into its generator;
- the peer's local item does *not* die — it moves into the actor's inventory
  and keeps living **with `X` still reserved** in the peer's generator;
- the host later re-mints `X` for an unrelated object → the peer's probe
  finds `X` taken → permanent fallback for that object, and the peer-held
  item is now a squatter in the host band with no owner on the host side.

Every pickup leaks one host-band ID on the peer for the lifetime of the
possession. Re-keying the live peer item at pickup (free `X`, re-register
the online object under a floored local ID) would touch the server entity
map, the alife registry, and the `CObject` ID — exactly the hand-rolled
engine surgery CLAUDE.md warns against. The clean fix is on the host side:
**don't free `X` — keep the item alive and transfer it.**

### 4.2 The possession model

Host authority over item *identity and lifecycle* becomes total: an item
that exists in the shared world is a host alife entity from mint to genuine
destruction, no matter whose hands it is in. Possession changes are parent
transfers of the same entity (the vanilla mechanism — `GE_OWNERSHIP_TAKE` /
alife parent change), never destroy+re-mint:

- **Peer avatars get real inventories.** The avatar is already a
  `CAI_Stalker`-backed entity — it has a working `CInventory`. Items a peer
  possesses live *in it* on the host.
- **Pickup:** peer sends PICKUP(host_id) → host transfers the entity into
  the avatar's inventory. ID lives on. Other peers get the existing
  disappear notification (their ground mirrors transfer/despawn; see §4.6).
- **Drop:** peer sends DROP(host_id + state snapshot) → host applies the
  snapshot to the *existing* entity (state refresh, §4.5), transfers it out
  to the world at the given position. `WORLD_ITEM_LINK_LOCAL` becomes dead —
  the ID never changed.
- **Container put/take, trade, give-to-peer, corpse loot:** all become
  transfers of live entities between parents. The container reconcile logic
  stops needing destroy/re-mint arms for peer-held items.
- **Genuine destruction only:** consumed food/meds, degraded-to-destroyed,
  ammo boxes exhausted — peer reports it (`INV_ITEM_OP` REMOVE with a
  destroyed reason) → host destroys the avatar-held entity for real; the ID
  frees in order on both sides.
- **Weapon/armour switching:** with a real inventory, the avatar's visible
  weapon becomes a vanilla active-slot switch + `strapped_mode` — replacing
  the cosmetic `resolve_proxy_weapon` mint/destroy resolver. This is the
  CLAUDE.md vanilla-alignment principle applied to the oldest hand-rolled
  substitute we have, and it makes avatar corpse loot natural (fixes the
  `bug_peer_death_weapon_naked_cse` class at the root instead of patching
  snapshots around it).

### 4.3 Authority split

- **Host owns identity + lifecycle** (which entities exist, their IDs, who
  parents them).
- **Peer stays authoritative for the *state* of items it holds** (condition,
  ammo, upgrades, addons) — exactly as today. The host's avatar-held copy is
  a state *mirror* refreshed by events (§4.5), not a simulation.

This avoids the two-sources-of-truth smell: PeerDb remains the
**cross-session** persistence record; the avatar inventory is the
**live-session** representation. One record per timescale.

### 4.4 Join / rejoin flow flips direction for peer gear

Today the peer restores its own gear locally (pending_restore) and the host
mints cosmetic copies from PeerDb. Under Track B the host is the minting
side: at join, host mints the avatar's inventory from PeerDb (assigning host
IDs), streams the restore to the peer, and the peer reserves those same IDs
for its local actor items. Peer gear IDs are session-scoped (fresh mint each
join) — nothing needs ID persistence across sessions, since the peer world
resets anyway. `pending_restore` and the Phase A gear-restore path need a
direction audit in Wave 2 — today's exact division of labor between
host-side and peer-side restore must be mapped before touching it.

### 4.5 State freshness of avatar-held copies

The host copy of a peer-held item is stale between events by design.
Refresh points, all existing machinery re-aimed:

- `INV_ITEM_OP` MUTATE — re-keyed from `peer_item_id` to host ID (this *is*
  a wire change → proto bump in Wave 2), applied to the avatar-held entity
  instead of only PeerDb.
- **Mandatory refresh on every transfer-out** (drop, container put, trade,
  death) from the snapshot in the transfer message — the moment staleness
  would become visible to anyone else.
- Ammo decrement from `PLAYER_SHOTS` (already in `AiStateMask`) — optional
  cosmetic nicety, not correctness.

### 4.6 Save discipline (`flCanSave`)

Avatars spawn `flCanSave=FALSE` and are never serialized (mirror teardown
model). An item parented to a never-saved avatar would serialize with a
dangling parent → corrupt save. Therefore:

- transfer INTO an avatar sets `flCanSave=FALSE` on the item;
- transfer OUT (to world, container, host-side NPC) clears it;
- host save during peer possession: the item is simply absent from the save
  — correct, because PeerDb (which *is* saved via the sidecar) carries it.
  On save-load the host re-mints avatar inventories from PeerDb exactly as
  on a rejoin. This must be reconciled with the existing save/load +
  reconnect flow in Wave 2 (the container-sync join-drain lessons apply).

### 4.7 What Track B deletes

- `WORLD_ITEM_LINK_LOCAL` (0x60) — obsolete by construction.
- The `peer_item_id` keying of `INV_ITEM_OP` — one ID space on the wire.
- The destroy/re-mint arms of drop/pickup/container/trade flows.
- `resolve_proxy_weapon` cosmetic weapon lifecycle.
- The snapshot-bake workarounds that exist only because identity dies at
  crossings (large parts of the proto-53 drop machinery).

## 5. What does NOT change

- **Wave 0–1 wire format.** Track A is peer-local allocation policy — no
  message changes, no proto bump; old/new versions interop. Track B *does*
  bump the protocol (INV_ITEM_OP re-key, transfer messages) — one bump, in
  its wave.
- **Sync-uid and MirrorRegistry keying for NPCs.** The uid solves host-side
  ID recycling races that a shared space does not (§3.5). Untouched.
- **Peer state authority over its own items** (§4.3).
- **PeerDb as cross-session persistence** — its role sharpens; it does not
  grow a competitor.
- **Vanilla SP.** Floor/ceiling default full-range; probe is additive;
  `spawn_item` default parameter preserves every existing call site;
  avatar-inventory logic is session-gated.

## 6. Mint-site classification (Wave 1 snapshot — re-audit against live code)

Host-mirrored (reserve `host_id`):

| Site | Object |
| --- | --- |
| `xrr_spawn_item_with_snapshot` (container_sync) | canonical item mint — containers, trade, corpse loot, send-to-peer, world drops |
| `xrr_mirror_weapon.cpp:224`, `xrr_npc_inventory.cpp:103` | NPC-mirror-held items |
| `xrr_mirror_torch.cpp:173` | mirror torch |
| `xrr_world_items.cpp:612`, `xrr_world_objects.cpp:222` | ground/world mirrors |
| `xrr_heli_sync.cpp:436` | heli mint |
| `xrr_pda_stash.cpp:159` | revealed stash content |
| `xrr_rpc_player_sync.cpp:375,555` | avatar-related mirror items |
| `xrr_pending_restore.cpp:140` | peer's own gear — **moves here after Track B** (host-minted IDs, §4.4) |

Peer-local (fresh, floored — never referenced by host-canonical ID on wire):

| Site | Object |
| --- | --- |
| `xrr_squad_sync.cpp:494` | local beacon markers |
| any vanilla/script spawn on the peer | local-only world objects |
| `xrr_pending_restore.cpp:140` | peer gear — only until Track B lands |

## 7. Waves

- **Wave 0 — primitives + telemetry (no behavior change).**
  `bIsFree` probe; bounded `tfGetID` overload + floor/ceiling plumbing
  (armed by nothing yet); host high-water logging (max live ID + virgin-tail
  position at session start) to size `F`. Gate: solo smoke test —
  byte-identical behavior.
- **Wave 1 — Track A for non-crossing mirrors.**
  `xrr_mint_mirror`; route mint sites through it; arm floor/ceiling per
  §3.6; fallback + loud logs; verify release/spawn ordering invariant.
  **Known accepted leak:** picked-up items still squat host-band IDs
  (§4.1) — logged when the resulting collisions hit the probe; this measures
  Track B's urgency with real numbers. Gate: full co-op session +
  transitions + rejoin; fallback hits only from the known pickup leak.
- **Wave 2 — Track B possession refactor.** The big one; likely splits into
  its own staged plan when designed in detail: avatar real inventories +
  transfer flows (pickup/drop first, then container/trade), INV_ITEM_OP
  re-key (proto bump), refresh-on-transfer-out, `flCanSave` toggling, join
  gear-restore direction flip, save/load reconciliation. Gate: pickup→drop
  round-trip preserves host ID end-to-end; peer death corpse lootable with
  real state; host save during possession loads clean.
- **Wave 3 — collapse translation call sites.** Per-domain
  `resolve`/`wire_id` calls become direct `net_Find` (helpers as thin
  identity wrappers first). Gate: same test matrix green.
- **Wave 4 — delete the map** (and `WORLD_ITEM_LINK_LOCAL`, and the fallback
  mint path) once field sessions show zero fallback logs. Keep the probe
  forever.
- **Wave 5 (optional, separate design):** NPC mirrors reserve host IDs too
  (sync-uid retained as identity key).

## 8. Risks / open questions

1. **`F` sizing.** Host virgin-tail consumption on long/GAMMA campaigns is
   unmeasured. Wave 0 telemetry decides; if hosts routinely exceed ~57k the
   partition needs rethinking.
2. **Release/spawn ordering across message classes.** If any mirror mint
   travels unreliable or on a different stream than the release broadcast,
   the probe-fallback masks it — audit and fix the ordering in Wave 1, don't
   rely on the mask.
3. **Statics identity is assumed, not enforced.** A host save whose original
   population predates a spawn-content change breaks statics identity — an
   existing exposure, but the shared space widens reliance on it. Consider a
   cheap Wave-1 sanity probe (host samples N static id→section pairs at
   join; peer verifies, warns on mismatch).
4. **Track B blast radius.** Drop/pickup/container/trade/PeerDb/restore are
   the most battle-hardened (and most patched) flows in the mod; Wave 2
   rewrites their foundations. It needs its own detailed design pass with a
   per-flow migration order, and probably a long-lived feature branch with
   both models coexisting behind a session flag during test.
5. **`flCanSave` toggling correctness** (§4.6). A missed clear on
   transfer-out silently drops an item from host saves; a missed set on
   transfer-in corrupts them with a dangling parent. Needs an assert/log in
   the transfer helper, not scattered discipline.
6. **Avatar-held state staleness windows** (§4.5) — bounded by MUTATE
   events; the mandatory transfer-out refresh is the correctness line.
7. **Peer-local band exhaustion** — post-Track-B the band is tiny by
   design; add a log at 80% occupancy anyway.
8. **Double-reserve inside one peer tick** (mint retries, duplicate drain
   entries) — the probe turns these from silent dupes into fallback logs; an
   improvement, but watch the logs.

## 9. Rejected alternatives

- **Probe-only, no partition:** correct but collides constantly; the map
  never empties, nothing gets deleted.
- **Whole-range pre-claim of the host band on the peer:** blocks the
  requested-ID path itself (reservation would assert); needs a bypass API
  and burns 57k reservations.
- **Re-keying the live peer item at pickup** (free host ID, re-register
  under a floored ID): touches the server entity map, alife registry, and
  `CObject` ID for a live online object — hand-rolled engine surgery for a
  problem Track B solves at the model level.
- **Including NPCs now:** creatures need the never-recycled uid for
  stale-packet safety regardless; folding them in buys little.
- **New wire scheme for Track A:** unnecessary — the wire is already
  host-canonical. Track B's single proto bump covers all its changes at
  once.
