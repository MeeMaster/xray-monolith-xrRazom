# Engine-driven stalker mirror sync — implementation brief

Audience: junior-mid engineer or external LLM. Implements across 2–3 small reviewable slices.

## Headline finding before scope

**Stalker mirrors already bypass `brain().update()` and `movement().update()`.** The early return at [src/xrGame/ai/stalker/ai_stalker.cpp:1366-1377](src/xrGame/ai/stalker/ai_stalker.cpp#L1366-L1377) (inside `shedule_Update`) short-circuits the entire AI think path; mirrors only run `UpdateInventoryOwner` and the per-frame `UpdateCL`. Inside `UpdateCL`, `force_sync_anim_state()` ([stalker_movement_manager_base_inline.h:75-85](src/xrGame/stalker_movement_manager_base_inline.h#L75-L85)) flushes `m_target → m_current` for `movement_type` / `body_state` / `mental_state` without calling `movement().update()` (which would trigger path-planning over data the mirror does not have).

That means the **monster jump refactor template does NOT translate one-to-one to stalkers.** Monsters needed engine surgery (`mirror_jump`, `mirror_rotation_jump`, mirror-entry seed fields, mirror short-circuits in `CControlJump::activate()` / `grounding()` / `update_frame()`) because their custom controls (`CControlJump`, `CControlRotationJump`, `CControlPsyHit`) captured `eControlAnimation` and held it across ticks — and our custom 6-phase FSM fought the engine for that slot. Stalkers have no analogous control-com FSM: `CStalkerAnimationManager` reads `movement().body_state()` / `movement_type()` / `mental_state()` / weapon / `m_head.current.yaw|pitch` / `m_mirror_planner_state` / `m_mirror_airborne` and re-selects every tick. We already feed it those inputs from [xrr_mirror_apply.cpp::apply_stalker_flags](src/xrGame/xrRazom/mirror/xrr_mirror_apply.cpp#L251-L294). **Stalker mirrors are already engine-driven.**

What's left is therefore tactical bandwidth/edge cleanup, not architectural refactor. Three slices below.

---

## Task

Trim the stalker side of `ALIFE_NPC_STATE_BULK` to remove fields that duplicate work already performed by edge-triggered engine paths or by `apply_firing_state()`. Promote `AI_PLANNER_STATE` (currently polled, sent on every change at the broadcast cadence) to a reliable edge message so the Layer 2 torso animation override at [xrr_mirror_apply.cpp:559-565](src/xrGame/xrRazom/mirror/xrr_mirror_apply.cpp#L559-L565) is driven by engine action transitions instead of by the bulk tick. Net: smaller wire format on the hot path, faster torso-anim response, and fewer redundant `CWeapon::SwitchState()` calls on mirrors. The architectural pattern stays unchanged — the goal is to surface the fact that vanilla stalker animation already runs on mirrors, by stripping the redundant overrides.

---

## Files to change

### Slice 1 — Drop redundant `AI_WEAPON_STATE` field (apply_firing_state already covers it)

| File | Anchor | Change |
| --- | --- | --- |
| [src/xrGame/xrRazom/net/xrr_net_rpc.h:368-391](src/xrGame/xrRazom/net/xrr_net_rpc.h#L368-L391) | `enum AiStateMask` | Mark `AI_WEAPON_STATE = 0x0100` as **deprecated** — keep the bit reserved (don't reuse the slot in case of mid-version peers), drop the writer/reader. Add comment "deprecated — apply_firing_state drives weapon state from FLAG_FIRING/FLAG_RELOAD edges". |
| [src/xrGame/xrRazom/ai/xrr_ai_broadcast.cpp:267-269, 286-290](src/xrGame/xrRazom/ai/xrr_ai_broadcast.cpp#L267-L290) | `AiEntityState::weapon_state/weapon_substate`, `extract_stalker_state` | Remove fields and the `CWeapon::GetState() / GetReloadState()` reads. |
| [src/xrGame/xrRazom/ai/xrr_ai_broadcast.cpp:449-451](src/xrGame/xrRazom/ai/xrr_ai_broadcast.cpp#L449-L451) | `compute_delta_mask` | Drop the `AI_WEAPON_STATE` delta branch. |
| [src/xrGame/xrRazom/ai/xrr_ai_broadcast.cpp:486-490](src/xrGame/xrRazom/ai/xrr_ai_broadcast.cpp#L486-L490) | `write_state_wire` | Drop the `(mask & AI_WEAPON_STATE)` write block. |
| [src/xrGame/xrRazom/ai/xrr_ai_broadcast.h:38-39](src/xrGame/xrRazom/ai/xrr_ai_broadcast.h#L38-L39) | `AiSentState` | Remove `weapon_state` + `weapon_substate` fields. |
| [src/xrGame/xrRazom/ai/xrr_ai_broadcast.cpp:497-512](src/xrGame/xrRazom/ai/xrr_ai_broadcast.cpp#L497-L512) | `update_cache` | Drop the weapon_state copies. |
| [src/xrGame/xrRazom/mirror/xrr_mirror_apply.cpp:570-584](src/xrGame/xrRazom/mirror/xrr_mirror_apply.cpp#L570-L584) | `apply_weapon_state_sync` | Delete the function. |
| [src/xrGame/xrRazom/mirror/xrr_mirror_apply.cpp:619, 663-665](src/xrGame/xrRazom/mirror/xrr_mirror_apply.cpp#L619) | bulk reader + apply call site | Remove `weapon_state` / `weapon_substate` locals + the `(mask & AI_WEAPON_STATE)` reader block + the `apply_weapon_state_sync` call. |

Wire format after this slice: `AI_WEAPON_STATE` bit is never set; readers tolerant of it for one or two builds. After two releases, the enum entry can be deleted entirely.

### Slice 2 — `AI_PLANNER_STATE` → reliable edge message (`STALKER_PLANNER_EDGE`)

Pattern is the monster jump template: rising-edge detection in `write_entity`, reliable `send_rpc_all`, dedicated handler that calls `set_mirror_planner_state` on the mirror's animation manager.

| File | Anchor | Change |
| --- | --- | --- |
| [src/xrGame/xrRazom/net/xrr_net_rpc.h:348](src/xrGame/xrRazom/net/xrr_net_rpc.h#L348) | end of `enum class XrrMsgType` | Add `STALKER_PLANNER_EDGE = 0x7D` after `MONSTER_PSY_HIT_END = 0x7C`. Document payload: `u16 host_id, u8 planner_state`. |
| [src/xrGame/xrRazom/net/xrr_net_rpc.h:368-391](src/xrGame/xrRazom/net/xrr_net_rpc.h#L368-L391) | `enum AiStateMask` | Mark `AI_PLANNER_STATE = 0x0080` deprecated; keep reserved. |
| [src/xrGame/xrRazom/ai/xrr_ai_broadcast.cpp:586-641](src/xrGame/xrRazom/xrRazom/ai/xrr_ai_broadcast.cpp#L586-L641) | `write_entity` rising-edge block | After the existing `MONSTER_ROTATION_JUMP_BEGIN` edge block, add a stalker-only edge:<br>`if (is_stalker && cur.planner_state != prev.planner_state && cur.planner_state != u8(-1))` → write `XrrWriter w; w.w_u16(u16(host_id)); w.w_u8(cur.planner_state); send_rpc_all(STALKER_PLANNER_EDGE, w.buf);` |
| [src/xrGame/xrRazom/ai/xrr_ai_broadcast.cpp:447-448](src/xrGame/xrRazom/xrRazom/ai/xrr_ai_broadcast.cpp#L447-L448), [438](src/xrGame/xrRazom/xrRazom/ai/xrr_ai_broadcast.cpp#L438), [484-485](src/xrGame/xrRazom/xrRazom/ai/xrr_ai_broadcast.cpp#L484-L485), [655](src/xrGame/xrRazom/xrRazom/ai/xrr_ai_broadcast.cpp#L655) | bulk delta path | Drop `AI_PLANNER_STATE` from `compute_delta_mask`, `write_state_wire`, and the heartbeat fallback. Keep the field in `AiSentState` (used for edge dedup). |
| [src/xrGame/xrRazom/mirror/xrr_mirror_apply.cpp:559-565](src/xrGame/xrRazom/mirror/xrr_mirror_apply.cpp#L559-L565), [618, 660-661](src/xrGame/xrRazom/mirror/xrr_mirror_apply.cpp#L618) | `apply_planner_state` + bulk reader | Delete `apply_planner_state` and the `(mask & AI_PLANNER_STATE)` reader + call site. Add new free function `xrr_handle_stalker_planner_edge(XrrReader&)` modelled on `xrr_handle_monster_rotation_jump_begin` ([xrr_mirror_apply.cpp:861-876](src/xrGame/xrRazom/mirror/xrr_mirror_apply.cpp#L861-L876)): resolve `client_id`, find `CAI_Stalker* st`, call `st->animation().set_mirror_planner_state(u32 state)`. |
| [src/xrGame/xrRazom/net/xrr_net_rpc.cpp:33-39, 503-528](src/xrGame/xrRazom/net/xrr_net_rpc.cpp#L33-L39) | extern decl + dispatch_typed switch | Add `void xrr_handle_stalker_planner_edge(XrrReader&);` extern decl and `case XrrMsgType::STALKER_PLANNER_EDGE: xrr_handle_stalker_planner_edge(rd); break;` in `dispatch_typed`. If `XRR_RPC_STATS` is ever flipped on, also add `case XrrMsgType::STALKER_PLANNER_EDGE: return "ST_PLAN";` at [xrr_net_rpc.cpp:166-172](src/xrGame/xrRazom/net/xrr_net_rpc.cpp#L166-L172). |

Note: edge dedup. The existing `AiSentState::planner_state` cache field becomes the rising-edge guard — only send when `cur.planner_state != prev.planner_state`. Initial transmission for a freshly-mirrored NPC happens via the join-time `entry.planner_state` setup at [xrr_mirror_spawn.cpp:271-274](src/xrGame/xrRazom/mirror/xrr_mirror_spawn.cpp#L271-L274) (unchanged).

### Slice 4 — Target-entity-driven aim (`AI_AIM_TARGET` + per-frame mirror sight)

**Goal**: when host is in an *object-typed* sight action (`eSightTypeObject` / `eSightTypeFireObject`), send the target's host id once on change; mirror computes its own aim yaw/pitch each frame from the target's *live* peer-side position via `CSightManager::SetPointLookAngles`, writing to `m_head.current.yaw|pitch` exactly where the wire-angle path already writes. Falls back to the current angle-channel (`AI_AIM` torso_yaw/torso_pitch) when host's sight is position/cover/search-typed or the target host_id can't be resolved on peer.

Wire saving is the small win (2 bytes on change vs 8 bytes per `AI_AIM` tick); the real win is **per-frame target tracking smoothness** — a stalker shooting at a strafing player has its mirror gun track the player's actual peer-side position each frame instead of a 16–100 ms-stale sample of the host's `m_head.current`.

#### Wire format

| Mask bit | Payload | When set |
| --- | --- | --- |
| `AI_AIM_TARGET = 0x8000` | `u16 target_host_id` (sentinel `0xFFFF` = clear) | Sent only on edge: target changed since last cache snapshot, OR cleared (object-sight → non-object sight). Otherwise field stays at last received state on the mirror. |

`0x8000` is the next free bit after `PLAYER_PHYS = 0x4000` ([xrr_net_rpc.h:388-390](src/xrGame/xrRazom/net/xrr_net_rpc.h#L388-L390)). No new `XrrMsgType` — this rides on the existing `ALIFE_NPC_STATE_BULK` payload.

`AI_AIM` (the torso_yaw/torso_pitch path) remains live and is **the fallback channel**. Mirror prefers target-driven aim when its cached `aim_target_host_id != 0xFFFF` and the host id resolves locally; otherwise it falls back to wire angles.

#### Slice 4 — files to change

##### Host-side: extract + send target id on edge

| File | Anchor | Change |
| --- | --- | --- |
| [xrr_ai_broadcast.cpp top of file](src/xrGame/xrRazom/ai/xrr_ai_broadcast.cpp) | new include block | Add `#include "sight_manager.h"` and `#include "sight_control_action.h"`. |
| [xrr_ai_broadcast.cpp:256-272](src/xrGame/xrRazom/ai/xrr_ai_broadcast.cpp#L256-L272) | `struct AiEntityState` | Add `u16 aim_target_host_id { 0xFFFF };`. |
| [xrr_ai_broadcast.cpp:275-332](src/xrGame/xrRazom/ai/xrr_ai_broadcast.cpp#L275-L332) | `extract_stalker_state` after `torso_pitch` write | Sight extract block (see template below). |
| [xrr_ai_broadcast.h:32](src/xrGame/xrRazom/ai/xrr_ai_broadcast.h#L32) | `struct AiSentState` | Add `u16 aim_target_host_id { 0xFFFF };` for edge dedup. |
| [xrr_ai_broadcast.cpp:419-453](src/xrGame/xrRazom/ai/xrr_ai_broadcast.cpp#L419-L453) | `compute_delta_mask` | Set `AI_AIM_TARGET` bit for stalkers when this is a new entity OR `cur.aim_target_host_id` differs from the cached value. |
| [xrr_ai_broadcast.cpp:458-493](src/xrGame/xrRazom/ai/xrr_ai_broadcast.cpp#L458-L493) | `write_state_wire` end | When `AI_AIM_TARGET` bit is set, write `cur.aim_target_host_id` (u16). |
| [xrr_ai_broadcast.cpp:497-512](src/xrGame/xrRazom/ai/xrr_ai_broadcast.cpp#L497-L512) | `update_cache` | Copy `prev.aim_target_host_id = cur.aim_target_host_id`. |

##### Peer-side: cache target, resolve, compute angles per frame

The mirror needs persistent per-mirror state for the current target id. The cleanest home: a field on `CStalkerAnimationManager` similar to `m_mirror_planner_state` / `m_mirror_airborne` already there ([stalker_animation_manager.h:87-90](src/xrGame/stalker_animation_manager.h#L87-L90)) — but the value drives orientation, not animation selection. Better home: store on the mirror map's per-mirror data, or on `CAI_Stalker` directly as a new `u16 m_xrr_aim_target_host_id` field (mirrors only — vanilla stalkers ignore it). Choose whichever fits the codebase's existing pattern for mirror-only state; both `xrr_turn_sync` (on `CBaseMonster`, [base_monster.h](src/xrGame/ai/monsters/basemonster/base_monster.h)) and `m_mirror_planner_state` (on `CStalkerAnimationManager`) are precedents. Recommended: `CAI_Stalker::m_xrr_aim_target_host_id` because the new field is consumed in `UpdateCL` where the existing mirror-handling code lives.

| File | Anchor | Change |
| --- | --- | --- |
| [ai_stalker.h](src/xrGame/ai/stalker/ai_stalker.h) | private member section | Add `u16 m_xrr_aim_target_host_id { 0xFFFF };` with comment "xrRazom: mirror-only — host id of CSightAction target object; 0xFFFF = clear, fall back to NET_Last.o_torso." |
| [ai_stalker.cpp](src/xrGame/ai/stalker/ai_stalker.cpp) | ctor / `reinit()` | Initialize `m_xrr_aim_target_host_id = 0xFFFF`. |
| [xrr_mirror_apply.cpp:604-620](src/xrGame/xrRazom/mirror/xrr_mirror_apply.cpp#L604-L620) | bulk reader | Read u16 into local when `AI_AIM_TARGET` bit set. Place AFTER `AI_INVULN` block — matches writer order. |
| [xrr_mirror_apply.cpp ~ after invuln apply](src/xrGame/xrRazom/mirror/xrr_mirror_apply.cpp#L672) | apply block | When bit set + entity is `CAI_Stalker* st`, write `st->m_xrr_aim_target_host_id`. |
| [ai_stalker.cpp:1120-1130](src/xrGame/ai/stalker/ai_stalker.cpp#L1120-L1130) | mirror `UpdateCL` after wire-angle writes | If target id non-sentinel, resolve via helper below and overwrite `m_head.current/target.yaw/pitch` from `SetPointLookAngles`. Body yaw untouched. |

##### ID resolution helper

Player dummies are NOT in `mgr->mirrors()` ([xrr_mirror_spawn.cpp:98-108](src/xrGame/xrRazom/mirror/xrr_mirror_spawn.cpp#L98-L108)). They live in `m_dummies` ([xrr_net_manager.h:291-294](src/xrGame/xrRazom/net/xrr_net_manager.h#L291-L294)), which currently exposes lookups by netid but NOT by host_id directly. Need one of:

1. **Recommended — add a host_id → client_id helper on `m_dummies`**. The registry tracks netid_to_host + netid_to_client; add a small reverse index for host_id → client_id (one `unordered_map<u32, u16>` populated alongside `register_player_dummy` / `release_player_dummy`).
2. **Or — iterate**: scan `player_dummy_host_ids()` and `player_dummy_netid_to_client()` to find the match. Acceptable for the few-peers case; ugly for 4+ peers per tick.

Helper signature in `xrr_engine_bridge.h` or a new resolver in `xrr_mirror_apply.cpp`:

```cpp
// Tries: NPC mirror registry → player dummy registry → identity (Level().Objects.net_Find).
// Returns nullptr if none resolves. Used by mirror-side aim target lookup.
static CObject* resolve_npc_host_id_for_aim(u16 host_id);
```

Implementation sketch:

```cpp
static CObject* resolve_npc_host_id_for_aim(u16 host_id)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !g_pGameLevel) return nullptr;

    // NPC mirror first
    u16 cid = mgr->mirrors().client_id(host_id);
    if (cid != u16(-1))
        return Level().Objects.net_Find(cid);

    // Player dummy second — needs the new host_id → client_id lookup
    cid = mgr->player_dummy_client_id_from_host(host_id);
    if (cid != u16(-1))
        return Level().Objects.net_Find(cid);

    // Identity fallback (rare — covers cases where host id matches a peer
    // alife entry directly, e.g. all.spawn-resident squad NPC the host
    // didn't runtime-spawn).
    return Level().Objects.net_Find(host_id);
}
```

#### Template to follow (host extract)

Copy this from `extract_stalker_state` ([xrr_ai_broadcast.cpp:275-332](src/xrGame/xrRazom/ai/xrr_ai_broadcast.cpp#L275-L332)) — drop in after the existing `torso_pitch` write at line 312:

```cpp
// Aim-target extract: when host is tracking a specific entity, ship the
// target's host id so the mirror can angle-track it per frame via
// SetPointLookAngles.  Falls through to the NET_Last.o_torso path otherwise.
//
// Scripted NPCs skip (peer can't replay scripted aim semantics).
if (!out.scripted)
{
    const CSightControlAction& sa = s->sight().current_action();
    const SightManager::ESightType st = sa.sight_type();
    if (st == SightManager::eSightTypeObject
        || st == SightManager::eSightTypeFireObject)
    {
        // sa.object() returns const CGameObject& — safe to read here, the
        // sight type gate guarantees the object pointer is non-null (the
        // engine never sets eSightTypeObject without a valid object_to_look).
        out.aim_target_host_id = u16(sa.object().ID());
    }
    // else: leave at 0xFFFF — peer falls back to wire angles.
}
```

#### Mirror per-frame application

Drop into [ai_stalker.cpp:1120-1130](src/xrGame/ai/stalker/ai_stalker.cpp#L1120-L1130), immediately after the existing wire-angle writes:

```cpp
// xrRazom: when host's sight is locked to an entity, override the
// wire-angle pitch/yaw with per-frame target-tracking angles.  Target
// position is real-time on peer (actor / proxy / mirror NPC NET update),
// so the mirror gun tracks the actual on-screen target smoothly between
// host-side sample windows.
if (m_xrr_aim_target_host_id != 0xFFFF)
{
    if (CObject* target_obj = resolve_npc_host_id_for_aim(m_xrr_aim_target_host_id))
    {
        Fvector look_pos;
        target_obj->Center(look_pos);                 // body center for non-actors
        float yaw, pitch;
        sight().SetPointLookAngles(eye_matrix.c, yaw, pitch, look_pos,
                                    smart_cast<CGameObject*>(target_obj));
        movement().m_head.current.yaw   = yaw;
        movement().m_head.target.yaw    = yaw;
        movement().m_head.current.pitch = pitch;
        movement().m_head.target.pitch  = pitch;
    }
    // If resolve fails (target offline or not yet mirrored), the wire-angle
    // writes above stand — no flicker, just one extra cycle of stale aim.
}
```

#### Acceptance criteria additions

- A hostile stalker shooting at the local actor: mirror's gun aim tracks per frame, no perceptible 16–100 ms staircase as the actor strafes.
- When the stalker breaks engagement and goes into search (`eSightTypeSearch`), the mirror immediately drops back to wire-angle aim (target id sent as `0xFFFF`).
- A multi-NPC firefight: each mirror aims at *its* host's tracked target, not a shared one — confirms ID resolution doesn't cross-talk.
- 3+ player session: a hostile NPC tracking peer A while peer B watches — peer B's mirror of that NPC aims at peer B's *local player_dummy of peer A*, not at peer A's own actor.
- Friendly NPC follower switching between watching the actor and watching threats: mirror aim flips between targets cleanly.
- No assertion failures from `sa.object()` when sight is non-object-typed (the host extract gate guarantees this).

#### Risks / failure modes

- **Target host id resolves to nullptr on peer** — non-fatal, falls back to wire angles. Log once per (host_id, mirror) at WARN level to surface mapping gaps without spam.
- **Edge dedup misses on weapon-handler re-issue** — `CSightManager` may call `setup()` repeatedly with the same target; this still produces the same `current_action().object().ID()` so `aim_target_host_id` stays stable and no spurious edges fire.
- **`SetPointLookAngles` requires `eye_matrix` to be valid** — confirmed valid in the mirror's `UpdateCL` (driven by inherited::UpdateCL which runs first); the existing wire-angle writes execute in the same path so the constraint is already satisfied.
- **Target moves through a wall** — `aim_target` in `SetPointLookAngles` does a basic LoS check; mirror may converge on the corner. Acceptable: matches what host would do.
- **Body yaw vs head yaw conflict** — body_yaw still comes from `NET_Last.o_model` so the mirror's torso/body rotation stays under host control; only head/aim is overridden. This matches the existing split between `m_body` (body-driven anim) and `m_head` (sight-driven aim).
- **scripted NPCs with combat anims** — the host extract gates on `!out.scripted`, so a script-anim NPC's aim stays under wire-angle control. If a script anim has its own pitch/yaw built into the cycle, that wins via the standard mirror animation pipeline.

### Slice 3 — Strip the loud debug traces enabled mid-flight

These were enabled during the monster locomotion debugging in commit 9c52e88c and are still on. Once stalker side is verified, flip them off (don't delete the wiring — the developer reuses these channels).

| File | Anchor | Change |
| --- | --- | --- |
| [src/xrGame/xrRazom/ai/xrr_ai_broadcast.cpp:43](src/xrGame/xrRazom/ai/xrr_ai_broadcast.cpp#L43) | `XRR_TRACE_MONSTER_LOCO` | Flip `true` → `false`. |
| [src/xrGame/xrRazom/mirror/xrr_mirror_apply.cpp:13](src/xrGame/xrRazom/mirror/xrr_mirror_apply.cpp#L13) | `XRR_TRACE_MONSTER_APPLY` | Flip `true` → `false`. |

---

## Template to follow

Copy this **edge-send pattern** from the existing `MONSTER_ROTATION_JUMP_BEGIN` rising-edge in [xrr_ai_broadcast.cpp:619-641](src/xrGame/xrRazom/ai/xrr_ai_broadcast.cpp#L619-L641):

```cpp
// xrr_action == eControlRotationJump rising-edge: ship side + flags so
// peer activates vanilla CControlRotationJump on the mirror.
if (!is_stalker)
{
    CBaseMonster* bm = smart_cast<CBaseMonster*>(mon);
    const u8 act_now = bm ? bm->xrr_action : u8(0);
    if (act_now == ControlCom::eControlRotationJump
        && prev.last_xrr_action != ControlCom::eControlRotationJump)
    {
        auto* jc_rot = bm->com_man().get_rotation_jump_control();
        if (jc_rot && XrrNetManager::get())
        {
            const u32 jf = jc_rot->setup_data().flags.flags;
            u8 flags = 0;
            if (bm->xrr_rotation_right)                              flags |= 0x01;
            if (jf & SControlRotationJumpData::eStopAtOnce)          flags |= 0x02;
            if (jf & SControlRotationJumpData::eRotateOnce)          flags |= 0x04;
            XrrWriter rw;
            rw.w_u16(u16(host_id));
            rw.w_u8(flags);
            XrrNetManager::get()->send_rpc_all(XrrMsgType::MONSTER_ROTATION_JUMP_BEGIN, rw.buf);
        }
    }
    prev.last_xrr_action = act_now;
}
```

Adapted for stalker planner-state edge:

```cpp
// Stalker planner-state rising-edge: torso anim override reads
// m_mirror_planner_state in CStalkerAnimationManager.  Edge-trigger only —
// polled-on-every-tick AI_PLANNER_STATE replaced by this reliable message.
if (is_stalker
    && cur.planner_state != prev.planner_state
    && cur.planner_state != u8(-1))
{
    if (XrrNetManager::get())
    {
        XrrWriter pw;
        pw.w_u16(u16(host_id));
        pw.w_u8(cur.planner_state);
        XrrNetManager::get()->send_rpc_all(
            XrrMsgType::STALKER_PLANNER_EDGE, pw.buf);
    }
}
```

For the handler, copy [xrr_handle_monster_rotation_jump_begin at xrr_mirror_apply.cpp:861-876](src/xrGame/xrRazom/mirror/xrr_mirror_apply.cpp#L861-L876):

```cpp
void xrr_handle_stalker_planner_edge(XrrReader& rd)
{
    u16 host_id      = rd.r_u16();
    u8  planner_state = rd.r_u8();
    if (!rd.good()) return;

    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !g_pGameLevel) return;
    u16 client_id = mgr->mirrors().client_id(host_id);
    if (client_id == u16(-1)) return;
    CObject* obj = Level().Objects.net_Find(client_id);
    CAI_Stalker* st = smart_cast<CAI_Stalker*>(obj);
    if (!st) return;

    st->animation().set_mirror_planner_state(static_cast<u32>(planner_state));
}
```

---

## Constraints (must not violate)

- **`XrrMsgType` symmetry across four locations**: enum entry in [xrr_net_rpc.h](src/xrGame/xrRazom/net/xrr_net_rpc.h), writer (in this case `xrr_ai_broadcast.cpp::write_entity` rising-edge block — no separate file needed), reader handler (`xrr_handle_stalker_planner_edge` in `xrr_mirror_apply.cpp`), and dispatch switch case in [xrr_net_rpc.cpp::dispatch_typed at line 503](src/xrGame/xrRazom/net/xrr_net_rpc.cpp#L503). No Lua handler needed — this is pure C++.
- **Writer field order must exactly match reader field order**: `u16 host_id` then `u8 planner_state` in both `write_entity` rising-edge send and `xrr_handle_stalker_planner_edge`. Mismatched order = silent wire corruption.
- **Never use `Local()` / `Remote()` to gate NPC logic** — use `xrr_is_mirror_npc(id)` from [xrr_engine_bridge.h:19](src/xrGame/xrRazom/core/xrr_engine_bridge.h#L19). The new handler doesn't need this guard (mirror registry lookup already gates), but if any new engine seam is added it must follow this rule.
- **Bulk reader field order matters**: the existing `xrr_apply_npc_state_bulk` reader at [xrr_mirror_apply.cpp:604-620](src/xrGame/xrRazom/mirror/xrr_mirror_apply.cpp#L604-L620) reads fields conditional on mask bits in a fixed order. When Slice 1 / Slice 2 remove their reader blocks, also strip the matching field locals (`weapon_state`, `weapon_substate`, `planner_state`) — leaving dead locals will not break the wire but is noise.
- **Don't reuse `AiStateMask` bit values 0x0080 / 0x0100**: peers shipping mid-version will still set those bits if the writer side hasn't been redeployed. The mask reader at [xrr_mirror_apply.cpp:618-619](src/xrGame/xrRazom/mirror/xrr_mirror_apply.cpp#L618) currently sets `planner_state` / `weapon_state` locals from the wire if the bits are present — after the writer stops setting them this code can either stay (no-op since the bit will never be set by post-change writers) or be removed (recommended, cleaner). If kept, comment that it's a deprecated-bit reader for cross-version tolerance.
- **`XrrMsgType` next free slot**: `0x7D` after `MONSTER_PSY_HIT_END = 0x7C` ([xrr_net_rpc.h:348](src/xrGame/xrRazom/net/xrr_net_rpc.h#L348)). Update the CLAUDE.md "Next free slot" note if/when committing.
- **Build path**: do not run `build.ps1` yourself. The developer triggers builds.
- **Script edits**: this slice is C++-only. No Lua / no edits under `xrRazom/gamedata/scripts/`. Definitely no edits in `D:/Games/Anomaly xrRazom/gamedata/`.
- **Engine baseline**: msvc v143, Win10 SDK 10.0.22621.0, `/std:c++17`. No C++20 features.
- **Commit discipline**: do not commit. Hand the diff to the developer for in-game test of (a) NPC firing/reloading still animates correctly on mirror, (b) NPC reload+throw mid-fight (post-`AI_WEAPON_STATE`-drop, exercises the `apply_firing_state` reload edge), (c) NPC switching from idle → combat → cover-take exercises the planner edge.

---

## Acceptance criteria

- `AI_WEAPON_STATE` bit (0x0100) is never set in any outbound `ALIFE_NPC_STATE_BULK` payload from a fresh build's host. Verified by setting `XRR_RPC_STATS = 1` in [xrr_net_rpc.cpp:43](src/xrGame/xrRazom/net/xrr_net_rpc.cpp#L43) and watching the periodic dump — `AI_STATE_B` byte count must drop per heartbeat.
- `AI_PLANNER_STATE` bit (0x0080) is never set in any outbound `ALIFE_NPC_STATE_BULK`. Same verification.
- New `STALKER_PLANNER_EDGE` (0x7D) appears in the RPC stats dump when an NPC transitions between combat / cover / idle planners. One message per transition per NPC (no spam on idle frames).
- Peer-side mirror behavior is unchanged or improved:
  - Mirror stalker firing animation plays on every shot (apply_firing_state edge).
  - Mirror stalker reload anim plays (apply_firing_state FLAG_RELOAD edge — already wired).
  - Mirror stalker torso animation (gun-aim variant) updates within one round-trip of host action transitions instead of within one bulk-tick cadence (~50–100ms improvement, perceptible when NPCs swap weapons / take cover).
- No new engine surgery. The brain/movement-update bypass at [ai_stalker.cpp:1366](src/xrGame/ai/stalker/ai_stalker.cpp#L1366) stays; `force_sync_anim_state()` continues to be the only target→current flush on mirrors.
- Debug traces (Slice 3) are off.
- Build succeeds in `DX11-AVX` configuration with no new warnings.

---

## Out of scope

- **Destination-driven locomotion** (`set_desired_position` on mirror, path-builder feed). Mirror `shedule_Update` returns early — `movement().update()` doesn't run, path-builder doesn't tick. NET-deque interp at [ai_stalker.cpp:1080-1153](src/xrGame/ai/stalker/ai_stalker.cpp#L1080-L1153) is authoritative and produces smooth motion already. Enabling movement-update on mirrors is a larger, riskier refactor with no benefit to the current animation pipeline (which is already engine-driven for stalkers via the existing `set_movement_type` / `set_body_state` / `set_mental_state` writes that `apply_stalker_flags` performs).
- **Aim via target entity ID**. Currently `torso_yaw` / `torso_pitch` are read from `movement().m_head.current` ([xrr_ai_broadcast.cpp:305-312](src/xrGame/xrRazom/ai/xrr_ai_broadcast.cpp#L305-L312)) and re-applied on the mirror to `NET.back().o_torso.yaw/pitch`, then to `movement().m_head.*` at [ai_stalker.cpp:1124-1127](src/xrGame/ai/stalker/ai_stalker.cpp#L1124-L1127). This is already the natural channel — `CStalkerAnimationManager::aim_animation` reads from there for weapon-aim selection. Replacing with target-id-based `sight().Exec_Look` introduces a dependency on host_id→client_id translation for arbitrary entities (not just NPCs — could be props, mines, artifacts) and adds smoothing convergence lag for marginal bandwidth saving (8 bytes when AI_AIM is set, which is paired with AI_POS anyway).
- **Drop AI_AIM piggyback on AI_POS** at [xrr_ai_broadcast.cpp:428-429](src/xrGame/xrRazom/ai/xrr_ai_broadcast.cpp#L428-L429). Looks redundant but is load-bearing — the NET deque interpolation at [xrr_mirror_apply.cpp:86-101](src/xrGame/xrRazom/mirror/xrr_mirror_apply.cpp#L86-L101) reads all three (pos/yaw/aim) from the same sample. Decoupling them risks aim-yaw lag during turn-arcs.
- **Planner disable on mirrors**. Already implicit — `shedule_Update` mirror early-return ([ai_stalker.cpp:1366](src/xrGame/ai/stalker/ai_stalker.cpp#L1366)) short-circuits brain().update() entirely. No `planner.enable(false)` call needed.
- **Smart-cover path adoption on mirror**. Mirror doesn't run movement_manager update, so smart-cover path planning would have nowhere to integrate. Visually irrelevant — animation pipeline already picks cover-flavored anims from `mental_state == eMentalStateDanger` + `body_state == eBodyStateCrouch` synced via flags.
- **Health field**. Sparse, already fine.
- **`vtier` packing changes**. The lower-2-bit movement type + upper-2-bit airborne packing at [xrr_ai_broadcast.cpp:316-326](src/xrGame/xrRazom/ai/xrr_ai_broadcast.cpp#L316-L326) is correct. Don't repurpose the reserved bits in this brief — that's a separate change.
- **`ALIFE_NPC_SCRIPT_ANIM` (0x1E)**. Script anims (campfire-sit, gestures) are already edge-triggered and decoupled from the bulk channel. Leave alone.
- **Monster path**. This brief is stalker-only. The monster bulk continues to set `AI_PLANNER_STATE` (it's currently suppressed for monsters anyway — `extract_monster_state` doesn't touch `planner_state`, so the bit just doesn't fire for them; if it ever does, the deprecated-reader can absorb it).
- **Removing the `AI_WEAPON_STATE` / `AI_PLANNER_STATE` enum entries entirely**. Keep them for at least one release as deprecated to tolerate mid-version peers. Real deletion is a follow-up.
- **Lua changes**. None — `XrrNet()` / `XrrPlayers()` / `XrrMirrors()` Lua surface untouched.

---

## Verification approach (developer to run in-game)

1. **Slice 1 verification** — find a hostile NPC at medium range (50–100m), draw their fire. Peer mirror should fire + reload visually. Compare to pre-slice baseline: identical fire/reload animation on mirror. Specifically watch for: (a) reload anim plays when NPC reloads, (b) no double-fire animation (would indicate `SwitchState(eFire)` double-trigger from both apply_firing_state and apply_weapon_state_sync — should now be impossible since apply_weapon_state_sync is gone), (c) knife / missile NPC behaves correctly (preserved branches in apply_firing_state).
2. **Slice 2 verification** — find a stalker idling, then provoke them into combat. Watch their torso animation transition (idle slung → ready aim) on the mirror. Should happen at the same instant as on the host (round-trip < 50ms with `STALKER_PLANNER_EDGE` reliable) vs. previously ≤ 50–100ms behind via bulk tick. Test cover-take: hostile takes cover behind a wall, mirror should crouch-aim within one RTT.
3. **Regression watch**: friendly NPC follower (e.g. a quest companion) — does mirror correctly mirror their idle stance, danger-state, weapon-strapped/unstrapped? Quest NPCs are the highest-coverage stress test because they cycle through many planner states.

Strip diagnostics (Slice 3) only after slices 1+2 are validated.
