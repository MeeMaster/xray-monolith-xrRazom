# Physics-prop push sync — iteration journey

## Why this doc

We spent ~3 sessions iterating on co-op pushing of physics props (barrels, boxes,
crates). The space is bigger than a single bug fix — it touches engine-side ODE
contact, our impulse replication, drift correction, and player-physics asymmetry
between local actor and proxy. This file records the path so future-us doesn't
re-derive the same wrong turns.

## The fundamental problem

Two players push the same physics prop. We need it to look the same on both
screens (and any third peer's screen). ODE is non-deterministic across machines
even with identical inputs. Standard MP solutions:

| Approach | Pros | Cons |
| --- | --- | --- |
| **Replicate state** (position+quaternion every tick) | Pixel-identical | Snappy / framey on receiver when broadcast rate < frame rate |
| **Replicate impulses** (events) | Smooth via local ODE | Diverges over time, doorways/friction trip it up |
| **Host-authoritative ODE + state stream** | Always consistent | High bandwidth, no peer agency, "remote ODE" feel |
| **Peer-authority during active push** | Pixel-identical during push | Multi-pusher arbitration, ownership transfer churn |

xrMPE picks **replicate impulses** with visible "kick"-style replication. We
followed the same pattern.

## The asymmetry that keeps biting us

**Peer's local actor** is a dynamic ODE body (mass ~70-80 kg) with a real
velocity. When it contacts a prop, ODE penetration resolution transfers
momentum — peer's barrel actually feels pushed.

**Host's proxy of peer** (`CProxyStalker`) is kinematic-driven: each frame
`PLAYER_STATE` arrives, we teleport the proxy to the new position. ODE sees
zero velocity (instantaneous teleport, no integrated linear velocity), so
contact between proxy and prop barely transfers any momentum.

→ Peer's barrel gets pushed by **local ODE + replicated kicks**; host's barrel
gets pushed by **replicated kicks alone** (proxy ODE push is negligible). The
two sides diverge by 30 cm to 1+ m over a few seconds of sustained pushing.

This asymmetry drove most of the symptoms we saw.

## Iteration timeline

### 1. Original (sessions before the journey)

- Per-frame `PHYS_STATE_BULK` from host at distance-tiered rate (75 Hz NEAR)
- `PHYS_IMPULSE` for shots/explosions
- Peer's bulk handler did **hard `set_State`** snaps when drift > 50 cm

**Symptom**: 50 cm "teleport" jumps on peer when peer pushed a barrel and host's
state was slightly behind.

### 2. Tiered broadcast + faster peer-side push detect

- Kept tiered broadcast, sped up peer's push detect to host-rate
- Asymmetric correction gains (peer K=1.0, host K=5.0)

**Symptom**: smooth normal pushes but "draggy" feel on peer, and when host's and
peer's ODE diverged genuinely (e.g., proxy walked barrel over slope on host but
not on peer) the snap returned.

### 3. Kicks pivot (xrMPE-style) — `lets-pivot-melodic-moler.md`

- `detect_contact_push` runs on both sides, computes pusher's velocity from
  position delta, fires a `PHYS_IMPULSE` to remote with `bone_id = 0`
- Local apply via `shell->applyHit` so pusher feels immediate response
- `PHYS_STATE_BULK` drops to drift-heartbeat rate
- `PUSH_DEBOUNCE_MS = 350` per object → ~3 Hz visible "kick" cadence

**Symptom**: visible thumps work on remote side but pusher's screen still has
real-actor ODE penetration push **on top of** the local kick → double-push,
twitchy feel.

### 4. Local apply removal

- Removed `shell->applyHit` in `detect_contact_push` (only replicate)
- Idea: pusher's ODE contact already shoves the barrel; don't double-shove

**Symptom**: pusher's screen smooth, but the asymmetry (real-ODE on peer,
kinematic-proxy on host) caused 30 cm – 1 m drift, the bulk handler chased,
"snap back" feel.

### 5. PHHit Strike spam discovery

`CPhysicsShellHolder::PHHit` was firing for **every ODE contact frame** when
peer's avatar leaned against a prop (`eHitTypeStrike`, ~75 Hz), and each fire:
- Did a local `applyHit` on the prop (engine-driven ODE response)
- Called `xrr_on_phys_impulse` → flooded the wire at 75 Hz

This was the source of the "twitching even from a single push" symptom we
chased for two iterations. Fix: in `PHHit`, skip both local apply AND
replication for `eHitTypeStrike` on physics props when `xrr_session_active()`.

`Bullets / explosions / fire-wounds` still flow through `PHHit` at their
natural per-event rate — Strike is the only branch that's character-contact.

### 6. Actor mass-shrink contact filter (current architecture)

The "make actor pass through props" idea was rejected (visual clipping). The
"keep collision but stop momentum transfer to the prop" idea won.

