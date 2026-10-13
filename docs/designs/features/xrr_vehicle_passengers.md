# Vehicle passengers — design

Status: **design, rev 1 (2026-10-13)** — agreed with the user, not implemented.
Builds on `xrr_vehicle_sync.md` (single-driver sync, merged as PR 93), whose §7
rejected passengers as "a real engine feature": this is that engine feature.

Scope: one or more passenger seats per car. First iteration seats passengers with the
driver's seated clip and gives them no weapons. Out of scope: shooting from a seat,
a dedicated passenger clip, picking a seat by door.

---

## 1. Findings

**Seat bones.** Model userdata only reads `driver_place` (`seat_left`, `seat_left_` on
the ZILs; `Car.cpp`, `ParseDefinitions`/`attach_Actor`). The OGF bone tables show:

| Models | Extra seats | Same frame as the driver bone |
| --- | --- | --- |
| niva, uaz (u_01/u_02), btr (+script), gaz66, kamaz, moskvitch, zaz, zaz_968, zil_131, baggi | `seat_right`; uaz and zaz_968 also `seat_back` | yes |
| kamaz_fura | `seat_right` | no — ~90° yaw from the driver bone |
| zil_130 | `seat_right` | no — ~90° yaw, 15 cm lower |
| kavz, laz, tr13, uaz_buhanka | none | — |

All seat bones are rigid, so their `mTransform` is a stable car-space matrix, as the
driver glue uses. The model `.ltx` files are userdata includes that DLTX cannot reach,
and GAMMA's Vehicles Edits ships them whole, so seats are found by bone name rather
than by a config key alone.

**Animations.** No passenger clip exists: `steering_idle_<type>_{0,1,2,ls,rs}` live
only in `stalker_animation.omf`. The actor visual shares the stalker skeleton and OMF
set, so the animpoint sitting idles (`animpoint_sit_normal_idle_1`,
`animpoint_sit_high_idle_1`) are playable later, likely with a per-seat height offset.

**Vanilla quirk.** `attach_Actor` pushes onto `m_sits_transforms` on every attach and
`detach_Actor` never pops it; only `[0]` is read. Passengers do not touch that vector.

---

## 2. Engine passenger mode (works in single-player too)

### 2.1 Seats
- `CCar::ParseDefinitions` builds a seat table from the bones `seat_right` and
  `seat_back`; an optional `car_definition: passenger_places` key overrides it. Empty
  for a car without `driver_place`, a `remote_control` car or a drone.
- A seat's matrix is the driver bone's rotation with the passenger bone's origin, so
  the two models with a turned seat bone face forward.
- The table holds `{bone matrix, CActor*}` per passenger seat and is the single source
  of truth. `CCar::SeatOf(actor)`: −1 not in this car, 0 driver, k passenger seat k.
- `Owner()`/`Engaged()` keep meaning "the driver seat is taken": driving authority,
  the car gun and crash credit depend on it.

### 2.2 Getting in and out
- `CActor::attach_Vehicle` / `use_HolderEx` gain an optional seat (default: the
  driver seat, or — when it is taken and a passenger seat is free — the free seat
  nearest the actor). Applies to F-use and to scripted `attach_vehicle`; a script
  attaching to a driven car now seats a passenger instead of being refused (agreed).
- A passenger shares the driver's actor state: `m_holder`/`m_holderID` = the car,
  character destroyed, weapons hidden, spine look callbacks reset, the seated idle,
  `eAttachVehicle`/`eDetachVehicle` (GAMMA mods read them as "in a vehicle").
- `CCar::attach_Passenger` enables the shell and processing; handbrake release and the
  obstacle contact callback stay driver-only. `detach_Passenger` reverses it.
- Exit through the door nearest the seat (`ExitPosition()` always takes the first
  door), with the seat's point velocity. `Use()`'s empty-car door logic becomes a
  helper shared with passenger entry.

### 2.3 Every frame
- The passenger's own `CActor::UpdateCL` glues it to its seat (while the shell is
  enabled, as the driver glue) and runs the camera — not the full `VisualUpdate`, so
  sound, exhausts and lights do not tick twice.
- Camera: one local actor per machine, so the car's camera set is reused for whichever
  seat the local actor holds. First-eye position = the driver camera position offset
  by (passenger seat − driver seat); orientation goes to the viewer. The camera bone
  and scope path stay driver-only.
- `OnCameraChange` hides/shows the local occupant, not `Owner()` — otherwise a
  passenger's camera switch hides the driver's avatar.

