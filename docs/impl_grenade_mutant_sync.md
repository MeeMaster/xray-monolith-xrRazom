# Implementation Prompt — Grenade Throw Sync + Monster Attack Sync

> Self-contained prompt for an external LLM. The implementer must read every referenced file:line
> before writing a single line of code.
>
> **Prerequisite:** NPC weapon fire sync (docs/impl_npc_fire_sync.md) must be merged first.
> The `SendHitAllowed()` guard from that task also covers monster melee hits on the peer.

---

## Part 1 — Grenade Throw Sync ✅ SHIPPED

### What was built

`XrrMsgType::GRENADE_THROW = 0x21` reliable message, host → all peers — for **NPC** throws.
Grenade arcs and detonates correctly on the peer. Fully C++-side — no Lua involved.

A second message `XrrMsgType::PLAYER_GRENADE_THROW = 0x24` (peer → host → all peers, reliable)
covers **actor (player)** throws end-to-end: arc + detonation on remote sides, and proxy stalker
plays the throw torso animation. Charged-throw windup syncs through the existing PLAYER_STATE
flags byte (FLAG_RELOAD repurposed for `CMissile::eReady`). See "Part 1b" below.

### Wire format (as shipped)

| Field | Type | Notes |
|-------|------|-------|
| thrower_host_id | u32 | server ID of the throwing stalker |
| grenade_section | str | e.g. `"grenade_f1"` |
| ox, oy, oz | f32 × 3 | throw origin (`computed_throw_position()` on the host stalker) |
| vx, vy, vz | f32 × 3 | throw velocity (`throw_velocity()` on the host stalker) |

### Files changed

- `src/xrGame/xrRazom/net/xrr_net_rpc.h` — `GRENADE_THROW = 0x21` in `XrrMsgType` enum
- `src/xrGame/xrRazom/net/xrr_net_manager.h` — `send_grenade_throw()` declaration; `PendingPeerGrenade` struct; `m_pending_peer_grenades` queue
- `src/xrGame/xrRazom/sync/xrr_mirror_send.cpp` — `send_grenade_throw()` writer + free function `xrr_send_grenade_throw()` called from Missile.cpp
- `src/xrGame/xrRazom/net/xrr_rpc_alife.cpp` — `GRENADE_THROW` dispatch: reads packet, looks up mirror, queues `PendingPeerGrenade`
- `src/xrGame/xrRazom/sync/xrr_mirror_registry.cpp` — `drain_pending_grenades()`: Phase 1 spawns via `alife()->spawn_item(sec, pos, lvid, gvid, u16(-1), true)`, Phase 2 finds CObject and calls `peer_activate_throw()`
- `src/xrGame/xrRazom/core/xrr_engine_bridge.h` — `xrr_send_grenade_throw()` declaration
- `src/xrGame/Missile.cpp` — hook in `CMissile::Throw()` (fires when NPC, not actor, throws); new `CMissile::peer_activate_throw()` function
- `src/xrGame/Missile.h` — `peer_activate_throw()` declaration; `computed_throw_position()` / `throw_velocity()` accessors on `CAI_Stalker`

### Key non-obvious findings

**Hook point**: `CMissile::Throw()` in `Missile.cpp`, not `stalker_combat_actions.cpp`. The
stalker's throw system sets up `computed_throw_position()` and `throw_velocity()` on the `CAI_Stalker`
before calling `Throw()`. At the hook point `H_Parent()` is still the stalker, so both accessors
are valid. Guard: `!smart_cast<CActor*>(H_Parent())` skips player throws.

**Origin + velocity sent by host, not target position**: The peer does not recompute trajectory
from the mirror stalker. The host sends `st->computed_throw_position()` and `st->throw_velocity()`
directly. The peer uses them verbatim.

**`CPhysicItem::net_Spawn` creates a zero-velocity shell for world items**: When `spawn_item` is
called with `u16(-1)` (no parent), `ID_Parent = 0xffff`, and `CPhysicItem::net_Spawn` calls
`setup_physic_shell()` — creating a dormant physics shell before `peer_activate_throw` can run.
The old early-return `if (m_pPhysicsShell) return;` silently skipped the throw activation.
Fix: replace the early return with `deactivate_physics_shell()` to destroy the zero-velocity
shell first. See `Missile.cpp:peer_activate_throw`.

