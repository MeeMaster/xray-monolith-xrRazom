# Ledger: docs/designs/features/xrr_vehicle_sync.md

Package V, target `docs/guides/vehicle_sync.md` (new). Master ledger of the three: seating,
driving replay, damage, destruction, level change, join, teardown. Passenger-only facts are in
`xrr_vehicle_passengers.md`, gun facts in `xrr_mounted_gun_sync.md`; the guide cross-references
by section instead of repeating them.

Paths below: `VS` = `src/xrGame/xrRazom/sync/xrr_vehicle_sync.cpp`, engine files relative to
`src/xrGame/`.

## 1. Verdict

**FOLD → `guides/vehicle_sync.md`.** Built and merged (PR 93, 2991baf96; passengers PR 94,
b998cf834); every mechanism below is in the tree. Its join section (§1.2, §3.6) is superseded by
the world rows (1238a7dce); fold only the rows version (§5 C1). Its single-driver scope rule and
"passengers rejected" (§7) are superseded by the passengers feature. Nothing unbuilt remains as a
design, so not TRIM.

## 2. Facts to fold

### Overview / module
- One module, `sync/xrr_vehicle_sync.{h,cpp}`, owns car occupancy, motion and damage. Header
  comment states the model: every machine attaches its own actor through vanilla at once; the
  host's seats (`CCar::SeatOccupant`) are the truth; the machine whose actor drives simulates the
  car, the host simulates the undriven ones, every other copy is frozen and replays a stream.
  `VS` header `xrr_vehicle_sync.h:7-12`.
- Per-frame entry `xrr_vehicle_tick` runs seats first, then motion (`VS:1283-1289`), from
  `XrrNetManager::update` inside the `game_live` block after `dispatch_pending` and
  `drain_mirror_queues` (`net/xrr_net_manager.cpp:534`). Session-gated: returns with no session
  (`VS:1285`).
- Per-car state `VehicleNet` in `s_cars` (`VS:89-134`), created at the car's spawn
  (`xrr_vehicle_on_car_spawned`, `VS:951`) and erased at its destroy
  (`xrr_vehicle_on_car_destroyed`, `VS:1085`). A joiner may hold an entry for a car not spawned
  yet (pending, see Join).

### Engine hooks (bridge, `core/xrr_engine_bridge.h:417-433`)
- `CCar::net_Spawn` → `xrr_vehicle_on_car_spawned(this)` at the end, every car, session or not
  (`Car.cpp:307`; bridge comment `:425`). Function returns early with no session after resetting
  the entry (`VS:961-962`).
- `CCar::net_Destroy` → `xrr_vehicle_on_car_destroyed(ID())` first, before the driver/passenger
  eject (`Car.cpp:345`, eject `:349-354`), so the detach hook finds no spawned entry
  (`VS:1030` "Absent once the car's own destroy is under way"). It also forgets every pending seat
  for that car id (`forget_car`, `VS:1087`).
- `CCar::ApplyDamage`, `CCar::SWheel::ApplyDamage`, `CCar::SDoor::ApplyDamage` →
  `xrr_vehicle_on_car_damage` (`Car.cpp:787`, `CarWheels.cpp:164`, `CarDoors.cpp:715`). Host only,
  marks an existing spawned entry dirty, never creates one (`VS:1092-1098`).
- `CActor::on_vehicle_attached` (end) → `xrr_on_vehicle_attached(this, object, seat)`
  (`Actor.cpp:1590`); `CActor::detach_Vehicle` (end) → `xrr_on_vehicle_detached`, skipped for
  seat −1 (`Actor.cpp:1690`). Both filter to `cast_car()` (`VS:988`, `:1021`), so mounted
  stationary guns are untouched, and both return with no session (`VS:987`, `:1020`).
- `CCar::PhDataUpdate` skips `UpdatePower` and the stall check while
  `xrr_vehicle_is_kinematic(ID())` (`Car.cpp:2268-2273`): a replayed copy's frozen wheels would
  floor the rpm at `m_min_rpm` and auto-shift down.
- `xrr_is_peer_kinematic_prop` also answers true for a kinematic car (`sync/xrr_physics_sync.cpp:568-573`),
  which gates `CPHCollisionDamageReceiver::CollisionHit` (`PHCollisionDamageReceiver.cpp:55`): a
  replay copy takes no collision damage of its own.
- `CCar` accessors added for the module: `xrr_explode`, `xrr_engine_to_replay` /
  `xrr_engine_from_replay`, lights, wheels/doors/steering maps, `xrr_steer`, rpm share, gear get/set,
  `xrr_damage_apply` (`Car.h:683-709`; bodies `Car.cpp:1441-1488`).
- Cars stay out of the prop stream: `is_physics_prop` rejects anything that casts to `CEntity`
  (`sync/xrr_physics_sync.cpp:94-98`).

### Seating (occupancy)
- Optimistic attach: the local attach happens through vanilla untouched; the hook then reports it.
  A peer's own attach/detach sends `VEHICLE_SEAT(car, my_netid | 0, seat)` to the host; on the
  host any attach/detach (its own actor or an avatar it seated) broadcasts it
  (`xrr_on_vehicle_attached` `VS:1011-1014`, `xrr_on_vehicle_detached` `VS:1052-1053`). A peer
  never reports a remote avatar's edge (`VS:1012`).
