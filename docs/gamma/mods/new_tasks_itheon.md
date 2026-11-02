# Mod notes — New Tasks (iTheon): party-aware triggers

`403- New Tasks - iTheon`, enabled. Patch: `xrRazom/gamedata/scripts/mod_patches/xrr_patch_nta.script`.

## The mechanism

The mod's tasks run stage machines in `task_status_functor`. On a peer, the
`CGeneralTask:check_task` wrap in `xrr_patch_quests.script` clears the task's status functor for
the call, so those functors run on the host only. They then gate every transition on
`db.actor:position()` or the host's inventory. A peer standing at the trigger point, or holding
the item, never advances the task.

The mod's m_data only saves this progress; nothing is lost on a rejoin, so no persistence patch is
needed.

Task objects store the functor's *name* and look it up in `task_status_functor[...]` on each
`check_task` tick. A wrap of the table entry therefore reaches tasks that were already given and
tasks restored from a save.

## Our patch

Shared party helpers live in `xrr_patch_common.script`: `nearest_player_dist_sqr(pos)`,
`XrrAnyPlayerWithin(target, range)`, `alive_players()`, `nearest_player_obj(pos)`, and
`player_holding(id)` / `player_holder_id(id)` for items.

`xrr_patch_nta.script` covers the tasks in three ways:

1. **Party-aware range helpers.** `nta_utils.actor_in_range` / `entity_in_range` test every
   player. That covers Living Fire, Mystery of the Swamps, Dead Night, Skyfall and Urgent Orders
   wholesale.
