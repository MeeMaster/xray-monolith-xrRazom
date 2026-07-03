# Standing on a phys-synced prop → peer slides on its surface

**Status:** investigation only, nothing implemented. Written for when we return to it.
**Related:** [`physics_push_sync_journey.md`](physics_push_sync_journey.md) (the Phase 2 kinematic pivot is the direct cause of this symptom). Read that first; this doc assumes its vocabulary.

## Symptom

Peer jumps on top of a movable world object under physics sync (box / barrel /
crate). Standing still on it, **pressing no keys**, the peer's own avatar slowly
**slides across the prop's top surface** on the peer's own screen. Vanilla
single-player standing on the same object is stable.

## One-line diagnosis

On the peer, the prop the peer stands on is a **position-teleported,
ODE-disabled kinematic body** (`apply_kinematic_interp` → `dBodySetPosition`
every frame, body left `Disable()`d). ODE couples a supporting object's motion
to a rider only through the *contact constraint reading the object's velocity* —
and **a disabled body contributes no velocity to that constraint** (ODE excludes
it from the island solve and treats it as static/infinite-mass, regardless of any
`set_LinearVel` we write). So the surface moves under the feet with no coupled
velocity to carry the actor → **slide**.

The irony: we already fixed exactly this class of problem for the peer's
**proxy** and never applied the same fix to props. See next section.

> **Correction (this revision):** an earlier draft claimed the host-side proxy is
> "`SetPosition`-teleported each frame," and leaned on that to explain host-box
> jitter. That is **outdated** — it described the mid-Phase-4 state in the journey
> doc. The code has since pivoted to `CRemotePhysSync` (see below); the proxy is a
> live velocity-carrying body. The dominant cause of this bug is **peer-local**
> (peer's own kinematic box teleported under the peer's own live actor), not
> host-side proxy jitter.

## The proxy was already fixed the vanilla way — props weren't

The peer's **proxy** (`CProxyStalker`) is driven by `CRemotePhysSync`
(`src/xrGame/xrRazom/physics/xrr_remote_phys_sync.cpp`), a direct port of
vanilla's remote-actor smoothing `CActor::make_Interpolation`:

- `make_interpolation()` computes both `ResPosition` (interpolated position) **and
  `SpeedVector`** (the interpolation-curve tangent = real velocity), then applies
  **both**: `m_mc->SetPosition(ResPosition)` + `m_mc->SetVelocity(SpeedVector)`
  (lines 341–342).
- `CProxyStalker::UpdateCL` also calls `mc->Calculate(accel, cam, …)` every frame
  — the vanilla `g_Physics` analog, control_force-driven.
- `ai_stalker.cpp` **skips** the raw `SetPosition`/`translate_over` wire snaps for
  player dummies (`if (!xrr_is_player_dummy(ID()))`), leaving `CRemotePhysSync` as
  the sole driver.

Result: the proxy is an **enabled ODE body carrying honest velocity** every frame.
That is precisely why it can push the host's box (journey doc Phase 5's resolution)
— and it is precisely what would let a prop carry a rider. The **prop** playback
path (`apply_kinematic_interp`) never got this treatment: it disables the body and
teleports the geom (`SetPosition`-equivalent with **no live SetVelocity coupling**,
because the body is disabled so velocity is inert). Props are stuck in the
pre-pivot model the proxy already left behind.

## How the peer prop is driven today (recap)

Path in `src/xrGame/xrRazom/sync/xrr_physics_sync.cpp`:

1. `xrr_handle_phys_state_bulk` receives host state → `push_kinematic_snapshot(local_id, pos, quat, shell)`.
2. `push_kinematic_snapshot` one-shot **`shell->Disable()`s** the prop body (records it in `m_body_disabled`) so peer-side ODE never integrates the prop.
3. `apply_kinematic_interp` runs **every peer tick** (`on_peer_tick`) and for each tracked prop:
   - lerps `pos`/`quat` between the two most recent snapshots at `render_ms = now − INTERP_DELAY_MS` (100 ms),
   - writes it via `sync->set_State(...)` → `CPHElement::set_State` → `SetGlobalPositionDynamic` (i.e. `dBodySetPosition`) + `setQuaternion`,
   - forces `linear_vel = snapshot delta` and **`angular_vel = 0`**, `enabled = false`,
   - re-derives the render `XFORM` via `InterpolateGlobalTransform`.

