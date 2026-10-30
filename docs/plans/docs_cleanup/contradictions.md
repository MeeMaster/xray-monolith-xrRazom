# Docs cleanup: contradictions

Doc-says / code-does pairs found in phase 1. Each row names its source; detail is in that source's
ledger. "Resolution" says what the fold writes, or that the user must decide.

## Package V (vehicles)

### docs/designs/features/xrr_vehicle_sync.md

| # | Doc says | Code does | Resolution |
|---|---|---|---|
| C1 | §1.2/§3.6: all.spawn cars never sent; runtime cars ride `JOIN_WORLD_SEED`; the seed join walk refreshes cars with `net_Save`, so a later re-online respawns the host's car at the join-time pose | `JOIN_WORLD_SEED` is gone (1238a7dce → `WORLD_ROWS`, `net/xrr_msg_table.h:52`); every saveable car is a row, refreshed live (`sync/xrr_world_rows.cpp:199-231`, `:612-616`); the host's CSE is restored (`LoadTouched::put`, `:174-193`) | superseded; fold the rows version |
| C2 | §3.2/§3.3: observers call `avatar->setVisible(TRUE)` after the forced attach | no `setVisible` in `sync/xrr_vehicle_sync.cpp`; `attach_Actor` / `OnCameraChange` hide only `g_actor` (`Car.cpp:845`, `:853-856`, `CarCameras.cpp:101`) | built differently; fold the code |
| C3 | §3.5/§4: `VEHICLE_DAMAGE` host→all | `send_rpc_world` to world-subscribed peers; in `is_world_family` (`xrr_vehicle_sync.cpp:814`, `net/xrr_net_rpc.cpp:281`) | changed by 1238a7dce; fold the code |
| C4 | status + §7: single driver only, passengers rejected | passenger seats built (`CCar::m_seats`, `VEHICLE_SEAT` seat byte) | superseded by the passengers design |
| C5 | §2: `CCar::net_Relcase` never clears `m_owner`; `CActor::net_Relcase` only raw-detaches | `CCar::net_Relcase` clears passengers and `Owner()` (`Car.cpp:2559-2561`); `CActor::net_Relcase` runs `use_HolderEx(nullptr, true)` first in a session (`Actor_Network.cpp:806-808`) | doc is pre-edit vanilla; fold the code |
| C6 | §3.2/§6 Q2: an avatar's exit can fail the box test and is retried | box test skipped for avatars and downed players (`Actor.cpp:1627`); local exit tries every door spot | fold the code |
| C7 | §3.7: "velocities are streamed so contact damage is honest" | §3.4 and code: no velocities on the wire (`xrr_vehicle_sync.cpp:633-644`); a copy's own collision damage suppressed (`PHCollisionDamageReceiver.cpp:55`) | internal doc contradiction; fold the code |
| C8 | §2: the seated actor plays `<type>_steering_idle_*` | partitioned unarmed set + Leer passenger clip (`ActorAnimation.cpp:288-308`, 9c8be60ac) | superseded; fold the code |
| C9 | (code vs code) design §3.5 says `xrr_is_host()` is false in single-player once the manager exists | code agrees (`mirror/xrr_mirror_registry.cpp:442-446`, `m_is_host{ false }` `net/xrr_net_manager.h:242`); the bridge comment "Also true when no session is active" (`core/xrr_engine_bridge.h:438`) is true only with no manager | **code-comment defect, report to the user; not fixed in this pass** |

### docs/designs/features/xrr_vehicle_passengers.md

| # | Doc says | Code does | Resolution |
|---|---|---|---|
| P1 | §1/status: passengers keep the driver's steering idle | `xrr_leer_steering_idle_passenger` from `xrr_leer_car_anims.omf`, driver idle as fallback (`ActorAnimation.cpp:295-308`) | superseded (9c8be60ac); fold the code |
| P2 | §2.2: exit through the door nearest the seat | every door's exit point, pushed off the hull, sorted by distance, box-tested; refused if none fits (`Car.cpp:1001-1040`, `Actor.cpp:1614-1646`) | built differently (d306febb5); fold the code |
| P3 | §2.1: `CCar::ParseDefinitions` builds the seat table | `CCar::ParseSeats()` from `CCar::Init` (`Car.cpp:884`, `:1222`) | naming; fold the code |
| P4 | §2.4: passenger forwards mouse look + camera keys | also swallows all key releases; mouse look → `cam_MouseMove` (`ActorInput.cpp:348-349`, `:479-480`) | detail; fold the code |

### docs/designs/features/xrr_mounted_gun_sync.md

