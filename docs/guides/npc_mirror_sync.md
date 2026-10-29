# NPC mirror sync: the live layer

How a mirror NPC moves, fires, uses its abilities and talks on a peer once it exists, and how it goes
away. [world_sync_creatures.md](world_sync_creatures.md) covers how a mirror is created and kept
passive; read it first. Engine behaviour lives in
[actor-avatar-npc.md](../engine/actor-avatar-npc.md) (mirror AI, interpolation, abilities, hits) and
[networking.md](../engine/networking.md) (dispatch, the NPC stream rates); this guide links there
instead of repeating it. Paths are relative to `src/xrGame/xrRazom/` unless stated otherwise.

**In short:** the host runs every NPC's AI and streams what a peer needs to draw it. Pose, aim and
flags go out per tick as an unreliable delta, one packet per peer, sent more often for what that peer
can see. Discrete events (weapon changes, planner and control-com edges, shells fired) go out reliably
to every peer. The peer feeds the stream into the engine's own interpolation and replays the events
through the engine's own weapon and control-com code. Monster attacks on a peer's avatar run on the
host and reach that peer as effects. Talking to an NPC is a lock the host grants. On teardown the
engine destroys the mirrors itself.

## Contents

- [The NPC stream](#the-npc-stream)
- [The sim bubble and the scope tier](#the-sim-bubble-and-the-scope-tier)
- [Weapon fire and reload](#weapon-fire-and-reload)
- [Monster abilities](#monster-abilities)
- [Telekinesis](#telekinesis)
- [Helicopters](#helicopters)
- [Meet, talk and the wounded dialog](#meet-talk-and-the-wounded-dialog)
- [Teardown](#teardown)
- [Log lines](#log-lines)
- [Known gaps](#known-gaps)

## The NPC stream

### Host: one tick

`XrrAiBroadcast::on_host_tick` (`ai/xrr_ai_broadcast.cpp`) runs on the host's main thread from
`XrrNetManager::run_host_broadcasts`, once per frame, while the host has peers and is not settling
after a transition. It does work only when its period has elapsed, and at most once per frame. The
period is 16 ms, stretched to 33 ms when the number of tracked NPCs times the number of peers passes
300, and to 66 ms past 600 (`target_period_ms`). The Hz figures below assume the 16 ms period and a
host running at 60 FPS or more.

1. **One transmit entry per ready peer** (`PeerTx`). It holds the peer's avatar position, the avatar's
   body facing flattened to the horizontal plane (the stand-in for its camera), and whether the peer is
   scoped. The host's own actor is not a receiver: the host draws the real NPCs.
2. **The eligibility sweep.** For each tracked NPC that is alive and has a `NET` queue, and for each
   peer, `relevance_skip` gives the interval at which this peer wants it. The NPC is due for a peer when
   that many ticks have passed since its last check for that peer. An NPC due for no peer is skipped.
3. **Extract once per NPC** (`extract_and_dispatch_global`), at most 20 per tick (`XRR_AMORT_CAP`),
   round-robin over the due list. Extraction reads the NPC's state and detects its reliable edges
   against the entity-wide baseline (below).
4. **One delta per due peer.** The state is compared with what that peer last received, and the changed
   fields (`AiStateMask`) are appended to that peer's packet.
5. **Flush:** one `ALIFE_NPC_STATE_BULK` per peer, through `send_rpc_to_conn_unreliable`.

The NPCs it tracks (`m_alive_npcs`) are seeded from the object list on the first tick, then added as
they come online. An id whose object is gone is pruned, with all its baselines, so a reused id never
looks like a known NPC. Avatars are never tracked.

### Relevance

`relevance_skip` decides how often each peer gets each NPC. The constants are in
`ai/xrr_ai_broadcast.h`.

| Where the NPC is, seen from the peer | Interval |
|---|---|
| 0–50 m | every tick (~60 Hz) |
| 50–100 m | every 3rd tick (~20 Hz) |
| 100–200 m | every 6th (~10 Hz) |
| past 200 m | every 8th (~7.5 Hz) |
| outside the view cone | every 12th or slower (≤ 5 Hz) |
| inside a scoped peer's sightline | every 3rd or faster (≥ 20 Hz) |

- **The view cone** is a 30 m sphere in any direction, plus a wedge of about 140° in front of the
  avatar out to 200 m. An avatar whose facing is unknown counts everything as in the cone.
- **Out of the cone** an NPC is throttled, never frozen. A frozen NPC would leave the peer's mirror
  stuck, and would leave that peer's delta baseline describing a state the peer no longer has.
- **Leaving the cone** keeps the in-cone rate for 18 more ticks, so a turn of the head does not
  throttle an NPC that is about to come back into view.
- **The scope tier** applies while the peer looks through a scope or binoculars: a 30° sightline out to
  600 m is sent every 3rd tick or faster. See [the sim bubble](#the-sim-bubble-and-the-scope-tier) for why
  a faster send rate needs a matching host-side change.

### Two baselines

- **`AiSentState`, per NPC:** the stalker planner state, the monster's control action, the held
  weapon's section and the torch scan. Edges are detected against it, so each edge fires exactly once,
  whatever the number of peers.
- **`PeerSentState`, per NPC and per peer:** what that peer last received (pose, yaw, aim, health,
  flags with slot and velocity tier, weapon state, invulnerability, torch, aim target), plus its tick
  and cone stamps. Deltas are computed against it.

A per-peer entry is created the first time the NPC is due for that peer, and then sends the full mask.
`prune_peer` drops a peer's entries at its disconnect, because a rejoin can reuse its netid.

**What every packet carries regardless of the delta:**
- A heartbeat: after 150 ticks without a send to a peer, the pose, yaw, aim, health and flags go out in
  full.
- The torch bit for a stalker and the aim target for a monster, on every send. They change as edges,
  and an edge lost with an unreliable packet would otherwise never be re-sent.

**Aim targets are rewritten per receiver.** An NPC aiming at the host's actor (id 0 on the host) is
sent as aiming at `XRR_PARENT_HOST_ACTOR`. An NPC aiming at the receiving peer's own avatar is sent as
`XRR_AIM_TARGET_SELF` (0xFFFE), because a peer has no mirror of its own avatar: its own actor is the
target.

### The packet

`ALIFE_NPC_STATE_BULK` is `u32 tick, u32 host_ms, u16 count`, then the entries. `host_ms` is the
host's `timeServer()`, the sender's timeline for every sample in the packet. One packet per peer per
tick must fit 1100 bytes, a single UDP datagram, because an unreliable message that fragments is lost
whole when one fragment drops. A `static_assert` holds `XRR_AMORT_CAP × XRR_MAX_ENTRY_BYTES + 10`
at or under that limit. Raising the cap needs a second chunk, and the peer's receive thinning (the last 4
bulks per sender per frame, see [networking.md](../engine/networking.md#the-inbound-queue-and-the-dispatch-pumps))
would have to keep both.

### Reliable edges

The host queues these (`queue_edge`) into one `NPC_EDGE_BATCH` per frame:
- `STALKER_PLANNER_EDGE`: the stalker planner's state, which drives the mirror's torso override;
- `ALIFE_NPC_WEAPON_CHANGE`: the held weapon's section. The baseline starts empty, so the first
  extraction of an NPC arms its mirror;
- `MONSTER_CONTROL_EDGE`: a monster's control-com edges.

The planner, weapon and control-begin edges are detected during extraction. The control-com end
edges, the jump's grounding edge and the zombie's fake death are queued directly by the engine code
that raises them (`xrr_send_monster_control_edge`).

`XrrNetManager::flush_host_npc_edges` sends the batch to every ready peer (`send_rpc_all`), edges
first, then [`NPC_SHOTS`](#weapon-fire-and-reload): a weapon drawn and fired in one frame must arrive in
that order. It runs outside the transition settle gate, so a reliable edge never waits for it.

An edge detected during extraction is seen at the NPC's send rate. Once queued, every edge goes to
every peer, in view or not.

### Peer: applying a sample

`xrr_apply_npc_state_bulk` (`mirror/xrr_mirror_apply.cpp`) maps `host_ms` onto the peer's clock with
an offset and pushes each sample into the mirror's `NET` queue (`apply_net_update`).
`CCustomMonster::UpdateCL` then interpolates the queue, as for any vanilla network object; the rules of
that buffer are in [NPC refresh and interpolation](../engine/actor-avatar-npc.md#npc-refresh-and-interpolation).

- **A clock step heals the timeline.** A sample stamped more than 3000 ms behind the queue's newest
  (`TIMELINE_RESET_MS`) rebases the whole queue. A smaller backward step is nudged to one millisecond
  after the newest. Without the rebase, a clock re-sync after a level load leaves the queue's stamps in
  the future, every later sample chains onto them, and the mirror sits at the origin.
- **The apply writes `XFORM` directly only when nothing else will.** It writes the pose (yaw first,
  then position) only when all three hold:
  1. the mirror is alive;
  2. no animation drives its movement (`!animation_movement_controlled()`);
  3. it is dormant (`!processing_enabled()`), or stale: its `UpdateCL` has not run for 500 ms, or its
     clock is ahead.

  A mirror spawned by a level transition can carry the processing flag without being updated, so the
  stale test is needed beside the flag.
- **Why only then:** the dispatch pump runs inside `CActor::UpdateCL`, in the middle of the object
  update pass ([networking.md](../engine/networking.md#the-inbound-queue-and-the-dispatch-pumps)). A raw
  write to a mirror that `UpdateCL` drives is drawn for one frame and then snaps back to the
  interpolated pose: a visible twitch.

**Stalker gait.** On a mirror, position comes from the wire while the walk cycle runs on its own, so
two mirror-only patches keep the legs steady:
- `CAI_Stalker::UpdateCL` holds the moving gait through a stop shorter than 150 ms
  (`STOP_DEBOUNCE_MS`), so a stream hiccup does not play a stop-start;
- `CStalkerAnimationManager::mirror_gait_continuity` carries the gait phase across a legs clip change,
  for up to 1 s, so the mirror does not restart on the same leg.

## The sim bubble and the scope tier

A faster send rate helps only if the host has something new to send. Vanilla simulates finely only
near the host's camera, so the host extends each of its distance throttles to the nearest player:

| Host mechanism | Vanilla measures from | xrRazom adds | Where |
|---|---|---|---|
| A-life online / offline | the host actor | the nearest avatar | `xrr_nearest_actor_distance`, [alife-objects-ids.md](../engine/alife-objects-ids.md#online-and-offline) |
| AI think rate (`shedule_Scale`) | the host camera | the nearest avatar, in any direction | `CCustomMonster::shedule_Scale` |
| Per-frame `UpdateCL` (crow) | the host camera | 25 m around each avatar, a ~140° wedge to 100 m, and the scope sightline | `crow_classify`, `mirror/xrr_mirror_registry.cpp` |
| The NPC's held weapon | its owner's crow | the same, so it can fire more than once per think | `CWeapon::AlwaysTheCrow` |
| Bone computation (MT) | the host camera's frustum | a 100 m sphere around each avatar, and the scope sightline capped at fog distance | `CalculateBonesThread`, `xrEngine/EngineThreading.cpp` |

The engine facts behind each row are in
[NPC refresh and interpolation](../engine/actor-avatar-npc.md#npc-refresh-and-interpolation).

- **Bones matter for AI, not only for drawing.** On the MT engine, eye and aim bones come only from
  `CalculateBonesThread`. Without the peer bubble, an NPC far from the host but near a peer gets no eye
  or aim bones: it cannot see the peer, and its walk does not match its movement.
- **The think rate stays omnidirectional; only crowing is a wedge.** Decisions are cheap, and an NPC
  behind a peer still has to react to it. Per-frame updates are the expensive part.
- **The scope sightline is one rule in three copies** (send rate, crow, bones), which must change
  together ([networking.md](../engine/networking.md#the-hosts-npc-stream-rates)). The scoped signal is
  the `FLAG_AIM` bit the avatar already streams.
- **Only objects whose peer-visible motion depends on the host's update rate need a bubble.** A
  helicopter streams its pose and fires from the peer's own copy, so it needs none.

**Dials, if the scope tier regresses.** They are compile-time constants, so the host build changes.
1. Targets step under x10: lower `XRR_SCOPE_SKIP` to 2 or 1 (send rate only).
2. Targets clip out of a fast swing: lower `XRR_SCOPE_TX_COS2` to widen the sightline, in all three
   copies.
3. The reach is too short: raise the radius, in all three copies.

## Weapon fire and reload

### Shells

The host counts real shells, and the peer replays the count through the mirror's own weapon. Tracers,
muzzle flash and sound then come from engine code.

1. **Host:** `CWeaponMagazined::OnShot` (and the grenade launcher's) calls `xrr_on_weapon_shot`
   (`ai/xrr_ai_broadcast.cpp`). For a host NPC that is a stalker, it counts the shell
   (`note_npc_shot`).
2. **Host:** `flush_npc_shots` sends `NPC_SHOTS` on any frame with shells pending, to every ready peer:
   `u16 count`, then per NPC `u16 id, u8 shells`. It does not depend on the view-gated bulk.
3. **Peer:** `xrr_apply_npc_shots` (`mirror/xrr_mirror_apply.cpp`) calls `fire_mirror_shells` for each
   NPC.

`fire_mirror_shells` is shared with the avatar's `ACTOR_SHOTS`
([replaying weapons on the avatar](../engine/actor-avatar-npc.md#replaying-weapons-on-the-avatar)).
It must respect how the vanilla weapon fires:
- **A burst accumulates.** `state_Fire` fires as its rate-of-fire timer allows, over several frames.
  So when the weapon is already firing, the replay extends the queue (`SetQueueSize(GetQueueSize() +
  shells)`). Only an idle weapon restarts: stop, ready, queue size, start. Restarting a firing weapon
  would drop the shells it has queued but not yet fired.
- **The magazine is refilled before each replay** (`MirrorRegistry::refill_weapon` →
  `CWeaponMagazined::RefillMagazineForMirror`). A mirror's GOAP top-up never runs, because its
  `UpdateCL` skips the object handler, and `state_Fire` stops on an empty magazine. Mirror ammo is
  cosmetic.
- **A puppeted reload is cleared first.** `FireStart` returns while the state is `eReload`, so the
  replay sets `eIdle` before a fresh burst.

Damage never rides the replay. A mirror's shots hit nothing that counts; the host's real shots hit the
peer's avatar, and the hit reaches the peer as `NPC_HIT_PEER`
([Hits](../engine/actor-avatar-npc.md#hits)).

### Reload

Reload rides the unreliable bulk. On the peer, two functions in `mirror/xrr_mirror_apply.cpp` replay
it:
- `apply_firing_state` replays the `FLAG_RELOAD` edge: on the rise, raw `SetState(eReload)` +
  `SetReloadState(eSubstateReloadBegin)` and a refill; on the fall, `SetState(eIdle)`;
- `apply_weapon_state_sync` applies the `AI_WEAPON_STATE` field with the host's own reload sub-state.

For reload, both use raw `SetState`, not `SwitchState`. Through `SwitchState`, the weapon's own reload
machine would finish at once on the force-filled magazine. A dropped packet can miss a reload
([known gaps](#known-gaps)).

## Monster abilities

Three channels, each for a different shape of event.

| Channel | Carries | Reliable | Reaches |
|---|---|---|---|
| `MONSTER_CONTROL_EDGE` | begin and end of a control com (jump, with its grounding; rotation jump, psy hit, threaten, zombie fake death) | yes, in `NPC_EDGE_BATCH` | every peer |
| The ability byte | one sticky ability at a time, in the `AI_FLAGS` `slot` field | no, in the bulk | per the stream |
| `MONSTER_ABILITY_EFFECT` | a one-shot effect, mostly on a peer's actor | yes | the targeted peer, or every peer |

How a mirror replays a control com is in
[monster abilities on mirrors](../engine/actor-avatar-npc.md#monster-abilities-on-mirrors).

### The ability byte

`MonsterAbility` (`core/xrr_engine_bridge.h`). On the host, `derive_monster_ability`
(`ai/xrr_ai_broadcast.cpp`) takes `CBaseMonster::xrr_ability` when an ability's own code set it, and
otherwise polls the monster. On the peer, `apply_monster_ability` (`mirror/xrr_mirror_apply.cpp`)
re-asserts the matching override animation on every sample that carries the ability.

| Value | Source on the host | On the peer |
|---|---|---|
| `MA_BURER_SHIELD` | polled | shield animation + particle |
| `MA_BURER_GRAVI_PREP`, `_FIRE` | set in `burer.cpp` | override animation |
| `MA_CONTROLLER_PSY_0`..`_3` | set in `controller_psy_hit.cpp` | none: the control edge replays the attack (the byte only keeps the override from being cleared) |
| `MA_THREATEN_ANIM` | polled: `cur_anim == eAnimThreaten` (bloodsucker, dogs, flesh) | override animation |
| `MA_BLOODSUCKER_VAMPIRE` | set in the vampire execute | override animation |
| `MA_BURER_ANTIAIM`, `MA_BURER_TELE` | polled | override animation |
| `MA_POLTER_TELE` | polled | nothing (the poltergeist is invisible) |
| `MA_ATTACK_ON_RUN_L`, `_R` | polled from the state machine's override animation | override animation |

0x0B–0x0F are unassigned. Before porting a vanilla control com to a mirror, log its `activate()` on
the host and confirm it actually starts. Most attack animations players see come from the state
machine's `set_override_animation`, which this byte already carries.

### Effects on the peer's actor

`MONSTER_ABILITY_EFFECT` is `XrrMonsterAbilityWire` (`net/xrr_rpc_monster_ability.cpp`): the source
monster, an `effect_type` sub-action (`MonsterEffectType`, `core/xrr_engine_bridge.h`), one float and
one vector whose meaning depends on the sub-action. The peer reads per-monster parameters (particles,
sounds, durations) from the mirror's own section, not from the wire.

- **Targeted** (`xrr_send_monster_ability_effect`, to the peer whose avatar is the target): gravi
  prepare, hit and end; psy start and end; vampire start and end; stomp hit; poltergeist detect;
  control hit and power hit.
- **To every peer** (`xrr_broadcast_monster_ability_effect`): the gravi wave, poltergeist flame and
  poltergeist death, which everyone should see.

Damage never rides an effect. The host's attack hits the avatar, and the hit reaches the peer as
`NPC_HIT_PEER`. On the peer, `xrr_handle_npc_hit_peer` (`net/xrr_rpc_npc_hit.cpp`) adds the monster
hit feedback (shake, effector, movement lock) for a Wound or Strike hit whose attacker is a monster
mirror.

### Attacking a peer's avatar

Vanilla monster abilities target `Actor()`. On the host each one also considers avatars:
- **Controller psy hit** (`controller_psy_hit.cpp`): prefers the actor, then the first live avatar it
  sees beyond the minimum range (`m_target`, `m_target_is_proxy`). Against an avatar it skips the local
  actor's effects and sends psy start and end.
- **Bloodsucker vampire:** `xrr_find_nearest_proxy` (`mirror/xrr_mirror_registry.cpp`) picks the avatar
  and sets `xrr_vampire_proxy`.
- **Burer gravi:** the prepare and hit stages send their effects to an avatar enemy; the wave is
  broadcast.
- **Poltergeist flame:** `update_schedule` targets the nearest avatar in its aura radius;
  `create_flame` broadcasts every flame. On a peer, `CPoltergeist::shedule_Update` skips
  `update_schedule`, so a mirror never makes flames of its own.
- **Pseudogiant stomp:** `on_threaten_execute` skips avatars in its own blast loop, then calls
  `xrr_on_pseudogiant_stomp`, which sends the stomp hit to every avatar in range and to the stomp's
  target. The peer runs the player's stomp block locally (`stomp_player` on the mirror).

The peer's timed particles and effectors are dropped at level teardown
(`xrr_cleanup_monster_ability_effects`).

## Telekinesis

Burer and poltergeist telekinesis is signalling only. The prop's motion is the host's real physics,
replicated like any pushed prop.

1. **Host:** the burer's tele state (`burer_state_attack_tele_inline.h`) and the poltergeist
   (`poltergeist_telekinesis.cpp`) call `xrr_tele_on_activate`, `xrr_tele_on_fire_t` and
   `xrr_tele_on_deactivate` through the bridge.
2. **Host:** `sync/xrr_telekinesis_sync.*` sends `TELE_GRAB`, then `TELE_RELEASE` (`u16 object_id,
   u8 fire_mode`). While a prop is grabbed, the physics sync keeps it out of the settled check and the
   distance cull (`xrr_tele_is_grabbed`, `sync/xrr_physics_sync.cpp`) and re-marks it every second. A
   stale grab is dropped by `xrr_tele_host_tick`, and a joiner gets the current grabs.
3. **Physics:** lift, hover, throw and fall reach the peer through `PHYS_STATE_BULK`
   (`push_kinematic_snapshot` / `apply_kinematic_interp`).
4. **Peer:** a burer grab starts its particles, and a release stops them. A throw installs a collision
   callback on the prop (`PeerBurerCollisionCallback`, `PeerPoltergeistCollisionCallback`) that
   attributes its first impact to the monster; the poltergeist's also sets the damage fraction.

**Never write a body from the telekinesis handlers on the peer.** An enabled shell on the peer would
fight the kinematic playback, audible as overlapping collision sounds. The physics sync is the only
writer. Its journey is
[physics_push_sync_journey.md](../journeys/physics_push_sync_journey.md).

## Helicopters

How a heli reaches a peer (rows, release, the binder mute) is in
[classes with their own rules](world_sync_objects.md#classes-with-their-own-rules); how heli AI targets
an avatar is in [helicopters](../engine/actor-avatar-npc.md#helicopters). This section is the live
part, in `sync/xrr_heli_sync.*` and `Helicopter.cpp` / `Helicopter2.cpp`.

A `CHelicopter` is kinematic while alive: its shell is disabled, and `MoveStep` writes `XFORM`. The
host is authoritative. On a peer every heli is a mirror (`xrr_is_mirror_heli` is
`xrr_is_peer_session()`).

1. **Host:** `xrr_heli_host_tick` sends `HELI_STATE` every 55 ms (~18 Hz), unreliable, to every ready
   peer: `u16 count`, then per heli `u16 id`, position, quaternion, `u8 flags` (bit 0 dead, bit 1 has
   enemy, bit 2 flaming), then the enemy's position when bit 1 is set.
2. **Peer:** the mirror branch of `CHelicopter::UpdateCL` interpolates the pose 100 ms in the past
   (lerp and slerp), holding at the newest snapshot rather than extrapolating.
3. **Peer, combat:** the mirror sets the streamed enemy position as its `m_enemy` and runs its own
   `UpdateWeapons()`. The machine gun and rockets fire from engine code, for the visuals only, like a
   mirror NPC's replayed shots:
   - its bullets send no hits (`CHelicopter::OnShot`, `HelicopterWeapon.cpp`, passes `send_hit`
     false for a mirror);
   - each rocket is marked remote-initiated at launch (`startRocket` →
     `CExplosive::xrr_mark_remote_initiator`), so it throws no fragment hits and its blast skips players.

   The peer's damage is the host's: the host heli's hits on the avatar arrive as `NPC_HIT_PEER`.
   `shedule_Update` keeps refilling the mirror's rockets.
4. **Peer, damage smoke:** the flaming bit calls `StartFlame()` once.
5. **Peer, death:** the dead bit becomes a pending visual death (`MirrorVisualDeath`, without enabling
   physics).
6. **Host → peer, explosion:** `ExplodeHelicopter` on the host sends `HELI_LIFECYCLE`, which carries
   only the explosion edge. The peer sets `m_mirror_explode`, so its own guarded call runs once.
7. **Peer → host, hits:** a hit by the peer's actor on a mirror heli is forwarded as `PEER_HELI_HIT`.
   The host applies it with the sender's avatar as attacker. `CHelicopter::Hit` raises
   `eHelicopterOnHit` for a `CActor` attacker, so the heli's brain turns on the peer.

On a peer, these `CHelicopter` methods return early (`xrr_is_mirror_heli`), so neither a local brain
nor a script moves the mirror: `Hit` (after forwarding the hit), `DieHelicopter`, `ExplodeHelicopter`
(unless `m_mirror_explode` is set), `SetEnemy`, `SetDestPosition`, `goByRoundPath`,
`goPatrolByPatrolPath` and `LookAtPoint`.

**Kill credit.**
- Vanilla `heli_binder:on_hit` credits "Down to Earth" only to the actor or an NPC.
- `patch_heli_kill_attribution` (`xrr_patch_common.script`) wraps it. On a lethal hit by an avatar, it
  sends the killing peer `helicopters_downed`, plus `helicopters_downed2` when the avatar's active item
  is a launcher (`XrrPda():SendStatIncrement`), once per heli.
- It runs only on the host, because a mirror's `Hit` returns before the callback.

**Classes are reached through their module.** From outside its script, an Anomaly class is
`<module>.<class>`. Wrapping `bind_heli.heli_binder.on_hit` works; wrapping `bind_heli.on_hit` installs
nothing and raises no error.

## Meet, talk and the wounded dialog

### Meet reactions

Vanilla `xr_meet` reacts only to `db.actor`. On the host, `xrr_patch_meet.script` (installed in its
`on_game_start`) extends greet and bye, "lower your weapon", gtfo and commander threats to avatars.
Unless `XrrHosting and XrrPeerCount > 0`, each replacement just calls vanilla. With peers, it calls
vanilla and then extends the result to avatars.

- It replaces `Cmeet_manager.update`, `update_state` and `set_start_distance`,
  `evaluator_contact.evaluate`, `action_meet_wait.execute` and `xr_meet.process_npc_usability`.
- Hello and bye are tracked per player (`self.xrr_flags[pid]`).
- The focus is the nearest player in meet range, stored as an id (`self.xrr_focus_id`) and resolved at
  each use, because an avatar can be released between ticks.
- Condlists are evaluated with the avatar as "the actor"; the two conditions that ignore their argument
  are patched ([meet, talk and conditions](../engine/actor-avatar-npc.md#meet-talk-and-conditions)).
  They read the avatar's safe mode (`CActor::m_bSafemode`, set from `FLAG_SAFE`) and strapped state
  (`CXrrPeerAvatar::m_xrr_strapped`, from `FLAG_STRAPPED`) through `XrrPlayers():IsProxySafemode` and
  `IsProxyWeaponStrapped`.

No message is added: the reactions ride existing channels. A meet voice line plays through
`CSoundPlayer::play`, whose hook (`sync/xrr_sound_send.cpp`) relays it. The `threat_na` pose rides the
bulk. The sim bubble keeps the evaluator ticking near a peer.

### Talking

A peer talks to or trades with an NPC by claiming it with `NPC_LOCK`; the host grants or refuses.
- **The talk gate** is `can_peer_talk_eval` (`xrr_patch_meet.script`). It judges the peer by its own
  faction ([meet, talk and conditions](../engine/actor-avatar-npc.md#meet-talk-and-conditions)), and the
  avatar's community is fixed globally ([class tests](../engine/actor-avatar-npc.md#class-tests)).
- **The NPC's live state wins over its baked profile.** When `mm.use == "false"` but
  `npc:is_talk_enabled()` is true, the gate allows talk.
  - Vanilla never produces that pair, so it means a mod enabled talk (GAMMA's Modular Tweaks enables it
    for everyone). The gate follows the mod without knowing its name.
  - There is deliberately no rule for the opposite case, a stricter mod. Nothing needs it, and
    xrRazom's own `NPC_LOCK` `DisableTalk` would look the same.
- **A talk lock sets `after_first_meet`.** In `handle_npc_lock` (`net/xrr_rpc_npc_trade.cpp`), a grant
  calls `_G.xrr_on_peer_npc_talk` and a refusal calls `_G.xrr_on_peer_npc_talk_refused`; both set the
  flag. Without it an armed neutral peer would get the threat reaction forever after talking. A trade
  lock does not set it.
- **A refusal is logged on the host** with the reason ([log lines](#log-lines)).

### The wounded dialog

The grant carries the NPC's pstor, so wounded and surrender preconditions read host state; the
mechanism is in [wounded NPCs and dialogs](../engine/actor-avatar-npc.md#wounded-npcs-and-dialogs).
The help actions run on the host (`xrr_patch_wounded.script`):
1. The peer's `transfer_medkit` and `transfer_medkit_to_hip` forward `"__help_wounded"`, and
   `transfer_bandage` forwards `"__help_wounded_bandage"`, through `SendQuestAccept`.
2. The host's handler runs vanilla's help without consuming anything: it unlocks the wound manager
   (medkit only) and gives the NPC the medkit or bandage. It aims the relation change at the acting
   peer's avatar (`XrrPlayers():GetPeerLocalIdByConn`).
3. `transfer_medkit` also counts `wounded_helped` on the peer.

## Teardown

**Quit, transition and save load: the engine destroys the mirrors.** xrRazom runs no teardown of its
own; the engine's unload is the only destroy.
1. `CLevel::remove_objects` destroys every client object, mirrors and avatars included. A same-level
   quick load reaches it without `net_Stop`.
2. It then calls `xrr_on_level_objects_removed`.
3. `XrrNetManager::on_level_objects_removed` (`net/xrr_net_level_change.cpp`) clears the mirror and
   dummy registries and ends the peer-world flag.
4. It also resets zone state, possession settles and ability effects.

The two-phase order (queues first, membership and flag only once no object is left) is in
[world teardown and load](../engine/alife-objects-ids.md#world-teardown-and-load).

**Saves never hold a mirror.**
- Every host-owned record on the peer has `flCanSave = FALSE`, and the save walk skips a whole subtree
  under such a root ([saving](../engine/alife-objects-ids.md#saving)). That is what makes the peer's own
  cross-level autosave safe to reload.
- `sync/xrr_possession.cpp` toggles the flag for items moving into and out of an avatar.
- On the peer, `xrr_on_object_net_spawn` (`sync/xrr_alife_send.cpp`) sets the client's cached copy of
  the flag back to true on inventory items, because `CGrenade::Useful` reads it. Saves read the record,
  so this changes nothing saved.

**Mid-level: a host release.** With the level up, the peer tears a mirror down through
`xrr_teardown_mirror` (`net/xrr_rpc_alife.cpp`) → `MirrorRegistry::teardown_registered`, which releases
the record's children first, then the record, both through `xrr_release_entity`
([release and destroy](../engine/alife-objects-ids.md#release-and-destroy)). An avatar id goes through
`release_player_dummy` instead.

**A corpse's weapon outlives its geoms safely.** A peer corpse keeps its active weapon's collision boxes
in its ragdoll, because a mirror's weapon never takes vanilla's drop path. When xrRazom destroys that
weapon (a corpse reconcile, an orphan destroy), `CEntityAlive::net_Relcase` strips the boxes first
(`ForgetActiveWeaponCollision`, `CharacterPhysicsSupport.cpp`); the engine fact is in
[release and destroy](../engine/alife-objects-ids.md#release-and-destroy).

## Log lines

The stream is quiet by design. What there is:
- `[xrRazom][ai-bcast] backfill seeded N alive NPCs`: the host's first tick with a peer.
- `[xrRazom][RPC-out]`, every 5 s, counts outgoing messages by their short name from
  `net/xrr_msg_table.h` (`AI_STATE_B`, `NPC_EDGE_B`, `NPC_SHOTS`, `MONST_ABIL`, `HELI_ST`, `TELE_GRAB`,
  …), so a silent channel shows as a missing name.
- Host: `[xrRazom] peer talk refused: <section> id=<id> - <reason>`, and from C++ `handle_npc_lock
  HOST: talk REFUSED`. The reason lists `use`, `meet`, `enemy_prof`, distance, `talk_enabled` and the
  rest of the gate's inputs.
- Host: `[xrRazom][wounded] __help_wounded HOST npc=… proxy=…` per medkit given.
- Warnings: `PEER_HELI_HIT: no proxy for peer …`, `PEER_HELI_HIT: proxy … not online — hit dropped`,
  `NPC_EDGE_BATCH: … exceeds remaining bytes`.
- `XRR_TRACE_MONSTER_LOCO` (`ai/xrr_ai_broadcast.cpp`) turns on `[xrRazom][monster-bcast]` per-monster
  traces; it is a compile-time switch.

To see what an install was running with, read the `xrr_` console-variable block near the top of its
log: a reset `user.ltx` (for example `xrr_host_session off`) shows there before it shows as a join
timeout.

## Known gaps

- **Reload rides the unreliable bulk.** A dropped or out-of-cone packet can miss a reload: the host
  reloads, the peer's mirror does not. The fix is a reliable reload edge in `NPC_EDGE_BATCH`, as
  `NPC_SHOTS` is for shells.
- **A short control action loses its begin edge.** One that starts and ends between two extractions of
  its NPC never sends its begin edge. Its end edge still arrives, and the peer ignores it.
- **A heli hit on a peer is judged on the host.** The tracers the peer sees come from its mirror and
  follow the streamed target, so they can miss where the host's shot hit, or the reverse.
- **The monster hit feedback is broader than vanilla's.**
  - Vanilla draws it only in `CBaseMonster::HitEntity`. The peer draws it for any Wound or Strike hit
    from a monster mirror, so the burer's gravi (the one Strike `HitEntity` call, with marks off) shows
    it too.
  - The effector is `effector_monster_hit` rather than the monster's `actor_hit_effect`; every base and
    GAMMA monster uses that one anyway.
  - Planned rule: draw it only for a `Wound` hit from a monster mirror whose weapon is the attacker,
    with the section from the mirror's `actor_hit_effect`. The change belongs in
    `xrr_handle_npc_hit_peer`, and the peer derives it without a wire change. Sending a "draw claws"
    effect from `HitEntity` was rejected: the peer can derive it from the hit it already receives.
- **A peer never feels the psy-dog aura.** `CPsyDogAura` runs from `CPsyDog::Think`, which a mirror
  never reaches, and on the host it tests only the host's own actor.
- **Locomotion is tuned for the near band only.** Mid and far bands are untuned.
- **Foot-skate remains.** Position is wire-driven and the walk cycle runs open-loop. A possible polish
  is scaling the legs' blend rate by wire speed over config speed.
- **The 20-per-tick extraction cap** stretches every NPC's interval under load; its analysis is item 9
  of [83_complexity_audit.md](../perf/83_complexity_audit.md).
- **The scope tier is coarse.** The scoped bit is binary (no zoom factor), and the sightline is
  horizontal (pitch ignored). A peer scoping a crowded distant area force-crows a 30° × 600 m wedge on
  the host; watch host CPU there.
- **The crow wedge is centred on the avatar's body**, which lags a fast camera turn. Narrowing it below
  140° needs it re-centred on the synced aim yaw first.
- **A monster's streamed heading comes from its `XFORM`**, stale until its first `UpdateCL` after a save
  load ([facing](../engine/actor-avatar-npc.md#facing)).
- **A save load has no settle before the join sync**, unlike a transition. Do not add a wall-clock one:
  its arming seam (`actor_on_first_update`) does not fire on a same-level quick load, and a wall-clock
  deadline expires at the "press any key" prompt. If a mid-placement artefact is ever seen, arm from
  `CGamePersistent::game_loaded` or count unpaused frames.
- **Why a transition-spawned mirror keeps its processing flag without being updated is not known.** The
  stale test in the apply path covers it.
- **Untested:** `ENTITY_OFFLINE` with several peers; the per-peer stream's benefit with several peers
  (one peer cannot exercise per-peer divergence); meet reactions toward avatars in-game; peer talk on
  GAMMA; surrendering to a peer; the corpse weapon geom strip (a hard-to-reproduce crash).
- **Meet keeps the host's baked profile** for greeting and animation, and the dialog, trade, use and
  tip-text branches stay actor-only. The dialog override and abuse system are untouched.
