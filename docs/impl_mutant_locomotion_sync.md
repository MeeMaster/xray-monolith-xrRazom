# Implementation Brief — Mutant (Monster) Locomotion Sync

> **Prerequisite for** `impl_mutant_attack_sync.md`. Addresses the root symptom:
> mirror mutants spawn, slide across terrain without facing-direction changes or
> walk/run/idle animations.

---

## Status

**Not started.** Monster mirrors receive position via NET deque interpolation, but
three critical subsystems are missing:

1. **Host rotation extraction** — reads stale `NET.back().o_model` instead of live XFORM
2. **Peer animation drive** — no `apply_monster_flags()` maps velocity tier → locomotion action
3. **Peer AI suppression** — `control().update_frame()` still runs the full anim pipeline with
   default `ACT_STAND_IDLE` because AI never updates `m_tAction`

---

## Root Cause Analysis

### Problem 1: No live rotation from host monster

**File:** `src/xrGame/xrRazom/ai/xrr_ai_broadcast.cpp:366–372`

```cpp
// Monsters: fall back to NET deque for orientation
if (!mon->NET.empty())
{
    cur.body_yaw    = mon->NET.back().o_model;
    cur.torso_yaw   = mon->NET.back().o_torso.yaw;
    cur.torso_pitch = mon->NET.back().o_torso.pitch;
}
```

For LOCAL host-side monsters, the `NET` deque is not populated by network imports
(only remote entities receive `net_Import` calls). On the host, `NET` is either
empty or contains stale self-echoed data. The stalker path reads live state:
`s->movement().m_body.current.yaw` (line 223). Monsters need an equivalent.

**Fix:** Read body yaw from `XFORM()` heading (the AI writes rotation into XFORM
every tick via the movement system). Torso yaw/pitch for monsters equals body yaw/0
since monsters don't have an independent torso.

```cpp
// Extract heading from XFORM forward vector
Fvector fwd = mon->XFORM().k;
cur.body_yaw    = -fwd.getH();   // getH() returns negated heading
cur.torso_yaw   = cur.body_yaw;  // monsters don't have independent torso aim
cur.torso_pitch = 0.f;
```

**Verify:** Check `Fvector::getH()` sign convention against what `XFORM().rotateY()`
in `CustomMonster.cpp:555` expects. The stalker path stores raw
`m_body.current.yaw` which is engine-native; the XFORM extraction must match.

---

### Problem 2: No locomotion animation on peer mirrors

**File:** `src/xrGame/xrRazom/mirror/xrr_mirror_apply.cpp:380–385`

```cpp
if (mask & AI_FLAGS)
{
    if (auto* st = smart_cast<CAI_Stalker*>(mon))
        apply_stalker_flags(mgr, st, flags, slot, vtier, client_id, host_id);
}
```

Only stalkers get flag application. Monsters pass through with flags read but never
applied. The velocity tier (`vtier`) is already sent in the wire (line 347), but
nobody maps it to a CBaseMonster action.

**What the engine expects:** `CBaseMonster::UpdateCL()` (base_monster.cpp:356) calls
`control().update_frame()` every render frame. The control manager's
`CControlAnimationBase::SelectAnimation()` picks an animation from `m_tAction`.
Since AI is suppressed (`CCustomMonster::shedule_Update` returns early at line 362),
`m_tAction` stays at its default = `ACT_STAND_IDLE`. Position moves via NET deque →
visual = idle animation sliding.

**Fix:** Add `apply_monster_flags()` that maps `vtier` → `set_action()`:

| vtier | Velocity range | Action |
|-------|---------------|--------|
| 0 | < 0.5 m/s | `ACT_STAND_IDLE` |
| 1 | 0.5 – 2.5 m/s | `ACT_WALK_FWD` |
| 2 | 2.5 – 4.5 m/s | `ACT_RUN` |
| 3 | > 4.5 m/s | `ACT_RUN` (sprint = fast run for monsters) |

The thresholds match `derive_velocity_tier()` in `xrr_ai_broadcast.cpp:41–56`.

---

### Problem 3: Control manager fights NET deque position

**File:** `src/xrGame/ai/monsters/basemonster/base_monster.cpp:348–358`

```cpp
if (g_Alive())
{
    update_enemy_accessible_and_at_home_info();   // reads AI data, benign if no enemy
    CStepManager::update(false);                  // step sounds from anim velocity
    update_pos_by_grouping_behaviour();           // can nudge position
}
control().update_frame();                         // animation pipeline
m_pPhysics_support->in_UpdateCL();               // physics
```

