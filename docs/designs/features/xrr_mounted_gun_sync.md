# Mounted gun sync — replaying the host's car weapon on a peer

Status: **rev 3 implemented 2026-10-01, verified in-game on a GAMMA pair 2026-10-02
(Cordon): G1, G5 and the level-change half of G6 pass; G2 looks right by eye but was not
measured; G3, G4, G7, G8 and the session-end half of G6 not run.** Rev 3 takes
the reviewer's unconditional stream and drops everything that existed only for scripted
BTRs.
Origin: defect X13 in `docs/mt/upstream/known_defects.md`.

Observed in-game: the host's gun at `esc_smart_terrain_3_16_minigun` fires at a peer's
avatar. Everything else below is code reading.

## 1. The gap

A mounted gun is a `CCar` with a `CCarWeapon` (`Car.cpp:240`, created when the model's
user data has `mounted_weapon_definition`). Lua drives it through three calls:
`Action(eWpnActivate)`, `SetParam(eWpnDesiredPos)`, `Action(eWpnFire)`.

The only live driver is `ph_minigun`: 7 vanilla configs, all `target = job`. `ph_car` can
drive a weapon too, but its only users are five scripted BTRs that `game_setup.script:411`
releases at new game (`new_game_setup.ltx [remove_objects]`), in vanilla and in GAMMA's
ZCP copies. No GAMMA mod adds another driver.

On the host the scheme runs and the gun fires real bullets; a hit on an avatar reaches the
peer through `CXrrPeerAvatar::Hit` → `NPC_HIT_PEER`. The peer's copy of the same object
(same id, both from all.spawn) stays dead:

- its logic never leaves `ph_idle@idle_no_owner`: `obj_on_job` reads
  `smart.npc_by_job_section`, which the stubbed peer `se_smart_terrain:update`
  (`xrr_patch_client.script:433-454`) never fills;
- its target would be the gunner's `db.storage[id].enemy_id`, which a mirror never sets;
- nothing in xrRazom carries `CCarWeapon` state, and `CCar::net_Export` is empty.

So the peer is shot by a gun that does not turn, flash or sound.

## 2. Model

The host owns every unmanned car weapon. It streams the weapon's inputs; the peer's own
`CCarWeapon::UpdateCL` produces the outputs (barrel inertia, shot cadence, muzzle
particles, light, tracers, sound). The peer's bullets are visual; damage keeps arriving as
`NPC_HIT_PEER`.

The inputs are the ones vanilla MP exports for the other mounted-gun class
(`CWeaponStatMgun::net_Export`, `WeaponStatMgun.cpp:480-510`): the firing flag and
`m_destEnemyDir`. A listed gun is also activated on the peer, since `CCarWeapon` has an
`m_bActive` that `CWeaponStatMgun` lacks.

Own message rather than filling `CCar::net_Export`, for the reason `xrr_vehicle_sync.md`
§7 gives: no `M_UPDATE` pump runs between our machines.

## 3. Wire

One slot, in a new `// Mounted guns` section of `xrr_msg_table.h`:

```
MOUNTED_GUN_STATE   host → peers, unreliable, every 100 ms while any gun is active
  u8  count
  count × { u16 id; u8 flags; f32 heading; f32 pitch }     -- 11 bytes per gun
```

- Every gun with `m_bActive` is listed on every tick, as `xrr_heli_host_tick` lists every
  heli. `flags` bit 0 = firing.
- `heading` / `pitch` are `m_destEnemyDir.getHP()`, world space. `setHP` inverts `getHP`
  for a unit vector (`_vector3d.h:570-598`), and both `SetParam` overloads leave the member
  normalised.
- Three inputs are enough: `ph_minigun` never turns `m_bAutoFire` on (it only clears it),
  so the peer's `UpdateFire` follows the streamed firing flag and never consults its own
  `m_allow_fire`.
- A new slot needs no `XRR_PROTOCOL_VERSION` bump.

