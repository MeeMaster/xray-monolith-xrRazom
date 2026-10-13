# Vehicle sync — investigation + design

Status: **rev 4 (2026-10-12)** — Phase 0 and Phase 1 implemented on
`feat/vehicle-sync` and run on a GAMMA host + 1 peer: G0 destruction (peer and host
kills, one wreck, no duplicate) and G1–G3 seating (both directions visible and
exclusive, clean exits, peer disconnect while seated frees the car) pass. Not yet run:
multiple peers, the entry race, death while seated, late join while seated or
mid-explosion, the join-time car pose, level change while seated. Phase 2 steps 2a–2d
(driving) run on the same pair: driving mirrors both ways; the follow-ups — wheels
turning on copies, wheels held on their axles, breaking parts (§6 Q3) — fixed and
passed. 2e (car gun) implemented, protocol 124, not yet run. Phase 3 (damage levels,
`VEHICLE_DAMAGE`, §3.5) implemented, not yet run. Level change while seated (§3.6)
implemented, not yet run. Rev 2 re-checked every claim against
the upstream car rework (GhenTuong series, `docs/mt/upstream/02_2026.7.13.md`) and the
xrRazom car code since (mounted-gun sync, world-object car removal, peer hull removal);
rev 3 folds in what the Phase 0 implementation and the Phase 1 code review found.
Scope rule (user): **single driver only** — no passenger seats; other players are
refused entry while a car is occupied.

---

## 1. Where we are today

### 1.1 Engine: cars are fully functional, single-machine

The whole `CCar` feature set is compiled and active in every client build
(`ENABLE_CAR`, `CAR_NEW`, `HOLDERCUSTOM_NEW` — `src/build_config_defines.h:21,46-47`).
`CCar` (`src/xrGame/Car.h:45`) is a `CEntity` + `CHolderCustom` + `CPHSkeleton` +
`CPHDestroyable` + `CExplosive` with per-wheel/per-door damageable sub-objects,
engine/fuel/lights/transmission state, and its own camera set. Factory entry:
`ADD(CCar, CSE_ALifeCar, CLSID_CAR, "car")`
(`src/xrServerEntities/object_factory_register.cpp:283`).

The **per-tick net replication for cars is dormant**: `CCar::net_Export/net_Import`
are empty shells (`Car.cpp:631-645`) and the `CSE_ALifeCar` `UPDATE_Write/Read`
chain is pass-through stubs (`xrServer_Objects_ALife.cpp:1900-1910`). The only state
that moves is the save/offline round-trip (`SaveNetState`/`data_save`: position,
angles, door states, wheel healths, health — `Car.cpp:399-424`,
`xrServer_Objects_ALife.cpp:1928-1981`). Those structs (`SDoorState`,
`SWheelState`) are the natural shape for our wire payloads.

**Fuel is not persisted by the engine**: every spawn resets `m_fuel = m_fuel_tank`
(`Car.cpp:993-994`). Only a mod/script layer can keep fuel across saves.

Under `CAR_NEW`, `CCar::AlwaysTheCrow` returns TRUE for every car
(`Car.cpp:548-554`) — every car updates every frame on every machine, regardless of
distance.

#### The upstream car rework

The GhenTuong series left the holder model intact: enter/exit flow, `bForce`,
`Owner()`/`Engaged()`, the single seat, the empty `net_Export`, the `data_save`
fields and "NPCs never sit in cars" all hold. What it added:

- **`CarDrone`** (`CarDrone.h/.cpp`) — the old in-`CCar` fly mode pulled into a
  helper. Enabled by `[drone_definition]` in the model userdata (`Car.cpp:298-302`);
  ODE forces + rotor joint motors while `b_engine_on`, replacing `PhTune`/
  `PhDataUpdate`/gravity (`Car.cpp:1576-1600,1978-1982`). Control state lives only on
  the driver's machine. Its keys branch off before the car map (`CarInput.cpp:173-177`,
  `CarDrone.cpp:428-499`).
- **`car_definition remote_control`** — "use without seating": `Use()` skips the door
  logic (`Car.cpp:1699-1702`); no seat glue, no steering anims, no exit reposition;
  the owner stays visible. `DestroyCharacter` still runs on attach.
- **Driver-local visuals**: `SVisualCamera` turret bones driven by the driver's mouse
  (`CarNew.cpp:111-234`, `[visual_camera_definition]`), scope index/zoom
  (`CarNew.cpp:23-59`), `viewport_near`.
- **Lua API** (`CarScript.cpp:80-96`): scope/zoom/viewport/drone/visual-camera
  accessors; the old `type = fly`, `on_key_board` and `GetControl*` API is gone (no
  GAMMA mod uses it per the upstream notes).
- `CHolderCustom` gained `cast_car()` / `cast_game_object()` /
  `cast_weapon_stat_mgun()` (`holder_custom.h:40-42`).

No vanilla or GAMMA config in this repo uses `drone_definition`, `remote_control` or
`visual_camera_definition`.

### 1.2 xrRazom: what already touches cars

- **Mounted-gun sync** (`sync/xrr_mounted_gun_sync.*`, `MOUNTED_GUN_STATE`,
  `docs/designs/features/xrr_mounted_gun_sync.md`) replays the host's *unmanned*
  `CCarWeapon` on peers at 10 Hz (fire flag + heading/pitch). Hooks: `Car.cpp:241-244`
  (spawn), `Car.cpp:344` (destroy), `CCar::xrr_weapon_state` (`CarInput.cpp:374-380`).
  The bridge predicate `xrr_local_actor_mans(CHolderCustom*)`
  (`xrr_engine_bridge.h:354`) gates `CCarWeapon::OnShot`'s hit send
  (`CarWeapon.cpp:242-244`) — the only holder-aware xrRazom code. It seats nothing.
