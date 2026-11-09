# Mod notes — Fair Autocomplete Tasks Enhanced (Priler)

`492- Fair Autocomplete Tasks Enhanced - Priler` is **enabled** in the `G.A.M.M.A` profile.

## The capture-order exposure

`z_fair_autocomplete_core.script` replaces `task_manager.task_callback` at file scope, and only
there: its `on_game_start` just registers callbacks. Its file name sorts after `xrr_`.
`xrr_patch_quests.script` used to capture `task_callback` at file scope too, so its capture ran
first. Our wrapper then replaced the mod's version, on every hosted and every solo session. The capture now runs inside `apply()`. The rule:
[lua-script-env.md](../../engine/lua-script-env.md#monkey-patching-and-capture-timing).

This was the only real exposure a sweep of every `xrr_patch_*.script` capture found; see
[HOOK_SURFACE.md](../HOOK_SURFACE.md#capture-timing-audit).

## Only the host judges a task

`mod_patches/xrr_patch_fair_autocomplete.script` makes two changes. The peer half is verified in-game:
a join with off-level givers no longer cancels any task. The kill credit has not been run †.

- **On a peer,** `fair_autocomplete_mcm.get_config` answers `false` for `enable`. That is the mod's own
  master switch: `do_autocompletion` returns before it judges anything, and the `task_callback`
  compensation wrap passes through. The host's copy judges every task, and its verdicts reach the peer
  as `FORCED_TASK`.
- **On a host with peers,** `fair_autocomplete_kill_tracker.record_kill` and `record_hit` get
  `db.actor` in place of a killer or shooter that is an avatar, or a weapon an avatar holds. The
  mod's death and hit callbacks look these up as module globals on every call, so swapping the table
  entries reaches the callbacks it has already registered. A peer's kill counts as a player kill, not
  a companion kill, so it does not depend on `companion_kills_count`.

Known gaps:
- The mod's shot-proximity credit (`actor_on_weapon_fired`) sees only the host's shots. It is used for
  unattributed deaths, and for monsters that raise no death callback (poltergeists, controllers).
  Where nothing else credits the kill, a mutant hunt falls back to `assumed_player_no_record` and still
  completes.
- `actor_distance`, `actor_level` and `require_same_level` measure from the host's actor, not from
  the peer who made the kill.
- The mod's item-to-money compensation runs inside the `task_callback` wrap in `xrr_patch_quests`,
  the wrap that relays rewards. Whether a peer receives the compensated reward or the original items
  has not been checked †.

### Why a peer's copy cancelled every task

The peer runs its own copy of the mod. Every `check_interval` (2 s) `do_autocompletion` walks the
peer's `task_info`, which holds the host's tasks. `should_autocomplete` checks
`alife_object(task_giver_id)` before it checks the stage. A peer holds a creature only while the host
has it online near that peer ([world_sync_overview.md](../../guides/world_sync_overview.md#the-model)),
so a giver who is off-level or out of range has no record. The check returns `giver_not_found`, and
with `no_penalty_on_giver_death` on (the default) that becomes `giverdead_cancel`. After
`completion_delay` (5 s), `fire_cancellation` calls `tm:set_task_cancelled`, and
`relay_forced_state` (`xrr_patch_quests.script`) sends it to the host as a `FORCED_TASK` verdict.
The host cancels the task for the whole party. The mod removed `on_fail` from the peer's copy only, so
the host's vanilla `deactivate_task` still runs `on_fail`.

This is the same trap the peer `check_task` gate closes for vanilla's `task_giver_alive` condlist
([quest_task_sync.md](../../guides/quest_task_sync.md)). The mod reaches it from its own timer,
outside `check_task`. A sweep of GAMMA mods for `alife_object(…task_giver_id)` found no other caller
that decides an outcome outside `check_task`, so this is a mod patch, not a gap.

Without the kill-credit half, the host's copy would cancel a task that a peer had completed.
`fair_autocomplete_kill_tracker.script` credits a kill only to `AC_ID` (`is_actor`) or to an
`axr_companions` squad or an `npcx_is_companion` NPC (`is_companion`). A peer avatar is neither, so a
peer's kill of a bounty or assault target reads as `stolen_someone_else_killed`, and
`cancel_if_stolen` (on by default) cancels the task.
