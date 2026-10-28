# Static world seed — host-authoritative replication of script-created world fixtures

Status: **implemented 2026-08-08** (`JOIN_WORLD_SEED` = 0xB1, proto 74 —
canonical values live in the source, per the protocol rules), **pending
in-game gates (§7)**. Reworked same day after design review: added the
ownership split with the world-object channel (§4.5), the destroy path (§4.6),
probe-first id adoption (§4.4), and fixed the filter's `can_save()` misuse
(§4.1). Implementation deviation from the reviewed draft: a **third apply
seam** was needed for the detached-rejoin LOAD_LEVEL (see §4.3).

Scope decision (user, 2026-08-08): build the **general mechanism**, not per-mod
patches and not a narrow widening of the world-object channel. Land the stash mod
first as the verification gate; the other three exemplars fall out for free.

---

## 1. The problem

A class of GAMMA mods seeds the world with **permanent static fixtures** by script
at new-game time — fixed coordinate tables run once, guarded by a flag in
`alife_storage_manager` state. The host runs them and gets the objects. The peer
runs them too and gets nothing: every `alife():create` is refused by the
client-create gate.

Measured on the GAMMA peer log (`D:\Games\Anomaly GAMMA Peer\appdata\logs\`),
one fresh join: **1089 refused creates**.

| Section family | Count | Mod | Entry point |
| --- | --- | --- | --- |
| `inventory_box` | 475 | `58- New Stashes Location - Tweaki_Breeki` | `tb_new_stashes.script` monkey-patches `treasure_manager.init_settings` |
| `tb_stsh_*` / `tb_btsh_*` | 450 | same | same — `O_PHYSIC` visual props for the boxes |
| `zone_radioactive_*` | 151 | `G.A.M.M.A. Radiation Dynamic Areas` | `on_game_load` → `spawn_radiation_fields_at_new_game` |
| `veh_*` | 25 | `G.A.M.M.A. Vehicles in Darkscape` | `actor_on_first_update` |
| `lc_*` | 2 (of 16 configured) | `Garbage Transition Point in Rostok CLOSER`, `159- Extra level transitions - Demonized` | `actor_on_first_update` |

Two of them also break mid-callback: `lc_custom.script:27` and
`lc_extra_transitions.script:85` do `se = alife():create(...)` then `se.position`
with no nil check. The peer log shows both aborting through our per-callback
isolation guard (`actor_on_first_update callback isolated: … attempt to index
local 'se' (a nil value)`) — no CTD, but the rest of each callback never runs,
which is why only 2 of the 16 configured level changers even reach a create.

### Where the block is

`xrr_patch_client.script:381` arms `XrrNet():SetClientCreateGate(true)` →
`xrr_client_alife_create_blocked` (`xrr_mirror_registry.cpp:333`).

The Lua `_G.alife_create` override at `xrr_patch_client.script:354` does **not**
catch these: `alife_create_item` routes through `itms_manager.create_item` →
`alife():create` directly, and three of the four mods call `alife():create`
themselves. Only the C++ gate stops them. The gate is correct and stays.

---

## 2. Why letting the peer create them is not an option

- **ids.** Peer mints would not match the host's. Everything id-keyed —
  container sync, stash spots, stash tasks, `item_radio` stash frequencies —
  diverges.
- **non-determinism.** `gamma_dynamic_radiation_areas_from_arzsi.script` rolls
  `math.random(1, 100) <= Chance_to_spawn` per smart terrain. The two sets differ
  by construction, before ids even enter the picture.
- **post-create CSE mutation.** The same mod writes a custom shape/radius into
  the spawned CSE via `utils_stpk.set_anom_zone_data`. Replaying section +
  position loses it.

Deterministic parallel simulation is not recoverable here. Host-authoritative is
the only model.

---

## 3. Why the existing world-object channel doesn't carry it

`xrr_world_objects.cpp`:

1. **Filter.** `xrr_is_world_object_se` requires a `CSE_PHSkeleton` mixin.
   `CSE_ALifeInventoryBox` derives from `CSE_ALifeDynamicObjectVisual` only
   (`xrServer_Objects_ALife.h:655`) — 475 of the 925 stash objects fail outright,
   as do the radiation zones and level changers. Only the `tb_stsh_*` /
   `tb_btsh_*` props (`O_PHYSIC`) pass.

2. **Wrong lifecycle — the real reason.** The channel mirrors an object *while
   the host keeps it online*: `xrr_on_world_object_offline` broadcasts
   `WORLD_OBJECT_REMOVE` on the host's offline transition and the peer's copy is
   destroyed. A permanent world fixture would blink in and out as players move.
   Worse, the peer's **own** a-life registry never owns it, so peer-side registry
   scans never see it — `treasure_manager.on_game_load` walks ids 1..65534 for
   invbox clsid to build `caches`, and would build it 475 entries short forever.

3. **Host-level-bound.** The peer bubble *is* wired into the switch
   (`xrr_nearest_actor_distance` at `alife_dynamic_object.cpp:178,200`), so
   "far from the host, same level" is covered. But the switch walk iterates
   `CALifeLevelRegistry`, and `setup_current_level()` builds that from
   `actor()->m_tGraphID`'s level (`alife_graph_registry.cpp:71`) — the **host
   actor's** level. A peer on a different level is outside the walk entirely.

Point 2 is the decisive one and holds independently of the other two: these
objects are all.spawn content that a script happens to author. They must live in
the peer's own registry, offline, and be onlined by the peer's own a-life — the
same shape `resolve_or_spawn_stash_anchor` (`xrr_pda_stash.cpp:138`) already uses
for deployed stashes.

The channel still *touches* the same objects, though: the PHSkeleton subset of
the seed's cargo passes `xrr_is_world_object_se` too. §4.5 draws the ownership
boundary — without it the channel's release paths destroy what the seed installs.

---

## 4. Design — the seed channel

### 4.1 Filter — `xrr_is_static_world_seed_se(CSE_Abstract*)`

New predicate, new file `sync/xrr_world_seed.{h,cpp}`. Not a widening of
`xrr_is_world_object_se` — the two answer different questions (that one asks
"should I mirror this while it's online", this one asks "is this a fixture the
peer's registry is missing").

```
smart_cast<CSE_ALifeObject*>               // required — the flag test below needs it
ID_Parent == u16(-1)                       // parentless
m_tSpawnID == ALife::_SPAWN_ID(-1)         // runtime mint, not all.spawn
m_flags.test(CSE_ALifeObject::flCanSave)   // excludes our own mirror/proxy/anchor artifacts
!smart_cast<CSE_ALifeItem*>                // world-items channel
!smart_cast<CSE_ALifeCreatureAbstract*>    // mirror channel
!smart_cast<CSE_ALifeHelicopter*>          // heli channel
!smart_cast<CSE_ALifeOnlineOfflineGroup*>  // squad channel
!xrr_is_sleep_deployable_section(...)      // stash channel owns beds
```

`m_tSpawnID == _SPAWN_ID(-1)` is the established runtime-mint discriminant —
already used in five places (`xrr_alife_send.cpp:563,575,631`,
`xrr_id_space.cpp:131,479`). It is what makes this mod-agnostic: the filter
never names a mod, a section, or a class the mods happen to use.

The flag test excludes our own transient sync artifacts (materialized stash
anchors, mirror props — every one is minted with `flCanSave` cleared). It must
read the flag **directly**, never through `can_save()`: the PHSkeleton-derived
classes override `can_save()` to `CSE_PHSkeleton::need_save()`
(`xrServer_Objects_ALife.cpp:813,1318,1917`), which tests a *different* flag on a
*different* member (`flNotSave`, `xrServer_Objects.h:206`) and never reads
`flCanSave` at all. `peer_owned_anchor` (`xrr_pda_stash.cpp:195-201`) is the
existing precedent for the direct `m_flags.test` read.

The same predicate serves twice: host-side it selects the seed cargo; peer-side,
evaluated on the peer's **own** SE, it answers "is this seed-owned" (§4.5). Both
inputs round-trip through the spawn packet, so the two sides agree by
construction: `m_tSpawnID` is written/read at `xrServer_Object_Base.cpp:235,341`,
`m_flags` at `xrServer_Objects_ALife.cpp:433,492`.

### 4.2 Wire — the host's `Spawn_Write` packet, not a field list

Per entry: `u16 spawn_len, u8[spawn_len], u16 update_len, u8[update_len]` —
the raw output of `Spawn_Write(packet, FALSE)` + `UPDATE_Write`.

This is the vanilla mechanism twice over: it is what `CALifeObjectRegistry::save`
writes into a save (`alife_object_registry.cpp:31-43`) and what
`CALifeSimulatorBase::create` uses to clone one CSE onto another
(`alife_simulator_base.cpp:164-170`). It carries the anomaly shape blob, the car
config, the level-changer story id and the box tip text with **zero per-class
code**.

It also idles the `AUTH_F_SPAWN_SAFE` workaround for fixtures: the join-auth
walk's spawn arm (`xrr_world_objects.cpp:621-648`) only fires for host entries
absent from the peer's registry, and seeded fixtures are already identity-present
when it runs (§4.3 ordering). The flag itself stays — transient debris minted
before a join still needs it. Actually retiring it would mean migrating the auth
walk onto seed-style packets, which this design does not propose.

New `XrrMsgType`: `JOIN_WORLD_SEED`, appended at the end of its section — read
the next-free slot from `xrr_net_rpc.h` at implementation time, do not carry a
number over from this doc. Chunked with `JoinBulkChunker`
(`sync/xrr_join_chunk.h`), which needs no terminator.

`XRR_PROTOCOL_VERSION` bumps (read the current value from
`xrr_net_handshake.cpp` at implementation time). The §4.5/§4.6 changes are
C++-behavior only — no additional wire change beyond `JOIN_WORLD_SEED` itself.

### 4.3 Seam — ordered ahead of `LOAD_LEVEL`, applied at world-create

The seed must be in the peer's registry **before** peer scripts run. Reuse the
id-lease pattern exactly:

- **Host:** emit the `JOIN_WORLD_SEED` chunks on the reliable channel
  *immediately before* `send_rpc_to(peer_netid, XrrMsgType::LOAD_LEVEL, …)`
  (`xrr_net_send_level.cpp:142`). Reliable GNS delivery is ordered per
  connection, so all chunks are buffered by the time the peer processes
  LOAD_LEVEL — no completeness gate needed. **Verify the ordering assumption
  against the dispatcher before relying on it (§7 gate 0).**
- **Peer:** accumulate chunks into a stash (`xrr::worldseed::peer_stash(...)`),
  mirroring `xrr::idspace::peer_stash_lease`.
- **Apply at world-create**, right after `peer_apply_stashed_lease` — both seams,
  `xrr_net_manager.cpp:306` and `xrr_net_level_change.cpp:202`, idempotent, first
  one wins (same rule the lease already documents). The seam's preconditions
  cover §4.4's needs: the lease apply already pokes `Level().Server`'s id
  generator at the same spot, so the server (and `g_pGameLevel`) are up.
- **Third seam (found at implementation): the detached-rejoin LOAD_LEVEL.**
  The lease's Wave-5 inline apply in `xrr_rpc_join.cpp` marks the one
  LOAD_LEVEL that leads to neither a boot nor a ChangeLevel — the peer's
  fresh world is already built and live, so no world-create follows and a
  stashed seed would never apply. The seed applies inline there too. On this
  path the fixtures land *after* the fresh boot's scripts ran their (refused)
  creates: every id-keyed sync is coherent, but script-derived state
  (`treasure_manager.caches`) stays short until the next world build —
  accepted, same class as the §5.1 mid-session limitation.
- **Burst hygiene:** the host prefixes every seed burst with a reset-marker
  chunk (`count == 0xFFFF`), so a stale stash from an aborted world build —
  or from a burst that carried zero entries — can never leak into the next
  build. Session end additionally drops any un-applied stash.

Ordering evidence from the peer log of the last GAMMA run:

```
3225  [idspace] lease: 2048 ids stashed from LOAD_LEVEL — applied at world-create
6698  [idspace] lease grant: 2048/2048 ids accepted        ← world-create
10188 ----- [475] New Stashes Created! -----                ← treasure_manager scan
10425 alife():veh_niva blocked on client                    ← actor_on_first_update seeders
```

The seed lands at 6698, well ahead of both script phases. It also lands ahead of
the join-auth reconcile (Phase A traffic on the same ordered channel), which
§4.2 and §4.5 both rely on.

### 4.4 Apply — the vanilla clone-from-CSE path

Per entry, peer side, mirroring `CALifeSimulatorBase::create`
(`alife_simulator_base.cpp:196-224`) and `CALifeObjectRegistry::get_object`:

```
read section from the packet head (r_begin → r_stringZ, as get_object does)
skip if the peer already has this id with this section (idempotent re-apply)
if (xrr_adopt_host_id(host_id, section) == u16(-1))
    skip entry, loud log                  // never mint a seed entry identity-less
F_entity_Create(section) → smart_cast<CSE_ALifeDynamicObject*>
Spawn_Read(spawn_packet)          // restores ID, m_tSpawnID(-1), flags, position, gvid, subclass state
UPDATE_Read(update_packet)
server().PerformIDgen(host_id)    // safe: probed free above, same tick, no allocation between
set_name_replace(...)             // matches the id, as spawn_item does
register_object(obj, true)
```

**Id adoption is probe-first, skip-on-taken.** `PerformIDgen` on a taken id is an
`R_ASSERT` CTD, not a failure code (`xrr_mirror_spawn.cpp:129-136` documents the
contract) — a bare `PerformIDgen(host_id)` here would CTD the peer at
world-create on the first collision, on a path that runs ~1100 times per join.
`xrr_adopt_host_id` (`xrr_mirror_map.cpp:84`) is the existing helper: it probes
`xrr_id_is_free`, and on a taken id logs the occupant diagnostics and feeds the
WORLD-BUILD DIVERGENT alarm — exactly the right instrument, because seed ids
colliding at this seam *means* world divergence: seeded ids sit below the host's
frontier, the lease block above it, and the peer has minted nothing of its own
yet, so the two ranges are disjoint by construction.

Unlike the live channels, the fallback on a taken id is **skip, not
identity-less mint**. A fixture at a wrong id poisons every id-keyed sync the
seed exists to serve (§2), and minting it at a fresh peer-local id squats on a
number the host will later assign to something else — the exact failure class
the id-space work measures. A missing fixture plus a loud log beats either.

**`flCanSave` stays TRUE on seeded copies — as the identity marker, not a save
gate.** Two reasons it is not about saving: the peer's world is always freshly
built (fresh join, local `ChangeLevel`, or fresh rejoin from PeerDb — the peer's
a-life save is never restored as a world), and for the PHSkeleton classes
`can_save()` never reads `flCanSave` anyway (§4.1). What the flag actually does
on the peer is discriminate identity objects from channel-minted mirrors — the
convention `spawn_world_object` (`xrr_world_objects.cpp:232-241`), the reconcile
walk (`:593`), and `peer_owned_anchor` already share. §4.5 makes it load-bearing
for the seed.

Objects land **offline**, at the host's gvid, so they sit on the correct level in
the peer's registry and the peer's own a-life onlines them by its own proximity —
exactly like all.spawn content. No `add_online` at load time (see
[render-physics-anim.md](../../engine/render-physics-anim.md#objects-spawned-during-load)).

### 4.5 Ownership — the seed vs the world-object channel

The two filters overlap: everything passing `xrr_is_world_object_se` (parentless
PHSkeleton, non-item/creature/heli, not a bed) that is also a runtime mint passes
the seed filter too. On the current GAMMA profile that is 475 of ~1115 seeded
objects — the 450 `tb_stsh_*`/`tb_btsh_*` props and the 25 cars — plus any
transient debris alive in the host's registry at join.

The spawn side is safe: `try_link_existing_world_object`
(`xrr_world_objects.cpp:254`) identity-links on matching id+section, so a
`WORLD_OBJECT_SPAWN` for a seeded fixture is a no-op. The channel's two
**release** sites are not:

1. **Offline remove.** Host onlines a seeded prop as a player approaches, then
   offlines it as they leave → `xrr_on_world_object_offline` →
   `WORLD_OBJECT_REMOVE` → peer `release_local_object` (`:181`), whose ownership
   guard (`:195`) is `xrr_is_world_object_se` — which the seeded prop passes.
   The peer's copy is destroyed. Walking the host through Darkscape would strip
   the peer's registry of exactly the fixtures the seed just installed.
2. **Join reconcile.** `reconcile_world_objects` pass 1 (`:577-616`) releases
   any peer-online identity object missing from the host's **online-only** auth
   snapshot (`:508-515`). A seeded fixture near the peer's spawn point is
   onlined by the peer's own a-life while staying offline on the host — exactly
   that shape. For all.spawn statics this release is accepted churn ("re-minted
   by the host's next online broadcast", `:584-588`); for a seeded fixture the
   re-mint comes back as a *mirror*, and the registry identity is gone.

This is the two-sources-of-truth smell, and the codebase already documents the
resolution for beds (`xrr_world_objects.cpp:30-37`): one owner per object across
every path. The bed precedent excludes by section; the seed needs a class-wide
rule.

**The rule: ownership is decidable only on the peer.** Host-side, a transient
debris piece and a permanent fixture are indistinguishable — both are parentless
runtime-mint PHSkeleton SEs with `flCanSave` TRUE. Peer-side they differ
durably: a fixture's copy came from the seed with identity intact
(`flCanSave` TRUE, `m_tSpawnID == -1`, both restored by `Spawn_Read` — §4.1),
while a debris copy was minted by `spawn_world_object` as a mirror
(`flCanSave` cleared). So **the seed predicate evaluated on the peer's own SE is
the ownership test**, and the guards go where the decision is possible:

- `release_local_object`: after the existing world-object guard, skip
  seed-owned SEs (`xrr_is_static_world_seed_se(se)`). A host offline edge means
  nothing to an object the peer's own a-life manages; the destroy case gets its
  own voice in §4.6.
- `reconcile_world_objects` pass 1: skip seed-owned SEs before the `host_by_id`
  lookup — peer-online/host-offline is a legitimate state for them, not
  staleness.

No new state, no seeded-id registry to maintain, no host-side change — the host
keeps broadcasting spawn/remove for online fixtures, the peer identity-links the
spawns (harmless traffic) and ignores the removes. Behavior of the existing
cargo is untouched by construction: all.spawn statics fail the seed predicate on
`m_tSpawnID`, mirrors fail it on `flCanSave`, so both keep their current
release-respawn lifecycle exactly.

One accepted nuance: at join the seed also carries the host's live transient
debris (it passes the filter host-side). Those become identity copies on the
peer instead of mirrors. Their host-side destroy reaches the peer through §4.6,
and they age out of the picture at the next world build either way.

**Third owner, found in run 1: the dynamic-anomaly channel.** GAMMA's
per-emission `zone_mine_*` zones pass the filter (runtime mints, parentless,
`flCanSave` TRUE) — 1841 of 2964 entries on the first real save — but
`ANOMALY_ZONES_SYNC` already owns them end to end: it spawns them on the peer
at adopted host ids (`on_dyn_anomaly`, proto 64) and re-rolls them per
emission, which the one-shot seed cannot follow. A class split cannot separate
them from permanently seeded zones (`zone_radioactive` and `zone_mine_*` share
the `ZS_*` classes), so the walk excludes them **by id**, queried once per send
from the same table that channel syncs (`bind_anomaly_field.dyn_anomalies`,
all levels, via `xrr_collect_dyn_anomaly_ids`). The census line logs the
excluded count — no silent cap.

### 4.6 Removal — the destroy voice for seeded fixtures

Host-side releases of runtime-mint fixtures are invisible to the peer today, and
§4.5 makes the one message that used to (incidentally) cover the PHSkeleton
subset a deliberate no-op for seed-owned copies. Both facts trace to the same
line: `xrr_on_alife_entity_release` (`xrr_alife_send.cpp:775-797`) broadcasts
`STATIC_RELEASED` for non-creatures only when `m_tSpawnID != _SPAWN_ID(-1)` —
the exact inverse of the seed's discriminant. The seed's entire set is invisible
to the release channel by construction, and the non-PHSkeleton classes
(inventory boxes, radiation zones, level changers) never had any other removal
path: a host-side release would leave a permanent ghost on the peer.

**Fix: widen the static branch to the seed set.**

```cpp
if (se->m_tSpawnID != ALife::_SPAWN_ID(-1) || xrr_is_static_world_seed_se(se))
    xrr_broadcast_static_released(...);
```

The peer handler needs no change: `xrr_handle_static_released`
(`xrr_alife_send.cpp:748-773`) already releases by id + section fingerprint and
already handles offline copies and a peer on a different level than the released
object — exactly the states a seeded fixture can be in.

Accepted redundancy: a runtime-mint PHSkeleton destroy now fires both
`WORLD_OBJECT_REMOVE` (mirror path) and `STATIC_RELEASED`. All.spawn PHSkeleton
destroys already double-voice the same way today (`xrr_on_world_object_destroy`
+ the `m_tSpawnID != -1` branch), and both handlers are id+section-fingerprinted
no-ops on the second arrival. `WORLD_OBJECT_REMOVE` cannot simply take over the
job because it conflates offline with destroy — the peer must ignore it for
identity fixtures (§4.5) precisely because it cannot tell which one it is
seeing. If the redundancy ever matters, the cleanup is a reason byte on
`WORLD_OBJECT_REMOVE` (the world-items channel's `XRR_ITEM_REMOVE_OFFLINE` /
`_DESTROY` precedent) — not proposed now.

### 4.7 Alternative considered — level-scoped seeding (rejected)

The peer is never on a level the host group isn't (transitions are a group
`ChangeLevel` / fresh rejoin), and the seed is rebuilt at every world build, so
seeding only the peer's target level looks sufficient. Rejected:

- The savings are trivial — §6's whole-world estimate is ~100–150 kB reliable,
  once per world build, with no CObject cost — while the level filter adds a
  gvid→level mapping that can be wrong.
- It reintroduces the §1 breakage. The seeder callbacks create their full
  cross-level tables from one callback: with off-level changers missing from the
  peer's registry, `get_story_se_item` misses, the refused re-create returns
  nil, and the `se.position` deref aborts the whole callback — current-level
  entries included. Likewise `treasure_manager`'s `caches` walk and stash-task
  picks span all levels; a partial registry diverges them from the host again.
- Full registry parity is the general mechanism. Scripts do global registry
  scans and story-id lookups without caring what level is loaded; a deliberately
  partial registry is a new divergence class needing per-mod audits. The peer
  already holds the whole world's all.spawn content — the seed extends that
  existing parity to runtime mints instead of making them the lone exception.

---

## 5. What this fixes without touching a single mod

With the seed applied before scripts run:

- **`treasure_manager`** — the `on_game_load` registry scan finds all 475 boxes,
  so `caches` / `caches_count` match the host. Stash tasks, `get_random_stash`
  picks, `box_in_same_map`, "Stash found" and `item_radio.clear_stash` all line
  up. The existing stash-spot channel (`JOIN_STASH_SPOTS` / `MAP_SPOT_DELTA`)
  then identity-links to a real local box instead of materializing an anchor.
- **`lc_custom` / `lc_extra_transitions`** — `get_story_se_item(sec)` finds the
  seeded level changer, so the create is never attempted, `se.position` never
  nil-derefs, and both `actor_on_first_update` callbacks complete. All 16
  transitions appear, not 2.
- **radiation zones / vehicles** — present on the peer with the host's shapes and
  configs.

The seeder scripts still run on the peer and their creates are still refused —
925 + 151 + 25 + 14 refusal lines stay in the log. That is correct: the gate is
what keeps the peer from minting a second, id-divergent copy. Consider demoting
`xrr_client_alife_create_blocked`'s per-call `Msg` to a counted summary now that
this volume is expected (§7 gate 7).

### 5.1 What this deliberately does not cover

- **New fixtures created after join.** The seed is a join/world-build one-shot.
  A PHSkeleton fixture minted mid-session still travels the world-object channel
  as a transient mirror (unchanged — §4.5 guards only seed-owned identity
  copies) and gains identity at the peer's next world build. A non-PHSkeleton
  fixture minted mid-session (a new inventory box, zone, level changer) reaches
  the peer only at the next world build. Widen later only if a real exemplar
  shows up. *Releases* after join are covered — that is §4.6, not a gap.
- **Behaviour of the seeded objects.** A seeded car exists on the peer; whether
  driving it syncs is the vehicle-sync question, untouched here.

---

## 6. Volume

~1115 entries on the current GAMMA profile — a **floor, not a target**: the
figure is derived from the peer's refusal count, which undercounts the level
changers (both seeder callbacks aborted after 2 of 16) and counts nothing the
host accumulated over its save's lifetime (debris and other runtime mints the
filter legitimately admits — an aged host save seeds more than a fresh one).
Spawn+update packets are roughly 80 B (inventory box) to ~200 B (anomalous zone
with shape data); estimate 100–150 kB reliable, once per world build. Measure it
(§7 gate 6) rather than trusting the estimate. The apply is offline CSE
construction only — no CObject creation — so the world-create cost should be
small.

---

## 7. Gates

Each gate is a separate in-game run; do not batch. Host + peer logs archived
before each relaunch (the engine truncates on launch).

0. **Ordering assumption.** Confirm `XrrRpcDispatcher::send_reliable` gives
   ordered per-connection delivery with no lane split. If it does not, inline the
   seed into LOAD_LEVEL instead and re-measure §6. *Static read, not a run.*
1. **Filter census.** Host-side only, log the filter's hit count and a section
   histogram at join. The check is the histogram, not the total: all four §1
   families present (`inventory_box` ≈ 475, `tb_*` ≈ 450, `zone_radioactive_*`,
   `veh_*`, `lc_*` at its full configured count), plus whatever runtime mints
   the host save has accumulated on top. A missing family means the predicate is
   wrong before any wire code exists. Log the adopt-skip count on the peer once
   the apply exists — expected 0; any skip is the divergence alarm working.
2. **Stashes.** Peer sees all 475 boxes and their props; `caches_count` matches
   the host; a stash marked on the host opens on the peer with matching contents;
   taking from it fires "Stash found" on the taker.
3. **Ownership guards (§4.5).** Three checks in one run: (a) host walks into and
   out of a seeded prop cluster — the peer log shows no `WorldObjectRemove`
   releases for seeded ids, and the props are still present when the peer visits
   later; (b) the join reconcile's `WorldObjectAuth` summary shows
   `local_released=0` attributable to seeded ids; (c) an all.spawn physics prop
   still follows the old release-respawn cycle (push a barrel near the host,
   leave, return — peer position stays fresh), proving the guards changed
   nothing for existing cargo.
4. **Destroy path (§4.6).** Host-side debug release of a seeded fixture, twice:
   once while the peer's copy is online, once while it is offline/cross-level.
   Both arrive as `STATIC_RELEASED` and remove the peer's copy; no ghost.
5. **Level changers + zones + cars.** All 16 transitions appear on the peer's
   map; no `actor_on_first_update callback isolated` lines for `lc_custom` /
   `lc_extra_transitions`; the Garbage↔Bar shortcut works from the peer.
   Radiation zones apply the same dose at the same coordinates on both machines
   (shape blob survived `Spawn_Read`). Cars appear and do not CTD on the peer's
   `net_Spawn`. Zones and cars are the round-trip risk; if either fails, gate
   that class out of the filter and log the exclusion rather than shipping a
   crash.
6. **Volume + timing.** Actual seed bytes and the world-create apply cost in ms.
7. **Noise.** Decide on the create-gate log demotion once the expected refusal
   volume is confirmed steady.
8. **Solo/host regression.** No session → the filter, the seam, and the §4.5/4.6
   guards are inert (all sit behind session-active/peer checks; the widened
   release branch is host-broadcast only); `build.ps1` DX11-AVX solo new game +
   load reaches the world unchanged.

## 8. Run log

### Run 1 — 2026-08-08, GAMMA host (aged save, l05_bar) + peer, LAN

**FAILED: peer stranded on the connecting dialog, twice.** Host census:
2964 entries, 597,138 bytes, 633 chunks — 1841 of them `zone_mine_*`
dynamic-anomaly zones the design had not anticipated. Root cause chain:

1. GNS's default per-connection send buffer is 512 KB; a reliable send that
   does not fit returns `k_EResultLimitExceeded` and the message is dropped,
   not queued.
2. The 597 KB seed burst overran the buffer mid-stream, and the LOAD_LEVEL
   sent right behind it was silently dropped — `send_reliable` ignored the
   result, so neither log showed a reason.
3. The peer never received LOAD_LEVEL, timed out on the connecting dialog and
   closed (`end_reason=1000 'Application closed connection'` host-side).

Three fixes, all shipped together:

- **Dyn-anomaly exclusion** (§4.5 third-owner note) — cuts the seed to
  ~1123 entries / ~230 KB on the same save.
- **Send buffer raised to 4 MB** at all four listen/connect sites
  (`xrr_net_sockets.cpp`) — the join flow's burst headroom, independent of the
  seed.
- **Reliable send failures are now loud** (`send_reliable`,
  `send_to_host_reliable`, `relay_raw_reliable_except`): a dropped reliable
  RPC prints `RELIABLE SEND FAILED` with type, size and EResult. The silent
  variant of this failure cost the whole diagnosis.

Retest = the same §7 batched run.

### Run 2 — 2026-08-08, same pair, after the run-1 fixes

**Join succeeded; seed still did not apply.** Host side fully healthy: 1136
entries / 242,114 bytes / 268 chunks, 1828 dyn-anomaly ids excluded, zero
`RELIABLE SEND FAILED`. Peer side: a seeded stash's *prop* was visible (it
rode the world-object channel) but the inventory box was not openable — the
box class only comes from the seed, and the peer log shows the whole seed
stashed *after* `set_game_loaded` and dropped unapplied at session end
(`stash: dropping 1136 entries`).

Root cause: `dispatch_pending_join`'s whitelist. The menu-time drain
dispatches only join-flow message types and re-queues the rest — LOAD_LEVEL
is whitelisted, JOIN_WORLD_SEED was not, so **LOAD_LEVEL overtook the chunks
in dispatch order** despite trailing them on the wire. The world built with an
empty stash; both seams no-opped silently; the chunks dispatched only when the
game-loaded gate opened (631 messages deep), into a stash no seam revisits.

Two fixes:

- `JOIN_WORLD_SEED` added to `is_join_flow_msg` — the handler only buffers
  bytes (no world, no Lua), and queue FIFO then preserves the wire order
  chunks-before-LOAD_LEVEL on every path.
- The apply seams log `apply seam: stash empty` in a peer session (quiet
  solo) — the silent empty-stash no-op is what let run 2 look healthy until
  the box was touched.

Lesson recorded in §4.3's ordering claim: "same reliable stream" guarantees
wire order, but the peer's *dispatch* order is governed by the menu-time
whitelist — any new pre-LOAD_LEVEL message must join that whitelist.

### Run 3 — 2026-08-08, same pair, after the run-2 fix — **PASSED**

User-verified in-game: seeded stashes open with host contents; world-object
props and a pushed barrel behave (guards changed nothing for existing cargo);
a seeded car in Darkscape was visible and interactable for the peer after a
group transition. Log evidence, all world builds:

- **Every burst delivered and applied.** Five sends (join retries, a
  Darkscape transition, a save-load rejoin), each `1136 entries / ~242 KB /
  268 chunks (1828 dyn-anomaly ids excluded)`, zero send failures on the seed
  path. Peer applies: fresh build `1136/1136 (taken=0 bad=0) in 15 ms` (twice
  — gate 6 numbers), live-world re-apply `0/1136 (present=1136) in 0 ms`
  (idempotence + third-seam path proven).
- **Gates 2, 3, 5 (transitions + cars), 6, and the §4.5 guards:**
  `WorldObjectAuth: local_released=0, identity_links=171, spawned=0,
  skipped_unsafe=0` — nothing released at reconcile and the auth walk's spawn
  arm fully idle, as §4.2 predicted. No `callback isolated` lines for `lc_*`;
  peer's `[475] New Stashes Created` matches the host on both builds. No
  adopt fallbacks, no WORLD-BUILD DIVERGENT.
- **Newly visible, benign:** `RELIABLE SEND FAILED ENT_RELEASE res=8` ×3 at
  connection boundaries — 5-byte entity releases sent to a dying/void
  connection during peer reconnect cycles. Pre-existing silent drops the new
  logging surfaces; the rejoin reconcile heals them. Monitor, don't chase.
- **Monitored nuance:** join-replay `STATIC_RELEASED: 0/17, 0/31 applied` —
  the §4.6 widening admits dyn-anomaly re-roll releases into the broadcast
  (the *predicate* doesn't carry the walk's dyn exclusion), so peers see
  releases for zones they never had. Fingerprinted no-ops; arguably fixes
  stale dyn zones. Revisit only if emission re-rolls make the volume matter.

Still open: radiation-zone parity (positions are random per save — not yet
located in-game), gate 4 (host-side debug release of a seeded fixture), gate
8 (solo regression run).

### Known risk, called out

`Spawn_Read` round-tripping cleanly into an **offline** peer entity is verified
for the save/load path (that is what `CALifeObjectRegistry` does) and for the
online clone path (`CALifeSimulatorBase::create`). It is *not* verified for every
class this filter admits. Gate 5 exists for exactly that, and the fallback is a
per-class exclusion list with a loud log line — never a silent drop.