**`processing_activate()` + `set_destroy_time()` required**: Without `processing_activate()`,
`shedule_Update` is never called and the fuse never checks. Without `set_destroy_time()`,
`m_dwDestroyTime` stays at `0xffffffff` (never expires). Both mirror `CGrenade::Throw()` lines
196+201.

---

## Part 1b — Player (actor) grenade throw sync ✅ SHIPPED 2026-04-26

Mirrors actor grenade throws to the player dummy on every other side (peer → host → all peers).
Grenade arc, detonation, and proxy stalker throw torso animation (instant + charged) all work.

### Wire format — `PLAYER_GRENADE_THROW = 0x24`

| Field | Type | Notes |
|-------|------|-------|
| sender_netid | u64 | identifies the player dummy via `player_dummy_host_id` / `player_dummy_client_id` (same scheme as PLAYER_STATE) |
| grenade_section | str | e.g. `"grenade_f1"` |
| ox, oy, oz | f32 × 3 | throw origin = `m_throw_matrix.c` |
| vx, vy, vz | f32 × 3 | throw velocity = `m_throw_direction.normalized() × m_fake_missile->m_fThrowForce + parent_character_velocity` (matches `activate_physic_shell` exactly) |

Reliability: **reliable** on both legs. Hook point is `CMissile::Throw()` actor branch — same
function as the NPC hook, but switching on `smart_cast<CActor*>(H_Parent())`.

### Charged-throw windup sync — repurposed flag bit