Implementation in `actor_phys_prop_filter_cb` (xrr_physics_sync.cpp):
- Installed on both `CActor::reinit` (local player) and
  `CProxyStalker::net_Spawn` (host's proxy of peer)
- When character contacts a physics prop:
  1. Save the character's current `dMass` in `g_saved_actor_masses`
  2. Set character mass to **0.001 kg** via `dBodySetMass` (sphere total)
  3. ODE's contact impulse `μ = m_a × m_p / (m_a + m_p) ≈ m_a = 0.001`, so
     prop's Δv from contact ≈ **2 × 10⁻⁵ × v_rel** — effectively zero
  4. Actor still stops at prop (lighter body takes all the impulse)
- Engine hook `xrr_phys_post_step()` (declared in `xrr_engine_bridge.h`,
  implementation in `xrr_physics_sync.cpp`, called from `CPHWorld::Step` just
  before `dJointGroupEmpty`) restores all saved masses each step

Result: avatars stop solidly at props, props don't move from contact, only our
debounced kicks move them. **Symmetric on both sides.**

`bool xrr_session_active()` added to bridge — callback is a no-op outside an
xrr session, so single-player physics is unchanged.

### 7. Kick application point evolution

We oscillated several times. The geometry of `applied_pos`:

- **`pusher.position` (pusher.xz + pusher.y)**: horizontal lever produces
  Y-axis (vertical) torque → box spins around vertical when pushed straight
- **`(prop.xz, pusher.y)`**: zero horizontal lever, only vertical → forward
  tipping torque (good for barrels rolling, but for boxes the front edge digs
  into the floor when tipping, increasing friction)
- **`prop.COM` (current)**: zero lever everywhere, pure translation → no
  tipping, clean slide. Barrels still roll because ODE friction at the
  cylinder's contact patch converts translation to angular velocity naturally.

### 8. Walking-intent override (current)

ODE contact constraints + mass-shrink filter mean the actor is **stopped at
the prop surface**: their `actor->Position()` barely changes between frames
even while they're holding W. We compute push speed from position delta, so
it collapses to ≈ 0.2 m/s → tiny kicks → "gripping" feel.

Fix: in `detect_contact_push`, when actor's `MovingState() & mcAnyMove` is
nonzero, override the measured speed/direction with **walking intent**:
- Speed floor by state: 1.5 (walk) / 3.0 (accel) / 5.0 (sprint) / 1.0 (crouch)
- Direction = camera-forward via `actor->XFORM().transform_dir(local_dir)`,
  where local_dir is `(strafe_x, 0, fwd_z)` built from `mcFwd/mcBack/mcLStrafe/mcRStrafe`

The override only fires if intent_speed > measured_speed, so free walking
without obstruction still uses real motion.

### 9.5 Mass-derived impulse (constant Δv across weight)

Fixed-magnitude impulses (`impulse = speed × KICK_COUPLING`) had a hidden mass
asymmetry: `Δv = impulse/mass`, so the **same** kick produces wildly different
outcomes:

- 50 kg crate: Δv = 3 m/s (intended)
- 2 kg debris splinter: Δv = 80+ m/s (sent to orbit)
- 200 kg heavy crate: Δv = 0.8 m/s (barely moves)

Replaced with a **Δv-first** model:

```cpp
target_dv   = min(pusher_speed × DV_PER_PUSHER_SPEED, MAX_DV_PER_KICK)
impulse_mag = min(target_dv × prop_mass, MAX_IMPULSE_NS)
```

Now all props get a similar Δv per kick regardless of mass — fragments don't
launch, heavy crates still budge. Wire payload (`impulse_mag`) is computed
per-side from the same prop's mass, so symmetry holds.

Constants:

- `DV_PER_PUSHER_SPEED = 2.0` → walking (1.5 m/s) gives 3 m/s Δv
- `MAX_DV_PER_KICK = 5.0` → sprint cap
- `MAX_IMPULSE_NS = 2000.0` → safety cap for very heavy props

Prop mass is read from `shell->getMass()` (CPhysicsBase virtual method).

### 9.7 "Actor on top of prop" detection (jump/stand suppression)

Push detection was too liberal: any forward motion + prop within range + prop
"in front of" actor (dot-product positive) → fires. That includes:

- Walking on top of a box (forward motion, box below, box in front via dot)
- Jumping onto a box (run-up phase + landing impact)
- Stepping off a box mid-air

The first iteration used `actor.feet_y > prop.y` (assuming `Position().y` is
hip-level, subtract 0.9). That breaks because different entities report
`Position()` at different reference points (feet for some, hip for others,
center for physics objects). It worked for tall barrels but missed knee-high
crates — actor approach with feet at 0 against COM at 0.25 always failed the
check.

**Final two-part guard** in `detect_contact_push`:

1. **Airborne state early-return** — if `mstate_real` has `mcJump | mcFall |
   mcLanding | mcLanding2`, return immediately (no pushes during any vertical
   phase). Position tracking (`m_local_prev_pos`) still updates before the
   check, so next-frame delta isn't a phantom spike.

2. **BBox-based on-top check** per prop — uses `obj->CFORM()->getBBox()` to
   get the prop's actual xz footprint:

   ```cpp
   half_extent  = bbox half-radius (local)
   xz_threshold = max(half_extent.x, half_extent.z) × 0.7  // tighten to "clearly over"
   actor_over_xz = (actor.xz - prop.xz).sq_mag < xz_threshold²
   actor_above_y = actor.y > prop.y
   if (actor_over_xz && actor_above_y) skip;
   ```

   Combining xz-containment AND positive y-delta makes the check independent
   of which entity coordinate `Position()` reports. Actor standing on top
   satisfies both. Actor next to the prop's side fails xz-containment. Actor
   on a ramp above the prop satisfies y-delta but not xz-containment.

### 9. Local-kick grace window for drift correction

Even with both sides applying identical kicks, the bulk handler can fight a
fresh local kick during the network round-trip:

1. T=0: peer applies local kick → peer's box advances
2. T=0+ε: host hasn't received the kick yet, broadcasts pre-kick state
3. T=ε: peer's bulk handler sees the stale state, applies a drift correction
   that **pulls peer's box backward** — box tumbles/feels resistive

Fix: `XrrPhysBroadcast::last_local_kick_ms(id)` accessor, and the bulk handler
**skips mid-range drift correction** for 600 ms after our last local kick on
that object. Snap path (>1.2 m or >60°) still fires for catastrophic divergence.

The map is the existing `m_push_debounce` — `detect_contact_push` already
stamps `now` into it on every kick.

## Current architecture

```
┌─────────────────────────────────────────────────────────────────────┐
│  PEER pushes box                                                    │
│                                                                     │
│  Walking-intent override (mcAnyMove + camera dir) →                 │
│    speed = 1.5 m/s, dir = camera-forward                            │
│                                                                     │
│  Every PUSH_DEBOUNCE_MS (150 ms = ~7 Hz):                           │
│    impulse_mag = speed × KICK_COUPLING (120) = 180 Ns at walk       │
│    applied_pos = box.COM (zero torque, pure translation)            │
│                                                                     │
│    shell->applyHit(...)  ← LOCAL apply on peer                      │
│    xrr_on_phys_impulse() ← send PHYS_IMPULSE to host                │
│                                                                     │
│  m_push_debounce[box_id] = now  ← grace-window key                  │
│                                                                     │
└──────────────────────────────────────┬──────────────────────────────┘
                                       │
                                       │ PHYS_IMPULSE (reliable)
                                       ▼
┌─────────────────────────────────────────────────────────────────────┐
│  HOST receives                                                      │
│                                                                     │
│  xrr_handle_phys_impulse(rd, sender):                               │
│    shell->applyHit(...)  ← APPLY locally on host (host's box moves) │
│    mark_interesting()    ← include in next PHYS_STATE_BULK          │
│                                                                     │
│    If host && sender != Invalid:                                    │
│      send_rpc_all_except(sender, PHYS_IMPULSE, ...)                 │
│      ← RELAY to other peers (so peer A↔peer B gets impulse stream,  │
│        not just smeared bulk corrections)                           │
│                                                                     │
└──────────────────────────────────────┬──────────────────────────────┘
                                       │
                                       │ PHYS_STATE_BULK (unreliable, distance-tiered)
                                       ▼
┌─────────────────────────────────────────────────────────────────────┐
│  PEER bulk handler                                                  │
│                                                                     │
│  For each object_id in bulk:                                        │
│    error = host.pos - local.pos                                     │
│    qdot  = quaternion dot product                                   │
│                                                                     │
│    if error < 40 cm AND qdot > 0.92: skip (dead zone)               │
│    if last_local_kick_ms(id) within 600 ms AND not snap_zone: skip  │
│      ← grace window: don't fight our own fresh kick                 │
│                                                                     │
│    Time-gate: 50 ms mid-range, 100 ms snap                          │
│                                                                     │
│    Mid-range (40 cm – 1.2 m): shell->applyImpulse(toward_host, K)   │
│      ← ODE-natural soft pull, K=1.5, capped at 2.0                  │
│    Snap (>1.2 m or qdot<0.5): partial set_State blend (40% pose +   │
│      40% velocity) — only path that ever touches body state         │
│                                                                     │
└─────────────────────────────────────────────────────────────────────┘
```

## Engine-side modifications

| File | Function | Purpose |
| --- | --- | --- |
| `src/xrGame/PhysicsShellHolder.cpp` | `PHHit` | Skip both local apply AND replication for `eHitTypeStrike` on physics props when in xrr session. Bullets / explosions still flow through. |
| `src/xrPhysics/PHWorld.cpp` | `CPHWorld::Step` | Single-line call to `xrr_phys_post_step()` before `dJointGroupEmpty`. Restores actor masses set by the contact filter. xrPhysics is a static lib so the linker resolves the extern symbol. |
| `src/xrGame/Actor.cpp` | `CActor::reinit` | Calls `xrr_install_actor_prop_filter(character_physics_support()->movement())`. |
| `src/xrGame/xrRazom/player/xrr_proxy_stalker.cpp` | `net_Spawn` | Same install for the proxy. |

Bridge functions added to `xrr_engine_bridge.h`:

- `bool xrr_session_active()` — gates the contact callback
- `void xrr_install_actor_prop_filter(CPHMovementControl*)` — installs the
  `actor_phys_prop_filter_cb` ODE contact callback
- `void xrr_phys_post_step()` — restores actor masses each step

## Tuning constants (current state)

In `src/xrGame/xrRazom/sync/xrr_physics_sync.cpp`:

```cpp
static constexpr float DV_PER_PUSHER_SPEED = 2.0f;    // Δv per pusher m/s
static constexpr float MAX_DV_PER_KICK     = 5.0f;    // sprint cap
static constexpr float MAX_IMPULSE_NS      = 2000.0f; // heavy-prop safety
static constexpr u32   PUSH_DEBOUNCE_MS    = 175;     // ~5.7 Hz cadence per object
static constexpr float PUSH_MIN_SPEED      = 0.2f;    // m/s
static constexpr float PUSH_RANGE_SQ       = 1.2f * 1.2f;
```

Walking-intent speeds in `detect_contact_push`:

- 5.0 (sprint), 3.0 (accel), 1.5 (walk), 1.0 (crouch)

Drift correction in `xrr_handle_phys_state_bulk`:

- `DEAD_ZONE_SQ = 0.40²` (40 cm)
- `SNAP_SQ = 1.2²` (1.2 m)
- `QUAT_DEAD_ZONE = 0.92` (~23°)
- `QUAT_SNAP = 0.50` (~60°)
- `SNAP_LERP = 0.40` (40% blend per applied step)
- `DRIFT_SPRING_K = 1.5`, `DRIFT_IMPULSE_CAP = 2.0`
- `DRIFT_INTERVAL_MS = 50` (20 Hz cap), `SNAP_INTERVAL_MS = 100`
- 600 ms grace window after local kick

## Lessons learned (don't re-derive these)

1. **Engine `PHHit` Strike replication was the biggest secret problem.**
   Whenever the user reported "twitching", check the wire impulse rate first.
   If it's 75 Hz / sustained, the engine path is firing, not our debounced
   path. We now gate that for physics props in xrr sessions.

2. **`shell->applyHit` at any non-COM point uses
   `dBodyAddForceAtRelPos(body, fx, fy, fz, body_pos - m_mass_center)`.**
   The position argument is **body-local-rotated** by ODE. For a lying barrel
   rotated 90°, a world-frame Y offset gets reinterpreted as the body's local
   Y, which after rotation points in a different world direction → unexpected
   torque axis. This bit us as the "lying barrel jumps along its model-up
   axis" symptom. For pure-COM application, use `shell->applyImpulse(dir, val)`
   which routes through `dBodyAddForce` (no position involved).

3. **`Actor->Position()` between frames is contact-clamped.** When you hold W
   against a wall, your reported position barely advances — *not* a position
   sync issue, just ODE doing its job. Use `MovingState()` for walking intent
   when you need the desired velocity instead of the achieved one.

4. **`CPHElement::setMass` in vanilla xRay updates `m_mass` but never calls
   `dBodySetMass` on the actual body.** We fixed this engine bug in
   `src/xrPhysics/PHElement.cpp` (2-line addition: call `dBodySetMass` after
   `calculate_it_data` when the body is active and not flagged fixed). This
   matters when CPHElement-based code paths reassign mass during the body's
   lifetime — without the fix, the simulation continues with the original
   mass.

5. **Apply-at-COM (`obj->Position()`) is the right default** for pure
   translation. Vertical lever for tipping looks natural on barrels but
   causes boxes to catch their front edge on the floor when tipping forward,
   increasing friction. Cylinders roll naturally from ground-contact friction
   even with no torque applied — ODE's friction constraint converts
   translation to angular velocity automatically.

6. **Velocities in the snap-blend are dangerous to write.** When
   `set_State` is called with `linear_vel = host's reported vel`, ODE
   immediately replaces the local body's velocity — which can be in conflict
   with whatever the body was about to do that step. This was the "barrel
   tries to roll wrong direction" symptom. Snap-zone blend now uses 40 %
   velocity lerp (not 100 %), and mid-range correction uses
   `shell->applyImpulse` instead of `set_State` so velocity isn't stomped
   at all.

7. **STogether and xrMPE don't tune prop mass in configs.** Audited by the
   `stogether-diff` agent. The only mass-related override in either is
   `ph_mass = 80` on the MP actor entity (= vanilla default). So config-side
   fixes are not on the table; everything has to be in the sync layer.

8. **The grace window matters.** Drift correction at the broadcast rate
   (which can be 75 Hz on NEAR-band props) will absolutely fight a fresh
   local kick during the round-trip window where host's bulk is "stale"
   relative to the pusher's local state. 600 ms covers most network jitter
   + at least one post-kick bulk arriving back to the pusher.

## Open / partially-resolved issues

- **Heavy props with high ODE friction can still feel resistant** — pushing a
  ~100 kg crate gives `Δv ≈ 1.5 m/s` per kick which friction can kill in
  ~50 ms, scooting only 3-4 cm. At 7 Hz this is ~25 cm/sec push speed, which
  feels slow. We just raised `KICK_COUPLING` to 120 to compensate. If still
  too slow, options are: raise coupling further (Δv per kick gets visibly
  spike-y above ~5 m/s), or look at the props' material friction settings
  in `gamemtl.xr` / surface params.

- **Pure-COM kicks lose barrel tipping** — barrels no longer visibly tip into
  the push direction; they slide and the ODE friction at the contact patch
  rolls them. This looks natural for rolling forward but loses the dynamic
  "lean into the push" feel. If we want barrel tipping back specifically for
  cylinders/explosives, can selectively apply at (prop.xz, pusher.y) for
  `CExplosiveItem` and at COM for everything else.

- **Walking intent uses fixed speed values (1.5/3/5/1)** — not read from the
  actor's actual `Walk_*` velocity LTX settings. Probably fine; mods that
  tweak walking speed wouldn't dramatically change push feel.

- **The `dContactSlip1/2`, `Motion1/2/N`, `SoftCFM`, `BounceVel` surface
  parameters were not explored** in depth. ODE has many knobs on the dContact
  itself that we never tweaked beyond the defaults. If the mass-shrink
  approach proves too coarse, those would be the next exploration.

- **Sleep / freeze interaction.** `xrr_is_item_frozen` short-circuits PHHit;
  we haven't verified that the freeze path doesn't interfere with kicks
  during sustained pushing of objects that are eligible for freezing (settled
  items). Probably fine — kicks are reliable PHYS_IMPULSE, the handler
  applies them before checking freeze status — but worth keeping in mind.

## File reference

Core push/sync logic:
- `src/xrGame/xrRazom/sync/xrr_physics_sync.cpp` — broadcaster, detect, bulk
  handler, contact callback, post-step, kick application
- `src/xrGame/xrRazom/sync/xrr_physics_sync.h` — broadcaster class, install
  functions, last-kick accessor

Engine seams:
- `src/xrGame/PhysicsShellHolder.cpp` — PHHit Strike gate
- `src/xrPhysics/PHWorld.cpp` — post-step hook for mass restore
- `src/xrPhysics/PHElement.cpp` — setMass propagation fix (engine bug)
- `src/xrGame/Actor.cpp` — install filter on local actor
- `src/xrGame/xrRazom/player/xrr_proxy_stalker.cpp` — install filter on proxy

Bridge:
- `src/xrGame/xrRazom/core/xrr_engine_bridge.h` — `xrr_session_active`,
  `xrr_install_actor_prop_filter`, `xrr_phys_post_step`
- `src/xrGame/xrRazom/mirror/xrr_mirror_registry.cpp` — `xrr_session_active`
  implementation

---

## Phase 2: Pivot to host-authoritative kinematic (2026-05-23)

Everything above this point is the **symmetric-ODE + kicks + drift correction**
era.  We hit a wall: each fix exposed another edge case (off-axis pushing
rotation divergence, settled-state asymptotic misalignment, jumping on
synced boxes), and patching them piecewise was diverging.  The honest
problem statement: **two independent ODEs cannot agree given the same
inputs over time** — float-order, contact ordering, friction integration
all diverge.  Every layer was asymptotic against that; none eliminated it.

The architectural pivot: **host runs ODE on props authoritatively; peer
plays back host's state stream via snapshot interpolation**.  Cost is
~100 ms perceived input lag for the pusher; benefit is divergence
vanishes by construction.  Same model the telekinesis subsystem already
uses for grabbed props.

### What got disabled (Phase 1 = "route around")

- `detect_contact_push` in both ticks — kicks no longer fire
- `xrr_install_actor_prop_filter` on `CActor::reinit` and
  `CProxyStalker::net_Spawn` — mass-shrink filter no longer installed
- The drift correction + FLAG_SETTLED snap + on-top guard + kick grace
  window in `xrr_handle_phys_state_bulk` — replaced by a single
  `push_kinematic_snapshot` call per inbound entry

### What got plumbed up (the kinematic interp pipeline)

The `push_kinematic_snapshot` / `apply_kinematic_interp` pair in
`xrr_physics_sync.cpp` was **fully implemented but never invoked** before
this pivot.  We:

- Routed `xrr_handle_phys_state_bulk` non-tele entries through
  `push_kinematic_snapshot(id, host_pos, host_quat, shell)`.  This stores
  prev/curr snapshots in `m_kin_snapshots`, one-shot Disable()'s the
  body via `m_body_disabled` set, and lets ODE never integrate the prop
  on peer.
- Wired `apply_kinematic_interp()` into `on_peer_tick` so it runs each
  peer frame.  Snapshot interpolation between (n-1) and (n) at
  `now - INTERP_DELAY_MS` (100 ms).
- Seeded `xrr_handle_join_phys_objects` with a `push_kinematic_snapshot`
  after the existing `set_State` so newly-joined peers immediately
  disable their prop bodies and have a starting snapshot.

### Kinematic-interp bugs surfaced during testing

#### Bug A: 20 cm float above ground after pushing a prop

Initially the kinematic-interp used `shell->SetGlTransformDynamic(m)` +
`psh->XFORM().set(m)` to position the body.  **Symptom**: peer-side prop
ended up ~20 cm above the ground after any push.

**Root cause**: a wire-format / API mismatch around the mass-center offset.
- Host transmits `state.position` from `sync->get_State()`, which calls
  `CPHElement::GetGlobalPositionDynamic` — raw `dBodyGetPosition` (**COM-
  space**, no mass-center offset).
- `CPhysicsShell::SetGlTransformDynamic` interprets its input matrix as
  **bone-space**: it calls `GetGlobalTransformDynamic` (which DOES apply
  `MulB43InverceLocalForm`) to compute a delta, then applies it.  So
  feeding COM-space data to a bone-space setter offsets the body by
  `m_mass_center` per step.
- Math: peer's body COM ends up at `TRUE_COM + m_mass_center`.  For a box
  with `m_mass_center.y ≈ +half_height` (~15-20 cm), this is the observed
  float.

**Fix**: replaced the `SetGlTransformDynamic + XFORM().set` pair with
`sync->set_State(...)` (which uses `SetGlobalPositionDynamic` — direct
COM-space) plus `shell->InterpolateGlobalTransform(&bone_xform)` for the
render-side `XFORM` (correctly applies the bone-space offset).

#### Bug B: prop rolls into the ground after rolling off the road edge

Same root cause as Bug A.  When a box rotates 180°, the inverse mass-
center offset in `MulB43InverceLocalForm` rotates with it and now adds
NEGATIVE Y — pushing the body below ground.  Fixed by the same change to
sync->set_State.

#### Bug C: Peer push deadlock — host's barrel doesn't move

After A/B were fixed, peer pushing a barrel produced NO motion on host.
**Root cause chain**:

- Peer's actor's body is real ODE — when blocked by peer's (kinematic-
  disabled) barrel geom, ODE penetration resolution slows the actor to
  ~0 velocity even with W held.
