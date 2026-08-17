# 80 — Steady-state host frame cost with one peer (GAMMA capture, 2026-08-17)

Investigation report — **no code changes**. Successor to Plan 7: first real use of
the `xrr_perf_probe` + `xrr_rpc_stats` instrumentation on a GAMMA host.

Evidence: `D:\Anomaly\appdata\logs\xray_riabkov.log`, archived copy at the
session scratchpad as `xray_riabkov_2026-08-17_perf-investigation_GAMMA-HOST.log`.
Machine: i5-12600KF, GAMMA host (`cwd="D:\Anomaly\bin"`), single-threaded engine,
DX11-AVX. One peer (`nick=Peer`), both players standing together on **Cordon**.

---

## 1. Headline

With one peer connected and both players co-located, the host frame time rose
from **8.8 ms to 14.1 ms (+5.3 ms/frame, ~113 → ~71 fps)**. On a machine running
at 60 fps that same +5.3 ms is the reported "10–20 FPS" loss.

Where the 5.3 ms went:

| Bucket | Measured delta | Attribution confidence |
|---|---|---|
| xrRazom's own `update()` zones (all six) | **+0.16 ms (~3 %)** | exact (QPC zones) |
| Engine update: `updateCL` | +1.8 ms | high (rs_stats, both regimes) |
| Engine update: `sheduler` (incl. `aiThink` +0.4) | +1.4 ms | high |
| Render | **+3–6 ms** | low — confounded, see §5 |
| Stutter rate (frames >2.5× median) | 0–2/10 s → **~7/10 s**, render-spike driven | high |

**xrRazom's own per-tick loop is exonerated** — dispatch, drains, polls, crow
rebuild, broadcast and player-sync together cost 0.16 ms/frame. The FPS drop is
almost entirely *session-induced* work the engine and mods do because the peer
exists: a second full `CActor` with its whole inventory materialized as live
objects, an enlarged crow set, per-NPC Lua wrapper overhead, and a large render
increase that this capture cannot fully attribute.

Two discrete defects were found on the way, one of them wire-visible:

1. **`XrrNetManager::update()` runs twice per frame on the host** (§4.1) —
   verified in code *and* in the log's wire rates. Fix is a one-line frame guard.
2. **The AI broadcast's idle-NPC eligibility never goes quiet** (§4.2) — the
   distance/cone LOD throttles bytes but not CPU; the encoder does 20 full NPC
   state extractions per tick forever.

---

## 2. The capture

Timeline (log line numbers from the archived copy):

| Time | Lines | What |
|---|---|---|
| 20:17:32–20:21:52 | 3001–3046 | Earlier session on another level, 60 fps-capped, `rs_stats` off. **Excluded** — not comparable. |
| 20:22–20:23:26 | ~4497–8295 | Level load onto Cordon (50 s stall). |
| 20:26:50–20:27:50 | 8318–8353 | **Solo baseline** (rs_stats on). |
| 20:27:41 | 8348 | `MARK_PEER_JOINING` typed. |
| 20:27:52–20:28:45 | 8358–8624 | HELLO, join phase A/B, avatar `id=32727` spawned 20:28:20. **Excluded** (join transition). |
| 20:28:50–20:29:58 | 8631–8792 | **Steady state with peer** (~70 s, 8 windows). |
| 20:29:45 | 8754 | `PEER_QSAVE` → synchronous host quicksave → one 497 ms frame (§6.1). Excluded from steady-state stats. |
| 20:29:58 | 8792 | Peer leaves, avatar released. |

### Baseline vs steady state (per-window `[xrr-frame]` data)

Baseline = 4 clean windows 20:27:10–20:27:50; peer = 8 windows 20:28:50–20:30:00.
Engine timers are the min ("typical") of the smoothed `CStatTimer` envelope; treat
sums as indicative, not additive.

