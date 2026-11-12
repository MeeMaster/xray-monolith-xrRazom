# The actor, the peer avatar and NPCs

Engine behaviour to know before you touch the player, another player's body or an NPC, in vanilla X-Ray
and in xrRazom: how the actor's condition, movement and death work, what the peer avatar is and how
vanilla code and Lua see it, how hits and before-hit callbacks run on both machines, what a mirror NPC
still runs on a peer, and how often an NPC's state advances. Each fact names the file and function it
describes, so you can re-check it against the tree. **Vanilla** marks engine, base-script or GAMMA-mod
behaviour; **xrRazom** marks what this repo adds.

Terms used throughout:
- The **actor** is the local player's own `CActor`, id 0 on every machine.
- The **peer avatar** (or **avatar**) is another player's body on this machine: a `CXrrPeerAvatar`
  (`CActorMP` → `CActor`), spawned without `M_SPAWN_OBJECT_ASPLAYER`, so it is never the actor.
- A **mirror** is a peer's copy of one of the host's online creatures (`CCustomMonster` or `CAI_Crow`).
  On a peer every creature of those classes is the host's.

[alife-objects-ids.md](alife-objects-ids.md) covers ids, spawning, death as a queued event and
invulnerability; [networking.md](networking.md) covers the NPC stream and its send rates;
[lua-script-env.md](lua-script-env.md) covers the script layer;
[world_sync_creatures.md](../guides/world_sync_creatures.md) covers how mirrors are created and kept
passive. Where files live:
- A bare engine file is in `src/xrGame/`. `xr_object.*` and `xrSheduler.cpp` are in `src/xrEngine/`;
  `PHSimpleCharacter.cpp` is in `src/xrPhysics/`.
- `core/`, `net/`, `sync/`, `mirror/`, `player/` and `ai/` are under `src/xrGame/xrRazom/`.
- `xrRazom/gamedata/scripts/` is xrRazom's Lua. Repo-root `gamedata/scripts/` is the engine's companion
  Lua. Any other bare `*.script` is vanilla (base archive).
- A GAMMA mod's script is under `<Mo2>\mods\<mod>\gamedata\scripts\` (the `Mo2` root is in
  `build.local.ps1`).

## Contents

