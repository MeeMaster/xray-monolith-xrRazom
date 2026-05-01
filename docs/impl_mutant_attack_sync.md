# Implementation Brief — Mutant (Monster) Attack Sync

> Self-contained brief for implementation. Read every referenced file:line before writing code.

---

## Status

**Not started.** All monster sync is velocity-only today (`derive_flags_monster()` sets only
`FLAG_RUN` and `FLAG_SPRINT`). The peer sees monsters running at the player, then standing still
— the attack strike animation, jump leap, and special attacks (psy, telekinesis) are never
replicated.

---

## Current State

**File:** `src/xrGame/xrRazom/sync/xrr_ai_broadcast.cpp:102–113`

```cpp
static u8 derive_flags_monster(CBaseMonster* m)
{
    u8 flags = 0;
    float v = 0.f;
    if (auto* phys = m->character_physics_support())
        if (auto* mc = phys->movement())
            v = mc->GetVelocityActual();
    u8 tier = derive_velocity_tier(v);
    if (tier == 2) flags |= FLAG_RUN;
    if (tier == 3) flags |= FLAG_SPRINT;
    return flags;   // ← only two bits, no attack state
}
```

The `AiFlagBit` enum (`xrr_ai_flags.h`) shares a flags byte between stalkers and monsters.
For monsters, bits `FLAG_CROUCH (0x01)`, `FLAG_MENTAL_LO (0x08)`, `FLAG_MENTAL_HI (0x10)`,
`FLAG_STRAPPED (0x20)`, `FLAG_FIRING (0x40)`, and `FLAG_RELOAD (0x80)` are all **unused** today.
They can be repurposed for monster-specific meaning because `derive_flags_monster()` never sets
them, and the apply path must branch on `is_stalker` anyway.

---

## Attack Type Taxonomy

Monster attacks fall into four categories with different detection and replication needs.

### Category 1 — Standard Melee (most monsters)

The FSM enters `eStateAttack_Melee` or `eStateAttack_Attack_On_Run`. The animation playing is
`eAnimAttack` or `eAnimAttackRun`. Hit callback fires at the animation hit-time mark.

**Monsters:** Dog, Cat, Boar, Flesh, Zombie, Chimera, Snork, Pseudodog, Pseudogigant,
Bloodsucker (standard claw strike), Burer (fallback melee), Controller (fallback melee).

**Detection (state manager):**
```cpp
EMonsterState st = m->StateMan ? m->StateMan->get_state_type() : eStateUnknown;
bool melee = is_state(st, eStateAttack_Melee) || is_state(st, eStateAttack_Attack_On_Run);
```

**Peer needs:** rising-edge trigger → play `eAnimAttack` on mirror. Falling edge → return to
idle.

---

### Category 2 — Jump Attack

The monster leaps and calls `HitEntityInJump()` on contact. Animation is `eAnimAttackJump`.
Sub-phases: `eAnimJumpStart → eAnimJumpGlide → eAnimJumpFinish`.

**Monsters:** Dog, Cat, Chimera, Snork, Pseudodog, Pseudogigant.

**Detection (animation):**
```cpp
// Verify accessor path via control_manager.h before using
EMotionAnim cur = m->control().anim().GetCurAnim();  // public accessor on CControlAnimationBase
bool jump_attack = (cur == eAnimAttackJump);
```

**Alternative via state machine:** There is no dedicated jump-attack FSM sub-state; jump
detection from animation state is the correct approach here.

**Peer needs:** event-based (Tier 2 message) at jump initiation is cleaner than a flag bit
because the jump is a transient sequence, not a held state.

---

### Category 3 — Controller Psy/Ranged

Two distinct attacks both rooted in `eStateAttack` sub-states:

| Sub-state | State enum | Animation(s) | Description |
|---|---|---|---|
| Psy fire | `eStateAttack_ControlFire` | `eAnimAttackPsi` | Direct mental blast |
| Psy tube | `eStateAttack_ControlTube` | `eAnimTeleRaise` + `eAnimTeleFire` | Telekinetic projectile |
| Psy aura | `eStateAttack_Psy` | — | General psy attack fallback |

**Detection:**
```cpp
EMonsterState st = m->StateMan->get_state_type();
bool psy = is_state(st, eStateAttack_ControlFire)
        || is_state(st, eStateAttack_ControlTube)
        || is_state(st, eStateAttack_Psy);
```

For Controller class specifically, `can_psy_fire()` and `m_psy_fire_start_time` exist
(`src/xrGame/ai/monsters/controller/controller.h:117–118`), but `StateMan` detection is
sufficient and does not require a `smart_cast`.

---

### Category 4 — Burer Special Attacks (physics/telekinesis)