| Metric | Solo baseline | With peer | Delta |
|---|---|---|---|
| dt mean | 8.8 ms | 14.1 ms | **+5.3 ms** |
| dt median | 8–9 ms | 12–15 ms | +4–6 ms |
| dt p99 | 15–16 ms | 21–41 ms | +6–25 ms |
| 1 %-low | 62–67 fps | 24–48 fps | ≈ halved |
| stutters / 10 s | 0–2 | 0–19 (mean ~7) | render-spike clusters |
| `engineTOTAL` typ | 5.7–6.5 | 7.1–8.9 | +~2.1 |
| `updateCL` typ | 1.1–1.3 | 2.3–3.3 | +~1.8 |
| `sheduler` typ | 4.3–4.9 | 4.9–6.5 | +~1.4 |
| `aiThink` mean (count) | 0.8 ms (n~2) | 1.1–1.4 ms (n~3) | +0.4 ms, one more NPC thinking |
| `render` typ | 2.0–4.3 | 5.6–13.2 | **+3–6 (noisy)** |
| xrRazom zones Σ | ~0.01 | **0.16** (bcast 0.12, disp 0.02, crow 0.015, poll 0.01) | +0.16 |

### Wire volume at steady state (per 5 s windows)

Outbound: `AI_STATE_B` ~450–626 msgs (~35–72 KB), `PLAYER_ST` 20–21 idle /
150–167 moving, `ART_POS` exactly 50, `AI_ANIM` ~16, `ZONE_STATE` 3–4.
Total ≈ **10–15 KB/s** to one peer. Inbound: `PLAYER_ST` ~120–167 (~2.3 KB/s),
`ACTOR_SHOTS` bursts. Zero deferrals after the join. **Bandwidth and dispatch
are not the problem.**

Of the ~80 stutter log lines with a peer, all but three carried `rpc-in=0` —
the stutters are **not** correlated with inbound RPC. They carry
`render=19–49 ms` — they are render spikes.

---

## 3. Where the frame time actually goes (attribution)

### (a) xrRazom zone cost — 0.16 ms/frame, ~3 % of the drop

Exact, QPC-measured, and it **already includes the double-tick defect** (§4.1;
the probe folds both passes into one frame bucket). Nothing here is worth
optimizing for FPS before the structural items below.

### (b) Session-induced engine cost — ~+2 ms, mechanisms verified in code

The peer avatar is **`CXrrPeerAvatar : CActorMP : CActor`** — a second full
player actor, permanently online and permanently in the crow set
(`xrr_peer_proxy.cpp:593-615`, `xrr_mirror_registry.cpp:695-698`). The old
`CProxyStalker` is retired; there is no stalker brain on the avatar. Its cost:

- **`CActor::UpdateCL` every frame** — inventory `UpdateDropTasks()` iterates
  the avatar's *entire* ruck/belt/slots per frame (`Inventory.cpp:891-921`),
  character physics, camera-effector chain, plus xrRazom's interpolation
  anchor (`xrr_peer_avatar.cpp:289-357`).
- **The peer's whole inventory is materialized** as real server entities +
  online `CObject`s parented to the avatar (`xrr_possession.cpp:1133`). A GAMMA
  player carries 80–200 items → that many extra registry entries and scheduler
  slots. This is a constant tax, independent of where the peer stands, and the
  most plausible driver of the `sheduler` delta in a co-located capture.
- **`CActor::shedule_Update`** at scheduler cadence — full `CActorCondition`
  (bleeding/radiation/satiety/psy/artefacts), `UpdateArtefactsOnBeltAndOutfit`,
  the "what am I looking at" ray block (`Actor.cpp:1911-1929`, `2026-2111`).
- **Crow-set superset even when co-located** (`xrr_mirror_registry.cpp:587-641`):
  the peer wedge is 100 m, ~140°, occlusion-blind; vanilla crows only what is
  rendered (HOM-culled) within 60 m or within 30 m of the camera
  (`xr_object.cpp:374-385`). Two players shoulder-to-shoulder still force-crow
  a strictly larger NPC population than solo → extra per-frame `UpdateCL` +
  animation advance for NPCs behind the host and through walls. This lands in
  the `updateCL` delta.