- **Car removal rides the world-object channel.** `xrr_is_world_object_se`
  (`sync/xrr_world_objects.cpp:38-47`) accepts `CSE_ALifeCar`, so a host
  `GE_DESTROY` (`xrServer_process_event_destroy.cpp:119`) sends `WORLD_OBJECT_REMOVE`,
  and a host offline switch sends the same (`xrr_world_objects.cpp:268-283`). Seed
  fixtures ignore that message (`:160-161`) and are removed by `STATIC_RELEASED` from
  the alife release instead (`xrr_alife_send.cpp:678-684`).
- **Peer debris + hull.** `CPHDestroyable::Destroy` skips the debris spawn on a peer
  (`PHDestroyable.cpp:155-160`) and, when the object has debris visuals, hides the
  hull and drops its collision with `PhysicallyRemoveSelf()` (`:161-162`). Vanilla
  cars define `[destroyed]` debris.
- `is_physics_prop()` still **excludes** anything that casts to `CEntity`
  (`sync/xrr_physics_sync.cpp:97`) — a car never enters the prop stream.
- How a car reaches a joining peer depends on where it came from:
  - **all.spawn cars** are never sent — the peer builds its own from its all.spawn.
    When the host's copy comes online, `WORLD_OBJECT_SPAWN` links to the peer's
    existing copy (`try_link_existing_world_object`) and drops the pose. A host-moved
    all.spawn car therefore joins at its all.spawn/save pose.
  - **runtime-created saveable cars** (`alife():create`, e.g. GAMMA's Vehicles in
    Darkscape via `grok_vehicles_spawner`, muted on the peer by
    `xrr_patch_peer_world_init.script:19`) ride `JOIN_WORLD_SEED` as byte-accurate
    `Spawn_Write`/`UPDATE_Write` clones (`xrr_is_static_world_seed_se` requires
    `m_tSpawnID == -1`, `xrr_world_seed.cpp:37-49`).
  - `WORLD_OBJECT_SPAWN` itself is a `spawn_item` from section, visual and live pose,
    sent when the host's copy comes online; it has no join walk.
  - Wreck debris is excluded from the seed (`xrr_is_break_spawn_debris`) and the
    world-object channel has no join walk, so **a joiner never receives host-spawned
    debris** — a gap older than cars.
- `PEER_PUSH` is ignored while the local actor is in a vehicle
  (`net/xrr_rpc_player_sync.cpp:888`).
- Before Phase 0, **not** replicated: the car's explosion, its health (`CCar::Hit`
  ungated — each machine damaged its own copy), occupancy, motion,
  engine/lights/doors. `EXPLOSIVE_EXPLODE` fires from `CExplosive::OnEvent` but was
  filtered to `CExplosiveItem` (`ExplosiveItem.cpp:130-133`).
- `docs/gamma/SUPPORT_STATUS.md:109,122` record vehicles as outside the sync domains.

### 1.3 The observed symptoms, explained

