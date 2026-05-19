# Peer-CPU & heavy-sync investigation

Date: 2026-05-17
Scope: review of xrRazom heavy syncs for peer-side processing weak points.
Context: investigation only, no code changes. Bandwidth was an initial framing
but the actual concern is peer-side CPU.

---

## 1. Engine a-life "render distance" baseline

`switch_distance` from Anomaly's `configs/alife.ltx`:

| Setting | Value | Meaning |
|---|---|---|
| `switch_distance` | **750 m** | base online radius |
| `switch_factor` | `0.1` | hysteresis |
| → `online_distance` | **675 m** | object switches *online* when inside |
| → `offline_distance` | **825 m** | object switches *offline* when outside |

Source: [alife_switch_manager_inline.h:14-39](../src/xrGame/alife_switch_manager_inline.h#L14-L39).

**Important caveat:** the switch check uses *only the host actor's position* —
[alife_dynamic_object.cpp:160](../src/xrGame/alife_dynamic_object.cpp#L160) reads
`alife().graph().actor()->o_Position`. Peer proxy positions are invisible to
a-life. If a peer roams >825 m from the host, objects near the peer go offline.

In practice this rarely matters because Anomaly's stock levels are 400-850 m
wide (Cordon/Garbage/Dark Valley ≈ 700×700 m; Pripyat/Limansk ≈ 750×850 m;
smaller levels 400-600 m). The host's 825 m bubble effectively covers the whole
level in almost every case.

## 2. xrRazom heavy-sync range limits

Universe already bounded by a-life. xrRazom layers these additional gates:

| Module | File:line | Gate | Behaviour beyond gate |
|---|---|---|---|
| AI bulk (`ALIFE_NPC_STATE_BULK`) | [xrr_ai_broadcast.h:10-19](../src/xrGame/xrRazom/ai/xrr_ai_broadcast.h#L10-L19) | tiered, **no hard cap** | 0-50 m every host frame; 50-100 m every 3rd; 100-200 m every 8th; >200 m every 20th |
| Physics scan (discover) | [xrr_physics_sync.cpp:42](../src/xrGame/xrRazom/sync/xrr_physics_sync.cpp#L42) | **50 m** | object never marked interesting |
| Physics broadcast cull | [xrr_physics_sync.cpp:43,434](../src/xrGame/xrRazom/sync/xrr_physics_sync.cpp#L43) | **100 m** + 3 s grace | dropped from `m_tracked` (telekinesis-grabbed bypasses) |
| Contact push detect | [xrr_physics_sync.cpp:514](../src/xrGame/xrRazom/sync/xrr_physics_sync.cpp#L514) | **1.2 m** | no push impulse |
| Artifact detector beep | [xrr_artifact_sync.cpp:332](../src/xrGame/xrRazom/sync/xrr_artifact_sync.cpp#L332) | **30 m** | no beep relay |
| Mirror teleport snap | [xrr_mirror_apply.cpp:115](../src/xrGame/xrRazom/mirror/xrr_mirror_apply.cpp#L115) | 1 m | bigger jumps SNAP NET |
| Player pickup match | [xrr_rpc_player_sync.cpp:357](../src/xrGame/xrRazom/net/xrr_rpc_player_sync.cpp#L357) | **4 m** | candidate skipped during pickup correlation |
| Player proxy spawn offset | [xrr_peer_proxy.cpp:162-163](../src/xrGame/xrRazom/player/xrr_peer_proxy.cpp#L162-L163) | overlap 1.5 m / offset 2.0 m | spawn pushed away from host actor |

Modules with **no distance gate at all** (rely on a-life online state +
event triggers): mirror spawn/release, world items, containers, destroyables,
world spots, NPC inventory snapshots, trade stock sync, NPC lock, telekinesis,
monster ability waves, grenade/sound replication, PDA spot sync, player state.

## 3. Peer-CPU hot paths (where the cycles go)

### A. Per-frame engine work on mirrors — DOWNGRADED to low concern

User confirmed: AI planner / `Think()` / `brain().update()` is already gated
to non-mirrors in [ai_stalker.cpp:1271-1282](../src/xrGame/ai/stalker/ai_stalker.cpp#L1271-L1282).
The remaining vanilla schedule on mirrors (Exec_Visibility, memory aging,
agent_manager, process_enemies) is leaf work that's plausibly cheap once the
planner isn't consuming its outputs.

Decision: not pursuing further. Recorded here for completeness.

### B. ALIFE_NPC_STATE_BULK apply

[xrr_mirror_apply.cpp:579-664](../src/xrGame/xrRazom/mirror/xrr_mirror_apply.cpp#L579-L664)
runs up to 1500 entity-applies/sec under load. Per-entity:

- `mirrors().client_id(host_id)` — hash lookup
- `Level().Objects.net_Find(client_id)` — engine lookup (second lookup; registry could hold the CObject*)
- `smart_cast<CCustomMonster*>` — vtable walk
- `apply_net_update` — NET deque push/pop + a `mon->NET[0].distance_to(mon->NET[1])` fresh-proxy probe every receipt
- **`xrr_install_player_lean(obj)` — ALWAYS called, no-op 99% of the time** (see section 4)
- `smart_cast<CAI_Stalker*>` redundantly re-done inside `apply_stalker_flags`
- `apply_weapon_state_sync` / `apply_planner_state` re-invoked even when wire matches last applied

### C. Per-frame bone callbacks

[xrr_player_lean.cpp:25-48](../src/xrGame/xrRazom/player/xrr_player_lean.cpp#L25-L48):
`XrrPlayerBoneCallback` fires every frame on `bip01_spine`, `bip01_spine1`,
`bip01_spine2` for every proxy/mirror with an attached lean callback. Inside,
each callback does `smart_cast<CAI_Stalker*>(M)` to query `mental_state()`.

Cost shape: 3·N callbacks × render fps × one vtable walk + one virtual call each.
The mental_state result barely changes (enters/exits danger seconds apart) —
could be cached on the proxy and read as a plain field instead.

### D. PLAYER_STATE handler

[xrr_rpc_player_sync.cpp:79-167](../src/xrGame/xrRazom/net/xrr_rpc_player_sync.cpp#L79-L167) —
50 Hz × N peers. Lower volume than AI bulk but similar per-receipt waste:

- `resolve_proxy` does net_Find + smart_cast every packet
- Line 134: `xrr_install_player_lean(Level().Objects.net_Find(proxy->ID()))` —
  looks up the proxy a second time when we already hold the pointer
- `peer_db().capture_player_state(...)` on host — nickname string copy + map
  write at 50 Hz × N peers
- Host re-broadcasts via `relay_player_state_to_all_except` — iterates
  connections + per-peer SendMessageToConnection at 50 Hz

### E. PHYS_STATE_BULK

[xrr_physics_sync.cpp:620-695](../src/xrGame/xrRazom/sync/xrr_physics_sync.cpp#L620-L695) —
10 Hz, up to ~20 entries. Actual ODE work (`sync->set_State`,
`applyGravityAccel`) dominates the wire-decode cost. Notes:

- `resolve_object` does `Level().Objects.net_Find(id)` then
  `xrr_host_to_local_item_id` + another `net_Find` in the miss path
- `Msg("[xrRazom] PHYS BULK correction=...")` at line 692-694 fires every
  packet — persistent log spam at 10 Hz

### F. WORLD_ITEM_SPAWN burst

[xrr_world_items.cpp:544-590](../src/xrGame/xrRazom/sync/xrr_world_items.cpp#L544-L590).
Bursts hard during squad wipes: ~5-15 items per killed NPC × N NPCs = potentially
50+ alife spawns in a single peer tick. No batching or yielding visible.
Worth checking if you've seen hitches at loot-burst moments.

### G. Other handlers

- `ALIFE_ENTITY_ONLINE` — queued via `mirrors().enqueue_spawn`; drain
  amortization not verified
- `ENTITY_RELEASED`, `NPC_DIED`, `ALIFE_NPC_WEAPON_CHANGE` — per-event, not hot
- `ARTIFACT_POS` — 5 Hz, ≤10 in flight; rounding error
- `MAP_SPOT_DELTA`, `TIME_SYNC`, `WEATHER_SYNC`, `ANOMALY_ZONES_SYNC`,
  `JOIN_*`, `GAME_NEWS`, `STAT_INCREMENT`, `RANKING_*`, `PDA_INFO`,
  `MONSTER_ABILITY_EFFECT` — all event-driven low-frequency; not worth chasing

### H. Anomaly sync (peer)

[xrr_patch_anomalies.script:82-112](../xrRazom/gamedata/scripts/xrr_patch_anomalies.script#L82-L112) —
`on_anomaly_zone_layer` iterates **all** of `db.anomaly_by_name` per zone-entry.
O(zones²) total. Only runs once per emission (~1-2 hours) — not actually hot.

## 4. Cross-cutting patterns

Apply across many handlers; refactor once, not per-handler:

1. **`smart_cast` chains** — almost every handler does `net_Find` →
   `smart_cast<CGameObject*>` → `smart_cast<TargetType*>` and later helpers
   repeat the same casts. Cache `(CObject*, CCustomMonster*, CAI_Stalker*/CBaseMonster*)`
   once at the top of each apply.

2. **`MirrorRegistry::client_id` + `Level().Objects.net_Find` pairing is universal.**
   Registry could hold a `CObject*` (invalidated from `xrr_on_object_destroyed`)
   alongside `client_id`. Saves one engine lookup per packet per entry.

3. **`xrr_install_player_lean` per-receipt re-call** — see section 5.

4. **`Msg(...)` in hot loops** — PHYS BULK correction line, fire-recv trace,
   monster-bcast trace. Even in release, format work runs. Gate behind a
   runtime trace flag.

5. **`dispatch_pending` doesn't dedupe replaceable-state messages.** When peer
   hitches and host bursts 2-3 AI/PHYS/PLAYER packets between peer ticks, peer
   applies them all. Newest-wins pre-pass for AI_NPC_STATE_BULK / PLAYER_STATE
   / PHYS_STATE_BULK / ARTIFACT_POS would cut wasted apply cost during stutter.

## 5. The lean-install pattern — concrete plan

`xrr_install_player_lean` is called on every state apply (~1500/sec under load).
It's idempotent so 99%+ of calls are no-ops, but each no-op still costs:

- `smart_cast<CCustomMonster*>(proxy)`
- `smart_cast<IKinematics*>(proxy->Visual())`
- `K->LL_BoneID("bip01_spine")` × 3
- `K->LL_GetBoneInstance(spine0).callback() == Spin0Cb` compare

**Why repeat-install was added:** Visual() may not be loaded at register time;
retry-on-PLAYER_STATE eventually succeeds. Also covers visual swap (outfit
change) — though `apply_equipped` already calls install after `set_visual_name`
at [xrr_proxy_stalker.cpp:299](../src/xrGame/xrRazom/player/xrr_proxy_stalker.cpp#L299).

**How lean stays current without re-install:** `apply_net_update` writes
roll/pitch into `mon->NET`. Engine's interpolator advances `NET_Last` from `NET`
every frame. Installed callbacks read `M->NET_Last.o_torso.roll/.pitch` every
time the engine recomputes those bone matrices. The install only wires the
callbacks; it doesn't push values.

**Plan:** track per-proxy whether the callbacks have been attached. Skip the
call once they are.

```
PLAYER_STATE arrives  →  if (proxy.lean_installed) return;
                          else { install + set bool }
```

Two legitimate re-install triggers:

| Trigger | Where | Handling |
|---|---|---|
| First spawn (Visual not loaded yet) | `register_player_dummy` + mirror spawn | bool stays false through failed installs, retries succeed eventually |
| Visual swap (peer changes outfit) | `apply_equipped` [proxy_stalker.cpp:299](../src/xrGame/xrRazom/player/xrr_proxy_stalker.cpp#L299) | clear bool so next apply re-installs |

Implementation options:
- Bool member on `CProxyStalker` and equivalent on `CAI_Stalker` mirrors
- OR peer-side `xr_hash_set<u16>` of installed local IDs in the registry

Verification needed before committing: grep for any other call to
`set_visual_name` on a proxy/mirror outside `apply_equipped`. If yes, that
path must also invalidate the bit.

## 6. Findings ranked (after user feedback)

| # | Finding | Where | Notes |
|---|---|---|---|
| 1 | `xrr_install_player_lean` runs on every state apply | [xrr_mirror_apply.cpp:634](../src/xrGame/xrRazom/mirror/xrr_mirror_apply.cpp#L634), [xrr_rpc_player_sync.cpp:134](../src/xrGame/xrRazom/net/xrr_rpc_player_sync.cpp#L134) | ~1500 no-op calls/sec; isolated change |
| 2 | Per-frame bone callbacks smart_cast every frame to query `mental_state()` | [xrr_player_lean.cpp:35-39](../src/xrGame/xrRazom/player/xrr_player_lean.cpp#L35-L39) | 3·N proxies × fps. Cache mental-state bit on proxy |
| 3 | `MirrorRegistry::client_id` + `Level().Objects.net_Find` is universal | many | Unified cache `(host_id → client_id, CObject*)` |
| 4 | Redundant smart_cast chains within a single handler | apply_npc_state_bulk → apply_stalker_flags | Cache types at top, pass through |
| 5 | PLAYER_STATE handler does second net_Find despite holding proxy | [xrr_rpc_player_sync.cpp:134](../src/xrGame/xrRazom/net/xrr_rpc_player_sync.cpp#L134) | One-character fix once #1 lands |
| 6 | `dispatch_pending` doesn't dedupe replaceable-state messages | [xrr_net_rpc.cpp](../src/xrGame/xrRazom/net/xrr_net_rpc.cpp) | Newest-wins pre-pass; reliable/event must still all run |
| 7 | `Msg(...)` debug spam in hot paths | PHYS BULK correction, fire-recv trace, monster-bcast trace | Gate behind runtime trace flag |
| 8 | `peer_db().capture_player_state` runs on every PLAYER_STATE receipt | [xrr_rpc_player_sync.cpp:152-153](../src/xrGame/xrRazom/net/xrr_rpc_player_sync.cpp#L152-L153) | Includes nickname string copy + map write at 50 Hz × N peers. Could write only on `AI_FLAGS` deltas |
| 9 | WORLD_ITEM_SPAWN burst at squad-wipe | [xrr_world_items.cpp:544](../src/xrGame/xrRazom/sync/xrr_world_items.cpp#L544) | 50+ alife spawns in one tick possible |

Items #1-3 are pure mechanical wins (no design trade-offs).
#4-5 are cleanups that fall out of #1-3.
#6-9 are polish.

## 7. Open questions (would clarify priorities)

- Is `mental_state()` itself cheap (single field read) or does it walk the
  movement manager? Bigger win on #2 if the latter.
- Does the engine only invoke set_callback'd bones when a bone matrix is
  recomputed, or every frame? If gated, #2 may be a smaller win.
- `Level().Objects.net_Find` complexity — O(1) hash, or vector scan? If vector
  scan, #3 and #5 are much bigger wins.
- Does `mirrors().enqueue_spawn` rate-limit the drain when a level brings 60
  NPCs online at once?
- Are there callers of `set_visual_name` on proxies/mirrors outside
  `apply_equipped`? Affects #1 correctness boundary.

## 8. User feedback captured during investigation

- Concern is peer-side processing, not bandwidth.
- Investigation only; no implementation.
- Mirrors are pure render shells on peer — nothing reads their AI state. Safe
  to skip vision/memory entirely in principle, but section A downgraded
  because planner gating already prevents the real work.
- AI planner gating means the vanilla schedule remaining on mirrors is
  considered low concern.
- For potential future cull beyond `VERY_FAR` band: must preserve PDA radar
  dots and faction/aggro state. (Bandwidth-side note; not in current scope.)
- Close-range proxies look juddery below host fps — keep NEAR-band rate.
  (Bandwidth-side note; not in current scope.)
