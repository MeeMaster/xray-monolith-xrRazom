# Ledger: docs/designs/features/xrr_vehicle_passengers.md

Package V, target `docs/guides/vehicle_sync.md` (new), section "Passengers" plus the passenger
deltas in seating, level change and saves. Shared mechanism (seat sync, reconcile, authority) is in
the `xrr_vehicle_sync.md` ledger; only passenger-specific facts are here. `VS` =
`src/xrGame/xrRazom/sync/xrr_vehicle_sync.cpp`; engine paths relative to `src/xrGame/`.

## 1. Verdict

**FOLD → `guides/vehicle_sync.md`.** Built (e230ced38 and follow-ups, merged PR 94, b998cf834).
The "As built" notes match the tree; two body claims are superseded by later work (seated clip,
exit spots — §5). Phase 3 "later" items are unbuilt wishes, not a design, so they become known
gaps, not a TRIM remainder.

## 2. Facts to fold

### Engine passenger mode (ungated: single-player too)
- Seat table `CCar::m_seats` (`Car.h:451`, passenger seat k = `m_seats[k-1]`), built by
  `CCar::ParseSeats()` from `CCar::Init` (`Car.cpp:884-908`, call `:1222`): bones named by
  `car_definition: passenger_places`, default `seat_right,seat_back`, missing bones skipped. Empty
  for a car without `driver_place`, a `remote_control` car or one with `drone_definition`.
  Seats are found by bone name because the model userdata is out of DLTX reach and mod packs ship
  it whole (`Car.cpp:882-883`).
