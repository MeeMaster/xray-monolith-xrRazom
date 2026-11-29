# The options store

Engine and vanilla behaviour to know before you add or change an options-menu row, in vanilla X-Ray
and in xrRazom: how the options menu stores a value, why xrRazom's settings are console variables, when
`user.ltx` is replayed and saved, the dialog's control registries, how a page is appended, which text
keys a row uses, and where difficulty edits go. Each fact names the file and function it describes, so
you can re-check it against the tree.

Labels on each rule:
- **Vanilla** is the engine as merged from upstream (Modded Exes included), the base-game scripts, the
  engine's companion Lua, and GAMMA mods.
- **xrRazom** is what this repo adds.

The options page's XML edits go through dxml: [config-loading.md](config-loading.md). Script windows and
the rest of the UI: [ui.md](ui.md). [lua-script-env.md](lua-script-env.md) covers monkey-patching.
Where files live:
- A bare engine file is in `src/xrGame/`, except `xr_ioc_cmd.h` and `x_ray.cpp`, which are in
  `src/xrEngine/`.
- `core/` is under `src/xrGame/xrRazom/`.
- `xrRazom/gamedata/scripts/` is xrRazom's Lua. Repo-root `gamedata/scripts/` is the engine's companion
  Lua (`dxml_core`, `options_builder`, `modxml_*`). MCM is `3rd party mods/MCM/gamedata/scripts/`. Any
  other bare `*.script` is a base-game script.

## Contents

- [The options store](#the-options-store) — two stores, console variables instead of MCM, keeping a console-backed option in one, bools,
  `user.ltx` timing, the dialog's control registries, locking a panel, appending a page, caption keys,
  difficulty edits.

## The options store

**Vanilla: the options menu has two stores.** `ui_options.script`'s `UIOptions:On_Accept` writes every
changed value whose row has no `curr` functor into `axr_options.ltx`, section `[options]`. A row with
`cmd` also runs `exec_console_cmd(cmd .. " " .. value)`; console variables persist in `user.ltx`.
MCM's `ui_mcm.script` copies this code.

**xrRazom: its settings are console variables, not MCM options,** because base Anomaly has no MCM (it
is a third-party mod, `3rd party mods/MCM/`). They are owned by `core/xrr_settings.h` and registered in
`core/xrr_console_commands.cpp` (`xrr_register_console_commands`, called from `CCC_RegisterCommands`).

**Vanilla: a console-backed row has a single store (`user.ltx`) only if it has `cmd` and `curr` and no
`def`.**
1. `curr` stops `On_Accept` from writing the value into `axr_options.ltx`.
2. `UIOptions:GetDefaultValue` writes `def` into `axr_options.ltx` when the key is missing. `GetValue`
   calls it only when `GetCurrentValue` returns nil, and a console getter never returns nil.
3. The Default button reaches it anyway. `OnButton_Default` calls `Reset_opt` with `{ def = true }`, and
   `GetValue` then calls `GetDefaultValue` directly, skipping `curr`. One press writes every
   `def`-carrying row into `axr_options.ltx`, and the option now has two stores.

So:
- `options_builder.check` (`gamedata/scripts/options_builder.script`) sets `def = args.def or false`,
  so every checkbox it builds carries a `def`. Write such a row by hand:
  `{ id = …, type = "check", val = 1, cmd = …, curr = { get_console_cmd, 1, cmd } }`.
- `options_builder.list` (so `list_bool` and `list_enum`) adds a `curr` and no `def`: a ready single-store
  row. `input` and `track` add no `def`, but no `curr` either: pass one, or
  the row also lands in `axr_options.ltx` on Apply. `track` reads its range from the console variable
  (`get_variable_bounds`), so the range is declared once, in C++.
- With no `def` the Default button cannot restore anything on that row. It only drops a pending edit
  and shows the live console value again. The only default is the variable's C++ initialiser.

**Vanilla: a check row sends `on` / `off` unless it sets `bool_to_num`.** `On_Accept` turns a boolean
into `"on"` / `"off"`, or into `"1"` / `"0"` when the row has `bool_to_num = true`. `CCC_Mask::Execute`
(`xr_ioc_cmd.h`) accepts all four. `CCC_Integer::Execute` runs `atoi`, which reads `"on"` as 0, so an
integer-backed check row needs `bool_to_num`. A boolean setting should be a `CCC_Mask`.

**Vanilla: `CCC_Mask::Execute` sets the bit every time it runs.** Every Apply re-sends every changed
row, and `user.ltx` replays every variable at startup. An action hung directly on a mask's `Execute`
therefore fires on each of those.

**xrRazom: boolean settings use `CCC_XrrMask`, which acts only on a change.** `CCC_XrrMask`
(`core/xrr_console_commands.cpp`) compares the bit before and after `CCC_Mask::Execute` and calls
`xrr_settings_on_flag_changed` only when it changed. A `user.ltx` value that differs from the compiled
default is a change too, so the startup replay fires it once. `CCC_XrrPlayerName` does the same for the
name; numeric settings are plain `CCC_Integer`. The page is `modxml_xrr_options.script`; it builds its
check rows by hand, as above.

**Vanilla: `user.ltx` is replayed once, in `Startup()`.** `execUserScript()` (`x_ray.cpp`) runs the
saved console commands before any game singleton exists, with one exception: on a Steam `+connect` cold
start `xrr_steam_init` (`net/xrr_steam.cpp`, from `InitEngine`) constructs `XrrNetManager` first, with
compiled defaults. Two consequences:
1. If C++ keeps a copy of a setting in its own variable, that copy holds its compile-time value until
   the owning subsystem reads the console variable. Do that in the subsystem's constructor (on a fresh
   install there is no `user.ltx` line to replay at all) and in the variable's change hook, which covers
   the cold start.
