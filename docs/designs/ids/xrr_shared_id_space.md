# Shared ID space: peer adopts host alife IDs (kill the id-matching layer)

Status (2026-07-27): **Waves 0, 0.5 and 1 SHIPPED; Wave 2 Stages 0–5 SHIPPED and
CLOSED. Proto 65.** Branch `refactor/shared-id-space-refactor` (renamed from
`refactor/shared-id-space-wave-0`) in the MAIN working copy — **never push, the
design is private.**

**Ordering REVISED TWICE on 2026-07-28 — see §7 "Ordering" for the current (v3)
list; `xrr_wave6_reparent_verb.md` §7 is canonical for the stage-level plan.**
Short form: **Wave 6 stage 1** (the verb — death-drop is its first gate case) →
**Waves 3+4** (item-side collapse + `mirror_map` delete) → **the rest of Wave 6**
(the channel collapse + routing, stages 5–7) → **Wave 5** (creature/avatar
adoption, sync-uid deleted). **Wave 2 Stage 6 is no longer a separate step: it is
folded into Wave 6 as routing**, because its hard dependency was always on the
verb, not on Wave 5. Superseded: the original "Stage 6, then Waves 3/4" reading,
the same-day "death-drop suppression first" revision, and the v2 list that put
Wave 5 ahead of routing. **Wave 4's entry criterion — sustained zero
adopt fallbacks — is MET for two players; at three there is exactly one class
left, and it needs the verb**, not a suppression (the three-player gate itself
is DONE, see `xrr_multipeer_log_analysis_prompt.md`). Live status detail lives in
`xrr_track_b_possession.md`; treat THAT as canonical for Wave 2 and this file as
the design rationale.

Both partition schemes were disproven by telemetry: the fixed boundary by the
host high-water measurement (§3.3.1), the negotiated band by the free-block
distribution (§3.3.2). Shipped allocation design: **host-leased ID pool**
(§3.3.3), sized by the Wave 0.5 peer mint census. As built it differs from the
draft below in two ways worth knowing before reading further: the lease rides
**`LOAD_LEVEL`**, not `CLIENT_READY` (the grant could not otherwise reach the
peer before its world went live — measured 463 ms too late), and it is **re-taken
in the host's rebuilt generator after an alife load** rather than dropped.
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
from. So peer-local allocation has to be steered away from host IDs somehow.
**Both partition schemes are measured dead** — §3.3.1 killed the fixed
boundary, §3.3.2 killed the negotiated band; **§3.3.3 (host-leased pool) is
the current design.**

~~**Boundary `F`** — provisional `0xE000` (57344), final value fixed after
Wave 0 telemetry. **Peer floor**: while a peer session is active, fresh allocs
pick only from blocks `>= F/256`. **Host ceiling**: while hosting, fresh
allocs pick only from blocks `< F/256`.~~

Implementation shape (**unchanged and still correct** — only the choice of
bounds moves): the window lives in `xrServer` next to the generator (it must
survive `clear_ids()` — the generator object is replaced wholesale there),
applied per-call in `PerformIDgen`'s fresh path via a bounded `min_element` in
a `tfGetID(id, block_lo, block_hi)` overload. Disarmed by default → **vanilla
behavior byte-identical when no xrRazom session is active.**

#### 3.3.1 Wave 0 measurement (2026-07-25) — the fixed boundary is dead

Three host samples, logged at session start by `xrr::idspace::log_high_water`:

| Sample | alife live | max_id | ids used | virgin tail |
|---|---|---|---|---|
| New game (control) | 21,541 | 21,549 | 21,560 | block 86 / 256 |
| Long campaign #1 | 34,745 | 65,529 | 34,786 | **block 256 / 256** |
| Long campaign #2 | 34,726 | 65,485 | 34,794 | **block 256 / 256** |

Findings:

1. **A fresh Anomaly world already costs ~21.5k IDs** (33% of the space) —
   the alife registry holds every offline object on every level, not just the
   current one. `max_id ≈ live` confirms a virgin world.
2. **Both long campaigns have wrapped the entire range.** Every one of the 256
   blocks holds at least one live ID; `max_id` sits within ~50 of `tMaxValue`.
   Allocation walks low→high through virgin blocks and then recycles by oldest
   free-time, so after the wrap **host mints land anywhere in `0..0xFFFE`.**
3. Live population is a stable ~34.7k on both mature saves (~53% of the space)
   — an equilibrium, not unbounded growth. So ~47% of the space is free; it is
   simply no longer contiguous.

Consequence: no *fixed* `F` survives. It would hold on a young save and decay
as the campaign ages, failing silently by the time a save is worth playing
co-op on. The problem was never capacity — it is that the free space stops
being a tail.

The `virgin_tail` metric saturates once wrapped and cannot discriminate
between mature saves. Past this point the useful metric is the **free-block
distribution** (see the second and third `[idspace]` log lines).

#### 3.3.2 ~~Replacement: negotiated band~~ — measured dead too (2026-07-25)

The band idea: carve the peer's range out of blocks where the host holds
*nothing* (the host can promise not to fresh-mint into a range — that is what
the window does — but cannot promise its existing objects away, because the
peer must be able to reserve any live host ID to mirror it).

