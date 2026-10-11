# Vehicle sync — investigation + design

Status: **design, rev 2 (2026-10-12)** — not reviewed, not implemented. Rev 2
re-checks every claim against the upstream car rework (GhenTuong series,
`docs/mt/upstream/02_2026.7.13.md`) and the xrRazom car code that has landed since
(mounted-gun sync, world-object car removal, peer hull removal).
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
- Cars reach a joining peer as byte-accurate `Spawn_Write`/`UPDATE_Write` clones —
  `JOIN_WORLD_SEED` for all.spawn fixtures (`xrr_world_seed.cpp:78-99`), the
  world-object channel for script spawns (GAMMA's Vehicles in Darkscape cars come from
  `grok_vehicles_spawner`, muted on the peer by `xrr_patch_peer_world_init.script:19`).
  A car already wrecked at join time therefore looks right.
- `PEER_PUSH` is ignored while the local actor is in a vehicle
  (`net/xrr_rpc_player_sync.cpp:888`).
- Still **not** replicated: the car's explosion, its health (`CCar::Hit` is ungated —
  each machine damages its own copy), occupancy, motion, engine/lights/doors.
  `xrr_on_destroyable_destroyed` and `xrr_send_peer_destroyable_hit` are not called
  from `CCar`; `EXPLOSIVE_EXPLODE` fires from `CExplosive::OnEvent` but is filtered to
  `CExplosiveItem` (`xrr_destroyable_sync.cpp:99`, `ExplosiveItem.cpp:130-133`).
- `docs/gamma/SUPPORT_STATUS.md:109,122` record vehicles as outside the sync domains.

### 1.3 The observed symptoms, explained

| Symptom | Mechanism |
| --- | --- |
| Quest-prop cars appear correctly | Seed/world-object clone of the SE; a non-enterable prop needs nothing further. |
| Player enters, others see them floating above the car | Enter is a purely local edge (`GEG_PLAYER_ATTACH_HOLDER` → `use_Holder`, `Actor_Events.cpp:317-330`). Observers never learn of it; the avatar keeps riding `PLAYER_STATE` position (the seat position the driver's machine reports) with a standing animation. |
| Driving not replicated | No live transform channel exists for cars (§1.1, §1.2). |
| Destroyed car "lingers" | Code now removes the peer's car once the host's explosion sound ends (§1.2, untested in-game). Still missing: the peer sees no explosion (only the car vanishing and the host-minted wreck appearing), and a peer can kill its own copy independently because `CCar::Hit` is ungated. |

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
    (`CarCameras.cpp:108-110`).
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
  owner force-detaches (`CCar::net_Destroy`, `Car.cpp:346-350`); `CActor::net_Relcase`
  on its holder does a raw `detach_Actor()` without `CreateCharacter`
  (`Actor_Network.cpp:805-809`).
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
  vanilla input = vanilla driving feel). The driver streams the car's root
  transform + velocities; the host applies it kinematically and relays to other
  peers. A host driver is simply the degenerate case (host streams to all).