- **Every NPC's vision tracks one more `CEntityAlive`** — an extra visibility
  raycast + visual-memory track per vision tick per NPC that can see the avatar
  (`ai_stalker_feel.cpp:24-32`, `Feel_Vision.cpp:242-244`), plus enemy-manager
  and relation evaluations with `xrr_is_player_dummy` hash lookups on hot loops
  (`enemy_manager.cpp:79,128,305`).
- `aiThink` n~2→3: one more real NPC thinking per frame. The avatar itself is
  *not* in `aiThink` (only stalker/monster think is bracketed —
  `ai_stalker.cpp:1424`, `CustomMonster.cpp:400`).

Not present in this co-located capture but expected dominant when players
split up (mechanisms verified, magnitude unmeasured here):

- **`shedule_Scale` peer bubble** (`CustomMonster.cpp:337-355`): NPC think
  interval keyed to nearest-of-{host camera, peers}. An NPC 200 m from the host
  but 10 m from the peer thinks at ~33 Hz instead of ~2 Hz — up to ~16× more
  `shedule_Update`s, each paying the full perception/planner/Lua tick.
- **A-life online set keyed to nearest player**
  (`alife_dynamic_object.cpp:176-204`): split-up peers roughly double the
  online population, multiplying everything above.

Both collapse to zero when co-located — which is exactly why this capture's
+5.3 ms is the *floor*, not the typical in-game cost. Prior work
(`legacy/20_bubble_control.md`) measured think cost as the dominant slice under load.

### (c) Lua / mod interaction — real, partially quantified

- `xr_meet` peer overlay (`xrr_patch_meet.script:110-198`): per online NPC with
  a meet scheme, per 500 ms, an extra `npc:see(peer)` vision query + 4 condlist
  evaluations, and `alive_proxies()` rebuilds its table on every invocation.
- `evaluator_danger:evaluate` wrapper (`xrr_patch_common.script:262-273`) wraps
  **every** danger evaluation in `call_with_proxy_isstalker` — two global-table
  writes + a `pcall` per call, *not* gated on the avatar being involved
  (this one taxes solo too).
- `is_enemy` / `ignore_enemy_by_overrides` wrappers: a luabind→C++
  `IsPlayerDummy` crossing per (NPC, candidate) per think.
- `db.storage` / `db.add_enemy` pollution: the avatar entry (with only
  `.object`) makes every mod loop over `db.storage` visit one more, oddly
  shaped, entry (`xrr_callbacks.script:123-147`).
- 133 monkeypatched functions total across `xrr_patch_*.script`; the rest are
  event-path or self-throttled.

#### C++→Lua crossings on the host (dedicated sweep)

Good news first, verified: **xrRazom's per-frame pump makes no unconditional
Lua call.** Every `xrr_lua_call_safe` inside `update()` sits behind a one-shot
latch or a non-empty queue; the broadcast/phys/corpse/artifact/heli/crow/
player-sync ticks are Lua-free; there is **no Lua hop per `PLAYER_ST`** (pure
C++ → `apply_player_state`, and dispatch coalesces to last-per-sender per
frame); the avatar's `script_binding` is blanked so it has **no Lua binder at
all** (`xrr_peer_avatar.h:21-23`, `script_binder.cpp:89`). The nameplate/health
render path is deliberately Lua-free (`xrr_nameplates.cpp:35-43`).

The heavy C→Lua traffic is the **modded-exes callback layer** — engine-wide,
present in solo, but *amplified* by the session:

| Site | Lua target | Est. calls/s (1 peer) | Session amplifier |
|---|---|---|---|
| `Level_Bullet_Manager.cpp:954` | `CBulletOnUpdate` | 600–1500 during fire | peer `ACTOR_SHOTS` replays **real shells** on the host (`xrr_rpc_player_sync.cpp:1294`) → +8–15 live bullets, each paying a fresh 12-field luabind table per trajectory subdivision per frame |
| `GameObject.cpp:1121` | GAMMA script binder `update()` per NPC think | several hundred extra when split up | the `shedule_Scale` peer bubble raises think rates — the largest session-caused Lua delta, and not an xrRazom call site at all |
| `ai_stalker.cpp:1364` | `CNPCBeforeLookAtActor` | 250–450 | more thinking NPCs; handler allocates a `{ret_value}` table it then discards |
| `sound_player.cpp:254` | `CAI_Stalker_OnPhraseCallback` | 10–60, bursty | per NPC sound, unconditionally; bubble doubles the barking population. (The adjacent xrRazom hook `xrr_on_npc_sound_play` at `:161/:269` reaches **no** Lua — 4 early-outs + a 16-byte send.) |
| `ai_stalker_fire.cpp:138` | `_g.CAI_Stalker__GetWeaponAccuracy` | 10–100 in combat | ~~defect: lowercase `_g.`~~ **RETRACTED 2026-08-18: `_g` is the legitimate `_g.script` namespace where modded-exes hooks live; the hook is simply undefined (verified repo + all GAMMA mods), so this is a cheap failed resolution — and "fixing" the prefix would break mods that define the hook. See ladder 81 W4.** |

All of these resolve their functor from scratch on every call
(`script_engine_inline.h:48` → 3–4 table lookups + 2 luabind object
constructions before the call) — nothing in the engine caches resolved
callbacks.

xrRazom-side Lua items worth knowing (none steady-state-hot): six extra
`actor_on_update` subscribers (~60 Lua closure entries/s each, all
self-throttled internally, `xrr_callbacks.script:425-441`); and per-item
`alife_storage_manager.get_state()` pcalls in container/NPC snapshots
(`xrr_item_se_data.cpp:33` — 20-item snapshot = 20 pcalls + 20 table walks in
one frame, an event-burst not a steady cost). No C++→Lua→C++ round-trips
survive on any steady-state path (the nearest cases are per-event and
documented in-code).

### (d) Render — +3–6 ms, the biggest and least-attributed bucket

Render typ went from 2.0–4.3 ms to 5.6–13.2 ms, and the new stutters are render
spikes (19–49 ms) clustered when the players interacted. Candidate mechanisms:

- the avatar itself: a GAMMA-quality skinned player model + attached active
  weapon, rendered + shadow-casting every frame at close range;
- nameplate/health rendering (`Level.cpp:1295-1296` → `xrr_nameplates.cpp`) —
  font + `net_Find` per dummy per frame, cheap but per-frame;
- crow-forced NPCs advancing animation (bone recalculation feeds render);
- **camera/scene confound**: the host was looking at (and moving around with)
  the peer; solo baseline had no second player to look at. The log cannot
  separate "rendering the avatar is expensive" from "the host looked at a more
  expensive scene".

One timing correlation worth noting: the worst stutter clusters
(20:29:16–20:29:23, 19 stutters with render 19–50 ms) fall inside the windows
where `ACTOR_SHOTS` was arriving — i.e. while the players were shooting. Peer
shots are replayed as **real shells** on the host, so each burst brings muzzle
flash lights, particles, tracers *and* the per-bullet `CBulletOnUpdate` Lua
cost (§3c) at once. "Peer firing" is likely the single most expensive routine
peer activity for the host frame.

This bucket needs a controlled A/B before any optimization is proposed (§7).

---

## 4. Defects found (ranked by value-per-risk)

### 4.1 `XrrNetManager::update()` runs twice per frame on the host — **verified bug**

Call chain: `CActor::UpdateCL` runs `xrr_tick(...)` as its **first, unconditional
statement** (`Actor.cpp:1132`) → `xrr_tick` → `mgr->update(L)` with no frame
guard (`xrr_mirror_registry.cpp:381-385`; the only `dwFrame` mention in
`xrr_net_manager.cpp` is the now-false comment at `:750` claiming a single call
site). `CXrrPeerAvatar` **is** a `CActor`, is permanently crowed and online, and
its `UpdateCL` calls `inherited::UpdateCL()` first (`xrr_peer_avatar.cpp:291`).
So with N connected peers the whole update pump — dispatch, drains, polls, crow
rebuild, broadcast, player-sync — runs **1+N times per frame**.

Wire-rate proof from this capture (1 peer):