- PLAYER_VEL transmission used `GetCharacterVelocity()` — the achieved
  velocity, which collapses to 0 against an immovable obstacle.
- Host's proxy receives velocity = 0 → contact with host's barrel
  transfers no momentum → host's barrel doesn't move → peer's barrel
  position doesn't update via state stream → peer's actor stays blocked.
  Deadlock.

**Fix**: ported the walking-intent override from Phase 1's
`detect_contact_push` to the PLAYER_VEL writer in `xrr_player_sync.cpp`.
Reads `MovingState()` keys, builds local intent direction (mcFwd/Back/
Strafe), transforms by actor `XFORM`, applies walking speed.  If intent-
magnitude exceeds achieved, override the transmitted velocity (preserving
Y for gravity).  Verified via `INTENT` log entries — when blocked,
override fires and transmits 1.5 m/s instead of 0.05.

#### Bug D: Box only pushes once, then sticks

After A/B/C, peer could push boxes briefly, but they "stuck" after a
fraction of a second.

**Root cause chain** (took several diagnostic iterations to unpack):

1. Initial hypothesis — `CPHDisablingFull::Disabling()` sleeping the box
   body via `dBodyDisable`.  Fix: added `dBodyEnable(other_body)` in the
   proxy's contact callback.  **Helped slightly but didn't resolve.**

