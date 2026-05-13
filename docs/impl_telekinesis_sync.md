# Telekinesis Sync — Implementation Document

**Date:** 2026-05-09
**Status:** Pre-implementation investigation
**Scope:** Burer telekinesis + Poltergeist telekinesis across host/peer

---

## 1. Problem Statement

Burer and poltergeist mutants lift nearby physics objects (barrels, crates, debris), hold them in the air, then hurl them at the player. On the host, this works natively via the `CTelekinesis` / `CTelekineticObject` system. On the peer, the mirror NPC plays animations but no objects actually move — the telekinesis is purely a host-side physics simulation.

We need the peer to **see** grabbed objects rise, hover, and fly toward their target. The peer must **not** run its own physics for this — the host is authoritative. Inventory items (weapons, ammo, artifacts) must **never** be grabbed by telekinesis — they must remain static for looting, consistent with existing physics sync design.

---

## 2. Engine Telekinesis Architecture

### 2.1 Core Classes

| Class | File | Role |
|-------|------|------|
| `CTelekineticObject` | `src/xrGame/ai/monsters/telekinetic_object.h/.cpp` | Per-object state machine: Raise → Keep → Fire → None |
| `CTelekinesis` | `src/xrGame/ai/monsters/telekinesis.h/.cpp` | Manager holding `xr_vector<CTelekineticObject*>`, physics update registration |
| `CStateBurerAttackTele<T>` | `src/xrGame/ai/monsters/burer/burer_state_attack_tele.h` + `_inline.h` | Burer AI state machine that drives telekinesis |
| `CPolterTele` | `src/xrGame/ai/monsters/poltergeist/poltergeist_telekinesis.cpp` | Poltergeist telekinesis ability (separate state machine) |

### 2.2 Inheritance

```
CBurer  : public CBaseMonster, public CTelekinesis
CPoltergeist : public CBaseMonster, public CTelekinesis, public CEnergyHolder
```

Both monsters **directly inherit** `CTelekinesis`, so `this` is the telekinesis manager.

### 2.3 Object Lifecycle (State Machine)

```
TS_None → TS_Raise → TS_Keep → TS_Fire → TS_None (released)
                                    ↘ TS_None (timeout release)
```

**TS_Raise** — Object lifted from ground toward `target_height`. Gravity disabled on shell. Upward `applyGravityAccel()` forces applied per physics step. Spin via random impulse if `m_rotate == true`. Timeout: `RAISE_MAX_TIME = 5000ms`.

**TS_Keep** — Object hovers at `target_height ± 0.6m`. Tiny correction impulses maintain altitude. Duration: configurable `time_to_keep` (burer: 10000ms, poltergeist: `m_pmt_time_object_keep`).

**TS_Fire** — Object hurled toward target position. Two methods:
- `fire(target, power)` — direct impulse: `power * 20 * mass / element_count` per element (burer `fire_all`).
- `fire_t(target, time)` — ballistic: `TransferenceToThrowVel()` computes initial velocity for parabolic flight. Gravity re-enabled. Duration: `FIRE_TIME = 3000ms`.

**TS_None** — Released. Gravity re-enabled, small downward impulse applied.

### 2.4 Burer Telekinesis Flow

**File:** `burer_state_attack_tele_inline.h` (521 lines)

1. **CheckTeleStart()** — Verifies distance to enemy, calls `FindObjects()`.
2. **FindObjects()** — Scans 3 locations (around enemy, around burer, midpoint) via `Level().ObjectSpace.GetNearest()` with `m_tele_find_radius`.
3. **FindFreeObjects()** — Filters candidates (see Section 3).
4. **SelectObjects()** — Sorts by distance to enemy, activates up to `m_tele_max_handled_objects` via `CTelekinesis::activate()`.
5. **ACTION_TELE_STARTED** — Plays `eAnimTelekinesis` animation (slot 0).
6. **ACTION_TELE_CONTINUE** — Holds objects, waits for `TS_Keep` + 1500ms, then picks one to fire.
7. **ACTION_TELE_FIRE** — Calls `fire_t(selected_object, enemy_head, dist / m_tele_fly_velocity)`. Plays `eAnimTeleFire`.
8. **ACTION_WAIT_FIRE_END** — Waits for fire animation. Loops back to CONTINUE or COMPLETED.
9. **Deactivate** — Calls `FireAllToEnemy()` on remaining objects, then `CTelekinesis::deactivate()`.