For mirrors, `update_pos_by_grouping_behaviour()` and `CStepManager::update()` may
interfere. `CStepManager::update()` computes foot-step sounds from animation speed
— harmless. `update_pos_by_grouping_behaviour()` nudges position based on nearby
monsters — problematic for mirrors.

`control().update_frame()` runs the full animation pipeline including
`CControlMovementBase` which can modify velocity/position. On mirrors, we want the
animation visuals without the position authority.

**Fix:** Gate `update_pos_by_grouping_behaviour()` behind `!xrr_is_mirror_npc(ID())`
in `CBaseMonster::UpdateCL()`. Alternatively, gate it in `shedule_Update` (but
UpdateCL is the right place since it runs every frame).

For `control().update_frame()` — it must still run (it drives animation visuals),
but the movement sub-controller should not override NET position. Check if
`CControlMovementBase::update_frame()` writes to XFORM — if so, gate it for
mirrors.

---

## Current Wire Protocol (no changes needed)

The `ALIFE_NPC_STATE_BULK` message already carries everything needed for locomotion:

| Field | Mask | Already sent for monsters? |
|-------|------|---------------------------|
| Position (x,y,z) | `AI_POS` | Yes |
| Body yaw | `AI_YAW` | Yes (but stale — Problem 1) |
| Torso yaw + pitch | `AI_AIM` | Yes (but stale — Problem 1) |
| Flags byte | `AI_FLAGS` | Yes (FLAG_RUN/FLAG_SPRINT set) |
| Velocity tier | (in vtier field) | Yes (derive_velocity_tier works) |

**No new message types. No wire format changes.**

---

## Implementation Plan

### Step 0 — Research: verify rotation extraction

Read these files to confirm sign conventions:

1. `src/xrGame/xrMath.h` or engine math — `Fvector::getH()` semantics
2. `src/xrGame/CustomMonster.cpp:554–555` — `XFORM().rotateY(NET_Last.o_model)` —
   what value does `rotateY` expect?
3. `src/xrGame/ai/monsters/control_movement_base.cpp` — does
   `CControlMovementBase::update_frame()` write to XFORM? If so, it fights NET
   position on mirrors.
4. `src/xrGame/ai/monsters/control_animation_base_update.cpp` — confirm
   `SelectAnimation()` reads `m_tAction` and that `set_action()` is the right call
   to drive animation from outside.

### Step 1 — Fix host rotation extraction

**File:** `src/xrGame/xrRazom/ai/xrr_ai_broadcast.cpp`

In `write_entity()` lines 366–372, replace NET deque fallback with live XFORM read:

```cpp
else  // monster branch
{
    CBaseMonster* bm = smart_cast<CBaseMonster*>(mon);
    if (bm)
        extract_monster_state(bm, cur);

    // Read live heading from XFORM (NET deque is not populated for Local entities)
    Fvector fwd = mon->XFORM().k;
    cur.body_yaw    = -fwd.getH();    // verify sign in Step 0
    cur.torso_yaw   = cur.body_yaw;
    cur.torso_pitch = 0.f;
}
```

**Test:** Log `cur.body_yaw` for a nearby dog. Should change as the dog turns on the
host. Compare with `XFORM().rotateY(value)` on the peer to confirm the mirror faces
the same direction.

### Step 2 — Add `apply_monster_flags()` on peer

**File:** `src/xrGame/xrRazom/mirror/xrr_mirror_apply.cpp`

Add a new function after `apply_stalker_flags()`:

```cpp
static void apply_monster_flags(CBaseMonster* bm, u8 flags, u8 vtier, u16 client_id)
{
    // Map velocity tier to locomotion action
    EAction act = ACT_STAND_IDLE;
    u8 tier = vtier & 0x03;  // lower 2 bits = velocity tier
    if (tier == 1) act = ACT_WALK_FWD;
    if (tier >= 2) act = ACT_RUN;

    bm->set_action(act);
}
```

In `xrr_apply_npc_state_bulk()`, after the stalker flags block (line 384), add:

```cpp
if (mask & AI_FLAGS)
{
    if (auto* st = smart_cast<CAI_Stalker*>(mon))
        apply_stalker_flags(mgr, st, flags, slot, vtier, client_id, host_id);
    else if (auto* bm = smart_cast<CBaseMonster*>(mon))
        apply_monster_flags(bm, flags, vtier, client_id);
}
```