2. **Post-correct overlays.** The original functor runs first. The overlay acts only when the
   original left the stage unchanged and a player meets the condition the original tested on the
   host. House of Horrors, Big Game and the stash tasks work this way.
   The stash tasks share `nta_stash_task_status_functor` (Monolith Plans, Freedom intel documents,
   Pilot's PDA). There, any player holding `state[task_id].target_id` raises stage 0 to 1.
3. **Hosted reimplementations**, where a post-correct cannot work:
   - No Step Back and Hold the Ground test `db.actor` inline in both transitions. The replacement
     triggers on any player, fails only when every player has left, and keeps the kill count.
   - Baba Yaga and Mirage move `db.actor` itself (teleports).

Techniques the patch relies on:

- The mod's file-local state table is reached through its own `save_state(t)`, which stores the
  table itself (`live_state`). It is fetched per use, because `load_state` swaps the table on a
  save load.
- File-local constants are read with `debug.getupvalue`; the engine opens the debug library.
- Teleports go through `XrrPlayers():SendTeleportAll` (schematically: destination, no look
  direction, origin, game vertex), with the player who tripped the trigger as origin. The C++ radius gate picks the recipients, and with
  `xrr_sync_teleport` off only the host moves, as in vanilla.
- Area anchors follow whoever actually entered; the far-away host is never pulled in.
- A registered callback's body is redirected by swapping the module function it calls at runtime
  (`tasks_baba_yaga.teleport`, called from `actor_on_item_take`).

## The Living Fire

Prometheus revenge-kills a player who shoots him early, and a gauss head shot in the finale releases
him with explosions. The mod's code is `tasks_the_living_fire.script` (403) and `nta_utils.script`
(the winning copy is `463- Tasks QoL Pack - Serious`'s). Four parts of `xrr_patch_nta.script`:

- **Peer spawn guard** (`install_peer_spawn_guard`). `nta_utils.spawn_at_position` returns nil on a
  peer. It is the mod's spawn choke point: `spawn_helper` and `mass_spawn_helper` call it bare, so the
  module-table swap reaches them. Peer mirrors run `[death]` effects and before-hit too, and
  `alife_create` returns nil there. The rest of a death effect still runs on the peer:
  `xr_effects.destroy_with_explosion` (`z_nta_xr_effects.script`) calls
  `safe_release_manager.release`, which the peer refuses with one `[xrRazom][srm] refused host-owned …`
  line per death. Callers that dereference the returned id run only from task status functors, which a
  peer never runs.
- **One owner per branch on Prometheus** (`install_living_fire`, `skip` / `wrapped`). The mod's
  `npc_on_before_hit` is unregistered and the wrapper registered in its place; the module entry is
  written too, so a later registration by the mod gets the wrapper. A skipped hit is zeroed and healed
  (`shit.power = 0`, `npc:set_health_ex(1)`), as the mod does to every hit on him, so damage an
  earlier listener applied by script (Ballistics Overhaul) cannot kill him.

  | Shooter | Before `the_living_fire_endgame_finale` | After it |
  |---|---|---|
  | host | the host burns and dies | the mod's finale |
  | peer, on the peer | sound, no fire (spawn guard), the peer dies | skipped: the host owns release, explosions, info |
  | peer, on the host | skipped: that peer's machine runs its own revenge | the mod's finale under the identity swap; skipped if `level.object_by_id(shit.weapon_id)` is nil (`![xrRazom][nta] living fire: peer weapon … unresolved`) |

  The host skips a peer's early hit because the mod's 2 s time event would fire after the swap ends,
  with `db.actor` restored, and burn the host. The peer's hit reaches the host's listeners at all
  because Prometheus is an invulnerable stalker: [invulnerability and relayed
  hits](../../engine/actor-avatar-npc.md#invulnerability-and-relayed-hits). Under the swap the
  finale's info lands on the host's actor: [info portions](../../engine/actor-avatar-npc.md#info-portions).
- **The revenge is a real death** (`install_living_fire`, the `prometheus_kill_actor` replacement). In
  a session it repeats the mod's sequence (sound; after 2 s `zone_zhar` at the actor through
  `spawn_helper`, inert on a peer; after 0.2 s death) but ends in `db.actor:kill(db.actor)`, because a
  script's lethal `set_health_ex(0)` only downs a player in a session ([scripted health writes and
  death](../../engine/actor-avatar-npc.md#scripted-health-writes-and-death)). Both callers (the
  before-hit revenge and the stage timer) call it bare. The replacement then clears the mod's
  `hit_already` latch with `debug.setupvalue` (index found once through `upvalue`; missing → `… hit_already
  not found — latch not cleared`), because a death does not always rebuild the VM: GAMMA's soulslike
  mode vetoes `actor_on_before_death`, and a dead peer's "load last save" is a host request.
- **The quake is relayed** (`install_living_fire_quake`). After the mod's `earthquake_effect` the host
  relays its two sounds and `camera_effects\earthquake.anm` (cam id 3) through `xrr_patch_effects`
  (`relay_sound`, `relay_cam`) and stops the cam after 6 s on its own timer, as the mod does.

The rest reaches peers through general mechanisms:

- **The fire ring.** `nta_utils.spawn_at_position` with `is_anomaly` clears `flCanSave`; the cut and
  creation rows keep unsaved zones anyway ([the cut](../../guides/world_sync_objects.md#what-goes-in)).
  A peer in the host's fire is burned by its own copy: zone damage is local.
- **The explosions** ride the general
  [runtime-explosive path](../../guides/item_sync.md#runtime-explosives).
- **The hover pose, PDA news and weather FX** are the general script-animation-at-spawn, PDA news and
  weather FX mechanisms.

### Decisions

- **The revenge is a real death on both sides.** Cost accepted: a peer's "load last save" makes the
  host load its last save, rewinding the party; with `xrr_allow_peer_save_load` off the peer stays
  dead until a host save-load. Rejected: keeping `set_health_ex(0)` (downed, rescuable) for the peer.
- **A peer's hit counts as the host's on GAMMA**, including damage to engine-invulnerable neutral
  stalkers through Ballistics Overhaul. Story NPCs stay protected by GAMMA's own lists; the mod
  registers Prometheus in `grok_bo.invincible_npcs_sections` (`z_nta_compatibility.script`).
- **The finale shot is not a use-intent verb.** That would be per-mod wire for what the relayed hit
  path already does.
- **No `zone_zhar` under a shooting peer.** A peer cannot create and there is no request path; the
  kill and sounds still happen. Cosmetic.

## Verification

Tested in-game, House of Horrors, the stash tasks and The Living Fire included.

## Open

- **A peer kills a quest Sin stalker:** expected no crash and one `[srm] refused` line, as for the
  poltergeists; not run. †
- **The cosmetic layer does not reach the peer:** body-tear particles, whispers and screams. The mod
  plays them through direct `particles_object` / `sound_object` calls, below the `WORLD_EFFECTOR`
  wrap surface, and positional particles do not fit that message's payload (one `f32`, no
  position).
