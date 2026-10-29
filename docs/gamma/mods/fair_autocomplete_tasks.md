# Mod notes — Fair Autocomplete Tasks Enhanced (Priler)

`492- Fair Autocomplete Tasks Enhanced - Priler` is **disabled** in the `G.A.M.M.A` profile.

## The capture-order exposure

`z_fair_autocomplete_core.script` replaces `task_manager.task_callback` at file scope, and only
there: its `on_game_start` just registers callbacks. Its file name sorts after `xrr_`.
`xrr_patch_quests.script` used to capture `task_callback` at file scope too, so its capture ran
first. Our wrapper then replaced the mod's version, on every hosted and every solo session. The capture now runs inside `apply()`. The rule:
[lua-script-env.md](../../engine/lua-script-env.md#monkey-patching-and-capture-timing).

This was the only real exposure a sweep of every `xrr_patch_*.script` capture found; see
[HOOK_SURFACE.md](../HOOK_SURFACE.md#capture-timing-audit).

## Before enabling the mod

The fix itself is untested, because the mod is off. Enabling it is not a safe test. The mod
auto-completes and auto-cancels tasks, and our `task_callback` wrapper broadcasts
`SendForcedTaskState` and runs the party consume. With the mod on, its auto-completions reach
peers for the first time. Give it a dedicated test run.