**What the peer does with silence.** It never deactivates a gun. A gun the peer has firing
that goes 1000 ms without a snapshot stops firing and nothing else: it stays active, so
its barrel always finishes turning to the last direction it was given. That one rule covers
a lost packet, a destroyed or offline host copy and a host that left. A late joiner or a
re-onlined copy is correct after one tick.

**Cost.** 11 bytes at 10 Hz per active gun, nothing while none is active. A scheme
activates its gun the first time a gunner mans it and never deactivates it, so a manned-once
turret streams for as long as it is online. There are 7 such objects in the game, one or
two per level. Accepted for the single listing criterion.

## 4. Changes

### 4.1 New module `sync/xrr_mounted_gun_sync.{h,cpp}`

- `xrr_on_car_weapon_spawn(u16 id)` / `xrr_on_car_weapon_destroy(u16 id)` — bridge entry
  points; keep `s_guns`, the ids of online cars that have a weapon. Registered in every
  role, so the list is right whenever a session starts. Every destroy path runs
  `net_Destroy`, so the list needs no reset call.
- `xrr_mounted_gun_host_tick(u32 dt_ms, XrrNetManager*)` — every 100 ms: for each id,
  `net_Find` → `CCar` → `xrr_weapon_state`; write the active ones; send with
  `send_rpc_all_unreliable` if `count > 0`.
- `xrr_handle_mounted_gun_state(XrrReader&)` — drop the whole snapshot if
  `xrr_msg_queue_wait_ms() > 1000`: non-join messages queue through a level load and drain
  on the first live frame, and a seconds-old "firing" must not start a phantom burst. Per
  entry: `net_Find` → `CCar`; skip a missing car and one the local actor is manning
  (§4.2) — a manned car that the replay had firing gets one `Action(eWpnFire, 0)` and
  loses its `s_firing` stamp, so the trigger is the player's from then on; else
  `Action(eWpnActivate, 1)`, `SetParam(eWpnDesiredDir, {heading, pitch})`,
  `Action(eWpnFire, firing)`. A firing entry is stamped into `s_firing[id] = now`; a
  non-firing one erases it.
- `xrr_mounted_gun_peer_tick()` — for each `s_firing` entry older than 1000 ms:
  `Action(eWpnFire, 0)` if the car still exists, then erase.
- `xrr_mounted_gun_sync_reset()` — the same cease-fire over every `s_firing` entry, then
  clear. Both callers can run with no level: check `g_pGameLevel` before `net_Find`, as
  `xrr_handle_npc_hit_peer` does (`xrr_rpc_npc_hit.cpp:218`).

The peer applies through `CCar`'s existing public `Action` / `SetParam`. Re-applying every
snapshot is safe: `FireStart` sets `bWorking`, and `CCarWeapon::FireEnd` clears it and
calls `StopFlameParticles`.

### 4.2 Engine edits (all inert with no session)

| File | Edit |
| --- | --- |
| `Car.cpp` `net_Spawn` (after :240) | `if (m_car_weapon) xrr_on_car_weapon_spawn(ID());` |
| `Car.cpp` `net_Destroy` | `if (m_car_weapon) xrr_on_car_weapon_destroy(ID());` |
| `CarWeapon.h` | `const Fvector& DestEnemyDir() const` (the member is private) |
| `Car.h` / `CarInput.cpp` | `bool xrr_weapon_state(bool& firing, float& h, float& p) const` — false when there is no active weapon. `m_car_weapon` is private in `CCar`, so the read lives on `CCar`. |
| `CarWeapon.cpp` `OnShot` | `send_hit` is false on a peer session unless the local actor mans the car. `SendHitAllowed` returns true on a peer for a car, so without this the peer is hit twice and its bullets hit mirrors. Gated here rather than inside `SendHitAllowed` because the holder is in scope and the rule is car-specific. |