Player avatars don't have a missile-state byte on the wire. Instead, when the local actor's
active item is a CMissile in `eReady` state (charge held), `derive_player_flags` sets
`FLAG_RELOAD` (otherwise unused for missiles since `CWeapon::eReload` doesn't apply). Receiver's
`apply_firing_state` branches on active-item type:

- Rising edge + missile active → `OnStateSwitch(eThrowStart)` → proxy plays windup, settles in `eReady`
- Falling edge → `OnStateSwitch(eIdle)` → return to idle (canceled charge)

Only `eReady` is flagged; instant-throw transitions (`eIdle → eThrowStart → eThrow`) flicker too
briefly to bother and would race the `PLAYER_GRENADE_THROW` `eThrow` override.

### Why we bypass `SwitchState` and force `make_inactual`

Three engine quirks make naive state transitions unreliable on a stalker-held missile:

1. **`SwitchState` is async + gated.** `CHudItem::SwitchState` queues a `GE_WPN_STATE_CHANGE`
   event and only fires it when `Local() && !getDestroy()`. Both intermittently leave the proxy
   missile stuck mid-animation across sequential throws. We call `OnStateSwitch(newState, oldState)`
   directly for an immediate, unconditional state change.

2. **`OnAnimationEnd` doesn't fire on the proxy** because `player_hud::motion_length` returns 0
   when the missile has no HUD model attached. `m_bStopAtEndAnimIsRunning` stays false in
   `CHudItem::UpdateCL`, so the state machine never advances `eThrow → eThrowEnd → eShowing →
   eIdle`. We pre-step through `OnStateSwitch(eIdle, current)` before the next state to guarantee
   a real state delta.

3. **Stalker grenade torso animations carry `esmStopAtEnd`.** The blend stays at the final frame
   and the play callback never fires — `CStalkerAnimationPair::on_animation_end` doesn't run, so
   `m_actual` stays `true`. Subsequent `play_torso → animation(motion)` for the same MotionID
   short-circuits in `play()` with `if (actual()) return;` — no replay. We force
   `st->animation().torso().make_inactual()` after every state transition so the next
   `play_torso` actually issues the `PlayCycle`.

### `spawn_fake_missile` mirror guard — the long-RMB-charge bug

`CMissile::spawn_fake_missile` is called from `OnAnimationEnd(eThrowStart)` — *only* when the
windup animation actually completes (long RMB hold scenario). On host-side throws, this is the
correct hand-off: a fake CMissile is spawned with `parent = held_missile_id`, and at the moment
of release `Throw()` sends `GE_OWNERSHIP_REJECT` to detach it as the flying grenade.

On the proxy this is wrong twice over:

- We already spawned the visible flying grenade ourselves via `PLAYER_GRENADE_THROW`
- The fake-missile alife child + the cleanup at the end of the throw cycle pulled the proxy's
  slot-3 entry along with it, breaking subsequent throws (slot 3 emptied, `ActiveItem()` null)

Fix: early-return in `spawn_fake_missile` when `H_Parent()` is a mirror NPC. Same guard pattern
already used in `CMissile::Throw()`.

### Files changed (player throw sync)

- `src/xrGame/xrRazom/net/xrr_net_rpc.h` — `PLAYER_GRENADE_THROW = 0x24`
- `src/xrGame/xrRazom/net/xrr_net_manager.h` — `send_player_grenade_throw()` declaration
- `src/xrGame/xrRazom/core/xrr_engine_bridge.h` — `xrr_send_player_grenade_throw()` declaration (primitive params, no Fvector forward-decl)
- `src/xrGame/xrRazom/sync/xrr_mirror_send.cpp` — writer + bridge function
- `src/xrGame/xrRazom/net/xrr_rpc_player_sync.cpp` — handler: queue PendingPeerGrenade, drive proxy CMissile through `eIdle → eThrow`, `make_inactual`
- `src/xrGame/xrRazom/sync/xrr_player_sync.cpp` — `derive_player_flags` CMissile branch (FLAG_RELOAD on eReady)
- `src/xrGame/xrRazom/sync/xrr_mirror_apply.cpp` — `apply_firing_state` CMissile branch for FLAG_RELOAD edges
- `src/xrGame/Missile.cpp` — actor branch in `Throw()`; mirror guards in `Throw()` and `spawn_fake_missile`

### Diagnostic gotchas (kept for future reference)

- `inventory().ActiveItem()` returning null after a few throws was the symptom of the
  `spawn_fake_missile` issue — the alife cleanup was destroying the proxy's slot-3 grenade. Once
  the guard was added, no recovery code is needed.
- The stalker animation manager calls `fill_object_info()` to populate `m_missile` from
  `inventory().ActiveItem()`. If `ActiveItem()` isn't a CMissile, `m_missile` is null and
  `assign_torso_animation` falls through to `weapon_animation` or `unknown_object_animation`. The
  proxy needs a real CMissile in slot 3 (provided by the existing `ensure_mirror_weapon` path
  triggered by PLAYER_EQUIPPED) for any of this to work.

---

## Part 2 — Monster Melee Attack Sync

### Bug / Task

Mirror monsters on the peer client stand still during combat. The host monster's attack animations
are not replicated: the peer sees no strike animation, no hit sound, and no visual impact. The
peer player also takes no damage from a mirror monster's attack (which is correct for damage but
wrong for audio/visual feedback when the actual host-side damage event arrives).

### Root cause

`derive_flags_monster()` in `xrr_ai_broadcast.cpp:111` only encodes velocity tier (run/sprint).
There is no attack-state bit in the flags byte and no separate attack-event message. The peer
never knows when the host monster transitions into an attack animation.

Monster attacks go through the monster AI planner's combat actions — class names vary by monster
type (e.g. `CControllerAttack`, `CControllerFire` for Controllers; direct melee callbacks for
dogs/boars). The attack is tied to a specific animation played by the monster's script animator.
Unlike stalker weapon fire (`IsWorking()` on `CWeapon`), there is no single cross-monster boolean
for "currently attacking."

This is architecturally different from weapon fire sync in two ways:
- No `IsWorking()`-equivalent to check per-tick on all monster types
- Attack impact matters for audio/visual effect but damage is already host-authoritative; the
  peer just needs the animation cue

### Fix approach

