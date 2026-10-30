# Ledger: docs/designs/features/xrr_mounted_gun_sync.md

Package V, target `docs/guides/vehicle_sync.md` (new), section "Car guns and mounted guns". `MG` =
`src/xrGame/xrRazom/sync/xrr_mounted_gun_sync.cpp`; engine paths relative to `src/xrGame/`.

## 1. Verdict

**FOLD → `guides/vehicle_sync.md`.** Built (eb74ec4c1, rev 3), then extended by vehicle sync step
2e (bc5fcf810: driver → host → relay, damage authority, shooter). The doc's own §7 notes the
extension, but its §3–§4 still describe the host-only rev 3; fold the extended version (§5 M1–M4).

## 2. Facts to fold

### What a mounted gun is
- A mounted gun is a `CCar` whose model userdata has `mounted_weapon_definition`; `net_Spawn` then
  creates its `CCarWeapon` (`Car.cpp:239-243`). Lua drives it with `Action(eWpnActivate)`,
  `SetParam(eWpnDesiredDir/Pos)`, `Action(eWpnFire)`.
- The only live scripted driver is `ph_minigun` (7 vanilla configs). `ph_car` can drive a weapon,
  but its only users, five scripted BTRs (`ds_btr`, `esc_btr`, `agr_btr1`, `agr_btr2`, `aes_btr`),
  are released at new game by `new_game_setup.ltx [remove_objects]` via `game_setup.script:411`
  (checked in the unpacked base configs; GAMMA's ZCP copies not re-checked).
- Why a peer's copy would sit idle without sync: its `ph_minigun` logic never leaves
  `ph_idle@idle_no_owner` (the stubbed peer `se_smart_terrain:update` never fills
  `npc_by_job_section`), its target would be a mirror's `enemy_id`, which nothing sets, and
  `CCar::net_Export` is empty (`Car.cpp:658-670`). (The smart-terrain stub line was not re-opened.)

### Registry and authority
- `s_guns`: ids of every online car with a weapon, in every role, kept by
  `xrr_on_car_weapon_spawn` / `xrr_on_car_weapon_destroy` from `CCar::net_Spawn` / `net_Destroy`
  (`Car.cpp:242`, `:344`; `MG:55-65`). Never reset: every destroy path runs `net_Destroy`.
- `xrr_local_actor_mans(holder)`: the current entity is an actor whose `Holder()` is that holder
  and, for a car, sits in the driver seat (`MG:67-74`). Not `Engaged()`: avatars are actors too.
- `xrr_car_gun_authority(holder)`: true with no session; true when the local actor mans it; on the
  host also true when nobody drives the car (`!Engaged()`, scripted/unmanned guns) (`MG:77-82`).
  So the host owns every unmanned gun and its own driven car's; a peer owns only the gun of the car
  it drives.
- Bridge declarations `core/xrr_engine_bridge.h:403-414`.

### Damage and shooter (engine edit)
- `CCarWeapon::OnShot`: `send_hit = SendHitAllowed(m_object) && xrr_car_gun_authority(holder)`, so a
  replayed gun's bullets are visual-only and damage is dealt once, on the authority
  (`CarWeapon.cpp:239-246`). Without it a peer's `SendHitAllowed` is true for a car and the peer would
  be hit twice, its bullets hitting mirrors.
- Shooter in a session is `xrr_car_gun_shooter` = `CCar::Initiator()`: the seated driver (actor or
  avatar) while alive, else the car (`MG:84-88`, `Car.cpp:2482-2490`). Outside a session vanilla's
  `holder->Engaged() ? 0 : car id` stays (`CarWeapon.cpp:245`). A peer driver's hits therefore land
  through its normal peer-hit path, credited to the peer.
- A visual-only bullet still leaves its decal and tracer, and each replayed shot raises
  `_G.CCar__OnWeaponFired` on the copy (design claim; nothing in the repo subscribes — not re-grepped
  over the GAMMA mod set).

### Wire: `MOUNTED_GUN_STATE`
- Row in `// Mounted guns` (`net/xrr_msg_table.h:216-217`), dispatched to
  `xrr_handle_mounted_gun_state(rd, sender, raw)` (`net/xrr_net_rpc.cpp:902`).
- Payload: `u8 count`, then per gun `u16 id`, `u8 flags` (bit 0 firing), `f32 heading`,
  `f32 pitch` — 11 B per gun (`write_gun`, `MG:45-51`). Heading/pitch are
  `CCarWeapon::DestEnemyDir().getHP()`, world space (`CCar::xrr_weapon_state`, `CarInput.cpp:381-387`;
  false when no weapon or not active).
- Unreliable, 10 Hz (`EMIT_PERIOD_MS = 100`, `MG:14`).
- Host stream (`xrr_mounted_gun_host_tick`, `MG:92-121`), from `run_host_broadcasts` (only with peers,
  outside the transition settle, `net/xrr_net_manager.cpp:807-821`): every gun in `s_guns` that is
  active and that the host has authority over, max 255; nothing sent when none qualifies;
  `send_rpc_all_unreliable`.
- Peer driver stream (`xrr_mounted_gun_peer_tick`, `MG:123-140`), from `run_peer_physics`
  (`net/xrr_net_manager.cpp:849`): one entry for the car the local actor drives (seat 0) if its gun
  is active, `send_to_host_unreliable`.
- Host on a peer's snapshot (`MG:142-179`): drops the whole snapshot if any entry names a car the
  sender's avatar does not drive (`xrr_vehicle_sender_drives`, `MG:164`); applies entries it has no
  authority over; records them in `s_replayed`; relays the raw message to every other peer
  (`relay_player_state_to_all_except`, `MG:178`).
- Any receiver: drops the whole snapshot if it waited >1000 ms in the queue
  (`xrr_msg_queue_wait_ms() > FIRE_TIMEOUT_MS`, `MG:150`), so a snapshot queued through a load starts
  no phantom burst. Per entry it skips a missing car and a gun this machine has authority over;
  otherwise `Action(eWpnActivate, 1)`, `SetParam(eWpnDesiredDir, {heading, pitch})`,
  `Action(eWpnFire, firing)`; a firing entry stamps `s_firing[id] = now`, a non-firing one erases it
  (`MG:162-176`). Re-applying every snapshot is safe (`FireStart` sets `bWorking`; `FireEnd` clears it
  and stops flame particles, `CarWeapon.cpp:233-237`).
- The copy's own `CCarWeapon::UpdateCL` produces barrel inertia, shot cadence, muzzle particles,
  light, tracers and sound; the peer fires at its own cadence while the flag is set.

### Silence and hand-back (`xrr_mounted_gun_replay_tick`, `MG:183-206`)
- Runs on both sides every live frame, right after `xrr_vehicle_tick` (`net/xrr_net_manager.cpp:535`).
- Host: a gun in `s_replayed` that the host now has authority over (the peer driver left, or the host
  actor took the seat) is deactivated and dropped, so the host's own stream never carries the
  driver's last word (`MG:187-195`).
- Both: a replayed firing gun with no firing snapshot for 1000 ms, or one this machine now has
  authority over, gets one `Action(eWpnFire, 0)` and is forgotten (`MG:197-205`). A replayed gun is
  never deactivated on a peer: it stays active and its barrel finishes turning to the last direction.
  This one rule covers a lost packet, a destroyed or offline host copy and a host that left. A late
  joiner or re-onlined copy is correct after one snapshot.
- Reset (`xrr_mounted_gun_sync_reset`, `MG:208-217`): deactivates every `s_replayed` gun, cease-fires
  every `s_firing` gun, clears both and the emit accumulator. Called at level transition
  (`net/xrr_net_level_change.cpp:158`) and session end (`net/xrr_net_manager.cpp:1540`); both guard
  `g_pGameLevel` via `car_of` (`MG:29-32`).
- Cost: a scheme activates its gun the first time a gunner mans it and never deactivates it, so a
  manned-once turret streams 11 B at 10 Hz for as long as it is online (7 such objects in the game).

### Avatar as target (Lua, X9)
- `ph_minigun.action_mgun:fast_update` aims at chest height only when `target:id() == AC_ID`; an
  avatar target falls into the stalker branch (`target_body_state`, error spam, aim at the feet).
  `patch_minigun_avatar_target` swaps `_G.AC_ID` to the avatar's id around the call when the target
  is a player dummy and peers exist (`xrRazom/gamedata/scripts/xrr_patch_common.script:246-268`,
  installed `:954`). The condlists keep reading the host's `db.actor`. (4f17ea961.)

## 3. Decisions worth keeping

- **Unconditional 10 Hz stream of every active gun, not change-driven** (user chose the reviewer's
  version; simplicity beat ~110 B/s per gun). One listing criterion: `m_bActive`.
- **Stream the inputs, let each copy's `CCarWeapon` make the outputs** — the pair vanilla MP exports
  for a stationary gun (`CWeaponStatMgun::net_Export`: firing flag + desired direction) plus
  activation (`CCarWeapon` has `m_bActive`, `CWeaponStatMgun` does not). Three inputs suffice:
  `ph_minigun` never turns `m_bAutoFire` on, so the copy's `UpdateFire` follows the streamed flag.
- **Own message, not `CCar::net_Export`**: no `M_UPDATE` pump between our machines (same call as
  vehicle and heli sync).
- **Silence only stops fire, never deactivates** (the barrel finishes its turn; one rule for every
  loss case).
- **No BTR handling**: the five scripted BTRs are released at new game in vanilla and GAMMA, so
  `ph_minigun` is the only live car-weapon driver. Do not re-add it.
- **The `OnShot` gate lives in `CCarWeapon::OnShot`, not `SendHitAllowed`**: the holder is in scope
  there and the rule is car-specific.
- **A manned gun's authority is its driver's machine** (car gun follows the car; see the vehicle
  ledger "Driving: authority").

## 4. Open items / known gaps

| Item | Code confirms open? | In-game | Home |
|---|---|---|---|
| `CWeaponStatMgun` (stationary mgun class) not replicated; would fit the same message | yes (no reference in `MG`) | — | guide known gaps |
| A mod that brings back a scripted armed car (`ph_car`, `target = actor`) would have the peer's script fight the stream; fix then: refuse `CCar::Action`/`SetParam` from script on a peer | yes, nothing refuses script calls | — | guide known gaps |
| Exact shot counts not replicated (own cadence) | yes, by design | — | guide known gaps (accepted) |
| Bones-thread race: `CCarWeapon::UpdateCL` runs `CalculateBones(TRUE)` on the main thread while `CalculateBonesThread` may calculate the same kinematics; sync makes guns active on peers that were inactive. Reported by review, unconfirmed | not checked (`CarWeapon.cpp:95-97`, `EngineThreading.cpp` not re-opened) | — | guide known gaps + mt known defects candidate |
| Gates not run: G2 (damage not doubled, measured), G3 (kill gunner → gun stops ≤1 s), G4 (out of range and back), G6 session-end half, G7 (solo unchanged), G8 (logs/stat rate) | — | untested † | guide test list |
| Car gun 2e (peer drives `veh_btr` and fires): design "not yet run" | — | untested? (see contradictions M5) | memory |

## 5. Contradictions (also in `contradictions.md`)

- **M1 direction.** Doc §2/§3: host → peers only, the host owns every unmanned gun. Code: also
  peer driver → host → relay (`MG:123-140`, `:164-178`). The doc's §7 records it but §3/§4 don't.
- **M2 peer tick role.** Doc §4.1: `xrr_mounted_gun_peer_tick()` ceases fire on stale `s_firing`
  entries; peer tick in `run_peer_physics`. Code: that job is `xrr_mounted_gun_replay_tick` (both
  sides, every live frame, `net/xrr_net_manager.cpp:535`); `xrr_mounted_gun_peer_tick(dt, mgr)` is the
  peer driver's sender (`MG:123`). Also the manned-car "one `Action(eWpnFire, 0)`" moved from the
  handler to the replay tick (`MG:201-204`).
- **M3 damage gate.** Doc §4.2: `send_hit` false on a peer session unless the local actor mans the
  car. Code: `xrr_car_gun_authority` (no session / local driver / host with nobody driving) and the
  session shooter `CCar::Initiator()` (`CarWeapon.cpp:244-245`, `MG:77-88`).
- **M4 "mans".** Doc §4.2: `xrr_local_actor_mans` = the local actor's `Holder()` is that holder.
  Code: also requires the driver seat for a car (`MG:73`); passengers never man the gun.
- **M5 verification record (unresolvable from the tree).** Doc status: rev 3 verified in-game on a
  GAMMA pair 2026-10-02 (G1, G5, level-change half of G6 pass; G2 by eye). Memory
  `project-mounted-gun-sync.md` description: "in-game verification of the replication not recorded".
  User is ground truth; ask.

## 6. Drop list

- Status block and "Origin: X13" (X13 itself is handled in `contradictions.md`).
- §1 observed-symptom narrative beyond the one "why a copy sits idle" fact.
- §3 "a new slot needs no `XRR_PROTOCOL_VERSION` bump".
- §4.3 wiring table with its stale line numbers (`xrr_net_rpc.cpp:804`, `xrr_net_manager.cpp:815/834/1478`,
  `xrr_net_level_change.cpp:152`) and the vcxproj note; §5 order of work.
- §6 gates as a plan (unrun ones listed in §4 above).
- `xrr_rpc_npc_hit.cpp:218` reference (an example of the `g_pGameLevel` guard).