**Grenade handling:** Separate `HandleGrenades()` scans at 1Hz, grabs active grenades (rotate=false, strength=3.0, height=2.5). Registers `set_destroy_callback` to clean up on detonation.

**Burer config parameters** (`burer.h:99-109`):

| Field | Typical Value | Purpose |
|-------|---------------|---------|
| `m_tele_max_handled_objects` | 3-5 | Max simultaneous grabbed objects |
| `m_tele_time_to_hold` | 3000ms | Hold before first fire |
| `m_tele_max_time` | 10000ms | Total attack duration |
| `m_tele_object_min_mass` | ~5kg | Min grabbable mass |
| `m_tele_object_max_mass` | ~500kg | Max grabbable mass |
| `m_tele_find_radius` | 15m | Object scan radius |
| `m_tele_min_distance` | ~5m | Min dist to enemy to start |
| `m_tele_max_distance` | ~30m | Max dist to enemy to start |
| `m_tele_raise_speed` | ~2.0 | Raise acceleration multiplier |
| `m_tele_fly_velocity` | ~30 m/s | Throw velocity |
| `m_tele_object_height` | ~3m | Target hover height above ground |

### 2.5 Poltergeist Telekinesis Flow

**File:** `poltergeist_telekinesis.cpp` (335 lines)

State machine: `eWait → eStartRaiseObjects → eRaisingObjects → eFireObjects → eWait`

1. **eWait** — Cooldown (`m_pmt_time_to_wait`). When expired, transition to eStartRaiseObjects.
2. **eStartRaiseObjects** — `tele_raise_objects()` called at intervals (`m_pmt_raise_time_to_wait_in_objects`). Raises one object per tick. Until `m_pmt_object_count` reached.
3. **eRaisingObjects** — Hold for `m_pmt_time_to_hold`, then transition to fire.
4. **eFireObjects** — `tele_fire_objects()` fires one Raise/Keep object per tick toward `get_head_position(Actor())`. Interval: `m_pmt_time_to_wait_in_objects`. When all objects fired, back to eWait.