| Sub-state | State enum | Animation(s) | Description |
|---|---|---|---|
| Telekinesis | `eStateBurerAttack_Tele` | `eAnimTelekinesis` | Grabs objects, holds them |
| Gravity | `eStateBurerAttack_Gravi` | `eAnimGraviPrepare` + `eAnimGraviFire` | Gravity crush |
| Shield | `eStateBurerAttack_Shield` | `eAnimShieldStart` + `eAnimShieldContinue` | Defensive energy shield |
| Anti-aim | `eStateBurerAttack_AntiAim` | — | Deflects player aim |

All are `eStateCustom | eStateAttack` combinations (see `state_defs.h:169–175`), so
`is_state(st, eStateAttack)` returns true for all of them.

**Telekinesis physics (objects flying):** Out of scope. Replicating the grab-and-throw of
world objects requires physics state sync, which is a separate system. For now, replicate the
Burer animation only — the peer sees the pose/gesture without the physics effect.

---

### Deferred: Bloodsucker Vampire Drain

`eStateCustom_Vampire` / `eStateVampire_Execute`: physical grab + health drain over time.
Requires per-frame position lock between two entities and special audio sequencing. Defer until
standard attacks are working.

---

### Deferred: Poltergeist

Poltergeist uses `CTelekinesis` (same base as Burer) but in hidden/invisible state. The attack
is purely physics-based — flying objects with no visible monster model at attack time. Out of
scope.

---

## C++ Detection API Reference

**Key types and files:**

| Symbol | File | Line | Notes |
|---|---|---|---|
| `IStateManagerBase* StateMan` | `base_monster.h` | 297 | Public member, all monsters |
| `get_state_type()` | `monster_state_manager.h` | 27 | Returns `EMonsterState` |
| `is_state(state, type)` macro | `state_defs.h` | 189 | `((state & type) == type) && (state != eStateUnknown)` |
| `eStateAttack` | `state_defs.h` | 33 | Base attack group: `eGlobalState << 3` |
| `eStateAttack_Melee` | `state_defs.h` | 36 | Standard melee contact phase |
| `eStateAttack_Attack_On_Run` | `state_defs.h` | 64 | Attack during movement |
| `eStateAttack_ControlFire` | `state_defs.h` | 49 | Controller psy fire |
| `eStateAttack_ControlTube` | `state_defs.h` | 50 | Controller tube projectile |
| `eStateBurerAttack_Tele` | `state_defs.h` | 169 | Burer telekinesis |
| `eStateBurerAttack_Gravi` | `state_defs.h` | 170 | Burer gravity attack |
| `eStateBurerAttack_Shield` | `state_defs.h` | 174 | Burer shield |
| `eStateCustom_Vampire` | `state_defs.h` | 162 | Bloodsucker vampire (deferred) |
| `CControlAnimationBase::GetCurAnim()` | `control_animation_base.h` | 126 | Public, returns `EMotionAnim` |
| `CControlAnimationBase::m_tAction` | `control_animation_base.h` | 81 | Public, `ACT_ATTACK` for melee |
| `eAnimAttack` | `ai_monster_defs.h` | ~156 | Standard melee animation |
| `eAnimAttackJump` | `ai_monster_defs.h` | ~168 | Jump-attack animation |
| `eAnimAttackPsi` | `ai_monster_defs.h` | ~205 | Controller psy-blast animation |

**Before writing code:** Read `src/xrGame/ai/monsters/control_manager.h` to find the correct
accessor from `CBaseMonster*` to `CControlAnimationBase` (likely `m->control().anim()` or
`m->m_control_manager->anim()`). The `m_state_attack` bool field is `protected` — use the
public `GetCurAnim()` or `m_tAction` instead.

---

## Wire Protocol Changes

### Tier 1 — Flags Byte Extension (state-based, unreliable, in `ALIFE_NPC_STATE_BULK`)

Add monster-only bits to `xrr_ai_flags.h`. These bits are **only set in `derive_flags_monster()`
and only read when `!is_stalker`** in the apply path. They repurpose stalker bits that are
unused for monsters.

| Bit | Name | Meaning | Detection |
|---|---|---|---|
| `0x01` | `FLAG_MONSTER_MELEE` | In melee/strike anim | `is_state(st, eStateAttack_Melee)` |
| `0x08` | `FLAG_MONSTER_JUMP` | Jump-attack anim active | `GetCurAnim() == eAnimAttackJump` |
| `0x10` | `FLAG_MONSTER_PSY` | Psy/ranged attack active | `is_state(st, eStateAttack_ControlFire \|\| _ControlTube \|\| _Psy)` |
| `0x20` | `FLAG_MONSTER_TELE` | Burer tele/gravi/shield active | `is_state(st, eStateBurerAttack_Tele \|\| _Gravi \|\| _Shield)` |