| Symptom | Mechanism |
| --- | --- |
| Quest-prop cars appear correctly | Seed/world-object clone of the SE; a non-enterable prop needs nothing further. |
| Player enters, others see them floating above the car | Enter is a purely local edge (`GEG_PLAYER_ATTACH_HOLDER` → `use_Holder`, `Actor_Events.cpp:317-330`). Observers never learn of it; the avatar keeps riding `PLAYER_STATE` position (the seat position the driver's machine reports) with a standing animation. |
| Driving not replicated | No live transform channel exists for cars (§1.1, §1.2). |
| Destroyed car "lingers" | Removal code exists (§1.2) but the peer saw no explosion — only the car vanishing and the host-minted wreck appearing — and could kill its own copy independently through the ungated `CCar::Hit`. Phase 0 (§3.5). |

---

## 2. Vanilla mechanics the design rides

Enter: F-use → `GEG_PLAYER_ATTACH_HOLDER` (`ActorInput.cpp:617-623`) → `use_Holder`
→ `use_HolderEx` → `attach_Vehicle` (`Actor.cpp:1499-1572`) → `CCar::attach_Actor`
(`Car.cpp:794-822`). A **second entry path** skips the GEG event: Lua
`attach_vehicle(veh, bForce)` → `use_HolderEx` (`script_game_object3.cpp:1771-1793`).
Key facts:

- **Occupancy is `CHolderCustom::m_owner`.** `CCar::attach_Actor` refuses when
  `Owner()` is set or the car is destroyed (`Car.cpp:797`); the event handler
  additionally checks `Engaged()` (`Actor_Events.cpp:328`). The single-driver rule is
  *already vanilla behaviour* — we only have to make occupancy visible on every
  machine.
- **The seated body is vanilla-complete — with three catches.** Entry destroys the
  actor's character physics (`Actor.cpp:1521`); every frame `CCar::VisualUpdate` glues
  the actor's `XFORM` to the `driver_place` seat bone (`Car.cpp:595-599`), while the
  actor's skeleton plays `<type>_steering_idle_*` (`Actor.cpp:1542-1553`) and
  `steer_Vehicle(±1)` swaps steer-left/right cycles (`ActorAnimation.cpp:321-337`).
  Cars without `driver_place` hide the actor (`Car.cpp:806-807`). The catches:
  - **The seated actor is hidden.** `attach_Actor` → `OnCameraChange(ectFirst)` →
    `Owner()->setVisible(FALSE)` (`Car.cpp:813`, `CarCameras.cpp:93-103`). Nothing
    re-shows it: `CActor::shedule_Update` returns early while `m_holder` is set
    (`Actor.cpp:1827-1831`), and `net_Import_Base_proceed` runs only at spawn.
    `renderable_ShadowGenerate` returns FALSE while holding (`Actor.cpp:2385-2386`).
    Switching the car's camera away from first-person re-shows the owner
    (`CarCameras.cpp:108-110`), but `OnCameraChange` is private (`Car.h:582`).
  - **The glue needs an enabled shell** (`if (m_pPhysicsShell->isEnabled())`,
    `Car.cpp:597`), and `attach_Actor` itself enables the shell, activates processing
    and releases the handbrake (`Car.cpp:814-819`).
  - **`remote_control` cars** skip the glue, the steering anims and the exit
    reposition (`Car.cpp:595`, `Actor.cpp:1542`, `Actor.cpp:1602-1607`).
- **`bForce` skips door validation.** `attach_Vehicle(object, bForce)` bypasses
  `CCar::Use` and `EnterLocked` when forced (`Actor.cpp:1511,1515`); `attach_Actor`'s
  `Owner()`/destroyed refusal still applies. Observer machines can seat a remote
  avatar without door-state agreement.
- **Exit and teardown.** `detach_Vehicle` returns silently, leaving the actor seated,
  if `ActivateBoxDynamic(0)` fails (`Actor.cpp:1586-1590`). A car destroyed under its
  owner looks force-detached in `CCar::net_Destroy` (`Car.cpp:346-350`), but a queued
  destroy runs every object's `net_Relcase(car)` first
  (`xr_object_list.cpp:ProcessDestroyQueueImpl`), and `CActor::net_Relcase` does a raw
  `detach_Actor()` without `CreateCharacter` (`Actor_Network.cpp:805-809`) — so the
  owner is left with a destroyed character and no detach edge. In a session,
  `net_Relcase` runs the full `use_HolderEx(nullptr, true)` first. The reverse is
  unguarded: `CActor::net_Destroy` nulls
  `m_holder` without detaching (`Actor_Network.cpp:771-772`) and `CCar::net_Relcase`
  never clears `m_owner`, so a seated actor destroyed first leaves the car with a
  dangling `Owner()` (written by `VisualUpdate`, used by `net_Destroy`/`CarExplode`).
- **Unoccupied cars hold on the handbrake** (set at load, re-applied on detach,
  `Car.cpp:1167,781`); `attach_Actor` releases it (`:818`).
- **Input is a pass-through.** While `m_holder` is set the actor forwards input to the
  holder (`ActorInput.cpp:87-92`); `CCar` maps WASD / `kJUMP` brake / `kACCEL`-
  `kCROUCH` gears / `kDETECTOR` engine toggle / `kTORCH` headlights / `kCAM_1-3` /
  `kWPN_FUNC`+`kWPN_FIRE` weapon / `kWPN_ZOOM` zoom (`CarInput.cpp:154-300`). All of
  this runs only on the driver's machine.
- **Destruction**: `Die` (`Car.cpp:2331-2335`) → `CarExplode` (`Car.cpp:2048-2070`):
  gun off, lights off, `CExplosive::GenExplodeEvent`, force-eject the driver,
  `CPHDestroyable::Destroy` (debris host-only, peer hull removal — §1.2), then a
  delayed `DestroyObject` of the original once `CanRemoveObject` (exploded + sound
  finished, `Car.cpp:2314-2317`; `PHDestroyable.cpp:215-217`).
- **Persistence**: the actor saves `m_holderID` and reattaches on load
  (`Actor_Network.cpp:579-581,689-692`) — a host who saved in a car loads seated.
- **Vanilla MP's own shape** is broadcast-then-apply with `Engaged()` as the only
  arbiter: `GEG_PLAYER_ATTACH_HOLDER` is broadcast (`xrServer_process_event.cpp:52-56`)
  and every client runs `if (!holder->Engaged()) use_Holder(holder)`. We cannot ride
  that event itself — it is not on our transport, and on a remote actor it runs `Use`
  with the observer's camera, failing the door check.

On our side: `CXrrPeerAvatar` **is a real `CActor`** (`CActorMP`-derived), its camera
is pinned to `eacLookAt` (`xrr_peer_avatar.cpp:58-66`) and it has the
full-body-motion override seam (`xrr_full_body_motion`, `:894-900`). Seating it is the
same `use_HolderEx` call vanilla makes for the local player — no bespoke pose code.
`CCar::UpdateEx` touches the device camera only under `IsMyCamera()` (`Car.cpp:535`),
so an avatar owner is camera-safe. This is the align-with-vanilla core of the design;
the catches above are the integration cost.

---

## 3. Design

### 3.1 Authority model: the driver's machine simulates the car

- **Occupied car** → simulated by the occupant's machine (vanilla local ODE +
  vanilla input = vanilla driving feel). The driver streams the car's object
  transform; the host plays it back and relays it to the other peers. A host driver
  is the degenerate case (host streams to all).
- **Unoccupied car** → host-authoritative, and *silent* on the wire while parked. If
  the host's copy moves (explosion shove, physics settle, a driver just left), the
  host streams until it settles again, with the prop path's activity rules.
- **Who replays.** On a peer every car is a replay copy except the one its local
  actor drives; on the host only a car a remote player's avatar holds is. Peers never
  simulate car physics except the car they drive, so the Phase 1 slope roll is gone.
