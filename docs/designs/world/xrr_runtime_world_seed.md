# Runtime world seed + `se_object` rider for world entities

Design doc. Investigation that produced it: `docs/gamma/mods/hideout_furniture.md`.
Status: **Steps 1–5 IMPLEMENTED 2026-08-08, `check-cpp` clean — NOT built, NOT in-game tested,
NOT committed.** Step 6 is verification only (Gate 7). Steps 3+4 were folded deliberately: step 3
alone still CTDs the peer, because the delta would deliver the lamp and its CSE state while
`hf_data` stayed nil and `bind_light_furniture:10` indexed it anyway.

Two defects the post-write self-review caught, both fixed before the check passed:
- **Delta during the join window.** `JOIN_WORLD_SEED` is on the menu-time `is_join_flow_msg`
  whitelist, and the host keeps playing while a peer joins — a delta could arrive with no world to
  apply into and be dropped. The delta branch now falls back to the stash.
- **Re-online chatter.** Routing on the *online* hook re-broadcast a full CSE packet every time the
  host's bubble reached any of the ~1139 join-seeded fixtures. Added the host-side `s_host_seeded`
  set (§4), with `xrr_world_seed_forget` on destroy so a recycled id can't inherit the suppression.

Canonical values read at source 2026-08-08: next free `XrrMsgType` slot **0xB2**
(`net/xrr_net_rpc.h`, last used `JOIN_WORLD_SEED = 0xB1`); `XRR_PROTOCOL_VERSION` **74**
(`net/xrr_net_handshake.cpp:14`). Re-read both before writing code — they move.

---

## 1. The finding

Two channels model the same engine concept — *"the host created a persistent, world-parented
entity"* — and they disagree about what that means:

| | **World seed** `JOIN_WORLD_SEED` 0xB1 | **World objects** `WORLD_OBJECT_SPAWN` 0x61 |
| --- | --- | --- |
| Reaches peer | join only | runtime + join |
| Admits | runtime-mint + `flCanSave` | `CSE_PHSkeleton` mixin |
| Carries | `Spawn_Write(TRUE)` + `UPDATE_Write` — **the whole CSE** | section, visual, pos, quat, lvid, gvid |
| Peer state | complete, correct id, savable | reconstructed from ltx, `flCanSave` cleared |

So the *same object* replicates completely or incompletely depending only on whether the peer
happened to be connected when it was created. Hideout Furniture makes this visible in three ways
(S1–S3 in the investigation doc), but nothing about it is furniture-specific: it is the general
shape of the split.

A third layer is missing from **both** channels — per-object Lua state in
`alife_storage_manager.get_state().se_object[id]`, written by `se_save_var`. A generic carrier for
exactly this exists ([`xrr_item_se_data.h`](../../../src/xrGame/xrRazom/sync/xrr_item_se_data.h),
"a GENERIC carrier … any current/future mod key rides along with no per-feature code") but is
wired only to items.

## 2. Target model

> **The world seed owns persistent world fixtures, at join *and* at runtime.
> The world-objects channel narrows to what it was actually built for: transient physics props.**

This is the align-with-vanilla move. The seed's apply path is already the vanilla clone-from-CSE
path (`F_entity_Create` → `Spawn_Read` → `UPDATE_Read` → `register_object`); it needs a runtime
voice, not a replacement. `WORLD_OBJECT_SPAWN` keeps debris, where its lossy-but-immediate,
physics-tracked shape (`mark_interesting`, `add_online`, transform fixup) is the right one.

Consequences:

- Crates need **no filter widening** — they are already seed-eligible. The `CSE_PHSkeleton`
  requirement in `xrr_is_world_object_se` stops being the thing that decides whether furniture
  replicates.
- Layer I2 (CSE state packet: lamp light data, `object_flags`) arrives for free — the seed already
  carries it.
- Layer I3 (`se_object`) is a separate, additive rider (§5).

## 3. Ownership rules