- **Unoccupied car** → host-authoritative, and normally *silent* on the wire (parked
  cars don't stream; every car still ticks locally, §1.1). If the host's copy moves
  (explosion shove, physics settle), the host streams until it settles again, same
  activity model as `PHYS_STATE_BULK`.
- Receivers play the stream back **kinematically** on the shared host clock — the
  prop-sync machinery: `XrrHostClock` + `xrr_bracket_playback`
  (`net/xrr_host_clock.h`), playback delay = measured send interval + 20 ms clamped
  to 30–250 ms, a 6-snapshot ring, lerp/slerp, applied via `set_State` +
  `InterpolateGlobalTransform` (`xrr_physics_sync.cpp:286-303,352-463`). This is the
  architecture the prop-sync journey proved
  (`docs/journeys/physics_push_sync_journey.md`, Phase 2: "one authoritative
  simulator; the peer just plays it back"). Linear velocity is **written, not
  ignored**, so host-side collision damage against the kinematic car reads honest
  velocities (the `make_Interpolation` `SetPosition`+`SetVelocity` lesson from the
  same doc). How a car shell stays kinematic without stopping the seat glue is open
  (§6 Q2).

Why driver-authority and not host-simulation-with-input-forwarding: steering a
vehicle through a ≥100 ms round trip is unplayable, and the peer's own avatar is
already peer-simulation-authoritative — a driven car is an extension of the
driver's body. This is also vanilla MP's shape (client simulates own actor,
server distributes).

**The car's gun follows the car.** `MOUNTED_GUN_STATE` today streams the host's copy
of every active `CCarWeapon`; on a peer-driven armed car that copy is idle. Under this
design the driver's machine is the gun's authority too: the same payload goes
driver → host → relay, and the host stops streaming that car's gun while it is
occupied by a peer. The parked `OnShot` question from the mounted-gun doc (§7) lands
here: a seated owner makes `OnShot` pass parent id 0, so the hit's `who` becomes the
host actor and `xrr_relay_npc_hit_to_peer` drops it with friendly fire off.

### 3.2 Occupancy: host-arbitrated seat registry

Host keeps `car_id → occupant` (empty = vacant). Flow:

1. A peer's attach reaches `use_HolderEx`/`attach_Vehicle` — hooked there, not in the
   F-use event path, so Lua `attach_vehicle` is covered too. In-session we **defer the
   local attach** and send `VEHICLE_SEAT(enter_request, car_id)` to the host. (Host's
   own attach consults the registry directly.)
2. Host: if vacant → record occupant, broadcast
   `VEHICLE_SEAT(occupancy, car_id, occupant)` to everyone (including the
   requester — the grant *is* the occupancy edge naming you). If occupied →
   unicast the same occupancy payload naming the current occupant back to the
   requester (= deny).
3. On the occupancy edge:
   - the named driver's machine runs the vanilla local attach
     (`use_HolderEx(car, false)`), untouched feel;
   - every other machine calls `avatar->use_HolderEx(car, /*bForce*/ true)` on
     that player's avatar, then re-shows it (§3.3). `attach_Actor` sets `Owner()` —
     from this moment the **vanilla `Engaged()` guard refuses local F-use on every
     machine**, which is the user's "no second entry" rule with zero new gating
     code. The host registry only arbitrates the request race window.
4. Exit: driver detaches locally (vanilla), sends `VEHICLE_SEAT(exit, car_id)`;
   host clears the registry and broadcasts vacancy; observers call
   `use_HolderEx(nullptr, true)` on the avatar, which resumes normal
   `PLAYER_STATE`-driven placement. `detach_Vehicle` can fail silently (§2) — the
   observer must check `Holder()` afterwards and retry or log, not assume.

A host that loads seated (§2, persistence) seeds the registry from its actor's
`Holder()` at session start.

NPC/mirror interaction: nothing seats NPCs — stalker `attach_Holder` accepts only
`CWeaponStatMgun` (`ai_stalker.cpp:1911-1938`), which Lua `attach_vehicle` on a
stalker also reaches — so mirrors need no changes.

### 3.3 Remote driver visuals

Seating the avatar via `use_HolderEx` buys the seat-bone glue and the steering-idle
animation (§2). The deltas:

- **Re-show the avatar.** After the forced attach, observers call
  `car->OnCameraChange(ectChase)`, which re-shows the owner through vanilla
  (`CarCameras.cpp:108-110`); the car's camera is unused on an observer machine. Not
  needed for `remote_control` cars, which keep the owner visible. The seated avatar
  casts no shadow (`renderable_ShadowGenerate`), same as the local driver.
- **Suppress the avatar's position feed while seated, on both ends.** Receiver:
  `apply_player_state`'s `PLAYER_PHYS` branch and join-seed hard-place
  (`xrr_peer_avatar.cpp:184-237`) and `UpdateCL`'s physics-body re-anchor (`:249-254`)
  touch `character_physics_support()->movement()` unguarded and must be skipped while
  the avatar has `m_holder` — `attach_Vehicle` destroyed the character, and the car
  transform is now the sole position source. Sender: the driver's `PLAYER_PHYS` reads
  `PHGetSyncItem(0)` of the destroyed character (`xrr_player_sync.cpp:539-548`) and
  must be dropped while in a holder. This is the one genuinely delicate integration
  point (§6 Q1).
- **Steering pose**: `VEHICLE_STATE` carries the steer state; observers call
  `steer_Vehicle(±1/0)` on the seated avatar so the steer-left/right clips
  match the driver.
- **`remote_control` cars**: the avatar stays where it stood (no glue), so its feed
  stays suppressed (character destroyed) but its last position stands.
- Driver's own machine: fully vanilla, including first-person car camera.

### 3.4 Live state

Two channels, mirroring the heli precedent (`HELI_STATE`/`HELI_LIFECYCLE`):

- **`VEHICLE_STATE`** (unreliable, authority → host → relay): car id, host-clock
  stamp, root pos, quat (q8), linear + angular velocity (q16), steer state, speed
  byte (wheel spin / audio pitch), flags byte (engine on, lights, braking). Sent
  ~20-30 Hz while occupied or unsettled, silent otherwise. Applied kinematically per
  §3.1. A drone car rides the same stream; its rotor visuals follow the engine flag.
- **`VEHICLE_EVENT`** (reliable, leading sub-action byte): engine start/stop
  (sound edge), lights on/off, door open/close/broken (idx + state), damage
  tier (`ApplyDamage` level for smoke/fire particles). Driver-originated events
  route driver → host → relay; host-originated (damage tiers) broadcast directly.
  The explosion is not an event here — it reuses `EXPLOSIVE_EXPLODE` (§3.5).

Doors: driver-side door logic stays fully local (open door → enter, vanilla
two-press flow). Door edges are replicated for looks and for wreck states; they
are *not* required for remote seating (forced attach bypasses `Use`).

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
  Host applies it through the vanilla `CCar::Hit` chain; damage tiers reach peers as
  `VEHICLE_EVENT` edges.
- Death: host runs `CarExplode()`, whose `GenExplodeEvent` reaches
  `xrr_on_explosive_exploded`. Widen that hook's filter from `CExplosiveItem` to
  `CCar` and route a car id on the peer to `CarExplode()` (not the generic
  force-explode): that gives the local explosion, driver eject, lights/gun off, and —
  through `CPHDestroyable::Destroy` — the debris skip plus hull removal (§1.2). The
  wreck debris is host-minted and arrives via the world-object channel; the original
  car's removal already arrives as `WORLD_OBJECT_REMOVE`/`STATIC_RELEASED` (§1.2). The
  seat registry is cleared with a vacancy broadcast.
- `DESTROYABLE_DESTROY` is not reusable: its handler accepts only destroyable
  physics objects, breakables and lamps (`xrr_destroyable_sync.cpp:160-166`).
- The destruction part is a standalone bug fix and ships first (Phase 0, §5) — it
  needs none of the driving machinery.

### 3.6 Join & persistence

- Join snapshot: the car SE's `o_Position` only refreshes at save/offline time — a car
  driven across the map mid-session would arrive at its stale position. Fix at the
  source: before `Spawn_Write`, on whichever channel carries the car (seed or
  world-object), stamp the live object's `XFORM` position/angles into the SE. No new
  message.
- A joiner also receives current occupancy (seat registry replay → the same
  `VEHICLE_SEAT(occupancy)` edges after avatar spawn) and current
  engine/lights/door state (one `VEHICLE_EVENT` snapshot per non-default car).
- Saves: host-side `data_save` persists car pose/doors/wheels/health; peers don't
  save world state. A host saved in a car reattaches on load (§2) and seeds the
  registry (§3.2).

### 3.7 Edge cases

- **Driver disconnects while driving**: host peer-departure cleanup
  (`XrrNetManager::drain_pending_disconnects`) clears the seat registry and broadcasts
  vacancy **before** `xrr_proxy_release` releases the avatar, so observers detach it
  through `use_HolderEx(nullptr, true)` rather than the raw `net_Relcase` detach (§2).
  The car freezes at the last streamed pose under host authority.
- **Car destroyed under a remote driver**: host's `CarExplode` ejects; the explode
  edge + vacancy broadcast do the same on every other machine. The driver's own
  machine runs its local explosion from the edge; their avatar's detach is the
  vanilla force-eject. A car *released* under an owner force-detaches in
  `CCar::net_Destroy`.
- **Host-side contact damage from a kinematic car** (peer driving through NPCs
  / props): velocities are streamed so `E_NL`-style contact damage is honest;
  if runaway contact damage shows up in testing, suppress contact-*damage* from
  the kinematic body the way `xrr_is_peer_kinematic_prop` already does for props
  (`PHCollisionDamageReceiver.cpp:60`), and let hits be driver-reported instead.
  Decide from testing, not up front.

---

## 4. Message plan

Three new rows in a `// Vehicles` section of `net/xrr_msg_table.h` (pattern: the
`// Mounted guns` section). Rows carry no wire value and the table fingerprint in
`HELLO` covers the set, so new rows need no `XRR_PROTOCOL_VERSION` bump. Writers are
`xrr_vehicle_*` free functions in the vehicle sync module.

| Message | Reliability | Direction | Payload sketch |
| --- | --- | --- | --- |
| `VEHICLE_SEAT` | reliable | sub-action: `enter_request` / `exit` (peer→host), `occupancy` (host→all / unicast deny) | car id (u16), occupant identity (existing peer-id convention; 0 = vacant) |
| `VEHICLE_STATE` | unreliable | authority→host, host relays | car id, host-clock stamp, pos, quat q8, linvel+angvel q16, speed u8, steer s8, flags u8 |
| `VEHICLE_EVENT` | reliable | driver→host→relay or host→all | sub-action u8: engine / lights / door / damage-tier + per-action fields |

Reused, payload unchanged: `PEER_DESTROYABLE_HIT` (car hits), `EXPLOSIVE_EXPLODE`
(car death; handler widened), `MOUNTED_GUN_STATE` (gaining the driver → host → relay
direction), `WORLD_OBJECT_REMOVE`/`STATIC_RELEASED` (removal).

---

## 5. Phasing & gates (host + 1 peer unless noted)

**Phase 0 — destruction correctness (standalone bug fix).** First verify the
existing removal path in-game. Then: `CCar::Hit` peer gate → `PEER_DESTROYABLE_HIT`;
`EXPLOSIVE_EXPLODE` widened to cars → peer `CarExplode`; join-time pose stamp.
*Gate G0: host blows up a car while the peer watches — exactly one explosion and one
wreck on each side, no lingering intact car; a peer shooting the car only damages it
through the host; a fresh joiner sees only the wreck at the right place.*

**Phase 1 — occupancy + seating (no movement yet).** `VEHICLE_SEAT`, avatar
seating/unseating + re-show, position-feed suppression on both ends, registry +
departure cleanup. *Gate G1: peer enters a parked car — host sees the avatar visible
and seated, not floating; host's F-use on the same car is refused. G2: exit — avatar
steps out and resumes normal movement. G3: driver disconnect while seated — car
vacated cleanly.*

**Phase 2 — driving.** `VEHICLE_STATE` stream + kinematic playback, steer pose,
engine/lights edges of `VEHICLE_EVENT`, driver-authoritative car gun. *Gate G4: peer
drives a loop — host sees smooth motion with the seated avatar steering, engine sound
on/off edges land. G5: host drives — peer sees the same. G6: fresh joiner sees a
mid-session relocated car at its live position.*

**Phase 3 — damage cosmetics.** Damage-tier `VEHICLE_EVENT` edges. *Gate G7: peer
shoots a car until it burns and explodes — identical smoke/fire progression both
sides, driver ejected if occupied.*

---

## 6. Open implementation questions

1. **`attach_Vehicle` on `CXrrPeerAvatar`** destroys the character physics box
   and resets spine callbacks — interaction with the avatar's `CrPr`/
   `make_Interpolation` machinery and its overridden `UpdateCL` (which must
   still reach `m_holder->UpdateEx`, via `inherited::UpdateCL()` at
   `xrr_peer_avatar.cpp:240-242`) needs a focused test before Phase 1 is trusted.
   The position-feed suppression must land *before* any packet path touches the
   destroyed character.
2. **Kinematic playback vs. seat glue.** The glue runs only while the car shell
   `isEnabled()` (`Car.cpp:597`), `CPHShell::Disable()` deactivates the shell's
   `CPHObject` (`xrPhysics/PHShell.cpp:86-114`), and an observer's forced attach
   re-enables the shell and its processing (`Car.cpp:814-819`). The prop code calls
   `Disable()` "a no-op in this engine's ODE" (`xrr_physics_sync.cpp:313`) — verify on
   a car shell, not a prop. Options: keep the shell enabled but driven by playback, or
   observers set the avatar's `XFORM` from the car's seat transform themselves.
   Related: a car shell is multi-element (chassis + wheels + doors) where props are
   single-body — likely a rigid whole-shell transform from the root, wheel bones spun
   procedurally from the speed byte as polish.
3. **Observer engine audio**: whether to drive `SCarSound` via a forced
   `StartEngine`-equivalent or set `b_engine_on` + sound state directly.
   `StartEngine` refuses at `m_fuel < EPS` (`Car.cpp:1211-1219`, `SwitchEngine` at
   `:1253`), and an observer's fuel may be stale; must not enable local drivability.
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
- **Passenger seats** — out of scope by rule; also unsupported by the engine's
  single `Owner()`/`m_sits_transforms[0]` slot, so it would be a real engine
  feature, not a sync feature.
