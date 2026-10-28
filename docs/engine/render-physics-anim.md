# Rendering, physics and animation

Engine behaviour to know before you touch what an object looks like, how bodies collide, or how a frame
is measured, in vanilla X-Ray and in xrRazom: objects that are present but never drawn, how a visual
change drops bone callbacks, how outfits and attachments change a body, which torso clips the actor
plays, how corpses, grabs and thrown objects collide, how a weather switch takes effect, and the
engine's built-in frame profiler. Each fact names the file and function it describes, so you can
re-check it against the tree. **Vanilla** marks engine or base-script behaviour; **xrRazom** marks
what this repo adds.

[alife-objects-ids.md](alife-objects-ids.md) covers spawning and the online switch;
[actor-avatar-npc.md](actor-avatar-npc.md) covers the peer avatar and mirror NPCs;
[threads-timing.md](threads-timing.md) covers which thread runs what in a frame. Where files live:
- A bare engine file is in `src/xrGame/`. `xr_object.cpp`, `xr_object_list.cpp`, `Environment.cpp`,
  `Stats.*` and `device.cpp` are in `src/xrEngine/`; `ISpatial.*` is in `src/xrCDB/`; `FTimer.h` is in `src/xrCore/`;
  `PHObject.cpp`, `PHCharacter.h`, `PHElementNetState.cpp` and `PHCapture*.cpp` are in `src/xrPhysics/`.
- `core/`, `net/`, `sync/`, `mirror/` and `player/` are under `src/xrGame/xrRazom/`.
- `xrRazom/gamedata/scripts/` is xrRazom's Lua. Any other bare `*.script` is vanilla (base archive).

## Contents

