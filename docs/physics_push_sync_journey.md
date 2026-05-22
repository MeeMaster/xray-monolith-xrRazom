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