- Host on a claim (`host_on_seat`, `VS:1168-1207`): ignores a claim naming anyone but the sender
  (`:1171`); a car absent but on the host's level (`car_on_this_level`, `VS:1152-1159`) parks the
  claim in `s_wanted` until it spawns (`:1179-1183`); absent / destroyed / seat > `PassengerSeatCount()`
  → refusal (`SEAT_REFUSED` = `u64(-1)`, `:1185-1190`, `refuse_seat` `:1162-1166`); seat held by
  someone else → unicast that holder's netid back, or a refusal when no netid resolves
  (`:1192-1199`); otherwise `s_wanted[netid] = {car, seat}` and `reconcile` seats the avatar now.
- Peer on an edge (`peer_on_seat`, `VS:1209-1233`): a refusal ejects the local actor only if it
  holds that car and seat, remembering it in `s_must_leave` for retries (`:1216-1222`); any other
  edge clears that seat's wants (`forget_seat`); a vacancy or an edge naming the local player is
  otherwise ignored, so a stale vacancy never ejects the local actor (`:1225-1226`); an edge naming
  another player for the seat the local actor holds ejects it (lost race, `:1229-1230`), then marks
  that player's avatar wanted there.
- `reconcile` (`VS:1116-1135`), every tick for every avatar in `dummies().netid_to_client()`
  (`seat_tick`, `VS:1264-1281`): a dead avatar wants nothing; a held seat that differs from the want
  is left (`unseat` → `CXrrPeerAvatar::leave_seat`); a free wanted seat is taken with
  `use_HolderEx(car, true, seat)` (forced: skips `EnterLocked`/door/`Use`, `Actor.cpp:1529-1537`).
  Absorbs avatar-after-edge ordering and failed entries (retried next tick). `seat_tick` early-outs
  when nothing is wanted, nothing seated and no pending eject (`VS:1266`).
- Peer retry of a lost seat: `leave_lost_car` (`VS:1237-1250`) runs first in `seat_tick` and
  ejects the local actor while `s_must_leave` or a remote want names its own car and seat; it
  clears `s_must_leave` once the actor is out of that seat.
- Second-entry refusal is vanilla on every machine once the seat is held: `CCar::attach_Actor`
  refuses when `Owner()` is set or the car destroyed (`Car.cpp:835`); the F-use event path checks
  `Engaged()` / free passenger seat (`Actor_Events.cpp:331`).
- Nothing seats NPCs: no NPC code path calls car attach (stalker `use_HolderEx` from Lua
  `attach_vehicle`, `script_game_object3.cpp:2343`, reaches stalker `attach_Holder`, which accepts
  only `CWeaponStatMgun` per the design; not re-opened here — `ai_stalker.cpp` not checked).
  Mirrors need no vehicle handling.
- A downed player cannot attach (scripted attach included): `if (m_xrr_wounded) return false;`
  (`Actor.cpp:1509`).

### Remote occupant visuals (the avatar)
- A remote avatar is never hidden: `attach_Actor` changes the camera only for `g_actor`, else just
  sets `active_camera` if null (`Car.cpp:853-856`); a car without `driver_place` hides the occupant
  only when it is `g_actor` (`Car.cpp:845`); `OnCameraChange` hides/shows only the local viewer
  (`CarCameras.cpp:98-101`). No `setVisible` call exists in `VS`.
- Driver glue is vanilla: `CCar::VisualUpdate` sets the owner's `XFORM` to the seat while the shell
  is enabled (`Car.cpp:600-603`); the driver's `UpdateEx` runs from `CActor::UpdateCL` only for a
  non-passenger (`Actor.cpp:1174-1176`).
- Receiver suppresses the avatar's position feed while seated: `apply_player_state` returns before
  the position block when `Holder()` or the sender's `XRR_MSTATE_SEATED` bit is set
  (`player/xrr_peer_avatar.cpp:189-192`); `UpdateCL` skips `make_Interpolation` and the body
  re-anchor while `Holder()` (`xrr_peer_avatar.cpp:254-267`); `PH_B_CrPr` is overridden to do
  nothing while `Holder()` (`xrr_peer_avatar.h:34`).
- Sender while seated in a car: `XRR_MSTATE_SEATED` (bit 30, `ai/xrr_ai_flags.h:28`) is set in
  `derive_player_mstate` (`player/xrr_player_sync.cpp:244-245`); push detection is skipped and
  `PLAYER_PHYS` is stripped (`xrr_player_sync.cpp:487-491`, `:533-534`). `PEER_PUSH` is ignored
  while the local actor holds anything (`net/xrr_rpc_player_sync.cpp:898`).
- Steer pose: on a steer-bit change a copy calls `steer_Vehicle(±1/0)` on the seat-0 occupant
  (`apply_flags`, `VS:592-598`); the attach hook zeros `applied_steer` because `use_HolderEx` just
  started the idle (`VS:1004-1005`). `CXrrPeerAvatar::restore_seated_pose` replays the seated idle
  and steer clip after a visual change (`xrr_peer_avatar.cpp:446-461`, called from `apply_equipped`
  `:472`).