- [Objects spawned during load](#objects-spawned-during-load) — present but never drawn, why a
  no-op move does not heal it, the gates xrRazom uses.
- [Visuals and attachments](#visuals-and-attachments) — an outfit replaces the whole body visual,
  attachments ride a bone, a visual change drops bone callbacks.
- [Torso animation](#torso-animation) — which clips the actor's weapon hold plays.
- [Physics](#physics) — dead-body collision, kinematic ragdoll playback, grabs, the weapon grafted
  into a corpse, a throw's first contact.
- [Weather](#weather) — `SetWeather` forced and deferred.
- [The frame profiler](#the-frame-profiler) — `rs_stats`, what it measures, why its timers read 0,
  extending it.

## Objects spawned during load

**Vanilla: an object created during precache is present but never drawn.**
[alife-objects-ids.md](alife-objects-ids.md#online-and-offline) states the rule and the two engine
facts that make the window hard to avoid. In short:
- A static `CObject` created while `Device.dwPrecacheFrame > 0` is never drawn, though `net_Find`
  returns it, it is flagged visible, and it has a visual and a correct position.
- Engine lights born in that window stay dark even across `turn_off` / `turn_on`.
- The switch manager runs uncapped during precache, so an entity in switch range is onlined inside the
  window anyway.

**Vanilla: only a real move heals it.** A moving entity (an NPC, a monster, a falling prop) heals on
its first real move, because `ISpatial::Move` (`ISpatial.cpp`) removes the object from the spatial
tree and inserts it again. A call without movement does not heal it:
- `CObject::spatial_update` (`xr_object.cpp`) skips `spatial_move` when the centre and radius are
  unchanged;
- `ISpatial::Move` returns early while the object is still inside its node.

Taking the object offline and back online at run time heals it, because that creates a new `CObject`.

**xrRazom: hold every peer-side online until precache is over.** The peer creates the server object at
once, so condition, ammo, upgrades and `se_object` data land on it. Only the client `CObject` waits
until precache ends. The gates in the tree:
- mirror spawns: `MirrorRegistry::drain_pending_mirror_spawns` (`mirror/xrr_mirror_spawn.cpp`) returns
  while `dwPrecacheFrame > 0`;
- creation rows (world items and other created objects): `world_ready()` in
  `sync/xrr_creation_rows.cpp`;
- world-seed rows other than items: a post-precache settle counter (`XRR_SEED_SETTLE_FRAMES`,
  `sync/xrr_world_seed.cpp`), so a lamp is not born dark.

`Device.dwPrecacheFrame` is still 0 while the world is being built, so at the world-create seam a test
for `> 0` passes too early. A gate there counts frames after precache instead.

The symptom to recognise: the thing is there (it can be picked up, or an anomaly still damages) but
it is not drawn. An anomaly zone heals only after an offline/online cycle, for example walking out of
switch range and back.

## Visuals and attachments

**Vanilla: an outfit replaces the whole body visual.** `CCustomOutfit::ApplySkinModel`
(`CustomOutfit.cpp`) calls `CActor::ChangeVisual` with one complete body model:
- In multiplayer it reads the team section's entry for the outfit's section and builds
  `mp_skins_path:skin_path` + that name + `.ogf`. Each team and outfit pair is its own full-body model.
- Otherwise, or when the team has no entry, it uses the outfit's `actor_visual` (`m_ActorVisual`).

Undressing goes back to the default visual. The multiplayer server picks the base skin the same way
(`game_sv_Deathmatch::SetSkin`, `game_sv_deathmatch.cpp`). This is the vanilla `CActorMP` machinery
the X-Ray Multiplayer Extension mod builds its player bodies on.

**Vanilla: attachments are separate models on a bone.** An object's `attachable_items` line lists
sections (`CAttachmentOwner`, `attachment_owner.cpp`). Each such section names its bone with
`attach_bone_name` plus an offset (`CAttachableItem`, `attachable_item.cpp`). Helmets in multiplayer
mods are attached this way, not baked into the body.

**xrRazom: the avatar's body is the sender's own visual.** `ApplySkinModel` returns at once for a
player avatar (`xrr_is_player_dummy`). `CXrrPeerAvatar::apply_equipped` (`player/xrr_peer_avatar.cpp`)
sets the visual named in `PLAYER_EQUIPPED` with `ChangeVisual`. On the host the avatar still carries
a real outfit item; only the model switch is skipped.

**Vanilla: a visual change drops every bone callback.** A bone callback
(`CBoneInstance::set_callback(bctCustom, cb, param)`) lives on the `IKinematics` instance. `ChangeVisual`
calls `CObject::cNameVisual_set` (`xr_object.cpp`), which builds a new model with
`Render->model_Create`. The new model has no callbacks, and nothing reports their loss. So an install
must be idempotent (check `callback() == cb` first) and retried from a per-update site.

**xrRazom:** the mirror lean (`mirror/xrr_mirror_lean.cpp`) installs spine and shoulder callbacks from
every state bulk (`mirror/xrr_mirror_apply.cpp`) and checks `callback()` first. A per-id cache
(`s_installed_ids`) skips that check once an id is installed. `MirrorRegistry` clears an id when the
mirror dies or is unregistered, and the whole cache when the registry is cleared. A visual change on a
live mirror therefore leaves it without lean until one of those.

## Torso animation

**Vanilla: the actor's unzoomed weapon hold plays the `aim_1..3` clips.** `STorsoWpn::Create`
(`ActorAnimation.cpp`) builds a slot's torso set from `<base>_torso<n>_aim_<k>`:
- `aim_1` for idle, `aim_2` for walk, `aim_3` for run — the normal hold;
- `aim_0` for zoom.

These are third-person clips: the peer avatar and any actor model seen from outside play them. An
animation pack that puts fidget or idle-variation motions under the `aim_1..3` names makes the
ordinary hold shake.

## Physics

**Vanilla: only the actor collides with dead bodies.** `CPHObject::CollideDynamics` (`PHObject.cpp`)
gates ragdoll contacts with the console variable `g_dead_body_collision`: `full`, `actor_only` (the
default) or `off`. Under `actor_only` only the actor's character (`CastActorCharacter`) collides. NPCs
walk through corpses and push nothing.

**xrRazom:** `CPHCharacter::SetCollideDeadBodies` (`PHCharacter.h`) is an opt-in for one non-actor
character, and `CollideDynamics` still reads it. Nothing calls it any more.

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
live one just before that object's own `net_Destroy`, so this runs in time.

**Vanilla: a thrown object ignores its thrower on contact.** A throw starts at a camera-derived point
inside the thrower's capsule. `CMissile::activate_physic_shell` (`Missile.cpp`) adds
`ExitContactCallback` and sets the thrower as the shell's callback data. The callback drops any
contact whose other geom belongs to that object. Without it, ODE pushes the missile out of the capsule
and the arc deflects.

**xrRazom:** `CMissile::peer_activate_throw` re-launches a peer's throw from the sent origin and
velocity. It sets the thrower as callback data in the same way.

## Weather

**Vanilla: an unforced weather switch waits for the next weather keyframe.**
`CEnvironment::SetWeather(name, forced)` (`Environment.cpp`) always sets the cycle name:
- `forced == false`: it swaps `CurrentWeather` (when no weather effect runs) and nothing else. The two
  blended keyframes stay. `SelectEnvs` picks the next keyframe from the new cycle only when the game
  time passes the current target keyframe.
- `forced == true`: it also calls `Invalidate()` and `SelectEnvs(fGameTime)`, so both keyframes come
  from the new cycle at once.

**xrRazom:** a machine that always forces runs ahead of one that defers. The peer therefore passes
the host's own `forced` flag through (`OnWeatherChanged` in `xrr_patch_weather.script`). On a synced
clock an unforced change then folds in at the same keyframe as the host's. When the join carries a
running weather effect, the peer forces the cycle before starting the effect (`net/xrr_rpc_world.cpp`).

## The frame profiler

**Vanilla: `rs_stats 1` turns on a full per-frame profiler.** The console command (or the ImGui debug
menu, File → Stats) shows the `CStats` overlay (`Device.Statistic`, `Stats.cpp`). It shows live:
- FPS, `EngineTOTAL` for the whole frame, `Sheduler`, `UpdateClient`, and the render split;
- `aiThink: <ms>, <count>` — the real NPC think cost and how many NPCs thought this frame. It is fed
  from `CAI_Stalker`'s script and think update (`ai/stalker/ai_stalker.cpp`) and `CCustomMonster`'s
  (`CustomMonster.cpp`);
- the AI path, node and visibility timers.

`aiRange` is printed but never started, so it always reads 0.

**Vanilla: the timers read 0 unless the overlay is on.** `device.cpp` sets `g_bEnableStatGather` from
the `rsStatistic` flag every frame, and `CStatTimer::Begin` / `End` (`FTimer.h`) do nothing while it
is false. The overlay switch is the measurement switch. Two consequences:
- An always-on timer of your own must use its own `CTimerBase`, not `CStatTimer`.
- A `CStatTimer`'s `result` is smoothed: it jumps up and decays down. It has no history, minimum,
  maximum or percentile.

**Vanilla: extending the overlay needs no engine edit.** Derive from `pureStats`, add the object with
`Device.Statistic->seqStats.Add(this)`, and print lines with `OutNext` from `OnStats()`. They appear in
the overlay's right-hand column. Of the `TEST0`–`TEST3` timers only `TEST2` is free in the game build:
`TEST0` times the physics world and the level's bullet events, `TEST1` `CCustomMonster`, `TEST3` the
level's network code.

**xrRazom: frame history and stutter detection exist.** `net/xrr_perf_probe.cpp` keeps a frame-time
histogram and logs `[xrr-frame]` reports and `[xrr-stutter]` lines. Turn it on with the console
command `xrr_perf_probe 1`. A frame is a stutter when it exceeds the larger of `xrr_perf_stutter_ms`
and 2.5 × the rolling median frame time. It reads frame
time from `Device.dwTimeDelta`, not `fTimeDelta`, which is smoothed and hides spikes.
