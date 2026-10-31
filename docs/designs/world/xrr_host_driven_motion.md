# Host-driven slow motion on a peer

**Status:** in-progress. Sections 1–3 (the sender gate) are built, their mechanism is in the guides
listed at the end; section 4 (off-path artefacts) is not built. Covers the three channels that carry a host physics body's pose
to a peer: undriven cars (`VEHICLE_STATE`), physics props (`PHYS` batch) and artefacts
(`ARTIFACT_POS`).

## Problem

A body that host script moves slowly and continuously steps on a peer instead of gliding, or drifts
and is pulled back. Two mods show it:

- **look_mom_i_can_fly** (not in GAMMA): `apply_levitation_physics` pushes 18 undriven cars every
  frame toward a hover height on a sine (`amp` 0.1–0.3 m, `freq` 0.3–0.9 rad/s: peak vertical speed
  3–27 cm/s, 5–12 cm/s for the Garbage cars) with a wobble torque. The six Garbage cars hover in place and snap on the peer; the
  Truck Cemetery cars also travel at 5.5 m/s and look smooth.
- **Dynamic Anomalies Overhaul**: `drx_da_main_artefacts_movement.move_artefact` kicks each tracked
  artefact every 0.5–1.5 s with `apply_force` + `set_const_force` toward the next of its own points.
  The artefacts have no patrol path. The known gap "Artefact movement drifts" in
  [dynamic_anomalies_overhaul.md](../../gamma/mods/dynamic_anomalies_overhaul.md) is this; its stated
  mechanism ("the item channels do not re-send the position") is wrong, `ARTIFACT_POS` does re-send.

Neither mod moves anything on the peer: `alife():create` is refused there (`xrr_gated_create`), DAO's
spawner is a peer no-op (`xrr_patch_drx_da.script`), and neither mod's m_data key is in the peer
manifest, so their tables stay empty. The host is the only author; the problem is entirely in how
the pose reaches the peer.

### The channels

| Channel | Host sender | Peer receiver |
|---|---|---|
| Undriven car | `stream()` in `sync/xrr_vehicle_sync.cpp` | shared kinematic ring: `xrr_kin_push` / `xrr_kin_sample` (`sync/xrr_physics_sync.cpp`), applied by `play_back` |
| Physics prop | `XrrPhysBroadcast::on_host_tick` | the same ring, applied by `apply_kinematic_interp` |
| Artefact | `xrr_artifact_pos_host_tick` (`sync/xrr_artifact_sync.cpp`) | `xrr_handle_artifact_pos`: the peer body simulates freely and is corrected |

Cars and props share the receiver but each has its own copy of one sender rule. Artefacts are a
separate, older model.

### Cause 1 — the ring only interpolates a cadence it has learned

`xrr_kin_push` learns `interval_ms` only from consecutive unsettled samples at most
`INTERVAL_SAMPLE_MAX_MS` (150 ms) apart; a longer gap is taken for a body resting under the dead band.
Unlearned, the playback delay sits at `DELAY_MIN_MS` (30 ms), so `xrr_bracket_playback` reaches the
newest sample almost at once and holds it until the next arrives. A body sampled every 250 ms plays
as hold, jump, hold — even from a perfectly regular stream.

### Cause 2 — both senders read "slow" as "stopped"

Both senders gate on displacement:

- a sample is due only after 3 cm or ~2.3° since the last send (`POS_DELTA_SQ`, `QUAT_DOT_MIN` /
  `QUAT_DOT_THRESHOLD`);
- the body counts as moving only if a 10 Hz housekeep sees 3 cm per 100 ms (30 cm/s). The car stream
  adds a creep test of 10 cm from the last *sent* pose, which cannot fire while sends go out every
  3 cm;
- after `SETTLE_MS` (3 s) without that, the body settles: the car sends three settled poses and goes
  silent; a prop sends keep-alives (500 ms near a character, 3 s otherwise) and a generic item retires.
  Settled samples carry `VF_SETTLED` / `FLAG_SETTLED`, which the ring also excludes from learning.

So a 12 cm/s hover is sampled every ~250 ms (cause 1 steps it), then declared settled and silent
until it drifts 10 cm (cars) or 30 cm (`SETTLED_DISPLACED_SQ`, props) from the last pose — then a
burst, then silence again. A car with `amp` 0.1 swings 20 cm peak to peak and may never re-wake. †

Driven cars have the same flaw below ~0.2 m/s: an occupied car whose 3 cm takes longer than 150 ms
sends gaps the ring will not learn.