- **How a copy replays.** The engine's own scripted freeze — `Fix()` on every active
  element (mass 1e8, gravity off) plus the no-static-collision bit, exactly
  `cphysics_shell_scripted::freeze` — then each frame a whole-shell
  `SetGlTransformDynamic` to the sampled pose, every other frozen part put back at the
  pose relative to the chassis that the freeze recorded (a fixed body outweighs every
  joint row, so its joint would never pull a drifted part back), the ring's segment speed
  written onto the frozen bodies (clamped), and `InterpolateGlobalTransform` into
  `XFORM`. Wheels keep their own rotation: the replay turns their pose — the front wheels
  toward the stop vanilla's steer motor would reach for the streamed steer bits, then
  every wheel rolls by that speed about its axle. Steer comes before roll because a
  single integrated steer+roll rate tilts the axle off the steer axis, and nothing
  straightens it again. A frozen copy blocks joint breaking: with the pinned mass
  its joint feedback would shed parts the driver's car keeps. Bodies stay enabled, so the seat glue
  keeps running; contacts cannot push the car; the local actor still collides with
  it. A parked copy with nobody in it stops re-applying so its shell can sleep.
  Closed doors have no body and are skipped. The sampling is the prop ring
  (`xrr_kin_push`/`xrr_kin_sample`, extracted from `xrr_physics_sync.cpp`) on the
  shared host clock. Rejected: the prop path's `set_State(enabled=false)` (deactivates
  the shell, so the glue stops) and `CPHShell::SetTransform` (collapses every element
  onto one matrix).
- **Hand-over.** A peer leaving a car sends its final pose reliably before the
  vacancy, then freezes its copy; the host releases its frozen copy at the newest
  pose with the last segment speed and streams the settle. Whoever takes a car over
  inherits a running engine without a stall or a starter crank.
- A replay copy takes no contact damage (`xrr_is_peer_kinematic_prop` now also covers
  cars); a peer-driven car's own crash hits are forwarded to the host as the driver's.

Why driver-authority and not host-simulation-with-input-forwarding: steering a
vehicle through a ≥100 ms round trip is unplayable, and the peer's own avatar is
already peer-simulation-authoritative — a driven car is an extension of the
driver's body. This is also vanilla MP's shape (client simulates own actor,
server distributes).

**The car's gun follows the car (step 2e).** The machine whose local actor mans the
car is the gun's authority; on the host that also covers an unmanned (scripted) gun.
The driver's machine sends its `MOUNTED_GUN_STATE` record to the host at 10 Hz; the
host applies it only if the sender's avatar holds that car and relays it raw to the
others, and its own stream skips cars it has no authority over. `CCarWeapon::OnShot`
deals damage only on the authority (`xrr_car_gun_authority`), so a replayed gun's
bullets are visual and damage lands once, through the driver's normal peer-hit path.
In a session `OnShot`'s shooter is `CCar::Initiator()`, the seated actor or avatar,
which closes the mounted-gun doc's friendly-fire item (§7 there). When a peer driver
leaves, the host switches its replayed copy off, so it never streams the driver's last
word as its own. Protocol 124: the message's shape is unchanged, but a mixed build
would deal the damage twice.

### 3.2 Occupancy: optimistic attach, host echo

Vanilla MP's shape (§2): the local attach happens at once, untouched, and the host
echoes it. There is no request round trip and no separate registry — on the host,
each actor's `Holder()` is the truth. Players are named by `u64 netid`, as in every
player message.

1. Hooks at the end of the successful `attach_Vehicle` / `detach_Vehicle`
   (`HOLDERCUSTOM_NEW` branch of `Actor.cpp`), filtered to `cast_car()` so mounted
   guns are untouched. They cover F-use, Lua `attach_vehicle`/detach, death, eject on
   explode and `CCar::net_Destroy` alike.
2. A peer's local attach/detach sends `VEHICLE_SEAT(car, my_netid | 0)` to the host.
   Any attach/detach on the host — its own actor or an avatar it seated — broadcasts
   `VEHICLE_SEAT(car, netid | 0)`.
3. Host on a claim: car held by someone else → unicast `(car, holder)` back (the
   deny); otherwise seat the claimer's avatar with `use_HolderEx(car, true)`, whose
   hook broadcasts the edge.
4. Peer on an edge naming another player: if the local actor sits in that car, it
   ejects itself (the race loser); then that player's avatar is marked to sit there.
   A vacancy never ejects the local actor, so a stale teardown vacancy is harmless.
5. Each machine keeps `wanted[netid] = car` for remote players and reconciles every
   live frame: seat with `use_HolderEx(car, true)` + `setVisible(TRUE)` once avatar
   and car exist, unseat when the want clears. This absorbs the avatar spawning after
   the edge (join, `ALIFE_ONLINE_BULK` is asynchronous) and `detach_Vehicle`'s silent
   failure (retried next frame).

Once `Owner()` is set, the **vanilla `Engaged()` guard refuses a second entry on every
machine** — the user's single-driver rule with no new gating code. A host that loads
seated needs nothing: join replay reads `Actor()->Holder()`.

NPC/mirror interaction: nothing seats NPCs — stalker `attach_Holder` accepts only
`CWeaponStatMgun` (`ai_stalker.cpp:1911-1938`), which Lua `attach_vehicle` on a
stalker also reaches — so mirrors need no changes.

### 3.3 Remote driver visuals

Seating the avatar via `use_HolderEx` buys the seat-bone glue and the steering-idle
animation (§2). The deltas:

- **Re-show the avatar.** After the forced attach, observers call
  `avatar->setVisible(TRUE)` — what `OnCameraChange(ectChase)` does, without the
  private call. `CActorMP::process_packet` re-asserts it on every packet while alive.
  The seated avatar casts no shadow (`renderable_ShadowGenerate`), same as the local
  driver.