- A seat's matrix is the driver bone's rotation with the passenger bone's origin, computed at
  attach; `cam_offset` = seat origin − driver origin (`attach_Passenger`, `Car.cpp:959-980`). So
  models whose passenger bone is turned (kamaz_fura, zil_130 per the design's bone survey) face
  forward.
- Seat queries: `SeatOf(actor)` −1 not in car, 0 driver, k passenger (`Car.cpp:910-917`);
  `SeatOccupant(k)` (0 = `OwnerActor()`, `:919-923`); `PassengerSeatCount()` (`Car.h:623`);
  `HasOccupant()` any seat (`:925-931`); `FreePassengerSeat(pos)` nearest free seat by bone
  position (`:941-956`).
- `Owner()`/`Engaged()` still mean "driver seat taken": driving authority, the car gun and crash
  credit key on seat 0 (`driven_car` `VS:172-176`, `xrr_local_actor_mans` in
  `sync/xrr_mounted_gun_sync.cpp:67-74`). `attach_Actor` refuses an actor already in a passenger
  seat (`Car.cpp:835`).
- Entry: `attach_Vehicle(object, bForce, seat = -1)` (`Actor.h:284-286`, `Actor.cpp:1505-1539`):
  seat −1 means the driver seat, or the nearest free passenger seat when the driver seat is taken;
  a passenger entry checks `EnterLocked` and `UsePassengerDoor` unless forced, then
  `attach_Passenger`. Applies to F-use and Lua `attach_vehicle` (`script_game_object3.cpp:2332`,
  default seat), so a script attaching to a driven car seats a passenger. The F-use event path
  accepts an engaged car when a passenger seat is free and the actor holds nothing
  (`Actor_Events.cpp:331`).
- `attach_Passenger` enables the shell and processing but does not release the handbrake or add
  the obstacle contact callback (driver-only), and glues the body at once for the current frame
  (`Car.cpp:958-980`). `detach_Passenger` re-shows the actor, frees the seat, deactivates
  processing (`:982-989`).
- A passenger shares the driver's actor state (`on_vehicle_attached`, `Actor.cpp:1542-1591`):
  `m_holder`/`m_holderID` = the car, character destroyed, weapons hidden, spine look callbacks
  reset, the seated idle, `eAttachVehicle` / `eDetachVehicle` callbacks.
- Every frame: `CCar::UpdatePassengers` (from `VisualUpdate`) glues each passenger to its seat while
  the shell is enabled and runs the seat camera for the local one (`Car.cpp:621-648`). Not done in the
  passenger's own `UpdateCL`: update order would leave `XFORM()` a frame stale, and the shell
  interpolation cannot run twice per frame (`Car.cpp:628-629`). A passenger's `CActor::UpdateCL`
  skips `m_holder->UpdateEx` (`Actor.cpp:1174-1176`).
- Camera: the car's camera set serves whichever seat the local actor holds; first-eye position is
  the driver camera position + the seat's `cam_offset` (`CarCameras.cpp:78-80`). Scope stays
  driver-only (`ActorInput.cpp:304`). `OnCameraChange` hides/shows the local occupant only, never
  `Owner()` (`CarCameras.cpp:98-101`).
- Input: a passenger forwards only `kCAM_1..3` presses to the car, no releases, and mouse look to
  `cam_MouseMove` (`ActorInput.cpp:90-92`, `:348-349`, `:479-480`); `steer_Vehicle` is a no-op for a
  passenger (`ActorAnimation.cpp:317-318`).
- Seated clip: passengers play `xrr_leer_steering_idle_passenger` (from
  `xrRazom/gamedata/meshes/actors/modded_stalker_animations/xrr_leer_car_anims.omf`) when valid, else
  the driver's legs/torso idle (`play_seated_idle`, `ActorAnimation.cpp:290-308`).
- Exit: `detach_Vehicle` lists exit spots with `CCar::SeatExitPositions` (each door's exit point
  pushed `clearance` off the hull, or both box sides for a doorless car, sorted nearest the actor —
  `Car.cpp:1001-1040`), box-tests each and keeps the first that fits; a normal exit with none
  fitting is refused (`Actor.cpp:1614-1646`). Velocity = `SeatExitVelocity(seat)`: the passenger
  seat bone's point velocity, the driver's vanilla `ExitVelocity` (`Car.cpp:1042-1050`). An avatar or a
  downed player skips the box test and takes the nearest spot (`Actor.cpp:1627`, `:1658-1660`).
  A passenger leaves through `detach_Passenger`, a driver through `detach_Actor` (`Actor.cpp:1673-1676`).
- Teardown: `CCar::net_Destroy` and `CarExplode` eject passengers (`EjectPassengers`, `Car.cpp:991-999`,
  calls `:354`, `:2337`); `CCar::net_Relcase` drops a removed actor from the seat table
  (`:2559-2560`); `CActor::net_Relcase`'s raw detach takes the passenger branch for a passenger
  (`Actor_Network.cpp:809-817`); `CXrrPeerAvatar::net_Destroy` likewise
  (`player/xrr_peer_avatar.cpp:287-298`).
- Reattach on load: `CActor::on_requested_spawn` asks `xrr_saved_vehicle_seat` for the seat; if the
  attach fails (seat taken or missing, or the actor downed), it retries with seat −1 (driver, then
  nearest free passenger seat), and failing that rebuilds the character at `ExitPosition()`
  (`Actor.cpp:1795-1810`).
- Vanilla quirk kept: `attach_Actor` pushes onto `m_sits_transforms` on every attach and nothing pops
  it; only `[0]` is read (`Car.cpp:849`, glue `:602`). Passengers do not touch it.

### Co-op sync deltas
- `VEHICLE_SEAT` payload (`xrr_vehicle_seat_send`, `VS:1137-1150`): `u16 car`, `u64 occupant`
  (0 = vacant, `u64(-1)` = refused), `u8 seat` (0 = driver). Reliable; peer → host claim/exit, host
  → all edges, host → one connection for a deny or a join (`net/xrr_msg_table.h:220`).
- `s_wanted[netid]` holds `{car, seat}` (`SeatRef`, `VS:59-66`); the host checks occupancy per seat
  with `SeatOccupant` and refuses a seat the car lacks (`VS:1185-1199`); a peer edge forgets only
  that seat (`forget_seat`, `VS:147-154`); a peer ejects itself only for a refusal or a rival claim
  naming its own seat (`s_must_leave` car+seat, `VS:1216-1230`, `:1237-1250`); `reconcile` seats an
  avatar in the named seat (`VS:1116-1135`); join and departure carry the seat (`VS:1316-1321`).
- Driver-only (`SeatOf == 0`): the local driven car in `motion_tick` (`driven_car`, `VS:872`), the
  `VEHICLE_STATE` sender check (`VS:776`), `xrr_vehicle_sender_drives` (`VS:1106-1111`, also used by
  the gun handler), the authority hand-over in the attach/detach hooks (`VS:993`, `:1031`), the steer
  pose (`SeatOccupant(0)`, `VS:594`), `xrr_local_actor_mans` (gun authority, `CCar::Hit` push, crash
  forward), the gun peer sender (`sync/xrr_mounted_gun_sync.cpp:134`), `restore_seated_pose`'s steer
  clip (`xrr_peer_avatar.cpp:457-460`).
- Any seat: position-feed suppression and `XRR_MSTATE_SEATED`, push detection, the `PEER_PUSH` skip
  (all keyed on `Holder()` / `cast_car()`, see master ledger), the teleport exception for a held car
  (`local_actor_holds`, `sync/xrr_alife_teleport.cpp:34-40`), the host's refusal to teleport an
  occupied car (`HasOccupant`, `:187`), `play_back`'s parked skip (`!car->HasOccupant()`, `VS:543`),
  and `xrr_vehicle_held_by` (`VS:1344-1350`).
- `attach_Actor` changes the camera only for the local actor, so an avatar taking the wheel does not
  reset a local passenger's view; it sets `active_camera` if null (`Car.cpp:853-856`).

### Level change
- A car with several occupants is carried once, into one landing slot; every occupant's
  `LOAD_LEVEL` names that slot (`carried` list, `net/xrr_net_level_change.cpp:538-552`). A peer
  occupant's own hook moves its copy to its landing, which is that slot, so the move is idempotent.
- `xrr_patch_level_change_cars.script` needs no passenger case: `get_attached_vehicle` /
  `detach_vehicle` cover any seat.

### Seat persistence
- The engine save is unchanged: a passenger writes the car id to `m_holderID` as a driver does.
- Every save notes the local actor's passenger seat (`xrr_on_alife_save` →
  `xrr_vehicle_note_saved_seat`, `mirror/xrr_mirror_registry.cpp:557-562`; `VS:1056-1066`) on host
  and peers; `xrr_saved_vehicle_seat` answers from that note for the local actor in a session or
  while about to host (`VS:1073-1082`). A transition reloads the save it just made, so the note
  alone reseats a host or peer passenger there. `s_saved_seat` survives `xrr_vehicle_sync_reset`
  (`VS:83-85`, reset `:1352-1376`).
