# Vehicle sync — investigation + design

Status: **design, rev 1 (2026-09-01)** — not reviewed, not implemented.
Scope rule (user): **single driver only** — no passenger seats; other players are
refused entry while a car is occupied.

---

## 1. Where we are today

### 1.1 Engine: cars are fully functional, single-machine

The whole `CCar` feature set is compiled and active in every client build
(`ENABLE_CAR`, `CAR_NEW`, `HOLDERCUSTOM_NEW` — `src/build_config_defines.h:21,46-47`).
`CCar` (`src/xrGame/Car.h:41`) is a `CEntity` + `CHolderCustom` + `CPHSkeleton` +
`CPHDestroyable` + `CExplosive` with per-wheel/per-door damageable sub-objects,
engine/fuel/lights/transmission state, and its own camera set. Factory entry:
`ADD(CCar, CSE_ALifeCar, CLSID_CAR, "car")` (`object_factory_register.cpp:283`).

The **per-tick net replication for cars is dormant**: `CCar::net_Export/net_Import`
are empty shells (`Car.cpp:664-678`) and the entire `CSE_ALifeCar` →
`CSE_ALifeObject` `UPDATE_Write/Read` chain is stubs. The only state that moves is
the save/offline round-trip (`SaveNetState`/`data_save`: position, angles, door
states, wheel healths, health — `Car.cpp:417-455`,
`xrServer_Objects_ALife.cpp:1928-1981`). Those structs (`SDoorState`,
`SWheelState`) are the natural shape for our wire payloads.

### 1.2 xrRazom: cars are seed cargo with no live channel

- Zero vehicle special-casing exists in xrRazom C++ or Lua.
- `xrr_physics_sync`'s `is_physics_prop()` **excludes** anything that casts to
  `CEntity` (`xrr_physics_sync.cpp:104`) — a car never enters the kinematic
  prop stream.