### Cause 3 — artefacts are corrected, not replayed

`xrr_artifact_pos_host_tick` sends every 200 ms when the artefact moved 5 cm (keep-alive 2 s). The
peer ignores an error under 10 cm (`CORRECT_THRESHOLD`), nudges with `applyGravityAccel` between 10
and 50 cm, and teleports above 50 cm (`SNAP_THRESHOLD`). For a vanilla path artefact that is right:
both machines run `SArtefactDetectorsSupport::UpdateOnFrame` toward the same patrol vertex
(`SyncPatrolVertex`), so the peer's own motion is close and the correction is small. For an artefact
with no patrol path nothing drives the peer body at all; every host kick becomes a 10–50 cm error
corrected by a push or a teleport.

## Proposal

### 1. One sender rule for the kinematic ring

A small shared gate in `sync/xrr_physics_sync.*`, used by the car stream and the prop broadcast, so
the rule exists once:

- **Motion seen** = at the 10 Hz housekeep, the pose moved more than the peer's no-op epsilon since the
  previous housekeep (`KIN_NOOP_POS_EPS_SQ`, `KIN_NOOP_QUAT_DOT`: 2 mm, ~0.7°, so ~2 cm/s). It refreshes
  `last_moved_ms`. The test stays displacement, as today, with the threshold lowered from 3 cm to what
  the peer would visibly apply: a body that only jitters in place still reads as stopped, and the gate
  needs no input the senders do not already read.
- **Active** = motion seen within `SETTLE_MS`. A trailing window, not the instantaneous reading: a bob
  crosses zero velocity twice a period (the Garbage ZIL-130 is under 2 cm/s ~26% of the time), and
  keying the cadence to the instant would stop and resume the stream at every turnaround, each resume a
  gap the ring has not learned. When the window lapses the body settles, and the settled policy stays
  per channel (car: three finals then silent; prop: keep-alive; generic item: retire).
- **Cadence while active:**
  - fast: as now — the channel's rate (cars 33 ms; props by distance band) once 3 cm / 2.3° accrue;
  - otherwise an unsettled sample every `SLOW_PERIOD_MS` = 100 ms, unconditionally. No sub-threshold
    skip: one would break the contract below, and a 30 B sample is cheaper than the special case.

**The contract with the ring:** while a body is active, consecutive unsettled samples are at most
`INTERVAL_SAMPLE_MAX_MS` apart. The ring and `SETTLED` semantics do not change; the senders start
honouring what the ring already assumes. Write the contract next to `INTERVAL_SAMPLE_MAX_MS`.

### 2. Cars

`stream()` drops the creep test and `CREEP_SQ`, and asks the gate. An occupied car takes its cadence
from the gate too, which fixes the slow driven crawl; outside the motion window it keeps today's 500 ms
settled keep-alive instead of going silent, so a parked car with a seated player costs what it costs
today. Engine, lights, gear and rpm edges are unchanged.

### 3. Props

The housekeep block in `on_host_tick` and the dead-band skip ask the gate; `last_scan_pos` goes.
Discovery is unchanged (10 cm from spawn, 30 cm from the settled pose), so the gate only governs bodies
already tracked. A body already tracked when its motion turns slow keeps streaming; a body that starts
slowly is picked up once it drifts 10 cm, which is a one-time step, not a recurring one.

The very-far band (`PHYS_SKIP_VERY_FAR`, ~3 Hz, beyond 50 m) sends 333 ms gaps the ring never learns,
fast or slow. See decision 2.

### 4. Artefacts: split by who drives them

- **Path artefact** (`GetPatrolVertexId() != u16(-1)`): unchanged. Both machines run vanilla's
  path-follow; `ARTIFACT_POS` carries the vertex and the correction.
- **Off-path artefact**: becomes a kinematic prop. On the host, `is_physics_prop` stops rejecting a
  `CArtefact` without a patrol path, and `xrr_artifact_pos_host_tick` skips it. It then rides the prop
  channel: discovered once displaced, frozen and replayed on the peer, sampled by the gate. Reveal,
  detector beeps and visibility stay on `xrr_artifact_sync` — only the pose changes channel.

DAO's artefacts are off-path: `drx_da_main.spawn_artefact_on_smart` never calls `FollowByPath`; its
ways live only in `artefact_ids_to_way`.