So the prop's geom is **teleported to a fresh transform every single frame**,
even when the host's prop is settled (the settled keep-alive re-sends the same
state at 500 ms-near / 3 s-far cadence, and `apply_kinematic_interp` keeps
re-applying it per frame regardless).

Confirmed facts (from code + journey doc):

- The prop **body is disabled but its geom stays active for character collision** — the peer's own actor physically collides with it and rests on it (journey doc lines 1438–1442; that is *why* the peer can stand on it at all).
- A contact between the peer's live actor body (enabled) and the prop body (disabled) is solved by ODE as if the prop were **static world geometry**: velocity 0, effectively infinite mass. The rider therefore inherits **nothing** from the prop's per-frame geom displacement.

## Why the rider slides

Put the two facts together. The actor stands on a surface ODE treats as a static
wall, but that "wall" is **teleported to a slightly different place every frame**.
Each teleport moves the contact surface under the feet; the actor, having no
coupled platform velocity, is left where it was → net **relative slide**.

The per-frame transform is rarely bit-identical between frames, and even when it
is, the disabled box provides no velocity coupling. Contributors, roughly in
order of suspected magnitude:

0. **The box is disabled → zero velocity coupling (the structural cause).** Even
   with a perfectly still, jitter-free surface, the peer's live actor rests on a
   body ODE treats as static. There is no mechanism to carry the actor if the
   surface *does* move, and no platform velocity to null out the actor's own
   residual tangential drift. `apply_kinematic_interp` writes `linear_vel` into
   `set_State`, but on a **disabled** body that value is inert for contacts — a
   latent inconsistency: the in-code comment there claims "the actor's contact
   constraint must see the prop moving at its actual trajectory rate," which is
   exactly what a disabled body prevents.
1. **Host-side box motion while ridden (now believed minor).** The peer-local box
   mirrors the host's real box, on which the peer's **proxy** stands. Because the
   proxy is now a live velocity-carrying body (`CRemotePhysSync`, above), the host
   box settles under it much like under a real actor — so when the peer stands
   still, host snapshots are near-constant and the peer's per-frame teleport is
   near-idempotent. Residual proxy micro-adjustment (interpolated `SetPosition`
   wiggle between samples) can keep the host box slightly awake, but this is a
   minor contributor, not the driver the earlier draft claimed.
2. **`q8` quaternion quantization.** `write_phys_entry` sends the orientation as
   four `w_float_q8` components (8-bit over [−1,1], ≈0.008 resolution → up to
   ~1–2° orientation error, worst near components at 0). Adjacent frames can
   quantize to different buckets, so the box **micro-rotates back and forth**.
   A rider standing off the rotation center is swept laterally by `r·Δθ` on each
   flip. Position is full `f32` (no quantization), so **rotation, not
   translation, is the quantization-driven slide source.**
3. **100 ms interpolation phase error.** The surface is rendered 100 ms in the
   past and corrected only at snapshot arrivals, while the peer's own actor
   integrates in real time. The actor resolves its ground contact against a
   lagged, discretely-stepped surface every frame; residual tangential error
   accumulates as slow drift.
4. **`angular_vel` forced to 0 + `linear_vel` forced to snapshot delta each
   frame.** Even if we later wanted the contact to carry the rider, the body's
   velocity is overwritten every frame, guaranteeing no carry.

Note (0) is structural and present always; (2)/(3)/(4) supply the per-frame
surface deltas that (0) then fails to absorb, so they cause slide even with a
perfectly settled host box. (1) is now believed minor given the live-proxy model.

## What vanilla does (the "missing" piece)

There is **no special "moving platform" / velocity-inheritance code** in vanilla
xRay for standing on a physics object — I checked `PHSimpleCharacter` /
`PHActorCharacter` / `ElevatorState` (the elevator state is ladders/climbing
only). Riding a moving object in vanilla works purely because:

- The object is a **live, ODE-simulated body with real linear/angular velocity**.
- The character↔object **contact constraint reads that velocity** and couples the two bodies. The object carries the rider; the rider's weight loads the object. Friction (specially tuned — `μ` forced to 0 while actively controlling, scaled up when idle so it "sticks") does the rest.
- The object **moves by integrating its velocity**, never by teleport.

Vanilla MP replication (`CPHElement::net_Import` → `set_State`) preserves this:
`set_State` **honours `state.enabled`** — it `dBodyEnable`s the body when the
server says it's active and applies velocity/force, then lets local ODE integrate
between the periodic corrections. The client body stays *live*; net updates are
*corrections*, not a per-frame teleport. That is the property our Phase 2 pivot
deliberately dropped (to kill two-ODE divergence), and dropping it is what
removed rider-carry.