- **Suppress the avatar's position feed while seated, on both ends.** The destroyed
  character is null-safe (`CPHSimpleCharacter` bails on `!b_exist`), so the risk is a
  position fight, not a crash. Receiver, skipped while `Holder()`:
  - `UpdateCL`'s `make_Interpolation` and physics-body re-anchor
    (`xrr_peer_avatar.cpp:244-254`) — they run after `CActor::UpdateCL` →
    `m_holder->UpdateEx` glued the avatar to the seat and would snap it back to
    where it entered, every frame;
  - `apply_player_state`'s whole position block (`:184-237`);
  - `PH_B_CrPr` (override), so a correction armed by a `PLAYER_PHYS` packet in the
    seating frame does not step the destroyed character.

  Sender: strip `PLAYER_PHYS` while in a holder, and skip push detection — the seated
  driver's `mstate_real` freezes at its pre-entry value and could read as moving.
  `AI_POS` stays: the seat position is truthful.
- **Teardown.** The avatar overrides `net_Destroy` to detach its holder first (closing
  the dangling-`Owner()` path, §2), and its `Die` ejects first, as `CActor::Die` does —
  `CXrrPeerAvatar::Die` bypasses it.
- **Steering pose**: `VEHICLE_STATE` carries the steer state; observers call
  `steer_Vehicle(±1/0)` on the seated avatar so the steer-left/right clips
  match the driver.
- **`remote_control` cars**: the avatar stays where it stood (no glue), so its feed
  stays suppressed (character destroyed) but its last position stands.