- Script hooks: an avatar's attach/detach raises `_G.xrr_avatar_on_attach_vehicle` /
  `_G.xrr_avatar_on_detach_vehicle(avatar, car, seat)` on every machine (`raise_avatar_vehicle`,
  `VS:944-949`, `:1009`, `:1050`), forwarded as script callbacks `avatar_on_attach_vehicle` /
  `avatar_on_detach_vehicle` (`xrRazom/gamedata/scripts/xrr_callbacks.script:250-262`). The
  `actor_on_*_vehicle` callbacks fire for the local actor only.
- Mod use: `xrr_patch_oleh_misc_sounds.script` plays Oleh's car door clips 3D at the avatar from
  those callbacks (`play_door`, `on_game_start`), only when `vehicle_attach_sounds` is loaded.

### Driving: authority and replay
- Authority: on a peer every car is a replay copy except the one its local actor drives
  (seat 0); on the host only a car whose driver seat holds someone else (`Engaged()`) is
  (`motion_tick`, `VS:868-939`, branch `:917`). Authority follows the driver seat alone; passengers
  change nothing (`VS:992-993`, `:1031`).
- Freeze (`freeze`, `VS:387-431`): the scripted-freeze recipe — `Fix()` on every active element,
  `cbNCStatic` collide bit on, `BlockBreaking()` — applied only if no script froze it first
  (`we_froze`); records each part's transform in the chassis frame (`take_parts`, `VS:258-283`);
  hands the running engine to the replay (`xrr_engine_to_replay`, `Car.cpp:1443-1451`: exhausts off,
  `b_engine_on = false`) so fuel, stalls and drive forces stay inert on a copy.
- Playback (`play_back`, `VS:517-562`): samples the prop ring (`xrr_kin_sample` on the shared host
  clock; a peer without a valid clock holds the last snap) and applies a whole-shell
  `SetGlTransformDynamic`; `hold_parts` puts every other fixed part back at its recorded chassis
  pose (`VS:287-317`); the segment speed (clamped to 60 m/s, `clamp_speed` `VS:216-220`) is written
  onto the fixed bodies (`set_fixed_shell_vel`, `VS:231-243`); `turn_wheels` rotates front wheels
  toward the steer stop then rolls every wheel about its axle by `(up × v)/r` (`VS:340-378`);
  `InterpolateGlobalTransform` into `XFORM`. A parked copy with no occupant, zero speed, no wheel
  turning and an unchanged pose skips the apply so the shell can sleep (`VS:543-547`).
- Closed doors have no body and are skipped everywhere (`body_of`, `VS:224-228`); a door that
  breaks open after freeze is a free hinged body, since `hold_parts` only moves parts that were
  fixed at freeze (`VS:303`).
- Release (`release`, `VS:450-481`): undo the fixes and collide bit, unblock breaking on the host
  only (peers never split on their own), enable, set the carried-over velocity, take the stream's
  gear silently, and if the copy showed a running engine restart it with `xrr_engine_from_replay`
  (no starter crank, `Car.cpp:1453-1460`) at the stream's rpm. Called when the local actor takes
  the driver seat of a kinematic copy (`VS:995-999`) and when a missed take-over is noticed
  (`VS:926-935`).
- Hand-over, peer driver leaving: before the vacancy, on the same reliable channel, the peer
  freezes its copy and sends a final `VEHICLE_STATE` with `SETTLED | EDGE` and the engine state
  read before the freeze (`VS:1033-1045`). Host side: the avatar's detach runs `host_take_over`
  (`VS:485-515`): put the shell at the newest snap, derive the last segment speed, release, and
  stream the settle.
- Host on a peer's driver attach: freezes its copy where it stands until the driver's stream
  arrives (`VS:1003`).
- Crash damage on a peer-driven car: a peer's `CCar::Hit` is not applied locally
  (`Car.cpp:691-698`), but when the hitter is the car itself (collision strike) and the local actor
  drives it, `xrr_send_peer_destroyable_hit` forwards it as a `PEER_DESTROYABLE_HIT`
  (`sync/xrr_destroyable_sync.cpp:75-77`); the host applies it with the driver's avatar as attacker
  (`xrr_handle_peer_destroyable_hit`, `:140-159`). The hit's push stays local only on the driving
  machine (`Car.cpp:695-696`).

### Driving: the stream (`VEHICLE_STATE`)
- Row: `VEHICLE_STATE` in `// Vehicles` (`net/xrr_msg_table.h:221`), dispatched to
  `xrr_handle_vehicle_state(rd, sender, raw)` (`net/xrr_net_rpc.cpp:904`).