The join-time split **already exists** and is expressed as an explicit skip:
`reconcile_world_objects` Pass 1 does `if (xrr_is_static_world_seed_se(se)) continue;`
([`xrr_world_objects.cpp:610`](../../../src/xrGame/xrRazom/sync/xrr_world_objects.cpp:610)), and
`release_local_object` refuses to release seed-owned entities (`:209`). The work is to apply the
*same* rule at runtime.

**R1 — Seed-eligible ⇒ seed channel, at join and at runtime.**
`xrr_on_world_object_online` gains the mirror of the Pass-1 skip: if
`xrr_is_static_world_seed_se(se)`, emit a seed delta and return instead of
`broadcast_world_object_spawn`.

**R2 — Debris stays on the world-objects channel.**
Debris created by `CPHDestroyable::GenSpawnReplace` (`PHDestroyable.cpp:53`) sets
`l_tpPHSkeleton->source_id = ref_id`, while `CSE_PHSkeleton::source_id` defaults to `u16(-1)`
(`xrServer_Objects.cpp:225`; the field is commented `//for break only` at
`xrServer_Objects.h:204`). So:

```
debris  ⟺  smart_cast<CSE_PHSkeleton*>(se) && se_phs->source_id != u16(-1)
```

This is an engine-authored discriminator — no new flag, no change to vanilla persistence, no
reliance on `flCanSave`/`need_save` (which diverge for PHSkeleton classes; see the comment at
[`xrr_world_seed.cpp:28`](../../../src/xrGame/xrRazom/sync/xrr_world_seed.cpp:28)).

Add it as an exclusion in `xrr_is_static_world_seed_se`, in the same style as the existing
`xrr_is_sleep_deployable_section` exclusion. **This also fixes a latent bug**: debris is
`flCanSave`-true today, so the *join* seed already ships it, and the objects-auth silently defers
to the seed for it. R2 makes debris unambiguously world-objects-owned on both paths.

**R3 — Removal keeps its existing voice.** `STATIC_RELEASED` (0xA2) was already widened to cover
the seed set (`sync/xrr_alife_send.cpp:11`). Verify it fires for runtime-created seed entities
(furniture pickup → `alife_release`), don't add a second destroy message.

**R4 — Containers unchanged.** `xrr_container_sync` owns inventory-box *contents*; the seed owns
the *box entity*. Crates need both and the layers don't overlap. Do not route `S_INVBOX` through
the container channel for identity.

## 4. Gap A — runtime seed voice

### Wire

**Reuse `JOIN_WORLD_SEED` (0xB1); do not mint 0xB2.** The wire shape is byte-identical and the
logical domain is the same, which is exactly the documented reuse criterion in CLAUDE.md
(*Message protocol → Reuse before minting a slot*). The file already establishes the sentinel
pattern in the count field:

```cpp
static constexpr u16 XRR_SEED_BEGIN = 0xFFFF;   // existing: burst reset
static constexpr u16 XRR_SEED_DELTA = 0xFFFE;   // new: entries that follow apply IMMEDIATELY
```

`peer_stash_chunk` branches on the marker: `XRR_SEED_BEGIN` resets the stash (unchanged),
`XRR_SEED_DELTA` runs the existing per-entry apply loop directly instead of stashing.

Refactor `peer_apply_stashed_seed`'s `while` body into a shared
`apply_seed_entries(XrrReader&, const char* cause)` used by both paths — one apply implementation,
no duplicated `F_entity_Create`/`Spawn_Read`/`UPDATE_Read`/`PerformIDgen` logic.

### Host side

In `xrr_on_world_object_online` ([`xrr_world_objects.cpp:284`](../../../src/xrGame/xrRazom/sync/xrr_world_objects.cpp:284)),
before the existing `xrr_is_world_object_se` test:

```cpp
if (xrr_is_static_world_seed_se(se)) { xrr_send_world_seed_delta(se); return; }
```

The existing hook site is the right one. Ordering is safe: `create_object` runs
`alife_create` → `set_data` → `type_functor` (`modify_light_data` → `set_lamp_data`) →
`set_physic_data` **synchronously on the offline CSE**, and the a-life switch onlines the object on
a later tick. So by `net_Spawn` the CSE state and the `se_object` blob are both complete. → **Gate 3.**