**The host alone decides the split.** The host replicates paths (`JOIN_ARTIFACT_PATHS` →
`on_artifact_path` in `xrr_patch_anomalies.script`, re-applied by the zone's `net_spawn`), but a path
waits in `af_path_pending` until its artefact is online, so for a while the peer has none. A peer
re-deriving "has a path" in that window disagrees with the host — and `apply_kinematic_interp` erases
any entry that fails `is_physics_prop`, which would leave the artefact with no pose channel at all. So the peer-side check accepts any parentless artefact with an
active shell: a prop entry from the host is the verdict. A replayed artefact on the peer also gets its
path cleared (`FollowByPath("NULL", …)`, as `on_peer_artefact_take` already does), so vanilla's
path force never pushes a frozen body. A pickup deactivates the shell, which already ends tracking on
both sides.

**What this widens.** Not only DAO: every parentless artefact without a path — dropped, thrown, and the
non-detector ones `xrr_artifact_pos_host_tick` skips today (`!CanBeInvisible()`), which have no pose
channel now — becomes a generic world item on the prop channel: settles after 3 s, three final emits,
retires, re-tracked at 30 cm. That is how every other dropped `CInventoryItem` already behaves, which is
the argument for it.

## Wire and protocol

No message, field or flag changes: `VF_SETTLED`, `FLAG_SETTLED` and both payloads stay. The table
fingerprint does not move. But an old peer rejects artefact prop entries while the host has stopped
`ARTIFACT_POS` for them, so an off-path artefact would not move at all there. `XRR_PROTOCOL_VERSION` is bumped for that, not for a payload change.

**Join and saves:** nothing new. The gate's state is per-session sender bookkeeping; a joining peer gets
the pose from the world row and an active body's stream simply continues.

**Commits:** the sender gate (sections 1–3) and the artefact move (section 4) are two structural commits;
the protocol bump goes with the second.

## Cost

A slow-moving body costs one unsettled sample per 100 ms per peer: ~30 B for a car, ~19–31 B for a
prop entry inside a batch. The six hovering Garbage cars: ~2 KB/s per peer. The 12 Cemetery cars
already stream at 33 ms today (~10 KB/s per peer) and are unchanged. A resting body costs what it costs
today.

## Decisions to confirm

1. **Motion seen = housekeep displacement above the peer's apply epsilon** (decided). A velocity floor
   was the alternative: about as sensitive (~3 cm/s), but a body jittering awake in place would stream
   forever, and a car would need its chassis element's velocity read.
2. **The very-far prop band.** Either raise it to 150 ms (≤ the cap) or accept stepping beyond 50 m as
   level of detail. Recommended: accept, and say so in the guide.
3. **Off-path artefacts on the prop channel** rather than a smoother correction on `ARTIFACT_POS`. A
   correction fights a body the peer simulates with no driver; replay is what props and cars already
   do. Recommended.
4. **Activity as a trailing window** (`SETTLE_MS` after the last motion seen), not the instantaneous
   reading. Recommended; the instant re-creates the step at every turnaround. A pure bob slower than
   ~3 cm/s peak spends turnarounds longer than `SETTLE_MS` under the threshold and still settles there;
   accepted.
6. **An occupied car outside the motion window keeps the 500 ms settled keep-alive** (decided), not the
   100 ms cadence.
5. **The host decides the artefact split; the peer accepts any parentless artefact entry.** The
   alternative, both sides testing the patrol path, can disagree and silently freeze an artefact.
   Recommended.

## Test gates

Host + one peer, scripted where `test.ps1` can drive it:

- look_mom_i_can_fly, Garbage: hovering cars glide on the peer; no car sits frozen. Cemetery carousel
  unchanged.
- A car rolling slowly down a slope, undriven; a car driven at a crawl.
- A prop pushed slowly by script (`apply_force`), and one pushed by the peer's avatar.
- DAO artefacts in an anomaly field move smoothly on the peer; a vanilla path artefact is unchanged;
  a peer picks up a moving DAO artefact.
- A peer drops an artefact and the host picks it up; a thrown non-detector artefact lands in the
  same place on both machines.
- Outbound RPC stats on the host: `VEHICLE_STATE` and `PHYS` rates for a resting scene match today's.

## Docs to update when built

[vehicle_sync.md](../../guides/vehicle_sync.md) (the motion stream's rate rules, decisions that stand),
[world_sync_objects.md](../../guides/world_sync_objects.md) (no guide describes the prop and artefact
pose channels today; the build adds that section, from this doc's Problem and Proposal),
[dynamic_anomalies_overhaul.md](../../gamma/mods/dynamic_anomalies_overhaul.md) (close the drift gap),
and this doc's row in [docs/README.md](../../README.md).