**Key difference from burer:**
- Poltergeist raises objects **one at a time** with delays (more gradual, eerie effect).
- Much higher target height (`m_pmt_object_height = 10m` vs burer's ~3m).
- **Collision damage callback**: `SCollisionHitCallback` attached before firing. Sets `hl = m_pmt_object_collision_damage` (default 0.5) on first collision. Poltergeist explicitly codes damage; burer relies on raw physics velocity.
- **Line-of-sight check**: `trace_object()` ray-pick from object center to actor before accepting candidate. Burer does not trace.

**Poltergeist config** (`poltergeist_telekinesis.cpp:21-35`):

| Field | Default | Purpose |
|-------|---------|---------|
| `m_pmt_radius` | 10m | Find radius |
| `m_pmt_object_min_mass` | 40kg | Min mass |
| `m_pmt_object_max_mass` | 500kg | Max mass |
| `m_pmt_object_count` | 10 | Max objects |
| `m_pmt_time_to_hold` | 3000ms | Hold duration |
| `m_pmt_time_to_wait` | 3000ms | Cycle cooldown |
| `m_pmt_object_height` | 10m | Very high hover |
| `m_pmt_time_object_keep` | 10000ms | Per-object keep |
| `m_pmt_raise_speed` | 3.0 | Raise strength |
| `m_pmt_fly_velocity` | 30 m/s | Throw velocity |
| `m_pmt_object_collision_damage` | 0.5 | Damage multiplier on hit |

---

## 3. Object Selection & Filtering

### 3.1 Shared Filter (Both Burer and Poltergeist)

From `FindFreeObjects()` (burer, `_inline.h:198-225`) and `tele_find_objects()` (poltergeist, `:193-223`):

```cpp
CPhysicsShellHolder* obj = smart_cast<CPhysicsShellHolder*>(candidate);
CCustomMonster* custom_monster = smart_cast<CCustomMonster*>(candidate);
CInventoryItem* itm = smart_cast<CInventoryItem*>(candidate);

// REJECT if:
!obj                                                    // not a physics holder
!obj->PPhysicsShell()                                   // no shell
!obj->PPhysicsShell()->isActive()                       // shell inactive
custom_monster && (!include_corpses || alive)            // living monsters
obj->spawn_ini()->section_exist("ph_heavy")             // flagged as immovable
obj->m_pPhysicsShell->getMass() < min_mass              // too light
obj->m_pPhysicsShell->getMass() > max_mass              // too heavy
obj == monster                                          // self
CTelekinesis::is_active_object(obj)                     // already grabbed
!obj->m_pPhysicsShell->get_ApplyByGravity()             // gravity disabled
itm && itm->IsQuestItem()                              // quest item
```

**Critical observation:** The vanilla engine does **NOT** filter out `CInventoryItem` generically from telekinesis. It only rejects quest items. A burer **can** grab a dropped weapon or ammo box if it has a physics shell and meets the mass range. However, in practice, most inventory items are lighter than `m_tele_object_min_mass` (typical weapons are 2-5kg, ammo boxes < 1kg), so they're filtered by mass.

**For xrRazom** this is a problem — our physics sync already freezes settled inventory items (`freeze_settled_items()` in `xrr_physics_sync.cpp:258`) and `is_physics_prop()` explicitly rejects `CInventoryItem`. If a telekinesis grab unfreezes one, the sync pipeline can't track it. We need an explicit filter.

### 3.2 Burer-Specific

- Searches 3 positions: enemy, burer, midpoint.
- **Grenades** handled separately in `HandleGrenades()` at 1Hz: grabbed with fixed strength=3.0, height=2.5, rotate=false.
- **No LOS check.**

### 3.3 Poltergeist-Specific

- Searches same 3 positions.
- **LOS check:** `trace_object()` does a ray-pick from object center to actor head. Objects without line-of-sight to actor are skipped.
- No grenade handling.

---

## 4. Damage on Impact

### 4.1 Poltergeist — Explicit Collision Callback

`SCollisionHitCallback` (`poltergeist_telekinesis.cpp:290-312`):
- Attached to object's shell before `fire_t()`.
- On first collision where `cs > min_cs * 0.5f`, sets `hl = m_pmt_object_collision_damage`.
- Calls `di->SetInitiated()` to register the damage event.
- Self-removes after first hit.

### 4.2 Burer — Physics Impulse

Burer does **not** attach a collision callback. Damage is purely from physics collision:
- `fire_t()` sets `LinearVel` via ballistic calculation — impact velocity depends on distance and `m_tele_fly_velocity`.
- Engine's standard `PhCollisionDamageReceiver` handles collision damage based on velocity and mass.
- The impulse per element: `power * 20 * mass / element_count` when using `fire()`.

### 4.3 Peer Damage

Telekinesis damage to the **peer's actor** is already handled by `MONSTER_ABILITY_EFFECT` for effects (gravi wave impulse, camera shake) and `PEER_NPC_HIT` for direct damage. The thrown-object impact on a player dummy on the host would trigger a `PEER_ACTOR_HIT`. No special handling needed for damage — the physics impulse on impact against the player dummy on the host side already propagates the hit.

For **NPC hits** by thrown objects: host-side physics handles this locally. The peer doesn't need to know — the NPC mirror's health delta is picked up on the next ALIFE_NPC_STATE_BULK tick.

---

## 5. What Exists in xrRazom Already

### 5.1 Monster Ability Effect System

`MONSTER_ABILITY_EFFECT` (0x32) in `xrr_rpc_monster_ability.h/.cpp`:
- Wire: `source_host_id(u32) + effect_type(u8) + intensity(u8) + param1(f32) + dir_xyz(3×f32)`
- Already handles: `ME_GRAVI_HIT`, `ME_PSY_START/END`, `ME_VAMPIRE_START/END`, `ME_GRAVI_PREPARE/END`, `ME_STOMP_HIT`, `ME_POLTER_FLAME`.
- **No telekinesis effect types defined yet.**

### 5.2 Monster Ability Enum (AI Slot)

`MonsterAbility` in `xrr_ai_flags.h:57-75`:
- Occupies the `slot` byte in AI state broadcasts.
- **No `MA_BURER_TELE*` or `MA_POLTER_TELE*` values defined yet.**
- Burer `eAnimTelekinesis` / `eAnimTeleFire` animations are **not** currently mapped to any MonsterAbility value.

### 5.3 Physics Sync Infrastructure

- `PHYS_STATE_BULK` (0x47) — host broadcasts position/velocity corrections at 10 Hz for `is_physics_prop()` objects.
- `PHYS_IMPULSE` (0x48) — bidirectional impulse events.
- `JOIN_PHYS_OBJECTS` (0x49) — join-time bulk for displaced physics objects.
- `is_physics_prop()` **explicitly rejects** `CInventoryItem` objects.
- `freeze_settled_items()` freezes settled inventory items (disables gravity, collision).

### 5.4 Existing Burer/Poltergeist Sync

- Burer **gravi attack**: `MA_BURER_GRAVI_PREP` + `MA_BURER_GRAVI_FIRE` abilities are synced. `ME_GRAVI_HIT` + `ME_GRAVI_PREPARE` effects synced.
- Burer **shield**: `MA_BURER_SHIELD` synced via ability slot. Visual particles and damage blocking replicated.
- Burer **anti-aim**: `MA_BURER_ANTIAIM` synced.
- Poltergeist **flame**: `MA_POLTER_FLAME` ability synced. `ME_POLTER_FLAME` effect creates particles on peer.
- **Telekinesis: NOT synced at all.**

---

## 6. Inventory Item Safety Constraint

### 6.1 The Rule

**Inventory items (weapons, ammo, artifacts, outfits, food, etc.) must NEVER be lifted by telekinesis in xrRazom.** They must remain static and lootable.

### 6.2 Why This Matters

1. `is_physics_prop()` in `xrr_physics_sync.cpp` rejects `CInventoryItem`. If an item gets grabbed and moved by telekinesis, the peer won't see it move — it stays at the old position on the peer side, creating a desync.
2. `freeze_settled_items()` actively freezes inventory items. If telekinesis unfreezes one (by calling `set_ApplyByGravity(FALSE/TRUE)`), the freeze loop will fight it.
3. If a grabbed item gets destroyed on impact, the peer still sees it at the old position. Item sync (`WORLD_ITEM_REMOVE`) would need to handle this — messy and unnecessary.
4. Items flying around create looting races and confusion.

### 6.3 Vanilla Filter Gap

The vanilla engine does **not** generically filter `CInventoryItem` from telekinesis — it only blocks quest items. Mass filtering usually catches most items (weapons are 2-5kg, typical `min_mass` is 5-40kg), but heavy items like certain artifacts, heavy weapons, or explosive items could slip through.

### 6.4 Required Fix

Add an explicit `CInventoryItem` rejection to **both** `FindFreeObjects()` (burer) and `tele_find_objects()` (poltergeist):

```cpp
// Already have:
CInventoryItem* itm = smart_cast<CInventoryItem*>(candidate);
// Currently only checks: (itm && itm->IsQuestItem())
// Must add: itm  (reject ALL inventory items, not just quest items)
```

**Where to patch:**
- `burer_state_attack_tele_inline.h` line 220: change `(itm && itm->IsQuestItem())` to `itm`
- `poltergeist_telekinesis.cpp` line 213: change `(itm && itm->IsQuestItem())` to `itm`

This is a single-player behavior change. Vanilla burers/poltergeists could theoretically grab heavy non-quest inventory items. After this patch, they never can. This is acceptable — it prevents edge-case weirdness even in single-player (player drops a heavy weapon, burer yeets it across the map — bad UX).

---

## 7. Sync Strategy

### 7.1 Design Philosophy

Host is authoritative for telekinesis. The host's `CTelekinesis` system runs the physics. The peer **mirrors the visual effect** — objects rise, hover, spin, fly. The peer does NOT run `CTelekinesis` locally for mirror monsters.

Since the existing `PHYS_STATE_BULK` already broadcasts position/velocity for `is_physics_prop()` objects at 10 Hz, objects under telekinetic control are **already being corrected** by the physics sync pipeline. The main things missing are:

1. **Gravity override**: Grabbed objects have gravity disabled. The peer needs to know this so the object doesn't fall on the peer side between physics corrections.
2. **Visual effects**: Particle on grabbed object, sounds.
3. **State transitions**: Peer needs to know when an object is grabbed (raise effect) and when it's fired (re-enable gravity, stop particles).

### 7.2 Message Design

#### Option A: Piggyback on PHYS_STATE_BULK (Recommended)

The simplest approach: add a **1-bit flag** to the existing `PHYS_STATE_BULK` entry indicating "this object's gravity is disabled (telekinesis hold)". The peer already receives position/velocity corrections. On seeing the flag:
- Disable gravity on local shell (mirrors host).
- When flag disappears (gravity re-enabled on host), re-enable gravity locally.

**Pros:** No new message type. Minimal wire overhead (1 bit per physics entry). Object positions already being sent.
**Cons:** Doesn't cover visual effects (particles, sounds). 10Hz correction might look choppy for the smooth raise phase.

#### Option B: Dedicated TELE_STATE Message (Recommended)

New message `TELE_GRAB` (host → peers) and `TELE_RELEASE` (host → peers):

**TELE_GRAB:**
```
monster_host_id  : u32   // which monster is grabbing
object_host_id   : u16   // which object is grabbed (uses ID translation)
target_height    : f32   // hover altitude (Position.y + height)
```

**TELE_RELEASE:**
```
object_host_id   : u16   // released object
fire_target      : vec3  // (0,0,0) = passive release, else = fire target
fire_velocity    : f32   // throw velocity (0 = passive release)
```

On TELE_GRAB, peer:
- Looks up local object via ID translation.
- Disables gravity on shell.
- Applies upward physics forces to match host (or simply lerps to corrections from PHYS_STATE_BULK).
- Starts hold particle + hold sound.

On TELE_RELEASE, peer:
- Re-enables gravity.
- If fire target != zero: applies ballistic velocity toward target (mirrors host's `fire_t()`). Or simply lets the PHYS_STATE_BULK correction drive the object.
- Stops particle + plays throw sound.

**Pros:** Clean lifecycle. Peer knows exactly when objects enter/leave telekinetic state. Can drive visuals (particles, sounds) correctly.
**Cons:** Extra messages. Must handle edge cases (object destroyed while grabbed, monster dies mid-tele).

#### Option C: Hybrid (Best)

Use **Option B** for lifecycle events (grab, release/fire) and **piggyback on PHYS_STATE_BULK** for position tracking. This gives:
- Clean visual transitions (particles on/off, sounds).
- No need for the peer to simulate `CTelekineticObject` locally — PHYS_STATE_BULK drives position.
- Gravity override communicated explicitly.

### 7.3 Recommended Approach: Option C (Hybrid)

New wire types needed:

| Name | Code | Direction | Reliability | Purpose |
|------|------|-----------|-------------|---------|
| `TELE_GRAB` | 0x52 | host → all | reliable | Object grabbed by telekinesis |
| `TELE_RELEASE` | 0x53 | host → all | reliable | Object released or fired |

**TELE_GRAB wire format:**
```
monster_host_id : u32    // grabbing monster (for particle/sound lookup)
object_host_id  : u16    // grabbed object
target_height   : f32    // target hover altitude
```

**TELE_RELEASE wire format:**
```
object_host_id  : u16    // released object
release_type    : u8     // 0 = passive drop, 1 = fire
fire_target_x   : f32    // (only if release_type == 1)
fire_target_y   : f32
fire_target_z   : f32
fire_time       : f32    // time-of-flight for ballistic calc
```

**Peer-side on TELE_GRAB:**
1. Resolve `object_host_id` to local ID via `XrrMirrorRegistry`.
2. Find local `CPhysicsShellHolder*`.
3. Disable gravity: `shell->set_ApplyByGravity(FALSE)`.
4. Store in a local `xr_map<u16, TeleGrabInfo>` tracking active grabs.
5. Start particle (`particle_tele_object` from monster section) and hold sound.

**Peer-side on TELE_RELEASE:**
1. Find in local grab map.
2. Stop particle, stop hold sound.
3. Re-enable gravity: `shell->set_ApplyByGravity(TRUE)`.
4. If fire:
   - Compute `TransferenceToThrowVel()` from current position to fire target with `fire_time`.
   - `shell->set_LinearVel(vel)`.
   - Play throw sound.
5. Remove from grab map.
6. **Alternatively**: skip the fire velocity entirely and let the next PHYS_STATE_BULK correction drive it. Simpler but may look delayed by up to 100ms.

**Position tracking**: No new messages. `PHYS_STATE_BULK` already sends position + velocity every 100ms for these objects. Because gravity is disabled on the peer, the object won't fall between corrections — it will drift upward during the raise phase (small mismatch, but corrections keep it in sync).

**Join-time state**: If a peer joins while telekinesis is active, send `TELE_GRAB` for all currently grabbed objects as part of the join sync. This is a small addition to the join sequence — iterate the monster's `CTelekinesis::objects` vector and send one `TELE_GRAB` per entry. Release events will fire naturally when the attack ends.

---

## 8. Monster Ability Integration

### 8.1 New MonsterAbility Values

Add to `xrr_ai_flags.h`:

```cpp
MA_BURER_TELE     = 0x10,  // burer telekinesis active (holding/firing objects)
MA_POLTER_TELE    = 0x11,  // poltergeist telekinesis active
```

These drive the burer/poltergeist mirror's animation on the peer side:
- `MA_BURER_TELE` → play `eAnimTelekinesis` (hold) or `eAnimTeleFire` (fire).
- `MA_POLTER_TELE` → poltergeist has no distinct tele animation (it's invisible), but the ability flag prevents other animation overrides from conflicting.

### 8.2 Hook Points in Engine Code

**Burer — where to set `xrr_ability`:**

The burer's `CStateBurerAttackTele::execute()` drives the state machine. We need to set `object->xrr_ability` at transitions:

| Action | Set `xrr_ability` to |
|--------|---------------------|
| `ACTION_TELE_STARTED` | `MA_BURER_TELE` |
| `ACTION_TELE_CONTINUE` | `MA_BURER_TELE` |
| `ACTION_TELE_FIRE` | `MA_BURER_TELE` |
| `ACTION_WAIT_FIRE_END` | `MA_BURER_TELE` |
| `deactivate()` / `finalize()` | `MA_NONE` |

**Burer — where to send TELE_GRAB / TELE_RELEASE:**

| Event | Location | Action |
|-------|----------|--------|
| Object activated | `SelectObjects()` → after `CTelekinesis::activate()` | Send `TELE_GRAB` per object |
| Object fired | `ExecuteTeleFire()` → after `fire_t()` | Send `TELE_RELEASE` (fire) for that object |
| All fired on deactivate | `FireAllToEnemy()` → after each `fire_t()` | Send `TELE_RELEASE` (fire) per object |
| State deactivated without fire | `deactivate()` | Send `TELE_RELEASE` (passive) for any remaining |
| Grenade grabbed | `HandleGrenades()` → after `activate()` | Send `TELE_GRAB` |
| Grenade destroyed | `OnGrenadeDestroyed()` | Send `TELE_RELEASE` (passive) |
| Object removed by validation | `CTelekinesis::PhTune` / `clear_notrelevant` | Send `TELE_RELEASE` (passive) |

**Poltergeist — where to set `xrr_ability`:**

| State | Set `xrr_ability` to |
|-------|---------------------|
| `eStartRaiseObjects` | `MA_POLTER_TELE` |
| `eRaisingObjects` | `MA_POLTER_TELE` |
| `eFireObjects` | `MA_POLTER_TELE` |
| `eWait` | `MA_NONE` |

**Poltergeist — where to send TELE_GRAB / TELE_RELEASE:**

| Event | Location | Action |
|-------|----------|--------|
| Object raised | `tele_raise_objects()` → after `CTelekinesis::activate()` | Send `TELE_GRAB` |
| Object fired | `tele_fire_objects()` → after `fire_t()` | Send `TELE_RELEASE` (fire) |

### 8.3 xrr_ability Lifetime

The `xrr_ability` field is read every AI broadcast tick (in `derive_monster_ability()`). It must be:
- Set to `MA_BURER_TELE`/`MA_POLTER_TELE` when telekinesis starts.
- Reset to `MA_NONE` when telekinesis deactivates.
- The broadcast picks it up automatically — no special send logic needed.

---

## 9. Edge Cases

### 9.1 Monster Dies Mid-Telekinesis

Burer's `critical_finalize()` calls `deactivate()`, which calls `FireAllToEnemy()` + `CTelekinesis::deactivate()`. All objects get released and gravity re-enabled. On death, the AI state cleans up.

**Peer sync:** The mirror death handling should also clean up local grab state. When a mirror NPC dies, iterate and clear all entries in the local tele grab map associated with that monster.

### 9.2 Object Destroyed While Grabbed

`CTelekinesis::PhTune()` calls `clear_notrelevant()` which uses `RemovePred()` to detect destroyed/invalid objects and removes them. The TELE_RELEASE for that object needs to be sent.

**Hook:** Override `clear_notrelevant()` or add a check in `PhTune()` — if an object is removed, send `TELE_RELEASE` (passive) for it.

### 9.3 Peer Joins Mid-Telekinesis

On join sync, iterate all online monsters that inherit CTelekinesis. For each active telekinetic object, send a `TELE_GRAB` in the join bulk. The `PHYS_STATE_BULK` / `JOIN_PHYS_OBJECTS` will handle current positions.

### 9.4 Grabbed Object Goes Out of Physics Sync Range

`PHYS_STATE_BULK` has a distance filter (objects too far from any player are skipped). Telekinetic objects must be force-included regardless of distance. Add a check: if object is in any monster's `CTelekinesis::objects` vector, always include in bulk broadcast.

### 9.5 Multiple Monsters Grabbing Same Object

`CTelekinesis::is_active_object()` prevents this on the host. No special peer handling needed.

### 9.6 Poltergeist Collision Damage Callback

The `SCollisionHitCallback` is set on the host before firing. On the peer, we don't need to replicate this — damage to the peer's actor from impact is handled by the host (the thrown object hits the player dummy on the host, generating `PEER_ACTOR_HIT`). The peer just sees the object fly and hears the impact.

### 9.7 Gravity Toggle Race

When TELE_GRAB arrives, the peer disables gravity. Between this and the next PHYS_STATE_BULK, the object might drift. This is acceptable — the correction comes within 100ms. For smoother raise, the peer could apply a gentle upward force locally, but this adds complexity for minimal visual gain.

---

## 10. Visual Effects on Peer

### 10.1 Particles

**Burer:** `particle_tele_object` (from burer ltx section, stored on `CBurer`). Started via `StartTeleObjectParticle()`, stopped via `StopTeleObjectParticle()`.

Peer needs to:
- On TELE_GRAB: look up the mirror monster, get its `particle_tele_object`, create particle on the grabbed object.
- On TELE_RELEASE: stop particle on the object.

**Poltergeist:** No visible telekinesis particle (poltergeist is invisible). Objects just float and fly. No per-object particle needed.

### 10.2 Sounds

**Burer:**
- `sound_tele_hold` — looped positional sound on grabbed object (set via `set_sound()` on CTelekineticObject).
- `sound_tele_throw` — one-shot when fired.
- `eMonsterSoundTeleAttack` — monster vocalization on fire.

Peer needs:
- On TELE_GRAB: start hold sound at object position. Update position each frame (or let sound engine handle 3D tracking).
- On TELE_RELEASE (fire): stop hold sound, play throw sound.

**Poltergeist:**
- `m_sound_tele_hold` / `m_sound_tele_throw` — same pattern.

### 10.3 Monster Animations

Already handled by the `xrr_ability` → `MonsterAbility` → peer animation override system. Burer will play `eAnimTelekinesis`/`eAnimTeleFire`. Poltergeist animations are N/A (invisible monster).

---

## 11. Implementation Plan

### Phase 1: Safety — Block Inventory Items from Telekinesis

**Files to modify:**
- `src/xrGame/ai/monsters/burer/burer_state_attack_tele_inline.h` (line 220)
- `src/xrGame/ai/monsters/poltergeist/poltergeist_telekinesis.cpp` (line 213)

**Change:** Replace `(itm && itm->IsQuestItem())` with `itm` in the filter condition.

**Risk:** Low. Behavioral change only affects edge cases where heavy non-quest inventory items were near a burer/poltergeist.

### Phase 2: MonsterAbility Values + Animation

**Files to modify:**
- `src/xrGame/xrRazom/ai/xrr_ai_flags.h` — add `MA_BURER_TELE`, `MA_POLTER_TELE`
- `src/xrGame/ai/monsters/burer/burer_state_attack_tele_inline.h` — set `xrr_ability` at state transitions
- `src/xrGame/ai/monsters/poltergeist/poltergeist_telekinesis.cpp` — set `xrr_ability` at state transitions
- `src/xrGame/xrRazom/mirror/xrr_mirror_apply.cpp` — handle new ability values (drive animations)
- `src/xrGame/xrRazom/ai/xrr_ai_broadcast.cpp` — detect tele states in `derive_monster_ability()` (may need explicit check, since tele state is in the AI state machine, not a simple flag)

### Phase 3: TELE_GRAB / TELE_RELEASE Messages

**Files to modify:**
- `src/xrGame/xrRazom/net/xrr_net_rpc.h` — add `TELE_GRAB = 0x52`, `TELE_RELEASE = 0x53`
- `src/xrGame/xrRazom/net/xrr_net_rpc.cpp` — dispatch cases
- New file or extend `xrr_rpc_monster_ability.cpp` — writer + handler functions

**Hook insertion points (host-side senders):**
- `burer_state_attack_tele_inline.h` → `SelectObjects()`, `ExecuteTeleFire()`, `FireAllToEnemy()`, `deactivate()`, `HandleGrenades()`, `OnGrenadeDestroyed()`
- `poltergeist_telekinesis.cpp` → `tele_raise_objects()`, `tele_fire_objects()`
- `telekinesis.cpp` → `clear_notrelevant()` (or PhTune) for destroyed-while-grabbed cleanup

**Peer-side handler:**
- Local state: `xr_map<u16, TeleGrabInfo>` (local_object_id → {monster_mirror_id, particle, sound})
- On TELE_GRAB: resolve IDs, disable gravity, start effects
- On TELE_RELEASE: re-enable gravity, optionally apply fire velocity, stop effects
- Cleanup on mirror death / disconnect / session reset

### Phase 4: Join-Time Sync

**Files to modify:**
- `src/xrGame/xrRazom/net/xrr_rpc_join.cpp` or `xrr_net_send_level.cpp` — iterate online monsters with active telekinesis, send TELE_GRAB bulk

### Phase 5: Visual Polish

- Particle creation on peer for burer tele objects
- Sound hold/throw on peer
- Possible: gentle upward force during TS_Raise on peer for smoother visual (instead of relying solely on PHYS_STATE_BULK corrections)

---

## 12. Testing Scenarios

1. **Burer grabs 3 barrels, throws them one by one at host → peer sees all 3 rise, hover, fly**
2. **Poltergeist raises objects one at a time → peer sees gradual lift**
3. **Burer dies while holding objects → peer sees objects fall**
4. **Object destroyed while grabbed (e.g., explosive barrel) → peer removes particle, object despawns**
5. **Peer joins while burer is mid-attack → peer sees currently grabbed objects in their elevated positions**
6. **Heavy weapon on ground near burer → burer does NOT grab it (inventory item filter)**
7. **Grenade thrown near burer → burer grabs and throws it back (if grenade sync is relevant)**
8. **Two burers near each other → no double-grab of same object**
9. **Distance: burer grabs objects far from peer → still synced (force-included in PHYS_STATE_BULK)**
10. **Poltergeist fire damage → peer actor hit is handled by PEER_ACTOR_HIT from host side**

---

## 13. Wire Budget

Per telekinesis attack cycle:
- **TELE_GRAB**: ~10 bytes × max 5 objects = 50 bytes (reliable, one-time)
- **TELE_RELEASE**: ~22 bytes × max 5 objects = 110 bytes (reliable, one-time)
- **PHYS_STATE_BULK**: already being sent for these objects (no additional cost)
- **MonsterAbility**: already in AI broadcast (slot byte, no additional cost)

Total overhead per attack cycle: ~160 bytes reliable. Negligible.

---

## 14. Files Reference

| File | Lines | What |
|------|-------|------|
| `ai/monsters/telekinetic_object.h` | 83 | CTelekineticObject: state enum, fields, lifecycle methods |
| `ai/monsters/telekinetic_object.cpp` | 309 | State transitions, raise/keep/fire physics, RAISE_MAX_TIME=5s, FIRE_TIME=3s |
| `ai/monsters/telekinesis.h` | 83 | CTelekinesis manager: activate, deactivate, fire_all, fire_t, schedule_update |
| `ai/monsters/telekinesis.cpp` | 247 | Manager impl, PhDataUpdate (per-step forces), PhTune (cleanup), RemovePred |
| `ai/monsters/burer/burer.h` | 183 | CBurer: inherits CTelekinesis, config params (m_tele_*), GraviObject, particles/sounds |
| `ai/monsters/burer/burer_state_attack_tele.h` | 70 | CStateBurerAttackTele: action enum, state fields |
| `ai/monsters/burer/burer_state_attack_tele_inline.h` | 521 | Full state machine: FindObjects, SelectObjects, ExecuteTeleFire, HandleGrenades |
| `ai/monsters/poltergeist/poltergeist_telekinesis.cpp` | 335 | CPolterTele: state machine, tele_find_objects, tele_raise_objects, SCollisionHitCallback |
| `xrRazom/net/xrr_rpc_monster_ability.h` | 43 | MonsterEffectType enum, send/broadcast/cleanup API |
| `xrRazom/net/xrr_rpc_monster_ability.cpp` | 550 | Gravi wave sim, psy/vampire/stomp/flame handlers |
| `xrRazom/ai/xrr_ai_flags.h` | 76 | AiFlagBit, MonsterAbility enum, MonsterIdleAction |
| `xrRazom/ai/xrr_ai_broadcast.cpp` | ~400 | derive_monster_ability(), AI state broadcasting |
| `xrRazom/sync/xrr_physics_sync.cpp` | ~870 | is_physics_prop(), PHYS_STATE_BULK, PHYS_IMPULSE, freeze_settled_items |
| `xrRazom/net/xrr_net_rpc.h` | 134 | XrrMsgType enum (next free: 0x52) |