- Driver's own machine: fully vanilla, including first-person car camera.
- **Script hooks**: an avatar's seat edges raise `avatar_on_attach_vehicle(avatar, car,
  seat)` / `avatar_on_detach_vehicle(avatar, car, seat)` on every machine — the
  `actor_on_*_vehicle` counterparts, which fire for the local actor only (a joiner's
  reconcile seating counts as an attach). `xrr_patch_oleh_misc_sounds` plays that mod's
  door clips on them, 3D at the avatar.

### 3.4 Live state

One channel, **`VEHICLE_STATE`** (authority → host → relay): car id, the sender's
clock stamp (the host maps a driver's stamps onto its own clock per car and patches
the relayed copy in place), a flags byte, f32 position, a q16 quaternion, the rpm as
a u8 share of `m_max_rpm` and the gear u8 — 29 B.
Flags: engine on, headlights, steer left/right, settled (a keep-alive or final pose,
never an interval sample), edge. ~30 Hz while moving or while the gear or rpm (by 6/255)
changes, a settled keep-alive every 500 ms while occupied and still, silent when parked.
An engine or lights change goes out reliably as an edge, so the separate
`VEHICLE_EVENT` of rev 3 is cut. Observers drive `SCarSound` directly from the engine
flag (`b_engine_on` stays off on a copy, so fuel, stalls and drone forces stay inert),
switch headlights, and call `steer_Vehicle` on the seated avatar on a steer change.
No velocities on the wire: playback derives speed from the ring, as props do. A drone
rides the same stream as a pose only.

Engine pitch: `SCarSound::UpdateDrive` reads `m_current_rpm`, so a copy writes the
streamed rpm into it every frame, and `CCar::PhDataUpdate` skips `UpdatePower` and the
stall check while `xrr_vehicle_is_kinematic` — the frozen wheels would floor the rpm
at `m_min_rpm` and auto-shift the gearbox down. A changed gear plays
`TransmissionSwitch` (not `Transmission`, which flares the rpm); the first state a copy
hears (join snapshot, new driver) clicks nothing. On a release the car takes the
stream's gear silently and, when its engine runs on, the stream's rpm.

Doors are not replicated: the forced attach bypasses `Use`, and they are cosmetic.
Exhaust particles do not follow on copies.

Out of scope: `SVisualCamera` turret bones, scope/zoom and `viewport_near` — all
driver-local view state (§1.1). Fuel: the engine does not save it (§1.1), so a peer
driver's burn has nothing to write back to; a mod that persists fuel is triaged
under §6 Q5.

### 3.5 Damage & destruction: host-authoritative health

- Health lives on the host. A hit landing on a **peer's** copy of a car is not
  applied locally; the gate sits at the top of `CCar::Hit` (`Car.cpp:662`) — before
  `WheelHit`/`DoorHit` (`:673-674`) and the `ChangeCondition` → `KillEntity` path
  (`:716-717`) — and forwards through **`PEER_DESTROYABLE_HIT`** unchanged: its
  handler is type-agnostic `CGameObject::Hit` (`xrr_destroyable_sync.cpp:117-148`).
  Host applies it through the vanilla `CCar::Hit` chain.
  On a peer this also drops the hit impulse, the before-hit callbacks and the car's
  own collision-damage strikes; the host computes its own.
- **Damage levels reach peers as `VEHICLE_DAMAGE`** (Phase 3). Vanilla damage is
  `CDamagableItem` levels from health thresholds: the car has three (≤2/3 small smoke,
  ≤1/3 big smoke + the explosion fuse, 0 no fuel), each wheel two (softer suspension,
  then a tilted axle, each with particles), each door one (it breaks open). `HitEffect`
  applies only levels newly reached and nothing ever un-applies one. The host's
  `CCar`/`SWheel`/`SDoor::ApplyDamage` each mark the car (`xrr_vehicle_on_car_damage`,
  host-only, never creates an entry); the vehicle tick sends one message per marked car
  with the car's health and every wheel's and door's (`m_wheels_map`/`m_doors` order,
  as `SaveNetState`). A car coming online on the host is marked too — its own
  `RestoreEffect` runs before the sync knows it, and a peer may hold a less damaged
  copy. Peers set the healths and run `HitEffect` on each; never `RestoreEffect`,
  which replays every level's particles. A zero health is skipped: death is
  `EXPLOSIVE_EXPLODE`'s, and zero would run scripts' destroyed-car paths
  (`ph_car.script`). A part count that differs from the host's applies the car's
  health only, logged once. A message for a car not spawned yet waits in its pending
  entry, as an edge `VEHICLE_STATE` does. The edge reaches the driver of a peer-driven
  car too: its copy smokes, and wheel damage changes how it handles.
- **The fuse is host-only.** Level 2 arms `CDelayedActionFuse`, which drains health to
  0 and kills the car through `GE_DIE` — on a peer a real `CarExplode` on its own
  timer, outside the replay flag. `CCar::ApplyDamage` arms it only outside a peer
  session (`!xrr_is_peer_session()`), which also covers a peer spawning a damaged
  seeded car. Not `xrr_is_host()`: that is false in single-player once the manager
  exists. The host's drain needs no message — the drop between levels changes nothing
  visible, and the death edge follows. A peer that plays on solo after the session
  holds level-2 copies with no fuse until the next hit arms it (`CCar::Hit`).
- A broken door on a frozen copy is a free body on its hinge, as on the host: it had no
  body at freeze, so `hold_parts` leaves it alone.
- Not covered: repair. A script raising health on the host fires no `ApplyDamage`;
  the next level edge carries the new value, but no copy un-applies a level (neither
  does vanilla). Explosive barrels show no pre-blast burn on peers — a separate gap of
  the explosive domain.
- Death: host runs `CarExplode()`, whose `GenExplodeEvent` reaches
  `xrr_on_explosive_exploded`, now accepting `CCar` beside `CExplosiveItem`. The peer
  replays it inside the existing peer-explosion flag: `CarExplode()` (gun and lights
  off, driver eject, `CPHDestroyable::Destroy` → debris skip + hull removal), then
  the synchronous force-explode. The order matters: `CarExplode`'s own explode event
  is only queued, so without the synchronous explode it would land after the flag
  clears as an unflagged blast dealing the peer's own frag hits; with it, the queued
  event meets `flExploding` and does nothing. The peer's copy then removes itself when
  its explosion ends (vanilla `OnAfterExplosion`), so the host's later
  `WORLD_OBJECT_REMOVE`/`STATIC_RELEASED` finds nothing — expected, not a bug. The
  wreck debris is host-minted and arrives via the world-object channel; the eject
  clears occupancy through the detach hook.
- A joiner arriving during the host's 50–60 s `explode_duration` gets the car through
  `JOIN_DESTROYED_OBJECTS`, which replays the explosion rather than hiding the hull
  (`CCar::shedule_Update` would re-enable a merely hidden one). The replay needs the car
  online on the joiner when the message lands — the same gap every type in that set
  has.
- `DESTROYABLE_DESTROY` is not reusable: its handler accepts only destroyable
  physics objects, breakables and lamps (`xrr_destroyable_sync.cpp:160-166`).
- The destruction part is a standalone bug fix and ships first (Phase 0, §5) — it
  needs none of the driving machinery.

### 3.6 Join & persistence

- Join snapshot: a car's SE only refreshes at save/offline time, so a car moved since
  would arrive at its stale pose. Stamping `o_Position` alone does nothing once a save
  or load has set `flSavedData`: `CPHSkeleton::RestoreNetState` then places every body
  from the saved bone states. The seed join walk therefore runs vanilla's save step
  for each car — `net_Save` into a packet, `CSE::load` from it, exactly what
  `Process_save` does — refreshing bones, pose, doors, wheels, health and binder data
  together. Not in the seed delta (it fires inside `net_Spawn`, before the shell
  exists). The world-object channel already sends the live pose. all.spawn cars are
  not covered (§1.2). Side effect: on the host, a car that later goes offline and back
  online respawns at the join-time pose.
- A joiner also receives, per spawned car, an edge `VEHICLE_STATE` (pose,
  engine/lights) and a `VEHICLE_DAMAGE` (idempotent, so a seeded copy repeats no
  level), then current occupancy (one `VEHICLE_SEAT` per seated player, reconciled once
  the avatar exists).
- Saves: host-side `data_save` persists car pose/doors/wheels/health; peers don't
  save world state. A host saved in a car reattaches on load (§2).
- **Level change while seated.** Vanilla carries only the actor's own car: `_g`'s
  `on_before_change_level` hook `TeleportObject`s it and the engine's holder block
  stamps it at the destination. In a session the host's hook move rides the general
  `ALIFE_TELEPORT` fixture channel (`sync/xrr_alife_teleport.cpp`), so every peer's copy
  follows. Before the first `LOAD_LEVEL`, `on_host_level_change` lays out the landing:
  cars take the side slots (±4.5 m, then ±9 m, … abreast of the changer exit), walkers
  keep the usual close fan in the middle, whoever drives. The host's own car takes the
  first slot, each seated peer's car the next (`xrr_vehicle_carry`), and a seated peer's
  `LOAD_LEVEL` names its car's slot, so its own hook moves the car to the same spot. The
  host still lands at the exit, as in vanilla; the engine's holder stamp, which would put
  its car there too, keeps it at the slot instead, and the holder reattach (`bForce`, no
  distance test) reseats the host wherever the car spawns. A peer's
  own hook drops its fixture moves, except the held car of a host-directed transition,
  which it moves itself; an incoming move never touches the car the local actor sits in.
  A moved car keeps its saved bones, shifted with it, so doors and wheels restore with
  their damage. A host waiting on a loading peer refuses the transition before the hook
  runs. After the load each driver reattaches through the actor's saved `m_holderID`; the
  host parks a claim on a car still offline on its level instead of refusing it, and
  seats the avatar once the car spawns.

### 3.7 Edge cases

- **Driver disconnects while driving**: host peer-departure cleanup
  (`XrrNetManager::drain_pending_disconnects`) unseats the avatar and broadcasts
  vacancy **before** `xrr_proxy_release` releases it; the avatar's `net_Destroy`
  override covers any machine where the release still wins. The car freezes at the
  last streamed pose under host authority.
- **Car destroyed under a remote driver**: host's `CarExplode` ejects; the explode
  edge + vacancy broadcast do the same on every other machine. The driver's own
  machine runs its local explosion from the edge; their avatar's detach is the
  vanilla force-eject. A car *released* under an owner detaches it through the
  session-gated `net_Relcase` eject (§2), and its destroy clears any pending seat for
  that car id.
- **Refusals.** The host answers a claim it cannot grant with the owner's netid, or
  with a refusal sentinel when there is no owner to name (car gone from the host's level
  or destroyed, owner unresolvable); the peer ejects itself and retries the eject each
  frame until it succeeds.
- **Observers ahead of the seat edge.** While seated, the sender's `PLAYER_STATE`
  carries `XRR_MSTATE_SEATED`, so a machine that has not seated the avatar yet skips
  the position block instead of hard-placing the walking body inside the car.
- **Host-side contact damage from a kinematic car** (peer driving through NPCs
  / props): velocities are streamed so `E_NL`-style contact damage is honest;
  if runaway contact damage shows up in testing, suppress contact-*damage* from
  the kinematic body the way `xrr_is_peer_kinematic_prop` already does for props
  (`PHCollisionDamageReceiver.cpp:60`), and let hits be driver-reported instead.
  Decide from testing, not up front.

---

## 4. Message plan

New rows in a `// Vehicles` section of `net/xrr_msg_table.h` (pattern: the
`// Mounted guns` section). Rows carry no wire value and the table fingerprint in
`HELLO` covers the set, so new rows need no `XRR_PROTOCOL_VERSION` bump. Writers are
`xrr_vehicle_*` free functions in the vehicle sync module.