### 2.4 Input
- A passenger forwards only mouse look and the camera keys to the car; every other key
  is swallowed (today `CCar::OnKeyboardPress` would let a passenger drive).
- `steer_Vehicle` is a no-op for a passenger.

### 2.5 Teardown
- `CCar::net_Destroy` and `CarExplode` eject passengers beside the driver.
- `CCar::net_Relcase` drops a removed actor from the seat table (also closing the old
  dangling-`Owner()` gap of `xrr_vehicle_sync.md` §2).
- `CActor::net_Relcase`'s raw holder detach takes the passenger branch for a passenger
  instead of detaching the driver.
- The avatar's forced exit `leave_seat()` covers passenger seats.

### 2.6 Saving
The engine save is unchanged: a passenger writes the car id to `m_holderID` exactly
as a driver does. The actor's client data is followed by the script binder's data in
the same chunk, so a trailing seat byte cannot be detected safely, and old builds would
misread new saves. The seat number is kept in xrRazom's sidecar (§3.5).

---

## 3. Co-op sync

### 3.1 Wire
`VEHICLE_SEAT` = `u16 car, u64 occupant, u8 seat` (0 = driver) for claim, exit, echo
and refusal per seat. An existing payload changes, so `XRR_PROTOCOL_VERSION` 124 → 125.

### 3.2 "Sits in" vs "drives"
Become driver-only (`SeatOf == 0`): `local_holds` and `motion_tick`'s own car; the
authority checks in the `VEHICLE_STATE` handler; `xrr_vehicle_sender_holds`;
`occupant_of`/`seated_avatar` (steer pose, refusals); the authority hand-over in the
attach/detach hooks; `xrr_local_actor_mans` (gun authority, crash-hit credit, gun
sender); the driver-only push in `CCar::Hit`; `restore_seated_pose` (idle only for a
passenger).

Stay any seat: position-feed suppression and `XRR_MSTATE_SEATED`, push detection, the
`PEER_PUSH` skip, the teleport exception for a held car.

### 3.3 Seat claims
`s_wanted[netid]` becomes `{car, seat}`. The host checks occupancy per seat; a peer
edge forgets only that seat; a race loser is ejected only when another player wants
its seat; `reconcile` seats an avatar in the named seat; join replay and departure
carry the seat.

### 3.4 Level change
A car with several occupants is carried once, into one landing slot; every occupant's
`LOAD_LEVEL` names that slot. Under the GAMMA eject mods passengers fire the same
callbacks, so `xrr_patch_level_change_cars.script` ejects them too.

### 3.5 Seat persistence
The host saves its own seat number in the `.xrr_peers` sidecar when it saves as a
passenger; every save, the transition autosave included, writes the sidecar. On load
the reattach (`on_requested_spawn` → `use_HolderEx`) asks a bridge function for the
saved seat; no entry means the driver seat. A host that crossed a level change as a
passenger stays one, and the peer driver claims the free driver seat on arrival.
Old co-op saves, pre-xrRazom saves and solo loads behave as today. Peers rejoin
standing, as drivers do now. To verify: the sidecar is read before the reattach, the
kept-live state of a transition carries the seat, older builds ignore the new entry.

---

## 4. Phases
1. Engine passenger mode (§2).
2. Co-op sync (§3). Phase 1 needs a second actor, so the first in-game gate covers 1+2.
3. Later: a sitting clip, moving a race loser to a free passenger seat, seat
   switching, shooting from a seat (~3–5 days engine: hidden weapons, bullets hitting
   the own car, recoil on the wrong camera).

## 5. Test gates (host + peer, base Anomaly)
- Solo: drive and exit every two-seat model; nothing changed.
- A peer rides in a host-driven niva: seated on both screens, smooth first-person view,
  W/engine/lights do nothing, exits on its side. Roles swapped. A UAZ with two peers.
- kamaz_fura and zil_130 passengers face forward.
- The driver leaves with a passenger aboard; a third player takes the wheel.
- Simultaneous F on one seat: exactly one occupant.
- The car explodes with a passenger aboard; a passenger disconnects; a passenger dies.
- A late joiner sees a seated passenger.
- Level change, host driving with a peer passenger and the reverse: one car, both
  reseated in their own seats.
- The host saves as a passenger and loads: still a passenger; a rejoining peer can
  drive.
- Logs: crash damage reaches the host once; no gun state from a passenger.

## 6. Risks
Seat heights/facing per model; the steering clip with no wheel ahead; camera clipping
in the UAZ back seat and the windowless BTR; replay jitter felt by a passenger; a car
holding only passengers whose shell falls asleep (the glue pauses, the pose holds).