Free-block telemetry answered the feasibility question with the worst case:
**both mature saves report `free_blocks=0/256`, `longest_free_run=0`.** ~48%
of the space is free (~31k IDs) but smeared across every block — 110+ blocks
under 25% occupancy, none empty. No contiguous band, and no block-mask
variant either: there are no whole free blocks for a mask to name. The whole
partition family (fixed or negotiated, range or mask) is unviable on a mature
host, because the generator restricts fresh allocation at block granularity
and no block is clean.

#### 3.3.3 Replacement: host-leased ID pool (current design)

Reframe: the peer never needed a *region* — it needs a few hundred
*individual* IDs that are safe on both sides. The host can manufacture
exactly those, because minting an ID **is** reserving it:

- At join, the peer reports its **virgin frontier** — the block above which
  its local generator has never allocated (bootstrap statics end ≈ block
  86–88; everything above is provably untouched locally).
- The host fresh-mints a pool of N IDs from **its own generator** using the
  bounded `tfGetID(0xffff, lo, hi)` overload (Wave 0 code, used host-side),
  restricted to blocks ≥ the peer's frontier. Host blocks up there are ~48%
  free individually — `min_element` finds free IDs fine; contiguity is not
  required for individual mints.
- Each leased ID is then: reserved host-side *by construction* (the generator
  handed it out — no future host mint can collide) and virgin peer-side
  (above the frontier). Both-side-safe with no probability involved.
- The peer reserves the pool locally on receipt (requested path) and draws
  its genuinely-local session mints from it instead of its generator.
  Refill by message when low.

Properties: no standing window on either machine (the host plays entirely
unmodified between lease mints), multi-peer arbitration is free (one
generator hands out all leases), the probe demotes to an assert/telemetry
guard, and §1's "one ID space, owned by the server" is restored literally —
the host's generator becomes the only authority; the peer's degrades to a
passive bookkeeper of decisions made elsewhere.

Sizing (Wave 0.5 census, one modest co-op session, peer side): 3,973
post-bootstrap fresh mints / 795 sections, of which the overwhelming majority
are mirror-driven (per-NPC faction patches, PDAs, NPC ammo/meds, anomaly
mirrors — all become requested-path host-ID reservations under Track A, not
pool draws). Identifiably genuinely-local: ~133 `bolt` (actor bolt replenish
— the actor-parented create-gate exemption) + pending_restore gear ≈ **200–300
pool draws per session**. A 1,024-ID lease with threshold refill has ample
margin. Caveat: the mirror/local split is inferred from section semantics;
Wave 1's mint helper must tag it explicitly.

Named correctness dependency — **released-statics re-mint**: if the host
frees static `X` and later fresh-mints `X` for a new object, the peer must
have destroyed its local static `X` when the release was broadcast, or the
new entity's ID is squatted peer-side. This is the §3.5 ordering invariant
extended to statics; audit the release broadcast for statics coverage in
Wave 1. Residual gaps land in probe+fallback until telemetry shows zero.

#### 3.3.4 Lease flow — Wave 1 detail design (2026-07-25)

Anchored against the live join flow: `CLIENT_READY` is sent from
`on_local_actor_net_spawned` (`xrr_net_send_level.cpp:139`) — *after* the
peer's world bootstrap, so the virgin frontier is known at send time — and it
re-fires on every world-entry (initial join, cross-level transition, rejoin).
The lease is therefore **per-world-entry**, not per-session, and needs no
arm/disarm windows at all: bootstrap runs vanilla, the lease arrives with the
join handshake that already follows it.

**Wire — one proto bump, three changes:**

1. `CLIENT_READY` gains a trailing `u16 virgin_frontier_block` — the peer's
   `xrr_id_used_block_top()` at send time (follows the existing trailing
   `rd.good()` field convention in the reader).
2. `ID_LEASE_GRANT` (host→peer, reliable): `u16 count` + `count × u16` IDs.
   Sent from `handle_client_ready` after the `sync_join_all` idempotence gate
   accepts the peer (so duplicates never double-grant), and again on refill.
   ~2 KB for the initial 1,024 — noise next to the join bulk.
3. `ID_LEASE_REFILL` (peer→host, reliable): `u16 wanted`. Sent when the
   pool drops below the refill threshold (25% of initial).

Slots per convention: appended at the end of the matching enum section in
`xrr_net_rpc.h` at implementation time; slot numbers are canonical there
only.

**Host side (`XrrNetManager`, per peer netid):**

- Grant: mint `count` IDs via the Wave 0 bounded overload,
  `tfGetID(0xffff, frontier_block, 256)`, after clamping `count` to the free
  capacity actually present in that window (computable from
  `uBlockUsedCount` — the R_ASSERT overload must never fire on exhaustion;
  a short grant + loud log degrades gracefully). Record the list.
- Free: on peer disconnect and on session end, `FreeID` every outstanding
  leased ID. On a new `CLIENT_READY` from the same peer (transition/rejoin),
  free the old lease before granting the fresh one.