| Message | Reliability | Direction | Payload sketch |
| --- | --- | --- | --- |
| `VEHICLE_SEAT` | reliable | peer→host claim/exit; host→all edge or unicast deny | car id u16, occupant netid u64 (0 = vacant, `u64(-1)` = refused). One shape both ways; the host drops a claim naming anyone but the sender. |
| `VEHICLE_STATE` | unreliable; reliable when flagged edge | driver→host, host relays raw; host→all for its own and unoccupied cars | car id u16, stamp u32, flags u8, pos f32×3, quat q16×4, rpm u8 (share of `m_max_rpm`), gear u8 |
| `VEHICLE_DAMAGE` | reliable | host→all on a damage level edge; host→joiner per car | car id u16, health f32, wheel count u8 + health f32 each (`m_wheels_map` order), door count u8 + health f32 each (`m_doors` order) |

`PLAYER_STATE` gains `XRR_MSTATE_SEATED` (bit 30 of `mstate`, beside
`XRR_MSTATE_WOUNDED`) — a payload meaning change, so it bumps `XRR_PROTOCOL_VERSION`;
so did `VEHICLE_STATE`'s trailing rpm and gear bytes.

Reused, payload unchanged: `PEER_DESTROYABLE_HIT` (car hits), `EXPLOSIVE_EXPLODE`
(car death; handler widened), `MOUNTED_GUN_STATE` (gaining the driver → host → relay
direction), `WORLD_OBJECT_REMOVE`/`STATIC_RELEASED` (removal), `ALIFE_TELEPORT`
(the general world-fixture move; carries cars across a level change, §3.6).

---

## 5. Phasing & gates (host + 1 peer unless noted)

**Phase 0 — destruction correctness (standalone bug fix).** `CCar::Hit` peer gate →
`PEER_DESTROYABLE_HIT`; `EXPLOSIVE_EXPLODE` widened to cars → peer `CarExplode` +
synchronous explode; seed join-walk car refresh. *Gate G0: host blows up a car while
the peer watches — exactly one explosion and one wreck on each side, no lingering
intact car, no damage from the peer's replay; a peer shooting the car only damages it
through the host; a host-moved runtime-spawned car reaches a fresh joiner at its live
pose. A joiner arriving after release sees no wreck (the debris gap, §1.2).*

**Phase 1 — occupancy + seating.** `VEHICLE_SEAT`, avatar seating/unseating +
re-show, position-feed suppression on both ends, avatar teardown fixes, departure
cleanup. **Phase 1 does not ship without Phase 2**: a seated driver can still start
the engine and drive locally, diverging the car for good. Its gates are a parked-car
checkpoint on flat ground — on a slope every copy rolls independently once
`attach_Actor` releases the handbrake. *Gate G1: peer enters a parked car — host sees
the avatar visible and seated with the steering idle, not floating; host's F-use on
the same car is refused; roles swapped; a second peer joining sees the seated avatar.
G2: exit — avatar steps out and resumes normal movement; two near-simultaneous claims
end with exactly one driver on both screens. G3: driver disconnect or death while
seated — no crash, car vacated cleanly; host saved seated, loaded, peer joins and sees
the host seated.*

