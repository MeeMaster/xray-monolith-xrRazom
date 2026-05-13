# xrRazom AI Sync — Host→Peer NPC State Streaming

> **Purpose.** Design spec for propagating host-owned NPC state (stalkers + monsters) to peers at per-frame rates, so peers actually see hostile and neutral NPCs move/aim/shoot — not just PDA dots. Companion to [docs/stogether_sync_reference.md](stogether_sync_reference.md). That doc describes what STogether does and doesn't do. This doc is what we do differently.
>
> **TL;DR. (Updated 2026-04-24 — all NPC sync shipped)**
>
> - NPCs stay host-authoritative (single owner, no dual-sim). Peers get a replicated mirror.
> - Reuse the engine's existing `CAI_Stalker::net_Export` / `CBaseMonster::net_Export` field set and `net_update` deque — they already pack exactly what we need.
> - Stream via `XrrMsgType::ALIFE_NPC_STATE_BULK (0x1D)`: one unreliable packet per level per tick, delta-masked entries for every alive online NPC on the host's level.
> - **30 Hz** base, degrades to 20/15 Hz under load. Heartbeat every ~2 s for packet-loss recovery.
> - **Animation v1** ✅ shipped — base pose from `body_state_flags + slot + velocity_tier`.
> - **Animation v2** ✅ shipped — Layer 2: `AI_PLANNER_STATE (0x0080)` replicates planner action state; Layer 3: `ALIFE_NPC_SCRIPT_ANIM (0x1E)` replicates `play_cycle`/`add_animation` commands. MotionID replication was considered and rejected (engine-instance-local, not portable).
> - **Weapon fire/reload** ✅ shipped — `FLAG_FIRING (0x40)` in flags byte + `AI_WEAPON_STATE (0x0100)`.
> - **Inventory + visual sync** ✅ shipped — `ALIFE_NPC_INVENTORY (0x20)`, `ALIFE_NPC_WEAPON_CHANGE (0x1F)`.
> - **Grenade throw** ✅ shipped — NPC + player actor throws, charged-throw windup.
> - **Monster locomotion + attack sync** ✅ shipped — locomotion via vtier→set_action; melee/jump/psy/burer abilities all replicate. Remaining: telekinesis object physics (see `impl_telekinesis_sync.md`).
> - **Player actor sync** ✅ shipped — see [`player_sync.md`](player_sync.md).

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
| `ALIFE_ONLINE_BULK` (0x19) | host → joining peer | `count + [host_id, section, pos, gvid, lvid, alive]*N` | [xrr_net_manager_send.cpp:226-245](../src/xrGame/xrRazom/net/xrr_net_manager_send.cpp#L226-L245) |
| `ALIFE_ENTITY_ONLINE` (0x1A) | host → all peers | single-entity spawn event | [xrr_net_manager_send.cpp:247-258](../src/xrGame/xrRazom/net/xrr_net_manager_send.cpp#L247-L258) |
| `ENTITY_RELEASED` (0x1B) | host → all peers | `host_id` | [xrr_net_manager_send.cpp:260-265](../src/xrGame/xrRazom/net/xrr_net_manager_send.cpp#L260-L265) |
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

New file `src/xrGame/xrRazom/sync/xrr_ai_broadcast.{h,cpp}`. Called from the host's per-level update (we'll hook [`CLevel::OnRender` or the existing `XrrNetManager::update` tick site](../src/xrGame/xrRazom/net/xrr_net_manager.h#L97)).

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

New case in [xrr_net_rpc.cpp `dispatch_one`](../src/xrGame/xrRazom/net/xrr_net_rpc.cpp) for `ALIFE_NPC_STATE_BULK`:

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

## 7. Animation: v1 Shipped, v2 Deferred

**v1 (shipped):** derive base pose on peer from transmitted flags + slot + velocity tier. Peer's movement manager flushes `m_target → m_current`, `animation().update()` drives torso/legs loops. Low bandwidth (1 byte trio, only on change). Covers: stand, walk, run, crouch, free/danger/panic stance, weapon-on-back vs in-hand rough pose.

**What v1 does NOT cover** — discovered live-test 2026-04-23. See §13 for the full three-layer analysis. TL;DR: mirrors are missing (a) planner-driven torso animations (unstrap/strap, aim-ready, queue-wait) and (b) Lua-pushed idle-misc animations (scratch, check watch, sit). These are NOT fixable by adding more state bits to the snapshot — they are triggered by subsystems (action planner, xr_idle Lua scheme) that are intentionally disabled on mirrors, so the transitions that play the animations happen on the host and leave no trace in any state we can sample.

**v2 (planned — see §13):** address animations by *stable semantic key* (`body_state / slot / category / variant`, five u8 indices) rather than MotionID. Replicate two new signals:
1. Host's `CObjectHandler::planner().current_action_state_id()` → drives Layer 2 (unstrap/strap/aim/fire animations).
2. Lua `play_cycle` calls on host-owned NPCs → drives Layer 3 (idle-misc variety).

**Trigger to prioritize v2:** live testing 2026-04-23 confirmed both gaps. v2 is now the next animation-sync work, not deferred.

See memory `project_ai_sync_v2_anim.md` and §13 below.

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
2. **Mirrors are `Local()==true`, gated by `xrr_is_mirror_npc(id)`.** We deliberately did *not* flip to `Remote()` (that path wakes dormant vanilla-MP code — `net_Export R_ASSERT`, `net_Relevant`, `MakeUpdatePackets` — which we don't want firing in Anomaly). Every engine site that writes `if (Local()) { do AI/physics/XFORM thing }` must therefore be audited for a `!xrr_is_mirror_npc(ID())` guard, or it will run AI on the mirror and fight the sync. Known guarded sites: `CustomMonster.cpp:514`, `CustomMonster.cpp:537`, `ai_stalker.cpp:1018,1067,1092,1147,1234`. See [feedback_local_remote_danger](../../../.claude/projects/.../memory/feedback_local_remote_danger.md).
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

- [src/xrGame/xrRazom/xrr_net_rpc.h:9-40](../src/xrGame/xrRazom/net/xrr_net_rpc.h#L9-L40) — add `ALIFE_NPC_STATE_BULK = 0x1D`
- [src/xrGame/xrRazom/xrr_net_manager_send.cpp:226-265](../src/xrGame/xrRazom/net/xrr_net_manager_send.cpp#L226-L265) — existing alife skeleton (pattern to follow)
- [src/xrGame/xrRazom/xrr_net_rpc.cpp:440-499](../src/xrGame/xrRazom/net/xrr_net_rpc.cpp#L440-L499) — existing handlers (pattern to follow)
- [src/xrGame/xrRazom/xrr_net_manager.h:97](../src/xrGame/xrRazom/net/xrr_net_manager.h#L97) — `update(lua_State*)` — host tick site for the harvest loop
- [src/xrGame/xrServer.cpp:297-298](../src/xrGame/xrServer.cpp#L297-L298) — entity iteration site
- [xrRazom/gamedata/scripts/xrr_net_client.script:272-306](../xrRazom/gamedata/scripts/xrr_net_client.script#L272-L306) — peer-side `entity_map` (mirror into C++)
- [xrRazom/gamedata/scripts/xrr_net_server.script:51-86](../xrRazom/gamedata/scripts/xrr_net_server.script#L51-L86) — `emit_online_entities_to_peer` (bulk spawn; state stream kicks in after)

### Companion docs
- [stogether_sync_reference.md](stogether_sync_reference.md) — what STogether does and doesn't sync; this design differentiates from §4 (no NPCs) and §8 (design implications).

---

## 11. Implementation Status (2026-04-23)

### Working
- ALIFE_NPC_STATE_BULK wire format + host broadcast + peer ingestion (`xrr_ai_broadcast.cpp`, `xrr_net_rpc.cpp:524-645`).
- Mirror NPCs spawn on peer via existing `PEER_SPAWN_NPC` / `ALIFE_ONLINE_BULK` path. Position & walking locomotion visible.
- Mental-state / body-state flag sync: 2-bit mental field (Free / Danger / Panic) + crouch bit + velocity tier + strapped bit.
- Engine NET deque reused: peer RPC pushes `net_update` into `mon->NET` so `CCustomMonster::UpdateCL` interpolation fires exactly as it does for vanilla remote actors.
- Animation Layer 1 (base pose): `body_state_flags + active_slot + velocity_tier` → `derive_state_from_flags` in `xrr_net_client.script`. Writes `m_target`, flushed each frame by `force_sync_anim_state()` in the mirror block.
- Idle animation tick on mirrors: `animation().update()` called every frame in the mirror block (§11.2 fix).
- `strapped_mode` respected on mirrors: `weapon_bones()` trusts RPC-set value (§11.3 fix).
- **Animation Layer 2 (planner-driven torso animations)** — draw, holster, aim, fire, queue-wait animations now replicate. New `AI_PLANNER_STATE = 0x0080` mask bit; host broadcasts `current_action_state_id()` as `u8` on every transition; peer stores in `CStalkerAnimationManager::m_mirror_planner_state`; `unknown_object_animation()` reads via `mirror_planner_state()` accessor. Verified live: draw animation plays on peer mirror within ~33 ms of host planner entering `eWorldOperatorUnstrapping`. Commits: `d4961a5c`, `21c03721`.
- **Animation Layer 3 (idle-misc script animations)** — scratch head, check watch, stretch, campfire gestures now replicate. Uses existing `ALIFE_NPC_SCRIPT_ANIM = 0x1E` message with `flags = 0xFF` sentinel for clear. Host intercepts `CScriptGameObject::clear_animations()` and broadcasts clear events. Peer RPC handler applies `clear_script_animations()` on mirror NPCs. Verified live: Fanatic idle gestures sync correctly; clear event stops looping animation on peer when host NPC enters DANGER state. Commits: Layer 3 implementation (2026-04-23).

### Not working / partial
- **Torso roll** (`o_torso.roll`) — not synced; visual impact negligible. Vanilla `net_Export` includes it.

### Deferred / known limitations
- Telekinesis object physics (burer/poltergeist throw objects) not synced — see `impl_telekinesis_sync.md`.

---

### 11.2 Pitfall: idle animation freeze on mirror NPCs (FIXED 2026-04-23)

**Symptom.** Mirror NPCs that were idle (no position change) stayed frozen in whatever pose they were first assigned. The base `animation[9].A[1]` idle loop never ticked.

**Root cause.** `CCustomMonster::UpdateCL` ([CustomMonster.cpp:488-523](../src/xrGame/CustomMonster.cpp#L488-L523)) only calls `SelectAnimation()` from the **NET interpolation branch** (`select >= 0`, meaning `dwTime` falls between two NET entries). For idle NPCs the host pushes a NET entry only on heartbeats (every `HEARTBEAT_TICKS` ≈ 2 s), so `dwTime = Level().timeServer() - NET_Latency(50ms)` is nearly always *newer* than `NET.back().dwTimeStamp` → the handler takes the **extrapolation branch** instead, which never calls `SelectAnimation()` → `animation().update()` never fires → torso/legs animations do not tick.

For `CAI_Stalker`, `SelectAnimation()` is just `animation().update()` guarded by `!Device.Paused()` ([ai_stalker.cpp:1412](../src/xrGame/ai/stalker/ai_stalker.cpp#L1412)) — its view/move/speed parameters are ignored.

**Fix.** In the mirror block of `CAI_Stalker::UpdateCL` (after `force_sync_anim_state()` flushes `m_target → m_current`), call `animation().update()` directly every frame:

```cpp
movement().force_sync_anim_state();
if (!Device.Paused())
    animation().update();
```

Location: [ai_stalker.cpp:1102-1113](../src/xrGame/ai/stalker/ai_stalker.cpp#L1102). This drives Layer 1 (base pose) ticks regardless of NET interpolation/extrapolation branch.

**Scope.** Fixes Layer 1 only — idle NPCs now animate the base stand/walk/run loop. Layer 2 (planner-driven) and Layer 3 (script-queue) gaps persist (§13).

---

### 11.3 Pitfall: `weapon_bones()` clobbers RPC-set `strapped_mode` (FIXED 2026-04-23)

**Symptom.** On peer, the strapped flag received via `AI_FLAGS` was being cleared on the next frame, so mirrors whose host showed "weapon on back" rendered with the weapon in hand anyway.

**Root cause.** `CObjectHandler::weapon_bones()` ([object_handler.cpp:166-201](../src/xrGame/object_handler.cpp#L166-L201)) reads `planner().m_storage.property(ObjectHandlerSpace::eWorldPropertyStrapped)` and writes `weapon->strapped_mode(false)` unconditionally every frame when the planner does not think the weapon is strapped. The planner never runs on mirror NPCs, so the property stays at its default `false` — the unconditional write clobbered whatever the RPC handler had just set.

**Fix.** Short-circuit the write for mirrors: read `weapon->strapped_mode()` directly (trust the RPC-set value) and skip both `strapped_mode(false)` and `strapped_mode(true)` writes when `xrr_is_mirror_npc(planner().m_object->ID())` is true. See [object_handler.cpp:166-201](../src/xrGame/object_handler.cpp#L166-L201).

**Generalization.** This is one instance of a broader class of bugs: engine subsystems that key off planner state or other host-only state machines and "correct" the mirror's visible state every frame. Every such site needs a `!xrr_is_mirror_npc(...)` guard. See feedback memory `feedback_local_remote_danger` — same shape of bug, different trigger.

---

### 11.4 Layer 3 Implementation — Script Animation Sync (SHIPPED 2026-04-23)

**Symptom.** When host NPC (e.g. Fanatic) enters DANGER state, Lua scheme `xr_idle` deactivates and calls `npc:clear_animations()` on the host. This clears the looping idle gesture. On the peer mirror, the last-sent `play_cycle` animation keeps looping because the "clear" event was never broadcast. Result: peer sees weapon appear in hand (Layer 2 works) but body keeps playing idle scratch/stretch until the next animation event arrives.

**Root cause.** The call chain `npc:clear_animations()` → `CScriptGameObject::clear_animations()` → `stalker->animation().clear_script_animations()` was not intercepted anywhere. No broadcast to peers.

**Fix.** Extended existing `ALIFE_NPC_SCRIPT_ANIM = 0x1E` message with `flags = 0xFF` sentinel meaning "clear all script animations". Wire format:
```
u32 host_id
u8  flags       // 0x00 = play_cycle, 0x01 = add_anim, 0xFF = clear_all
u8  name_len    // 0 when flags=0xFF
// char name[name_len] omitted when name_len=0
```

**Implementation:**
1. `xrr_net_manager.h` — added `send_npc_script_anim_clear(u32 host_id)` declaration.
2. `xrr_net_manager_send.cpp` — added implementation that sends `flags=0xFF`, `name_len=0`.
3. `script_game_object3.cpp` — intercepted `CScriptGameObject::clear_animations()`; after clearing, broadcasts to peers via `send_npc_script_anim_clear()` for host-owned non-mirror NPCs.
4. `xrr_net_rpc.cpp` — extended `ALIFE_NPC_SCRIPT_ANIM` handler to check for `flags==0xFF` sentinel and call `clear_script_animations()` on the mirror.

**Interception guard safety:**
- `stalker` is non-null (existing check returns early if not a stalker)
- `nm->is_host()` — only emit on the host
- `!xrr_is_mirror_npc(stalker->ID())` — never re-emit for a mirror receiving our own events

Mirrors do not call Lua schemes, so `clear_animations()` is never called for them on the host. The guard is purely defensive.

---

### 11.1 Pitfall: XFORM rotation write path differs per creature type

When a peer mirror is `Local()==true` + `xrr_is_mirror_npc==true`, the engine's remote-interpolation code at `CustomMonster.cpp:550-559` writes `XFORM().rotateY(NET_Last.o_model)` — **but only if `m_update_rotation_on_frame` is true**.

- **`CCustomMonster` default**: `m_update_rotation_on_frame = true` (set in constructor at `CustomMonster.cpp:235`). Monster mirrors inherit this → rotation applied correctly.
- **`CAI_Stalker::reinit()` at `ai_stalker.cpp:209`**: unconditionally sets it to `false`, because local stalker rotation comes from `sight().Exec_Look()` → `CSightManager::Exec_Look()` at `sight_manager.cpp:220-228` (which builds the rotation matrix directly from `m_body.current.yaw`).

For stalker mirrors, *both* paths are suppressed:
- `sight().update()` / `Exec_Look()` is inside the `!xrr_is_mirror_npc` block at `ai_stalker.cpp:1147` (correct — suppresses AI).
- `CustomMonster::UpdateCL` line 551 is gated by `m_update_rotation_on_frame == false` (side-effect of the `reinit()` override).

**Result:** XFORM rotation never updates → stalker mirror perpetually faces its spawn direction. Monster mirrors don't show this bug because monsters don't override the flag.

**Fix**: in the pre-inherited block of `CAI_Stalker::UpdateCL`, flip `m_update_rotation_on_frame = true` each frame for mirrors. Re-enables the engine's own sync-interpolation path (the same one vanilla MP used for remote actors). Also seed `m_body.current.yaw` from `NET.back().o_model` so the in-flight `SelectAnimation` call at `CustomMonster.cpp:522` reads the correct body facing (used by `legs_move_animation()` for strafe/forward selection). See `ai_stalker.cpp:1062-1097`.

**Vanilla MP precedent:** `CActorMP::net_Import` at `actor_mp_client_import.cpp:11-106` + `CAI_Stalker::net_Import` at `ai_stalker.cpp:907-952` both push a `net_update` to `NET` and let the engine do the rest — identical to what we do in `xrr_net_rpc.cpp:575-581`. The entire data model is reused; only the transport changed.

---

## 12. Network Tuning — Recommendations & Risks

### 12.1 GameNetworkingSockets (GNS) 1.4.1 limits we ride against

| Limit | Value | Notes |
|---|---|---|
| Max single `SendMessageToConnection` | **512 KiB** | Safe for join-sync bulk messages. |
| Unreliable effective MTU before fragmentation | **~1200 bytes** | **Risk:** GNS *will* fragment larger unreliable messages, but any fragment loss drops the whole message silently. |
| Default per-connection send rate (auto-tuned) | ~256 KB/s – 2 MB/s | Exceeding queues inside GNS → growing latency that manifests as "NPCs teleport when caught up." |
| Reliable ordering | Ordered within lane | We use the default single-lane — fine for current traffic. |

### 12.2 Current budget (host → 1 peer, ≤300 load units)

```
Base period:     33 ms  (30 Hz)   — xrr_ai_broadcast.cpp:242
Mid tier:        50 ms  (20 Hz)   — 300 < load ≤ 600
Heavy:           66 ms  (15 Hz)   — load > 600  (load = npc × peers)
NET_Latency:     50 ms             — xrServer.h:25 (peer interpolation lag)
NET deque max:   6 entries         — xrr_net_rpc.cpp:16
```

30 Hz base matches `psNET_ServerUpdate = 30` from vanilla 2003 MP (`NET_Server.cpp:24`). Not a current-network constraint.

### 12.3 Proposed bump (do after direction fix lands & is stable)

| | Current | Proposed |
|---|---|---|
| Base period (load ≤ 300) | 33 ms / 30 Hz | **16 ms / 60 Hz** |
| Mid tier (300–600) | 50 ms / 20 Hz | **25 ms / 40 Hz** |
| Heavy (600+) | 66 ms / 15 Hz | **33 ms / 30 Hz** |
| `NET_DEQUE_MAX` | 6 | **8** (keep ≥ 2× `NET_Latency` of history) |
| `NET_Latency` | 50 ms | **keep** (try 33 ms on LAN only) |

**Wins:** smoother mirror interpolation (60 Hz = 7.5 cm steps at sprint speed vs 15 cm at 30 Hz); faster mental-state propagation (16 ms vs 33 ms); heartbeat staleness halved.

**Cost:** none on modern links. Per-tick packet size actually shrinks slightly (fewer NPCs cross POS/YAW thresholds in 16 ms than in 33 ms).

### 12.4 Open risks (orthogonal to the tick rate decision)

1. **Unreliable fragmentation trap (Priority: high).**
   `ALIFE_NPC_STATE_BULK` is unreliable (`xrr_ai_broadcast.cpp:319`). Per-NPC worst case with all masks set is ~45 B. At ~25 NPCs in view, we cross GNS's 1200 B unreliable MTU and the packet fragments. Any fragment loss drops the full tick for *all* NPCs in it, not just one.
   **Fix (future):** split the bulk at ~25 entries per packet. Send multiple smaller unreliable packets per tick rather than one big one. Cheap change in the broadcast loop — just close the writer every N entries and emit.

2. **`server_tick` ordering not checked on peer (Priority: medium).**
   Bulk packet includes `server_tick` header (`xrr_ai_broadcast.cpp:283`) but the RPC handler at `xrr_net_rpc.cpp:524-620` reads it as `[[maybe_unused]]` and never compares. Two unreliable packets can arrive out of order; a stale tick N arriving after N+1 currently *overwrites* newer state with older.
   **Fix (future):** on peer, track last seen `server_tick` per host; drop packets whose tick is older. Small per-receive check; doesn't affect wire format.

3. **Rate-limit blind spots (Priority: low).**
   GNS connection-state callback `k_ESteamNetworkingConnectionState_ProblemDetectedLocally` isn't currently logged. If we saturate outbound, the only symptom is "laggy feel" with no diagnostic. Add a one-line log in the status callback.

4. **Per-peer scaling (Priority: medium, becomes high at 4+ peers).**
   Bulk broadcast is `send_rpc_all_unreliable` — O(peers) serialize + send. At 4 peers × 40 NPCs × 60 Hz = ~440 KB/s aggregate uplink per level. Not problematic on fiber, but close to GNS's default `SendRateMin` per connection if peer is on slow upstream. Consider per-peer relevance culling (only stream NPCs within X meters of each peer's actor) before scaling beyond 2 peers.

### 12.5 Cross-reference

- Vanilla tunables: `console_commands_mp.cpp:2168` (`net_cl_update_rate` 20–100 default 30), `console_commands_mp.cpp:2171` (`net_sv_update_rate` 1–100 default 30).
- Defaults: `NET_Client.cpp:272` (`psNET_ClientUpdate = 30`), `NET_Server.cpp:24` (`psNET_ServerUpdate = 30`).
- GNS version pin: `xrr_gns_version.h` (`XRR_GNS_VERSION "1.4.1"`).

---

## 13. Animation Layers — the Deeper Architecture (2026-04-23)

Live testing revealed two animation-sync failure modes that cannot be patched by adding more bits to the state snapshot: weapons teleport into NPC hands without a draw animation, and idle NPCs never play the characteristic "scratch head / check watch / stretch" variety that host-side stalkers exhibit. This section documents why, and how v2 should fix it.

### 13.1 Three Layers the Host Uses to Drive NPC Animation

The stalker animation manager (`CStalkerAnimationManager::update_impl()` at [stalker_animation_manager_update.cpp:220-243](../src/xrGame/stalker_animation_manager_update.cpp#L220-L243)) drives four animation tracks (`global`, `head`, `torso`, `legs`, `script`) from three independent layers:

**Layer 1 — Base pose loop** (`play_torso`, `play_legs`, `play_head`)
Selects which idle/walk/run loop to play from (`body_state`, `mental_state`, `movement_type`, `slot`, `strapped`). Implemented in `assign_torso_animation` / `assign_legs_animation`. Output: continuous looping pose animation.

**Layer 2 — Planner-driven torso branches** (inside `assign_torso_animation` at [stalker_animation_torso.cpp:150-157](../src/xrGame/stalker_animation_torso.cpp#L150-L157)):

```cpp
case ObjectHandlerSpace::eWorldOperatorStrapping:
    return (animation_stand[11].A[0]);
case ObjectHandlerSpace::eWorldOperatorUnstrapping:
    return (animation_stand[12].A[0]);
case ObjectHandlerSpace::eWorldOperatorStrapping2Idle:
    return (animation_stand[11].A[1]);
case ObjectHandlerSpace::eWorldOperatorUnstrapping2Idle:
    return (animation_stand[12].A[1]);
// + eWorldOperatorFire1/2, eWorldOperatorAim1/2, eWorldOperatorAimingReady1/2,
//   eWorldOperatorQueueWait1/2 — all key off planner().current_action_state_id()
```

The selector reads `stalker.CObjectHandler::planner().current_action_state_id()` — the *ObjectHandler action planner's* current operator. On mirrors the planner never ticks, so this state never leaves its default; every Layer-2 case is unreachable; the selector falls through to the Layer-1 base pose. **This is why the weapon appears in the hand with no draw animation — the unstrap torso motion is not selected.**

**Layer 3 — Script animation queue** (`play_script` via `m_script_animations` deque at [stalker_animation_manager.h:37](../src/xrGame/stalker_animation_manager.h#L37))
Populated from Lua — `xr_idle` / `xr_meet` / `xr_wounded` / `smart_terrain` schemes call `npc:play_cycle("...")`, `npc:add_animation()` etc., pushing `CStalkerAnimationScript` entries. `play_script()` pops and plays them. These carry the "scratch head, check watch, stretch, sit by fire, wave hi" variety.

Mirror NPCs have all of these schemes disabled (they're scheduled per-NPC and we explicitly skip that scheduling path). The deque stays empty; `play_script()` short-circuits; the mirror looks static. **This is why idle mirrors never do the misc gestures.**

### 13.2 Why State-Snapshot Sync Cannot Close Layers 2 and 3

State-snapshot sync works for Layer 1 because (`body_state`, `mental_state`, `movement_type`, `slot`, `strapped`) are level-triggered, blended continuously, and survive sampling — whatever the host has is what we want the peer to have.

Layers 2 and 3 are **edge-triggered**:

- Layer 2: `eWorldOperatorUnstrapping` is transient — the planner enters it for the duration of the unstrap animation, then leaves. At 30 Hz sampling we may catch it (the unstrap motion is ~500 ms) but at heavier loads we can step over it entirely. Worse: the planner state is *the command itself*, not a consequence. Re-deriving it on the peer requires running the planner — which is the whole thing we're trying to avoid.
- Layer 3: the script-queue push is a one-shot event. "Scratch head for 1.2 s" happens because a Lua scheme decided to push it. Sampling the deque won't tell us what to push — by the time we see it, the animation has already started.

Both layers need **command replication**: propagate the *event that causes the animation* instead of the post-decision state.

### 13.3 MotionID Is Not Portable

An obvious-looking alternative — "just broadcast the MotionID the host is currently playing" — was tried and rejected. From [xrr_net_rpc.cpp:633-636](../src/xrGame/xrRazom/net/xrr_net_rpc.cpp#L633-L636):

> `AI_ANIM (legs_anim / torso_anim) fields are decoded above for delta tracking but NOT applied via PlayCycle: MotionID.val is an engine-instance-local index and crashes with _Xrange when played on the peer's separately-loaded skeleton.`

MotionID is an index into the runtime motion table of a specific `IKinematicsAnimated` instance. Host and peer each load the same OMF, but nothing guarantees identical numeric indices — and peer-side `PlayCycle(47)` against a table whose entry 47 is different data (or doesn't exist) throws `_Xrange`.

**Stable alternative addressing scheme.** The engine already addresses every torso/legs animation by a tuple of small integers:

```
m_part_animations.A[ body_state ].m_torso.A[ slot ].A[ category ].A[ variant ]
                    ^ u8 (5)              ^ u8   ^ u8            ^ u8
```

Five `u8` indices uniquely name any base-or-Layer-2 animation, independent of MotionID. Both peers load the same animation_list.ltx → both index the same animation. **5 bytes per animation command**, portable.

For Layer 3 (script animations), the trigger is already a string name on the Lua side (`"idle_strapped_1"`). Intern each unique name in a host-managed dictionary; broadcast a `u16` dictionary-index on each new `play_cycle`. Peer keeps an equal dictionary via a rare "dictionary-add" reliable message.

### 13.4 Command-Replication vs State-Replication — Where Each Fits

| Signal | Kind | Strategy | Sync status |
|---|---|---|---|
| Position, yaw, aim | Continuous, lerpable | State snapshot, 30 Hz unreliable | Shipped |
| `body_state`, `mental_state`, `movement_type` | Continuous, engine blends | State snapshot (1 byte bitmask) | Shipped |
| Strapped (weapon on back) | Continuous (bool sticks until next transition) | State snapshot + do-not-clobber guard in `weapon_bones` | Shipped |
| Health | Continuous | State snapshot | Shipped |
| Alive / dead | Edge (one shot, irreversible) | Explicit `AI_DEAD` / `ENTITY_RELEASED` | Shipped |
| **Planner action state** (unstrap, aim, fire) | Edge, triggers Layer 2 torso anim | **Command replication** — new signal | **Shipped** |
| **Script `play_cycle` calls** | Edge, triggers Layer 3 anim | **Command replication** — `ALIFE_NPC_SCRIPT_ANIM` message | **Shipped** |
| **Script `clear_animations` call** | Edge, clears Layer 3 queue | **Command replication** — `flags=0xFF` sentinel | **Shipped** |
| Per-shot muzzle/tracer | Edge, one-shot visual | Command replication (`WEAPON_FIRED` event) | Phase F |

### 13.5 Implementation Status — All Three Layers Shipped

**Layer 1 (base pose)** — Shipped. State-snapshot sync via `body_state_flags + active_slot + velocity_tier` → `derive_state_from_flags` in `xrr_net_client.script`.

**Layer 2 (planner-driven torso animations)** — Shipped (2026-04-23). Implemented via `AI_PLANNER_STATE = 0x0080` mask bit broadcasting `current_action_state_id()`. Peer stores in `m_mirror_planner_state` and `unknown_object_animation()` reads via accessor. Verified: draw/holster/aim/fire animations replicate correctly.

**Layer 3 (script-queue animations)** — Shipped (2026-04-23). Implemented via existing `ALIFE_NPC_SCRIPT_ANIM = 0x1E` message with `flags` field extended to support `0xFF` sentinel for "clear all". Host intercepts `play_cycle` / `add_animation` Lua bindings and `clear_animations()` C++ call. Peer replays commands on mirror NPCs. Verified: idle gestures (scratch, check watch, stretch) sync correctly; clear event stops looping animation when host NPC state changes.

**Explicit non-goal.** Do NOT replicate MotionID directly, do NOT run the action planner on peers, do NOT wake `Remote()` mirrors. All three have been tried or analysed and rejected.

### 13.6 Why the Host-Side Animation Catches Up "After a Delay"

A separate effect, noted during the same test: after a state flip (FREE → DANGER), the peer shows the weapon appear in the hand *immediately*, then the stalker's torso animation transitions to the combat stance ~300 ms later.

The 300 ms is **not a network delay**. It is the engine's own animation blend time, running on the peer. The engine always blends from the previous motion to the next over a short interval; the host shows the same 300 ms blend. The reason it looks wrong on the peer is that the weapon-in-hand state transitioned instantly (`strapped_mode` is a render flag, not a blended animation) while the torso is blending away from its previous pose normally.

Fixing this is automatic once v2 Layer 2 ships: the unstrap torso motion will play during the same window, so the body is reaching for the weapon while the weapon transitions from back to hand — matching host-side visuals.

### 13.7 Cross-reference

- Layer 1 / base pose: [stalker_animation_torso.cpp:78-106](../src/xrGame/stalker_animation_torso.cpp#L78-L106) (`no_object_animation`)
- Layer 2 / planner branches: [stalker_animation_torso.cpp:108-158](../src/xrGame/stalker_animation_torso.cpp#L108-L158) (`unknown_object_animation` and `weapon_animation` call-sites reference `planner().current_action_state_id()`)
- Layer 3 / script queue: [stalker_animation_manager.h:37](../src/xrGame/stalker_animation_manager.h#L37), [stalker_animation_manager_update.cpp:67-108](../src/xrGame/stalker_animation_manager_update.cpp#L67-L108)
- MotionID portability comment: [xrr_net_rpc.cpp:633-636](../src/xrGame/xrRazom/net/xrr_net_rpc.cpp#L633-L636)
- Mirror block where v2 overrides will be applied: [ai_stalker.cpp:1074-1114](../src/xrGame/ai/stalker/ai_stalker.cpp#L1074-L1114)