- **Host save-load mid-session** (QuickLoad): `clear_ids()` +
  save re-reserve rebuilds the generator from saved objects only — lease
  reservations evaporate. Rule: drop all lease records at the
  `xrr_on_alife_load` seam. Safe because a host QuickLoad forces same-level
  peer rejoin (disconnect + fresh join) anyway: every reconnecting peer
  resets its world and obtains a fresh lease through the normal flow.

**Peer side:**

- On grant: reserve **all** granted IDs immediately (requested path, probe
  first — a taken ID here means the grant raced something and is dropped
  with a loud log, not asserted). Reserve-at-grant, not at draw: no assert
  risk at draw time, and world reload naturally clears the reservations
  along with the generator.
- Pool storage sits in `xrServer` next to the Wave 0 window fields; the
  session layer clears it at world unload / session end. A new world-entry
  gets a new lease; stale pool IDs are never carried across a reload.
- Draw: in `PerformIDgen`'s fresh path (the same injection point as the
  window), when a peer session is live and the pool is non-empty, pop an ID
  and return it directly — it is already reserved, so the generator is not
  touched. Engine death/release later runs `FreeID(X)` normally; the ID is
  burned from the lease (not returned to the pool — host still holds it;
  volumes make reuse pointless).
- **Starvation** (pool empty — grant still in flight, or a burst): fall back
  to a vanilla fresh local mint with a loud `![xrRazom][idspace]` log and a
  counter. These are the only residual collision surface; inbound host-ID
  collisions against them land in the §3.4 probe+fallback exactly as today.
  Refill at 25% remaining keeps this rare; census margin (1,024 granted vs
  200–300 drawn) keeps it near-zero.

**Explicitly unchanged:** mirror mints never touch the pool — `xrr_mint_mirror`
reserves the wire-carried host ID via the requested path (probe first). The
pool exists solely for fresh `0xffff` mints on the peer.

**Telemetry/asserts:** log grant/refill/free with counts; warn at 80% pool
consumption (§8 risk 7); starvation counter in the census dump. Nothing in
the flow may reach an `R_ASSERT` — every requested reserve is probe-guarded,
every bounded mint capacity-clamped.

#### 3.3.5 Released-statics audit (2026-07-25) — one hole, one Wave 1 fix

The §3.3.3 dependency: when the host frees an ID, the peer's same-ID local
copy must die too, or a later host re-mint finds the ID squatted (probe →
permanent mapped fallback). Coverage by object class, audited against the
release seam (`CALifeSimulatorBase::release` fires
`xrr_on_alife_actor_item_release` + `xrr_on_alife_entity_release`,
`alife_simulator_base.cpp:292/297`):

| Class | Channel | Verdict |
|---|---|---|
| Creatures | `ENTITY_RELEASED` (0x3C) — fires for online *and* offline true release; creature-filtered | ✓ covered (and out of Track A scope anyway) |
| Destroyable statics (destroyables / breakables / lamps / explosives) | `DESTROYABLE_DESTROY` / `EXPLOSIVE_EXPLODE` live + `JOIN_DESTROYED_OBJECTS` replay on every (re)join | ✓ with a known gap: `s_destroyed_ids` is cleared on host level change (`xrr_net_level_change.cpp:44`), so prior levels' destroyed statics are never replayed — peer ghosts on old levels. Freed IDs can re-mint → probe → bounded fallback. Pre-existing; accept + measure. |
| Ground items | `WORLD_ITEM_REMOVE` (section-fingerprint-guarded) | ✓ for the lease: online-tracked only, but peers hold no offline item mirrors, so nothing squats |
| Actor-parented items | `xrr_on_alife_actor_item_release` → PeerDb/inventory channels | ✓ |
| **Generic statics** (inventory boxes, campfires, physic/climable objects, restrictors…) | **none** — the creature filter drops them and no other seam exists | ✗ **the hole**: a host-side script/mod release leaves a peer ghost squatting a freed host ID |