2. Second hypothesis — the box's CPHObject is `deactivate()`'d separately
   from the ODE body's enable state.  ph_world only steps active
   CPHObjects.  Confirmed via diagnostic log showing `box_f` (force
   accumulator) growing to **100+ kN** while `box_v` stayed at 0 — ODE
   was accepting `dBodyAddForce` calls but not integrating the body.
   Fix: also call `CPHObject::activate()` in the contact callback.
   **Helped intermittently — box would fly briefly when activation
   succeeded, then stick again as the disabling tracker re-deactivated.**

3. Third approach (current) — bypass force accumulation entirely.  Use
   `dBodySetLinearVel` to **directly equalize** the box's velocity-along-
   push-direction to the proxy's velocity.  No accumulation problem,
   bounded.  Velocity is clamped — only set if target > current, so
   faster-moving boxes aren't slowed.  **Status: improved but not fully
   resolved.**  Logs show box velocity reaching 3+ m/s in push direction,
   but user reports residual sticking — likely a combination of:
   - Box deceleration between contacts (friction acts in the gap between
     proxy contact frames, box drops to 0 before next contact)
   - Push-direction vs. contact-normal mismatch (box ends up moving
     sideways from the actual push when geometry / friction conspire)
   - The "from standing position" case specifically — initial proxy
     velocity may be below the 0.5 m/s threshold gate for the velocity
     override, so first contact does nothing
   - Possibly residual interaction with `CPHDisablingFull` that
     occasionally pauses ph_world stepping of the body