- Payload (`write_state`, `VS:633-644`): `u16 car`, `u32 stamp` (sender's `Device.dwTimeGlobal`),
  `u8 flags`, `vec3 pos` (f32×3), `quat_q16`, `u8 rpm` (share of `m_max_rpm` ×255), `u8 gear` —
  29 B payload.
- Flags (`VS:32-39`): `0x01` engine, `0x02` headlights, `0x04`/`0x08` steer left/right (only while
  occupied, `authority_flags` `VS:620-631`), `0x10` settled (a keep-alive or final pose, never an
  interval sample), `0x20` edge (sent and relayed reliably).
- Reliability (`send_state`, `VS:647-660`): unreliable normally; reliable when flagged edge. Peer
  sends to the host only; the host sends to all peers (`send_rpc_all` / `send_rpc_all_unreliable`).
- Rate (`stream`, `VS:664-720`; constants `VS:43-55`): occupied → every 33 ms (~30 Hz) while moving
  (>3 cm or quat dot < 0.9998 since last send) or while the gear changes or the rpm moves ≥6/255,
  else a settled keep-alive every 500 ms. Unoccupied (host only) → streamed while it moved within
  the last 3 s (motion checked at 10 Hz housekeeping, plus 10 cm creep since the last send), then 3
  final settled poses 500 ms apart, then silent. An engine or lights change goes out at once as an
  edge.
- Who streams: the host for its own driven car and every unoccupied car, only with active peers and
  outside the transition settle (`may_send`, `VS:873-874`); a peer only for the car it drives.
- Host on receipt (`VS:770-784`): accepts only from the player whose avatar holds that car's driver
  seat (a lost entry race's stream ends here); maps the driver's stamp onto the host clock per car
  (`driver_clock`), patches the stamp in the relayed copy in place (`relay_state`, `VS:741-750`,
  offset `STATE_STAMP_OFFSET`), relays raw (reliable for edges, else
  `relay_player_state_to_all_except`), and feeds its own ring.
- Peer on receipt (`VS:786-795`): drops a non-edge state that waited >1000 ms in the queue
  (`xrr_msg_queue_wait_ms`, `VS:765`); ignores the car it drives (`VS:768`); only an edge opens an
  entry for a car not spawned yet (`VS:789-794`).
- Ordering (`take_state`, `VS:724-739`): every state enters the ring; flags/rpm/gear are taken only
  from a stamp newer than the last one taken (stream and reliable edges are unordered); the first
  word a copy hears changes no gear (no click).
- Copy-side effects (`apply_flags`, `VS:564-599`): engine flag starts/stops `SCarSound` directly;
  headlights via `xrr_set_lights`; rpm written into `m_current_rpm` every frame (engine pitch);
  a gear change plays `TransmissionSwitch` (not `Transmission`, which flares rpm); steer change
  turns the copy's steer joints (`xrr_steer`) and the driver avatar's clip.
- A destroyed copy only gets its replayed engine sound stopped (`silence`, `VS:602-607`, `:898-902`),
  since `CarExplode` stops only an engine `b_engine_on` says runs.
- No velocities on the wire; playback derives speed from the ring. Doors and exhaust particles are
  not replicated on copies. A drone or `remote_control` car rides the same stream as a pose only
  (no code path special-cases them).

### Damage and destruction
- Health lives on the host. A hit on a peer's copy returns at the top of `CCar::Hit` before
  `WheelHit`/`DoorHit` and the condition/kill path (`Car.cpp:689-698`): `xrr_send_peer_destroyable_hit`
  answers "handled" for every hit in a peer session and forwards only the local actor's own hits (or
  its driven car's crash strike) as `PEER_DESTROYABLE_HIT` (`sync/xrr_destroyable_sync.cpp:65-87`).
  This also drops the peer's before-hit callbacks and its local collision-damage strikes.
- Damage levels: the host marks a car dirty on any car/wheel/door `ApplyDamage`; the tick sends one
  `VEHICLE_DAMAGE` per dirty car when it may send, and clears the mark without sending for a dead or
  exploded car or with no active peers (`VS:904-915`). A car coming online on the host is marked
  dirty too, since its own `RestoreEffect` ran before the entry existed (`VS:963-970`).
- `VEHICLE_DAMAGE` (`net/xrr_msg_table.h:222`; writer `xrr_vehicle_damage_send`, `VS:800-817`):
  `u16 car`, `f32 health`, `u8 n` + `f32` per wheel (`m_wheels_map` order), `u8 n` + `f32` per door
  (`m_doors` order). Reliable; edges go to world-subscribed peers (`send_rpc_world`), a join copy
  unicast. It is in the world family that a world-subscribed peer receives (`is_world_family`,
  `net/xrr_net_rpc.cpp:281`).
- Peer apply (`apply_damage` `VS:819-828`, `CCar::xrr_damage_apply` `Car.cpp:1464-1488`): sets the
  healths and runs `HitEffect` on car, wheels and doors (only levels newly reached play; never
  `RestoreEffect`). A zero health, a dead or destroyed car is skipped (death is
  `EXPLOSIVE_EXPLODE`'s; zero would run scripts' destroyed-car paths). A part-count mismatch applies
  the car's health only, logged once per session (`s_damage_mismatch_logged`). A message for a car
  not spawned yet waits in its entry and is applied at spawn (`VS:854-864`, `:974-980`). Peers
  never send it (`VS:846`).
- The level-2 fuse is host-only: `CCar::ApplyDamage` arms `CDelayedActionFuse` only when
  `!xrr_is_peer_session()` (`Car.cpp:794-798`); the peer's copy dies only by the host's explode edge.
- Death: `xrr_on_explosive_exploded` accepts `CCar` beside explosive items, records the id for late
  joiners and sends `EXPLOSIVE_EXPLODE` to world-subscribed peers (`sync/xrr_destroyable_sync.cpp:105-128`).
  The peer replays inside the peer-explosion flag: `CCar::xrr_explode()` (`CarExplode`: gun off,
  lights off, driver and passenger eject, `CPHDestroyable::Destroy`) then the synchronous force
  explode, so the queued explode event of `CarExplode` meets `flExploding` instead of landing as an
  unflagged blast (`replay_explosion`, `xrr_destroyable_sync.cpp:50-63`; `Car.cpp:2318-2341`). Frag
  hits are not sent from a peer explosion (`Explosive.cpp:417`).
- Peer debris and hull: `CPHDestroyable::Destroy` spawns no debris on a peer and, when debris
  visuals exist, drops the hull with `PhysicallyRemoveSelf` (`PHDestroyable.cpp:153-162`). The
  wreck debris is host-minted and reaches peers on `WORLD_OBJECT_SPAWN` (`net/xrr_msg_table.h:177`:
  "a world object the rows don't carry (debris, unsaved)").
- Car removal: the host's destroy of a world-object-class SE sends `WORLD_OBJECT_REMOVE`
  (`xrr_on_world_object_destroy`, `sync/xrr_world_objects.cpp:282-302`); `CSE_ALifeCar` passes
  `xrr_is_world_object_se` (PH skeleton, not item/creature/heli, `:37-46`). A host offline switch of
  a rows-carried car sends nothing (`:323-325`). A peer's copy removes itself when its replayed
  explosion ends, so a later remove finds nothing (expected).
- Join during an explosion: `JOIN_DESTROYED_OBJECTS` replays a car's explosion rather than hiding
  it (`xrr_handle_join_destroyed_objects`, `xrr_destroyable_sync.cpp:252-273`; intact test
  `!b_exploded`, `:246`).

### Join / late join
- Car existence, pose, bones, doors, wheels, health and binder data reach a joiner in the world
  rows: every saveable parentless object is a row (`xrr_rows_carry_root`, `sync/xrr_world_rows.cpp:612-616`),
  and an online object is first refreshed with vanilla's save step (`net_Save` → `CSE::load`,
  `refresh_for_row` `:199-231`), carrying `CSE_ALifeCar` door/wheel states and health; the host's
  own CSE is restored afterwards (`LoadTouched::put`, `:174-193`). Applies to all.spawn and
  runtime-created cars alike: the root filter skips only the actor, creatures, squads and break
  debris (`filter_root`, `:122-129`), and `CSE_ALifeCar` is `CSE_ALifeDynamicObjectVisual` +
  `CSE_PHSkeleton`, no creature (`src/xrServerEntities/xrServer_Objects_ALife.h:548`).
- Phase B join send `xrr_vehicle_send_join(conn)` (`player/xrr_player_manager.cpp:114`, after
  player items, before destroyed objects): per spawned, non-destroyed car a reliable
  `VEHICLE_STATE` with `SETTLED | EDGE` (pose, engine/lights/steer, rpm, gear; a kinematic copy's
  wire state, else its own) and, if alive, a unicast `VEHICLE_DAMAGE`; then one `VEHICLE_SEAT` for
  the host actor's seat and one per seated avatar (`VS:1293-1333`). The joiner seats each avatar via
  `reconcile` once it spawns.
- Joiner-side pending entries: a state edge or damage for an unspawned car opens an entry that the
  car's spawn adopts if heard within 10 s (`PENDING_MS`), else it is dropped, so a recycled id never
  inherits it (`VS:886-894`, `:951-959`).
- A spawned copy on a peer is frozen at once and takes pending damage (`VS:971-981`).

### Level change while seated
- The host computes landings before the first `LOAD_LEVEL` (`XrrNetManager::on_host_level_change`,
  `net/xrr_net_level_change.cpp:527-575`): cars take side slots 4.5 m apart, alternating sides
  (±4.5, ±9 …) abreast of the changer exit; walkers keep the middle fan. The host's own car first,
  then each seated peer's. One slot per car however many sit in it; each occupant's `LOAD_LEVEL`
  names that slot (`carry` lambda, `xrr_vehicle_held_by` `VS:1344-1350`).
- Each carried car moves through `xrr_alife_teleport_host` → `ALIFE_TELEPORT` to every peer,
  joining ones included (`sync/xrr_alife_teleport.cpp:72-112`). `engine_move` shifts a car's saved
  bones with its origin so doors and wheels restore with their damage (`shift_saved_pose`,
  `:44-70`).
- The host still lands at the exit; `xrr_alife_teleport_keep_holder` makes the engine's holder stamp
  in `change_level` keep the car at its slot (`xrr_on_level_change_holder`, `xrr_alife_teleport.cpp:154-169`,
  called from `alife_update_manager.cpp:245`); the forced holder reattach reseats the host wherever
  the car spawns. In a session without the keep flag the stamp shifts saved bones; with no session
  the stamp is vanilla.
- Peer inside its own `_g` change hook (`xrr_set_level_change_hook_active`, `alife_update_manager.cpp:174-176`):
  fixture moves are dropped, except the car the local actor sits in during a host-directed
  transition, which it moves itself (`xrr_alife_teleport_routed`, `xrr_alife_teleport.cpp:130-142`).
  An incoming host move never touches the car the local actor sits in (`peer_apply`, `:196-205`).
- A peer's request to teleport an occupied car is refused by the host (`host_on_request`,
  `xrr_alife_teleport.cpp:183-192`, any seat via `HasOccupant`).
