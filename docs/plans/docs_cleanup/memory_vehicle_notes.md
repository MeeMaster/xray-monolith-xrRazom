# Ledger: memory notes for package V

Sources (in `C:\Users\riabk\.claude\projects\D--Playground-prison-xray-monolith-xrRazom\memory\`):
`project-vehicle-sync.md`, `project-mounted-gun-sync.md`, `project-car-seated-poses.md`. Treated as
claims; each checked against the tree. `VS` = `src/xrGame/xrRazom/sync/xrr_vehicle_sync.cpp`.

## 1. Verdict

Not deleted by this pass (memory). After the guide exists, each note shrinks to a pointer at
`guides/vehicle_sync.md` plus the items that stay in memory (§4 "stays in memory"). Durable engine
facts move to the guide or to `docs/engine/render-physics-anim.md` (seated clips).

## 2. Facts to fold (verified)

### From `project-vehicle-sync.md`
- Seat number persisted only in the `.xrr_peers` sidecar, as a tagged `SEAT` trailer, not a version
  bump; peers keep an in-memory seat note taken at every save (they have no sidecar). Verified:
  `player/xrr_peer_db.cpp:254`, `:411-416`, `:734-740`; `VS:1056-1082`;
  `mirror/xrr_mirror_registry.cpp:557-562`. (Detail in the passengers ledger.)
- Downed eject: the box test is skipped for wounded players and avatars; `leave_seat` is plain
  vanilla detach (ed779c1fa). Verified: `Actor.cpp:1627`; `player/xrr_peer_avatar.cpp:300-303`. A downed
  player also cannot attach (`Actor.cpp:1509`) and a load reattach falls back for a downed actor
  (`Actor.cpp:1802-1810`).
- Engine rpm/gear on copies, `VEHICLE_STATE` 29 B (28ff991ba). Verified: `write_state` `VS:633-644`.
- `avatar_on_attach/detach_vehicle` callbacks and the Oleh door-clip patch (a7ded36d2). Verified:
  `VS:944-949`; `xrRazom/gamedata/scripts/xrr_callbacks.script:250-262`;
  `xrr_patch_oleh_misc_sounds.script`.
- Review fixes 243ba8c5d: non-local `attach_Actor` sets `active_camera` when null (visual-camera null
  deref); RC-car owner hide local-only; the attach event's passenger branch skips an actor already
  holding. Verified present: `Car.cpp:845`, `:853-856`; `Actor_Events.cpp:331`.
- c70db1dd6 local push on a peer-driven car: `Car.cpp:695-696`. 9267c713a block breaking on new split
  parts: `PHSkeleton.cpp:29-33`, `:105`, `:151` (only the call sites were seen). a30d2653b
  `xrr_alife_teleport_heal`: `sync/xrr_alife_teleport.cpp:218-233`, called from
  `sync/xrr_world_objects.cpp:390` (re-online `WORLD_OBJECT_SPAWN` path, which cars carried by the rows
  no longer take).
- GAMMA policy: `xrr_patch_level_change_cars.script` (10395674e) makes every machine leave its car in
  the change-level hook when Darkasleif's Cars Fixes or YACS is loaded, so no car is carried on
  GAMMA. Verified (script body).
- `is_physics_prop` excludes `CEntity`, so cars are not props: `sync/xrr_physics_sync.cpp:94-98`.
- `use_HolderEx(car, bForce=true)` skips `EnterLocked`/door/`Use`: `Actor.cpp:1529-1537`.

### From `project-mounted-gun-sync.md`
- One unreliable `MOUNTED_GUN_STATE` listing every active gun at 10 Hz; silence of 1 s only stops fire;
  copy bullets visual-only. Verified (mounted-gun ledger).
- Decision: unconditional stream over change-driven (user, simplicity). Do not re-add BTR handling.
  Verified the BTR release in the unpacked base `new_game_setup.ltx [remove_objects]` and
  `game_setup.script:411`.
- X9 fix: `AC_ID`-only swap around `action_mgun:fast_update` (4f17ea961):
  `xrr_patch_common.script:246-268`.

### From `project-car-seated-poses.md`
- `SActorVehicleAnims` holds the unarmed partitioned set — `steering_legs_idle` (legs),
  `steering_torso_idle` / `_ls` / `_rs` (torso) — plus `passenger_idle` =
  `xrr_leer_steering_idle_passenger` (`ActorAnimation.cpp:288-296`); `CActor::play_seated_idle` serves
  `on_vehicle_attached` and the avatar's `restore_seated_pose` (`ActorAnimation.cpp:298-308`,
  `Actor.cpp:1573`, legacy `use_HolderEx` path `:1780`, `player/xrr_peer_avatar.cpp:446-461`). Ungated
  (solo too). The OMF is
  `xrRazom/gamedata/meshes/actors/modded_stalker_animations/xrr_leer_car_anims.omf` (file present).
- Exit fix (d306febb5): `CCar::SeatExitPositions` lists door points pushed off the hull, nearest the
  seat first; `detach_Vehicle` keeps the first that passes the box test and refuses a normal exit when
  none fits. Verified `Car.cpp:1001-1040`, `Actor.cpp:1614-1646`.
- Chase/free camera shows the local seated body: the first-eye no-body branch requires
  `!m_holder || m_holder->HUDView()` (`Actor.cpp:2344`). (6c1fba545; the render path itself was not
  read beyond this line.)
- `CCar::DriverAnimationType`, `m_driver_anim_type`, `driver_animation_type` gone: grep finds none in
  `src/xrGame`. Verified.
- No shadow while seated is vanilla 1.5.1; the exit launch was vanilla since 1.5.1 (claims about
  vanilla history, not checkable in the tree; keep as decisions only if the writer wants them).

## 3. Decisions worth keeping

- The user requires a host passenger to stay a passenger across transitions; the host always loads
  first.
- Seat persistence never in the engine save (client data + binder data share a chunk).
- Unconditional gun stream; no BTR handling (above).
- Seated poses use vanilla's unused unarmed steering set because vanilla's full-body
  `steering_idle_<type>_*` clips hold a pistol (and it never plays `idles[1..]`).
- `animpoint_sit_normal` rejected as the passenger clip (sits too high).

## 4. Open items

| Item | Code confirms open? | In-game | Home |
|---|---|---|---|
| Same-seat race (two players, one seat) | — | untested † | guide known gaps |
| Review fixes 243ba8c5d | present | untested † | guide † |
| 24681b634 "avatar `leave_seat()` raw-detach fallback when the box test refuses" | **no longer in code**: `leave_seat` is plain `use_HolderEx(nullptr, true)` (`xrr_peer_avatar.cpp:300-303`); ed779c1fa (later the same day) replaced the fallback with the box-test skip | — | fix the memory line (contradiction N1) |
| c70db1dd6, 9267c713a, a30d2653b review fixes | present | untested † | guide † |
| GAMMA eject-mod patch (10395674e) | present | untested † | guide known gaps |
| After a carry, the local actor's exit is refused until the car moves (box test at the stale spawn spot); user said ignore | possibly changed by d306febb5 (multi-spot exits), not verifiable statically | not re-tested | stays in memory, flagged for re-test |
| Unrun: multiple peers, entry race, death while seated, late join mid-explosion, Anomalous Stash peer request, mid-game `TeleportObject` | — | untested † | guide known gaps |
| Deferred review: split copy dropped when its source isn't live yet; ghost copy when the source is gone | not checked (physics split path, W1) | — | guide known gaps cross-ref / memory |
| Fuel not replicated | yes (`Car.cpp:1207`; no fuel on the wire) | — | guide known gaps |
| `CActor::net_Relcase` raw branch keeps `m_holderID` (vanilla, SP-visible, not fixed) | yes (`Actor_Network.cpp:809-817`) | — | guide known gaps |
| Base Anomaly installs may still run the animpoint test build | n/a | — | stays in memory |
| Mounted-gun bones-thread vs `CCarWeapon::UpdateCL` race, unconfirmed | not checked | — | guide known gaps |
| `steering_torso_rs` may hold a pistol (unchecked) | not checkable statically | — | stays in memory |
| `xrr_leer_steering_idle_driver` ships unused | not grepped in the OMF; no code reference to it found under `src/xrGame` | — | stays in memory |
| The head part (eyes/jaw) is no longer set at attach | consistent with `play_seated_idle` (legs + torso only, `ActorAnimation.cpp:298-308`) | — | guide known gaps or memory |

## 5. Contradictions (also in `contradictions.md`)

- **N1.** `project-vehicle-sync.md`: "24681b634 avatar `leave_seat()` (raw-detach fallback when the box
  test refuses)" listed as an untested review fix. Code: no fallback; `leave_seat` =
  `use_HolderEx(nullptr, true)` and `detach_Vehicle` skips the box test for avatars
  (`xrr_peer_avatar.cpp:300-303`, `Actor.cpp:1627`). The same note's passenger bullet (ed779c1fa)
  already says this; the review-fix bullet is stale.
- **N2.** `project-vehicle-sync.md` says "Phases 0–3 + level-change carry tested OK on host + 1 peer";
  the design's status (rev 4) says 2e (car gun), Phase 3 and level change "not yet run". The memory
  note was modified later (2026-10-28) than the design rev (2026-10-12), so it is probably the newer
  record, but whether 2e was in the tested set is not stated. Ask the user.
- **N3.** `project-mounted-gun-sync.md` description: "in-game verification of the replication not
  recorded". The design status: G1, G5, level-change half of G6 passed on a GAMMA pair 2026-10-02.
  Ask the user.
- **N4.** `project-vehicle-sync.md` "Design: `docs/designs/features/xrr_vehicle_sync.md`" and the
  passengers bullet's "in progress" wording: both designs are now folded (this pass) and the passenger
  work is merged. Repoint at phase 3.
- **N5.** `project-vehicle-sync.md`: "The worktree `.claude/worktrees/vehicle-sync` is reused for
  `feat/vehicle-passengers`" — both branches are merged; the line is history. Not checked whether the
  worktree still exists.

## 6. Drop list (when the notes are rewritten in phase 3)

- Commit-by-commit chronology and protocol numbers (124/125/126) once the guide holds the mechanism.
- The worktree line (N5).
- "Engine notes" paragraph (moves to the guide).
- `project-mounted-gun-sync.md` "How to apply: implement from the plan's §5 order" (implemented).