"The local actor mans the car" is the bridge function `xrr_local_actor_mans(holder)` in
both places (the `OnShot` gate and the handler's skip): the local actor's
`CActor::Holder()` is that holder. `CHolderCustom::OwnerActor()` is protected, so
`CCarWeapon` cannot ask the holder directly. Not `Engaged()`: that is true for any owner,
and vehicle sync will seat avatars, which are actors too.

A visual-only bullet still leaves its decal and tracer, and each replayed shot still
raises `_G.CCar__OnWeaponFired` on the peer. Nothing in the repo or the GAMMA mod set
subscribes to it.

### 4.3 Wiring

| File | Edit |
| --- | --- |
| `net/xrr_msg_table.h` | the row |
| `core/xrr_engine_bridge.h` | the two spawn/destroy declarations |
| `net/xrr_net_rpc.cpp` | `case XrrMsgType::MOUNTED_GUN_STATE` beside the heli cases (:804) |
| `net/xrr_net_manager.cpp` | host tick beside `xrr_heli_host_tick` (:815); peer tick in `run_peer_physics` (:834, already peer-only and `game_live`-gated); reset beside `xrr_heli_sync_reset` (:1478) |
| `net/xrr_net_level_change.cpp` | reset beside `xrr_heli_sync_reset` (:152) |
| `xrRazom.vcxproj`, `.filters` | the two new files |

No Lua.

## 5. Order of work

1. Engine accessors and the `OnShot` gate. `check-cpp`.
2. The module, the row, dispatch, ticks, resets, project files. `check-cpp`.
3. Build and run the gates.

## 6. Gates (host + 1 peer, GAMMA)

- **G1** Peer hostile to the Cordon checkpoint (`esc_smart_terrain_3_16`), gunner on the
  gun: on the peer's screen the barrel tracks the peer, with muzzle flash, tracers and
  sound while the host's gun fires, and stops when it stops.
- **G2** Damage is not doubled: stand in the fire with god mode off and compare the
  health drop per burst with the same test on the host actor.
- **G3** Kill the gunner: the peer's gun stops within a second.
- **G4** Peer walks out of range and back: the gun picks up the stream.
- **G5** Peer joins while the host's gun is quiet and pointing off its default: the peer's
  barrel turns to match, and there is no burst on the first live frame.
- **G6** Level change and session end while the gun is firing: the peer's gun stops, no
  crash.
- **G7** Solo, no session: turret behaviour unchanged (gunner mans it, it fires, hits
  land).
- **G8** Both logs: no new errors. Host RPC-out stats: `MOUNTED_GUN_STATE` grows at 10 Hz
  once the gun has been manned and not at all before.

## 7. Not covered

- **`CWeaponStatMgun`** — the other mounted-gun class. Same inputs, so it can join this
  message; not built until something uses it in co-op.
- **Manned car weapons** — a player driving a car with a gun. Authority there is the
  driver's machine (`xrr_vehicle_sync.md` §3.1); the same payload sent driver → host →
  relay is the natural fit. One thing vehicle sync must settle then: a seated owner makes
  `OnShot` pass parent id 0, so the hit's `who` becomes the host actor and
  `xrr_relay_npc_hit_to_peer` drops it when friendly fire is off.
- **A scheme that drives the gun on the peer.** `bind_car` and `ph_car` run ungated on a
  peer, so a mod that brings back a scripted armed car (the released BTRs' `[ph_car]`,
  `target = actor`) would have the peer's script fight the stream. The fix then is to
  refuse `CCar::Action` / `SetParam` from script on a peer session; not built while
  nothing in the game does it.
- **Exact shot counts** — the peer fires at its own cadence while the flag is set.

## 8. Risk carried, not introduced

`CCarWeapon::UpdateCL` runs `CalculateBones(TRUE)` on the main thread
(`CarWeapon.cpp:95-97`) while the engine's bones thread can run `CalculateBones` on the
same kinematics (`EngineThreading.cpp:74`, `:241`), with the bone callbacks reading
`m_cur_x_rot` / `m_cur_y_rot`. That holds for any active car weapon in single player today;
this plan makes guns active on a peer that were inactive before. Reported by the review,
not confirmed here.