- A host waiting on a loading peer refuses the change before the Lua hook runs
  (`xrr_level_change_refused`, `alife_update_manager.cpp:165-166`).
- After the load each driver reattaches through the actor's saved `m_holderID`
  (`CActor::on_requested_spawn`, `Actor.cpp:1795-1810`); a host claim on a car not yet online on its
  level is parked until the car spawns (`host_on_seat`, `VS:1179-1183`).
- The level transition resets the module (`clear_level_sync_state`, `net/xrr_net_level_change.cpp:159`);
  so does session end (`net/xrr_net_manager.cpp:1541`). `xrr_vehicle_sync_reset` (`VS:1352-1376`)
  releases every kinematic copy (so a solo game goes on with live cars), clears wants and pending
  entries, keeps `s_saved_seat`.
- GAMMA eject mods: `xrr_patch_level_change_cars.script` wraps
  `_G.CALifeUpdateManager__on_before_change_level` when Darkasleif's Cars Fixes
  (`levelchangecars`) or YACS (`ish_campfire_saving`) is loaded: in a session every machine leaves its
  car (the host also its avatars) before the transition, ahead of the host's carry, so no car is
  carried there.

### Saves
- The engine save is unchanged: the actor saves `m_holderID` and reattaches on load
  (`Actor_Network.cpp:580`, `:690-693`; `Actor.cpp:1795`). A host saved in a car loads seated; a
  joiner sees it through the join seat send. Peers' world saves are their own (rows), not a car
  authority.