- [The actor](#the-actor) — `AddControlVel` pushes, the condition step on a clock jump, the sleep rate,
  scripted health writes and the wounded seam, lethal scripted deaths, GAMMA's health writers, refused
  health writes on remote-authored entities.
- [The peer avatar](#the-peer-avatar) — what the class overrides, the real inventory it carries on the
  host, info-portion forwarding, local-view landmines, weapon replay, torso animation and use clips.
- [How vanilla code and Lua see the avatar](#how-vanilla-code-and-lua-see-the-avatar) — `IsStalker`
  and `character_community`, actor-anchored sites, the identity swap, meet and conditions, helicopters,
  anomalies.
- [Hits](#hits) — `weaponID`, before-hit listeners on both machines, GAMMA damage and vetoes inside
  before-hit, invulnerability on a relayed hit, hit and death order.
- [Mirror NPCs](#mirror-npcs) — what a mirror still runs, which predicate a site asks, the grenade
  initiator latch, callbacks past the binder gate, the best-item
  cache, script animations, torches, sounds, anomaly gates, facing, wounded dialogs.
- [Monster abilities on mirrors](#monster-abilities-on-mirrors) — control coms replayed from edges,
  jumps, the ability byte and one-shot effects, the fake-death join gap.
- [NPC refresh and interpolation](#npc-refresh-and-interpolation) — crows, the schedule interval, the
  50 ms buffer, the far-NPC crawl, underruns on a mirror, the host's bubbles around peers, bones on the
  host, NPC perception.
- [NPCs against players](#npcs-against-players) — the enemy score, how long a target holds and what a
  hit changes, the avatar's vision camera, the Lua
  enemy filter, the aim point (measured), weapon spread, the actor-only hit roll, hit bones, GAMMA
  stealth visibility.

## The actor

### Movement

**Vanilla: `AddControlVel` sets a direction, not a force.** `CPHSimpleCharacter::ApplyAcceleration`
normalises the control acceleration and applies `mass × pull_force` along it, so the magnitude passed to
`AddControlVel` is ignored. `CPHMovementControl::Calculate` also caps the body's speed with
`SetMaximumVelocity(mAccel / 10)`. A shove from outside therefore needs two things:
1. a re-feed every tick, because one call moves the body about one frame of walking;
2. a large enough magnitude to lift the speed cap above the pusher's own speed.

**xrRazom: the player push re-feeds its direction every tick, at a magnitude that lifts the cap.**
The receiver stores the direction for `PUSH_RESIDUAL_MS` (`net/xrr_rpc_player_sync.cpp`).
`xrr_player_sync_tick` re-applies it each tick at `PUSH_VEL_CAP` = 150, which lifts the cap to about
15 m/s (`player/xrr_player_sync.cpp`).

### Condition and clock jumps

**Vanilla: a world-clock jump becomes one uncapped condition step.** `CEntityCondition::UpdateConditionTime`
(`EntityCondition.cpp`) takes the game time elapsed since its last call, in seconds, with no cap. A clock
jump therefore lands as one giant step of satiety (and through it health), power, radiation, psy,
bleeding and boosters. Thirst and sleepiness are Lua and step-based, so they barely move on a jump.

**xrRazom: the condition baseline is reset only on the join's `TIME_SYNC`.**
`XrrResetConditionTimeBaseline()` (`EntityCondition.h`) clears `m_bTimeValid`. The next step is then
zero, and the accumulated deltas are dropped. xrRazom calls it only on the join's `TIME_SYNC` (see
[networking.md](networking.md#the-world-clock)), so the vanilla drain after a sleep is kept.

**Vanilla: the sleep rate applies only while `actor_is_sleeping` is held.**
`CActorCondition::IsSleeping` is `HasInfo("actor_is_sleeping")`. It picks the sleep rates for
satiety (`satiety_v_sleep` 0.000006 against `satiety_v` 0.00002 in `actor.ltx`, 3.3× slower), power,
alcohol and regeneration. A clock jump is consumed by the next condition tick, so a jump applied after
the flag clears is billed at the awake rate. xrRazom holds the flag until the jump has been consumed
(`xrRazom/gamedata/scripts/xrr_patch_weather.script`).

### Scripted health writes and death

**xrRazom: in a session, a script health write at or below the wounded threshold downs the local
player instead of killing.** `CActorCondition::UpdateCondition` (`ActorCondition.cpp`) first calls
`xrr_wounded_on_external_health` (`sync/xrr_wounded.cpp`), the **wounded seam**. The seam catches
health that a script wrote bypassing the hit pipeline:
- It acts only for the local actor and only while the wounded feature is armed (`armed()`): on a peer,
  or on a host with active peers, and only while the host's rescue session rule is on
  (`xrr_wounded_rule_rescue`).
- A write at or below `XRR_WND_ENTER_T` is clamped to `XRR_WND_FLOOR_HP`, and the actor enters the
  wounded state.
- While the actor is already wounded, a drop with a hit behind it lands as damage scaled by
  `XRR_WND_DMG_SCALE`, the same factor a wounded player's ordinary hits take
  (`xrr_wounded_scale_staged_hit`). A drop without a hit (a script re-asserting -1 or 0 every tick) is
  refused.

So in co-op, a mod's "you did it wrong, reload" kill with `db.actor:set_health_ex(0)` produces a
rescuable downed player. Anything the mod expected the reload to reset stays set.

**Vanilla: `db.actor:kill(db.actor)` is the lethal scripted death.** The emission
(`surge_manager.script`), psy death (`arszi_psy.script`), thirst (`actor_status_thirst.script`) and the
`kill_actor` effect (`xr_effects.script`) use it. The chain:
1. `CEntity::KillEntity` (`Entity.cpp`) without the bypass flag only raises `eActorBeforeDeath` and
   returns.
2. `bind_stalker_ext.actor_on_before_death` sends `actor_on_before_death`; unless a listener vetoes, it
   calls `db.actor:kill(db.actor, true)`.
3. That kill latches `AlreadyDie()`, and the wounded seam returns on `AlreadyDie()`.

So when a mod's scripted death must stay a death, the mod's patch swaps its health write for `kill` in
a session. Do not add a general bypass to the wounded feature: GAMMA's damage mods apply ordinary
damage with `set_health_ex` too, so the write alone cannot tell a death from damage.

**xrRazom: never rely on a death and reload to reset a mod's file-local state.** Two co-op facts break
that assumption:
- GAMMA's Soulslike mode (`soulslike.script`) vetoes `actor_on_before_death` and respawns the player:
  no death, no reload, no VM rebuild.
- A dead peer's "load last save" asks the host to load its own last save, which rewinds the whole
  party (`PEER_LOAD_LAST_SAVE_REQUEST`, `handle_peer_load_last_save_request` in `net/xrr_net_rpc.cpp`).
  With `xrr_allow_peer_save_load` off the host refuses, and the peer stays dead: rejoining does not
  resurrect a peer at zero health.

Clear such file-local state from the mod's patch instead.

**Vanilla: `g_Alive()` is a health sample, not the death event.** `CEntity::g_Alive()` is
`GetfHealth() > 0`. A script write below zero is visible for a frame or more before the wounded seam
restores it. So a one-shot death edge must ride `Die()`, never a `g_Alive()` poll. xrRazom sends the
local player's `PLAYER_DIED` from two places:
- `xrr_on_entity_die` (`sync/xrr_alife_send.cpp`, called from `CEntityAlive::Die`);
- `xrr_player_sync_tick`, once `AlreadyDie()` latches (`xrr_player_sync_on_local_death`,
  `player/xrr_player_sync.cpp`).

Death itself is a queued event; see [alife-objects-ids.md](alife-objects-ids.md#ownership-and-events).

**Vanilla (GAMMA): several mods write the actor's health directly.** None of them touches
`m_fDeltaHealth`, so engine logic that watches health deltas misses all of them. Two such consumers:
- The **last-chance clamp**: vanilla `CEntityCondition::UpdateCondition` lands a staged hit that would
  take health from above `m_fKillHitTreshold` to below zero at `m_fLastChanceHealth`
  (`last_chance_health`) instead.
- The wounded entry on a hit (`xrr_wounded_on_condition_update`).

The wounded seam above exists for these writes.
- Actor Damage Balancer (`grok_actor_damage_balancer.script`, `actor_on_before_hit`) zeroes
  `shit.power` and writes `actor:set_health_ex(actor.health - damage)` itself.
- Radiation Effects Overhaul (`grok_progressive_rad_damages.script`) drains health from
  `actor_on_update` with `set_health_ex`. That bypasses god mode: `CActor::Hit` returns before the
  before-hit callback in god mode, but this drain is no hit.
- Body Health System's winning `zzz_player_injuries.script` (shipped by Voiced Actor Refined) writes
  `db.actor.health = -1` on every update while head or torso health is 0. Only its
  `actor_on_before_death` resets that.
- Psy rework (`arszi_psy.script`) calls `set_health_ex(0)` every tick while `actor_psy_health <= 0.001`,
  with no lower clamp and no reset on death.

The last two are **latches**: they keep re-applying the kill, so without help a rescued player is
downed again on the next tick. xrRazom's `xrr_patch_bhs.script` and `xrr_patch_arszi_psy.script` lift
them on `xrr_on_actor_revived`. A one-shot `set_health_ex(0)` and the radiation drain are not latches.
A save made while downed loads downed, on purpose: the first armed condition tick after the actor
spawns re-enters the wounded state at low health (`xrr_wounded_on_local_actor_spawn`), so a quicksave
is no way out of being downed.

**xrRazom: a script cannot write the health of a remote-authored entity or a corpse.**
`CScriptGameObject::SetHealth` (`script_game_object.cpp`) and `SetHealthEx` (`script_game_object4.cpp`)
return early when `xrr_script_health_write_refused(id)` (`mirror/xrr_mirror_registry.cpp`) is true.
It is true for an avatar on any machine, and for a mirror (alive or dead) on a peer. The refusal is
logged at most once a second. The reason: the owner streams that health, and a positive write would
revive a corpse.

## The peer avatar

**xrRazom: the avatar is an actor-class entity that is never the player.** `CXrrPeerAvatar`
(`player/xrr_peer_avatar.*`) derives from `CActorMP` → `CActor`; its section is `[xrr_avatar]` and its
clsid `XRRAVATR`. The host spawns one per peer. A peer holds a local avatar for every other player:
one for the host's own actor and one for each other peer, never one for itself
(`bulk_add_peer_avatar`, `player/xrr_peer_proxy.cpp`). The spawn strips `M_SPAWN_OBJECT_ASPLAYER` (see
[alife-objects-ids.md](alife-objects-ids.md#ids)). The engine's own remote-actor branch of
`shedule_Update` animates the avatar once its `NET` / `NET_A` queues are fed. Overrides worth knowing:
- `Hit` never applies damage locally, because avatar health is owner-authoritative. It relays the hit
  to the player the avatar stands for (`xrr_relay_npc_hit_to_peer` on the host,
  `xrr_send_peer_actor_hit` on a peer).
- `Die` bypasses `CActor::Die`, which is written for the player (death camera, game-over tutorial), and
  calls `CEntityAlive::Die` directly, then plays `CActor::Die`'s death cry (`sndDie`) itself.
  `apply_death`, on the owner's `PLAYER_DIED`, is the only way an avatar dies; `apply_player_state`
  keeps streamed health above zero.
- `CActor::Load` builds the death sounds' path from the object name (`cName()`), not from a key, so
  for an avatar (`xrr_is_remote_authored`) it uses `actor` instead: `[xrr_avatar]` ships none.
- `net_Export` / `net_Import`, `net_Relevant` and `OnEvent` skip `CActorMP`'s vanilla-MP versions.
- `UpdateArtefactsOnBeltAndOutfit` is empty: `CActor`'s version keys its interval on a function-local
  static shared by every `CActor`, so an avatar running it would starve the local player's update.
- `cam_Set` pins `cam_active = eacLookAt`. `renderable_Render` draws the full third-person body only
  when the camera is not `eacFirstEye`, which `CActorMP::cam_Set` would pin.
- `net_Spawn` removes the two local-player PDA spots `CActor::net_Spawn` adds to every actor
  (`actor_location`, `actor_location_p`), and kicks `g_SetAnimation(mstate_real)`, so the body is not
  in bind pose until its first `PLAYER_STATE`.

**xrRazom: the avatar has a deliberate no-op binder and is never saved.** `[xrr_avatar] script_binding
= xrr_core.bind_avatar` (`mod_system_xrr_proxy.ltx`) names an empty function: an empty
`script_binding` makes `CScriptBinder` fail a functor lookup on every spawn, and `bind_stalker` would
clobber `db.actor`. `CSE_ALifeCreatureActor::can_save()` (`xrServer_Objects_ALife_Monsters.cpp`) defers to
`flCanSave` for `CLSID_XRR_PEER_AVATAR` only; the real actor keeps vanilla's hard `true`, so no flag
in spawn or save data can stop it saving. The host clears `flCanSave` on the avatar's CSE after `switch_online` (`pin_proxy_online`,
`player/xrr_peer_proxy.cpp`), as `sync/xrr_possession.cpp` does on its items.

### What the avatar carries

**xrRazom: on the host, the avatar holds the peer's real, full inventory.**
`xrr_materialize_avatar_inventory` (`sync/xrr_possession.cpp`) runs once the avatar is online after
`CLIENT_READY` (queued by `handle_client_ready`, `net/xrr_rpc_join.cpp`). It reads PeerDb, xrRazom's
persistent per-peer data:
- It creates one entity per PeerDb `inventory` entry, at the id PeerDb records, with no slot filtering.
- It clears `flCanSave` on each, because the avatar is never saved.
- An id the loaded world already owns stays PeerDb-only and is logged.

So on the host, `get_total_weight()`, `item_in_slot(...)` and `active_item()` on the avatar answer with
the peer's gear. A mod function that reads `db.actor:<inventory thing>` for a peer needs no new sync.
Run it under the **identity swap**, which points `db.actor` at the avatar (`XrrPlayerIdentityCall`, see
[the identity swap](#the-identity-swap)), and its reads land on the peer's real items.
`XrrAlife():PartyItemCount` (`net/xrr_net_script.cpp`) counts from PeerDb instead. That is a separate
model, not evidence that the avatar is empty.

**xrRazom: worn slots follow by id; belt and backpack placement does not.** `PLAYER_EQUIPPED` carries
the sender's outfit, helmet and torch ids. `CXrrPeerAvatar::reconcile_worn_gear` slots each wanted item
from the avatar's real inventory:
- The outfit goes first, because slotting it moves a helmet the outfit does not allow into the
  backpack.
- When an item arrives late, `reconcile_worn_gear` retries from `OnItemTake`.

Known gap: belt and backpack placement keep their join-time state.

**xrRazom: some player state is not inventory; each has its own reach.**
- Stance (`mcCrouch` and the rest) lives in `mstate_real`. It arrives through `AI_FLAGS` and
  `PLAYER_STATE`'s trailing movement word (`m_xrr_wire_mstate`), readable as
  `XrrPlayers():AvatarMoveState(id)`. `IsMoveState(...)` (`_g.script`) reads
  `level.actor_moving_state()`, the local player's state; the identity swap redirects it to the avatar.
- "Recently fired" arrives as `ACTOR_SHOTS`; the avatar's weapon then raises `eOnWeaponFired`, which
  `CXrrPeerAvatar::net_Spawn` routes to the `avatar_on_weapon_fired(avatar, wpn, ammo_elapsed)` callback.
  It is set there, not in `bind_avatar`: `CGameObject::net_Spawn` runs the script binding before
  `reinit()`, which clears every callback. †
- `XrrPlayers()` also exposes `IsProxySafemode` and `IsProxyWeaponStrapped`.

### Info portions

**xrRazom: the avatar has no info portions of its own.** `CXrrPeerAvatar::TransferInfo` and `HasInfo`
forward to the local actor (`g_actor`). The reason: vanilla `give_info(x)` is
`db.actor:give_info_portion(x)`, and `CInventoryOwner::TransferInfo` writes the calling object's own
registry. Under the identity swap `db.actor` is the avatar. Without the forward, a mod inside a
before-hit listener would write a given info portion into the avatar's registry, so the host's actor
would never have it; a test would read the avatar's empty registry.

Two narrower shapes do not work:
- Binding the avatar's registry to id 0 still runs `CActor::OnReceiveInfo` (`actor_communication.cpp`) on
  the avatar. That raises `eInventoryInfo` on the avatar, whose binder (`bind_avatar`, `xrr_core.script`)
  registers none, so the host's `actor_on_info_callback` listeners miss the give.
- Forwarding `TransferInfo` alone leaves `HasInfo` reading the avatar's own registry, so `has_info` under
  the swap reads empty.

### Local-view landmines in `CActor` code

**xrRazom: `CActor` methods that read local-view globals misbehave on the avatar.** `g_player_hud`,
`HUD().GetPick()`, `Actor()` and the cameras all describe the local player. When avatar behaviour looks
relative to the observer, grep the `CActor` method for those globals first. Known instances:
- `CActor::g_fireParams` (`Actor_Weapon.cpp`) builds the fire ray from the local HUD pick, so a replayed
  avatar shot would fire along the observer's own view. `CXrrPeerAvatar::g_fireParams` uses the
  sender's ray carried by `ACTOR_SHOTS` (`set_shot_ray`). Launchers take it too:
  `CWeaponMagazinedWGrenade::LaunchGrenade`, `CWeaponRG6` and `CWeaponRPG7` call `E->g_fireParams`. A
  knife swing, which has no `ACTOR_SHOTS`, uses the avatar's first-eye camera, rebuilt from the synced
  camera angles.
- The wire `vel` of `PLAYER_STATE` is not a speed. The sender fills it from `GetMovementSpeed()`, which
  is `NET_SavedAccel`, the commanded acceleration (about 10× the speed). Never cap or seed from it; use
  the `PLAYER_PHYS` slice's `phys_lin_vel`, kept as `m_xrr_wire_speed`.
- `make_Interpolation` needs `Position()` re-anchored to the physics body every frame.
  `PH_B_CrPr` takes its start point from `Position()` (`Actor_Network.cpp`), which vanilla refreshes only
  at scheduler rate. A stale start point inflates the spline velocity until props break on contact.
  `CXrrPeerAvatar::UpdateCL` re-anchors it, and `make_Interpolation` caps the spline velocity at
  `m_xrr_wire_speed × 1.25 + 0.5`.

### Replaying weapons on the avatar

**Vanilla: a rocket launcher attaches its rocket asynchronously.** `CRocketLauncher::SpawnRocket`
only queues an `M_SPAWN` through `Level().Send`. The fake rocket attaches later, through
`GE_OWNERSHIP_TAKE` (`CWeaponRG6::OnEvent` → `AttachRocket`), at least a frame on. So when a refill
and a `FireStart` land in the same tick, `FireStart`'s `getRocketCount()` gate fails, and the shot is
silently skipped.

**xrRazom: a replayed launcher is re-chambered ahead of the next shot, not in its tick.**
- After a replayed launch, `CWeaponRG6`'s fire path spawns the next fake rocket at once, for a magazine
  that holds more than one (`firer_is_mirror && iAmmoElapsed > 1`, `WeaponRG6.cpp`). Despite its
  name, `firer_is_mirror` is `xrr_is_remote_authored(E)`, so it is true for an avatar too.
- A single-shot launcher is refilled on the reload edge (`CXrrPeerAvatar::apply_weapon_state` →
  `refill_weapon`).

Known gap: the first shot after a fresh equip can be a dud.

**xrRazom: a replayed weapon never misfires.** `CWeapon::CheckForMisfire` (`Weapon.cpp`) returns false
when `xrr_is_remote_authored(H_Parent())`; misfire is decided on the owning machine.

**Vanilla: a knife swing never reaches `OnShot`.** `CWeaponKnife::FireStart` only calls
`SwitchState(eFire)` and never reaches `CShootingObject::FireStart`, so no `OnShot` and no
`ACTOR_SHOTS` fire for a knife.

**xrRazom: knife swings travel as weapon-state edges.** The sender relays them as `eFire` / `eFire2`
edges on `WPN_STATE_EDGE` (from `CWeapon::SwitchState`, `Weapon.cpp`), and
`CXrrPeerAvatar::apply_weapon_edge` replays them. The sender also sets the `FLAG_FIRING` bit for a
knife, but nothing on the avatar reads it: the avatar reads only `FLAG_STRAPPED`, `FLAG_SAFE` and
`FLAG_AIM` from `AI_FLAGS`.

**Vanilla: missile and weapon states share one enum.** `CMissile` and `CWeapon` both extend `CHudItem`'s
state enum, so `eThrowStart == eFire` and `eThrow == eReload` numerically.

**xrRazom: a missile edge carries a sentinel so it never reads as a weapon state.** Its sub-state is
`XRR_WSE_SUB_MISSILE` (0xFF) (`Missile.cpp`), and `apply_weapon_edge` tests that first. Without the
sentinel, a racing edge would read as a reload. The projectile itself spawns only from
`PLAYER_GRENADE_THROW`.

**Vanilla: `CWeapon::SwitchState` only queues the state.** It calls `SetNextState` and sends
`GE_WPN_STATE_CHANGE` to the weapon's own id (`Weapon.cpp`); `OnStateSwitch` and `SetState` run when
that event is dispatched, so a state sampled inside `SwitchState` can be stale by then.

**xrRazom: relay a toggle at the point it flips, as an absolute state.** The grenade-launcher mode is
sent from `CWeaponMagazinedWGrenade::OnStateSwitch(eSwitch)` after `SwitchMode()` succeeds, carrying
the post-flip mode, not the intent sampled in `CWeapon::SwitchState`. The receiver converges on the
value instead of tracking toggle parity, and falls back to a silent `SetGrenadeLauncherMode` when the
avatar's weapon is busy.

### Animation

**xrRazom: one hand-device channel drives the avatar's torso.** Detector, PDA and hand light (a
`CFlashlight` section, one with `light_section`) are mutually exclusive in the hand, so one
`PLAYER_EQUIPPED` device id carries all of them. Once the avatar holds that item,
`CXrrPeerAvatar::note_detector_section` classifies its section (`XrrDeviceTorso::classify`,
`mirror/xrr_device_torso.cpp`) and runs the device torso state machine. `CActor`'s animation selection consults the machine through
`xrr_device_torso_motion` (`ActorAnimation.cpp`). Binoculars arrive through the weapon channel as a real
`CWeapon` with the actor's native pose, so both the torso machine and the visual attachment skip them.

**xrRazom: a crouched skeleton never gets a standing torso pose.** `XrrDeviceTorso::resolve_handheld`
with `cr_strict` returns no motion when an `xrr_cr_torso_*` clip is missing, rather than fall back to a
`norm_torso` one. A standing pose on a crouched rig breaks the rig.

**xrRazom: zoom and safe mode are player-only flag bits.** `FLAG_AIM` and `FLAG_SAFE`
(`ai/xrr_ai_flags.h`) are set only by the player encoder; the NPC encoder leaves those two bits clear.

**xrRazom: consumable use clips start in C++.** `CInventory::Eat` (`Inventory.cpp`) calls
`xrr_on_actor_item_use` with the eaten section, which sends the use gesture to the other machines.

**xrRazom: a full-body gesture presets the whole body.** `CActor::xrr_full_body_motion()` (virtual,
`Actor.h`; invalid outside a session) is consulted before the per-part selection in `CActor::g_SetAnimation`
(`ActorAnimation.cpp`). A valid motion presets legs, torso and head to one clip, as vanilla does for the
`all_attack_*` throw states, and the per-part selection is skipped. The avatar returns its `PEER_ANIM`
full-body clip until `m_xrr_full_body_end_ms` (wire duration + 200 ms, `play_use_anim`), or its phased
gesture; the local actor returns its own phased gesture (`xrr_local_full_body_motion`). The wounded
crawl (`xrr_wounded_full_body_clip`) applies only when this gave nothing.

**xrRazom: the spine and shoulder aim bend can be switched off.** `CActor::xrr_torso_pitch_active()`
(virtual, `Actor.h`) gates the pitch bend in `Spin1Callback` / `ShoulderCallback` (`ActorAnimation.cpp`).
It is off while a gesture plays (`m_xrr_gesture_playing`); the avatar also turns it off for a strapped
weapon and lowered binoculars (`CXrrPeerAvatar::xrr_torso_pitch_active`).

**xrRazom: the relaxed stance applies to every actor, solo included.** `xrr_relaxed` in
`CActor::g_SetAnimation` holds in the normal stance (not crouch or climb) with no active item,
`m_bSafemode`, an active weapon in `strapped_mode()`, or binoculars not zoomed. It picks relaxed walk and
run legs (`xrr_relaxed_legs_motion`; not on a landing, turn, fall, jump or sprint) and a lowered-arm torso (`xrr_relaxed_torso_motion`, resolved with
`ID_Cycle_Safe`, falling back to vanilla's ready pose when a clip is missing). Crouch and climb keep the
vanilla sets. It is not session-gated, so the local player's third-person body and shadow show it too.
`strapped_mode()` makes `g_SetAnimation` pose empty-handed; only stalkers, mirrors and avatars set it.

## How vanilla code and Lua see the avatar

### Class tests

**Vanilla: `IsStalker` and `character_community` reject the avatar.** `IsStalker` (`_g.script`)
admits only `clsid.script_stalker`, `script_actor`, `stalker` and `actor`. The avatar's clsid,
`XRRAVATR`, is none of them. One registration backs both the object and its server entity
(`ADD(CXrrPeerAvatar, CSE_ALifeCreatureActor, CLSID_XRR_PEER_AVATAR, "xrr_avatar")`,
`src/xrServerEntities/object_factory_register.cpp`), so `se_obj:clsid()` is `clsid.xrr_avatar` too,
and every `IsStalker(nil, se_obj:clsid())` alife sweep (vanilla `pda.calculate_rankings`, the repo-root
`aaaa_script_fixes_mp.script` override of it) also rejects the avatar. `character_community` answers
`"monster"` for anything `IsStalker` rejects, so without a patch the avatar reads as an enemy to every
faction. `IsStalker` is the only `Is*` helper in `_g.script` that names actor clsids; the base scripts'
direct `clsid.actor` checks (e.g. `utils_obj.is_actor`) are real actor-identity tests.

xrRazom fixes the two differently (`xrRazom/gamedata/scripts/xrr_patch_common.script`):
- `character_community` is patched globally (`patch_character_community_avatar`): for the avatar's
  clsid it returns the object's own `character_community()` when that is non-empty, else falls back to
  vanilla (`"monster"`). The avatar carries `actor_<faction>`, tracking its disguise outfit
  (`actor_stalker` without armour), as vanilla's raw return does for the real actor. So a mod that keys
  a table by plain faction names drops avatars even after an `IsStalker` fix; strip the prefix, as
  `player_faction` does ([Meet, talk and conditions](#meet-talk-and-conditions)).
- `IsStalker` is not patched globally but swapped per site, because many vanilla gates must keep
  excluding the avatar (below). `XrrAvatarAwareCall` (the local `call_with_proxy_isstalker`) installs
  an `IsStalker` that also admits the avatar. It calls the wrapped function under `pcall`, then
  restores the global synchronously; the swap is depth-counted. A mod that saved `IsStalker` mid-swap
  and restored it afterwards leaves the proxy installed. The swap guards against that: it never
  captures its own proxy as the original, which would recurse.

**xrRazom: read avatar state through the client object, never its server entity.** The avatar's CSE
serves none of the trader or creature luabind methods (`alive`, `rank` and `character_name` resolve
nil), so a Lua `se:` call on it errors; C++ `smart_cast` is unaffected. That was seen in a run once and
not re-checked. `avatar_entry_obj` (`xrr_patch_pda.script`) reads through the client object. So never
let a swap admit an avatar into code that then calls CSE methods on it: `xrr_patch_kill_tracker.script`
wraps only `ish_kill_tracker.safename`, not `new_kill`, whose `kse_obj:character_name()` branch errors on
the avatar CSE.

**xrRazom: where an avatar meets an `IsStalker` gate.** Its binder is empty and its CSE is never saved
([The peer avatar](#the-peer-avatar)), so it is never in `db.OnlineStalkers` or the natural
`db.storage` (the host's helicopter registration, `heli_sync_proxy_targets`, is the exception). Its CSE
is in the live alife registry on both machines, so `alife():object(i)` sweeps meet it, as do
`level.object_by_id`, a death or hit `who` and a zone's `obj`. On a peer only the other players are
avatars; mirrors keep their real clsid, so `IsStalker` is right for them. AI-side streams run only on
the host, so the patched gates below are host-side.

Some vanilla `IsStalker` gates are correct as they stand: they decline an avatar, and need no guard.
- `game_statistics.increment_npc_statistic`: a peer's action never credits the host's stats there.
- `bind_monster`'s killer branch (`IsStalker(who) and who:alive()`, repo-root
  `gamedata/scripts/bind_monster.script`).
- The `xr_corpse_detection` corpse scan (`IsStalker(obj) or IsMonster(obj)` on dead objects): admitting
  an avatar would queue a downed player's body and end in `corpse:transfer_item`, an NPC stripping the
  player.
- The `s_kill_count` gate (`IsStalker(who) and who:alive()`) in
  `xr_motivator.motivator_binder:death_callback`: inert in vanilla, since it loads, clamps and saves the
  count without incrementing it.
- The `bind_heli.heli_binder` and `bind_physic_object` killer branches; a peer's heli kill is credited
  by `patch_heli_kill_attribution` (`xrr_patch_common.script`).
- `xrs_facer` (and the repo-root `aaaa_script_fixes_mp.script` copy): `xrs_facer.check_enemy` refuses an
  avatar regardless of `IsStalker`.

Other gates are patched because they must see a peer. Each engages only when
`XrrPlayers():IsPlayerDummy` holds for the killer or target (the `is_enemy` /
`ignore_enemy_by_overrides` wraps also need `XrrPeerCount > 0`); all are in `xrr_patch_common.script` unless
named:
- `patch_motivator_death_dispatch`: after the original `xr_motivator.motivator_binder.death_callback`
  runs, it re-raises `npc_on_death_callback` for an avatar killer and stamps `death_by_id` and
  `death_time` (`game.get_game_time()`). Vanilla's own dispatch stays gated out, so a listener sees the
  death once.
- `patch_game_relations_avatar_killer`: wraps `game_relations.online_npc_on_death` in the swap and
  re-registers it on `npc_on_death_callback`, because vanilla registers it by function value.
- `patch_dynamic_news_avatar`: class patches of `DynamicNewsManager:monster_on_death_callback` and
  `:RadioInHeli`. The manager registers `self`, so a class patch covers the GAMMA override too. On a peer
  both are stubbed out (`xrr_patch_client.script`).
- `patch_combat_ignore_proxy_bypass` on `xr_combat_ignore.is_enemy`: for an avatar it dispatches
  `on_enemy_eval` under the class swap and honours `flags.override`, then runs the vanilla body under
  the peer's identity with that body's own dispatch skipped
  ([the Lua enemy filter](#the-lua-enemy-filter)). Without its own dispatch, every mod hooking it (truce
  zones, alliances, companion protection; e.g. `xrr_patch_rostok_peace_zone`, `xrr_patch_pba`) is inert
  for peers. On a peer the wrapper never runs ([What a mirror still runs](#what-a-mirror-still-runs)).
- PDA rankings (`xrr_patch_pda.script`): vanilla `calculate_rankings` runs untouched; the
  `on_game_start` wrapper then inserts each live avatar into the visible slice by `character_rank()`,
  and `on_ranking_request` builds avatar rows through `avatar_entry_obj` and counts the avatars above
  the peer from the peer list.
  Avatars are kept out of the vanilla CSE sweep on purpose: routed through it, `on_ranking_request`
  fails at `se:alive()` and the peer's board stays empty.
- GAMMA target-ID mods are one class, handled with `XrrAvatarAwareCall`, one patch file per mod, each a
  no-op without its mod: `xrr_patch_kill_tracker.script` (`ish_kill_tracker.safename`) †, and
  `xrr_patch_stealth.script` (`visual_memory_manager.get_visible_value`, gated on `stealth_mcm`; the
  engine looks the functor up by name per call, so it needs no re-registration).
- `patch_rank_name_avatar`: `ranks.get_obj_rank_name` picks the stalker rank table only for
  `IsStalker` / `IsTrader` clsids, so for the avatar's clsid it runs under `call_with_proxy_isstalker`;
  every caller, the PDA rankings included, gets a stalker rank name.

Known gaps:
- Low-confidence AI sites reject a peer and stay unfixed until a tester reports the behaviour:
  `xr_camper`'s `action_patrol:process_danger` (the urgent-danger test on `best_danger_object`),
  `mob_camp:select_state` (its `h.who` gate), and `npc_on_hear_callback` (in the table below).
- GAMMA's `factionID_hud_mcm` shows no faction-ID card on a teammate; it is deliberately left
  unhandled.

**xrRazom: C++ type checks see the avatar as an actor; Lua clsid checks do not.** The avatar is a
`CActor`, so every `smart_cast<CActor*>` site treats it as an actor automatically. Two examples are the
dog-pack attack (`CStateGroupAttack::execute`, `group_state_attack_inline.h`) and the NPC gaze point
(`CSightAction::execute_object`, `sight_action.cpp`). Such a site inherits every `CActor` branch,
including the ones keyed on `IsFocused()` or `HUDview()` that are meant for the local player, so check
those branches. The avatar's script clsid is its own, so Lua type tests (`IsStalker`,
`clsid.script_actor`) still reject it and need the class-test handling above.

Two other kinds of **actor-anchored site** (code that assumes a single actor) are not fixed by the
avatar's class:
- **Camera-anchored** sites (`Device.vCameraPosition`, Lua `device().cam_pos`): a peer is still not the
  host's camera. Fix with the nearest of {host camera, every peer}, using `xrr_nearest_peer_dist_sq`
  (-1 outside a hosted session). `CStepManager::update` (`step_manager.cpp`) does this for footstep
  sounds, `CScriptZone::shedule_Scale` (`script_zone.cpp`) for restrictor tick rate and
  `CCustomZone::shedule_Scale` (`CustomZone.cpp`) for anomaly tick rate. A pass that
  needs the peer's facing takes `xrr_peer_anchors`, as `CalculateBonesThread` does
  ([NPC refresh](#npc-refresh-and-interpolation)).
- **Actor-singleton** sites (`Actor()`, `Level().CurrentEntity()`, `db.actor`, `AC_ID`,
  `alife():actor()`): they still resolve to the one local actor. Fix each one:
  - in Lua, with `xrr_patch_common.nearest_player_dist_sqr` or `XrrAnyPlayerWithin` when the site
    reads only distance;
  - with `XrrPlayerIdentityCall` when it reads more of the player (outfit, relation, `see`);
  - with `XrrIsPlayerId(id)` for an `id == AC_ID` test.

  `xrr_patch_restrictor_logic.script` does this on the host for every `on_actor_*` switch condition of
  `xr_logic.try_switch_to_another_section`, and for `xr_conditions.dist_to_actor_le`,
  `dist_to_actor_ge` and `actor_see_npc`. The other `actor_*` condlist conditions still read the host.

**xrRazom: an actor-singleton site needs no conversion when it runs on every machine and serves only
that machine's player.** Each machine then evaluates it against its own `Actor()`. Examples:
- A stalker mirror runs vision, memory and the `CNPCBeforeLookAtActor` functor in
  `CAI_Stalker::shedule_Update` before its `xrr_peer_world()` return. Its head-tracking bone callback
  `CAI_Stalker::LookAtActor` runs at render. So on a peer's screen, an NPC should turn to that peer.
  That is read from the code; nobody has seen it in-game.
- `CAI_Trader::LookAtActor` works the same way.
- So does the pseudogiant's stomp quake: `CPseudoGigant::event_on_step`, raised from `CStepManager::update`
  in `UpdateCL`.
- Monster aura damage is pulled by the victim.
  `CActorCondition::AffectDamage_InjuriousMaterialAndMonstersInfluence` sums the auras in the victim's
  own `feel_touch`. The host never ticks an avatar's condition: `CEntityAlive::shedule_Update` returns
  first for `xrr_is_remote_authored`.

An `Actor()` read after the mirror's `xrr_peer_world()` return runs only on the host, and is a real
gap.

**Actor-anchored sites still open.** Each measures only the host's camera or actor. Unmarked files
are base-game scripts. "repo-root" means the engine's companion `gamedata/scripts/`.

| Site | Kind | Fix shape |
| --- | --- | --- |
| `CAI_Stalker::shedule_Update` (`CNPCBeforeLookAtActor`, `NPCsLookAtActorMinDistance`) and `CAI_Stalker::LookAtActor` (`ai/stalker/ai_stalker.cpp`) on the host: as the host sees it, an NPC turns its head only to the host actor | singleton | measure the nearest player |
| `anomaly_restrictor_update` (repo-root `aaaa_script_fixes_mp.script`): dynamic anomaly evasion | camera | min with `nearest_player_dist_sqr` in both filters |
| `script_action_danger_corpse` (`xr_danger.script`): a witness turns hostile to the killer | singleton | `XrrIsPlayerId(killer:id())` for `== AC_ID` |
| `npc_on_hear_callback` (`xr_danger.script`): scripted danger from hits and shots; `IsStalker(who)` rejects a peer outright | type test, singleton | `IsStalker` swap and `XrrIsPlayerId(who_id)` |
| `trans_outfit.transparent_gg` (repo-root `aaaa_script_fixes_mp.script`): outfit-blindness vision range | singleton | per NPC, the nearest player's distance and outfit |
| `se_smart_terrain:update` → `try_respawn` (`smart_terrain.script`): no respawn near the player | singleton | nearest-player `dist_to_actor` on the host |
| `sim_squad_scripted:check_online_status` (repo-root `sim_squad_scripted.script`): online-exclusion bubble | singleton | `XrrAnyPlayerWithin(squad, excl_dist)` |
| `sim_squad_scripted:update` (repo-root `sim_squad_scripted.script`): `dist_to_actor`, Survival help target | singleton | nearest-player distance |
| actor target in `simulation_objects.script`: squads never target a peer | type test, singleton | the avatar as a sim target; needs a design |
| `eva_kill_wounded` (`xrs_kill_wounded.script`): the wounded never surrender to a peer | singleton | nearest player for distance and relation |
| `evaluator_dont_shoot:check_all_in_los` (`rx_ff.script`): NPCs fire through a peer | singleton, type test | test every alive player in the line of fire |
| panic target loop (`axr_stalker_panic.script`): panic focus on the player | type test | an avatar-aware clsid test |
| `action_beh` (`axr_beh.script`) outside companions: cover and look target | singleton | identity swap to the nearest player |
| `unstuck` (`axr_companions.script`): companion catch-up teleport | singleton | measure to the companion's leader |
| warfare escort smart pick (`axr_companions.script`) | singleton | follows `smart_terrain`'s `dist_to_actor` |
| `npc_on_update_force_trader_update` (repo-root `aaaa_script_fixes_mp.script`): restock within 30 m | singleton | `XrrAnyPlayerWithin(npc, 30)` |
| `near_actor` (`xr_gather_items.script`): NPCs leave loot at the player's feet | singleton | `XrrAnyPlayerWithin`; cosmetic |
| spawn-point pick (`sr_crow_spawner.script`): crows spawn out of the player's sight | singleton | nearest-player distance; cosmetic |
| `CBaseMonster::set_state_sound` (`base_monster.cpp`): distant idle-sound variant | singleton | `xrr_nearest_peer_dist_sq`; cosmetic |

### The identity swap

**xrRazom: `XrrPlayerIdentityCall` runs a function as if the avatar were the player.**
`call_with_player_identity(avatar, fn, ...)` (`xrr_patch_common.script`) sets `db.actor` and `AC_ID` to
the avatar, points `level.actor_moving_state` at the avatar's movement word (so `IsMoveState` answers
with the peer's stance), and runs `fn` inside the `IsStalker` swap. The first three are needed: `AC_ID` alone misses every
`db.actor:id()` gate and leaves code that passes its gate reading the host's `db.actor`; `db.actor`
alone misses the `AC_ID` tests; without `IsStalker` the stand-in fails a test the real actor passes. It
saves the values it finds rather than vanilla's, so it nests. It takes the swap's `(ok, result)` pair
directly, restores both globals, then raises `error(result)` on failure; a second `pcall` layer would
turn a handler error into a silently discarded hit.
Users:
- `patch_before_hit_identity_swap` wraps `CAI_Stalker__BeforeHitCallback` and
  `CBaseMonster__BeforeHitCallback`. A hit whose draftsman (the hit's attacker, see [Hits](#hits)) is
  an avatar runs under that peer's identity, because mods identify the player as
  `shit.draftsman:id() == AC_ID`. Details below.
- `xr_danger.evaluator_danger:evaluate` runs under the identity of the peer behind a danger
  (`patch_combat_ignore_proxy_bypass`). The source is `dependent_object() or object()`, except that a
  grenade danger takes `object()`, the thrower, first. Any other source keeps only the `IsStalker`
  class swap, because `is_danger`'s corpse branch tests `IsStalker(killer)`. With no peers it calls the
  original under `pcall` only.
- Per-mod patches run one mod function for one peer, e.g. `xrr_patch_companions.script`.

**Vanilla: the engine looks the before-hit dispatcher up by name on every hit.** `CAI_Stalker::Hit`
(`ai/stalker/ai_stalker_fire.cpp`) and `CBaseMonster::Hit` (`ai/monsters/basemonster/base_monster.cpp`)
fetch `_G.CAI_Stalker__BeforeHitCallback` / `_G.CBaseMonster__BeforeHitCallback` through
`ai().script_engine().functor` each time (unless `lua_use_functor_cache` is on:
[lua-script-env.md](lua-script-env.md#callbacks-and-registries)), and discard the hit when it returns
false or nil (`if (!funct(...)) return;`).

**xrRazom: the before-hit wrap runs at the dispatcher, for avatar-attributed hits on the host.**
- `patch_before_hit_identity_swap` is installed from `xrr_patch_common.apply()`, which
  `xrr_callbacks.script`'s `on_game_start` calls after every mod script has loaded. A mod that replaces
  either global at file scope is therefore captured as the original and runs under the wrap. The wrap
  returns the dispatcher's result unchanged.
- It tests `XrrPlayers():IsPlayerDummy(shit.draftsman:id())` and nothing else. That is false in solo and
  for a peer's own (id 0) draftsman, so it engages only on the host, for any hit whose `who` is an
  avatar: relayed through `xrr_handle_peer_npc_hit` or native to the host. Unlike most
  `xrr_patch_common` wraps it is not gated on `XrrPeerCount > 0`. `draftsman` stays the avatar, so a
  handler can still recognise the peer and decline.
- It sits at the dispatcher rather than in `xrr_handle_peer_npc_hit` so it covers native host-side hits
  too; setting Lua globals from C++ around `Hit()` would be a DLL→Lua→DLL round-trip.
- Only those two dispatchers are wrapped. `CActor__BeforeHitCallback` (`CActor::Hit`, `Actor.cpp`) is
  left out on purpose: a hit on an avatar never reaches it on the host, because `CXrrPeerAvatar::Hit`
  relays instead of calling the inherited `Hit`, and a PvP hit is applied on the victim's machine with
  the victim as attacker (`xrr_handle_peer_actor_hit`), so a swap there would turn an external hit into
  a self-hit. `CPseudoGigant__BeforeHitCallback` (`CPseudoGigant::on_threaten_execute`,
  `pseudo_gigant.cpp`) has the gigant as attacker by construction.
- The install logs `[xrRazom][common] before-hit dispatch: peer hits judged as player hits`, or
  `INSTALL FAILED: _G.<name> missing` when a global is absent.

**xrRazom: the swap is blanket, with enumerated declines.** Most before-hit handlers are world-facing
and become correct under it, so a future mod in the idiom defaults to correct. The swap fixes gates,
not where effects land: a player-personal handler (skill XP, belt perks, tutorial flags, a crime bit)
would write the host's state, so `xrr_patch_skills`, `xrr_patch_pba`, `xrr_patch_npe_tutorial`,
`xrr_patch_rostok_peace_zone` and `xrr_patch_nta` decline on the host, and the peer applies its own
through `raise_before_hit` (mechanism in
[npc_mirror_sync.md](../guides/npc_mirror_sync.md#player-owned-hit-perks)). Re-audit the before-hit subscribers when the GAMMA
profile changes.

Known gaps:
- The post-hit binder dispatch (`npc_on_hit_callback` / `monster_on_hit_callback`) is not swapped;
  PBA, for one, gates it on `who:id() ~= AC_ID`.
- No scoped swap reaches a handler that stores the draftsman's id at hit time and classifies it later:
  GAMMA's Soulslike records `draftsman_id` at the hit and reads it at death, so a peer kill reads as
  `Other`.

**xrRazom: `XrrIsPlayerId(id)` is the co-op reading of a script's `id == 0` test.** It needs no swap:
it is true for id 0 and, in a session, for any avatar id (`xrr_patch_common.script`). `AC_ID` is the
constant 0 (`_g.script`), so a mod that writes `draftsman:id() == 0` instead of `== AC_ID` is out of the
swap's reach; such a site takes `XrrIsPlayerId` through a rewrite or a per-mod patch, as
`xrr_silent_kills.ltx` does.

### Meet, talk and conditions

**Vanilla: `xr_meet`'s manager is hardwired to `db.actor`.** `Cmeet_manager` takes distance, `see` and
the look target from `db.actor`. xrRazom extends greet and bye, `threat_na`, gtfo, commander threats and
the peer talk gate to avatars on the host (`xrRazom/gamedata/scripts/xrr_patch_meet.script`).

**Vanilla: a condlist evaluated with an avatar treats it as "the actor", with two exceptions.**
`xr_logic.pick_section_from_condlist(obj, npc, condlist)` passes `obj` to every `xr_conditions` function,
so `actor_*` conditions work on the avatar. Two do not look at their argument:
- `actor_is_safemode` returns `game.actor_weapon_lowered()`, the local player's;
- `actor_has_weapon` tests `active_item()`, and a strapped weapon stays the active item.

xrRazom patches both for avatars on the host (`patched_actor_is_safemode`, `patched_actor_has_weapon`),
reading `XrrPlayers():IsProxySafemode` and `IsProxyWeaponStrapped`. Info-portion clauses in the same
condlist still read `db.actor`.

**xrRazom: the talk gate judges a peer by its own faction.** `xr_meet.init_meet` bakes the enemy or
neutral profile once, against the host's community. `xrr_patch_meet.script` re-derives the two fields
talking depends on, `use` and `snd_on_use`, per player. `player_faction` reads the avatar's own
`character_community()` and strips an `actor_` prefix; it never calls the `character_community` global.
Known gaps:
- Greeting and animation keep the profile baked against the host.
- While the host has peers (`meet_sync_active()`), `eva_evaluate` (`xrr_patch_meet.script`) calls the
  captured `xr_meet.evaluator_contact.evaluate` first, so a mod's veto in it is honoured: GAMMA
  Perk-Based Artefacts' Phantom Pacifist (`af_star_phantom` / `af_moh_invisibility`) applies per NPC, and
  so also suppresses the NPC's reaction to peers. Only when the original reached `update()` does the
  wrap add vanilla's remaining gates (the `gtfo` and commander-threat checks) per peer †. The
  `process_npc_usability` wrap calls the original first as well.

### Helicopters

**Vanilla: heli AI finds targets only through `db.storage[id].object` and `db.heli_enemies`.**
`heli_combat` scans `db.heli_enemies` (filled by `db.add_enemy`) and resolves each id through
`db.storage`. The avatar's binder, `bind_avatar` (`xrRazom/gamedata/scripts/xrr_core.script`), is
empty, so the avatar is in neither table. On the host, xrRazom registers every live avatar in both
tables every 1.5 s, and drops stale ones on disconnect (`heli_sync_proxy_targets`,
`heli_purge_proxy_targets`, `xrRazom/gamedata/scripts/xrr_callbacks.script`). GAMMA's corpse-danger path
also reads `db.storage[id].object`, so the registration stays even if helicopters stop needing it.

**Vanilla: a heli never targets a same-community non-actor.** `heli_combat:is_enemy` rejects anything
`IsStalker` / `IsMonster` refuse, so xrRazom runs it inside the `IsStalker` swap for an avatar
(`patch_combat_ignore_proxy_bypass`). The avatar then takes the non-actor branch:
- a same-community target returns false;
- any other target must carry `db.storage[id].heli_enemy_flag`, which `bind_heli.heli_binder:on_hit`
  sets on whoever hits the heli.

Only `AC_ID` reaches the actor branch, and that branch refuses a same-community actor too. So a peer of
the heli's own faction never draws its fire, exactly as the local player would not.

**Vanilla: `actor_always_enemy` is read in the actor branch alone.** A heli section with it (vanilla's
two Monolith helis, New Tasks' Skyfall heli) fires on the actor on sight; anyone else must have hit it
first. **xrRazom:** for such a heli the wrapper runs `is_enemy` under the avatar's full identity
(`XrrPlayerIdentityCall`), so the avatar takes the actor branch and gets the player's verdict. Other
helis keep the `IsStalker` swap, because the actor branch reads the pstor `heli_enemy_flag`, while
`heli_binder:on_hit` flags an avatar in `db.storage`. Tested on the Skyfall heli; the Monolith helis
not run. †

### Anomalies

**Vanilla: an anomaly activates only for stalkers, monsters and bolts.**
`_G.CCustomZone_BeforeActivateCallback` (`_g.script`), called by `CCustomZone::shedule_Update` for every
living object in its zone every tick, sends `anomaly_on_before_activate`; a `false` marks that object
`zone_ignore`, and a zone whose every object is ignored never wakes. `bind_anomaly_field.anomaly_on_before_activate`
sets `ret_value = false` for anything that is not `IsStalker`, `IsMonster` or `clsid.obj_bolt`, and for a
dead stalker or monster. The avatar feels zones the way the player does, so it reaches this gate.

**Vanilla: listeners that add NPC rules tell the player by id.** The companion
`aaaa_script_fixes_mp.anomaly_on_before_activate_pathfinding` exempts `AC_ID` and vetoes a live stalker
or monster until it is 1.1 m inside the zone's radius. NPC Die in Anomalies
(`zz_priler_nda_main.on_anomaly_before_activate`, not in GAMMA) exempts id 0 and vetoes a stalker its
combat-only, standing/walking, kill-cap or rank immunity covers. An object that passes `IsStalker` with
any other id takes these NPC rules.

**xrRazom: an avatar gets the player's verdict.** xrRazom wraps the callback
(`patch_anomaly_before_activate_proxy_bypass`): for an avatar it returns `alive()` without sending the
callback. Zone state is the host's ([anomaly zones](../guides/world_sync_objects.md#anomaly-zones)), so
a veto there would keep the zone idle for that peer on both machines. Zone damage is local, so on the
peer every listener still judges the peer's own actor.

Two further gates, `CAI_Stalker::feel_touch_contact` and `feel_touch_on_contact`
(`ai/stalker/ai_stalker_feel.cpp`), apply only to `CAI_Stalker`s; see
[anomaly gates for AI stalkers](#anomaly-gates-for-ai-stalkers).

## Hits

The **draftsman** is the hit's attacker as Lua sees it (`shit.draftsman`; `SHit::who` in C++).

**Vanilla: the `SHit` constructors zero `weaponID`.** Both constructors in `Hit.cpp` set
`weaponID = 0`, and id 0 is the actor (`AC_ID`, `_g.script`), so `level.object_by_id(shit.weapon_id)`
on such a hit is the actor, not a weapon: a handler that reads the weapon takes the actor for one. For
example, GAMMA's `grok_actor_damage_balancer.actor_on_before_hit` reads the weapon of a `fire_wound`
this way. A relayed bullet whose id does not resolve to a weapon lands as raw main-health damage, and
Body Health System's limb damage never runs.

**xrRazom: every hit relay carries the sender's real `weaponID`**, in `XrrHitWire`
(`core/xrr_hit_wire.h`; `to_shit` sets `h.weaponID`).

### Before-hit callbacks run on both machines

**xrRazom: a peer's hit on an NPC raises before-hit listeners on both machines.** The steps:
1. On the peer, a mirror's `CAI_Stalker::Hit` (`ai/stalker/ai_stalker_fire.cpp`) or `CBaseMonster::Hit`
   (`ai/monsters/basemonster/base_monster.cpp`) calls `xrr_on_mirror_hit` (`net/xrr_rpc_npc_hit.cpp`)
   and returns. This happens before the mirror's invulnerability gate, and for corpses too (the host
   shoves the real ragdoll).
2. `xrr_on_mirror_hit` runs only for a hit whose `who` is the local actor. It calls `raise_before_hit`,
   which fires `_G.CAI_Stalker__BeforeHitCallback` or `_G.CBaseMonster__BeforeHitCallback` on the mirror
   with a `CScriptHit` of the hit. That is the hitter's half: impact FX, perks, XP.
3. The peer then discards the `CScriptHit`. The original hit is what goes on the wire, so every
   mutation and veto is the host's.
4. The peer sends `PEER_NPC_HIT` to the host.
5. On the host, `xrr_handle_peer_npc_hit` rebuilds the hit with the peer's avatar as `who` and calls
   `target->Hit()`. The host's before-hit listeners then run under the peer's identity
   (`patch_before_hit_identity_swap`, see [the identity swap](#the-identity-swap)).
6. If the hit applied, the host answers `PEER_NPC_HIT_ECHO`. The peer lowers the mirror's health (never
   to zero) and raises `eHit` on it (`xrr_handle_peer_npc_hit_echo`).

**xrRazom: on the peer, before-hit runs with the peer's own actor as draftsman.** The draftsman is
id 0 on that process, so every literal `id() == 0` player test passes there. A stalker mirror also runs
its own vision and memory (see [Mirror NPCs](#mirror-npcs)), so `see()` and `best_enemy()` give a real
local verdict, independent of the host's. A victim-side decision with side effects therefore leaks
through the peer's `raise_before_hit` seam. For any before-hit consumer, trace both machines: the host
under the identity swap, and the peer through `raise_before_hit`.

Example: base-game silent kills would credit a kill on a mirror the host never killed, so
`xrr_patch_silent_kills.script` turns `gameplay_silent_kills` off on a peer. The accepted misses of the
peer-side seam are listed in
[npc_mirror_sync.md](../guides/npc_mirror_sync.md#known-gaps).

**Vanilla (GAMMA): Ballistics Overhaul (GBO) applies a player's damage to an NPC inside before-hit.**
`grok_bo.script`'s `npc_on_before_hit` writes `npc:set_health_ex(...)` and then sets
`shit.power = 0.0001`. (In the GAMMA profile the winning copy is the one Close Quarter Combat ships;
both copies do this.) So never relay a hit after a before-hit listener has mutated it: the host would
apply the damage twice. On the peer, the same listener's `set_health_ex` on a mirror is refused
([scripted health writes](#scripted-health-writes-and-death)). When the write kills, GBO calls its
`PBA_odc` perk dispatch in the same Lua frame, ahead of the engine's queued death (see
[alife-objects-ids.md](alife-objects-ids.md#ownership-and-events)).

**Vanilla (GAMMA): Close Quarter Combat's multihit fix vetoes a player's hit on an NPC.**
`momo_multihit_fix.script` wraps the GBO and damage-balancer before-hit functions and sets
`flags.ret_value = false` for the second bone one bullet hits. It is the only enabled GAMMA mod known to
veto such a hit (not re-verified across the whole mod list).

### Invulnerability and relayed hits

Vanilla's per-creature `invulnerable` flag and xrRazom's ownership of it on the peer are in
[alife-objects-ids.md](alife-objects-ids.md#ownership-and-events).

**xrRazom: the host judges a relayed hit's invulnerability against the hitting peer.** The flag encodes
`actor_true_enemy` against the host's actor only. So in `xrr_handle_peer_npc_hit`:
- When the target is invulnerable and `is_relation_enemy(avatar)` holds, the host lifts the flag with
  `set_invulnerable_direct(false)` for that one `Hit()`, and restores it if the target survives.
- When the target is invulnerable and the avatar is no enemy, a monster's hit is dropped on arrival. A
  stalker's still goes through `Hit()`, because a stalker runs its before-hit listeners ahead of its
  invulnerability gate.

Only the relation clause of `actor_true_enemy` is replicated this way, not its `death.killer` clause.

### Hit and death order

**Vanilla: death is a queued event.** `Hit()` applies health and calls `KillEntity`, and `Die()` runs
later ([alife-objects-ids.md](alife-objects-ids.md#ownership-and-events)). Consequences for a relayed
hit:
- The host can test lethality right after `target->Hit()` returns, with `!g_Alive()`.
- `xrr_handle_peer_npc_hit` sends the echo before `xrr_on_entity_die` sends `NPC_DIED`. So the peer's
  echo handler parks a lethal hit's health at `EPS`, because `NPC_DIED` calls `Die()` only on a mirror
  still alive. The last echo a peer gets for a stalker is its lethal hit.

## Mirror NPCs

How a mirror is created, and the engine and Lua gates that keep its world state passive, are in
[world_sync_creatures.md](../guides/world_sync_creatures.md#what-keeps-a-mirror-passive). This section
covers its AI, callbacks and presentation.

### What a mirror still runs

**xrRazom: a live mirror's AI is cut in C++, at three places.** The predicates are in
`core/xrr_engine_bridge.h`; creature-class code uses `xrr_peer_world()` or `xrr_peer_world_live(this)`,
generic code `xrr_is_npc_mirror` / `xrr_is_remote_authored`.
1. `CCustomMonster::shedule_Update` (`CustomMonster.cpp`) returns for `xrr_peer_world_live(this)` right
   after trimming the `NET` queue. `CBaseMonster::shedule_Update` calls that version first, then
   updates only the auras and physics support for a live mirror. So a monster mirror runs no vision,
   memory or brain.
2. `CAI_Stalker::shedule_Update` (`ai/stalker/ai_stalker.cpp`) skips `CCustomMonster`'s version and
   returns at `xrr_peer_world()` before its AI call. Before returning, a live stalker mirror updates
   only its inventory owner. `CAI_Stalker::UpdateCL` skips the object handler (the action planner) and
   the sight manager.
3. `CGameObject::shedule_Update` (`GameObject.cpp`) skips `CScriptBinder::shedule_Update` (the binder's
   `update`) for `xrr_is_remote_authored(this)`, and for an object whose server entity is gone. So no
   `xr_logic` scheme, evaluator or `xr_meet.process_npc_usability` ticks on a live mirror or an avatar.

What still runs:
- A stalker mirror runs `process_sound_callbacks`, `Exec_Visibility`, `process_enemies`,
  `memory().update` and the `NPCsLookAtActor` callback, because they sit before its gate in
  `CAI_Stalker::shedule_Update`. A monster mirror runs none of them.
- `CCustomMonster::UpdateCL` runs for every mirror: it interpolates the `NET` queue and places the body
  (see [refresh and interpolation](#npc-refresh-and-interpolation)).
- A corpse's binder ticks. `xrr_is_remote_authored` is false for a dead mirror, so its binder can
  install the loot callback.

**Vanilla: two stalker animation reads assume the planner runs.**
- `CObjectHandler::weapon_strapped(weapon)` (`object_handler.cpp`) calls `actualize_strap_mode`, which
  rewrites the weapon's `strapped_mode` from the planner's `eWorldPropertyStrapped` on every query, so
  a stalker whose planner never runs reads that property's default.
- `CStalkerAnimationPair::play` (`stalker_animation_pair.cpp`) carries the clip phase across a legs
  swap but forces it to 0.5 while `CStalkerAnimationManager::standing()`, so a walk → stand → walk
  through the idle clip restarts the walk cycle.

**xrRazom: on top of the C++ cut, the peer replaces vanilla AI Lua with no-ops.**
`xrRazom/gamedata/scripts/xrr_patch_client.script` makes dozens of `xr_*` / `axr_*` / `state_mgr_*`
evaluators return false, empties `state_manager:update` and `move_mgr:update`, and turns the strafe
helpers into plain moves. It sets `xr_combat_ignore.is_enemy` to a relation-only test (both alive and
`obj:relation(enemy) >= game_object.enemy`), with no `on_enemy_eval` dispatch and no overrides. That
assignment does not chain: `xrr_callbacks.script`'s `on_game_start` runs `xrr_patch_common.apply()`
first, so the avatar wrapper of `is_enemy` (`patch_combat_ignore_proxy_bypass`) is overwritten on a
peer and runs only on the host. The patch is peer-wide, because on a peer every creature is the host's.
Some of the no-ops are still reached:
- a stalker mirror runs `memory().update`, whose enemy manager asks the Lua enemy callback
  (`CEnemyManager::useful`, `enemy_manager.cpp`);
- a corpse's binder ticks.

Do not add per-evaluator Lua gates for a single symptom: if a live mirror runs local AI, fix the C++
cut.

The binder gate (3) and the `CCustomMonster` gate (1) are both live-only and move together: cutting either
on a corpse breaks peer mutant looting, because `bind_monster`'s dead branch installs the `use_object`
loot callback.

### Which predicate a site asks

**xrRazom.** The predicates themselves are defined in
[world_sync_creatures.md](../guides/world_sync_creatures.md#mirrorregistry). The rule: inside a creature
class, the peer-world flag; in generic code, the remote-authored family; liveness only where a corpse must
still run.

| Predicate | Sites |
|---|---|
| `xrr_peer_world()` (creature class, corpses included) | the `CAI_Stalker::Hit` / `CBaseMonster::Hit` relay; `CAI_Stalker::shedule_Update`; the planner skip in `OnItemTake` / `OnItemDrop` (`ai_stalker_fire.cpp`); the refused `invulnerable` setter (`CustomMonster_inline.h`); `CObjectHandler::weapon_bones` trusting the synced `strapped_mode` (`object_handler.cpp`); the poltergeist's `update_schedule`; the zombie's fake death; the psy-dog phantom's `net_Spawn` and `Hit`; `CAI_Stalker::Die` (below) |
| `xrr_peer_world_live(this)` (live only) | `CCustomMonster::shedule_Update` and its `NET` queue handling (`CCustomMonster::UpdateCL`); `CBaseMonster::shedule_Update` (auras only) and `UpdateCL`; `GetCurrentEnemy` (`base_monster_script.cpp`); the poltergeist's `m_pp_factor`; the monster sound callback (`base_monster_feel.cpp`); the stalker animation manager |
| `xrr_is_remote_authored(o)` (live mirror or avatar) | `CGameObject::shedule_Update` (binder); `CEntityAlive::shedule_Update` (condition); the five `CInventoryOwner` Lua item callbacks; `CBolt::Throw`; `CWeapon::CheckForMisfire`; `firer_is_mirror` in `WeaponRG6.cpp` and `WeaponMagazinedWGrenade.cpp` |
| `xrr_is_remote_authored_or_corpse(o)` / `_se` / `_at` | `CEntityAlive::Die` (skips the relation `KILL`); `CMissile::spawn_fake_missile` and `CMissile::Throw`; `CShootingObject::SendHitAllowed`; `CExplosive` (below); `alife_trader_abstract.cpp` keeps a `!can_save` child for `_or_corpse_se`; `xrr_script_health_write_refused` |
| `xrr_is_npc_mirror(H_Parent())` | `CWeaponSSRS::UpdateCL` skips `SyncRockets` |

`CEntityAlive::shedule_Update` skips the condition update for a live mirror, which relies on a mirror's
health never reaching zero locally: the hit echo parks at `EPS`, the bulk never streams a dead creature, and
scripted health writes are refused.

**xrRazom: a grenade remembers who threw it.** `CExplosive::SetInitiator` sets `m_xrr_remote_initiator` when
`xrr_is_remote_authored_or_corpse_at(id)` holds while the initiator still resolves; `xrr_remote_initiator()`
is the latch or a live lookup. The frag `SendHits` gate in `CExplosive::Explode` and the blast-to-actor
gate (`CExplosive::ExplodeWaveProcessObject`) read it. That gate also sends no blast to a non-actor on a
peer: a peer's own explosive has a host copy (the minted grenade, the avatar's replayed round), whose
blast is the one that counts there. The latch is needed because `CExplosive::net_Relcase` resets the
initiator to the explosive once the thrower's object is destroyed (offline or released). Callers: `Grenade.cpp`, `WeaponRG6.cpp`,
`WeaponRPG7.cpp`, `WeaponMagazinedWGrenade.cpp`, and the grenade replay drain (`mirror/xrr_mirror_spawn.cpp`);
`HelicopterWeapon.cpp` sets its own id and marks the rocket through `xrr_mark_remote_initiator` when the heli
is a mirror (`xrr_is_mirror_heli`), which the creature predicates do not cover. A thrower's own relayed throw names
the local actor and is never marked. `xrr_send_grenade_throw` (`sync/xrr_grenade_send.cpp`) runs only on the
host.

**xrRazom: a mirror's death destroys none of its ammo.** `CAI_Stalker::Die` (`ai/stalker/ai_stalker.cpp`)
returns after `SetSlotsUseful(false)` in a peer world. Its own pass would follow the mirror's active slot and
send `GE_DESTROY` straight to the local server, past every Lua release guard; the host destroys the
corpse's ammo, and peers get `ITEM_REMOVE`. Until that arrives the peer's corpse still shows the ammo.

### Callbacks past the binder gate

**xrRazom: the binder gate stops the tick, not callbacks.** A mirror's `net_Spawn` still runs
`xr_logic` setup, so `db.storage[mirror_id]` holds the section's logic. Every callback the binder
registered with `set_callback` still runs its Lua on the peer: death, hit, patrol, and sound on a
stalker mirror (the one class that still runs `process_sound_callbacks`). Examples:
- `CEntityAlive::Die` (`entity_alive.cpp`) raises `eDeath` on a mirror when the host's `NPC_DIED`
  arrives (`net/xrr_rpc_alife.cpp`). In `bind_monster.script`, the death callback issues `mob_death`,
  whose handler calls `xr_logic.try_switch_to_another_section`. On a peer that switch refuses stalkers
  and monsters, so the host's `[death]` section switch does not replay (see
  [world_sync_creatures.md](../guides/world_sync_creatures.md#what-keeps-a-mirror-passive)).
- `eHit` is raised on a mirror on purpose, by the hit echo ([Hits](#hits)).

So when a peer runs an NPC's scheme logic unexpectedly, look for a callback path first, and read the
peer's log before writing a guard. `SendScriptCallback`-based hooks are a separate path, and the
binder gate does not affect them.

**xrRazom: a task's status functor never runs on a peer, callback or not.** Its only caller is
`CGeneralTask:check_task` (`task_objects.script`). On a peer, xrRazom's wrap of `check_task`
(`xrRazom/gamedata/scripts/xrr_patch_quests.script`) clears `status_functor` for the call, and the
condlists of every task that is not peer-local, because the host decides task completion.

### Weapons and the best-item cache

**Vanilla: a stalker caches pointers to the items it evaluates.** `CAI_Stalker::m_best_item_to_kill`,
`m_best_ammo`, `m_best_found_item_to_kill` and `m_best_found_ammo` hold items. `update_best_item_info_impl`
(`ai/stalker/ai_stalker_fire.cpp`) `smart_cast`s the stale `m_best_item_to_kill` (to feed
`_g.update_best_weapon`) before recomputing it, so a freed item crashes the update, typically from
`CAI_Stalker::Hit`. Vanilla never frees an item under a live owner; NPCs drop items.

**xrRazom: `CAI_Stalker::OnItemDrop` clears those four slots when they hold the leaving item.** The
clear runs unconditionally, for real NPCs and mirrors alike. `OnItemDrop` fires on a destroy too:
1. `GE_DESTROY` of an owned item makes the server send `GE_OWNERSHIP_REJECT`.
2. The client's `CInventory::DropItem` (`just_before_destroy = true`) calls the owner's `OnItemDrop`, in
   the same processing that frees the item.

The avatar needs no such site: it is a `CActor` and has no best-item cache. Why peers never mint
NPC weapons is in [alife-objects-ids.md](alife-objects-ids.md#release-and-destroy).

### Script animations

**Vanilla: a non-empty stalker script-animation queue hides all locomotion.**
`CStalkerAnimationManager::update_impl` (`stalker_animation_manager_update.cpp`) returns right after
`play_script()` while the queue holds anything. The queue pops only when a clip ends and fires its blend
callback (`script_play_callback`, `stalker_animation_script.cpp`); a looped idle never does. So a stale
entry slides the NPC along without leg animation.

**xrRazom: `clear_script_animations()` is the one seam that broadcasts a clear.** The planner's action
`initialize` / `finalize` (`stalker_base_action.cpp`) and `attach_Holder` clear the queue in C++,
bypassing Lua's `clear_animations`. So `CStalkerAnimationManager::clear_script_animations` sends
`ALIFE_NPC_SCRIPT_ANIM`'s clear (flags 0xFF) itself when the queue was not empty, and
`add_script_animation` sends each add. On the peer, `xrr_mirror_add_script_anim`
(`mirror/xrr_mirror_apply.cpp`) clears before adding when the mirror is **dormant**, that is when
`processing_enabled()` is false and the engine runs no updates for it. A dormant mirror never pops, so
appending would build a backlog.

### Torch

**Vanilla: an NPC torch that was never enabled does not attach.** NPCs carry no default torch;
`sr_light.script` creates a `device_torch` in the NPC at night. `CAttachmentOwner::can_attach`
(`attachment_owner.cpp`) requires `item->enabled()`, so a torch spawned into an inventory and never
`enable(true)`'d does not bind to the bone: it reports lit but projects no cone.

**xrRazom: a mirror's torch attach follows the host's attach state.** `ITEM_STATE`'s `INV_F_ATTACHED`
is applied by `xrr_apply_mirror_item_attached` (`sync/xrr_item_snapshot.cpp`) through `enable()`.
`MirrorRegistry::apply_npc_torch` (`mirror/xrr_mirror_torch.cpp`) only switches the light. An avatar's
torch follows its torch slot instead (`reconcile_worn_gear`).

### Sounds

**Vanilla: a sound's owner object is AI-hearing attribution.** `CActor::feel_sound_new`
(`Actor_Feel.cpp`) raises `m_snd_noise`, the HUD noise meter, for sounds the actor owns. So replaying a
remote NPC's sound anchored to `db.actor` spikes the local noise meter.

**xrRazom: a replayed NPC sound is never anchored to the local actor.** `xrr_world_play_sound_at`
(`xrRazom/net/xrr_rpc_world.cpp`), the `SOUND` path for a sound no mirror can play (no mirror, or `play_replicated` refused it) and the
`PEER_ANIM` sound, anchors it to the object, or to nil (an anonymous world sound). It plays through
`CScriptSound::PlayNoFeedback`, so the `COnBeforePlayScriptSound` hook still sees it.

### Anomaly gates for AI stalkers

**Vanilla: two engine flags keep AI stalkers out of anomalies.** With `g_ai_die_in_anomaly` 0:
1. `CAI_Stalker::feel_touch_contact` drops a zone contact unless `m_enable_anomalies_pathfinding` is
   set, so the zone never calls `feel_touch_on_contact`.
2. `CAI_Stalker::feel_touch_on_contact` refuses a zone unless `m_enable_anomalies_damage` is set, so the
   stalker never enters the zone's `m_ObjectInfoMap`.

Both flags have script setters (`script_game_object3.cpp`), and xrRazom sets neither: a mirror keeps
vanilla's behaviour, and on a peer the host owns zone state anyway
([alife-objects-ids.md](alife-objects-ids.md#ownership-and-events)). The script-side gate that matters
for the avatar is in [Anomalies](#anomalies) above.

### Facing

Where a creature's live heading is stored, and how a spawn seeds it, is in
[alife-objects-ids.md](alife-objects-ids.md#create-spawn-register).

**xrRazom: a mirror's heading must be right at spawn.** `spawn_item` zeroes the angle, so the mirror
spawn writes the host's yaw into the CSE, negated (`mirror/xrr_mirror_spawn.cpp`). After that, a wire
yaw reaches the body in one of two ways:
- `CCustomMonster::UpdateCL` rotates it from `NET_Last`;
- for a dormant mirror, or one whose `UpdateCL` has stalled, the bulk apply
  (`mirror/xrr_mirror_apply.cpp`) rotates the `XFORM` directly.

Neither runs while `animation_movement_controlled()`, that is while a script clip with
`use_movement_controller` plays. Such a mirror (a sitting or guarding NPC) keeps its spawn heading.

**Vanilla: `CCustomMonster::UpdateCL` applies `NET_Last` only partly.** The yaw and torso-pitch rotation
needs `m_update_rotation_on_frame`, and both it and `translate_over(NET_Last.p_pos)` are skipped while
`animation_movement_controlled()`, which a stalker's walk or run cycle also turns on. So a stalker mirror
sets the flag before `inherited::UpdateCL` and moves its `XFORM` itself afterwards
(`xrr_mirror_stalker_update_cl`, `mirror/xrr_mirror_stalker.cpp`).

**Known defect: a monster's streamed heading comes from its `XFORM`.** The host's bulk encoder takes a
monster's yaw from `XFORM().getHPB` (`ai/xrr_ai_broadcast.cpp`), not from `m_body.current.yaw`. So a
host monster that is online but has not yet run `UpdateCL` after a save load streams a stale heading.

### Wounded NPCs and dialogs

**Vanilla: wounded dialogs need a live wounded-scheme instance.** `dialog_manager` gates them on
`xr_wounded.is_wounded(npc)`, which reads `db.storage[id].wounded`. A mirror never builds that scheme
instance.

**xrRazom: on a peer, wounded state comes from the host's pstor.** Before a peer talks to or trades
with an NPC, it claims the NPC exclusively with `NPC_LOCK`. The host's grant carries the NPC's pstor
(`write_npc_pstor_blob`, `net/xrr_rpc_npc_trade.cpp`), so dialog preconditions read host state. `xrr_patch_client.script` replaces `xr_wounded.is_wounded` and `is_heavy_wounded_by_id` on the
peer to read `pstor.wounded_state`. On a peer, dialogs and UI are the only consumers of an NPC's pstor.
The grant also carries the NPC's start dialog, the first entry `CAI_PhraseDialogManager::UpdateAvailableDialogs`
offers ahead of `hello_dialog`; vanilla sets it only from `xr_meet`'s update, which a mirror never runs.
Lua cannot read it: `CScriptGameObject::GetStartDialog` (`script_game_object2.cpp`) returns `void`, so
`npc:get_start_dialog()` is always nil.
Known gaps:
- the trade button may stay enabled on a wounded mirror;
- `is_psy_wounded_by_id` is not patched;
- surrendering to a peer in combat is untested.

## Monster abilities on mirrors

A **control com** is one of a monster's control components (`CControlJump`, `CControlRotationJump`,
`CControlThreaten`, the controller's psy hit, …, under `ai/monsters/`). The control manager lets one
com at a time capture a control such as `eControlAnimation`, and that com drives the monster until it
ends.

**xrRazom: a mutant mirror replays a move by running the vanilla control com, fed edges only.** The host
sends each control-state edge as one `MONSTER_CONTROL_EDGE` with a `MonsterControlEdge` sub-action
(`net/xrr_net_rpc.h`):
- jump begin, ground and end;
- rotation jump begin and end;
- psy hit begin and end;
- threaten begin and end;
- zombie fake death begin and end.

On the peer, `xrr_handle_monster_control_edge` (`mirror/xrr_mirror_apply.cpp`) starts the com through
`CControlManagerCustom::mirror_jump`, `mirror_rotation_jump` or `mirror_threaten`
(`ai/monsters/control_manager_custom.cpp`). These bypass the com's start conditions. Each falling edge
first checks that its com still owns `eControlAnimation`, so a late or duplicate edge cannot end a com
that a newer begin edge started.

**Vanilla: a com that no longer captures a control reads null data.** `CControl_Manager::data(who, type)`
(`control_manager.cpp`) returns null unless `who` is that control's current capturer, and the
`VERIFY(ctrl_data)` after it in `CControlJump::select_next_anim_state`, `CControllerPsyHit::play_anim`
and `CControlRotationJump::on_release` is debug-only. A queued `eventAnimationEnd` that reaches a com
after its capture was released writes through null in a shipping build.

**Vanilla: a psy-dog phantom ignores hits until its parent id is set.**
`CPsyDogPhantom::is_wait_to_destroy_object()` (`psy_dog.h`) is `m_parent_id == 0xffff`, and `Think` and
`Hit` return at once while it holds. `m_parent_id` comes from the server entity's `m_spec_object_id`,
which only `CPsyDog::spawn_phantom` (`psy_dog.cpp`) writes.

**Vanilla: a jump can end without grounding.** `CControlJump` can terminate by a velocity bounce or at
the path's end without ever calling `grounding()`. A mirror fed only the ground edge would park in the
glide loop, so the host sends both `MCE_JUMP_GROUND` and `MCE_JUMP_END`.

**xrRazom: a jump's entry state is sampled before `select_next_anim_state`.** `CControlJump::start_jump`
(`ai/monsters/control_jump.cpp`) caches `m_xrr_entry_cur` / `m_xrr_entry_prev` before that call,
because the call advances the state past the first phase. Sampled after it, a snork's wind-up would be
skipped on the mirror.

**xrRazom: never `PlayCycle` an ability on a mirror while a control com holds `eControlAnimation`.** The
next frame's `SelectAnimation` overwrites the clip. Replay the com instead, as above.

**xrRazom: a sticky ability byte and one-shot effects ride separately.**
- `MonsterAbility` (`core/xrr_engine_bridge.h`) is a per-mutant byte carried in the `AI_FLAGS` `slot`
  field, which monsters do not otherwise use. It holds one ability at a time (burer shield and
  telekinesis, poltergeist flame, attack on the run, …).
- One-shot effects on the peer's actor ride `MONSTER_ABILITY_EFFECT` with an `effect_type` sub-action
  (`MonsterEffectType`, `core/xrr_engine_bridge.h`): gravi prepare start and end, hit, and wave (`ME_GRAVI_WAVE` goes to every peer); psy start and
  end; vampire start and end; stomp FX (`ME_STOMP_FX`, to every peer) and hit; poltergeist flame, death and detect; the controller's psy
  shock replayed on the victim peer (`ME_CONTROL_HIT`, from `CController::control_hit`, with
  `xrr_control_hit_effector` / `xrr_control_hit_sound`); its power hit (`ME_CONTROL_POWER_HIT`,
  param1 = the stamina hit); and the anti-aim hit (`ME_ANTI_AIM_HIT`, the mirror's effector and
  callback, so the burer's weapon pull).

**xrRazom: some monster branches also treat an avatar as a player target.** Beside the identity
re-gates (`== Actor()` for the local effect, `xrr_is_player_dummy(id)` for the forward), the burer's
shield tests `xrr_dummy_is_reloading_weapon` (`burer.cpp`, used in `burer_state_attack_shield_inline.h`),
`anti_aim_ability::target` (burer, psy dog) aims with an avatar's eye camera, the dog's `can_use_agressive_jump` (`dog.cpp`) and the poltergeist's `Hit` and telekinesis trace
(`poltergeist.cpp`, `CPolterTele::trace_object`) accept an avatar.

**Where an ability chooses or weighs a player itself.** Most abilities act on `EnemyMan.get_enemy()` and
treat an avatar like the host. Vanilla wrote seven sites against `Actor()` alone (audited `Actor()` /
`g_actor` / `CurrentEntity()` across `ai/monsters/`). xrRazom makes each ask about every player through
two bridge helpers in `mirror/xrr_mirror_registry.cpp`:
- `xrr_any_player_sees(obj)`: the local actor or, on the host, any avatar sees `obj`;
- `xrr_pick_player_target(current_enemy, from, qualifies, ctx)`: the current enemy if it is a standing
  player that passes the site's own vanilla test, else the nearest standing player that passes, else a
  downed one.

Both return the vanilla answer in solo, where the candidate list is the actor alone. On a peer the list
is the local actor only, so a mirror never picks the host's avatar.

| Site | Now |
|---|---|
| `CControllerPsyHit::check_start_conditions` (`controller/controller_psy_hit.cpp`) | the tube targets `xrr_pick_player_target` over vanilla's test (seen now, ≥ 3.5 m, no psy-hit effector already on the local actor); it used to take the host first |
| `CPolterFlame::update_schedule` (`poltergeist/poltergeist_flame_thrower.cpp`) | one flame block with `xrr_pick_player_target` over vanilla's test (inside `flame_aura_radius`, accessible); the old avatar block shared the delay the host's flame had just reset |
| `CPolterTele::update_schedule` (`poltergeist/poltergeist_telekinesis.cpp`) | one target from `xrr_pick_player_target` over vanilla's test (within `Tele_Distance`), passed to the find, raise and fire steps. Before, it threw at `EnemyMan.get_enemy()`: at an NPC it fought, and not at all with no enemy, in solo too |
| `CMonsterEnemyMemory::update` (`monster_enemy_memory.cpp`) | an avatar joins memory under the actor's rule, when *it* sees the monster within `feel_enemy_max_distance` (50 m, `defines.ltx`); dangerous sounds count while `xrr_any_player_sees` the monster. Before, an avatar joined only when the monster saw it, and sounds only while the host did |
| `CStateBloodsuckerVampireExecute::check_start_conditions` (`bloodsucker/bloodsucker_vampire_execute_inline.h`) | with a player as the current enemy, the grab takes `xrr_pick_player_target` over vanilla's per-target tests, and forces `EnemyMan` only once all have passed (`xrr_vampire_forced`, unforced in `cleanup`). Before, it forced a closer avatar ahead of the tests, so a failed test left the bloodsucker locked on that peer |
| `CStateMonsterAttack::check_run_away_state` (`states/monster_state_attack_inline.h`) | a despondent monster flees from no player; vanilla's `!= Actor()` exempted the host only |
| `CStateBloodsuckerPredator::check_start_conditions` (`bloodsucker/bloodsucker_predator_inline.h`) | predator stalking starts only while `xrr_any_player_sees` nothing; before, only the host's sight counted |

All seven are †. Not targeting: `CControlPathBuilder::can_use_distributed_computations` reads only the
host's sight, for path-search scheduling. Per-machine effects, symmetric by construction:
`monster_aura`, `CPsyDogAura`, the poltergeist's detection (host plus the nearest peer). Not audited: the
bloodsucker's script-driven alien control, which installs `CControlledActor` on `Actor()` only.

**xrRazom: confirm a control com fires on the host before porting it to a mirror.** For example, in
vanilla
`CControlRunAttack` almost never starts; the attack animations players see come from the state
machine's `set_override_animation` (not re-verified).

**Known gap: a peer that joins during a zombie's fake death sees it standing.** The fake death replays
only from its `MCE_FAKE_DEATH_BEGIN` / `END` edges, and the down window lasts about 5 s.

## NPC refresh and interpolation

**Vanilla: three mechanisms set how often an NPC advances on its own machine.** They measure from the
camera, and none has a field-of-view, zoom or scope term. Which thread runs each part is in
[threads-timing.md](threads-timing.md#threads-and-what-runs-where).
1. **The crow flag → per-frame `UpdateCL`.** A crow is an object `CObjectList::Update` updates this
   frame. An object becomes one in any of these places:
   - in `CObject::UpdateCL` (`xr_object.cpp`): within `CROW_RADIUS` (30 m) of the camera in any
     direction; between 30 m and `CROW_RADIUS2` (60 m) only if it was rendered last frame
     (`hom_frame + 2 > dwFrame`); always when `AlwaysTheCrow()` is true or its parent is the view
     entity;
   - in `CObject::renderable_Render`, whenever a render pass submits it, at any distance;
   - in `CObject::shedule_Update`, on every schedule tick, which makes the schedule rate the floor.

   "Rendered" means submitted to the renderer (sector, HOM and frustum tests), not visible on screen,
   so the tests over-include objects behind walls that are not occluders. An NPC that is off-screen and
   beyond 30 m updates at schedule rate. On the host, crowing costs far less than NPC think does.
2. **`shedule_Scale` → the AI-think and locomotion interval**, the floor for `UpdateCL` when not crowed.
   The base is `distance / 200` (`xr_object.h`). The scheduler (`xrSheduler.cpp`) turns it into an
   interval between `max(30, t_min)` and `(1000 + t_max) / 2`. For a `CCustomMonster` (`t_min` 100,
   `t_max` 250) that is 100–625 ms: about 10 Hz at 0 m, 2.8 Hz at 100 m and 1.6 Hz from 200 m on.
3. **The `NET` interpolation buffer, `NET_Latency` = 50 ms** (`xrServer.h`).
   `CCustomMonster::UpdateCL` renders at `timeServer() - NET_Latency`, between the two samples that
   bracket that time. `shedule_Update` trims the queue against the same 50 ms. A mirror's stamps carry
   xrRazom's allowance on top (below). When the render time outruns the newest sample, vanilla
   extrapolates. It has no velocity guess, so extrapolating means
   freezing at the last sample.

**Vanilla: a non-crowed NPC far from the camera crawls rather than walks slowly.**
`CCustomMonster::UpdateCL` clamps the time since its last update to 100 ms, and path movement advances
by that clamped delta. A `CCustomMonster` schedule interval is never below 100 ms, so an NPC updated
only at schedule rate loses the rest of each interval from its movement: about 44 % of real time at
30 m, 84 % from 200 m. Aim runs on every `UpdateCL`, but it follows the memorised enemy position, which
`Exec_Visibility` and `memory().update` refresh only in `shedule_Update`, at think rate. A stalker's
think interval is the same 100–625 ms; under `sniper_update_rate`, `CAI_Stalker::shedule_Scale` returns 0.
`CAI_Stalker::shedule_Update` calls `inherited::inherited::shedule_Update`, so it skips
`CCustomMonster::shedule_Update`: a probe placed there never sees stalkers.

**xrRazom: a mirror is smooth only if samples arrive faster than the buffer.** Vanilla looks smooth at
distance despite sparse simulation, because `UpdateCL` interpolates every frame between samples. On a
peer, the samples are the host's sends, so the send interval must stay under the 50 ms window (about
20 Hz). At a slower rate the buffer underruns, and the mirror glides, freezes, then jumps.
Magnification makes sub-degree steps glaring. That is why the host's extra rate is scope-aware rather
than blanket (see [networking.md](networking.md#the-hosts-npc-stream-rates)).

**xrRazom: a brief underrun holds the mirror's pose; a stalled stream snaps.** In
`CCustomMonster::UpdateCL`, a live mirror keeps its last interpolated pose while the render time is
less than 150 ms past the newest sample, then snaps to that sample. A render time behind the whole
queue starts from the oldest sample, so a fresh mirror is never pinned to the origin.

**xrRazom: the host simulates finely near every player, not only near its camera.** Host-side
overrides extend vanilla's bubbles to the peers:
- `CCustomMonster::shedule_Scale` (`CustomMonster.cpp`) uses the nearest of {host camera, every peer
  avatar}. It is omnidirectional. `CWeapon::shedule_Scale` (`Weapon.cpp`, measured from the owner),
  `CScriptZone::shedule_Scale` (`script_zone.cpp`) and `CCustomZone::shedule_Scale` (`CustomZone.cpp`)
  do the same. `CStepManager` (`step_manager.cpp`)
  plays step sounds, which AI hears, near a peer as it does near the camera.
- `CCustomMonster::AlwaysTheCrow` and `CAI_Stalker::AlwaysTheCrow` (a stalker has its own override)
  force-crow an NPC that `xrr_peer_wants_crow_id` names. The set is built by `crow_classify`
  (`mirror/xrr_mirror_registry.cpp`) from three regions: a 25 m sphere around each peer, a wedge of
  about 140° out to 200 m in front of its body (the send cone's reach, `XRR_TX_RADIUS_SQ`), and the
  scope wedge (see [networking.md](networking.md#the-hosts-npc-stream-rates)). With the facing unknown
  it falls back to a 100 m sphere (`XRR_PEER_CROW_SPHERE_RADIUS_SQ`). Player avatars are always in the
  set.
- `CWeapon::AlwaysTheCrow` (`Weapon.cpp`) crows an NPC's held weapon while its owner is in such a
  bubble, because a weapon fires at most one shot per `UpdateCL`.
- `CalculateBonesThread` adds a bones bubble around each peer (see
  [Bones on the host](#bones-on-the-host)).

The set and the peer views it is built from are refreshed on the main thread and read by workers (see
[threads-timing.md](threads-timing.md#xrrazom-code-on-worker-threads)). `[xrr-stats]` prints the crow
counters (`crow_forced`, `crow_core`, `crow_wedge`, `crow_scope`, `crow_dummy`) and `sched_bubble_hits`.

A faster send rate is useless past these bubbles: an NPC the host integrates at schedule rate carries
nothing new. Crow extension applies only to objects whose peer-visible behaviour depends on the host
object's update rate. A target-streamed object, such as the helicopter (pose streamed by `HELI_STATE`),
does not need it.

**xrRazom: do not change `NET_Latency` or the engine's interpolation; deepen the mirror buffer on the
bulk timeline instead.** `NET_Latency` and `CCustomMonster::UpdateCL`'s interpolation are global: they
serve the host's export and every avatar as well as mirrors. A mirror's depth is set where its samples
are stamped. `xrr_apply_npc_state_bulk` (`mirror/xrr_mirror_apply.cpp`) stamps each at
`host_ms + offset + J`, so a mirror renders `NET_Latency + J` behind the host:
- `J` is the arrival lateness seen lately plus a margin of one host frame, 16 ms. The lateness term
  is a maximum of how much later than the fastest arrival a packet came, decaying 10 ms per 100 ms so
  one spike does not hold `J` at its cap;
- it is clamped to 16–60 ms: `apply_net_update`'s rebase puts the queue's base at stamp − 110 ms, and
  that must stay behind the render time;
- it moves at most 1 ms per 100 ms, because each step changes the dt between stamps that the stalker's
  speed estimate and the ODE velocity read.

What `+J` does to each consumer of a mirror's `NET` queue †:
- the `shedule_Update` trim and the 150 ms hold in `CCustomMonster::UpdateCL`, and the stalker's 350 ms
  stale test, all act `J` later; the queue holds `J` ms more of samples, within `NET_DEQUE_MAX`;
- the gap and rebase tests in `apply_net_update` compare stamp with stamp and are unchanged;
- a non-stalker past its live window pushes `timeServer()` itself, which can land behind the last bulk
  stamp, so that push is held one millisecond past the newest (`xrr_net_push_stamp`, `CustomMonster.cpp`);
- everything applied on arrival rather than through the queue (flags, weapon state, health,
  `NPC_EDGE_BATCH`, `NPC_SHOTS`) now leads the drawn pose by `NET_Latency + J` instead of `NET_Latency`.

The peer's `[xrr-stats]` prints `mir_j=` and `underrun=`: samples that arrived after the render time
had passed the mirror's newest one although their spacing fitted the buffer (`NET_Latency + J`), so
the slow tiers, whose spacing is wider by design, do not count.

### Bones on the host

**Vanilla: NPC bones are computed by one worker pass around the camera.** `CalculateBonesThread`
(`EngineThreading.cpp`) runs once per frame, alongside the render. It queries the spatial database
around the saved camera position, out to the weather's `fog_distance`. It keeps objects in the frustum
and off-screen objects within 250 m, then calls `CalculateBones(TRUE)` on every kinematics visual it
kept, nearest first, with no budget. An object outside that set gets no bone update from this pass.
How the pass shares bones with other threads is in
[threads-timing.md](threads-timing.md#threads-and-what-runs-where).

**Vanilla: AI vision depends on that pass.** `CCustomMonster::eye_pp_s0` (`CustomMonster.cpp`) builds
the eye matrix from the eye bone at the end of `UpdateCL` and no longer computes bones itself. So an
NPC the pass skips sees, aims and plays IK root motion on stale bones. The camera LOD inside
`CKinematics::CalculateBones` is compiled out (`OPTIMIZE_CALCULATE_BONES` is commented out in
`device.h`).

**xrRazom: on the host, the pass also runs around every peer.** `CalculateBonesThread` asks
`xrr_peer_anchors` for up to 8 peers. For each peer it:
- admits every renderable kinematics visual within `XRR_PEER_BONES_RADIUS` (100 m), in any
  direction, with no frustum or distance cull;
- while its facing is known, also admits objects in the crow wedge's shape, ~140° out to
  `XRR_PEER_BONES_WEDGE_RADIUS` (200 m), with no fog cap;
- while that peer is scoped and its facing is known, also admits objects in a ~30° wedge out to
  `min(XRR_PEER_SCOPE_BONES_RADIUS, fog_distance)` (600 m).

An object is admitted once, by the host camera or by the first peer that admits it, and sorts by its
distance to that viewer. The sphere and the wedge cover the crow bubble, so every NPC forced to
per-frame `UpdateCL` for a peer also gets per-frame bones. Past 100 m the bubble is a wedge because a
200 m sphere would be four times the 100 m sphere's area, in every direction. Two seams †:
- the bones test uses the visual's bounding-sphere centre and crow uses `Position()`, so an NPC exactly
  on the wedge's edge can be crowed for a few frames without bones;
- the wedge admits every kinematics visual, corpses and skeletal props included, not only crowed NPCs,
  so the bones cost grows faster than `crowpk=` shows.

In fog shorter than 600 m, the scope wedge falls short of the crow scope tier. The radii are constants,
not the `ik_calc_dist` console variable. With no peers
the block does nothing. A peer needs none of this: it computes its mirrors' bones in its own pass.

### NPC perception

**Vanilla: vision alternates a frustum query and a ray trace, and the trace is asynchronous.**
`CCustomMonster::Exec_Visibility` (`CustomMonster.cpp`) runs `eye_pp_s1` on one think tick (the view
range and `feel_vision_query`) and `eye_pp_s2` on the next, which forks `feel_vision_update` into
`Device.secondary_tasks`. `memory().update` runs right after it without waiting, so it usually reads
the previous trace, or whatever the running trace has written so far. `Feel::Vision`
(`Feel_Vision.cpp`) guards its lists with SRW locks and holds `ISpatialShared` references. Nothing waits
for an in-flight trace before a destroy, which is safe only because objects are freed after the frame's
join. `vision_client` (`vision_client.cpp`, actor and car memory) works the same way.

**Vanilla: NPC view range is capped by the a-life online distance.** `CCustomMonster::update_range_fov`
uses `ai().alife().online_distance()` (`switch_distance * (1 - switch_factor)`) as the far plane when
a-life exists, instead of the weather's `far_plane`; fog density still shortens it. The value is global,
so an NPC near a far peer sees as far as one next to the host. Changing the switch distance (from Lua,
`alife():set_switch_distance`) changes how far every NPC sees. `ai_vision_speed_boost` multiplies how
fast visibility accrues. With `ai_enhanced_vision` (default 0), `Feel::Vision::feel_vision_get_vispoint`
(`Feel_Vision.h`) also returns a target whose visibility has not yet risen above zero.

**Vanilla: the Lua enemy check is cached per target.** `CEnemyManager::useful` (`enemy_manager.cpp`)
keeps the result of the Lua `useful` callback for `g_enemy_manager_useful_cache_time` ms (200, jittered
by target id; -1 disables). A change in what the callback returns reaches the NPC up to that late.

## NPCs against players

How a host NPC picks, sees, aims at and shoots a player, and where the host's actor and a peer's
avatar are treated differently. Everything here runs on the host; a mirror never targets anyone
([What a mirror still runs](#what-a-mirror-still-runs)). NPCs shoot the host's copy of the avatar,
which trails the peer by the stream delay, so a peer can be hit just behind cover; closing that needs
lag compensation.

### Choosing an enemy

**Vanilla: the lowest `CEnemyManager::evaluate` score wins** (`enemy_manager.cpp`). A non-wounded target
scores `10000 + d²/100`, minus:
- 1000 when this NPC sees the target (`memory().visual().visible_now`);
- for a `CActor` target, 900 when the target sees this NPC (`actor->memory().visual().visible_now`,
  `m_visible_enemy_bias_actor`); for a creature target, 300 (`m_visible_enemy_bias_npc`);
- for the last hitter, 5 under 30 m and 100 beyond, or the `set_hit_redirect` bonus when one is set.

`d²/100` is 9 at 30 m and 100 at 100 m, so the two visibility terms decide the pick and distance only
breaks ties. A wounded stalker target scores `d²` alone. Lua can change the biases
(`set_visible_enemy_bias`, `set_hit_redirect`); in GAMMA only Xlib's `xcombat.script` wraps them, and
nothing calls the wrappers.

**Vanilla: switching to a player is immediate, away from one takes 6 s.** `enemy_inertia` uses
`ai_enemy_inertia_time_to_actor` (0 ms) when the selected enemy is a `CActor`,
`ai_enemy_inertia_time_from_actor` (6000 ms) when the previous one was, and 3000 ms otherwise.

**xrRazom: the avatar scores as an actor.** `CXrrPeerAvatar` is a `CActor`, so every `smart_cast<CActor*>`
in `evaluate` and `enemy_inertia` matches it (the extra `xrr_is_player_dummy` test in `enemy_inertia`
is redundant). The 900 term therefore reads the avatar's own vision, built on the host
([below](#what-the-avatar-sees)). `useful` refuses an avatar to a monster during the Bar arena walk-in
(`xrr_arena_walkin_active`).

### Holding and switching targets

**Vanilla: a stalker re-picks on a fresh hit, but the hit barely counts.** `CEnemyManager::need_update`
re-runs the pick when a hit from a hostile entity is newer than the last target change. In
`evaluate` that hitter gains only 5 (under 30 m) or 100 points against the 1000 + 900 of mutual sight,
and `on_enemy_change` reverts any switch away from a player within `ai_enemy_inertia_time_from_actor`
(6 s) of the last change. `process_wounded` drops wounded *stalkers* from the pick while any other
enemy remains; a downed player is a `CActor`, so it stays a full target.

**Vanilla: a stalker forgets an unseen player after 90 s in GAMMA** (Useful Idiots'
`mod_xr_combat_ignore_z_idiots.ltx`: `memory_time = 90000`, `memory_distance = 160`; base Anomaly 120 s
in `is_enemy`). The rule tests the player literally; `xrr_useful_idiots.ltx` makes it reach a peer.

**Vanilla: a monster attacks the nearest enemy it remembers, and a hit changes nothing.**
`CMonsterEnemyMemory::find_best_enemy` takes the highest `danger = (1 + rel³) / (1 + distance to the
last known position)`, preferring enemies inside its home. `rel` comes from the `species` table
(`[monster_relations]`); `[xrr_avatar]` inherits `species = actor`, so host and peer rate the same and
the pick is pure distance. A hit only records the hitter (`HitSignal` → `HitMemory`, kept 50 s) and,
within 1 s and `feel_enemy_who_just_hit_max_distance` (350 m for most species), adds it to enemy
memory, where it competes on distance like any other. Enemy memory forgets after 20 s unseen
(`EnemyMemory.init_external(this, 20000)`).

**Vanilla: the "nearest" is to a remembered position, and home comes first.** `danger` measures to the
enemy's last known position, which only moves while the monster sees, hears or feels it, and
`find_best_enemy` only considers enemies outside the monster's home (40 m around its home point or
patrol path by default) when none is inside it.

**Vanilla: a controller's psy tube picks its own target.** `CControllerPsyHit::check_start_conditions`
(`controller_psy_hit.cpp`) takes the player whenever they are alive, visible to it and at least
`tube_condition_min_distance` (3.5 m) away, at most every `tube_condition_min_delay` (2 s, the same in
GAMMA). In co-op it asks about every player, the controller's own enemy first
([monster abilities](#monster-abilities-on-mirrors)). Its melee and `control_hit` use the current enemy.

**xrRazom: both picks skip a downed player while any other enemy is known.** `xrr_is_player_downed`
(`sync/xrr_wounded.cpp`) reads `m_xrr_wounded` for `g_actor` and `XRR_MSTATE_WOUNDED` in an avatar's
`xrr_wire_mstate()`. `CEnemyManager` applies it wherever it tests a wounded stalker: `process_wounded`,
`remove_wounded`, `need_update`, and `change_from_wounded`, so leaving a downed player skips the 6 s hold.
`CMonsterEnemyMemory::find_best_enemy` skips downed players in both passes when any other enemy is
remembered. A lone downed player is still attacked, and `evaluate`'s wounded branch (the stalkers'
kill-wounded action) is not used for players. Without this, a monster standing over a downed player kept
it as the nearest enemy while others shot it. †

### What the avatar sees

**Vanilla: an actor's vision comes from its active camera.** `CActorMemory::camera` (`actor_memory.cpp`)
reads `cam_Active()`: position, direction, `f_fov` and `f_aspect` (1.0 for every camera,
`CCameraBase`). `vision_client` (`vision_client.cpp`) runs every 100 ms, alternating the frustum query
and the asynchronous ray trace ([NPC perception](#npc-perception)). `CActor::cam_Update` gives the
active camera `currentFOV()`: `g_fov`, or the zoomed FOV while the actor aims in first person.

**xrRazom: the avatar sees from its first-person camera, not its active one.**
`CXrrPeerAvatar::cam_Set` pins `cam_active = eacLookAt` so the body renders. `CCameraLook2::Update`
(`CameraLook.cpp`) places that camera at the eye point plus `[actor_look_cam_psp] offset = 0.5,0.2,-1.1`
(0.5 m right, 0.2 m up, 1.1 m back, in the yaw frame; GAMMA keeps the value) and never clips it against
walls (`UpdateDistance` is not called). Seen from there, a peer with its back to a wall would see nothing
and lose the 900 term. So `CActorMemory::camera` reads `cam_FirstEye()` for `xrr_is_remote_actor`. †
Still different from the host:
- The FOV is always the host's `g_fov`: `currentFOV` zooms only when `cam_active == eacFirstEye`.
  The host's own view narrows while aiming; the peer's never does.
- `CCameraLook2::Update` polls the host's `kCAM_AUTOAIM` key and reads the host `Actor()`'s memory;
  it only moves the third-person camera.

**xrRazom: the avatar's first-person camera is kept current.** `apply_player_state` writes the
synced torso yaw and pitch into `cam_FirstEye()`, and `CActor::cam_Update` (`ActorCameras.cpp`, from
`UpdateCL`) updates `cameras[eacFirstEye]` whenever it is not the active camera. Its point is
`XFORM().c + (0, CameraHeight(), 0)` in the torso-yaw frame. `CameraHeight` follows the movement box, and
the remote branch of `CActor::shedule_Update` sets the box from `NET_Last.mstate` (`set_state_box`),
so a crouching peer's eye drops. `cam_Lookout` (the lean offset) runs only for
`Level().CurrentControlEntity()`, so the avatar's eye does not lean; roll still tilts it through
`r_torso.roll`. Vision, NPC aim and the knife ray in `CXrrPeerAvatar::g_fireParams` read this camera.

### The Lua enemy filter

**Vanilla: `xr_combat_ignore.is_enemy` has player-only rules.** Keyed on `ene_id == AC_ID`, the actor:
- is forgotten after 120 s out of memory (others after 60 s), for a stalker;
- is ignored by a bribed community (`xr_bribe.at_peace`);
- is ignored beyond 100 m at night (before 4:00, after 19:00) or in rain ≥ 0.4;
- is ignored beyond 100 m from a surge job's position during a surge;
- passes through `ignore_enemy_by_overrides`: the NPC's logic `combat_ignore_cond` and job overrides
  (GAMMA's Stealth Overhaul copy adds the enemy's own `enemy_ignore_cond`).

**Vanilla (GAMMA): the live `is_enemy` is Useful Idiots'.** Its `illish/patches/xr_combat_ignore.lua`
overwrites `xr_combat_ignore.is_enemy` when `z_idiots_patches` requires it, on top of Stealth Overhaul's
file copy; `patch_combat_ignore_proxy_bypass` wraps the result. Its rules are configured in
`ai_tweaks\xr_combat_ignore.ltx` (memory time and distance, ranges scaled by night, rain and surge), and
it names the player with literal `enemy:id() == 0`. Notably, a player this NPC has never perceived counts
as stale and is not an enemy. `xrr_useful_idiots.ltx` rewrites the four player tests to `XrrIsPlayerId`
(bribe, stale timeout, keep_when_attacked, the NPC-only safe-zone branch). Without that, a peer was an
enemy to NPCs that had never seen it while the host was not
([gamma/mods/useful_idiots.md](../gamma/mods/useful_idiots.md)).

**Vanilla: logic condlists name the player "actor".** The commonest `combat_ignore_cond` in the base
configs is `{=check_enemy_name(actor)} false, true` (~580 sections): ignore every enemy whose object
name does not contain `actor`. `check_enemy_name` reads `enemy:name()`; others in use read the passed
enemy (`dist_to_actor_ge`, `fighting_dist_ge`), `AC_ID` (`is_enemy_actor`), `db.actor`
(`actor_in_zone`) or `alife():actor().id` (`check_enemy_smart`).

**xrRazom: an avatar gets the player rules under its own identity.** `patch_combat_ignore_proxy_bypass`
(`xrr_patch_common.script`), for an avatar enemy:
1. dispatches `on_enemy_eval` under the `IsStalker` class swap only, and returns an override. The
   class-only dispatch is deliberate: the GAMMA hooks that test `enemy:id() == AC_ID` gate the local
   player's own state (PBA's invisibility and medallion, Psy rework's death scene), so under the
   peer's identity the host's perk would hide or expose the peer;
2. otherwise runs the vanilla body through `XrrPlayerIdentityCall`, with `_G.SendScriptCallback`
   swapped for a preallocated function that drops `on_enemy_eval` (already dispatched), nesting by
   depth. On an error it logs and falls back to `relation >= 2`.

The pieces that make the identity answer correctly:
- `ignore_enemy_by_overrides` runs vanilla only under that avatar's identity (`enemy:id() == AC_ID`).
  For its other callers (`heli_combat`, `ph_minigun`), whose condlists would read the host's state, the
  avatar stays unignored.
- `xr_conditions.check_enemy_name` matches an avatar under its identity against the real actor's name
  (`level.object_by_id(0):name()`, `actor`; the actor CSE's `name()` is empty), since an avatar is named
  `xrr_avatar<id>`. This name rule, not `actor_enemy`, is why the old bypass existed.
- `xrr_patch_bribe.script` makes `xr_bribe.at_peace` return false while `AC_ID ~= 0`: under the
  identity it would read the host's ceasefires and break them when the peer came close. The peer's own
  ceasefire is applied through `on_enemy_eval`
  ([player_sync.md](../guides/player_sync.md#ceasefire-bribe)).

Not reached: the companion stealth branch reads `fighting_with_actor_npcs`, the host's set; the memory
rule's negative branch tests the literal `ene_id == 0`; `check_enemy_smart` compares with
`alife():actor().id`.

Checked by `tools/xrr_test/tests/is_enemy_peer_identity.lua` (vanilla save `29`, Bar, host + peer). With
all 28 online stalkers forced hostile to both players for one sweep (11 with a `combat_ignore_cond`),
21 counted the host as an enemy and 17 the peer. The 4 that differ stood 98–100 m from the host and
100–102 m from the peer: the 100 m night/rain cap, now applied to both. Not yet seen in live combat. †

Cost, `tools/xrr_test/tests/is_enemy_cost.lua` (same save, both clients on one machine at ~33 fps):
- per call over 28 hostile stalkers: host as enemy 11.3 µs and 1150 B of garbage, avatar 10.4 µs and
  1224 B, the old relation-only avatar path 2.2 µs and 344 B;
- 25 s of live fighting with 4 hostile stalkers: 13.6 calls/s for the host (29.8 µs each, 0.41 ms/s)
  and 12.9 for the avatar (56.5 µs each, 0.73 ms/s), i.e. ~0.02 ms per frame per peer.
- GAMMA (`-Gamma -Save test_place`, 5 online stalkers): host 201 µs and 18.6 KB per call, avatar
  154 µs and 19.7 KB, old path 63 µs and 11.1 KB. GAMMA's own `on_enemy_eval` hooks and Stealth
  Overhaul's body cost this for every player; the avatar now pays what the host always did. No live
  numbers: the fixture's stalkers were too far to engage. †

### Where an NPC aims

**Vanilla: a first-person player is aimed at its eye camera, anyone else at the head bone.**
`CSightManager::aim_target` (`sight_manager_target.cpp`), after the NPC's own `aim_bone_id` (unset in
GAMMA):
- a live `CActor` with `HUDview()` (focused, first-person camera): `cam_Active()->vPosition`;
- any other live actor or stalker: the world position of `bip01_head`.

The "20cm shift" comment further down shifts the shooting NPC's own `Center()`, on the branch for other
targets; it is not about the player model.

**xrRazom: the avatar is aimed at its first-person camera.** `HUDview()` needs `IsFocused()`, which an
avatar never is, so `aim_target` takes `cam_FirstEye()->vPosition` for `xrr_is_remote_actor` before the
head-bone branch. † A host in third person still gets the head bone.

**Measured: the head bone was up to ~20 cm off the eye camera once a weapon is out.** The numbers
below are why the avatar no longer takes the head-bone branch. `aim_point_offset.lua`
(`tools/xrr_test/tests/`, vanilla save `29`, host + one peer). It averages 20 frames per pose of the eye
camera (`device().cam_pos`), `bip01_head` and `eye_right`, relative to the body origin in the body frame
(fwd, right, up, in metres). Peer rows: the peer's own eye camera against its avatar's head bone on the
host.

| Pose | Eye camera | Avatar `bip01_head` | Avatar `eye_right` | Eye − head, 3D |
|---|---|---|---|---|
| stand, no weapon | 0, 0, 1.656 | −0.005, −0.002, 1.649 | 0.067, 0.038, 1.730 | 0.009 |
| stand, weapon drawn | 0, 0, 1.656 | 0.112, 0.058, 1.574 | 0.202, 0.109, 1.624 | 0.150 |
| aiming | 0, 0, 1.656 | 0.162, 0.067, 1.550 | 0.248, 0.136, 1.584 | 0.205 |

- The eye camera stays on the body's vertical axis; holding a weapon pushes the model's head 11–16 cm
  forward, 6–7 cm right and 8–11 cm down. The real eyes (`eye_right`) are another 9 cm forward.
- Seen by a shooter in front, the part of the offset across the line of fire is 10–13 cm (right and up);
  from the side, 14–19 cm (forward and up). The host's aim point is 8–11 cm above and 11–16 cm behind
  its `bip01_head` origin and ~20–30 cm behind `eye_right`; whether it lies inside the head's hit shape
  was not measured.
- Against NPC spread ([below](#npc-weapon-spread)), σ ≈ 0.5–1° is 9–17 cm at 10 m and 26–52 cm at
  30 m: the offset is about one σ at close range and small past 30 m.
- The host's own head bone matched the same poses within 2 cm, and the avatar's head bone matched
  the peer's own within 0.7 cm, so standing poses replicate exactly.
- Crouch rows are left out: the test's synthetic crouch (`level.hold_action`) lowered the camera to
  1.44 m while `actor_moving_state()` read 0, and the local bodies' heads stayed at 1.50–1.52 m against the
  avatar's 1.31–1.35 m. Re-measure with a real key press. †
- `device().cam_pos` includes camera effectors; standing still they were below 1 mm (eye fwd and right
  read 0.000).

### NPC weapon spread

**Vanilla: spread is the weapon's plus the shooter's, and nothing depends on the target.**
`CWeapon::GetFireDispersion` (`WeaponDispersion.cpp`) adds:
- the weapon's: `fire_dispersion_base` × silencer factor × the cartridge's `k_disp` × the condition factor;
- the owner's `GetWeaponAccuracy`. For a stalker (`CAI_Stalker::GetWeaponAccuracy`,
  `ai/stalker/ai_stalker_fire.cpp`): `1° × m_fRankDisperison × (disp_<move>_<body> × g_dispersion_factor +
  g_dispersion_base)`. The rank factor runs from `dispersion_novice_k` (1.0) to
  `dispersion_experienced_k` (0.8, `[ranks_properties]`); GAMMA's stalker sections (`m_stalker.ltx`, Dux's
  `spawn_sections_general.ltx`) set `disp_stand_stand` 0.75–2, `disp_walk_stand` 2.5–5.1 and
  `disp_run_stand` 3.1–6.3. The Lua hook
  `CAI_Stalker__GetWeaponAccuracy` is not defined in GAMMA.

`random_dir` (`WeaponFire.cpp`) draws the deflection from a normal distribution with σ = spread/3,
clamped to the full spread. A standing GAMMA stalker's own term is 1.4–3°.

### The actor-only hit roll

**Vanilla: a bullet entering an actor's bounding sphere may be turned into a miss.**
`CBulletManager::test_callback` (`Level_bullet_manager_firetrace.cpp`) rolls
`Random > ahp × hpf` for any `CActor`, host and avatar alike; a stalker target gets the geometry test only.
`hpf` is the shooting stalker's `hit_probability_factor` (1.0 unless a profile sets it). `ahp` blends 1.0
into the weapon's `hit_probability()` over `hit_probability_max_dist` (3 m). `CWeapon::hit_probability`
always returns the novice value, `hit_probability_gd_novice`, which is 1.0 in all but two of vanilla's
weapon configs (0.80 and 0.55); GAMMA's weapon packs were not tallied. In practice the roll almost never
misses, and it treats both players the same.

### Hits on the avatar

**xrRazom: a head hit on the avatar is a head hit on the peer.** `CXrrPeerAvatar::Hit` relays the `SHit`
(`xrr_relay_npc_hit_to_peer`) with the raw `boneID` (`XrrHitWire::from`). The avatar wears the visual the
peer's actor reports (`cNameVisual()` in `xrr_player_sync.cpp`, applied in `apply_equipped`), so the bone
indices are the same model's. During one round trip after an outfit change the avatar still has the old
model; a hit then carries its indices, which matters only for a model with a different bone order.

### GAMMA stealth visibility

**Vanilla (GAMMA): the winning `visual_memory_manager.get_visible_value` reads the host's state for
every target.** The live copy is Hippobot's "Atmospherics Shaders Weathers and Reshade Latest" (above
both Stealth mods in `modlist.txt`). The engine calls it for every NPC-target pair, NPC against NPC
included.

| Input | Source | For an avatar target |
|---|---|---|
| brightness, speed | `who:get_luminocity()`, the engine's `velocity` | the avatar's own (`CActor::net_Spawn` forces `TRACE_ALL` for every actor) |
| flashlight | `db.actor` slots 9–10, only when `who:id() == db.actor:id()` | the peer's, under the identity |
| carried weight | `db.actor:get_total_weight()` | the peer's real inventory, under the identity |
| crouch | `IsMoveState` → `level.actor_moving_state()` (`g_actor->mstate_real`) | the peer's, under the identity |
| outfit, camo | file locals `jacketmult`, `get_camo_k`, set from the host's `actor_item_to_slot` | swapped to the peer's |
| recent shot | file local `pewpewmult`, set by `actor_on_weapon_fired` | swapped to the peer's |
| NPC already shot at (+50000) | file local `marked`, set by `npc_on_before_hit` when `draftsman == db.actor` | keyed by NPC and shooter (`xrr_gamma_ai.ltx`) |

The right column is with `xrr_patch_stealth.script`, on the host. For an avatar `who` it runs the
function under `XrrPlayerIdentityCall`, and swaps the three file locals to that peer's around the call
(`debug.setupvalue`, slots found by name at install). The outfit values come from the mod's own
`slot_in_out`, run under the avatar's identity and cached per outfit id. The shot value copies the mod's
rule (7 for 0.16 s after an unsilenced shot) from `avatar_on_weapon_fired`. On a peer it keeps the
class-only call.

Checked by `tools/xrr_test/tests/gamma_stealth_per_player.lua` (GAMMA, host + peer, one NPC at 320 m,
fixed engine inputs): the host's crouch moved its own value 0.458 → 0.184 and left the peer's at 0.458;
the peer's crouch moved the peer's to 0.185; a silenced burst (4 shot events) left it unchanged; the
outfit locals held the host's values afterwards. Not exercised: an unsilenced shot (the fixture peer
carries only silenced guns) and the outfit term (at 320 m the mod's distance factor floors it to 1). †

`marked` and `vision_memory` were keyed by the observing NPC alone. `xrr_gamma_ai.ltx` rewrites them to
key by NPC and player while peers are present, so an NPC one player shot lights up only that player.
A peer's hit sets its own mark because the before-hit dispatch runs under the peer's identity
([the identity swap](#the-identity-swap)).