**No wire format change** — flags byte is already present in the `AI_FLAGS` group.

### Tier 2 — `MONSTER_ATTACK = 0x29` (event-based, reliable)

One-shot event sent at attack commit, host → all peers. Used for precise animation triggers
(especially jump attack, which is transient) and as a redundant cue for melee.

**Next free slot:** `PLAYER_DIED = 0x28` is the last assigned. `0x29` is free.

| Field | Type | Notes |
|---|---|---|
| `host_id` | `u32` | Server ID of the attacking monster |
| `attack_type` | `u8` | See enum below |

```cpp
enum MonsterAttackType : u8
{
    MA_MELEE     = 0,  // standard claw/bite strike
    MA_JUMP      = 1,  // jump-attack leap
    MA_PSY_FIRE  = 2,  // controller psy fire blast
    MA_PSY_TUBE  = 3,  // controller tube projectile
    MA_TELE_GRAB = 4,  // burer grabs object
    MA_GRAVI     = 5,  // burer gravity crush
    MA_SHIELD    = 6,  // burer shield activate
};
```

**Hook point for melee commit:** `CBaseMonster` melee check fires `CMeleeChecker::check_hit()`
when the animation hit-time mark is reached in `CControlAnimationBase::check_hit()` (line 231
of `control_animation_base.h`). The `MONSTER_ATTACK` reliable event should be sent on the
**attack state rising edge**, not at hit-time, so the peer gets the animation cue *before* the
damage event arrives via `NPC_HIT_PEER`.

**Hook point for jump:** Find where `HitEntityInJump()` is called or where the jump anim
transitions to `eAnimAttackJump`. Look in
`src/xrGame/ai/monsters/states/monster_state_attack_melee_inline.h` and
`src/xrGame/ai/monsters/basemonster/base_monster_jump.cpp`.

---

## Implementation Plan

**Prerequisites:** NPC fire sync (docs/impl_npc_fire_sync.md) must be merged. The
`SendHitAllowed()` guard from that task already covers monster melee hits on mirrors.

### Step 1 — Research accessor path

Before writing any code, read:
1. `src/xrGame/ai/monsters/control_manager.h` — find `anim()` accessor from `CControl_Manager`
2. `src/xrGame/xrRazom/sync/xrr_mirror_apply.cpp` — understand how monster flags are currently
   decoded on the peer (the `!is_stalker` branch)
3. `src/xrGame/ai/monsters/control_animation_base.h:80–82` — confirm `m_tAction` is `public`
4. `src/xrGame/ai/monsters/states/monster_state_attack_melee_inline.h` — understand attack
   state entry/exit to find the correct hook point for `MONSTER_ATTACK` reliable event

### Step 2 — Encoding (host side)

Extend `derive_flags_monster()` in `xrr_ai_broadcast.cpp:102`:

```cpp
static u8 derive_flags_monster(CBaseMonster* m)
{
    u8 flags = 0;
    float v = 0.f;
    if (auto* phys = m->character_physics_support())
        if (auto* mc = phys->movement())
            v = mc->GetVelocityActual();
    u8 tier = derive_velocity_tier(v);
    if (tier == 2) flags |= FLAG_RUN;
    if (tier == 3) flags |= FLAG_SPRINT;

    if (m->StateMan)
    {
        EMonsterState st = m->StateMan->get_state_type();
        if (is_state(st, eStateAttack_Melee) || is_state(st, eStateAttack_Attack_On_Run))
            flags |= FLAG_MONSTER_MELEE;
        if (is_state(st, eStateAttack_ControlFire)
         || is_state(st, eStateAttack_ControlTube)
         || is_state(st, eStateAttack_Psy))
            flags |= FLAG_MONSTER_PSY;
        if (is_state(st, eStateBurerAttack_Tele)
         || is_state(st, eStateBurerAttack_Gravi)
         || is_state(st, eStateBurerAttack_Shield))
            flags |= FLAG_MONSTER_TELE;
    }
    // Jump attack detected from animation state (no dedicated FSM sub-state)
    // Use control manager accessor found in Step 1
    if (/* m->control().anim().GetCurAnim() */ == eAnimAttackJump)
        flags |= FLAG_MONSTER_JUMP;

    return flags;
}
```

Also add `state_defs.h` to the includes in `xrr_ai_broadcast.cpp`.

### Step 3 — Decoding (peer side, Tier 1)

In `xrr_mirror_apply.cpp`, in the monster flags decode section (`!is_stalker` branch), detect
rising/falling edges of the new bits and call the animation override on the mirror monster:

```cpp
// Example pattern (verify accessor path from Step 1)
if (CBaseMonster* bm = smart_cast<CBaseMonster*>(mirror_obj))
{
    const bool was_melee = (prev_flags & FLAG_MONSTER_MELEE) != 0;
    const bool now_melee = (new_flags  & FLAG_MONSTER_MELEE) != 0;
    if (!was_melee && now_melee)
        bm->control().anim().set_override_animation(eAnimAttack);
    else if (was_melee && !now_melee)
        bm->control().anim().clear_override_animation();
    // Same pattern for FLAG_MONSTER_JUMP → eAnimAttackJump
    // FLAG_MONSTER_PSY → eAnimAttackPsi
    // FLAG_MONSTER_TELE → eAnimTelekinesis (or eAnimGraviPrepare if gravi bit is separate)
}
```

`set_override_animation(EMotionAnim)` and `clear_override_animation()` are public in
`control_animation_base.h:238–243`.

### Step 4 — Reliable event (Tier 2)

Add `MONSTER_ATTACK = 0x29` to `XrrMsgType` in `xrr_net_rpc.h`.

Find the attack rising-edge in C++ (state transition into `eStateAttack_Melee` / jump anim
start). The cleanest hook is inside the host's `on_host_tick` loop in `xrr_ai_broadcast.cpp` —
detect state transitions using the `AiSentState` prev cache (already populated) and emit the
reliable message when the relevant state bit transitions 0→1.

Alternatively, hook directly in the monster's attack state `execute()` function in
`src/xrGame/ai/monsters/states/monster_state_attack_melee_inline.h` — the pattern matches how
`send_grenade_throw()` is called from `CMissile::Throw()`.

### Step 5 — Test sequence

1. Dog / Flesh (simplest melee monsters): verify `FLAG_MONSTER_MELEE` rising edge triggers
   attack anim on peer mirror. Log line:
   `[xrRazom][monster-flags] MELEE rising edge mirror=<id>`
2. Dog / Snork: verify jump attack replicates
3. Controller: verify `FLAG_MONSTER_PSY` triggers correct animation
4. Burer: verify `FLAG_MONSTER_TELE` (animation only, no flying objects expected)

---

## Files to Change

### Tier 1
| File | Change |
|---|---|
| `src/xrGame/xrRazom/sync/xrr_ai_flags.h` | Add `FLAG_MONSTER_MELEE`, `FLAG_MONSTER_JUMP`, `FLAG_MONSTER_PSY`, `FLAG_MONSTER_TELE` with `// monster-only` comments |
| `src/xrGame/xrRazom/sync/xrr_ai_broadcast.cpp` | Extend `derive_flags_monster()`, add `state_defs.h` include |
| `src/xrGame/xrRazom/sync/xrr_mirror_apply.cpp` | In `!is_stalker` flags branch: rising/falling edge → `set_override_animation` / `clear_override_animation` |

### Tier 2
| File | Change |
|---|---|
| `src/xrGame/xrRazom/net/xrr_net_rpc.h` | Add `MONSTER_ATTACK = 0x29` |
| `src/xrGame/xrRazom/net/xrr_net_manager.h` | `send_monster_attack()` declaration |
| `src/xrGame/xrRazom/sync/xrr_mirror_send.cpp` | Writer + `xrr_send_monster_attack()` bridge |
| `src/xrGame/xrRazom/net/xrr_rpc_alife.cpp` | `MONSTER_ATTACK` handler: find mirror, trigger animation |

---

## Constraints (must not violate)

- Do not call `Local()` / `Remote()` to gate monster logic — use `xrr_is_mirror_npc(id)`.
- `SendHitAllowed()` guard from NPC fire sync covers monster melee hits from mirrors. Do not add
  a new guard.
- `FLAG_MONSTER_*` bits must **only** be set in `derive_flags_monster()`, never in
  `derive_flags_stalker()`.
- `FLAG_MONSTER_*` bits must **only** be read in `xrr_mirror_apply.cpp` when `!is_stalker`.
- Monster AI must not run on the mirror side. Apply animation at the `CControlAnimationBase`
  level via `set_override_animation()` — do not force FSM state, do not call `StateMan->execute()`.
- Burer telekinesis physics (objects flying through the air) is out of scope.
- No new Lua involvement. All encoding and decoding is C++-side.

---

## Out of Scope

- Damage from mirror monster melee — already host-authoritative via `NPC_HIT_PEER = 0x27`.
- Physics object sync for Burer / Poltergeist telekinesis.
- Bloodsucker vampire drain — deferred.
- Poltergeist hidden attacks — deferred.
- Monster death sync — already covered by `ENTITY_RELEASED` + `NPC_DIED = 0x25`.
- Boss / unique monster attack types beyond the categories above — after generic melee works.