### Step 3 — Gate grouping behaviour on mirrors

**File:** `src/xrGame/ai/monsters/basemonster/base_monster.cpp`

In `CBaseMonster::UpdateCL()`, gate the grouping nudge:

```cpp
if (g_Alive())
{
    update_enemy_accessible_and_at_home_info();
    CStepManager::update(false);

    if (!xrr_is_mirror_npc(ID()))       // ← add gate
        update_pos_by_grouping_behaviour();
}
```

Add `#include "xrRazom/core/xrr_engine_bridge.h"` to `base_monster.cpp`.

### Step 4 — Verify control().update_frame() on mirrors

Read `CControlMovementBase::update_frame()` and
`CControlDirectionBase::update_frame()`. If either writes to XFORM position or
rotation:
- Gate the position write behind `!xrr_is_mirror_npc(ID())`
- OR: after `control().update_frame()`, re-apply NET position:
  `XFORM().translate_over(NET_Last.p_pos)` (already happens in CCustomMonster::UpdateCL)

The `CCustomMonster::UpdateCL` code at line 556–557 already does:
```cpp
XFORM().rotateY(NET_Last.o_model);
XFORM().translate_over(NET_Last.p_pos);
```
This runs AFTER `CBaseMonster::UpdateCL()` (because `inherited::UpdateCL()` is
called at line 346, then control().update_frame() at 356, then CCustomMonster
continues). **Verify call order.** If CCustomMonster::UpdateCL's position write
happens AFTER CBaseMonster's `control().update_frame()`, position is already
corrected. If not, add an explicit re-snap.

### Step 5 — Test sequence

1. **Dog standing still** — mirror should play idle animation, face correct direction
2. **Dog walking** — mirror should play walk animation, update facing as it turns
3. **Dog chasing player** — mirror should play run animation, smooth rotation
4. **Boar sprinting** — verify sprint-speed maps to run animation (no distinct
   sprint anim for most monsters)
5. **Monster changes direction 90°** — peer mirror should rotate to match within
   1-2 ticks (100ms at 20 Hz broadcast rate)
6. **Monster stops moving** — mirror should transition to idle

---

## Files to Change

| File | Change |
|------|--------|
| `src/xrGame/xrRazom/ai/xrr_ai_broadcast.cpp` | Replace NET deque fallback with live XFORM heading for monsters |
| `src/xrGame/xrRazom/mirror/xrr_mirror_apply.cpp` | Add `apply_monster_flags()`, wire vtier → `set_action()` |
| `src/xrGame/ai/monsters/basemonster/base_monster.cpp` | Gate `update_pos_by_grouping_behaviour()` for mirrors |

### Possibly:
| File | Change |
|------|--------|
| `src/xrGame/ai/monsters/control_movement_base.cpp` | Gate XFORM position writes for mirrors (if needed after Step 4) |
| `src/xrGame/ai/monsters/control_direction_base.cpp` | Gate XFORM rotation writes for mirrors (if needed) |

---

## Constraints (must not violate)

- Do not call `Local()` / `Remote()` to gate monster logic — use
  `xrr_is_mirror_npc(id)`.
- Monster AI must not run on the mirror side. `shedule_Update` already returns early
  at `CCustomMonster.cpp:361–362`. Do not re-enable it.
- `control().update_frame()` MUST still run on mirrors — it drives skeleton
  animation from `m_tAction`. Only gate sub-systems that fight NET position.
- `set_action()` is the API for locomotion. Do NOT call `StateMan->execute()` or
  force FSM states on mirrors.
- No new Lua involvement. All encoding and decoding is C++-side.
- No wire format changes — vtier is already transmitted.

---

## Out of Scope (covered by impl_mutant_attack_sync.md)

- Attack animations (melee, jump, psy, burer specials)
- `FLAG_MONSTER_MELEE / _JUMP / _PSY / _TELE` flag bits
- `MONSTER_ATTACK` reliable message (0x32+)
- Monster death sync — already covered by `ENTITY_RELEASED` + `NPC_DIED`
- Monster hit damage — host-authoritative via `NPC_HIT_PEER`

---

## Dependency Graph

```
impl_mutant_locomotion_sync.md   ← THIS DOC (walk/run/idle + rotation)
        ↓
impl_mutant_attack_sync.md      (melee/jump/psy/tele animations)
```

Locomotion must ship first. Attack sync adds flag bits to the same `AI_FLAGS` byte
and extends `apply_monster_flags()` with rising-edge detection for attack states.