- `AI_STATE_B` out: 605–626 msgs/5 s ≈ **125/s** — exactly 2× the intended
  62.5 Hz broadcast cadence (16 ms `target_period_ms`, accumulator fed the same
  `Device.dwTimeDelta` twice per frame, `xrr_ai_broadcast.cpp:958-962`).
- `PLAYER_ST` out while moving: 165–167/5 s ≈ **33/s** — exactly 2× the ~17 Hz
  send cap (`xrr_player_sync.cpp:584-590`).

Consequences: doubled broadcast cadence (double encode CPU, double bandwidth,
double *peer-side* apply cost), doubled crow-set rebuild, doubled poll/drain
early-out sweeps. The probe's zone numbers already include both passes (its
same-`dwFrame` early-return folds them into one bucket), so the direct host-side
saving from fixing this is roughly half of the 0.16 ms zone total **plus** the
halved outbound volume and the peer's halved inbound work — and it restores
every cadence to its designed value.

Fix shape (one line): early-return in `update()` when `m_last_update_frame ==
Device.dwFrame`. Risk: near zero — it restores the documented invariant.
Verify: `AI_STATE_B` drops to ~312/5 s, `PLAYER_ST` (moving) to ~85/5 s.

### 4.2 AI broadcast: idle NPCs never leave the eligibility pool

`compute_delta_mask() == 0` skips the send at `xrr_ai_broadcast.cpp:1113-1119`
**without advancing `last_sent_tick`** (only written on a real send,
`update_cache:757`). An idle NPC therefore stays "due" forever, keeps its place
in `eligible`, and consumes the round-robin budget — so the encoder performs the
full **`XRR_AMORT_CAP` = 20 state extractions per broadcast tick regardless of
whether anything moved** (~1200/s at the intended cadence; ~2400/s with §4.1
unfixed). The whole distance-band/cone LOD system currently throttles *bytes
only*, not CPU.

Each wasted extraction is not free: per stalker — active-item smart_cast (twice:
`:85` and `:307`), `GetVelocityActual` twice (`:117`, `:323`), planner state,
sight, torch lookup; per monster — up to 4 `fast_dynamic_cast`s
(`derive_flags_monster:124`, `derive_monster_ability:163`) plus `XFORM().getHPB()`
trig, mostly to conclude "nothing to send".

On this Cordon capture the whole BROADCAST zone still measured only 0.12 ms —
but this is the one xrRazom-side cost that **scales with NPC count**, and on a
Bar-fight or warfare map the flat 20-extractions-per-tick floor plus Phase A.5's
full-registry × peers walk (`:1017-1057`) is exactly where the zone will grow.

Fix shape: advance `last_sent_tick` (or a parallel `last_checked_tick`) on the
mask==0 path so the skip bands gate *extraction*, not just bytes. Care: the
heartbeat (150 ticks) must still force a periodic full send. No wire change.

### 4.3 `XrrSquadSync::host_scan` — full a-life registry walk every 2 s, unmeasured

`sync/xrr_squad_sync.cpp:306` (`collect:214-249`) iterates the **entire**
`alife().objects().objects()` registry — tens of thousands of server objects in
GAMMA — smart_casting every entry, every 2 s, from `update()` *after* the probe
zones end (`xrr_net_manager.cpp:1165`). It is invisible to the zone breakdown
and lands as unattributed periodic frame time. (With §4.1, it may effectively
run at a 1 s cadence.) Candidates: bracket it in a probe zone first (measure),
then either amortize the walk with a cursor like the physics/corpse scans
(Plan 3 pattern) or maintain the squad set event-driven.

### 4.4 Smaller structural items (each verified, each modest)

- **Corpse discovery scan above its emit gate** (`xrr_corpse_sync.cpp:158` vs
  `:163-165`): the ≥64-object `Level().Objects` chunk walk + player-vector
  rebuild runs at full frame rate, not at the 33 ms emit cadence. Also per-bone
  `get_State` (≤64 bones) per tracked corpse per 33 ms even for settled ones
  (`:205-217`).
- **Physics tracked walk calls `sync->get_State()` unconditionally** per tracked
  prop per 16 ms tick before any cheap gate (`xrr_physics_sync.cpp:806`).
