# Mod notes — New Tasks (iTheon): party-aware triggers

`403- New Tasks - iTheon`, enabled. Patch: `xrRazom/gamedata/scripts/xrr_patch_nta.script`.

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

## Verification

Tested in-game, House of Horrors and the stash tasks included.

## Open

The cosmetic layer does not reach the peer: body-tear particles, whispers and screams. The mod
plays them through direct `particles_object` / `sound_object` calls, below the `WORLD_EFFECTOR`
wrap surface, and positional particles do not fit that message's payload (one `f32`, no
position).