- Host sidecar: only the host writes the seat (`mgr->is_host() ? seat : 0`, `xrr_mirror_registry.cpp:562`)
  as a tagged trailer after the peer records: `u32 'SEAT'` (`0x54414553`), `u16 car`, `u8 seat`
  (`player/xrr_peer_db.cpp:254`, `:411-416`). A host passenger's save writes the sidecar even with no
  peer character (`:273`). The loader reads the trailer only if ≥7 bytes remain and the tag matches
  (`:734-740`); no version bump, so older loaders stop after `count` records.
- Host save load: the sidecar is read in `CALifeStorageManager::load` → `xrr_on_alife_ids_restored`
  → `xrr_level_on_alife_load`, before any client object spawns, and on a non-transition load the host
  (or a will-host menu load) replaces the note with the loaded seat (`net/xrr_net_level_change.cpp:819-827`).
- Peers rejoin standing (they have no sidecar).

## 3. Decisions worth keeping

- **Deliberate single-player change (exception to "never change SP behaviour").** Passenger mode is
  ungated: in solo, F-use or a scripted `attach_vehicle` on a driven car seats a passenger, and
  `ParseSeats` builds a seat table for every car. The exit spots (`SeatExitPositions` + box test per
  spot) and the seated clip set (unarmed partitioned steering set, Leer passenger clip) are ungated
  too. The design says "works in single-player too"; the seated-poses memory says "ungated, so it
  also applies in solo". The guide's Decisions section must record this as an intended exception.
- **Seat number in the sidecar, never the engine save**: the actor's client data is followed by the
  script binder's data in the same chunk, so a trailing seat byte cannot be detected safely and old
  builds would misread new saves.
- **Tagged trailer, not a sidecar version bump**: every loader stops after `count` records, and an
  older loader rejects a newer version's whole file.