- Passenger seat persistence: see `xrr_vehicle_passengers.md` ledger.

### Teardown and departures
- Host peer departure: `xrr_vehicle_on_peer_departed` drops the player's wants and unseats its
  avatar before `xrr_proxy_release` (`net/xrr_net_manager.cpp:301-303`; `VS:1335-1342`), so the
  detach hook broadcasts the vacancy; the car then falls to host authority via `host_take_over`.
- `CXrrPeerAvatar::net_Destroy` detaches its holder first (passenger → `detach_Passenger`, driver →
  `detach_Actor`), closing the dangling-`Owner()` path vanilla `CActor::net_Destroy` leaves
  (`player/xrr_peer_avatar.cpp:287-298`).
- `CXrrPeerAvatar::Die` leaves the seat first, as `CActor::Die` would (`xrr_peer_avatar.cpp:1004-1011`).
- `leave_seat()` is plain `use_HolderEx(nullptr, true)` (`xrr_peer_avatar.cpp:300-303`);
  `detach_Vehicle` skips the box-fit test for an avatar or a downed player, so the exit always
  completes (`Actor.cpp:1627`).
- `CActor::net_Relcase` on the held car runs the full `use_HolderEx(nullptr, true)` in a session
  before vanilla's raw detach (`Actor_Network.cpp:806-808`), giving the detach edge and
  `CreateCharacter`. `CCar::net_Relcase` drops a removed occupant (passenger seats and `Owner()`,
  `Car.cpp:2552-2562`).
- A car destroyed under occupants ejects them (`net_Destroy` `Car.cpp:347-354`, `CarExplode`
  `:2330-2337`).

## 3. Decisions worth keeping

- **Driver's machine simulates the car.** Host simulation with input forwarding would put ≥100 ms
  on steering; the avatar is already peer-simulated, and a driven car extends the driver's body.
  Also vanilla MP's shape.
- **Optimistic attach + host echo, no seat registry or grant.** A deferred attach behind a host
  grant needs a hook inside `attach_Vehicle`'s condition, a re-entry flag, a request timeout and a
  "granted but local attach failed" path, plus an RTT before sitting — all to close a race the
  optimistic attach closes with one self-eject. The host's `CCar` seats are the truth.
- **Seat avatars with vanilla `use_HolderEx(car, true, seat)`**, not a hand-rolled seat pose: it
  buys the seat-bone glue, steering clips, eject-on-explode and the `Owner()`/`Engaged()` lock.
- **Own messages, not `CCar::net_Export` / `UPDATE_Write`.** Those are empty stubs, no `M_UPDATE`
  pump runs between our machines, and payload layout in `Car.cpp` breaks writer/reader symmetry.
  `xrr_heli_sync` and `xrr_mounted_gun_sync` made the same call.
- **Copies are frozen and replayed, never co-simulated.** Symmetric ODE is non-convergent
  (`docs/journeys/physics_push_sync_journey.md`). Rejected freezes: the prop path's
  `set_State(enabled=false)` deactivates the shell and stops the seat glue; `CPHShell::SetTransform`
  collapses every element onto one matrix.