**Phase 2 — driving.** 2a prop ring extracted for reuse; 2b `VEHICLE_STATE` stream,
frozen-copy playback, hand-over, join poses; 2c engine/lights/steer flags; 2d a
peer-driven car's crash damage; 2e car gun (driver-authoritative, *gate: a peer
drives `veh_btr` and fires — the others see the turret and tracers, damage lands once
and is credited to the peer; switching off or exiting leaves the turret idle
everywhere*). *Gate G4: peer drives a loop —
host sees smooth motion with the seated avatar steering, engine sound and lights edges
land; ramming an NPC pushes it plausibly; a wall crash lowers health on the host. G5:
host drives — peer sees the same and is blocked by the moving car. G6: a fresh joiner
sees a car the peer drove at its live position. G-slope: park on a slope and exit —
every copy rests within centimetres. G-handoff: peer exits a running car, host drives
off in it — no snap, engine keeps running. G-exit: getting out next to a frozen copy
still succeeds on observers. G-LC: host saves seated and loads, peer rejoins and sees
it seated; level change while a peer drives — no crash, no stale pose after load.
Logs: no new errors; `VEHICLE_STATE` ~30 Hz while driving, zero with every car
parked.*

**Phase 3 — damage levels.** `VEHICLE_DAMAGE` (§3.5), the host-only fuse, the join
send. *Gate G7: the host shoots a parked car — small then big smoke on both sides, one
explosion, from the host's edge; the same with the peer shooting. Shooting a wheel
shows its particles on both sides, and the car pulls when the peer drives it. A peer
crashing until the car smokes sees the smoke on its own screen. A peer joining while a
car smokes (all.spawn and runtime-created) sees the same level, no doubled particles,
and no explosion of its own. A damaged car saved and loaded keeps its level; solo play
is unchanged.*

---

## 6. Open implementation questions

1. **`attach_Vehicle` on `CXrrPeerAvatar`** — answered on paper (§3.3): the
   destroyed character is null-safe, the avatar's `UpdateCL` reaches
   `m_holder->UpdateEx` every frame (`CActor::AlwaysTheCrow`), and the gates listed
   there keep every position path off the seat. Unconfirmed until G1, including that
   the avatar has its steering-idle clips (no T-pose).
2. **Frozen-copy physics** (§3.1), unverified until G4: gravity off lets suspension
   relax, so wheels may sit a few cm into the ground; a 1e8-mass copy with a written
   speed may shove a host NPC harder than a real car; an avatar exiting beside an
   immovable copy may fail `ActivateBoxDynamic` repeatedly — a persistent failure
   would leave the car occupied (fix then: drop avatar–car collision during the exit).
3. **Breaking parts** (a general gap, not vehicle-specific): a `CPHSkeleton` split on
   the host reaches peers through `WORLD_OBJECT_SPAWN` as a plain `ph_skeleton_object`
   with the source's full visual — a whole second car — and peers split their own
   copies locally. Fixed as its own gap change (protocol 123, untested): peers never
   `SpawnCopy` and block breaking (a frozen car copy stays blocked even while a peer
   drives it, so no part breaks off a peer-driven car); `WORLD_OBJECT_SPAWN` carries
   `source_id` + the split bone, the peer forces the same joint break
   (`CPhysicsShell::ForceBreak`, `CPHSkeleton::xrr_split_at`) and spawns the host's
   copy as a real `flSpawnCopy` that takes the shell through `UnsplitSingle`. Still
   open: a joiner never receives an unsaved split copy, and an all.spawn source reaches
   it with the part attached.
4. **`remote_control` and drone cars** are untested and unused by any config in this
   repo; the rules in §3.3/§3.4 are paper until a mod brings one.
5. **GAMMA layer triage** (separate, per mod-triage rules): what Darkasleif's
   Cars Fixes and the Vehicles-in-Darkscape scripts touch (fuel items and fuel
   persistence, repair, possible trunk `inventory_box` companions — trunks would ride
   the existing container channel if they're separate entities). `SUPPORT_STATUS.md`
   flips from UNSUPPORTED only after that pass.

---

## 7. Rejected alternatives

- **Filling in the dormant `net_Export`/`net_Import` / `UPDATE_Write` chain** —
  it's empty stubs, not switched-off machinery, so there is nothing to activate;
  the vanilla `M_UPDATE` pump that would call it doesn't run between our
  machines (our transport is the `XrrMsgType` dispatcher), and putting payload
  layout in `Car.cpp` breaks the writer/reader symmetry convention. Unlike the
  peer avatar (which feeds `CActorMP::process_packet` because its *apply-side*
  machinery is rich and working), cars have no working apply side to buy.
  `xrr_heli_sync` and `xrr_mounted_gun_sync` made the same call: own message, not
  net export. We take only the shapes (`SDoorState`/`SWheelState`) and the holder
  machinery.
- **Host simulates, driver forwards inputs** — ≥100 ms steering latency;
  contradicts the peer-simulates-own-body model the avatar already uses.
- **Both sides simulate (symmetric ODE)** — structurally non-convergent;
  re-litigated at length and rejected in `docs/journeys/physics_push_sync_journey.md`.
- **Hand-rolled seat/pose replication** (animating the avatar at the seat
  position without `CHolderCustom`) — duplicates the engine's holder machinery
  and forfeits the seat bone, steering anims, eject-on-explode, and the
  `Engaged()` lock; textbook architecture-mismatch smell.
- **Deferred attach behind a host grant** (rev 2's seat registry) — a hook inside
  `attach_Vehicle`'s condition, a re-entry flag, a pending-request timeout, a
  "granted but local attach failed" path and an RTT before sitting, all to close a
  race window the optimistic attach closes with one self-eject.
- **Passenger seats** — out of scope by rule; also unsupported by the engine's
  single `Owner()`/`m_sits_transforms[0]` slot, so it would be a real engine
  feature, not a sync feature.