- **`dispatch_pending_join` re-splices the whole inbound queue every frame**
  with no joins in flight (`xrr_net_rpc.cpp:942-975`): every message is moved
  twice + two mutex acquisitions before normal dispatch. `dispatch_pending`
  itself constructs 3 `std::unordered_map`s + runs ~5 linear passes per frame
  for a 1–5 message queue (`:1047`, `:1061`, `:1093`, `:1113`).
- **Crow rebuild carries an ungated diagnostics block**
  (`xrr_mirror_registry.cpp:690-696`): camera distance + `Visual()->getVisData()`
  per NPC per frame purely to fill the `crow_vanilla` counter; the set is also
  rebuilt node-by-node (`unordered_set` clear+insert ≈ 2N allocator ops/frame).
- **Artifact tick writes unconditionally** (no delta gate, two `XrrWriter`s +
  a buffer copy per 200 ms tick, `xrr_artifact_sync.cpp:93-141`) — bounded and
  small, listed for completeness.

---

## 5. What this capture could NOT determine

1. **The render delta's cause** (+3–6 ms, the largest single bucket). Camera
   and scene were uncontrolled. Needs the A/B in §7.
2. **Split-up cost** — the `shedule_Scale` bubble and the doubled online set
   were structurally verified but never exercised: both players stood together
   the whole session. The measured +5.3 ms is the *best case*.
3. **NPC-dense-map scaling** — Cordon daytime had `aiThink n~2-3`; the
   always-due extraction defect and Phase A.5 walk scale with N.
4. **GAMMA-vs-clean-Anomaly split** — no clean-Anomaly capture in this log;
   the Lua-wrapper and mod-reaction costs are asserted from code, not measured
   in isolation.

---

## 6. Non-steady-state findings (for the record)

### 6.1 Peer quicksave = 497 ms host frame

`PEER_QUICKSAVE_REQUEST` → Lua `OnPeerQuicksaveRequest` → the engine's
synchronous save runs inside the RPC handler (`xrr_net_rpc.cpp:486-496`);
measured as one dt=497 ms frame with `disp=486 ms` at 20:29:45. Inherent to the
engine's save being synchronous; by design, but worth knowing it reads as "the
game froze" to the host every time a peer quicksaves.

### 6.2 Join transition

The join burst (20:27:52–20:28:45) showed disp maxes of 30/43/73 ms
(`JOIN_WSEED` 602 KB, snapshots, `ITEM_INTENT` floods with 4 deferrals) — brief
and irrelevant to steady state, as the task brief assumed.

---

## 7. Proposed next steps, ranked

Ordering: measure-first items are cheap and de-risk everything after them.