- **A host passenger stays a passenger across transitions** (user requirement, memory note).
- **Seats found by bone name, override by key**: model userdata is out of DLTX reach.
- **`Owner()` keeps meaning the driver seat**: everything driver-specific (authority, gun, crash
  credit, handbrake) stays on the vanilla owner; passengers are a separate table.
- **Passenger glue in the car's visual update, not the passenger's update** (update order;
  interpolation once per frame).
- **No passenger weapons in this iteration** (design scope; ~3–5 days engine: hidden weapons,
  bullets hitting the own car, recoil on the wrong camera).
- **`animpoint_sit_normal_idle_1` rejected as the passenger clip**: authored for a bench, sits too
  high. (Now superseded by Leer's dedicated clip, which is the "dedicated seated clip" the design
  deferred.)

## 4. Open items / known gaps

| Item | Code confirms open? | In-game | Home |
|---|---|---|---|
| Two players claiming one seat at once | — | untested † | guide known gaps (test list) |
| Review fixes 243ba8c5d (non-local `attach_Actor` sets `active_camera` when null; RC-car owner hide local-only; attach event's passenger branch skips an actor already holding) | code present (`Car.cpp:845`, `:849-854`; `Actor_Events.cpp:331`) | untested † (memory) | guide † |
| Shooting from a seat, seat switching, moving a race loser to a free passenger seat | yes, none built | — | guide known gaps |
| Picking a seat by door | yes (`FreePassengerSeat` is nearest-bone, not door) | — | guide known gaps |
| `CActor::net_Relcase` raw branch keeps `m_holderID` (vanilla bug, SP-visible) | yes (`Actor_Network.cpp:809-817` sets `m_holder = NULL` only) | — | guide known gaps (engine) |
| Risks: seat heights/facing per model; camera clipping in the UAZ back seat and the BTR; replay jitter felt by a passenger; a car holding only passengers whose shell sleeps | not checkable statically | partly tested (UAZ back seat OK per memory) | guide known gaps |
| Test-gate items not recorded as run: kamaz_fura/zil_130 facing, car explodes with a passenger aboard, passenger disconnect / death, downed at a mounted gun, loading a save made seated while downed, third player takes the wheel | — | untested † | guide test list |
| Base Anomaly installs may still run the `animpoint_sit_normal` test build (memory) | n/a | — | memory only |

## 5. Contradictions (also in `contradictions.md`)

- **P1 passenger clip.** Doc §1 / status: the driver's steering idle stays for passengers. Code:
  `xrr_leer_steering_idle_passenger` from `xrr_leer_car_anims.omf`, driver idle only as fallback
  (`ActorAnimation.cpp:295`, `:298-308`; 9c8be60ac). Superseded.
- **P2 exit point.** Doc §2.2: exit through the door nearest the seat. Code: every door's exit point,
  pushed off the hull, sorted by distance from the actor, box-tested in turn; refused if none fits
  (`Car.cpp:1001-1040`, `Actor.cpp:1614-1646`; d306febb5). Built differently.
- **P3 seat-table builder.** Doc §2.1: `CCar::ParseDefinitions` builds the seat table. Code:
  `CCar::ParseSeats()`, called at the end of `CCar::Init` (`Car.cpp:884`, `:1222`). Naming only.
- **P4 passenger input.** Doc §2.4: a passenger forwards mouse look and the camera keys. Code also
  swallows every key release (`ActorInput.cpp:348-349`) and routes mouse look to `cam_MouseMove`
  rather than `OnMouseMove` (`:479-480`). Detail, consistent in spirit.

## 6. Drop list

- Status line, phases §4, test-gate list §5 as a plan (unrun items moved to §4 above).
- §1 OGF bone survey table — keep at most "most two-seat models have `seat_right`, UAZ and zaz_968
  also `seat_back`; kavz, laz, tr13, uaz_buhanka have none; kamaz_fura and zil_130 have a turned
  bone" as one line if the writer wants a model note (not code-checkable; from the design's OGF
  read).
- §1 animation findings (superseded by P1).
- §3.1 "`XRR_PROTOCOL_VERSION` is bumped" (protocol history).
- §3.2's pre-rename names (`local_holds`, `xrr_vehicle_sender_holds`, `occupant_of`,
  `seated_avatar`, `xrr_vehicle_carry`).
- §3.5 "To verify" list (answered by the As-built text).
- §6 risks moved to §4.