**Option A (state-based, preferred for consistency):** Add `FLAG_ATTACKING = 0x40` to
`derive_flags_monster()`. For each concrete monster type, find the equivalent of `IsWorking()` —
typically a `bAttack` or `is_attacking()` method on the specific monster class or its movement
manager. Set the bit when any attack action is active. On the peer, detect the rising edge of
`FLAG_ATTACKING` in the `ALIFE_NPC_STATE_BULK` handler and call the attack animation equivalent.
For `CBaseMonster`, this would be triggering the correct attack animation via the script animation
system (same Layer 3 approach as NPC script anims).

**Option B (event-based):** Add `MONSTER_ATTACK = 0x22` (reliable) as a one-shot event sent at
the moment a monster commits to an attack. Payload: `host_id (u32) + attack_type (u8)`. Peer
plays the corresponding attack animation. Simpler but requires hooking monster attack initiation
points per monster type.

**Recommendation:** Option A first — reuses the existing infrastructure without a new message.
Option B can be layered on top if animation timing needs to be more precise.

### Wire format change (Option A)

No new message. Add `FLAG_ATTACKING = 0x40` to the `AiFlagBit` anonymous enum in
`xrr_ai_broadcast.cpp:63`. Existing `flags` byte in `ALIFE_NPC_STATE_BULK` carries it.

### Files to investigate before implementing

The implementer must read these files to find monster attack state before writing any code:

1. `src/xrGame/BaseMonster/base_monster.h` — look for `bAttack`, `is_in_attack_state()`,
   `m_attack_manager`, or any `CMonsterAttackManager` member
2. `src/xrGame/BaseMonster/base_monster.cpp` — UpdateCL and controller/attack state transitions
3. `src/xrGame/ai/dog/dog.cpp` (or `cs_dog.cpp`) — typical melee monster attack trigger point
4. `src/xrGame/ai/controller/controller_attack.cpp` — controller attack state example
5. `xrr_ai_broadcast.cpp:111–122` — `derive_flags_monster()` to understand what's accessible on
   `CBaseMonster*` today

Only after reading all five should the implementer attempt the `FLAG_ATTACKING` check — the exact
method name differs per monster class and may not exist on the base class.

### Constraints (must not violate)

All constraints from `docs/impl_npc_fire_sync.md` apply equally here, plus:

- Do not call `Local()` / `Remote()` to gate monster logic — use `xrr_is_mirror_npc(id)`.
- The `SendHitAllowed()` guard added in NPC fire sync also covers monster melee hits from mirrors.
  Do not add a separate guard.
- Monster attack animation replay on the peer uses the existing Layer 3 script-anim infrastructure
  (`ALIFE_NPC_SCRIPT_ANIM` message). Do not bypass it with a new particle/sound call.
- `XrrMsgType` next free slot: `0x21` for `GRENADE_THROW`, `0x22` for `MONSTER_ATTACK` (if
  Option B is chosen). Do not reuse or skip values.

### Acceptance / verification

**Build command:** `build.ps1`

**Grenade throw — log lines to watch for:**
```
[xrRazom] send_grenade_throw host=<id> section=hand_grenade_f1 pos=(...) vel=(...)
[xrRazom] OnGrenadeThrow received section=hand_grenade_f1
```
Pass criteria: peer sees grenade arc and explosion when host NPC throws a grenade. No explosion
damage to peer from mirror grenade.

**Monster attack — log lines:**
```
[xrRazom][monster-flags] ATTACKING rising edge mirror=<id> host=<id>
```
Pass criteria: peer sees strike animation on a mirror dog/mutant when the host monster attacks.
Peer is not damaged by mirror melee hits (covered by `SendHitAllowed` guard from Phase C).

### Out of scope

- Grenade explosion radius damage to peer entities from mirror grenades — covered by
  `SendHitAllowed` guard (Phase C from NPC fire sync).
- Psy-attacks by Controllers, Bloodsuckers, Poltergeists — separate system (psy-hits use a
  different hit path). Deferred.
- Monster death sync — already covered by `ENTITY_RELEASED` + `PEER_NPC_KILLED`.
- Boss / unique monster attack types — deferred after generic melee works.