**So: we did not "miss" a vanilla API — we removed the vanilla precondition
(a live velocity-carrying body) that makes standing-on-object work.** The fix is
to restore *enough* of that precondition for the ride-along case without
re-opening the divergence the pivot was built to solve.

## Fix options

Ordered cheapest → most vanilla-aligned. All are peer-side only; none touch the
host authority model or the wire format (except C's optional precision bump).

### Option B — Freeze the surface while a rider is present (minimal, targeted)

In `apply_kinematic_interp`, when a character is detected on top of a prop,
**stop re-applying `set_State` and hold the last transform** (make it a genuinely
static geom under the feet). Reuse the existing `character_above_bbox` /
`is_character_on_top` primitives (currently dead in-tree) against the peer-local
character set (own actor + mirrors + other proxies).

- Kills the per-frame surface deltas (2)(3)(4) and (1) outright; makes (0) moot while ridden (a frozen surface has nothing to carry). Doesn't help riding a *moving* box — that needs Option A.
- Risk: if the host box genuinely moves while ridden (someone pushes it out from
  under the player), the peer's copy freezes and desyncs until the rider leaves,
  then snaps. Acceptable for the common "stand still on a box" case; needs a
  displacement threshold to release the freeze if the host box moves > N cm.
- Smallest change, no enable/disable model change. **Best first step to confirm
  the diagnosis** (if freezing kills the slide, teleport-under-feet is proven the
  cause).

### Option A — Give the ridden prop the same treatment the proxy already has (vanilla-aligned)

Apply the `CRemotePhysSync` model to the prop: keep the body **enabled** and drive
it each frame with **`SetPosition(interp_pos)` + `SetVelocity(snapshot_tangent)`**
(the exact `make_interpolation` pattern already proven on the proxy), instead of
disable + `dBodySetPosition`-only. `SetPosition` keeps position host-authoritative
(no free-integration divergence — the same reason it's safe for the proxy), while
the live body + `SetVelocity` gives the actor↔prop contact the velocity it needs to
couple → the rider **rides along** instead of sliding, including on a moving box.

- This is not new architecture — it is the pattern the proxy pivoted to in journey Phase 4/5, which props were never migrated onto. Reuse `CRemotePhysSync` or factor the shared interp+drive out.
- Requires enabling the prop body (reverses the Phase 2 `push_kinematic_snapshot` `Disable()` for ridden props). Verify this doesn't reopen the collision-damage / fracture desync that motivated `xrr_is_peer_kinematic_prop` — likely gate the enable to "rider present" only, and keep damage authority host-side.
- Could be scoped to only-while-ridden (cheap) or made the default prop drive (larger, but retires `apply_kinematic_interp`'s teleport model entirely).

### Option C — Reduce the jitter feeding the teleport (incremental mitigations)

Independent of A/B, any of:

- **Skip no-op `set_State`**: don't call it when the interpolated transform is within ε of the last-applied transform. Removes settled-box per-frame churn cheaply.
- **Higher-precision orientation for near props**: send quaternion at `q16` (or full `f32`) for props within a rider/interaction radius. Directly attacks contributor (2).
- **Manual platform-velocity transfer**: add the interpolated surface velocity to the rider's body each frame (approximate the coupling ODE won't do for a disabled body). Hacky; prefer A if we go this far.

## Recommendation / next step

1. **Diagnose first** (cheap, high-signal): add a temporary log in
   `apply_kinematic_interp` for a ridden prop dumping per-frame Δpos and Δquat of
   the applied transform, plus whether the host box is settled. This tells us
   which contributor dominates — settled-keep-alive teleport, host-side box
   motion under proxy load, or `q8` quaternion flip.
2. **Implement Option B** (freeze-while-ridden) as the first fix. If it removes
   the slide for a stationary box, the teleport-under-feet root is confirmed.
3. **Escalate to Option A** only if ride-along on a *moving* box is required and
   B's freeze/snap is too visible.
4. Fold **Option C's no-op `set_State` skip** in regardless — it's a strict win
   and reduces churn for every prop, not just ridden ones.

## Open questions / things to verify at implementation time

- **Peer-side character set**: `get_player_positions` is host-oriented (actor + player dummies). On the peer we need own actor + host-NPC mirrors + other peers' proxies. Confirm the right registry to enumerate before wiring the on-top check into `apply_kinematic_interp`.
- **Freeze-release threshold** (Option B): pick the host-box displacement that releases the freeze so a box pushed out from under the player doesn't stay stuck to the peer's feet.
- **Interaction with the freeze/settle system**: `freeze_settled_items` already `Disable()`s and null-friction-callbacks settled *items* (not explosives/props). Confirm no double-handling for boxes that are both "ridden" and "settle-frozen candidates."
- **`CPHDisablingFull::Reinit()` every frame**: `set_State` calls it each tick; check it isn't itself perturbing contact state under the rider.
- **Does the slide also occur standing on a box that is provably settled on the host** (no other player near it, so it's genuinely asleep)? Given the live-proxy model, host snapshots should then be near-constant — if the peer *still* slides, that isolates (0)+(2)+(3) (structural + jitter) as the whole story and Option C may suffice. If it's markedly worse while another player pushes/loads the box, ride-along coupling (Option A) is needed. The diagnostic in step 1 answers this.

## Outcome (2026-07-03) — Option C shipped, slide mostly fixed

Implemented **Option C only** (the no-op `set_State` skip) plus a temporary
diagnostic, both in `apply_kinematic_interp` (`xrr_physics_sync.cpp`). In-game
test result: **the slide is mostly gone** — it now happens only rarely, judged
acceptable to ship. Option B/A were **not** needed for the common case and are
left as the escalation path (see below).

### What shipped

- `KinObjectState` gained `applied_pos` / `applied_quat` / `has_applied` (the
  last transform actually written).
- Each peer frame, before `sync->set_State`, compare the freshly interpolated
  transform against the last-written one; if within **2 mm** *and* **~0.7°**
  (`KIN_NOOP_POS_EPS_SQ` / `KIN_NOOP_QUAT_DOT`), `continue` — skip the
  `set_State` + XFORM re-apply entirely.
- The temporary `[xrRazom][KIN-SLIDE]` diagnostic (own-actor-on-top gate, Δpos /
  1−qdot / host_settled / skip_eps trace) was **removed after the test**.

### Why the skip is safe (verified against the engine, resolves an open question)

The one open worry was whether skipping `set_State` lets the prop drift between
writes (the line-369 comment calls `shell->Disable()` "a no-op in xRay's ODE").
Source says otherwise:

- `push_kinematic_snapshot` → `CPHShell::Disable()` runs `DisableObject()`
  (= `CPHObject::deactivate()`, drops it from ph_world's step list) **and**
  `dBodyDisable(m_body)` per element (`PHElement.cpp:587-594`).
- The prop is therefore **deactivated + body-disabled** on the peer → ODE never
  integrates it (no gravity/contact drift), and the rider rests on it as static
  geometry (contributor 0). So a skipped frame leaves the geom exactly where it
  was. `set_State` keeps writing `dBodySetPosition` when applied only because
  `isActive()` is the element `flActive` lifecycle flag (still true post-Disable),
  not the enable/active-step state (`PHElementNetState.cpp:27-56`).
- Bonus: skipping also skips the per-frame `CPHDisablingFull::Reinit()` that the
  open questions flagged as a possible under-rider perturbation.

### The rare residual and the escalation path (deferred, not built)

The remaining occasional slide is the case the diagnostic predicted Option C
*cannot* cover: a host box that is **not fully settled** (kept awake by proxy /
NPC load, or genuinely being nudged), so its snapshots keep varying and every
frame's transform is legitimately above the skip epsilon — contributors (1)/(2)/(3)
still supply real per-frame surface deltas that the disabled body can't carry.
If that rare residual ever becomes annoying:

- **Option B** (freeze the surface while a rider is on it) is the targeted next
  step. Peer-local character set to enumerate: own actor
  (`Level().CurrentEntity()`), host-NPC mirrors (`MirrorRegistry::client_ids()`),
  and other peers' proxies (`player_dummy_host_ids()`); reuse
  `character_above_bbox` / `is_character_on_top`
  (currently dead in-tree). Needs the freeze-release displacement threshold so a
  box pushed out from under the player doesn't stick to the feet.
- **Option A** (give the ridden prop the `CRemotePhysSync` treatment — enabled
  body + `SetVelocity(snapshot tangent)`) only if ride-along on a *moving* box is
  wanted and B's freeze/snap looks too abrupt.