| # | Doc says | Code does | Resolution |
|---|---|---|---|
| M1 | §2/§3: host → peers only | also peer driver → host → relay (`sync/xrr_mounted_gun_sync.cpp:123-140`, `:164-178`) | doc's §7 notes it; fold the code |
| M2 | §4.1: `xrr_mounted_gun_peer_tick()` ceases stale fire | that is `xrr_mounted_gun_replay_tick` (both sides, `net/xrr_net_manager.cpp:535`); `peer_tick` is the driver's sender | fold the code |
| M3 | §4.2: `OnShot` `send_hit` false on a peer unless the local actor mans | `xrr_car_gun_authority` + shooter `CCar::Initiator()` (`CarWeapon.cpp:244-245`, `xrr_mounted_gun_sync.cpp:77-88`) | fold the code |
| M4 | §4.2: "mans" = local actor's `Holder()` is the holder | also driver seat for a car (`xrr_mounted_gun_sync.cpp:73`) | fold the code |
| M5 | status: G1, G5, level-change half of G6 passed on GAMMA 2026-10-02 | memory `project-mounted-gun-sync.md`: "in-game verification of the replication not recorded" | **user must decide** (in-game record) |

### Memory notes (project-vehicle-sync, project-mounted-gun-sync, project-car-seated-poses)

| # | Note says | Code / other record | Resolution |
|---|---|---|---|
| N1 | vehicle-sync: 24681b634 `leave_seat()` raw-detach fallback, untested | no fallback; `leave_seat` = `use_HolderEx(nullptr, true)`, box test skipped for avatars (`player/xrr_peer_avatar.cpp:300-303`, `Actor.cpp:1627`) | stale memory line; fix in phase 3 |
| N2 | vehicle-sync: "Phases 0–3 + level-change carry tested OK" | design rev 4: 2e (car gun), Phase 3, level change "not yet run" | **user must decide** which record holds, and whether 2e was tested |
| N3 | = M5 | | **user** |
| N4 | vehicle-sync: design path, passengers "in progress" | both merged, designs folded by this pass | repoint in phase 3 |

### Outside claims checked for package V

| # | Doc says | Code does | Resolution |
|---|---|---|---|
| O1 | `docs/mt/upstream/known_defects.md:67`, row X13, under "Still holds → xrRazom": "A mounted gun is not replicated … **Proposed, not implemented**" | implemented: `sync/xrr_mounted_gun_sync.cpp`, `MOUNTED_GUN_STATE` (`net/xrr_msg_table.h:217`), hooks `Car.cpp:242`, `:344`, `CarWeapon.cpp:244` (eb74ec4c1, extended by bc5fcf810) | **false**: X13 should move under "Fixed since recorded" (heading at `known_defects.md:69`) pointing at the vehicle guide; package T owns that file, so hand it the edit |
| O2 | `docs/engine/threads-timing.md:224`: `xrr_vehicle_is_kinematic` (`CCar::PhDataUpdate`) and `xrr_is_peer_kinematic_prop` (`CPHCollisionDamageReceiver::CollisionHit`) run on `GameThread` physics and read the car table | `Car.cpp:2269`, `PHCollisionDamageReceiver.cpp:55`, `sync/xrr_physics_sync.cpp:572`; `s_cars` is written only from main-thread `FrameMove` paths (handlers, `net_Spawn`/`net_Destroy`, the tick), which the frame join separates from `seqFrameMT` | consistent |
| O3 | `docs/engine/threads-timing.md:446`: handlers use `xrr_msg_queue_wait_ms()` to drop stale input (`xrr_vehicle_sync.cpp`, `xrr_mounted_gun_sync.cpp`) | `xrr_vehicle_sync.cpp:765` (non-edge state > 1000 ms), `xrr_mounted_gun_sync.cpp:150` (whole snapshot > 1000 ms) | consistent |
| O5 | `docs/gamma/SUPPORT_STATUS.md:114` (Darkasleif's Cars Fixes), `:127` (Vehicles in Darkscape), `:498` (Vehicles Edits): vehicles have no co-op support; no vehicle state replication exists | seating, driving, damage, destruction, the car gun and the level-change carry are built (`sync/xrr_vehicle_sync.cpp`, `sync/xrr_mounted_gun_sync.cpp`); `xrr_patch_level_change_cars.script` handles the Cars Fixes / YACS eject | **stale**; package G owns the file. The per-mod triage (fuel, repair, trunks) is still undone, so the rows need re-triage, not just a flip |
| O4 | `docs/guides/player_sync.md:251`: an override that presets the torso motion ("a mounted gun") would strand the use clip's torso latch | the "mounted gun" there is a player at a `CWeaponStatMgun` (`stm->UpdateAnimation()`, `Actor.cpp:1577-1581`), not the `CCarWeapon` replicated by `MOUNTED_GUN_STATE`; a car seat also presets torso clips (`play_seated_idle`) | consistent; terminology overlap only — the vehicle guide should say "car gun" vs "stationary gun" |
