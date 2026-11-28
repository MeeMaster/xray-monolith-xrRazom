# Physics

Engine behaviour to know before you touch how bodies collide, in vanilla X-Ray and in xrRazom: how
corpses, grabs and thrown objects collide, how a ragdoll is played back, and what a live creature's
capsule is. Each fact names the file and function it describes, so you can re-check it against the
tree. **Vanilla** marks engine or base-script behaviour; **xrRazom** marks what this repo adds.

[alife-objects-ids.md](alife-objects-ids.md) covers spawning and the online switch;
[actor-and-avatar.md](actor-and-avatar.md) covers the peer avatar and [mirror-npcs.md](mirror-npcs.md) the mirror NPCs;
[rendering.md](rendering.md) covers visuals and the first-person camera;
[animation.md](animation.md) covers torso clips and gestures. Where files live:
- A bare engine file is in `src/xrGame/`. `xr_object_list.cpp` is in `src/xrEngine/`; `PHObject.cpp`,
  `PHCharacter.h`, `PHElementNetState.cpp` and `PHCapture*.cpp` are in `src/xrPhysics/`.
- `core/`, `net/`, `sync/`, `mirror/` and `player/` are under `src/xrGame/xrRazom/`.

## Contents

- [Physics](#physics) — dead-body collision, kinematic ragdoll playback, grabs, the weapon grafted
  into a corpse, a throw's first contact, the live creature's capsule.

## Physics

**Vanilla: only the actor collides with dead bodies.** `CPHObject::CollideDynamics` (`PHObject.cpp`)
gates ragdoll contacts with the console variable `g_dead_body_collision`: `full`, `actor_only` (the
default) or `off`. Under `actor_only` only the actor's character (`CastActorCharacter`) collides. NPCs
walk through corpses and push nothing.

**Vanilla: a disabled state plays a ragdoll back kinematically.** `CPHElement::set_State`
(`PHElementNetState.cpp`) writes position, rotation and velocities. With `state.enabled == false` it
also disables the body (`DisableObject`), so the element follows the written states without
simulating. xrRazom's corpse sync streams a ragdoll this way (`sync/xrr_corpse_sync.cpp`).

**Vanilla: a released grab is freed only by the scheduler update.**
1. `CPHMovementControl::PHReleaseObject` (`PHMovementControl.cpp`) only marks the capture released.
2. The capture reaches its free state over the following physics steps (`PHCapture.cpp`).
3. `CPHMovementControl::in_shedule_Update` destroys it once `Failed()` is true.

`PHCaptureObject` returns at once while a capture exists. A character whose physics support skips
`in_shedule_Update` can therefore grab once and never again.

**Vanilla: a corpse's ragdoll carries its active weapon's collision.** `CCharacterPhysicsSupport::CreateShell`
(`CharacterPhysicsSupport.cpp`) calls `AddActiveWeaponCollision` for a stalker. That builds the
active weapon's geoms into the corpse's shell, on the hand bone, with the weapon as each geom's
reference object. Vanilla removes them only in `on_child_shell_activate`, when the dropped weapon's
own shell activates.

**xrRazom:** a mirror's weapon can be destroyed without its shell ever activating. The corpse shell
would then collide through geoms that point at a freed object. `CEntityAlive::net_Relcase`
(`entity_alive.cpp`) calls `ForgetActiveWeaponCollision`, which strips them. The destroy queue
(`CObjectList::ProcessDestroyQueueImpl`, `xr_object_list.cpp`) relcases each dying object against every
live one just before that object's own `net_Destroy`, so this runs in time. A normal peer release
does not need it: `xrr_destroy_client_object` (`sync/xrr_entity_release.cpp`) sends
`GE_OWNERSHIP_REJECT` before `GE_DESTROY`, so the weapon drops and vanilla's strip runs. The path that
does is its orphan teardown (no server entity), which detaches with `dont_create_shell`.

**Vanilla: a thrown object ignores its thrower on contact.** A throw starts at a camera-derived point
inside the thrower's capsule. `CMissile::activate_physic_shell` (`Missile.cpp`) adds
`ExitContactCallback` and sets the thrower as the shell's callback data. The callback drops any
contact whose other geom belongs to that object. Without it, ODE pushes the missile out of the capsule
and the arc deflects.

**xrRazom:** `CMissile::peer_activate_throw` re-launches a peer's throw from the sent origin and
velocity. It sets the thrower as callback data in the same way.

**Vanilla: an actor's drop is a short throw.** `CInventory::DropItem` (`Inventory.cpp`) calls the
owner's `OnItemDrop`, then `H_SetParent(nullptr)`, whose `CPhysicItem::OnH_B_Independent` activates
the shell. `CInventoryItem::activate_physic_shell` (`inventory_item.cpp`) starts it at the hand bone's
height, at the actor's x/z plus 0.3 m along the active camera's heading, and sets a 4 m/s horizontal
velocity along the camera direction; a weapon gets an activation-speed override instead (7 m/s,
45° down). A non-actor holder gets no offset and no push. `GE_CHANGE_POS` (`CInventoryItem::OnEvent`)
moves the shell and keeps its velocity.

**xrRazom:** every machine runs that drop off its own copy of the actor, an avatar's camera following
the sender's streamed aim; the host's shell is then streamed
([item_sync.md](../guides/item_sync.md#drops)) †.

**Vanilla: a live creature's physics collision is its capsule, and only its path step moves it.**
Rockets and grenade-launcher rounds explode on an ODE contact (`CCustomRocket::ObjectContactCallback`),
and props and the actor also collide with a live creature's `CPHMovementControl` capsule. Bullets do not:
they trace the visual's collision model. The AI's path step (`CMovementManager`,
`movement_manager_physic.cpp`) moves the capsule and copies the position back to the object. Writing
`XFORM` moves only the model and the bullet target; the capsule stays put.

**xrRazom:** a mirror skips that path step, so `xrr_mirror_follow_capsule` sets the capsule to the
drawn pose each frame ([npc_mirror_sync.md](../guides/npc_mirror_sync.md#peer-applying-a-sample)).

**Vanilla: `Fix()` pins a body by mass, not by a flag.** `CPHElement::Fix` (`PHElement.cpp`) sets
`flFixed`, which makes the element's force, impulse, velocity and gravity setters return early, and
calls `FixBody` (`Physics.cpp`), which gives the ODE body `fix_mass_param` (1e8 kg), gravity off and
zero velocity. `ReleaseFixed` restores the element's own mass tensor (`getMassTensor`). Joints built
while an element was fixed attach it to the world (`body_for_joint`, `PHJoint.cpp`); joints built
before keep both bodies.

**Vanilla: a character's collision damage reads the other body's ODE mass.**
`CPHSimpleCharacter::UpdateDynamicDamage` (`PHSimpleCharacterInline.h`) counts the kinetic energy the
contact destroys, with the other body's term scaled by `object_damage_factor` (squared at load: 1.44),
so the damage grows with the other body's mass at a given approach speed. `CPHMovementControl::UpdateCollisionDamage`
maps it onto `ph_crash_speed_min..max` with no clamp; the actor sends the result as a strike hit
(`CActor::UpdateCL`). Against a `Fix()`ed body with a written speed the effective crash speed is
about 680× the approach speed, so 2 cm/s already hurts (vanilla actor `ph_mass` 94, crash speeds
15..41, the other material's `fBounceDamageFactor` taken as 1).