- Map/mod-placed cars (e.g. GAMMA's 25 `veh_*` from Vehicles in Darkscape) are
  delivered to a joining peer by `JOIN_WORLD_SEED` as byte-accurate
  `Spawn_Write`/`UPDATE_Write` clones (`xrr_world_seed.cpp:189-262`). That is why
  a car *already wrecked at join time* looks right on the peer.
- `CCar` never calls the destroyable-sync bridge (`xrr_on_destroyable_destroyed`
  is wired only for breakables/lamps/explosive items), and `XRR_SEED_SE_MUTATE`
  only fires for Lua `se_save_var` writes — so **no message ever reports a car's
  mid-session state change**. `STATIC_RELEASED` fires only on genuine alife
  release of the entity.
- `docs/gamma/SUPPORT_STATUS.md:74` already records the verdict: "Vehicles are
  entirely outside the sync domains — no vehicle state replication exists."

### 1.3 The observed symptoms, explained

| Symptom | Mechanism |
| --- | --- |
| Quest-prop cars appear correctly | Seed clones the SE; a non-enterable prop needs nothing further. No work. |
| Player enters, others see him floating above the car | Enter is a purely local edge (`GEG_PLAYER_ATTACH_HOLDER` → `use_Holder`, `Actor_Events.cpp:316-338`). Observers never learn of it; the avatar keeps riding `PLAYER_STATE` position (the seat position the driver's machine reports) with a standing animation. |
| Driving not replicated | No live transform channel exists for cars (§1.1, §1.2). |
| Destroyed car "lingers" | Host's `CarExplode()` (`Car.cpp:2071-2093`) spawns a *separate* wreck-debris entity via `GenSpawnReplace` (already host-gated for co-op, `PHDestroyable.cpp:153-160`) — that new entity reaches peers via the world-object channel. But the explosion itself and the **removal of the original car object** are never replicated, so the peer keeps the intact car (possibly alongside a wreck). |

---

## 2. Vanilla mechanics the design rides

Enter: F-use → `GEG_PLAYER_ATTACH_HOLDER` → `use_Holder` → `attach_Vehicle`
(`Actor.cpp:1503-1566`) → `CCar::attach_Actor` (`Car.cpp:824-869`). Key facts:

- **Occupancy is `CHolderCustom::m_owner`.** `CCar::attach_Actor` refuses when
  `Owner()` is set or the car is destroyed (`Car.cpp:824-826`); the event handler
  additionally checks `Engaged()` (`Actor_Events.cpp:325-327`). The single-driver
  rule is *already vanilla behaviour* — we only have to make occupancy visible on
  every machine.
- **The seated body is vanilla-complete.** The actor's character physics is
  destroyed on entry (`Actor.cpp:1515`); every frame `CCar::VisualUpdate` glues
  the actor's `XFORM` to the `driver_place` seat bone (`Car.cpp:632`), while the
  actor's own skeleton plays `<type>_steering_idle_*` clips
  (`Actor.cpp:1541-1546`) and `steer_Vehicle(±1)` swaps steer-left/right cycles
  (`ActorAnimation.cpp:319-335`). Cars without a `driver_place` bone hide the
  actor instead (`Car.cpp:840`) — a free fallback for odd modded cars.
- **`bForce` skips door validation.** `attach_Vehicle(object, bForce)` bypasses
  `CCar::Use`'s door raycasts entirely when forced (`Actor.cpp:1509`, verified) —
  observer machines can seat a remote avatar without door-state agreement.
- **Input is a pass-through.** While `m_holder` is set the actor forwards
  keyboard input to the holder (`ActorInput.cpp:87-92`); `CCar` maps WASD /
  handbrake / `kDETECTOR` = engine toggle / `kTORCH` = headlights
  (`CarInput.cpp:155-302`). All of this runs only on the driver's machine.
- **Destruction**: `Die` → `CarExplode` → `CExplosive::GenExplodeEvent` +
  force-eject driver + `CPHDestroyable::Destroy` (wreck debris spawn, host-only
  already) + delayed `DestroyObject` of the original once the explosion sound
  ends (`Car.cpp:2071-2093,2336-2339`, `PHDestroyable.cpp:138-222`).

And on our side: `CXrrPeerAvatar` **is a real `CActor`** (`CActorMP`-derived), its
camera is pinned to `eacLookAt` so the full third-person body always renders, and
it already has the full-body-motion override seam. Seating it is therefore the
same `use_HolderEx` call vanilla makes for the local player — no bespoke pose
code. This is the align-with-vanilla core of the whole design.

---

## 3. Design

### 3.1 Authority model: the driver's machine simulates the car

- **Occupied car** → simulated by the occupant's machine (vanilla local ODE +
  vanilla input = vanilla driving feel). The driver streams the car's root
  transform + velocities; the host applies it kinematically and relays to other
  peers. A host driver is simply the degenerate case (host streams to all).
- **Unoccupied car** → host-authoritative, and normally *silent* (parked cars
  don't stream). If the host's copy moves (explosion shove, physics settle), the
  host streams until it settles again, same activity model as
  `PHYS_STATE_BULK`.
- Receivers play the stream back **kinematically**: shell `Disable()`d, pose
  set via `set_State` with ~100 ms snapshot interpolation — the exact
  architecture the prop-sync journey proved
  (`docs/journeys/physics_push_sync_journey.md`, Phase 2: "one authoritative simulator;
  the peer just plays it back"). Streamed linear/angular velocity is **written,
  not ignored**, so host-side collision damage against the kinematic car reads
  honest velocities (the `make_Interpolation` `SetPosition`+`SetVelocity`
  lesson from the same doc).

Why driver-authority and not host-simulation-with-input-forwarding: steering a
vehicle through a ≥100 ms round trip is unplayable, and the peer's own avatar is
already peer-simulation-authoritative — a driven car is an extension of the
driver's body. This is also vanilla MP's shape (client simulates own actor,
server distributes).

### 3.2 Occupancy: host-arbitrated seat registry

Host keeps `car_id → occupant` (empty = vacant). Flow:

1. Peer's F-use reaches the attach path; in-session we **defer the local attach**
   and send `VEHICLE_SEAT(enter_request, car_id)` to the host. (Host's own F-use
   consults the registry directly.)
2. Host: if vacant → record occupant, broadcast
   `VEHICLE_SEAT(occupancy, car_id, occupant)` to everyone (including the
   requester — the grant *is* the occupancy edge naming you). If occupied →
   unicast the same occupancy payload naming the current occupant back to the
   requester (= deny).
3. On the occupancy edge:
   - the named driver's machine runs the vanilla local attach
     (`use_Holder(car)`), untouched feel;
   - every other machine calls `avatar->use_HolderEx(car, /*bForce*/ true)` on
     that player's avatar. `attach_Actor` sets `Owner()` — from this moment the
     **vanilla `Engaged()` guard refuses local F-use on every machine**, which is
     the user's "no second entry" rule with zero new gating code. The host
     registry only arbitrates the request race window.
4. Exit: driver detaches locally (vanilla), sends `VEHICLE_SEAT(exit, car_id)`;
   host clears the registry and broadcasts vacancy; observers call
   `use_HolderEx(nullptr, true)` on the avatar, which resumes normal
   `PLAYER_STATE`-driven placement.

NPC/mirror interaction: nothing seats NPCs (stalker `attach_Holder` only handles
mounted guns, `ai_stalker.cpp:1939-1994`), so mirrors need no changes.

### 3.3 Remote driver visuals

Seating the avatar via `use_HolderEx` buys the seat-bone glue, the steering-idle
animation, and third-person rendering for free (§2). The deltas:

- **Suppress the avatar's position feed while seated.** `apply_player_state`'s
  position/`PLAYER_PHYS` application and `UpdateCL`'s physics-body re-anchor
  must be skipped while the avatar has `m_holder` — `attach_Vehicle` destroyed
  the character physics box, and the car transform is now the sole position
  source. This is the one genuinely delicate integration point (see §6).
- **Steering pose**: `VEHICLE_STATE` carries the steer state; observers call
  `steer_Vehicle(±1/0)` on the seated avatar so the steer-left/right clips
  match the driver.
- Driver's own machine: fully vanilla, including first-person car camera.

### 3.4 Live state

Two channels, mirroring the heli precedent (`HELI_STATE`/`HELI_LIFECYCLE`):

- **`VEHICLE_STATE`** (unreliable, authority → host → relay): car id, root pos,
  quat (q8), linear + angular velocity (q16), steer state, speed byte (wheel
  spin / audio pitch), flags byte (engine on, lights, braking). Sent ~20-30 Hz
  while occupied or unsettled, silent otherwise. Applied kinematically per §3.1.
- **`VEHICLE_EVENT`** (reliable, leading sub-action byte): engine start/stop
  (sound edge), lights on/off, door open/close/broken (idx + state), damage
  tier (`ApplyDamage` level for smoke/fire particles), fuel write-back on exit,
  explode. Driver-originated events route driver → host → relay; host-originated
  (damage tiers, explode) broadcast directly.

Doors: driver-side door logic stays fully local (open door → enter, vanilla
two-press flow). Door edges are replicated for looks and for wreck states; they
are *not* required for remote seating (forced attach bypasses `Use`).

### 3.5 Damage & destruction: host-authoritative health

- Health lives on the host. A hit landing on a **peer's** copy of a car is not
  applied locally; it's forwarded (`PEER_VEHICLE_HIT`, modeled on
  `PEER_HELI_HIT`/`PEER_DESTROYABLE_HIT` — check at impl time whether
  `PEER_DESTROYABLE_HIT`'s wire shape can simply be reused, `CCar` *is* a
  `CPHDestroyable`). Host applies it through the vanilla `CCar::Hit` chain;
  resulting damage tiers reach peers as `VEHICLE_EVENT` edges.
- Death: host runs `CarExplode()`. Peers receive the explode edge and run a
  local `CarExplode` with debris spawn suppressed (the `peer_skip_debris` gate
  in `PHDestroyable.cpp` already exists); the wreck debris is a host-minted
  entity and arrives via the existing world-object channel; the original car's
  removal is routed through `xrr_release_entity`/`STATIC_RELEASED` so **the
  intact car cannot linger**. Driver force-eject is part of `CarExplode` and the
  seat registry is cleared with a vacancy broadcast.
- The lingering-wreck portion of this is a standalone bug fix and ships first
  (Phase 0, §5) — it needs none of the driving machinery.

### 3.6 Join & persistence

- Join snapshot: the seed already clones the car SE, but the SE's `o_Position`
  only refreshes at save/offline time — a car driven across the map mid-session
  would seed at its stale position. Fix at the source: when building the seed
  (and the periodic mdata refresh if applicable), stamp the live object's
  `XFORM` position/angles into the SE before `Spawn_Write`. No new message.
- A joiner also receives current occupancy (seat registry replay → the same
  `VEHICLE_SEAT(occupancy)` edges after avatar spawn) and current
  engine/lights/door state (one `VEHICLE_EVENT` snapshot per non-default car).
- Saves: host-side `data_save` already persists car pose/doors/wheels/health;
  peers don't save world state. Fuel burned by a peer driver is written back at
  exit (§3.4) so the host save stays truthful.

### 3.7 Edge cases

- **Driver disconnects while driving**: peer-departure cleanup clears the seat
  registry, broadcasts vacancy (observers detach the avatar before it's
  released), and the car freezes at the last streamed pose under host authority.
- **Car destroyed under a remote driver**: host's `CarExplode` ejects; the
  explode edge + vacancy broadcast do the same on every other machine. The
  driver's own machine runs its local explosion from the edge; their avatar's
  detach is the vanilla force-eject.
- **Host-side contact damage from a kinematic car** (peer driving through NPCs
  / props): velocities are streamed so `E_NL`-style contact damage is honest;
  if runaway contact damage shows up in testing, suppress contact-*damage* from
  the kinematic body the way `xrr_is_peer_kinematic_prop` already does for
  props, and let hits be driver-reported instead. Decide from testing, not
  up front.

---

## 4. Message plan

Four slots appended at the enum tail (explicit-value discipline; canonical
numbers live only in `xrr_net_rpc.h`), one vehicle section:

| Message | Reliability | Direction | Payload sketch |
| --- | --- | --- | --- |
| `VEHICLE_SEAT` | reliable | sub-action: `enter_request` / `exit` (peer→host), `occupancy` (host→all / unicast deny) | car id (u16), occupant identity (existing peer-id convention; 0 = vacant) |
| `VEHICLE_STATE` | unreliable | authority→host, host relays | car id, pos, quat q8, linvel+angvel q16, speed u8, steer s8, flags u8 |
| `VEHICLE_EVENT` | reliable | driver→host→relay or host→all | sub-action u8: engine / lights / door / damage-tier / fuel / explode + per-action fields |
| `PEER_VEHICLE_HIT` | reliable | peer→host | car id + SHit essentials — **or** reuse `PEER_DESTROYABLE_HIT` if the shape fits (impl-time check) |

Plus the standard four symmetric changes per message and an
`XRR_PROTOCOL_VERSION` bump.

---

## 5. Phasing & gates (host + 1 peer unless noted)

**Phase 0 — destruction correctness (standalone bug fix).** Wire host
`CarExplode` → explode broadcast + original-entity release; seed-time pose
stamp. *Gate G0: host blows up a car while the peer watches — exactly one
explosion and one wreck on each side, no lingering intact car; a fresh joiner
sees only the wreck at the right place.*

**Phase 1 — occupancy + seating (no movement yet).** `VEHICLE_SEAT`, avatar
seating/unseating, position-feed suppression, registry + departure cleanup.
*Gate G1: peer enters a parked car — host sees the avatar seated in the seat,
not floating; host's F-use on the same car is refused. G2: exit — avatar steps
out and resumes normal movement. G3: driver disconnect while seated — car
vacated cleanly.*

**Phase 2 — driving.** `VEHICLE_STATE` stream + kinematic playback, steer pose,
engine/lights edges of `VEHICLE_EVENT`. *Gate G4: peer drives a loop — host
sees smooth motion with the seated avatar steering, engine sound on/off edges
land. G5: host drives — peer sees the same. G6: fresh joiner sees a mid-session
relocated car at its live position.*

**Phase 3 — damage.** Hit forwarding, health authority, damage-tier cosmetics,
fuel write-back. *Gate G7: peer shoots a car until it burns and explodes —
identical progression both sides, driver ejected if occupied.*

---

## 6. Open implementation questions

1. **`attach_Vehicle` on `CXrrPeerAvatar`** destroys the character physics box
   and resets spine callbacks — interaction with the avatar's `CrPr`/
   `make_Interpolation` machinery and its overridden `UpdateCL` (which must
   still reach `m_holder->UpdateEx`) needs a focused test before Phase 1 is
   trusted. The position-feed suppression must land *before* any packet path
   touches the destroyed character.
2. **Kinematic playback of a multi-element shell.** Props are single-body; a
   car shell has chassis + wheels + doors. Likely: rigid whole-shell transform
   from the root (wheels/doors frozen relative to chassis), with wheel bones
   spun procedurally from the speed byte as polish. Verify which shell API
   (`set_State` per element vs. whole-shell transform) behaves on a disabled
   multi-body shell.
3. **Observer engine audio**: whether to drive `SCarSound` via a forced
   `StartEngine`-equivalent or set `b_engine_on` + sound state directly
   (observer fuel may be stale; must not enable local drivability).
4. **`PEER_DESTROYABLE_HIT` / `DESTROYABLE_DESTROY` reuse** vs. vehicle-specific
   messages (§3.5, §4) — decide when the wire shapes are in front of us.
5. **GAMMA layer triage** (separate, per mod-triage rules): what Darkasleif's
   Cars Fixes and the Vehicles-in-Darkscape scripts touch (fuel items, repair,
   possible trunk `inventory_box` companions — trunks would ride the existing
   container channel if they're separate entities). `SUPPORT_STATUS.md` flips
   from UNSUPPORTED only after that pass.

---

## 7. Rejected alternatives

- **Filling in the dormant `net_Export`/`net_Import` / `UPDATE_Write` chain** —
  it's empty stubs, not switched-off machinery, so there is nothing to activate;
  the vanilla `M_UPDATE` pump that would call it doesn't run between our
  machines (our transport is the `XrrMsgType` dispatcher), and putting payload
  layout in `Car.cpp` breaks the writer/reader symmetry convention. Unlike the
  peer avatar (which feeds `CActorMP::process_packet` because its *apply-side*
  machinery is rich and working), cars have no working apply side to buy.
  `xrr_heli_sync` made the same call: own message, not `CHelicopter` net export.
  We take only the shapes (`SDoorState`/`SWheelState`) and the holder machinery.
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