### Peer side — the one behavioural difference

The join path deliberately registers **offline** and lets the peer's own a-life online by proximity
("a load-time spawn never renders", `xrr_world_seed.cpp:170-173`). At runtime the peer may be
standing next to the placement, so it must come online promptly.

Recommendation: in the delta path only, follow `register_object` with `alife->add_online(dyn, true)`
when the entity is within the peer's bubble, mirroring `spawn_world_object`
(`xrr_world_objects.cpp:253-258`). The load-time-render hazard does not apply mid-session. → **Gate 4.**

`srv->PerformIDgen(id)` at runtime: the existing safety argument ("probed free above, same tick,
nothing allocates between") holds identically mid-session. → **Gate 5** covers it empirically.

## 5. Gap B — `se_object` rider for world entities

Additive, self-delimiting field appended to each seed entry:

```
u16 id, u16 spawn_len + blob, u16 update_len + blob, <se_blob field>
```

using the existing `xrr_write_se_blob_field` / `xrr_read_se_blob_field`
(`u8 has [u16 len bytes]?`) and `xrr_capture_item_se_blob(id)` / `xrr_read_item_se_data(rd, id)`.
Despite the `_item_` naming these are id-keyed and class-agnostic — they read and write
`se_object[id]` and nothing else. **Do not fork them**; if the naming grates, rename in a separate
cosmetic commit.

**Apply ordering:** `xrr_read_item_se_data` needs `alife_object(id)` to resolve, so it must run
*after* `alife->register_object(dyn, true)` — which is where the entry loop already ends.

**Lua-readiness — the real risk.** `se_save_var` needs the Lua VM *and* an initialized
`alife_storage_manager`. The join seed applies at `net_start2` / `set_game_loaded` /
detached-rejoin seams, where that is not guaranteed; `xrr_capture_item_se_blob`'s own header notes
`count=0 when the game/Lua isn't up`. A blob silently dropped at join is exactly the S1 crash
again, one layer down.

Therefore: **stash blobs by id and flush them from a post-load seam**, not inline in the join apply
loop. The runtime delta path can apply inline (Lua is up). → **Gate 6** is the discriminating test.

`WORLD_OBJECT_SPAWN` does **not** need the rider — after R2 it carries only debris, which has no
Lua mdata. Leave it alone; adding the field there is speculative.

## 6. Protocol version

Bump `XRR_PROTOCOL_VERSION` 74 → **75**. A stale peer would mis-parse the extended seed entry
(the appended blob field shifts every subsequent entry in the chunk), so it must be rejected at
handshake rather than left to corrupt a world build.

## 7. Implementation order

Each step is independently testable; do not batch them into one commit.

1. **R2 debris exclusion** in `xrr_is_static_world_seed_se` (+ the `source_id` helper).
   Standalone, fixes the latent join-seed/objects-auth overlap. → Gate 1, 2.
2. **Refactor** `peer_apply_stashed_seed` → shared `apply_seed_entries`. No behaviour change.
3. **Gap A**: `XRR_SEED_DELTA` marker, `xrr_send_world_seed_delta`, R1 routing in
   `xrr_on_world_object_online`, peer-side `add_online`. → Gate 3, 4, 5.
4. **Gap B**: blob field on the seed entry + deferred join-side flush. → Gate 6.
5. **Proto bump** to 75, in whichever of 3/4 lands first.
6. Re-check R3 (`STATIC_RELEASED` on furniture pickup). → Gate 7.

Run `.\check-cpp.ps1` after every C++ edit. Do not build or deploy unprompted.

## 8. Test gates

Two GAMMA machines (host `D:\Anomaly`, peer `D:\Games\Anomaly GAMMA Peer`).

> ⚠ **Archive logs to a path outside `appdata\`.** The engine truncates `xray_riabk.log` on launch,
> *and* `build_gamma.ps1:394-403` robocopies host `appdata\` → peer `appdata\` with `/E` on every
> flatten. An archive left inside either `appdata\logs\` is destroyed by the next flatten — that is
> how the CTD run's peer log was lost on 2026-08-08.

| # | Gate | Pass condition |
| --- | --- | --- |
| 0 | **Peer is not running the host's save** | Required before any *peer-side* gate (3, 4, 6b, 7, 8): confirm `D:\Games\Anomaly GAMMA Peer\appdata\savedgames\` differs from the host's, or move it aside so the peer joins clean. A flatten leaves them byte-identical, so the peer would load the host's furniture from disk and those gates would false-pass. **Gate 1 is exempt** — it reads the host's own census and only needs a peer to connect at all |
| 1 | Seed manifest shows furniture | ✅ **PASSED 2026-08-08 23:19** (host log `:7464`, cap raised 48→256, full 54-section census, no truncation line): `1 x placeable_countertop` (prop), `1 x placeable_storage01` + `1 x placeable_prop_med_case_1` (**both `placeable_type = stash`, i.e. `S_INVBOX`/`CSE_ALifeInventoryBox`**). The exact class excluded from the world-object channel is carried by the seed — design premise confirmed empirically |
| 2 | Debris off the seed | after R2, destroy a barrel with the peer connected: debris arrives via `WORLD_OBJECT_SPAWN`, appears in **no** seed census, physics still tracks |
| 3 | Runtime lamp, complete | host places psy-lamp with peer connected → peer shows it lit, correct colour/range, **no CTD**; peer log shows a seed-delta apply, not `WORLD_OBJECT_SPAWN` |
| 4 | Prompt online | same, peer standing adjacent: lamp renders within ~1s, not on the next a-life switch |
| 5 | No id theft | peer log `taken=0 bad=0` on the delta; no `adopt` warnings; host/peer ids match |
| 6 | `hf_data` survives both paths | (a) runtime: place lamp, peer toggles nothing → `is_on` matches host; (b) join: place lamp, peer rejoins → `is_on`/`condition` still match. **(b) is the Lua-readiness test** |
| 7 | Removal | host picks furniture up → disappears on peer; peer log shows `STATIC_RELEASED`, no orphan |
| 8 | Crate end-to-end | host places crate with peer connected → appears immediately (this is the S3 regression) |
| 9 | Solo unchanged | single-player run: no seed/world-object traffic, furniture behaves vanilla |

## 8a. Run 1 results — 2026-08-09 00:57–01:00

Host `D:\Anomaly`, peer `D:\Games\Anomaly GAMMA Peer`, both on the 00:52 build.

| Gate | Result | Evidence |
| --- | --- | --- |
| 3 lamp, no CTD at placement | ✅ | host `delta -> peers: id=3225 sec=placeable_light_altar (310 bytes)`; peer `delta applied: 1 (present=0 taken=0 bad=0)`. `bind_light_furniture:10` did **not** fire — the creation blob landed |
| 4 prompt online | ✅ | lamp visible immediately, no a-life-switch wait |
| 5 no id theft | ✅ | `taken=0 bad=0` on both the delta and the 1139-entry join seed |
| 6a join-side deferred blob | ✅ | peer `seed applied: 1139/1139 … blobs=0 deferred=3` then `deferred blobs flushed: 3 stored, 0 orphaned`. The Lua-readiness deferral works — this was the least certain piece of the design |
| 8 crate immediate | ✅ | host `delta -> peers: id=3051 sec=placeable_storage01`; user-confirmed in-game, place **and** pickup |
| 7 removal | ❌ **peer CTD** | see D1 |
| 2 debris | not run | |
| 6b rejoin | not run | |

### D1 — peer CTD on furniture pickup (blocking)

`bind_light_furniture:102` (`local is_on = hf_obj_manager.get_data(id).is_on`) indexes nil, 9 ms
after `[idspace] STATIC_RELEASED: 1/1 applied`.

Mechanism: vanilla `alife_storage_manager.server_entity_on_unregister` nils
`m_data.se_object[id]` the moment the SE unregisters. `xrr_release_entity` routes an online release
through `GE_DESTROY`, which — as its own comment at `xrr_entity_release.cpp:73-76` states — "frees
the id server-side now but destroys the CObject a frame later". The binder gets at least one
`update` in that window, against mdata that is already gone.

**The host does not hit it** (no `bind_light_furniture` error in the host log) even though it uses
the same `GE_DESTROY` path: the host's release originates in the Lua/UI phase, after that frame's
binder update, while the peer's originates in `XrrNetManager::update`'s dispatch, before it. So
this is ours — our dispatch placement is what makes the window reliably lethal.

Not mod-specific: **any** binder reading id-keyed mdata dies in this window.

**FIXED (uncommitted, untested).** `xrr_release_in_flight` added to `xrr_engine_bridge.h` and
joined to the existing mirror/dummy cut in `CGameObject::shedule_Update` (`GameObject.cpp:1110`) —
the same guard shape, one more predicate. `CScriptBinder::UpdateCL` has no call site in
`GameObject.cpp`, so `shedule_Update` is the whole binder-tick surface; no speculative second cut.
Inert in solo: the predicate only ever answers true for ids xrRazom itself released.

### D2 — delta broadcast during host world load (noise, not incorrect)

22 deltas total, **20 of them before the join seed was sent** (00:57:27 vs 00:57:41): the host had
an active session while its own world was still onlining seeded fixtures, so `s_host_seeded` was
still empty. Harmless — those went to no connected peer and the seed covered them — but it is
wasted `Spawn_Write` + blob capture per fixture, and log noise.

**FIXED (uncommitted, untested).** `xrr_send_world_seed_delta` now returns early on
`!mgr->has_active_peers()`. The early return precedes the `s_host_seeded` insert deliberately — a
skipped fixture must stay unrecorded so the join walk still sends *and* records it when a peer
arrives.

### D3 — lamp on/off not propagated (expected; new gap)

Confirmed expected. `is_on` lives in `se_object`, and this design ships the blob **at creation
only**. Toggling calls `hf_obj_manager.update_data(id, {is_on=…})` on the host, and nothing carries
that mutation. Closing it needs a *runtime se_object mutation* voice — a different feature from
this plan (creation), and the natural generalisation of the same blob carrier. Scope separately.

## 8b. Run 2 results — 2026-08-09 01:24–01:27

| Gate | Result | Evidence |
| --- | --- | --- |
| 7 removal | ✅ | lamp place + pickup, no peer error. D1 cut works |
| 2 debris | ✅ | several world boxes destroyed, debris behaved normally — the `source_id` exclusion keeps debris on the world-object channel |
| D2 delta gate | ✅ | **1** delta this run (`id=6124 placeable_light_altar`) vs 22 last run, 20 of them world-load noise |
| 6b rejoin | ❌ | both fixtures missing after rejoin — see D4 |

### D4 — seed loses fixtures to ids the ghost sweep has not freed yet (blocking)

Rejoin seed carried them (host: 1140 entries, census has `1 x placeable_light_altar` +
`1 x placeable_storage01`). The peer refused both:

```
! id=3051 wears ammo_12x70_buck locally (wire placeable_storage01) — skipped
! id=6124 wears bandage locally (wire placeable_light_altar) — skipped
  seed applied: 1138/1140 (present=0 taken=2 bad=0)
```

Mechanism: the host runs an **aged** save where all.spawn ids 3051/6124 were long since looted and
freed, then recycled by the runtime pool for placed furniture. The peer builds a **fresh** world
where those ids still hold their original all.spawn content. Probe-first/skip-on-taken then
correctly refuses to overwrite — and drops the fixture.

The peer already has the machinery to resolve this: the ghost sweep releases exactly the entities
the host no longer has. **It just runs too late.**

```
01:24:20.861  worldseed  id=3051 wears ammo_12x70_buck — skipped     <-- seed applies
01:24:28.716  idspace    swept child: id=3051 ammo_12x70_buck parent=3049   <-- 8 s later
```

Not a regression from this batch — the *first* join in run 1 already logged `taken=1`. What this
batch changed is exposure: host-placed furniture is now common, and every piece of it is a runtime
id, so the collision is hit every rejoin instead of occasionally.

**FIXED (uncommitted, untested): retry, don't reorder.** The seed must keep applying before world
scripts run (treasure caches), so moving it behind the sweep trades one failure for another.
Instead `apply_seed_entries` copies the raw bytes of every `taken` entry into `s_pending_retries`,
and `xrr::worldseed::tick()` re-probes each one; when the id frees, the entry is re-applied through
the same loop. Deadline `XRR_SEED_RETRY_FRAMES = 3000` (~50 s at 60 fps against an observed ~8 s
sweep lag), then a loud give-up.

Details that matter:
- The drain **probes** the id rather than re-running the apply, or a still-held id would log its
  "wears X locally" line every tick.
- Retries run with `allow_retry = false`, so an entry can never re-queue itself; a successful apply
  simply drops out of the queue.
- Entry bytes are copied at queue time — `entry_begin`/`entry_end` point into the RPC buffer on the
  delta path, which does not outlive dispatch.
- `bring_online` is carried per entry so a retried delta still onlines and a retried join-seed entry
  still defers to the peer's own a-life.
- Queue construction is field-by-field: `xr_vector`'s braced forms bind to the explicit count ctor
  (the documented trap), which `cl /Zs` caught here.

### D5 — peer CTD using a placed workbench — FIXED (uncommitted); gate 1 PASS 2026-08-09 04:24

Gate 1 (peer first-use, full async path) user-verified + log-confirmed: workbench 6124 placed
04:24:48 (post-flatten mint — no copied-save confound), peer clicked before the stash existed,
host `GetStash` ran off the typea=3 request ~04:24:53.6, bridge-key mutation flushed 04:24:53.8,
`workshop_stash` 6260 delta'd + spawned online on peer 04:24:54.2, peer poll resolved and
solicited contents ~80 ms later (0 items, flags=0x03). Peer also round-tripped a ppsh41 into and
out of the stash via item-intent (`parent 6260 → 30735`); repeated AccessStash opens clean. No
FATAL, no workshop-path create-gate hits. Still unexercised: gate 2 (host-first + join-time blob
rider), the 12 s timeout give-up, solo pass-through.

Peer `.bkp`, 01:22:27: `ui_furniture_workshop.script:27: attempt to index local 'se_inv_box'
(a nil value)` in `GetStash`. The workshop fixture replicates, but the companion inventory box it
looks up does not exist on the peer — a fixture whose identity spans **two** linked entities.
Distinct from D4 (that one loses the fixture itself).

**Mechanism.** A workbench (`placeable_workshop`, O_PHYSIC) lazily creates a hidden
`workshop_stash` (`hidden_box` → S_INVBOX) 50 m under itself on first use, and records the
workbench→stash link in the mod's private `m_data.workshop_stashes` table — NOT in
`se_object[id]`. The stash *entity* is fully covered by this batch (seed-eligible: runtime mint,
parentless, flCanSave, not an item — the runtime voice broadcasts it at first online, the join
walk at rejoin). The *link* is invisible to every channel, and the peer's `GetStash` fallback is
`alife_create` — blocked by the client-create gate → nil → `se_inv_box:clsid()` CTD. Winning
script copy is `Serious Workshop optimization` (modlist 212), functionally identical to the core
mod's for this flow.

**Classification.** Mod patch on existing general rails — no new wire slot, no proto bump. The
general carrier for per-entity mod state is `se_object[id]` (mutation voice + seed blob rider);
a mod keeping such state in its own private mdata table gets a thin per-mod bridge, not a new
channel.

**Fix** — `xrr_patch_hideout_furniture.script` (+ typea=3 routing in `OnPlayerInteracted`,
registration in `xrr_callbacks`). *Superseded:* the `xrr_ws_stash_id` bridge below is gone —
`workshop_stashes` is a `WORLD_MDATA` manifest key now, pushed by `xrr_world_mdata_touch`
(`docs/designs/peer-authority/xrr_peer_nearby_stash_reads.md` §8). The classification it argues for still holds
for links no manifest key carries; the stove and harvester still ride it.

- **Host:** `GetStash` wrap bridges the resolved stash id into
  `se_save_var(workbench_id, nil, "xrr_ws_stash_id", …)` when hosted — the se_store wrap then
  broadcasts it; the seed blob rider carries it at join. Solo path byte-identical (no write).
- **Peer:** `GetStash` becomes a read-only resolver (link from `se_load_var` + IsInvbox/alife
  validation, mirrored into the mod's own table so fetch counters etc. agree); it never creates.
  `UseWorkshop` / `AccessStash` overrides resolve-or-request: unresolved → `INTERACT` typea=3
  (sub-action reuse; wire shape unchanged, `send_up_or_fanout` routes peer→host) → host runs the
  wrapped `GetStash` on the workbench → link rides the ≤0.5 s mutation flush, entity rides the
  online→seed-delta hop → peer polls (12 s deadline, loud give-up) then continues the vanilla
  flow. `UseWorkshop` additionally solicits `RequestContainerContents` since the craft UI reads
  the box without passing the container-open seam.

**Out of scope, noted:** peer Pickup of furniture (S4 placement/pickup intent, pre-existing);
stash *contents* fidelity inside the craft UI beyond the best-effort solicit; the Expansion
stove's `stove_stashes` twin (nil-tolerant — degraded, not a CTD).

## 8c. Run 3 results — 2026-08-09 01:43–01:46 — D4 VERIFIED

Four joins/rejoins, user-confirmed in-game: **no missing fixtures**. The retry fired on every one
and never gave up (`grep -c "retry gave up"` → 0):

```
01:43:54  id=3051 wears ammo_12x70_buck  — queued for retry     seed applied 1138/1139 taken=1
01:44:04  retry applied: id=3051 (applied=1 taken=0 bad=0 blobs=1)          <-- ~10 s
01:44:46  3 fixtures queued                                     seed applied 1138/1141 taken=3
01:44:53  retry applied: 3051, 6124, 6260 — each applied=1 blobs=1          <-- ~7 s
01:45:15  … same three, retried 01:45:23
01:45:53  … same three, retried 01:46:00
```

`blobs=1` on each retry confirms the `se_object` rider survives the retry path, so a retried fixture
arrives with its Lua state, not just its CSE.

Also holding: **2** deltas host-side (genuine runtime placements only — D2 gate still correct across
four joins), and no post-load `FATAL ERROR` on the peer. The peer's remaining `SCRIPT ERROR` lines
(`better_stats_bars_mcm`, `mspizza_godis_*` syntax errors, `faction_prices`, `mags_patches`) are
GAMMA load-time noise present on every launch, unrelated to this work.

### Batch status

| | |
| --- | --- |
| Gates 2,3,4,5,6a,6b,7,8 | ✅ verified in-game |
| Gate 9 (solo unchanged) | ⚠️ **not run** — matters most for the `CGameObject::shedule_Update` edit, which is on every object's tick |
| D5 workbench | fixed (uncommitted), in-game gates pending — §D5 |
| D3 lamp toggle | open, separate branch |

## 8d. Pre-commit review findings — all three fixed (uncommitted, untested)

### R1 (major) — fixture created inside a peer's join window was lost for the session

`send_rpc_all` filters on `is_ready`, which a peer reaches only at CLIENT_READY, after its 15–60 s
world build. `has_active_peers()` counts a mid-join peer, so the delta path was taken: the id went
into `s_host_seeded`, the send dropped it for the only peer that mattered, and every later re-online
was suppressed by the set. Missing for the whole session, healing only on a full rejoin.

Worse than first stated: since `is_ready` implies the world exists, the peer-side no-world stash
fallback in `peer_stash_chunk` was **unreachable** — dead code guarding a case the host could never
produce.

Fixed with `XrrNetManager::send_rpc_all_incl_joining` (no `is_ready` filter), used only by the seed
delta. All three sub-cases now close: a delta before the seed walk is wiped by the `0xFFFF` BEGIN
marker and re-sent by the walk itself; one after the walk appends to the stash and applies at
world-create; one after world-create applies inline.

### R2 (minor) — stale `JOIN_WORLD_SEED` enum comment

Documented the pre-change wire format. Updated to cover the `0xFFFE` delta sentinel, the trailing
`se_object` blob field, and the joining-peer send. Per the four-point convention the enum comment
*is* part of the wire change.

### R3 (major, low likelihood) — retry could resurrect a released fixture

`s_pending_retries` was never purged on `STATIC_RELEASED`. If the host picked furniture up inside
the ≤50 s retry window, the handler's `if (!se) continue` skipped it (the peer had no local entity —
that is *why* it was queued), the ghost sweep then freed the id, and the drain applied the deleted
fixture, blob and all. Exactly the recycled-id hazard `engine_deferred_id_keyed_queues` codifies,
and run 1's D1 showed pickup-during-a-window is not hypothetical.

Fixed: `xrr::worldseed::forget_pending_retry(id)`, called for **every** id `STATIC_RELEASED` carries
and deliberately *before* the presence test.

Symmetry checks that passed unchanged: field order, types, sentinel non-collision, stash-byte format
across all three producers, dispatch branch, `is_join_flow_msg` whitelist, u64 rule (only u16 ids
reach Lua), proto version.

**Re-test needed** — both R1 and R3 are timing-gated and neither was exercised by runs 1–3:
- R1: place furniture *while the peer is still loading*, then check it exists once the peer is in.
- R3: rejoin, then pick the furniture up within ~50 s, while `queued for retry` is pending. Expect
  `retry dropped: id=… released by host before it landed` and no phantom fixture.

## 9. Open decisions

0. **Gate 0 gates everything.** `build_gamma.ps1` copies host `appdata\` (saves included) onto the
   peer on every flatten, so a freshly flattened peer starts from the host's world. Until that is
   controlled for, no gate that asks "did X reach the peer?" means anything. Deciding whether
   `build_gamma.ps1` should `/XD` `savedgames` + `logs` is a separate call for the user — the
   current behaviour is deliberate ("the peer writes there") but was clearly written for *first*
   materialization, not for re-flattening a live test pair.
1. ~~**Gate 1 must run before step 3.**~~ **RESOLVED 2026-08-08** — passed, see gate table. Furniture
   (props *and* `S_INVBOX` stashes) is empirically seed-carried. Implementation may proceed.
   The census cap raise (`xrr_world_seed.cpp:114`, 48→256) is uncommitted; keep it or revert, but
   note that at 48 the manifest silently hid exactly the sections this gate needed —
   `xr_map<shared_str,…>` orders by interned pointer, so the truncation is arbitrary, not alphabetical.
2. **Debris `flCanSave`** — asserted `true` from reading `GenSpawnReplace` (never cleared), not
   measured. R2 makes the answer irrelevant to correctness, but it decides whether step 1 is a
   *fix* or a *no-op*. Cheap to log.
3. **Runtime `add_online` proximity test** — reuse whatever `spawn_world_object` effectively relies
   on, or gate on the peer's own bubble? Decide while writing step 3; do not invent a new distance
   heuristic.
4. **Peer→host placement intent** (S4) is deliberately out of scope. `hf_on_furniture_place` /
   `func_place_item` is the hook surface when it comes up; it should not be designed until
   host→peer is verified correct.

## 10. Rejected

- **Nil-guarding `bind_light_furniture`** as a CTD band-aid. User decision 2026-08-08: fix the
  gaps. It hides S1, leaves S2/S3, and leaves the next mod in the class to rediscover it.
- **Widening `xrr_is_world_object_se` to admit `CSE_ALifeInventoryBox`.** Would make crates
  replicate as identity-less, state-less, `flCanSave`-false mirrors — the incomplete half of the
  split, and a second owner for an entity the seed already handles correctly.
- **Minting `WORLD_SEED_DELTA` = 0xB2.** Identical wire shape and domain to `JOIN_WORLD_SEED`;
  the sentinel-marker pattern is already established in that file.
- **A per-mod `xrr_patch_hideout_furniture.script`.** Nothing in S1–S3 is furniture-specific.
- **Teaching `WORLD_OBJECT_SPAWN` to carry CSE state.** That is rebuilding the seed's payload on a
  second channel — the two-sources-of-truth smell, restated.
