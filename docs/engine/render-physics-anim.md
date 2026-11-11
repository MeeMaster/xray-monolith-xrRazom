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
  attachments ride a bone, a visual change drops bone callbacks, script attachments draw with their
  owner.
- [Torso animation](#torso-animation) — which clips the actor's weapon hold plays.
- [Full-body gestures](#full-body-gestures) — the `modded_stalker_animations` folder, per-bone blends,
  the clip-end signal, frame 0.
- [First-person camera and HUD](#first-person-camera-and-hud) — effector order and the deferred
  list, the shared `m_FPCam`, the pick follows the camera, HUD FOV, script hand anims and stopping
  them, movement bob, `hud_adjust` scope, `custom_ui_func`, input order.
- [Physics](#physics) — dead-body collision, kinematic ragdoll playback, grabs, the weapon grafted
  into a corpse, a throw's first contact, the live creature's capsule.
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
mods are attached this way, not baked into the body. Four traps:
- `CAttachableItem::enable(true)` attaches only on a false → true edge. An item whose section has no
  `attach_*` rows starts *enabled*, with an empty bone name, so `enable(true)` does nothing for it.
- `enable(true)` makes the item visible even when `owner->attach` refuses it, and `UpdateXForm` then
  places that unattached item at the weapon bones.
- `CAttachmentOwner::attach` resolves the bone name without a `BI_NONE` check, and
  `AttachmentCallback` indexes the bone instance unchecked, so a bone the owner's skeleton lacks
  crashes on the next bone update.
- `CInventoryOwner::OnItemRuck` and `OnItemDrop` call `detach`. `CAttachmentOwner::net_Destroy`
  `R_ASSERT`s that nothing is still attached.

**xrRazom: an avatar's hand device is attached this way.** `CXrrPeerAvatar::reconcile_held_device`
(`player/xrr_avatar_detector.cpp`) attaches the real item by id ([player_sync.md](../guides/player_sync.md#equipment)).
It checks the bone first, flips `enable` off and on, and drops the attach if `attached()` stays false.

**Vanilla: a held `CFlashlight` lights only in the local player's hand.** `CCustomDevice::UpdateCL`
returns for any parent but the local player, so nothing switches it on. `CFlashlight::UpdateCL` puts
it out when it is not on the HUD (`IsAttachedToHUD`) and places it from `HudItemData()`, which only the
HUD item has. `net_Spawn` marks its beam a player light (a 0.2 volumetric scale in
`r4_rendertarget_accum_spot.cpp`) with a shadow whatever its type.

**xrRazom: an avatar's `CFlashlight` lights in place.** For a remote-authored parent `CFlashlight::UpdateCL`
places the lights on the item's `XFORM` instead, and `xrr_switch_avatar_light` switches them, an
observer's light: no player-light scale, no HUD mode, a shadow only on a spot.

**xrRazom: the avatar's body is the sender's own visual.** `ApplySkinModel` returns at once for a
player avatar (`xrr_is_player_dummy`). `CXrrPeerAvatar::apply_equipped` (`player/xrr_peer_avatar.cpp`)
sets the visual named in `PLAYER_EQUIPPED` with `ChangeVisual`. On the host the avatar still carries
a real outfit item; only the model switch is skipped.

**Vanilla: a visual change drops every bone callback.** A bone callback
(`CBoneInstance::set_callback(bctCustom, cb, param)`) lives on the `IKinematics` instance. `ChangeVisual`
calls `CObject::cNameVisual_set` (`xr_object.cpp`), which builds a new model with
`Render->model_Create`. The new model has no callbacks, and nothing reports their loss. Live creatures
do change visual: a bloodsucker swaps to and from its predator model (`bloodsucker.cpp`), and Lua's
`set_visual_name` reaches `CAI_Stalker::ChangeVisual`. So an install must be idempotent (check
`callback() == cb` first) and retried from a per-update site, with no cache in front of that check.

**Vanilla: a script attachment draws with its owner.** `CGameObject::RenderAttachments` runs from the
owner's `renderable_Render`, so on the local actor in first person a script attachment shows only in
the body's shadow. xrRazom's hand props (`xrr_attach_prop`, `player/xrr_prop.h`) are script
attachments, parented to their bone with `script_attachment::SetParentBone`, not a bone callback
(`player/xrr_avatar_prop.cpp`).

**xrRazom: a gesturing actor's held item is not drawn.** While `CActor::m_xrr_gesture_playing` is set (a
full-body gesture or a torso overlay), `CHudItem::renderable_Render` skips the owner's in-hand world
model unless it is a strapped weapon. Render only: the item stays in the hand.

**Vanilla (MT engine): a Lua shader swap is not deferred past the draw.** Draw-list items hold a raw
`ShaderElement*` from capture to draw (`R_dsgraph::DSGraphItem::pSE`, `Layers/xrRender/r__dsgraph_types.h`).
`CModelPool::Delete` defers a model while `g_bRendering`, and the pool's own shader reset in
`CModelPool::DeleteInternal` sits behind that (unordered) test. Lua `set_shader` / `reset_shader`, on a game
object or a script attachment, reach `dxRender_Visual::SetShaderTexture` / `ResetShaderTexture`, which
replace the shader at once, mid-render included: upstream row U31 in
[known_defects.md](../mt/upstream/known_defects.md).

## Torso animation

**Vanilla: the actor's unzoomed weapon hold plays the `aim_1..3` clips.** `STorsoWpn::Create`
(`ActorAnimation.cpp`) builds a slot's torso set from `<base>_torso<n>_aim_<k>`:
- `aim_1` for idle, `aim_2` for walk, `aim_3` for run — the normal hold;
- `aim_0` for zoom.

These are third-person clips: the peer avatar and any actor model seen from outside play them. An
animation pack that puts fidget or idle-variation motions under the `aim_1..3` names makes the
ordinary hold shake.

## Full-body gestures

**Vanilla: every OMF in `actors\modded_stalker_animations\` loads with the stalker bank.** A visual
whose motion refs include `stalker_animation.omf` loads every OMF in that folder right after it
(`CKinematicsAnimated::Load`, `Layers/xrRender/SkeletonAnimated.cpp`), so their clips shadow earlier
ones of the same name. An OMF outside the folder loads only for a visual whose motion refs name it.
xrMPE's unprefixed crawl clips sit only in `soldier_animation.omf` (military visuals) and
`stalker_animation_new.omf` (referenced by nothing), so no actor visual resolves them; xrRazom ships its
own prefixed copies in `xrr_wounded.omf` in that folder.

**Vanilla: bones blend their local rotations one by one.** A clip that rotates `root_stalker` and
counter-rotates `bip01_pelvis` looks right on its own, but every blend into or out of it spins the body.
Vanilla clips keep `root_stalker` at identity; a turn belongs in the pelvis keys.

**Vanilla: a stop-at-end clip signals its end once.** `CBlend::update_play` calls the legs callback
(`legs_play_callback`, `ActorAnimation.cpp`), which invalidates `m_current_legs`; the next
`g_SetAnimation` replays a still-held full-body motion from frame 0. A looped clip wraps without a
callback and never reads as ended. So a clip family's handoff runs on the machine that renders it,
keyed to that signal, not to a sender's timing or a wall-clock timer.

**xrRazom: a scripted gesture starts at frame 0.** `g_SetAnimation`'s legs carry-over starts a new legs
clip at the walk phase (`pos = 0.5` on a move start) and writes `timeCurrent` only on the part-0 blend.
`CActor::g_SetAnimation` forces `pos = 0.f` when `xrr_full_body_motion()` is valid.

## First-person camera and HUD

**Vanilla: camera effectors are added on the next update, and relative ones run newest first.**
`CCameraManager::AddCamEffector` only queues; `UpdateDeffered` (`xrEngine/CameraManager.cpp`)
removes any live effector of the same type, then `push_front`s a relative effector and `push_back`s
an absolute one. Three traps follow:
- `GetCamEffector(type)` searches the live list only, so it misses an effector added this frame;
- `~CCameraManager` frees the live list only, so an effector still queued when the actor goes is
  leaked, destructor not run;
- a released effector is `xr_delete`d (`OnEffectorReleased`), so never keep a pointer to one.

So share an effector's state through module statics that its destructor clears, never through a
lookup, and clear them yourself when the actor is recreated. The rescue zoom does both
(`CXrrRescueZoom`, `xrr_wounded_view_forget`, `sync/xrr_wounded_view.cpp`).

**Vanilla: `m_FPCam` is First Person Death's camera.** `CActor::initFPCam` creates one
`CFPCamEffector`, which `CActor::Die` reuses for the death view. Lua's
`level.set_cam_custom_position_direction` writes the same object, and `remove_cam_custom_position_direction`
deletes it. It overwrites the camera's position and axes outright instead of adding to them, and it
also gates HUD drawing (`CActor::OnHUDDraw`).

**Vanilla: the HUD pick follows the rendered camera.** `CHUDManager::OnFrame` builds it with
`PP.CameraPick()` after the effectors ran, so an effector that moves or turns the camera also moves
what `HUD().GetPick()` (the crosshair target) reports.

**Vanilla: the live HUD FOV is rebuilt every frame.** `CActor::cam_Update` (`ActorCameras.cpp`) sets
`psHUD_FOV` from the active weapon's and the detector's own `GetHudFov()`. The console `hud_fov`
(`psHUD_FOV_def`) is used only when neither is on the HUD, or as the base of a section with no
`hud_fov` line. Writing `hud_fov` therefore changes the hands with some weapons only, and changes the
user's saved option: `destroyConsole` runs `cfg_save` on shutdown.
**xrRazom:** `xrr_wounded_rescue_hud_fov` overrides the live value at the end of that block during a
rescue hold, and leaves `hud_fov` alone.

**Vanilla: script hand anims and the items they displace.** `player_hud::script_anim_play` returns
the clip's length and stops it itself at the end. While one runs, `player_hud::allow_activation`
refuses every slot switch and device show; `allow_script_anim()` is false while a HUD item is
pending (reload, switch) or bored, or another script anim runs. A left-hand anim (hand 1) needs the
detector hidden first (`CCustomDevice::ForceHide`), as `actor_effects.script` does.
`script_anim_play` loads the section's `item_visual` on the spot, and `CKinematicsAnimated::Load`
(`Layers/xrRender/SkeletonAnimated.cpp`) is **fatal** for any motion file in the model's
`OGF_S_MOTION_REFS2` list that is not on disk. A HUD model exported against another mod's OMF works
for its author and crashes everyone else, so check its refs before shipping it.

**Vanilla: `game.stop_hud_motion()` stops any script hand motion, whoever started it.**
`StopHudMotion` (`level_script.cpp`) calls `g_player_hud->StopScriptAnim`. `game.stop_hud_anm(name,
force)` and `stop_all_hud_anms` (`StopBlendAnm`, `StopAllBlendAnms`) act on `.anm` blends instead.

**Vanilla: HUD movement bob is global, not per weapon.** `[hud_movement_layers] movement_layer_0..5`
(`defines.ltx`) are read once in `player_hud`'s constructor (`player_hud.cpp`).

**Vanilla: `hud_adjust` is one global switch.** Lua's `hud_adjust.enabled` / `set_value`
(`hud_adj_state`, `hud_adj_value` in `level_script.cpp`) set `g_player_hud->m_adjust_mode` and
`m_adjust_zoom_factor[]`, meant for the HUD editor's weapon. Vanilla `CWeapon::UpdateZoomParams`
read the switch for every weapon it rebuilt, so a weapon rebuilt while a mod held it (3DSS
magnifiers hold it for as long as the weapon is drawn) took the in-hand weapon's scope factor as its
own, until the next rebuild. **Engine fix (unguarded):** `CWeapon::HudAdjustTargetsThis` limits the
override in `UpdateZoomParams`, `UpdateUIScope` and `Load` to the weapon `g_player_hud` has attached.

**Vanilla: `custom_ui_func` is first-person only.** `CHudItem::Load` reads it, and the HUD paths that
use it are gated by `GetHUDmode` (`HudItem.cpp`). Other players see the item's world model.

**Vanilla: a factor-driven post-process effector pulls its strength every frame.** `AddEffector(...,
GET_KOEFF_FUNC)` (`ActorEffector.cpp`) installs a `CPostprocessAnimatorLerp`, whose `Process`
(`PostprocessAnimator.cpp`) re-reads the factor delegate each frame until stopped. Writing the value the
delegate returns is enough; the poltergeist's detection tint (`get_post_process_factor`) relies on it.

**Vanilla: Lua's key callbacks run before Esc.** `CLevel::IR_OnKeyboardPress` calls
`level_input.on_key_press` (`on_before_key_press`) before it handles `kQUIT`, `kCONSOLE` and
`kPAUSE` (`Level_input.cpp`), so blocking every bind there blocks Esc and the console too. A lock
placed beside `IsTalking()` in `CActor::IR_OnKeyboardPress`/`Hold` stops only the actor's keys.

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