2. `cfg_save` writes every registered variable. Run before the replay, it writes compiled defaults
   over the player's settings. Never save before it.

**Vanilla: `user.ltx` is saved on Apply and at exit.** `On_Accept` runs `cfg_save` when a changed row has
a `cmd`, or when the keybind page was shown. `destroyConsole` (`x_ray.cpp`) runs `cfg_save` on a clean
exit. A console variable written at runtime therefore persists, even when no options page touched it.

**Vanilla: the options dialog keeps no handle on its checkboxes.** `UIOptions` and MCM's `UI_MCM`
declare the control registries `_Track`, `_Check`, `_List`, `_Input` and `_Radio`, and `Reset_opt`
empties them on every render. Of the five, only `_Track` is ever filled. `Register_Check` passes its
control only to `Register`.

**xrRazom: `xrr_ui_option_lock.script` fills `_Check` and locks a panel.** It wraps `Register_Check`
and shadows `self.Register` for that one call, storing the control as `_Check["<path>/<option>"]`.
Option rows that depend on each other read it (`modxml_xrr_options.script`, the rescue and medkit
rows). Locking a panel whose values the host owns takes three steps inside a `Reset_opt` wrap:
1. Insert a `desc` row at `gr[1]` with the lock note, and remove it afterwards, even on error.
2. Remove `curr_tree.presets` for the render: a preset click fills `opt_temp` for the whole panel.
3. After the render, disable every control in the five registries. A disabled control never writes
   `opt_temp`, and `On_Accept` iterates `opt_temp` only, so Apply and Default do nothing.

Only `_Track` and the captured `_Check` hold anything: nothing fills `_List`, `_Input` or `_Radio`, so a
locked panel's lists, inputs and radios stay enabled.

**Vanilla (modded exes): `axr_main.config` is `gamedata\configs\axr_options.ltx`, read uncached.** Base
1.5.3's `ini_file_ex` (`_g.script`) caches every `r_value` / `w_value` per instance; the companion
`_g_patches.script` replaces both methods with uncached ones and `_G.ini_file_ex` with a class that has no
cache. Both `ui_mcm.get` and `ui_options.get` write a missing key's default back to the store (`ui_options.get`
only for a row with no `cmd`); only `ui_mcm.get` asserts while dxml gathers.

**Vanilla: `init_opt_coder` is not safe to re-run, so a page is appended without it.** It addresses vanilla
subtrees by hard-coded index (`options[5].gr[3]…`, `options[2].gr[3]`) and appends another
`playlist_name_*` set on each run. A page is therefore added with `table.insert(ui_options.options, …)`
inside an `init_opt_base` wrap (`modxml_xrr_options.script` `on_xml_read`). Modded Exes re-runs it anyway
after inserting its monitor or weather row (`ui_options_modded_exes.script`). It loads after the `modxml_*`
scripts (`dxml_core.script`), so our page's rows are indexed and `ui_options.get` can read them †; the
radio page should then show two `playlist_name_*` sets †. Read the console variable, which depends on none of this.

**Vanilla: an option's text keys come from its path.** The caption is `ui_mm_<path, / → _>` and the
description `…_desc`; `hint` overrides the caption key only, because `UIOptions:Update` builds the
description key from the path regardless. `options_builder.page` force-prefixes the slide id with
`slide_modded_exes_` and defaults the text key to `ui_mm_<id>_modded_exes`, so a page that is not
Modded Exes' own writes its heads and slides by hand (`modxml_xrr_options.script` `slide`).

**Vanilla: input rows coerce differently under G.A.M.M.A. UI.** Its `UIOptions:Callback_Input` turns
the value into a number on `v.val == 1`; vanilla's does on `v.val == 2`. An input that must behave the
same under both uses `val = 0` and lets the console variable range-check it (`host_lan_port`).

**Vanilla: a `CCC_String` value with spaces survives `user.ltx`, collapsed.** `CCC_LoadCFG` feeds raw
lines to the console, `text_editor::remove_spaces` (`src/xrEngine/line_edit_control.cpp`) collapses runs
of spaces and trims the edges, the command splits at the first space, and `CCC_String` keeps case. So
`"a  b"` comes back as `"a b"`, with no quoting needed.

**Vanilla: difficulty edits funnel through two functors, with exceptions.** Every gameplay- and
economy-difficulty row in the options menu calls `ui_options.func_gameplay_diff` or `func_economy_diff`,
which call `game_difficulties.set_game_factor` / `set_eco_factor`. Two paths bypass them:
- The trader-condition slider (`condition_buy_override`) uses its own `trader_cond` functor.
- New-game setup, `ui_mm_faction_select.script`, writes `alife_storage_manager.get_state().diff_game`
  and `diff_eco` directly.
