# xrRazom AI Sync — Host→Peer NPC State Streaming

> **Purpose.** Design spec for propagating host-owned NPC state (stalkers + monsters) to peers at per-frame rates, so peers actually see hostile and neutral NPCs move/aim/shoot — not just PDA dots. Companion to [docs/stogether_sync_reference.md](stogether_sync_reference.md). That doc describes what STogether does and doesn't do. This doc is what we do differently.
>
> **TL;DR.**
>
> - NPCs stay host-authoritative (single owner, no dual-sim). Peers get a replicated mirror.
> - Reuse the engine's existing `CAI_Stalker::net_Export` / `CBaseMonster::net_Export` field set and `net_update` deque — they already pack exactly what we need.
> - Stream via a new `XrrMsgType::ALIFE_NPC_STATE_BULK`: one unreliable packet per level per tick, delta-masked entries for every alive online NPC on the host's level.
> - Target **30 Hz**, batched, with client-side interpolation smoothing to render rate. Degrade to 20 Hz if NPC count × peer count exceeds the budget.
> - Animation v1: derive from body_state_flags + active weapon slot + velocity (same shape as vanilla `actor_mp_state`). Animation v2 (exact MotionID replication) is deferred — only revisit if v1 is visibly desynced.

---

## 1. Goal & Non-Goals

### Goal
Peers see host-owned stalkers and monsters move, face, aim, and die in real time. Gunfire is visible (muzzle flash + tracer) via the derived animation + the existing `PEER_NPC_KILLED` / damage event path. Animation on peers looks plausible, not necessarily pixel-identical to host.

### Non-goals
- **Dual-sim AI.** NPCs live on the host only. Peer-side AI remains NOP'd (same as STogether, see [stogether_sync_reference.md §4.2](stogether_sync_reference.md)). We replicate *state*, not *decisions*.
- **Flipping `GameID()`**. The engine's dormant MP pipeline stays dormant. We harvest from the same fields, ship through `XrrNetManager`, and bypass the engine's `net_Export`/`net_Import` round-trip entirely.
- **Per-shot events in this stream.** Shots, hits, deaths remain discrete typed messages (future `DAMAGE_EVENT`, `WEAPON_FIRED` — see §8). The state stream carries only what changes every tick.

---

## 2. Starting Point (What We Already Have)

Committed skeleton:

| Message | Direction | Payload | Wiring |
|---|---|---|---|
| `ALIFE_ONLINE_BULK` (0x19) | host → joining peer | `count + [host_id, section, pos, gvid, lvid, alive]*N` | [xrr_net_manager_send.cpp:226-245](../src/xrGame/xrRazom/xrr_net_manager_send.cpp#L226-L245) |
| `ALIFE_ENTITY_ONLINE` (0x1A) | host → all peers | single-entity spawn event | [xrr_net_manager_send.cpp:247-258](../src/xrGame/xrRazom/xrr_net_manager_send.cpp#L247-L258) |
| `ENTITY_RELEASED` (0x1B) | host → all peers | `host_id` | [xrr_net_manager_send.cpp:260-265](../src/xrGame/xrRazom/xrr_net_manager_send.cpp#L260-L265) |
| `PEER_NPC_KILLED` (0x1C) | peer → host | `host_id` | peer kill passthrough |

Peer-side mirror creation uses `alife_create_from_host` via a whitelisted Lua backdoor, maintaining `entity_map[host_id] ↔ client_id` tables ([xrr_net_client.script:272-306](../xrRazom/gamedata/scripts/xrr_net_client.script#L272-L306)).

**Gap.** Peers spawn mirrors at the host's initial position and then never see them move. This doc fills that gap.

---

## 3. The Engine Already Packages the Snapshot

[`CAI_Stalker::net_Export`](../src/xrGame/ai/stalker/ai_stalker.cpp#L857-L904) already packs:

```cpp
P.w_float(GetfHealth());
P.w_u32  (N.dwTimeStamp);
P.w_vec3 (N.p_pos);
P.w_float(N.o_model);        // body yaw
P.w_float(N.o_torso.yaw);    // torso aim yaw
P.w_float(N.o_torso.pitch);  // torso aim pitch
P.w_float(N.o_torso.roll);
P.w_u8(g_Team()); P.w_u8(g_Squad()); P.w_u8(g_Group());
```

[`CBaseMonster::net_Export`](../src/xrGame/ai/monsters/basemonster/base_monster_net.cpp#L22-L59) packs the same shape minus the `m_sStartDialog` trailer.

The backing data — `struct net_update { dwTimeStamp, o_model, o_torso, p_pos, fHealth }` — lives on `CCustomMonster` in an interpolation-ready `xr_deque<net_update> NET` ([CustomMonster.h:93-116](../src/xrGame/CustomMonster.h#L93-L116)). The deque is populated regardless of MP state: `NET.back()` is always the latest snapshot.

**Implication.** We don't *design* a new wire format. We copy these fields verbatim into an `XrrMsgType::ALIFE_NPC_STATE_BULK` packet with a delta mask. The field set is proven (20 years of X-Ray MP sessions).

---

## 4. Wire Format: `ALIFE_NPC_STATE_BULK` (new `XrrMsgType` 0x1D)

Unreliable (`k_nSteamNetworkingSend_Unreliable`). One packet per tick, all NPCs in one message.

```
ALIFE_NPC_STATE_BULK payload:
    u32     server_tick                 // host-authoritative monotonic tick
    u16     count                       // number of entity entries
    [per entity, count times]
        u32  host_id
        u16  mask                       // delta mask, see below
        -- fields present iff their mask bit is set --
        if (mask & POS)    f32 x, y, z
        if (mask & YAW)    f32 body_yaw
        if (mask & AIM)    f32 torso_yaw, torso_pitch
        if (mask & HEALTH) f32 health
        if (mask & FLAGS)  u8  body_state_flags
                           u8  active_slot
                           u8  velocity_tier    // 0=idle, 1=walk, 2=run, 3=sprint
        if (mask & DEAD)   /* no payload — entity_map cleanup */
```

**Mask bits (tentative):**
```
bit 0  POS       0x0001   position changed > 5 cm
bit 1  YAW       0x0002   body yaw  > 2°
bit 2  AIM       0x0004   torso yaw or pitch > 2°
bit 3  HEALTH    0x0008   health delta > 1 HP
bit 4  FLAGS     0x0010   body_state_flags / slot / velocity_tier changed
bit 5  DEAD      0x0020   alive flag transitioned to false this tick
bits 6-15                 reserved (animation, reload, radiation, ...)
```

**Why mask-only.** Typical idle NPC: mask==0, 6 bytes (host_id + mask). Moving NPC: mask==POS|YAW, 22 bytes. Shooting NPC: +AIM|FLAGS, 32 bytes. 50 NPCs at 30 Hz with ~60% idle ≈ 18 KB/s per peer — comfortably inside Steam Datagram's budget.

**Timestamps.** `server_tick` is the host-authoritative tick counter (increment per send). Peer interpolation uses this for lag-comp, matching vanilla's `N.dwTimeStamp` role.

---

## 5. Harvest Loop (Host Side)

New file `src/xrGame/xrRazom/xrr_ai_broadcast.{h,cpp}`. Called from the host's per-level update (we'll hook [`CLevel::OnRender` or the existing `XrrNetManager::update` tick site](../src/xrGame/xrRazom/xrr_net_manager.h#L97)).

### 5.1 Iteration

Walk [`xrServer::entities`](../src/xrGame/xrServer.cpp#L297-L298) — canonical "online object" registry. For each `CSE_Abstract*`:

1. Resolve the live game object via `ID_to_entity(id)` → `CObject*`.
2. Filter: `smart_cast<CAI_Stalker*>` OR `smart_cast<CBaseMonster*>`.
3. Require `Local() && g_Alive()` (skip Remote proxies, skip dead).
4. Read fresh state: prefer `NET.back()` (already maintained by engine) for position/orientation; read `GetfHealth()`, `g_Alive()`, movement/animation state directly.

### 5.2 Per-entity "last sent" cache

```cpp
struct AiSentState {
    Fvector last_pos;
    float   last_body_yaw, last_torso_yaw, last_torso_pitch;
    float   last_health;
    u8      last_flags, last_slot, last_velocity_tier;
    u8      alive;
    u32     last_sent_tick;
};
xr_hash_map<u32 /*host_id*/, AiSentState> m_sent;
```

Compute mask by diffing live state against `m_sent[host_id]`. Emit entry only if `mask != 0` OR the entity hasn't been sent in `HEARTBEAT_TICKS` (e.g. every 60th tick, ~2 s) — heartbeats cover missed-packet recovery without adding bandwidth.

### 5.3 Body-state flags (the `FLAGS` byte)

Derived on host from C++-visible signals (no Lua round-trip):

```
bit 0  CROUCH     m_movement.m_body_state == eCrouch     (movement_manager)
bit 1  RUN        velocity magnitude > walk threshold
bit 2  SPRINT     velocity magnitude > run threshold
bit 3  AIMING     m_weapon_manager.IsWeaponGoingToBeAimed()
bit 4  FIRING     m_weapon_manager.m_is_firing  (last 100ms)
bit 5  HURT       health transitioned down this tick
bits 6-7         reserved
```

`active_slot` = `inventory().GetActiveSlot()`. `velocity_tier` quantizes `character_physics_support()->movement()->GetVelocityActual()` into 4 buckets.

### 5.4 Level affinity

Only broadcast entities on the host's current level (same `level_vertex_id` level index). Cross-level NPCs get no `ALIFE_ENTITY_ONLINE` in the first place — no state to send. When host transfers levels, emit `ENTITY_RELEASED` for all previously-live entries, then a new `ALIFE_ONLINE_BULK` on the new level.

### 5.5 Tick rate

**Target: 30 Hz** (33 ms period).

Rationale:
- Vanilla X-Ray MP runs the `net_Export` pipeline on the engine's physics tick, which is ~30 Hz in practice.
- Peer interpolation smooths 30 Hz to display rate (60+ fps) with one-tick buffer — matches how engine's own `net_update` deque already interpolates `Remote()` entities.
- Bandwidth at 30 Hz with typical urban-level NPC counts (~30-60 online, most idle) is ~15-25 KB/s per peer — well inside Steam Datagram's comfortable envelope.

**Degradation rule:** if `npc_count × peer_count > 300`, drop to 20 Hz. If > 600, drop to 15 Hz and log a warning. Expose both thresholds as tunables in `xrr_ai_broadcast.cpp`.

**Implementation:** accumulate `Device.dwTimeDelta` inside `XrrNetManager::update()`; emit when accumulator ≥ `1000/target_hz` ms.

---

## 6. Peer-Side Application

### 6.1 Handler

New case in [xrr_net_rpc.cpp `dispatch_one`](../src/xrGame/xrRazom/xrr_net_rpc.cpp) for `ALIFE_NPC_STATE_BULK`:

1. Read `server_tick`, `count`.
2. For each entry, translate `host_id → client_id` via the existing Lua-owned `entity_map` ([xrr_net_client.script:272](../xrRazom/gamedata/scripts/xrr_net_client.script#L272)). Prefer: mirror this map into C++ to avoid Lua round-trips — the map is small and already maintained bi-directionally.
3. Resolve the `CObject*` via `Level().Objects.net_Find(client_id)`.
4. If the mirror is a `Remote()` entity (it is — created via `alife_create_from_host` which spawns with `Remote()==true`), push a fresh `net_update` into its `NET` deque. The engine's own `CCustomMonster::UpdateCL` interpolation path takes it from there — no custom lerp code needed.
5. Apply scalar fields: `SetfHealth`, `active_slot` swap via `inventory().Activate(slot)`, `body_state_flags` → Lua callback for `state_mgr` re-derivation (see §7).

### 6.2 Mirroring the entity_map in C++

The Lua-owned `entity_map` is currently the only source of truth for `host_id ↔ client_id`. For the state stream we'll hit it 30× per second per NPC — a Lua call per lookup is the wrong cost profile.

Fix: when `ALIFE_ONLINE_BULK` / `ALIFE_ENTITY_ONLINE` fires and Lua calls `alife_create_from_host`, have that backdoor also register the mapping into a C++ `xr_hash_map` inside `XrrClient` or `XrrPlayerManager`. Lua retains its copy (used by `on_mirrored_npc_death`), C++ reads its own copy for the hot path. `ENTITY_RELEASED` clears both.

### 6.3 Animation (v1)

On `FLAGS` bit change for a given mirror, call back into Lua (one call per NPC per state transition — rare, not per tick):

```lua
function OnMirrorStateChange(client_id, flags, slot, velocity_tier)
    local obj = level.object_by_id(client_id)
    if not obj then return end
    local st = state_mgr.get(obj)  -- xr_state.script
    local desired = derive_state(flags, slot, velocity_tier)
    if st:get_state() ~= desired then st:set_state(desired) end
end
```

`derive_state` translates the byte triple into a vanilla `state_mgr` state name (`walk_with_weapon`, `raw_run`, `sprint`, `stand_combat`, etc). Coarse, but good enough to make peers see the correct pose.

### 6.4 What peers visually get

- **Movement**: engine interpolation on `Remote()` entities handles the `NET` deque snapshots → smooth position/yaw.
- **Aim**: torso yaw/pitch drives the head/weapon bone via engine's existing `movement_manager` reconstruction on remote NPCs.
- **Shooting**: peer sees muzzle flash/tracer because `FIRING` flag toggles the peer's local weapon model's fire animation + particle — no packet per shot.
- **Death**: already handled by existing `ENTITY_RELEASED`. Peer releases mirror; host corpse remains host-side.

---

## 7. Animation: v1 Now, v2 Later

**v1 (this spec):** derive animation state on peer from transmitted flags + slot + velocity tier. Peer's Lua `state_mgr` selects a matching state. Low bandwidth (1 byte trio, only on change). Risk: NPC pose can drift from host's actual pose — e.g. host is in a scripted anim, peer shows generic combat stance.

**v2 (deferred — do not implement preemptively):** add a public getter on `CStalkerAnimationManager` returning the currently-active `MotionID`, broadcast as an extra mask bit (`bit 6 ANIM`). Peer applies via `SetBlendForBone` / equivalent. Engine patch required because the blend state is currently private ([stalker_animation_manager.h:40-44](../src/xrGame/stalker_animation_manager.h#L40-L44)).

**Trigger to revisit v2:** v1 ships, and in live testing peers consistently see NPCs in wrong poses (T-pose, stuck anim, scripted cutscene misalignment). Until then, v1 is the budget-correct choice.

See memory `project_ai_sync_v2_anim.md`.

---

## 8. Phased Rollout

Build order — each phase shippable and testable before moving on.

1. **Phase A — Stalkers only, position+yaw only (POS|YAW bits).**
   Harvest loop iterates `CAI_Stalker`. Peer sees stalkers walk. Validates the whole pipeline (wire format, delta cache, peer interpolation) with minimum surface.

2. **Phase B — Add torso aim (AIM bit).**
   Peers see stalkers turn their heads and track targets. Combat becomes visually coherent.

3. **Phase C — Add monsters.**
   Extend harvest loop to `CBaseMonster` (uses same `net_update` deque). Monsters look odd without animation matching, but the motion path is proven.

4. **Phase D — Add FLAGS byte (v1 animation).**
   Wire up the Lua `OnMirrorStateChange` callback and `derive_state`. Peer pose gets right for stand/crouch/run/aim/fire.

5. **Phase E — Health & DEAD bits.**
   Peers see health changes (for future HUD indicator). DEAD redundant with `ENTITY_RELEASED` but earlier — triggers peer death anim a frame before entity release.

6. **Phase F — Separate typed events** (outside this doc's scope): `DAMAGE_EVENT`, `WEAPON_FIRED`, `RELOAD`. These close STogether's known gaps (see [stogether_sync_reference.md §7.3](stogether_sync_reference.md)).

---

## 9. Known Gotchas

1. **Lua↔C++ map duplication.** `entity_map` must be kept consistent between Lua and C++. Release paths (`ENTITY_RELEASED`, client death via `on_mirrored_npc_death`) both need to clear both sides.
2. **Remote() is load-bearing.** Mirrors MUST be created with `Remote()==true` or the peer's engine will run full AI on them and fight the sync stream. `alife_create_from_host` already does this — verify no drift.
3. **Level transitions.** Peer level load drops all mirrors; host must re-emit `ALIFE_ONLINE_BULK` on the peer's new level before resuming the state stream, else peer sees ghost NPCs (entries for host_ids that no longer have mirrors). Hook into the existing `LOAD_LEVEL` flow.
4. **Unreliable = packet loss tolerant.** The heartbeat (§5.2) every ~2 s covers any state drift from dropped packets. Do not convert the stream to reliable — it's a per-frame bandwidth trap.
5. **NET deque may be empty mid-spawn.** Guard: only broadcast entities with `!NET.empty()`. Matches the `R_ASSERT(!NET.empty())` guard in `CAI_Stalker::net_Export` at [ai_stalker.cpp:864](../src/xrGame/ai/stalker/ai_stalker.cpp#L864).
6. **Proxy actor entries in `entity_map`.** The host's own actor is included in `ALIFE_ONLINE_BULK` as a proxy so peers can see him ([xrr_net_server.script:74-83](../xrRazom/gamedata/scripts/xrr_net_server.script#L74-L83)). The state stream must either skip the host actor's host_id (actor sync is a separate future message) or reuse the same path — decide in Phase A.

---

## 10. Source References

### Engine — the packaging is already done
- [src/xrGame/ai/stalker/ai_stalker.cpp:857-904](../src/xrGame/ai/stalker/ai_stalker.cpp#L857-L904) — `CAI_Stalker::net_Export`
- [src/xrGame/ai/monsters/basemonster/base_monster_net.cpp:22-59](../src/xrGame/ai/monsters/basemonster/base_monster_net.cpp#L22-L59) — `CBaseMonster::net_Export`
- [src/xrGame/CustomMonster.h:93-116](../src/xrGame/CustomMonster.h#L93-L116) — `struct net_update` + `xr_deque<net_update> NET`
- [src/xrGame/stalker_animation_manager.h:40-44](../src/xrGame/stalker_animation_manager.h#L40-L44) — private blend state (v2 target)

### xrRazom — where to plug in
- [src/xrGame/xrRazom/xrr_net_rpc.h:9-40](../src/xrGame/xrRazom/xrr_net_rpc.h#L9-L40) — add `ALIFE_NPC_STATE_BULK = 0x1D`
- [src/xrGame/xrRazom/xrr_net_manager_send.cpp:226-265](../src/xrGame/xrRazom/xrr_net_manager_send.cpp#L226-L265) — existing alife skeleton (pattern to follow)
- [src/xrGame/xrRazom/xrr_net_rpc.cpp:440-499](../src/xrGame/xrRazom/xrr_net_rpc.cpp#L440-L499) — existing handlers (pattern to follow)
- [src/xrGame/xrRazom/xrr_net_manager.h:97](../src/xrGame/xrRazom/xrr_net_manager.h#L97) — `update(lua_State*)` — host tick site for the harvest loop
- [src/xrGame/xrServer.cpp:297-298](../src/xrGame/xrServer.cpp#L297-L298) — entity iteration site
- [xrRazom/gamedata/scripts/xrr_net_client.script:272-306](../xrRazom/gamedata/scripts/xrr_net_client.script#L272-L306) — peer-side `entity_map` (mirror into C++)
- [xrRazom/gamedata/scripts/xrr_net_server.script:51-86](../xrRazom/gamedata/scripts/xrr_net_server.script#L51-L86) — `emit_online_entities_to_peer` (bulk spawn; state stream kicks in after)

### Companion docs
- [stogether_sync_reference.md](stogether_sync_reference.md) — what STogether does and doesn't sync; this design differentiates from §4 (no NPCs) and §8 (design implications).