- **Wheels are turned by pose on a frozen copy, steer before roll**: one integrated steer+roll rate
  tilts the axle off the steer axis for good (`VS:338-339`).
- **A frozen copy blocks breaking**: joint feedback scales with the pinned mass and would shed parts
  the driver's car keeps (`VS:409-410`).
- **No velocities on the wire**: speed comes from the ring, as for props.
- **Health host-authoritative; the fuse host-only; peers apply levels with `HitEffect`, never
  `RestoreEffect`** (it replays every level's particles). Gated on `!xrr_is_peer_session()`, not
  `xrr_is_host()`: `xrr_is_host()` is `!mgr || mgr->is_host()` (`mirror/xrr_mirror_registry.cpp:442-446`),
  false in single-player once the manager exists (`m_is_host{ false }`, `net/xrr_net_manager.h:242`).
  The bridge comment "Also true when no session is active" (`core/xrr_engine_bridge.h:438`) is
  wrong in that case (C9).
- **Zero health never applied from `VEHICLE_DAMAGE`**: death belongs to the explode edge.
- **`DESTROYABLE_DESTROY` is not reused for cars**: its handler accepts only destroyable physics
  objects, breakables and lamps. (Not re-checked line by line; the car path is `EXPLOSIVE_EXPLODE`.)
- **Doors not replicated**: the forced attach bypasses `Use`; they are cosmetic.
- **Fuel not replicated**: the engine never saves it (`m_fuel = m_fuel_tank` at every load of the
  definition, `Car.cpp:1207`), so a peer driver's burn has nothing to write back to.
- **Driver-local view state stays local**: `SVisualCamera` turret bones, scope/zoom, `viewport_near`.

## 4. Open items / known gaps

| Item | Code confirms open? | In-game | Home |
|---|---|---|---|
| Fuel not replicated or persisted | yes (no fuel on any vehicle wire; `Car.cpp:1207`) | — | guide known gaps |
| Repair not covered: a script raising health fires no `ApplyDamage`; copies never un-apply a level (neither does vanilla) | yes (`xrr_damage_apply` is `HitEffect` only) | — | guide known gaps |
| A peer that plays on solo after a session holds level-2 copies with no fuse until the next hit | yes (fuse gate `Car.cpp:795`) | untested | guide known gaps |
| Joiner never receives host wreck debris (rows exclude debris `xrr_world_rows.cpp:127`; `WORLD_OBJECT_SPAWN` fires on the host's online edge only) | likely; no join walk found in `xrr_world_objects.cpp` — W1 package should confirm | untested | guide known gaps (cross-ref world_sync_objects) |
| `remote_control` and drone cars: no special handling, rules are paper; no config in repo uses them | yes | untested | guide known gaps |
| Frozen-copy physics: wheels may sit a few cm in the ground (gravity off), a 1e8-mass copy with written speed may shove host NPCs hard | nothing changed | untested (design §6 Q2) | guide known gaps |
| Breaking parts: joiner never receives an unsaved split copy; an all.spawn source reaches it with the part attached | not checked here (split code is physics/W1) | untested | guide known gaps, cross-ref |
| Unrun cases: multiple peers, entry race (two claims at once), death while seated, late join mid-explosion, mid-game `TeleportObject` of a car, Anomalous Stash peer request | — | untested † | guide known gaps (test list) |
| Car gun step 2e and Phase 3 damage: design says "not yet run", memory says "Phases 0–3 … tested OK" | — | unclear, ask user | memory |
| Review fixes untested in-game: c70db1dd6 (local push on a peer-driven car, `Car.cpp:695`), 9267c713a (block breaking on split parts), a30d2653b (`xrr_alife_teleport_heal`) | code present | untested † | guide † markers |
| GAMMA eject-mod policy (`xrr_patch_level_change_cars`): no car carried on GAMMA | code present | untested † | guide known gaps |
| After a carry, the local actor's exit refused until the car moves (box test at the stale spot) — accepted by user | possibly changed by d306febb5 (`SeatExitPositions` multi-spot test, `Car.cpp:1001-1040`); not verifiable statically | untested since | memory, flag for re-test |
| Bones-thread race on an active car weapon | see mounted-gun ledger | — | — |
| GAMMA triage of Darkasleif's Cars Fixes / Vehicles in Darkscape (fuel items, repair, trunks) not done | yes: `docs/gamma/SUPPORT_STATUS.md:114`, `:127`, `:498` still say vehicles have no co-op support / no replication at all (stale, see O5) | — | package G (SUPPORT_STATUS) + memory |
| Explosive barrels show no pre-blast burn on peers (explosive domain gap) | not checked | — | not vehicle; drop or hand to W1 |

## 5. Contradictions (also in `contradictions.md`)

- **C1 join path.** Doc §1.2/§3.6: all.spawn cars are never sent; runtime cars ride
  `JOIN_WORLD_SEED` (`xrr_is_static_world_seed_se`); `WORLD_OBJECT_SPAWN` links all.spawn copies; a
  host-moved all.spawn car joins at its stale pose; the seed join walk runs `net_Save` per car and a
  later re-online respawns the host's car at the join-time pose. Code: `JOIN_WORLD_SEED` is gone
  (1238a7dce, now `WORLD_ROWS`, `xrr_msg_table.h:52`); every saveable car rides the rows refreshed
  live, all.spawn included, and the host's CSE is restored (`xrr_world_rows.cpp:174-231`, `:612`).
  Superseded; write only the rows version.
- **C2 re-show.** Doc §3.2 step 5 / §3.3: observers call `avatar->setVisible(TRUE)` after the forced
  attach; `CActorMP::process_packet` re-asserts it. Code: no `setVisible` in `VS`; the avatar is never
  hidden because `attach_Actor` / `OnCameraChange` touch only `g_actor` (`Car.cpp:845`, `:853-856`,
  `CarCameras.cpp:101`). Built differently.
- **C3 damage reach.** Doc §3.5/§4: `VEHICLE_DAMAGE` host→all. Code: `send_rpc_world`
  (world-subscribed peers), world family (`VS:814`, `xrr_net_rpc.cpp:281`). Changed by 1238a7dce.
- **C4 scope.** Doc status + §7: single driver only, passenger seats rejected as an engine feature.
  Code: passenger seats built (`CCar::m_seats`, `VEHICLE_SEAT` seat byte). Superseded by
  `xrr_vehicle_passengers.md`.
- **C5 vanilla teardown facts now patched.** Doc §2: `CCar::net_Relcase` never clears `m_owner`;
  `CActor::net_Relcase` does a raw `detach_Actor()` only. Code: `CCar::net_Relcase` clears `Owner()`
  and passengers (`Car.cpp:2559-2561`, ungated); `CActor::net_Relcase` runs `use_HolderEx(nullptr,
  true)` first in a session (`Actor_Network.cpp:806-808`). Doc describes pre-edit vanilla; guide
  must describe the edited code.
- **C6 avatar exit can fail.** Doc §3.2 step 5 / §6 Q2: `detach_Vehicle`'s silent failure (box test)
  is absorbed by retry; an avatar beside a frozen copy may fail `ActivateBoxDynamic` repeatedly.
  Code: the box test is skipped for avatars and downed players (`Actor.cpp:1627`), and a local
  exit tries every door spot (`SeatExitPositions`). Only the local actor's own exit can still be
  refused; a forced eject after a lost race or refusal is retried each tick by `leave_lost_car`.
- **C7 contact damage.** Doc §3.7: "velocities are streamed so contact damage is honest … decide
  from testing". Doc §3.4 and code: no velocities on the wire (`write_state`, `VS:633-644`); a copy's
  own collision damage is suppressed (`xrr_is_peer_kinematic_prop`, `PHCollisionDamageReceiver.cpp:55`).
  Internal contradiction; the code follows §3.1/§3.4. Damage the frozen copy deals *to others*
  through contact was not traced.
- **C8 seated idle.** Doc §2: actor plays `<type>_steering_idle_*`. Code: the partitioned
  `steering_legs_idle` / `steering_torso_idle` / `_ls` / `_rs` set, passengers Leer's clip
  (`ActorAnimation.cpp:288-303`; 9c8be60ac). Superseded (car-seated-poses work).
- **C9 bridge comment (code vs code, not the doc).** The design (§3.5) says `xrr_is_host()` is false
  in single-player once the manager exists; the code agrees (`xrr_mirror_registry.cpp:445`,
  `xrr_net_manager.h:242`). The bridge declaration comment says "Also true when no session is
  active" (`xrr_engine_bridge.h:438`), true only with no manager. Comment defect; report, don't fix.
- Line numbers throughout the doc (`Car.cpp:631-645`, `PHCollisionDamageReceiver.cpp:60`,
  `xrr_patch_peer_world_init.script:19`, …) have drifted; drop them, use the anchors above.

## 6. Drop list

- Status block: rev 1–4 history, gate pass/fail chronology, protocol 123/124 numbers.
- §1.1 upstream car rework recap (GhenTuong series, `CarDrone`, Lua API) — engine background, not
  sync mechanism; at most one line that drone/`remote_control`/visual camera are driver-local and
  unused by any config. Could go to an engine doc if wanted, not this guide.
- §1.2 "what already touches cars" before Phase 0, and the pre-Phase-0 "not replicated" list.
- §1.3 symptoms table.
- §2's vanilla walk-through except the facts folded above (glue needs an enabled shell; `bForce`
  skips door validation; input pass-through on the driver's machine only; handbrake held while
  empty). The `GEG_PLAYER_ATTACH_HOLDER` MP broadcast explanation (why we don't ride it) can stay as
  one decision line if the writer wants it.
- §3.3 "re-show the avatar" bullet (C2), the `remote_control` paper rule.
- §3.7 "host-side contact damage … decide from testing" (C7).
- §4 message plan as a plan (the wire facts are in §2 above); "new rows need no bump".
- §5 phasing and gates G0–G7 (history; unrun cases are in §4 open items).
- §6 Q1, Q3 (fixed as its own gap change), Q4, Q5 as questions (open parts moved to §4).
- §7 alternatives already captured in Decisions; the passenger-seats rejection (C4).
