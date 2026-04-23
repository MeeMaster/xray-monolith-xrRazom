# Implementation Prompt — Grenade Throw Sync + Monster Attack Sync

> Self-contained prompt for an external LLM. The implementer must read every referenced file:line
> before writing a single line of code.
>
> **Prerequisite:** NPC weapon fire sync (docs/impl_npc_fire_sync.md) must be merged first.
> The `SendHitAllowed()` guard from that task also covers monster melee hits on the peer.

---

## Part 1 — Grenade Throw Sync

### Bug / Task

When a host NPC stalker throws a grenade, the peer client sees nothing. The grenade entity is
spawned on the host's ALife simulation and is never replicated to the peer. The peer sees no arc,
no explosion particle, and no blast damage from the throw. Additionally, if a mirror NPC's
`m_can_throw_grenades` flag is ever true on the peer, the mirror's ObjectHandler planner
(suppressed but potentially callable via script) could attempt to throw a grenade that does not
exist in its inventory.

### Root cause

Grenade throws are driven by the stalker ObjectHandler planner action `eWorldOperatorThrowGrenade`
(`StalkerDecisionSpace` — `ai_stalker_script.cpp:110`). The planner calls into
`CStalkerActionThrowGrenade` which eventually calls `CInventoryOwner::ThrowItem()` or equivalent
to spawn a `CF1` / `CRGD5` grenade entity into the physics simulation. The spawned grenade is a
distinct ALife entity with its own `net_Spawn`. On the host it is a fully simulated rigid body.

The existing `ALIFE_ENTITY_ONLINE` / `ALIFE_ONLINE_BULK` machinery only handles NPCs
(`CAI_Stalker` / `CBaseMonster`). There is no path that detects the grenade spawn event, captures
the throw vector and initial velocity, and sends a replication message to peers. The peer's
`xrr_net_rpc.cpp` dispatch has no arm for a grenade throw event.

Grenade sync is **not** achievable by adding a flag to the existing `ALIFE_NPC_STATE_BULK` stream:
a grenade is an independent physics object, not a state field of the throwing NPC.

### Fix approach

Add a new `XrrMsgType::GRENADE_THROW = 0x21` reliable message. On the host, hook the moment just
before the grenade entity is added to the simulation — the cleanest hook point is in
`CStalkerActionThrowGrenade::execute()` (find in `stalker_combat_actions.cpp`) or in the
`CGrenade::net_Spawn` path. Capture the thrower's `host_id`, the grenade section name (`"hand_grenade_f1"`
etc.), the spawn position (Fvector), and the initial velocity vector (Fvector, from the throw
computation). Send this as `GRENADE_THROW`.

On the peer, the reader creates a visual-only grenade proxy: spawn a `CGrenade` entity at the
given position with the given velocity via `alife_create` (or a direct `Level().spawn_item`
equivalent), mark it as a mirror entity so it deals no damage (`SendHitAllowed` guard already
covers this if the grenade's parent is set to the mirror NPC). Let the engine simulate it
normally — physics, explosion particles, and sound all fire for free through the normal grenade
lifecycle.

### Wire format change

New message `GRENADE_THROW = 0x21` (reliable, host → all peers).

| Field | Type | Notes |
|-------|------|-------|
| thrower_host_id | u32 | server ID of the throwing stalker |
| grenade_section | str | e.g. `"hand_grenade_f1"`, `"hand_grenade_rgd5"` |
| pos_x, pos_y, pos_z | f32 × 3 | world spawn position at release |
| vel_x, vel_y, vel_z | f32 × 3 | initial velocity at release |

### Files to change

**`src/xrGame/xrRazom/xrr_net_rpc.h`**
- Add `GRENADE_THROW = 0x21` to the `XrrMsgType` enum after `ALIFE_NPC_INVENTORY = 0x20`

**`src/xrGame/xrRazom/xrr_net_manager_send.cpp`**
- Add `send_grenade_throw(u32 thrower_host_id, pcstr section, Fvector pos, Fvector vel)`
- Pattern to follow: `send_npc_weapon_change()` at lines 298–305

**`src/xrGame/xrRazom/xrr_net_rpc.cpp`**
- Add dispatch arm for `GRENADE_THROW` — read fields, call Lua callback
  `OnGrenadeThrow(thrower_host_id, section, px, py, pz, vx, vy, vz)`
- Pattern to follow: `ALIFE_NPC_WEAPON_CHANGE` handler at lines 539–549

**`src/xrGame/stalker_combat_actions.cpp`** (or wherever throw execute lives)
- Hook point: find `CStalkerActionThrowGrenade::execute()` — read to locate where the grenade
  entity is created and the throw velocity is known. Add a single call-out to
  `XrrNetManager::get()->send_grenade_throw(...)` guarded by `XrrNetManager::get()->has_peers()`.
  Zero logic in the engine file — just the call-out.
- Pattern to follow: the `has_peers()` / `get()` guard pattern used in other engine hooks
  (see `ai_stalker.cpp:1077` for reference)

**`xrRazom/gamedata/scripts/xrr_net_client.script`**
- Add `OnGrenadeThrow(thrower_host_id, section, px, py, pz, vx, vy, vz)` callback
- Spawn a grenade object at `(px, py, pz)` via `alife():create(section, pos, lvid, gvid)` using
  the nearest level/game vertex. Apply initial velocity via `get_object_by_id(id):set_velocity(v)`
  if such a binding exists, or accept that the grenade spawns at rest (explosion still visible).
- Pattern to follow: `OnNpcWeaponChange()` callback in the same file (lines 278–280) for the
  callback registration pattern

### Open questions to resolve before implementing

1. Where exactly in `stalker_combat_actions.cpp` does the throw velocity become known? The
   thrower's ObjectHandler planner must compute a trajectory before calling `SpawnGrenade` or
   equivalent. Read the file before assuming the hook point.
2. Can `alife():create()` be called from a Lua network callback safely? Check for thread/tick
   constraints. If not, enqueue the spawn for the next `ActorUpdate` tick.
3. Does the spawned grenade need its parent set to the mirror NPC? If yes, there is a binding to
   set an entity's parent — find it in `script_game_object*.cpp`.
4. Is velocity settable on a freshly spawned grenade from Lua? If not, the peer grenade may
   land in the wrong place. Acceptable as a first pass.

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