**Wave 1 fix — `STATIC_RELEASED`:** statics are cleanly discriminable at the
release seam: spawn-registry objects carry `m_tSpawnID != 0xffff`, while
`spawn_item` dynamics set it to `0xffff` (`alife_simulator_base.cpp:136`).
In `xrr_on_alife_entity_release`'s file, broadcast `STATIC_RELEASED(id,
section)` for released non-creature spawn-registry objects; the peer resolves
the ID directly (identity domain), verifies the section fingerprint (same
guard the world-item channel uses), and destroys its copy via
`xrr_release_entity` — freeing the ID. Add a session-scoped released-statics
list (id + section pairs — *not* per-level like `s_destroyed_ids`, and
fingerprinted so a stale entry can never kill an unrelated successor) with a
join-time replay for peers that were absent. Rides the same Wave 1 proto
bump.

### 3.4 Fallback: mirror_map demoted to safety net, then deleted

On probe failure:

1. loud log (`![xrRazom][idspace] host_id=%u taken locally by %s — falling
   back to mapped mirror`),
2. mint a fresh local ID (pool draw per §3.3.4; starvation-fallback fresh if
   the pool is dry),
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

### 3.6 Peer lifecycle timing (lease model — no arming windows)

The lease design removed the arm/disarm problem the floor had: the peer's
world bootstrap runs fully vanilla (statics replay the deterministic
low-range numbering identity depends on), and the lease attaches to the join
handshake that already follows it.

- **Initial join:** connect → HELLO/fingerprint → peer loads local new game
  (`spawn_new_objects`, vanilla, statics 0..N identical to host's original
  numbering) → local actor net_Spawn → `CLIENT_READY` (carrying the virgin
  frontier) → `ID_LEASE_GRANT` → Phase A drain. Mirror mints reserve host
  IDs; local mints draw the pool.
- **Cross-level transition:** local vanilla ChangeLevel (autosave reload).
  Save-load re-reserves IDs via the *requested* path; mirrors are
  `flCanSave=FALSE` so their host-range IDs are absent from the autosave and
  free again on reload. The reload wipes the old pool with the generator;
  the post-load `CLIENT_READY` re-reports the frontier and obtains a fresh
  lease (host frees the old one).
- **Same-level rejoin:** disconnect + fresh rejoin — same as initial join.
- **Peer save loaded solo later:** any leased-ID locals in the peer's
  autosave re-reserve fine (requested path, vanilla behavior). Harmless.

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
  class of items spawned from peer data without their state on the server
  entity at the root, instead of patching snapshots around it; see
  [item_sync.md](../../guides/item_sync.md#bake-then-apply)).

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

- **Wave 0/0.5 wire format.** Both are probes and telemetry only — no message
  changes, no proto bump. **Amended 2026-07-25:** Wave 1 is no longer
  wire-free. The original claim ("Track A is peer-local allocation policy")
  died with the fixed boundary — the lease pool (§3.3.3) needs a
  virgin-frontier report from the peer, a lease grant in the join flow, and a
  refill message, so Wave 1 carries one proto bump. Track B still bumps once
  more for its own changes (INV_ITEM_OP re-key, transfer messages).
- **Sync-uid and MirrorRegistry keying for NPCs.** The uid solves host-side
  ID recycling races that a shared space does not (§3.5). Untouched.
- **Peer state authority over its own items** (§4.3).
- **PeerDb as cross-session persistence** — its role sharpens; it does not
  grow a competitor.
- **Vanilla SP.** The lease machinery is peer-session-gated; probe is additive;
  `spawn_item` default parameter preserves every existing call site;
  avatar-inventory logic is session-gated.

## 6. Mint-site classification (audit COMPLETE 2026-07-25 — every site verified against live code)

Adoption-routed (`xrr_adopt_host_id` probe → `spawn_item` requested-id passthrough;
fallback = fresh mint + the channel's existing translation record):

| Site | Object | Resolution path |
| --- | --- | --- |
| `xrr_world_items.cpp` `spawn_ground_item` | ground mirrors | mirror_map / net_Find |
| `xrr_world_objects.cpp` `spawn_world_object` | world-object mirrors | mirror_map / net_Find |
| `xrr_heli_sync.cpp` heli mint | heli mirror | mirror_map |
| `xrr_mirror_spawn.cpp` grenade drain Phase 1 | peer mirrors of host-canonical grenades (NPC throws + relayed player throws) | mirror_map — Phase 2 records, `xrr_on_missile_destroy` erases |
| `xrr_pda_stash.cpp` `resolve_or_spawn_stash_anchor` | deployed stash box / tent / sleepbag anchor | identity — the anchor adopts the host's id or is refused; `s_tracked` keeps membership (dedupe, removal, stale pruning), not a translation |

Audited, NOT routable before Wave 2 (**no host item id on the wire** — adoption
would require the wire change that is Wave 2's snapshot-id work):

| Site | Object | Why skipped |
| --- | --- | --- |
| `xrr_container_sync.cpp` `xrr_spawn_item_with_snapshot` | container / trade / corpse item mints | `XrrItemSnapshot` carries no item id; reconcile is fuzzy section+props matching. Id-keying it IS the Wave 2/3 redesign. |
| `xrr_mirror_weapon.cpp` `spawn_weapon_entity` | NPC-mirror fallback weapon | equip channels (WEAPON_CHANGE / PLAYER_EQUIPPED) carry section+slot+addons only; the weapon is resolved by section match inside the NPC's inventory, never by wire id |
| `xrr_npc_inventory.cpp` `apply_inventory_payload` | NPC-mirror inventory | spawns from id-less `XrrItemSnapshot`s (ALIFE_NPC_INVENTORY) |
| `xrr_mirror_torch.cpp` `ensure_torch` | mirror head-torch | AI_TORCH is a 1-bit toggle (section hardcoded / from equip); no torch item id exists on any channel; resolution via `m_torches[client_id]` |

Not adoption sites at all — **host-side** mints the Wave-1 snapshot misclassified
(the host generator IS the id authority; `xrr_adopt_host_id` is peer-gated anyway):

| Site | Object |
| --- | --- |
| `xrr_rpc_player_sync.cpp` `handle_player_grenade_throw` (host path) | host-canonical grenade for a peer throw |
| `xrr_rpc_player_sync.cpp` `handle_player_item_drop` | host world item for a peer drop |

Peer-local (fresh, pool-drawn per §3.3.4 — never referenced by host-canonical ID on wire):

| Site | Object |
| --- | --- |
| `xrr_squad_sync.cpp:494` | local beacon markers |
| any vanilla/script spawn on the peer | local-only world objects; incl. the originator's own thrown grenade — the host id doesn't exist yet at mint time, PLAYER_GRENADE_LINK maps it after |
| `xrr_pending_restore.cpp:140` | peer gear — **moves to host-minted IDs after Track B** (§4.4) |

## 7. Waves

- **Wave 0 — primitives + telemetry (no behavior change). DONE 2026-07-25**,
  smoke-tested (two saves loaded + hosted, clean exit, zero ID-generator
  asserts, zero fatals). Shipped: `bIsFree` probe; bounded `tfGetID` overload
  + window plumbing in `xrServer` (armed by nothing); `uBlockUsedCount`
  per-block primitive; `xrr::idspace::log_high_water` logging live/max_id/used
  /virgin-tail plus free-block count, longest free run and a block-fill
  histogram, called from `start_host` / `start_host_lan`.
  **Result: the fixed boundary `F` is disproven — see §3.3.1.**
  *Note:* the telemetry only fires on host start, and the auto-host gate
  requires `!m_is_host`, so sampling a second save needs a **game restart**,
  not an in-game save load.
- **Wave 0.5 — free-block distribution + peer mint census. DONE 2026-07-25**,
  co-op session verified (host census silent, zero asserts/fatals both
  sides). Shipped: free-block/longest-run/fill-histogram lines in
  `log_high_water`; `xrr_note_fresh_id_mint` bridge call in the five engine
  fresh-mint sites (`spawn_item`, group clone, spawn-registry `create`,
  `Process_spawn` phantom + fresh-packet), peer-session-gated, segmented at
  `set_game_loaded` (bootstrap vs session), dumped at `end_session`.
  **Results: negotiated band disproven (zero free blocks, §3.3.2); lease pool
  sized (§3.3.3 — 3,973 session mints, ~200–300 genuinely local).**
- **Wave 1 — Track A for non-crossing mirrors. DONE 2026-07-25 (proto 60),
  gate PASSED** (two co-op sessions: join, container loot, NPC spawn/kill,
  transition, host save/load; zero CTDs/asserts/starvation both runs).
  Gate-driven fixes: bootstrap frontier captured once per world lineage
  (live watermark ratcheted to block 248 on re-entry — autosaved leased-id
  items inflate it); initial grant 2048 (a mid-drain refill queues behind
  the drain bulk on the same reliable FIFO — the initial grant alone must
  cover a full drain, measured 1.2-1.7k); refill deficit-sized at 50%;
  undrawn pool FreeID'd on clear (same-level rejoin keeps the world alive).
  Residuals (monitored, bounded by probe): 8 deterministic adopt-fallbacks
  (peer statics squatting host ids); ~100-360 refill-grant drops after a
  host QuickLoad (host re-mints ids leased in a prior world-entry that
  persist in the peer's autosave — §4.1 leak class, Track B shrinks it).**
  Original implementation summary:** Shipped: lease machinery end-to-end
  (CLIENT_READY frontier field, ID_LEASE_GRANT/ID_LEASE_REFILL, PerformIDgen
  pool draw via xrr_lease_draw, reserve-at-grant, starvation logs, lifecycle
  hooks: grant on CLIENT_READY / free on disconnect / drop on alife load /
  clear on world unload + session end); STATIC_RELEASED live broadcast +
  session-scoped fingerprinted join replay; spawn_item requested-ID
  passthrough; xrr_adopt_host_id probe helper; adoption routed at the
  mint+record sites: ground items, world objects, heli.
  **Discovered mismatch (§3.1 premise): the container/trade channel carries
  NO item id on the wire** — XrrItemSnapshot is fuzzy-matched by
  section+props, so its mints cannot adopt host IDs without the id-keyed
  reconcile that IS the Wave 2/3 redesign. Container/trade spawns stay on the
  fuzzy path + mirror_map for now. **Residual-site audit COMPLETE
  2026-07-25** (post-gate follow-up, no wire change): grenade mirrors +
  stash anchors routed; mirror-weapon / npc-inventory / torch confirmed
  unroutable until Wave 2 (id-less channels); the two rpc_player_sync sites
  reclassified as host-side mints — full result in §6.
  Original scope line kept below for the gate:
  `xrr_mint_mirror`; route mint sites through it; lease grant/refill +
  pool draw per §3.3.4/§3.6; fallback + loud logs; verify release/spawn
  ordering invariant.
  **Known accepted leak:** picked-up items still squat host-band IDs
  (§4.1) — logged when the resulting collisions hit the probe; this measures
  Track B's urgency with real numbers. Gate: full co-op session +
  transitions + rejoin; fallback hits only from the known pickup leak.
  ***Superseded 2026-07-27 — all three Wave 1 residuals above are CLOSED.***
  The 8 deterministic adopt-fallbacks were never "peer statics squatting host
  ids": they were `spawn_supplies` children (`m_tSpawnID = -1`, structurally
  invisible to the spawn-id bitset) plus the peer's own pre-grant mints — killed
  by the `[spawn]`-children sweep and by moving the lease onto `LOAD_LEVEL`. The
  refill-grant drops after a host QuickLoad were the host *dropping* its lease
  records when its own alife reloaded and re-minting into the freed band; the
  lease is now re-taken in the rebuilt generator instead. The §4.1 pickup leak
  closed with Track B Stages 2–4 (pickup/drop/container/trade are transfers, not
  destroy+re-mint). **Adopt fallbacks now measure 0 per session.**
- **Wave 2 — Track B possession refactor.** The big one. **Stages 0–5 SHIPPED
  and gate-PASSED (2026-07-25 → 27); Stage 6 remains. See
  `xrr_track_b_possession.md` — canonical for status.** It took FIVE proto bumps
  (61→65), not "the one proto bump" the scope line below predicted. **Staged plan
  DRAFTED 2026-07-25** (Stage 0 primitives
  + engine spikes → Stage 1 avatar inventory + gear-flip + INV_ITEM_OP
  re-key [the one proto bump] → Stage 2 pickup/drop transfers + LINK_LOCAL
  deletion → Stage 3 container/corpse id-keying → Stage 4 trade id-keying →
  Stage 5 glue removal + telemetry → **Stage 6 peer actions become requests
  (the vanilla routing model)**, added 2026-07-26: a peer stops acting locally
  on items it does not own and forwards the intent instead, which is what
  vanilla MP clients already do and what the shared id space finally makes
  replayable. Replaced the earlier first-wins-arbitration design.
  **Stage 6 is now ordered LAST and depends on Wave 6 (2026-07-28)** — see the
  ordering block after Wave 6 below.
  Original scope line: avatar real
  inventories + transfer flows (pickup/drop first, then container/trade),
  INV_ITEM_OP re-key (proto bump), refresh-on-transfer-out, `flCanSave`
  toggling, join gear-restore direction flip, save/load reconciliation.
  Gate: pickup→drop round-trip preserves host ID end-to-end; peer death
  corpse lootable with real state; host save during possession loads clean.
- **Wave 3 — collapse translation call sites.** Per-domain
  `resolve`/`wire_id` calls become direct `net_Find` (helpers as thin
  identity wrappers first). Gate: same test matrix green.
  *(2026-07-28: scoped and ready to write, but **BLOCKED behind Wave 6** — see
  the Wave 4 criterion below. An earlier note here called it unblocked; that
  rested on a root cause that turned out to be wrong.)*
- **Wave 4 — delete the map** (and `WORLD_ITEM_LINK_LOCAL`, and the fallback
  mint path) once field sessions show zero fallback logs. Keep the probe
  forever. *(2026-07-27: `WORLD_ITEM_LINK_LOCAL` already died in Stage 2, retired
  in place as `XRR_RETIRED_0x60`. The zero-fallback criterion is **MET for two
  players** — sustained 0 across the closing gates. Not yet demonstrated with a
  third machine, which is the one thing standing between here and Wave 4.)*
  *(2026-07-28: **three-machine gate run DONE** — 1 adopt fallback per peer,
  single cause. It is a **stale-mirror ORDERING defect**, and the fix is Wave 6's
  verb, so Waves 3+4 sit behind Wave 6 rather than in front of it.
  On NPC death the engine ejects the NPC's items; non-weapon items are re-parented
  back into the corpse, and **the active weapon legitimately stays on the ground**
  (vanilla behaviour — the comment at `xrr_world_items.cpp:456` says so, and the
  one-frame broadcast defer exists to filter exactly the items that go back).
  The host therefore correctly broadcasts `WORLD_ITEM_SPAWN` for the weapon. The
  peer cannot adopt that id because **its own stale copy — the mirror NPC's
  inventory item at the same host id — is still parented to the mirror**, and the
  thing that releases it is the corpse reconcile, which runs **262 ms later**.
  Destroy-after-adopt, i.e. the inverse of the spawn-before-destroy ordering every
  reconcile depends on. The fallback-minted item is NOT a phantom: it is the ground
  weapon wearing a fallback id.
  **Proof:** next world entry the same weapon arrives in the `JOIN_WORLD_ITEMS`
  bulk (bare `[LSS] Spawning object [wpn_sig55019741]`, no `census`, no
  `spawn #N … into=`) and adopts its host id **cleanly**, because by then no stale
  occupant exists. Ground path, not container path — the corpse never had it.
  **A suppression fix would have deleted the weapon from both peers' worlds.** An
  earlier version of this note claimed the opposite ("redundant delivery, suppress
  the transient") and was wrong; it is recorded here because it was the THIRD
  confidently-argued wrong theory in this refactor, and like the first two it fell
  to a log line rather than to more code reading. The question that settled it was
  "where does this item arrive on the peer NEXT entry", not "what does the code
  do".)*
- **Wave 5 — creature + avatar mirrors adopt host IDs.** ~~(optional, separate
  design; sync-uid retained as identity key)~~ **Amended 2026-07-28 (user): no
  longer optional, and the sync-uid DIES with it.** The uid was a hardening
  mechanism for id *correlation* — a second identity key, needed because a
  peer's local ids were arbitrary. Under adoption there is nothing to correlate,
  and keeping it is two identity keys for one concept.
  - **Dies:** `m_host_to_client` / `m_client_to_host` / `m_dead_host_to_client`,
    `uid_of_client`.
  - **Survives, because it was never about ids:** the mirror *set*
    (`xrr_is_mirror_npc` — "is this a host-owned clone" is a different question
    from "what is its id", and it is the most-used predicate in the whole
    engine-injection layer), the per-mirror AI-delta state, torch/prop lifecycle.
  - **Deliverable that must not lapse with the uid:** the uid's *second* job was
    recycling detection — the host frees id N and later mints it for something
    else. Shared ids make that hazard invisible rather than detectable. Replace
    it the way the item side did — **invariant plus detector** (host is sole
    minter, adoption verified at spawn, adopt-over-live logged) — NOT with
    another correlation. Same lesson as the vanilla `safe_release_manager`
    recycled-id defect found in the Stage 3 gate.
  - **Risk:** adoption arrives on the highest-churn path in the mod (cone-driven
    mirror spawn/despawn), where today it *cannot* fail because it does not
    happen. Build the detector with it, not after it.
  - **Payoff is legibility, not capacity.** The lease peaks at ~12 % draw and
    mirrors are most of that, so this makes an idle pool idler. What it buys is
    that one NPC stops reading as `parent=42675` on one peer and `parent=31613`
    on another — which is what made the 2026-07-27 multi-peer triage expensive.
- **Wave 6 — item ownership: the verb, the channel collapse, and routing.**
  NEW 2026-07-28. **Design doc: `xrr_wave6_reparent_verb.md` — treat THAT as
  canonical for this wave; the bullets below are the origin note.**
  **Scope enlarged 2026-07-28 (user), after the scoping pass:** the wave is no
  longer just the verb. It is (1) the verb, (2) the **channel collapse** — 16
  live item-domain messages → 8, most of what they carry becoming ownership
  transfers — and (3) **routing: Wave 2's Stage 6 is folded in.** Wave 2 is
  closed; if the architecture is changing, it changes now. Three fixes ride
  along (the avatar `can_save` teardown defect, the peer-destroy queue
  fingerprint, the grenade `flCanSave`).
  The verb itself is still the core primitive: *given a host item id the peer
  already holds and a destination it can resolve, move the existing entity
  there* — instead of destroying the local copy and letting another channel
  spawn a fresh one.
  - **Origin, and the FIRST GATE CASE:** the death-drop above. The host says
    "this item is now free-standing at (x,y,z)"; the peer already holds that
    exact item inside its mirror of the dead NPC. The correct action is to
    **detach the existing entity to the world** — the verb in its
    detach-to-world direction — instead of releasing the stale copy 262 ms late
    and minting a replacement. The general form of the defect is an asymmetry
    in the same channel: its REMOVE arm already refuses to act on a parented
    item (`WorldItemRemove BLOCKED … not a free-standing item`), while its SPAWN
    arm has no matching "I already have this, this is a move" check.
  - **Why the narrow alternative was rejected.** Releasing the stale occupant
    inside `spawn_ground_item` before adopting (destroy-then-adopt) would zero
    the fallback counter and unblock Waves 3+4 without building the verb — but
    it is one more guard bolted onto a hand-rolled substitute for an ownership
    change, which is the smell the architecture note names, and the verb
    subsumes it. Recorded so it is not re-proposed as a shortcut.
  - **The signature takes HOST ids and resolves internally.** That single
    decision is what makes Wave 5's deletion of the resolver a body edit rather
    than a call-site sweep. Callers must never pass local ids.
  - **Prove it on the corpse path first** — that destination is already resolved
    and `reconcile_container` already demonstrates the semantics (`kept=7`).
    Then convert the remaining destinations **one channel at a time, each with
    its own gate**: peer-relay takes, host pickups, container put/take, trade
    seen by a third machine, and — the biggest and least obvious — the NPC
    inventory snapshot, which today does a **clear + respawn of the entire
    inventory** (`xrr_npc_inventory.cpp:129`) where `reconcile_container`
    already shows the keep / move / spawn-only-what-is-new shape.
  - **Not a mechanical sweep.** Some destinations may have a real reason to
    release rather than move; each conversion can also delete a compensating
    mechanism rather than just changing a call.
  - **Measure of success is deletion, not addition:** `reanchor_task_item`
    (`xrr_patch_quests.script:224`, which exists *only* because "every
    host→peer→host transfer respawns the item under a new id"), the
    mirror-weapon fallback spawn, the sender-exclusion suppression layer,
    `s_pending_release`'s multiclick guard. Log signature: `[LSS] Spawning
    object` for things that already existed approaches zero, and reconciles
    shift from `spawned=N` toward `kept=N`.

### Ordering — REVISED AGAIN 2026-07-28 (third and current)

*(Revision history, because this list has moved three times in one day. v1 put a
standalone "death-drop suppression" step ahead of Waves 3+4 — that step does not
exist, the death-drop fix IS the verb's first application. v2 is the five-step
list below, now superseded in its tail. **v3 (current): Stage 6 is folded INTO
Wave 6, so routing no longer waits on Wave 5.** Latest wins.)*

**Canonical stage list now lives in `xrr_wave6_reparent_verb.md` §7** (stages
0–9). This section keeps only the inter-wave ordering:

1. **Wave 6 stage 1 — the verb**, with the death-drop (detach-to-world) as its
   first gate case. Nothing else can start: while a fallback still exists, the
   map it falls back to cannot be deleted.
2. **Waves 3 + 4** — the item-side call-site collapse and map deletion, once the
   verb has zeroed the last fallback class at three machines. Scoped, small, and
   the wave's first real deletion — take them as soon as the criterion is
   genuinely met. (They are Wave 6 stage 4 in the new list; taking them there or
   here is the same commit.)
3. **The rest of Wave 6** — the fact channel, the container snapshot, and
   **routing** (stages 5–7), plus the folded-in fixes.
4. **Wave 5** — creature/avatar adoption, uid deleted, detector built with it.
   **No longer blocks routing** — see below.

Steps 2 and 3 can interleave: Waves 3+4 need only the *first* verb application
(the one that kills the fallback), not the whole rollout.

**The one hard dependency, and why it no longer implies "routing last".**
Stage 6 makes the originator receive its own action through the same broadcast
everyone else gets — it *stops excluding the sender*. If the receive path is
still destroy+create, that turns every peer take into a churn event, where today
acting locally moves the entity correctly. **Stage 6 without the verb is a
regression.** But that dependency is on **the verb**, not on Wave 5 — nothing in
routing needs creature/avatar adoption. So once the verb ships inside the same
wave, routing can ship with it, and Wave 5 moves out from in front of it. That is
the whole content of the v3 revision.

**What is NOT ordered here, deliberately.** Waves 3/4 and Wave 5 delete two
*different* maps — the item `mirror_map` and the creature registry — on
independent schedules, and neither is a prerequisite for the verb, which needs
destinations to be *resolvable*, not *identical*. Quest give-in splits the same
way: its item half is Wave 6 payoff (`reanchor_task_item` dies), but its
counter half (`actor_has_item` / `_amount` / `_count` wraps,
`xrr_patch_quests.script:1082-1099`) is the **actor-singleton** class, not the
identity class — it belongs with `docs/archive/xrr_nearest_player_actor_gates.md`
and its §4.2 slice, and shared ids do nothing for it.

## 8. Risks / open questions

1. ~~**`F` sizing.**~~ **RESOLVED 2026-07-25 twice over.** The fixed boundary
   fired worse than feared (whole range consumed, §3.3.1), and the negotiated
   band died on the follow-up measurement (zero entirely-free blocks,
   §3.3.2). Superseded by the host-leased pool (§3.3.3), which has no
   free-block requirement. Its own top risks: the **released-statics re-mint
   dependency** (named in §3.3.3 — needs the Wave 1 release-broadcast audit)
   and **pool starvation** if a session's local-mint volume outruns refill
   (census says 200–300 draws vs a 1,024 lease; log at 80% consumption
   anyway).
   *Outcome 2026-07-27:* lease shipped at **2048** per peer, not 1024, because a
   mid-drain refill queues behind the drain bulk on the same reliable FIFO — the
   initial grant alone must cover a full drain. **Starvation has measured 0 on
   every gate since**, and no refill has ever been requested. The one starvation
   episode in this wave's history was not volume at all: the lease was being
   granted too late to exist before the peer's world build (fixed by moving it
   onto `LOAD_LEVEL`, proto 63). Multi-peer capacity is still unmeasured — two
   simultaneous 2048-id leases from one generator is a three-player question.
2. **Release/spawn ordering across message classes.** If any mirror mint
   travels unreliable or on a different stream than the release broadcast,
   the probe-fallback masks it — audit and fix the ordering in Wave 1, don't
   rely on the mask.
3. ~~**Statics identity is assumed, not enforced.**~~ **RESOLVED 2026-07-27, and
   more thoroughly than the sampling probe proposed here.** Three mechanisms now
   cover it: (a) an **`all.spawn` fingerprint in HELLO** (proto 65) — CRC over the
   spawn header's compile-time GUID, graph GUID, version and counts, read from the
   file on both sides, rejecting a divergent world at connect with its own reason
   token instead of sampling pairs after the fact; (b) **`STATIC_LIVE_SET`** plus
   the `[spawn]`-children sweep, which reconciles the peer's statics against the
   host's live set every entry — this is what handles the exposure named here, a
   host save whose population has moved on from a fresh all.spawn build; and
   (c) a **per-entry divergence alarm** (`WORLD-BUILD DIVERGENT` at ≥32 adopt
   fallbacks), so a break that slips both is loud rather than silent.
   **One residual, quantified and deliberately unfixed:** `randF()` is inclusive
   of 1.0, so the engine's `[spawn]` handler skips an item 1-in-32768 per roll
   (~96 rolls/build ≈ 0.29 % per world build), and a skip shifts every later id.
   No `[spawn]` block in all.spawn uses `prob=`, so the roll is meant to always
   pass. The one-line fix is unconditional and touches solo behaviour; user
   declined 2026-07-27, mitigated by (c).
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