Final tuning: `PUSH_MULTIPLIER = 2.0`, `MAX_PUSH_SPEED = 5.0 m/s`.
Walking (1.5 m/s) → target box speed 3 m/s.  Sprint (5 m/s) → 5 m/s
(capped).  Unphysical (boxes shouldn't move faster than the pusher) but
matches game-feel expectations.

**Bug D is in "improved but not solved" state.**  Visual capture
(`C:/Users/riabk/Videos/Desktop/Desktop 2026.05.23 - 16.39.07.04.DVR.mp4`
00:45-00:55) confirms host-side box stays nearly stationary despite log
showing `box_v` reaching 3+ m/s after our velocity-equalization sets it.
There's a gap between what we set and what visibly renders / persists.

Hypotheses to investigate next:

- **Post-step velocity reset**: our contact callback sets `box_v = 3`,
  but ODE's constraint solver or `CPHDisablingFull` may zero it after
  the step.  Need a `PROXY-POSTSTEP` log to see the box's velocity
  AFTER `dWorldStep` (currently we log it AT contact-callback time,
  which is pre-step).
- **Direction mismatch**: we equalize velocity along proxy's velocity
  direction, but ODE's contact constraint operates along the contact
  NORMAL.  If push direction ≠ normal direction, constraint may fight
  our applied velocity.  Try equalizing velocity along the NEGATIVE
  contact normal instead.
- **Contact softness (CFM/ERP)**: very soft contacts let the proxy
  penetrate the box without transferring much momentum.  Inspect
  `c->surface.soft_cfm/erp` for proxy↔prop contacts; possibly stiffen.
- **Actor XFORM vs camera yaw mismatch on host**: peer's intent dir is
  derived from `actor->XFORM().transform_dir`.  If actor body yaw on
  HOST'S PROXY doesn't match peer's camera yaw, the transmitted push
  direction is rotated incorrectly.  Investigate with a log of
  intent_world vs actor's true facing on peer side, and what proxy
  ends up oriented as on host side.

**Quick mitigations to try first:**

- Drop the 0.1 m/s velocity gate entirely (always equalize when contact
  fires and proxy has any velocity)
- Equalize along contact NORMAL not proxy velocity
- Brief "push residual" window — set velocity for 100 ms after last
  contact ends, so box doesn't decelerate to 0 between contact frames

### Lessons learned from the pivot (don't re-derive these either)

1. **Symmetric ODE is structurally non-convergent.**  Two independent
   ODE simulations CAN NOT agree given matching inputs over time.  The
   journey doc's pre-pivot "iteration N+1" pattern was patching this
   asymptote.  If we hit divergence symptoms again in the future, the
   architectural answer is "one authoritative simulator" — never
   "another correction layer".

2. **xRay's wake/disable layers don't map 1:1 to ODE's.**  Body state
   has THREE dimensions in this engine:
   - `dBodyIsEnabled` (ODE's sleep state)
   - `CPHObject::is_active()` (membership in ph_world's active step
     list)
   - `CPHDisablingFull::m_disabled` (xRay's disabling-tracker verdict)

   All three must be addressed to wake a "stuck" body.  Calling
   `dBodyEnable` alone is necessary but not sufficient.

3. **`dBodyAddForce` accumulates while a body is non-stepped.**  If
   ph_world isn't stepping the object (CPHObject deactivated), force
   accumulators just grow.  When the object is later activated, all the
   accumulated force releases at once → "fly briefly then stop"
   symptom.  Use `dBodySetLinearVel` for direct, bounded velocity
   application when you need predictable behavior independent of step
   state.

4. **Wire format is COM-space, not bone-space.**  `sync->get_State` /
   `sync->set_State` operate in COM-space (raw `dBodyGetPosition` /
   `dBodySetPosition`).  `SetGlTransformDynamic` / `GetGlobalTransform-
   Dynamic` operate in bone-space (with `MulB43InverceLocalForm`).
   These don't compose — feeding one's output to the other offsets by
   `m_mass_center`.  Pair them correctly OR use `set_State` everywhere
   (recommended).

5. **Walking-intent override is universal across the sync layer.**  Any
   code that reads peer actor velocity (`GetCharacterVelocity`) and
   transmits it must apply the intent override or it'll collapse to 0
   against blocked-actor states.  Currently applied in two places:
   `detect_contact_push` (legacy, dead) and PLAYER_VEL writer (active).

### Current architecture (post-pivot)

```text
PEER pushes box                       HOST                            ALL OTHER PEERS
───────────────                       ────                            ──────────────
Actor presses W →                                                     
intent override                                                       
fires → PLAYER_STATE                                                  
sends vel = 1.5 m/s ──────────────→  Proxy velocity-fed to 1.5        
                                     SetAcceleration too               
                                                                       
                                     ODE step on host:                
                                       proxy_geom contacts box_geom   
                                       → proxy_contact_log_cb fires:  
                                         - CPHObject::activate()      
                                         - dBodyEnable(box)           
                                         - dBodySetLinearVel(box,     
                                             proxy_v × 2, cap 5 m/s)  
                                     Host's box now moving at 3 m/s   
                                                                       
                                     Host broadcasts PHYS_STATE_BULK  
                                     with new box position ──────────→  push_kinematic_snapshot
                                                                       (id, pos, quat, shell)
                                                                       → shell->Disable()
                                                                       → snapshot stored
                                                                       → apply_kinematic_interp
                                                                         each peer tick lerps
                                                                         body+geom to host pos
                                                                       
                                                                       Peer's actor sees box
                                                                       slide forward ~100ms
                                                                       behind real-time
```

### What stays from Phase 1 (still in tree, mostly dead)

- `detect_contact_push` body — kicks not called from on_host_tick or
  on_peer_tick, but the function and its `PUSH_DEBOUNCE_MS` /
  `DV_PER_PUSHER_SPEED` constants remain.
- Mass-shrink filter `actor_phys_prop_filter_cb` + `xrr_install_actor_
  prop_filter` + `xrr_phys_post_step` engine hook — install sites
  commented out, function bodies still compile.
- `FLAG_SETTLED` wire bit + the `host_settled` parse — present but
  ignored by the new bulk handler.
- Drift correction constants and code path — never reached for non-tele
  props.
- `is_character_on_top`, `is_character_near`, `m_push_debounce`,
  `last_local_kick_ms` — all unreferenced.

A Phase 2 cleanup pass would remove all of the above plus the
`xrr_phys_post_step` call in `CPHWorld::Step` and the bridge
declarations.  Holding off until the new architecture is stable.

### Active diagnostic instrumentation

Three log lines support the current debugging cycle:

- `INTENT` (peer-side, in PLAYER_STATE writer) — `ms`, achieved velocity,
  intent speed, intent dir, override fired/not, sent velocity.  Fires
  ~1 Hz while peer is pressing movement keys.  Tells us if the intent
  override is producing the expected velocity.
- `PROXY-VEL` (host-side, in `ai_stalker.cpp` velocity-feed) — id,
  velocity vector, source (`PLAYER_VEL` from network or `NET-delta`
  fallback).  Fires ~1 Hz per moving proxy.  Tells us the velocity the
  proxy is being driven with.
- `PROXY-CONTACT` (host-side, in `proxy_contact_log_cb`) — prop id,
  contact depth, normal, proxy speed, box velocity, accumulated force,
  enabled state.  Fires ~2 Hz per prop in contact.  Tells us whether the
  push pipeline (activate → enable → velocity-equalize) is producing
  motion on host's authoritative box.

### Updated tuning constants

In `proxy_contact_log_cb` (xrr_physics_sync.cpp):

- `PUSH_MULTIPLIER = 2.0` — box pushed at 2× proxy walking speed
- `MAX_PUSH_SPEED = 5.0 m/s` — cap on transferred velocity

In intent override (xrr_player_sync.cpp):

- Walking 1.5, accel 3.0, sprint 5.0, crouch 1.0 (matches Phase 1
  detect_contact_push values)

### Open issues post-pivot

- **Peer-side actor feel during push**: ~100 ms input lag (interp delay)
  is a real cost.  When peer presses W against a box, peer's actor is
  blocked locally and the box doesn't visibly move until host's update
  arrives ~100 ms later.  Felt as "slight stickiness" at the start of
  any push.  Could be reduced by lowering `INTERP_DELAY_MS` at the cost
  of more extrapolation, or worked around with a brief client-side
  prediction of the push.

- **PUSH_MULTIPLIER feel**: at 2.0× with cap 5.0 m/s, walking pushes
  feel "punchy" but sprint pushes are clamped to walking-push equivalent.
  May want to raise cap for sprint to feel more impactful.

- **Phase 2 deletion pass**: hundreds of lines of now-unused code from
  the symmetric-ODE era.  Should be deleted once the kinematic pivot is
  proven stable in a few sessions of testing.

---

## Phase 3: Post-pivot destruction iteration (2026-05-24)

The Phase 2 pivot eliminated divergence and the FLAG_SETTLED snap-break
mode.  Walking pushes worked smoothly across both screens.  A follow-up
session surfaced new destruction modes — different mechanism, same
asymmetry root.

### Symptoms

- Crates occasionally broke under sustained walking push (visible host-
  side, peer's local kinematic copy snaps to the broken state via the
  kinematic interp).
- **Slingshot break**: peer's path lurched (around a stack of crates,
  through a doorway), mirror momentarily snapped through the lurch via
  TryPosition's sub-step, slammed any crate in the way at phantom-
  velocity, ejected it at 3+ m/s with destructive Y-component.
- **Chained break**: peer pushes crate A toward crate B, walks around
  between them, mirror lags + keeps pushing A, A breaks, mirror gets
  pulled forward to peer's new pos by TryPosition, slams B en route.

Log evidence from [`xray_riabk.log:5065`] (2026-05-24): mirror's
`PROXY-CONTACT` reported `proxy_v=15.30 m/s` during a TryPosition
sub-step, then a different crate showed `box_v_mag=4.62` with
`box_v=(2.51, -1.48, -3.88)` — clear penetration-resolution ejection.

### Sub-iteration: damage-callback cushion

Added `xrr_mirror_cushion_suppress(damager_id, our_id, our_bone_id)` in
`xrr_physics_sync.cpp` and called it from
`CPHCollisionDamageReceiver::CollisionHit` right after the existing
`xrr_is_peer_kinematic_prop` check.  Suppresses contact-damage events
when the damager is a player-dummy mirror and relative velocity is
below threshold.

**Gate function evolution:**

- v1 used `dBodyGetLinearVel` on the mirror body — failed because
  TryPosition writes 15 m/s sub-step velocity into that same field
  while contacts fire.  Cushion saw 15 m/s, allowed the hit, crate
  broke.
- v2 gates on `max(peer_intent_xz, prop_speed)`.  Peer's PLAYER_VEL
  (`g_proxy_intent_vel`) is immune to host-side sub-step phantoms; the
  prop's stored ODE velocity reflects real momentum.  Walking push:
  intent=1.5, prop≈1.5, max=1.5 < 3.5 → suppress.  Sprint or thrown-
  prop: max ≥ 5 → allow.  Diagnostic log fires on every call (suppress
  or allow), throttled per-prop at 200 ms.

**Limitation discovered in next test**: logs from the post-fix session
showed **zero `CUSHION` lines** even when crates broke.  The damage
path that breaks crates is NOT going through `CollisionHit` — most
destruction is via the ODE penetration-correction impulse itself
(boxes ejected from a stack and breaking on landing, joint torque
accumulation in `CPHFracture::Update`).  The cushion catches the
narrow subset that routes through the damage callback; the rest needs
a different gate.

### Sub-iteration: leash on intent acceleration

Bounds the "mirror leads peer during push" drift.  Mirror body's intent
velocity advances ahead of `peer.pos` (because peer is locally blocked
by their kinematic crate copy, ~100 ms behind host).  Implemented in
`ai_stalker.cpp` at the SetAcceleration call site:

```cpp
if (xrr_is_player_dummy(ID())) {
    constexpr float LEASH_M = 0.5f;
    Fvector mirror_pos;
    mc->GetPosition(mirror_pos);
    const float dx = NET_Last.p_pos.x - mirror_pos.x;
    const float dz = NET_Last.p_pos.z - mirror_pos.z;
    const float drift_sq = dx*dx + dz*dz;
    if (drift_sq > LEASH_M * LEASH_M) {
        // Cancel only the away-from-peer component of accel.
        const float drift = sqrt(drift_sq);
        const float ux = dx/drift, uz = dz/drift;
        const float along = accel.x*ux + accel.z*uz;
        if (along < 0.f) {
            accel.x -= along * ux;
            accel.z -= along * uz;
        }
    }
}
```

Asymmetric clamp: pushing perpendicular to the leash and retreating
toward peer remain free; only "running further past peer" is canceled.
Bounds drift to ≤ 0.5 m without breaking the push.

**Discussion outcome** during iteration: the leash is acknowledged as a
bandaid — drift is the visible symptom of a deeper architectural
property (host's authoritative crate position vs peer's interp-lagged
view).  Tightening the leash makes drift smaller but doesn't address
the root, and the proper architectural answer is either decoupled push
or a different position-tracking strategy.

### Sub-iteration: depth-bounded ERP + velocity-gated CFM

The largest destruction-prevention win came from rethinking the contact
softness.  The pre-pivot tuning had constant `soft_erp=0.1` +
`soft_cfm=0.003`, sized for shallow walking contacts (1-3 cm).  At
deeper penetration the impulse scaled linearly:

```text
Δv_per_step = ERP × depth / dt
```

A 25 cm desync-wedge (mirror's hull buried inside a stack of crates
because peer.pos lands inside host's currently-pushed crate position)
produced Δv ≈ 2.5 m/s per step → crate ejected at 3+ m/s → destruction.

Replaced with **depth-bounded ERP**:

```cpp
constexpr float K_PUSH   = 0.0015f;   // target Δv per step ≈ 0.15 m/s
constexpr float ERP_MAX  = 0.2f;
constexpr float ERP_MIN  = 0.001f;
const float depth_clamped = std::max(0.005f, c.geom.depth);
float erp_dyn = K_PUSH / depth_clamped;
clamp(erp_dyn, ERP_MIN, ERP_MAX);
c.surface.soft_erp = erp_dyn;
```

Effect: at 1 cm walking contact ERP ≈ 0.15 (push works normally); at
25 cm wedge ERP ≈ 0.006 (same Δv/step, no ejection).  Per-step impulse
on the crate is essentially constant regardless of penetration depth.
The catastrophic ejection mode is killed at the source.

Plus **velocity-gated CFM** for the launched-crate case:

```cpp
c.surface.soft_cfm = (other_speed_sq > 16.0f /* (4 m/s)² */)
    ? 0.5f          // launched — constraint barely fights motion
    : 0.003f;       // normal walking-push compliance
```

A poltergeist-thrown crate or explosion debris keeps its trajectory
when hitting mirror's hull — the contact still fires (damage path
through `DamageReceiverCollisionCallback` still runs, mirror takes the
hit via the existing cushion-suppress gate), but the constraint impulse
is suppressed by factor `1/(1 + 0.5 × 50 / 0.01) ≈ 1/2500`.  Crate
doesn't bounce off the mirror.

### Sub-iteration: cushion-as-driver attempt (regression)

User-proposed direction: eliminate drift entirely by making mirror's
body passive — no intent velocity, no momentum.  Let the cushion's
ERP-driven penetration impulse drive the push autonomously.

Implementation:

- `SetMaximumVelocity(0)` + `SetAcceleration(0, 0, 0)` for player-dummy
  mirrors in `ai_stalker.cpp` (NPC mirrors kept the original drive).
- Leash deleted (no SetAcceleration left to clamp).
- Mirror tracks `peer.pos` via TryPosition alone.

**Result: mirrors got stuck on every prop contact.**  Confirmed in
[`xray_riabk.log:3958+`]: mirror touches crate 13674, `depth=0.009`
frozen, `proxy_v=0.00` frozen, `box_p` constant — no motion in either
body indefinitely.

Two failures combining:

1. **TryPosition guard**: `CPHAICharacter::TryPosition`
   ([`src/xrPhysics/PHAICharacter.cpp:36`]) early-returns when
   `DoCollideObj()` is true (any dynamic contact exists).  With body's
   intent drive removed, no fallback motion source — mirror is pinned
   to peer.pos at the moment of contact and can't advance.
2. **Cushion alone can't overcome friction**: at depth=0.009 m, even
   at `ERP_MAX=0.2` with `cfm=0.003`, per-step impulse ≈ 0.45 N·s →
   effective force ~45 N.  Kinetic friction on a 50 kg crate is
   ~345 N.  The J_vel term (`m_eff × v_rel × factor`) was the dominant
   push force in the original setup; zeroing body velocity removed it.
   Penetration depth can't grow because mirror can't advance, ERP
   impulse can't grow either — deadlock.

**Honest takeaway**: drift can't be cleanly separated from push without
modifying the engine's `DoCollideObj` guard.  Body momentum is what
drives the push AND unsticks the mirror; both are intrinsic to ODE's
contact response.  Pure cushion-as-driver requires friction-clearing
explicit force, which means re-introducing a force application path
either way.

### Open paths at checkpoint

Two viable directions, neither built:

**Path A — "Stuff the cushion"**: add explicit `dBodyAddForce(crate,
intent_direction × F)` inside `proxy_contact_log_cb`, with per-frame
dedup.  Magnitude sized to clear friction (`F ≈ crate_mass ×
intent_speed × 10 ≈ 750 N` at walking).  Crate moves on its own, mirror
unsticks naturally (depth drops to zero → TryPosition succeeds), no
body momentum required → zero drift.  Velocity-gated so launched
crates aren't re-pushed against their trajectory.

**Path B — "Tight leash, body velocity restored"**: revert
SetMaxVelocity=0 / SetAccel=0, drop LEASH_M from 0.5 m to ~0.05 m.
Drift bounded but non-zero.  Pulse-y steady-state (body surges → hits
leash → coasts → repeats).  Simpler change; preserves the
post-Phase-2 destruction protection (depth-bounded ERP still does its
job regardless of body velocity).

### Checkpoint state

In tree, working:

- Phase 2 host-authoritative kinematic pivot.
- Damage-callback cushion (`xrr_mirror_cushion_suppress`) — limited
  coverage (only catches CollisionHit-routed damage).
- Depth-bounded ERP + velocity-gated CFM in `proxy_contact_log_cb` —
  catches the catastrophic ejection mode at the source.
- Mirror cushion-suppress predicate in
  `CPHCollisionDamageReceiver::CollisionHit`.

In tree, broken (cushion-as-driver experiment):

- `SetMaximumVelocity(0)` + `SetAcceleration(0)` for player-dummy in
  `ai_stalker.cpp` — mirrors stuck on every prop contact.
- Leash code removed.

Decision pending: Path A (active force in cushion) or Path B (tight
leash + restored body velocity).  Either reverts the SetMaxVel=0 /
SetAccel=0 change; they differ in whether the push force comes from
explicit application (A) or restored body velocity (B).

---

## Phase 4: Strip + Path C (vanilla-MP-inspired accel transmission) (2026-05-24)

### Branch topology

After Phase 3 settled into a dead-end (tight leash kills push, slack
leash allows corner-destruction, cushion-as-driver gets mirrors stuck),
the work was branched off `develop` for two parallel baselines:

- `physics-pivot` (commit `d565bd53`): Phase 2 pivot + Phase 3 cushion
  improvements working layer.  Body velocity drive, leash, depth-bounded
  ERP, velocity-gated CFM, mirror cushion suppress, walking-intent
  override, m_remote_velocity_active hold all in place.
- `physics-pivot-cushion` (commit `9a115ab1`): same plus the
  cushion-as-driver regression (`SetMaximumVelocity(0)` +
  `SetAcceleration(0)` on player-dummy).  Known-broken; kept as the
  baseline for any future Path A (active-force-in-cushion) exploration.
- `physics-pivot-momentum` (this chapter): a third branch off
  `physics-pivot`, where everything Phase 3 added that doesn't address
  root cause was stripped, and the vanilla-MP remote-actor drive
  primitives were applied.

### Architecture clarification — host-authoritative world, peer-local own-actor

Re-read of vanilla MP code (`Actor_Network.cpp` net_Export / net_Import)
clarified our model vs vanilla.  Vanilla is **state-authoritative on
the server** (server has the canonical history, can correct/reconcile)
but **simulation-authoritative on the client** — peer simulates their
own actor locally, sends position + accel + velocity + full physics
state to the server, server distributes.

Our xrRazom is the same shape for **peer's own actor** (peer-local,
P2P-style) and host-authoritative for **props / NPCs / world**.
Peer's actor on host is a CProxyStalker mirror — reflector, not a
simulation.

This is the asymmetry that makes "fix the push" complicated: in
vanilla MP, peer's actor isn't blocked locally by anything special
when pushing a prop; it just walks freely.  In our model, peer's
actor is locally pinned against the kinematic-mirror crate copy
(heavy mass, body disabled, geom enabled blocks peer motion), so
peer's reported velocity collapses to ~0.04 m/s during attempted
push.  Any sync mechanism that derives mirror body velocity from
peer's reported velocity loses push strength.  Vanilla MP didn't
have this problem because vanilla didn't have host-authoritative
kinematic crates.

### Strip (≈ 715 lines deleted across 10 files)

Removed from `physics-pivot-momentum`:

- Leash (intent-accel clamp in `ai_stalker.cpp`)
- Soft contact tuning (depth-bounded ERP, alignment-gated CFM,
  velocity-gated CFM, soft contact assignment) in
  `proxy_contact_log_cb`
- Mirror cushion suppress (`xrr_mirror_cushion_suppress`) — impl,
  decl, and CollisionHit call site
- Walking-intent override (peer-side velocity replacement in
  `xrr_player_sync.cpp`)
- `m_remote_velocity_active` 200 ms hold (peer-velocity latching
  in `xrr_proxy_stalker.cpp/.h`)
- `xrr_proxy_ms_since_prop_contact` instrumentation + its
  `g_proxy_last_prop_contact_ts` map + bridge declaration
- Dead Phase 1 code: `xrr_make_proxy_heavy`,
  `xrr_install_proxy_prop_filter`, `xrr_install_actor_prop_filter`,
  `actor_phys_prop_filter_cb`, `proxy_prop_contact_cb`,
  `xrr_phys_post_step` (incl. its PHWorld.cpp call site),
  `g_saved_actor_masses`
- `g_proxy_intent_vel` + `xrr_set_proxy_intent_velocity` + the
  `ProxyIntent` struct (intent-velocity tracking table — only
  consumer was the now-deleted cushion / kick code)

Kept (Phase 2 structural):

- `push_kinematic_snapshot` / `apply_kinematic_interp` (peer-side
  kinematic playback)
- `xrr_is_peer_kinematic_prop` + its damage-receiver early-return
- Body-wake logic in `proxy_contact_log_cb` (dBodyEnable,
  shell->Enable, autodisable=0, dBodySetForce 0)
- PROXY-CONTACT + ACTOR-CONTACT diagnostic logs

### Path C as actually wired

Three changes on top of the strip:

**(1) Transmit acceleration, not velocity** — `xrr_player_sync.cpp`
PLAYER_VEL writer now sends `actor->GetMovementSpeed()` (returns
NET_SavedAccel, peer's commanded world-space accel from
`g_cl_CheckControls`).  Wire field name "vel" kept for legacy
compatibility; semantic content is accel.  The walking-intent override
hack becomes redundant because NET_SavedAccel is intent-based by
construction (not collapsed by local blocks).

**(2) Drive mirror via `Calculate(accel, camDir, …)`** —
`ai_stalker.cpp` player-dummy block now calls
`mc->Calculate(received_accel, camDir, 0.f, 0.f, Device.fTimeDelta,
false)` instead of the direct `SetMaximumVelocity + SetAcceleration`.
Same entry point CActor::g_Physics uses locally; internally sets
SetCamDir + MaxVel(|accel|/10) + Acceleration + Jump on the character.
`camDir` derived from `NET_Last.o_torso.yaw/pitch` via `Fvector::setHP`.

**(3) Replace `TryPosition` with `SetPosition`** for player-dummy
mirrors.  TryPosition's `DoCollideObj()` guard
(`PHAICharacter.cpp:36`) refuses to advance the body while any
dynamic contact exists — the stuck-mirror bug.  SetPosition has no
such guard; the body teleports to `NET_Last.p_pos` each frame.  Body
velocity is *not* touched by SetPosition, so accel-driven velocity
from Calculate accumulates across frames toward MaxVel.

### Initial test result and the SetVelocity addition

After Path C as above:

- Push: weak but possible (only when sprint pre-contact built up
  enough body velocity).  Sustained walking push: crate barely moves.
- Jumping onto a crate: still broke the crate.

The jumping destruction analysis (colleague-provided + log
confirmation): mirror body Y velocity drifts under gravity each
ODE step, uncorrelated with peer's real trajectory.  SetPosition
lands the body on the crate top while body has e.g. -5 m/s Y from
accumulated gravity; E_NL in DamageReceiverCollisionCallback reads
the synthetic velocity and produces fracture-grade damage.  Vanilla
make_Interpolation's pairing of `SetPosition(ResPosition)` +
`SetVelocity(SpeedVector)` (Actor_Network.cpp:1324-25) is what
keeps body velocity *honest* — matches peer's real displacement
rate, so E_NL sees authentic motion.

Added per-frame `SetVelocity(SpeedVector)` from snapshot delta
(linear, two most recent NET samples).  Result:

- Jumping onto crate **fixed** — body Y matches peer's real
  trajectory, E_NL no longer reads synthetic damage value.
- Push **regressed further** — proxy_v dropped from 1.5 m/s
  (Calculate-driven) to 0.46-0.93 m/s during sustained walking.
  Full 3D SetVelocity from snapshot clamps body X/Z velocity to
  peer's locally-pinned ~0.5 m/s value each frame, fighting
  Calculate's control_force accumulation.

### Y-only SetVelocity hybrid

Targeted compromise: split the velocity write component-wise.

```cpp
const dReal* cur_vel = dBodyGetLinearVel(body);
const float speed_y = (b.p_pos.y - a.p_pos.y) * 1000.f / float(dt_ms);
dBodySetLinearVel(body, cur_vel[0], speed_y, cur_vel[2]);
```

- Y from snapshot tangent → jump-onto-crate fix preserved.
- X/Z left untouched → Calculate's control_force accumulation
  preserved → push strength returns to Calculate-driven walking
  speed.

### Diagnostic instrumentation (this phase)

Added for side-by-side comparison of peer-push vs host-push on the
same crate:

- `PROXY-VEL` (mirror side, host log) — `id`, accel vector, mag,
  `src=PLAYER_VEL|NET-delta`.  Throttled ~1 Hz when moving.
- `PROXY-CONTACT` (mirror side) — prop_id, depth, normal, proxy_v
  (body XZ speed), box_v_mag, box_p, box_v, en/has_obj/obj_act/
  isl_act flags.  Throttled ~2 Hz per prop.
- `ACTOR-VEL` (host's local actor) — same shape as PROXY-VEL but
  for host's NET_SavedAccel + GetCharacterVelocity.  Throttled
  ~1 Hz when moving.
- `ACTOR-CONTACT` (host's local actor) — same shape as
  PROXY-CONTACT.
- `PROXY-MASS` + `ACTOR-MASS` — one-shot per prop ID, dumps
  `dBodyGetMass` on both sides of the contact pair, plus body
  pointers.

### Test session findings (2026-05-24, post Y-only hybrid)

Same crate (13675), peer push vs host push:

| Source | accel mag | body velocity | crate velocity | crate displacement |
| --- | --- | --- | --- | --- |
| ACTOR-VEL + ACTOR-CONTACT (host) | 27.71 | 2.77-2.10 | 2.35-1.92 | ~5 m in seconds |
| PROXY-VEL + PROXY-CONTACT (peer mirror) | 27.7 (same) | 1.59-5.76 (sprint) | **0.00** | ~0.4 m creep |

Confirmed:

1. Accel transmission honest (27.7 ≈ 27.7).
2. Body velocity now reaches expected magnitudes
   (proxy_v ≈ |accel|/10).
3. Crate response still anemic — only J_pen creep, no J_vel
   transfer.

So the SetVelocity-vs-Calculate gap was closed by the Y-only hybrid,
but a deeper asymmetry remains: same body velocity, same contact
geometry, host's actor moves the crate at 2+ m/s while peer's
mirror moves it 100x slower.

### Open investigation: J_vel collapse on mirror side

Hypothesis space:

- Mirror body mass differs from host actor mass in a way that
  collapses `m_eff = m1*m2/(m1+m2)` (e.g., m_mirror tiny).
  Investigation: `PROXY-MASS` and `ACTOR-MASS` one-shot diagnostics
  added.  Test session pending.
- Character class behavior differs (PHAICharacter vs
  PHActorCharacter) in contact constraint participation.
- ODE island wake / scheduling differs for proxy contacts.
- Residual side effect from one of the stripped pieces (unlikely
  given the strip was thorough; verify if mass diag is normal).

### Intermittent `src=NET-delta` PROXY-VEL lines

Observed in test session: when peer's PLAYER_VEL stream gaps
briefly (>100 ms staleness window), get_remote_velocity() falls
back to NET-snapshot-delta which yields a *velocity* (not accel),
typically 0.22-0.55 m/s.  Calculate then interprets that as accel
→ MaxVel ≈ 0.05 m/s → body decelerates → momentary push drag.
Low frequency (<10% of stream) but real.  Deferred fix: either
widen the staleness window or change NET-delta to skip the
Calculate call entirely.

### Phase 4 checkpoint state

In tree on `physics-pivot-momentum` (uncommitted at the time of
writing):

- Path C drive: NET_SavedAccel transmitted via PLAYER_VEL,
  Calculate-driven body, SetPosition-tracked location.
- Y-only SetVelocity hybrid (Y from spline, X/Z from Calculate).
- ACTOR-VEL / ACTOR-MASS / PROXY-MASS diagnostic logs.
- Jumping-on-crate destruction: fixed.
- Walking-into-crate push: body velocity correct, crate response
  still 100x weaker than host's actor; mass diagnostic pending.

Decision pending: interpret PROXY-MASS / ACTOR-MASS log values.
If mirror mass is degenerate, restore something like the old
`xrr_make_proxy_heavy` (heavy character mass on the proxy so
m_eff ≈ m_crate during contact).  If masses are equal, the
investigation moves to character-class contact handling.

## Phase 5: Mirror push assist (force, velocity, force again), and what the diagnostics finally proved

### Mass diagnostic result

PROXY-MASS line on `physics-pivot-momentum`:

```text
PROXY-MASS mirror_mass=94.0000 prop=13675 prop_mass=100.0000
```

Proxy character mass ≈ host actor mass ≈ 94 kg. Crate mass 100 kg.
`m_eff` between proxy/crate is essentially identical to actor/crate.
The "100× weaker push" asymmetry is **not** a mass problem. The
deferred `xrr_make_proxy_heavy` restoration is unnecessary;
investigation moves to character-class contact handling and the
constraint-solver coupling.

### Attempt A — Direct force-add on the crate from `proxy_contact_log_cb`

New mechanism in `proxy_contact_log_cb` (`xrr_physics_sync.cpp`),
running on host whenever peer's mirror touches a prop:

- Per-frame dedup keyed by `(Device.dwFrame, other_body)` so multiple
  contact points per pair don't compound.
- Compute push direction = contact normal projected to XZ, flipped
  by `bo1` (vanilla `dContact` normal points INTO body 1).
- `rel_proj = (mirror_vel - crate_vel) · push_dir`; gated by
  `PUSH_MIN_REL = 0.5 m/s` so glancing contacts don't fire.
- Apply via `dBodyAddForce(crate_body, mass × rel_proj × scale / fixed_step)`.

In-game result: crate moved but only weakly. User reported "Force is
accumulated even with high value, but not dispatched, crate remained
mostly idle." This led to Attempt B.

### Attempt B — Direct velocity write (`dBodySetLinearVel`)

Switched the push mechanism from `dBodyAddForce` to
`dBodySetLinearVel(crate_body, target_cx, cur_cy, target_cz)`.
Hypothesis: force was being integrated but consumed in the same step
by something we didn't understand; writing velocity directly would
bypass the integration step.

PUSH-VEL diagnostic ran the readback right after the write:

```text
cvel_in=(-0.00, -0.00, 0.00) target=(1.38, -0.05) readback=(1.38, -0.00, -0.05)
cvel_in=(-0.00, -0.00, 0.00) target=(1.38, -0.05) readback=(1.38, -0.00, -0.05)
```

Readback always matches the target → write succeeds. But `cvel_in`
at the **next** callback firing is back to zero. Something between
callback firings was resetting the crate's velocity to 0.

### The velocity-zeroing hunt

Eliminated, by source reading in `src/xrPhysics`:

| Candidate                                     | Verdict                                          |
| --------------------------------------------- | ------------------------------------------------ |
| `apply_kinematic_interp` zero-write           | Runs on **peer**; callback fires on **host**     |
| `PHIsland::Repair` → `dBodySetLinearVel(0)`   | Only on `!dV_valid` (NaN guard)                  |
| `FixBody`                                     | Only at body activation                          |
| `AnimToVel`                                   | Animated bones only                              |
| `CutVelocity`                                 | Only when over `l_limit`                         |
| `set_LinearVel` overrides                     | Only when explicitly called                      |

None directly zero the crate per-frame on host.

### Attempt C — Force again, with better diagnostics

Reverted to `dBodyAddForce` (impulse → force conversion:
`mass × Δv / fixed_step`), added richer logging:

- `fprev` — force accumulator at callback entry.
- `cvel_in` — body velocity at entry.
- `fafter` — accumulator immediately after our `AddForce`.

Test log lines (2026-05-24 session):

```text
PUSH-FORCE prop=13675 mass=100.0 rel_proj=2.77 push_dir=(1.00,-0.00)
  cvel_in=(0.00,0.00,0.00) fprev=(13854.2,0.0,-46.7)
  f_add=(13854.2,-46.7) fafter=(13854.2,0.0,-46.7)
PROXY-CONTACT prop=13675 depth=0.012 ... box_v=(0.00,0.00,0.00) ...
  isl_act=0 box_p=(-412.24,40.47,-349.50)
```

Position progression across logged lines (500 ms throttle):

| Time (s) | `box_p.x` | Δ from prior | Inferred steady-state speed |
| -------- | --------- | ------------ | --------------------------- |
| 0.0      | -412.24   | —            | —                           |
| 0.5      | -412.10   | +0.14        | 0.28 m/s                    |
| 1.0      | -411.99   | +0.11        | 0.22 m/s                    |
| 1.5      | -411.78   | +0.21        | 0.42 m/s                    |
| 2.0      | -411.56   | +0.22        | 0.44 m/s                    |
| 2.5      | -411.45   | +0.11        | 0.22 m/s                    |

Steady-state **~0.3 m/s** despite a per-frame force of ~13854 N
applied to a 100 kg crate. If only friction were opposing, expected
acceleration would be `(13854 - μ·m·g)/m ≈ (13854 - 980)/100 ≈
128 m/s²` — runaway. The observed steady-state-with-no-acceleration
signature rules out friction as the dominant opponent.

### Diagnostic bug discovered, then accepted

`fprev == fafter` in every log line looked alarming. The cause was
not in ODE: `dBodyGetForce()` returns a **live pointer** into
`b->facc`, and both `fprev` and `fafter` were saved as pointers, not
snapshots. They both reference the same memory at log-print time,
so they read identically. Real ODE `dBodyAddForce` is the standard
accumulator (`ode.cpp:447 → b->facc[i] += fi`). The mechanism is
fine; the diagnostic was misleading on that axis.

The position progression remains the definitive signal.

### Root cause discovery — `PHAICharacter::InitContact`

`src/xrPhysics/PHAICharacter.cpp:190-191`:

```cpp
if (is_control || b_lose_control || b_jumping)
    c->surface.mu = 0.00f;
```

The proxy character zeroes friction on **every one of its contacts**
when controlled, including proxy↔crate. So friction suppression on
crate↔ground (a Step 2 we'd been planning) is unnecessary —
friction is already off on the proxy side.

The wedge is the **normal contact constraint itself**. With μ=0:

- No tangent friction; the only constraint is "don't interpenetrate."
- Normal constraint enforces "crate.vel along normal ≥ proxy.vel
  along normal" — but if proxy.vel along normal is near zero, the
  constraint actively **clamps** any positive crate velocity back to
  ~proxy.vel each step.
- The only motion left is ERP penetration correction:
  `Δx ≈ ERP × depth ≈ 0.2 × small_depth` each step.

`PROXY-CONTACT` shows `depth=0.001–0.012 m` per frame. At 100 Hz
and ERP ≈ 0.2, that's 0.02–0.24 m/s — matching the observed
0.3 m/s steady-state. The math fits ERP-only motion exactly.

### Why host's own actor push works on the same crate

Host actor sets μ=0 too (same `is_control` gate via
PHActorCharacter). The difference is positional handling:

- **Host actor** (Actor.cpp:1049,1059): `Calculate(accel, ..., dt,
  false)` then **`GetPosition(Position())`** — *reads* position back.
  Body advances naturally via ODE integration; continuous body
  velocity → constraint solver propagates push to crate every
  iteration.
- **Proxy** (ai_stalker.cpp player_dummy): `Calculate(...)` then
  **`SetPosition(NET_Last.p_pos)`** — *teleports* body to peer's
  reported position each frame. Penetration depth caps at peer's
  per-packet displacement (~1.5 m/s × 30 ms ≈ 4 cm max), so ERP
  impulses stay tiny. The constraint solver, seeing proxy's body
  velocity at the contact ≈ 0 (after constraint clamping by the
  previous step), produces no propagation impulse.

### Vanilla MP `make_Interpolation` — what we adopted, what we missed

`CActor::make_Interpolation` (Actor_Network.cpp:1247-1325) is the
vanilla remote-actor smoothing routine. It does:

- Interpolate position between `IStart` and `IEnd` snapshots over
  the broadcast window using one of three curve types (linear /
  spline / hermite, picked by `g_cl_InterpolationType`).
- Each frame compute both `ResPosition` (interpolated position) AND
  `SpeedVector` (curve tangent — true velocity along the curve).
- Apply both: `SetPosition(ResPosition)` + `SetVelocity(SpeedVector)`.

What we adopted in `ai_stalker.cpp` player_dummy block:

- `SetPosition(NET_Last.p_pos)` — but to the **latest** snapshot,
  not interpolated. No IStart/IEnd lerp.
- `SetVelocity` is **Y-only** — X/Z left to `Calculate()`'s accel
  integration. (Phase 4 rationale: full 3D collapses peer-locally-
  pinned X/Z to ~0.5 m/s.)

The Y-only choice's justification was a **peer-local** problem
(peer pinned against own kinematic crate copy). On **host**, the
proxy contacts the real, fully-simulated crate; the snapshot tangent
would be honest there IF peer were moving freely. So:

- The full 3D SetVelocity that vanilla uses is exactly what host-side
  push needs: the proxy's body velocity becomes peer's real
  displacement rate every frame, and ODE's contact constraint
  propagates that to the crate as natural push.
- But the snapshot tangent is only honest if **peer's own actor isn't
  blocked locally by peer's kinematic-disabled crate**. If peer is
  pinned, the position-rate collapses to ~0.5 m/s on peer, the
  snapshot tangent collapses with it, and full 3D SetVelocity on
  host can't recover.

### The architectural root cause

The chain that produces "weak push from peer, strong push from host"
is now traceable end-to-end:

1. Peer's actor walks into peer's local kinematic-disabled crate
   copy (the one `push_kinematic_snapshot` Disable()d).
2. Peer's actor is blocked locally by that crate (the crate body is
   disabled but the geom is still active for character collision).
3. Peer's reported position-rate collapses to whatever the local
   block allows (~0.5 m/s with marginal slipping).
4. PLAYER_VEL / position snapshots transmitted to host carry this
   collapsed rate.
5. On host, `ai_stalker.cpp` builds the proxy body via Calculate
   (uses transmitted accel, which is honest) but X/Z body velocity
   tracks the collapsed rate after contact clamping.
6. Proxy contacts the **real** crate on host; ODE constraint solver
   sees proxy.vel along normal ≈ collapsed value; crate gets only
   ERP-strength push (≈0.3 m/s).

The chain breaks at step 2 if peer's actor can walk past the local
kinematic crate without being blocked. Once peer's reported rate is
honest, full 3D SetVelocity on host produces honest proxy body
velocity, and ODE's constraint propagates natural push to the real
crate without any force-add hack on host.

### Phase 5 checkpoint state

In tree (uncommitted at the time of writing):

- `proxy_contact_log_cb` push assist switched velocity → force →
  velocity → force across A/B/C attempts. Current state: force-add
  with PUSH-FORCE diagnostic in place.
- Diagnostic pointer-aliasing bug in `fprev`/`fafter` documented,
  not fixed (position-progression signal is sufficient).
- `PHAICharacter::InitContact` μ=0 gate identified as already
  satisfying "no tangent friction on the proxy side."
- Mass diagnostic completed: proxy 94 kg, crate 100 kg → no
  asymmetry.
- ODE constraint solver clamping identified as the real wedge.
- Architectural root cause traced to peer-side actor-vs-kinematic-
  crate blocking; vanilla MP `make_Interpolation` pattern only
  partially adopted (Y-only).

Next decision pending: investigate peer-side mechanism that blocks
peer's actor against the local kinematic-disabled crate. If we can
make peer's geom non-blocking for the local actor (visual respect
only, body passes through), the chain breaks at its source and full
3D SetVelocity on host becomes safe to adopt.