| # | Action | Expected win | Risk | Verification |
|---|---|---|---|---|
| 1 | **Frame-guard `update()`** (§4.1) | halves broadcast/crow/poll work + outbound volume + peer apply cost; restores designed cadences | very low | `RPC-out` rates halve; zones drop; peer dispatch drops |
| 2 | **Controlled render A/B**: same save, fixed viewpoint, `rs_stats` on, capture solo → peer joins and stands *behind* the host → peer steps into view. No code change. | attributes the +3–6 ms render bucket | none | `[xrr-frame]` render typ per phase |
| 3 | **Advance `last_sent_tick` on mask==0** (§4.2) | extraction CPU follows the LOD bands (~idle-time bcast → near zero; scales on dense maps) | low; keep heartbeat semantics | `bcast_eligible` counter no longer pinned at `bcast_npc`; bcast zone flat vs NPC count |
| 4 | **Probe-zone + amortize `XrrSquadSync::host_scan`** (§4.3) | removes an unmeasured periodic registry walk | low | new zone in `[xrr-frame]`; p99 improvement |
| 5 | **Split-up capture** with `[xrr-stats]` counters (`sched_bubble_hits`, `crow_forced` vs `crow_vanilla`) | quantifies the bubble cost this capture missed; gates any bubble-tuning work (~~`xrr_crow_cap`/`xrr_crow_occl` already exist~~ **CORRECTED 2026-08-18: removed 2026-07-04, `174251e52`, measured-not-worth-it**) | none | counter deltas |
| 6 | **Corpse scan under its emit gate; phys `get_State` after cheap gates; gate crow diagnostics behind a cvar; `dispatch_pending_join` empty early-out** (§4.4) | steady µs each, tidies the fixed per-frame floor | low | zone means |
| 7 | **`xr_meet` overlay + `evaluator_danger` wrapper hygiene**: cache `alive_proxies` per tick; gate the `IsStalker` swap on the candidate actually being a dummy | Lua-side per-NPC cost down; removes a solo-path tax | medium (behavioral surface) | Lua profile / A-B feel |
| 8 | **Avatar inventory materialization review** (§3b) | the 80–200 live objects per peer are the standing suspect for the co-located `sheduler` delta; investigate whether non-active items need scheduler slots at all | needs design. ~~align-with-vanilla~~ **CORRECTED 2026-08-18: wrong — `add_online_impl` spawns every child online for any online NPC (and the actor); server-only inventory is the offline model. De-materialization would be a deliberate anti-vanilla optimization — see ladder 81 W3** | scheduler timer delta with a loaded vs empty peer |
| 9 | **Modded-exes callback hygiene** (§3c): fix `_g.` → `_G.` at `ai_stalker_fire.cpp:138`; cache the resolved `luabind::functor` per script-VM generation for the top callback sites; reuse the `CBulletOnUpdate` table instead of allocating per call | removes per-call `process_file` + functor re-resolution + table churn on paths the session amplifies (and benefits solo GAMMA too) | low-medium — touches the shared modded-exes layer, present in vanilla SP; behavior-preserving but needs its own commit + SP smoke test | combat-scenario A/B with `[xrr-frame]`; Lua GC pressure |

None of these require a protocol change. Item 1 changes *rates* back to their
designed values (wire format untouched). Item 8 is the only one that might grow
into a design discussion — it should get its own plan file if pursued. Item 9
is the only one that touches code outside xrRazom's session-gated paths — it
changes no behavior, but per the repo constraint it must be argued as its own
change, not slipped into a co-op fix.

**Out of scope by task definition:** multithreading (lives on `develop-gamma`);
any change to vanilla/single-player behaviour (all proposals above sit behind
`xrr_engine_bridge.h` predicates or inside xrRazom code).

---

## Appendix A — per-window steady-state data

Baseline windows (win, dt mean, engineTOTAL/ucl/shed/render typ, aiThink, stutters):

```
20:27:10  1192f  8.4   6.5/1.3/4.8/2.0   0.8(n~2)   0
20:27:20  1156f  8.7   5.7/1.2/4.3/3.0   0.8(n~2)   0
20:27:30  1086f  9.2   6.4/1.1/4.9/3.4   1.4(n~2)   2
20:27:40  1108f  9.0   6.2/1.1/4.5/4.3   0.8(n~2)   2
```

Peer steady-state windows:

```
20:28:50   679f 14.7   8.3/3.3/5.9/ 6.8  1.1(n~3)   1
20:29:00   694f 14.4   8.9/3.0/6.5/13.2  1.2(n~3)  16
20:29:10   737f 13.6   8.3/3.1/6.0/ 9.5  1.2(n~3)   0
20:29:20   620f 16.1   8.9/3.2/6.5/ 9.6  1.2(n~3)  19
20:29:30   687f 14.6   8.3/3.0/6.1/ 8.5  1.4(n~3)   3
20:29:40   728f 13.7   8.5/3.1/6.0/10.0  1.2(n~3)   0
20:29:50   763f 13.1   7.1/2.6/4.9/ 5.6  1.1(n~3)   7   (contains the 497 ms qsave frame)
20:30:00   774f 12.9   7.3/2.3/5.4/ 6.7  1.1(n~3)  11
```

xrRazom zone means with peer (excluding the qsave window's disp):
`disp 0.01–0.02, drain 0.00, poll 0.01, crow 0.01–0.02, bcast 0.10–0.13,
psync 0.00` — Σ ≈ 0.16 ms/frame (both `update()` passes included).
