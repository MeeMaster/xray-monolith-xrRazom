# UI, dxml, fonts and the options store

Engine and vanilla behaviour to know before you touch a menu, a script window, the inventory, a map
spot, an options page, an XML or ltx file at load, or HUD text, in vanilla X-Ray and in xrRazom. It covers how
script windows dispatch their callbacks and keyboard focus, which code really draws the inventory and
trade windows, how dxml edits an XML file and which name it sees, how the options menu stores a value,
and how fonts are picked and drawn. Each fact names the file and function it describes, so you can
re-check it against the tree.

Labels on each rule:
- **Vanilla** is the engine as merged from upstream (Modded Exes included), the base-game scripts, the
  engine's companion Lua, and GAMMA mods. **Vanilla (Modded Exes)** marks an upstream change that older
  Anomaly engines do not have.
- **Vanilla, fixed here** is a vanilla bug this repo fixes for everyone, not only in a session.
- **xrRazom** is what this repo adds. **Known defect** is a bug nobody has fixed yet.

The dxml API itself (`on_xml_read`, the `xml_obj` methods, worked examples) is upstream's guide,
[DXML.md](../DXML.md); this doc covers only the engine side and the traps that guide does not.
[lua-script-env.md](lua-script-env.md) covers monkey-patching, script callbacks and `printf` formatting.
Where files live:
- A bare engine file is in `src/xrGame/`; `ui/` is `src/xrGame/ui/`. `GameFont.*`, `x_ray.cpp` and
  `xr_ioc_cmd.h` are in `src/xrEngine/`; `xrXMLParser.cpp` is in `src/xrXMLParser/`; `Xr_ini.cpp` is
  in `src/xrCore/`; `luabind/` is `src/3rd party/luabind/luabind/`.
- `xrRazom/ui/`, `core/`, `sync/` and `net/` are under `src/xrGame/xrRazom/`.
- `xrRazom/gamedata/scripts/` is xrRazom's Lua. Repo-root `gamedata/scripts/` is the engine's companion
  Lua (`dxml_core`, `options_builder`, `modxml_*`). MCM is `3rd party mods/MCM/gamedata/scripts/`. Any
  other bare `*.script` is a base-game script.
- A GAMMA mod's script is under `<Mo2>\mods\<mod>\gamedata\scripts\` (the `Mo2` root is in
  `build.local.ps1`).

## Contents

- [Script windows](#script-windows) — the callback registry holds function values, keyboard capture on
  teardown, the click that commits an edit box, the live-window registry.
- [The inventory and trade windows](#the-inventory-and-trade-windows) — Lua replaces `CUIActorMenu`,
  the Lua mode hook always vetoes, adding a context-menu entry.
- [dxml and XML loading](#dxml-and-xml-loading) — which scripts dxml calls, the name a callback sees,
  aspect-ratio files, the locale filter, string-table merging, editing a cp1251 string table, the
  cache, the message-box file.
- [ltx and DLTX loading](#ltx-and-dltx-loading) — the DLTX directives, the fatal duplicate, `mod_*`
  files beside a root file, wildcard includes.
- [The main menu](#the-main-menu) — the fixed button lists, `main_menu_on_init`, the patch seams,
  greyed buttons, no pause in a session.
- [The options store](#the-options-store) — two stores, console variables instead of MCM, keeping a console-backed option in one, bools,
  `user.ltx` timing, the dialog's control registries, locking a panel, appending a page, caption keys,
  difficulty edits.
- [Map spots](#map-spots) — spots without an owner object, spots on a server-only id.
- [The PDA taskboard](#the-pda-taskboard) — GAMMA's speaker overrides, telling a sim-task giver.
- [Fonts and HUD text](#fonts-and-hud-text) — `Out` is printf-style, atlases and case, the atlas
  ladder and text size, which render phase to draw in.

## Script windows

**Vanilla: the window callback registry stores the function value, not its name.**
`CUIDialogWndEx::AddCallback` (`ui/UIScriptWnd.cpp`) stores the resolved function in the callback
entry. A Lua window's `InitCallBacks` runs inside its `__init`, so it captures the class's methods as
they were when the window was built. Consequences for a patch that reassigns `SomeClass.Method`:
- Calls that look the method up by name each time see the patch: `self:Method()` from Lua,
  `lua_getfield` from C++, and engine virtuals (luabind's `call_member` looks the name up on the class
  on every call, `luabind/src/wrapper_base.cpp`).
- A call dispatched through the registry runs the original. Nothing errors and nothing is logged; the
  button simply runs the unpatched body.

`RegisterScriptCallback` has the same trap for script callbacks; see
[lua-script-env.md](lua-script-env.md#callbacks-and-registries).

**Vanilla (Modded Exes): `AddCallback` replaces an existing (control, event) pair.** The Lua
`AddCallback` and the C++ `CUIWndCallback::AddCallback` / `AddCallbackStr` (`ui/UIWndCallback.cpp`)
look for the same control and event first and overwrite it. So re-registering a patched method per
instance never dispatches twice. Older engines append instead, and the first entry wins.

**xrRazom: a patched window method is re-registered on each instance.** `xrr_menu.script`'s
`on_main_menu_init` re-registers every patched method that the main menu's `InitCallBacks` registers,
plus its own buttons. It keeps the class assignment as well, because the same method is also called by
name elsewhere (`OnKeyboard`'s Q key calls `self:OnMessageQuitWin()`). When you patch any
`CUIScriptWnd` class, re-register, per instance, each patched method that the base's `InitCallBacks`
registers.

**Vanilla, fixed here: detaching a child that holds keyboard capture released only the mouse.**
`CUIWindow::SetKeyboardCapture` sets the capturer on every ancestor up to the dialog. Vanilla
`CUIWindow::DetachChild` released the mouse capture but not the keyboard one, so destroying a focused
edit box left every ancestor pointing at freed memory, and the next key event crashed. It is reachable
in plain Anomaly: type into an options input box, then click another options tab (`Reset_opt` clears
the scroll list). `DetachChild` (`ui/UIWindow.cpp`) now also releases the keyboard capture.

**Vanilla, fixed here: a click a button consumes never reached the focused edit box.**
`CDialogHolder::IR_UIOnKeyboardPress` (`UIDialogHolder.cpp`) dispatches a mouse click as a mouse action
before any keyboard dispatch. `CUICustomEdit` commits its text when it sees a click outside itself,
but a button under the cursor took the click first, so clicking Apply right after typing dropped the
value. Now, on any mouse button, the holder finds the focused control (`CUIWindow::GetKeyboardFocus`,
the deepest window holding keyboard capture). If the cursor is not over it, the holder sends it
`WINDOW_KEYBOARD_CAPTURE_LOST`, which makes an edit box commit. The message only notifies; it does not
release the capture.

**Vanilla: an edit box sends no per-keystroke message.** `ui/UIMessages.h` gives it only
`EDIT_TEXT_COMMIT` and `EDIT_TEXT_CANCEL`. Read a typed value on commit, as MCM does. (A window's
`OnKeyboard` and the global `on_key_press` callback still see every key.)

**Known defect: hiding a window does not release capture.** `CUIWindow::Show(false)` (`ui/UIWindow.h`)
only hides and disables. A window hidden while it, or a child, holds keyboard capture keeps it.

**Vanilla: `Register_UI` / `Unregister_UI` (`_g.script`) keep the registry of live script windows,**
in `_GUIs` and `_GUIsInstances`.

**Vanilla: a `CUIScriptWnd` in the HUD render list costs a Lua call every frame.** Every Lua subclass
is wrapped in `CWrapperBase` (`ui/uiscriptwnd_script.h`), whose `Update` is `call_member("Update")`;
`CDialogHolder::OnFrame` (`UIDialogHolder.cpp`) updates each enabled render-list window each frame.
Disabling the window stops its children's `Update` too, and `CUIProgressBar::Update` is where a bar's
inertia animates. `AddDialogToRender` takes any `CUIWindow*`, so a plain C++ window there costs no Lua.
xrRazom's `XrrTickWnd(period_ms, "module.fn")` (`xrRazom/ui/xrr_tick_wnd.cpp`) is such a window that
also calls one Lua function at most every period; the party panel uses it.

## The inventory and trade windows

**Vanilla: Lua draws the inventory, not `CUIActorMenu`.** Anomaly's `ui_inventory.script` (Tronex)
overrides `_G.GetActorMenu` and builds the inventory, loot, trade and repair windows in Lua, as class
`UIInventory`. Its right-click menu comes from `UIInventory.properties`. The C++ path
`CUIActorMenu::ActivatePropertiesBox` / `ProcessPropertiesBoxClicked` never runs. Any inventory UI
change belongs in Lua against `UIInventory`, not in C++.

**Vanilla: the Lua mode hook (`actor_menu_inventory.CUIActorMenu_OnMode_*`) always vetoes the engine
window.** `CUIGameSP::StartTrade`, `StartUpgrade` and both `StartCarBody` overloads (`UIGameSP.cpp`)
call the hook and return when it reports true. The hook sends `ActorMenu_on_before_init_mode`, which
`ui_inventory.script`'s `init_mode` handles: it calls `start()` only while the actor is alive, then sets
`flags.ret = true` unconditionally. `start()` itself opens nothing when the mode is nil, when Shift is
held over a loot target that is not a stash box, when the window is already shown, or when
`keybind_pass()` fails. Consequences:
1. A hook in those engine functions must sit above the Lua hook call. Anything below it is dead code.
2. A hook above it can run with no window opening afterwards, so any state it takes needs another
   way to be released.
3. `CUIActorMenu::Show(false)` never runs, so "window closed" has to come from Lua:
   `ActorMenu_on_mode_changed`, sent when the window calls `change_last_mode`.

**xrRazom: trade and container hooks sit above the Lua hook.** `StartTrade` takes the trader lock
(`xrr_trade_acquire_lock`) and requests stock before it; `StartCarBody` requests the container open.
`xrr_trade_lock_tick` (`sync/xrr_npc_lock.cpp`) reclaims a lock whose window never opened.

**Vanilla: a context-menu entry is one row in `self.properties`.** `UIInventory:__init` fills
`self.properties` per instance, keyed by entry name:

```lua
self.properties["my_entry"] = {
    index         = 26,                             -- sort order; vanilla uses 1..25
    name_func     = { "MyName", <args> },           -- (self, id, bag, fn_name, ...) -> string
    mode          = { inventory = true },           -- set form, see below
    cont          = { actor_bag = true },           -- set form, see below
    precondition1 = { "MyCond", <args> },           -- (self, obj, bag, fn_name, ...) -> bool
    action        = { "MyAction", <args> },         -- (self, id, bag, fn_name, ...)
}
```

- Preconditions are `precondition1`, `precondition2`, …; all must pass (`UIInventory:InitProperties`).
  A failing precondition hides the entry. `name_func` cannot: a false return falls back to `name`.
- The click runs `self.owner[item.func](self.owner, unpack(item.params))`
  (`utils_ui.script`, `UICellProperties:OnListItemDbClicked`).
- `__init` converts each row's `mode` and `cont` lists into sets with `t2k_table` once. A row added
  later must already be in `{ [key] = true }` form; a list `{ "inventory" }` silently never matches.
- Because `self.properties` belongs to the instance, add rows by wrapping `InitProperties` and guard
  with a per-instance flag. Worked example: `xrr_patch_inventory.script` (`_xrr_send_to_installed`).
- `custom_1` … `custom_10` are per-item entries read from the item section's `useN_functor`,
  `useN_action_functor`, `useN_modes` and `useN_containers`. They suit a single item, not a feature for
  every item.

## dxml and XML loading

**Vanilla: `dxml_core` calls the module function `on_xml_read()` only for root-level `modxml_*.script`
files.** It lists `modxml_*.script` in the root of `$game_scripts$` (`FS_RootOnly`), sorts the names,
and calls each module's `on_xml_read()`, which registers the `on_xml_read` callback. Its hard-coded
`force_load` table adds other modules (today only `ui_options_modded_exes`). Any other script can still
call `RegisterScriptCallback("on_xml_read", …)` itself, but it misses every XML file loaded before it
registers.

**Vanilla: a file loaded through `CXml::Load` fires the callback once, with the outer file's name.**
`CXml::Load` (`xrXMLParser.cpp`) works in this order:
1. `correct_file_name` resolves the name. Only `CUIXml` (`ui/xrUIXmlParser.cpp`) changes it, and only
   for `ui\` files: it picks the aspect-ratio variant, described below.
2. That resolved name becomes `m_xml_file_name`.
3. `ParseFile` expands every `#include` textually into one string. Includes under `ui\` are resolved
   for the aspect too.
4. `XMLLuaCallback` (`ScriptXMLInit.cpp`) calls `_G.COnXmlRead` once with the resolved name and the
   expanded string, then reloads the document from the string it gets back.

So an included file never gets a callback of its own: a callback that edits included content must
match the outer file's name. (`dxml_core.openXMLFile`, which a script calls to read a file, also sends
the callback.)

**Vanilla: `ui_core::get_xml_name` (`ui_base.cpp`) picks the aspect variant of a `ui\` file.**
`screenmode()` sorts the screen by width ÷ height: up to about 1.34 (4:3) is mode 0, above 1.8 is
mode 2, and everything between (16:10 and 16:9) is mode 1. For a name given with `.xml`:
- Mode 0 loads `foo.xml`.
- Mode 1 loads `foo_16.xml` when it exists, else `foo.xml`.
- Mode 2 asks for `foo_21.xml`. When that is missing, the `_16` retry builds the malformed `foo.xml_16`,
  which never exists, so mode 2 lands on `foo.xml`.

A name given without `.xml` never finds a `_16` or `_21` variant (the lookup tries `foo_16` without the
extension), so it always loads `foo.xml`.

A callback that matches only one of `ui\foo.xml` and `ui\foo_16.xml` is a silent no-op on the other
aspect. Match both. When the 4:3 file is a one-line `#include` of the `_16` file, as vanilla, MCM and
GAMMA's aspect-ratio mod ship the main menu, the content is identical under both names, so one callback
body works for both. Example: `modxml_xrr_main_menu.script`.

**Vanilla: one message-box file holds every template, so mods that ship it overwrite each other.**
`CUIMessageBox::InitMessageBox` (`ui/UIMessageBox.cpp`) loads every box template from
`message_box.xml` (and its `_16` variant). A mod that ships its own copy replaces every template, and
collides with every other UI mod that does.

**xrRazom: our message boxes live in their own file.** A template named `msg_box_xrr_*` is loaded from
`ui_xrrazom_message_box.xml` (`xrr_message_box_xml_file`, `xrRazom/ui/xrr_message_box_bridge.cpp`);
every other template keeps vanilla's `message_box.xml`. Name a new box `msg_box_xrr_*`. A plain error
box keeps vanilla's `message_box_ok`, so mod packs can restyle it.

**Vanilla: a string-table edit is a no-op outside English and Russian.** `COnXmlRead` skips every
`text\<lang>\` file but `eng` and `rus` ([DXML.md](../DXML.md), Intro). So when the game runs in
Ukrainian, every `on_xml_read` edit to a string table silently does nothing. If such an edit "doesn't
apply", check `[string_table] language` first. Example: the "Modded Exes, <date>" tag on the version
line is `modxml_test.script` appending to `ui_st_game_version`, so it is missing in Ukrainian.

**xrRazom: our version tag is stamped in C++, in every language.** `CStringTable::Init`
(`string_table.cpp`) appends `- xrRazom v<version>` to `ui_st_game_version` and `ls_header`. The
version is `XRR_MOD_VERSION` in `net/xrr_net_handshake.cpp`, read through `xrr_mod_version()`.

**Vanilla: string tables merge into one table per language, and the last file wins.**
`CStringTable::Init` and `Load` (`string_table.cpp`) fill a single `m_StringTable` for the language. A
duplicate id is caught only by a debug-only `VERIFY`, so in a shipping build the file loaded last
silently wins. With `use_english_text_for_missing_translations` set, `eng` loads first, so the
language's own files override it and an id they lack keeps its English text.

**xrRazom: our string tables are windows-1251, and a new string goes into all three locales.** Every
file under `xrRazom/gamedata/configs/text/{eng,rus,ukr}/` declares `encoding="windows-1251"`, has no
BOM and uses CRLF. An editor that saves UTF-8 corrupts every non-ASCII byte already in the file: all the
Cyrillic in rus and ukr, and the `•` bullets in `eng/st_items_money.xml`. Such a file is never edited in
place. Add a string this way:
1. Write the new `<string>` block to a UTF-8 scratch file `$scratch`.
2. Splice it into the table `$p` from PowerShell, at an exact line index `$i` (for example
   `$lines.IndexOf('</string_table>')`), reading the table and writing it back in cp1251:
   ```powershell
   $enc   = [Text.Encoding]::GetEncoding(1251)
   $lines = [Collections.Generic.List[string]][IO.File]::ReadAllLines($p, $enc)
   $lines.InsertRange($i, [IO.File]::ReadAllLines($scratch, [Text.Encoding]::UTF8))
   [IO.File]::WriteAllLines($p, $lines, $enc)
   ```
3. Re-parse all three locales and check that their `<string>` counts are equal:
   `$d = New-Object Xml.XmlDocument; $d.Load($p); $d.SelectNodes('//string').Count`. The new text must
   contain no `?` where a letter was.

cp1251 covers Ukrainian і, ї, є and ґ and the em-dash, so nothing needs transliterating. Ukrainian is a
live locale for the tables we ship: the eng/rus-only filter above applies to dxml edits, not to these
files.

**Vanilla: one callback's `flags.cache = true` caches the result for all.** `COnXmlRead` stores the
post-callback string per file name, and later loads of that file return it without running any
callback. This is harmless when every edit is unconditional, because the cached string already holds
them all. An edit that depends on runtime state must leave `cache` false.

## ltx and DLTX loading

**Vanilla (Modded Exes): DLTX edits an ltx file from a mod file instead of replacing it.**
`CInifile::LTXLoad` (`Xr_ini.cpp`) reads these forms:
- `![sec]` overrides an existing section; `@[sec]` does the same but creates the section when it is
  absent; `!![sec]` deletes the section.
- `!key` deletes a key. `>key = items` adds items to a comma-separated list value; `<key = items`
  removes them.
- Parents change through the override header: `![sec]:new` adds a parent, `![sec]:!old` removes one
  (`MergeParentSet`).

A plain `[sec]` that repeats a section already loaded is **fatal** (`Duplicate section … wasn't marked
as an override`), so a mod file must use an override form.

**Vanilla (Modded Exes): `mod_<root>_*.ltx` files load only beside a root file.** For a root file,
and only then (`bIsRootFile`), `LTXLoad` lists `mod_<name>_*.ltx` in the same folder and merges them
in. An `#include "…*.ltx"` with a wildcard includes every matching file in that folder.

## The main menu

**Vanilla: the menu's button lists are fixed per state.** `CUIMMShniaga::InitShniaga`
(`ui/UIMMShniaga.cpp`) builds from `menu_main` / `menu_main_last_save` (no level; the second when the
last save is valid), `menu_new_game`, `menu_main_single` / `menu_main_single_dead`, `menu_main_mm` and
`menu_network_game`. A button injected into the first two lists is therefore absent from the in-game
ESC menu.

**Vanilla: `main_menu_on_init` fires from `main_menu:__init` after `InitControls()` and
`InitCallBacks()`,** but not last: registering `on_localization_change` and
`xrs_debug_tools.on_game_start()` follow it.

**Vanilla: `CUIMessageBoxEx::SendMessage` (`ui/UIMessageBoxEx.cpp`) hides the box before forwarding a
button message to its target** (OK, YES, NO, CANCEL, QUIT_WIN, QUIT_GAME), so a menu callback that
wants the box back must show it again.

**Vanilla: `Dispatch(cmd == 2)` calls `self:OnButton_multiplayer_clicked()`, which vanilla and MCM never
define.** Its callers are the dormant MP failure paths through `CMainMenu::SwitchToMultiplayerMenu`;
with xrRazom's method defined, they open the direct-IP box.

**xrRazom: the main menu is patched at `main_menu_on_init`, never shipped whole.**
`modxml_xrr_main_menu.script` registers two callbacks, and only when
`get_console_cmd(0, "xrr_player_name")` answers, so an exe without xrRazom gets no button:
- `inject_button` on `on_xml_read`: for `ui\ui_mm_main.xml` and `ui\ui_mm_main_16.xml`, it inserts
  `btn_multiplayer` into `menu_main` and `menu_main_last_save` before `btn_quit` (appended if absent),
  skipping a list that already has one;
- `xrr_menu.on_main_menu_init` on `main_menu_on_init`: `install_methods` assigns 12 methods on the class
  once per Lua VM, then the patched methods are re-registered on the instance (see
  [Script windows](#script-windows)).

Patching at `main_menu_on_init` rather than at dxml gather patches whichever `ui_main_menu.script` won
the layer chain, and does not force-load it at gather.

**xrRazom: `CUIMMShniaga::SetButtonDisabled` / `IsButtonDisabled` grey a button by name,** and
`OnBtnClick` swallows a click on a greyed one (exported in `ui/UIWindow_script.cpp`).

**xrRazom: in a session with peers, the menu neither pauses the game nor stops its frames.**
`CMainMenu::Activate` (`MainMenu.cpp`) skips its first `Device.Pause` while `xrr_session_active()`, and
its second pause and the `seqFrame` removal whenever a peer is connected (`b_is_single` is
`IsGameTypeSingle() && !xrr_has_active_peers()`; the removal also needs no session), so `xrr_tick` keeps
running behind the ESC menu. A host with no peers yet still pauses at the second. The menu-time pump
(`xrr_menu_tick()` from `CMainMenu::OnFrame`, [networking.md](networking.md#the-inbound-queue-and-the-dispatch-pumps))
keys on `IsActive()`, which stays true behind Options, MCM and the faction screen, so a sub-dialog
does not stall it.

**Vanilla: a save from the menu re-registers the level for one frame.** `CMainMenu::Screenshot`
(`SM_FOR_GAMESAVE`) adds `g_pGameLevel` back to `seqFrame` / `seqRender`, which `Activate` removed, so the
thumbnail renders; `CMainMenu::OnFrame` removes it again after `Render->Screenshot`. `CRegistrator::Add`
does not dedupe, so the add must be skipped while `Activate` left the level registered.

## The options store

**Vanilla: the options menu has two stores.** `ui_options.script`'s `UIOptions:On_Accept` writes every
changed value whose row has no `curr` functor into `axr_options.ltx`, section `[options]`. A row with
`cmd` also runs `exec_console_cmd(cmd .. " " .. value)`; console variables persist in `user.ltx`.
MCM's `ui_mcm.script` copies this code.

**xrRazom: its settings are console variables, not MCM options,** because base Anomaly has no MCM (it
is a third-party mod, `3rd party mods/MCM/`). They are owned by `core/xrr_settings.h` and registered in
`console_commands.cpp`.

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
- `options_builder.input` and `track` add no `def`, but no builder adds a `curr` either: pass one, or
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
(`console_commands.cpp`) compares the bit before and after `CCC_Mask::Execute` and calls
`xrr_settings_on_flag_changed` only when it changed. A `user.ltx` value that differs from the compiled
default is a change too, so the startup replay fires it once. `CCC_XrrPlayerName` does the same for the
name; numeric settings are plain `CCC_Integer`. The page is `modxml_xrr_options.script`; it builds its
check rows by hand, as above.

**Vanilla: `user.ltx` is replayed once, in `Startup()`.** `execUserScript()` (`x_ray.cpp`) runs the
saved console commands before any game singleton exists. Two consequences:
1. If C++ keeps a copy of a setting in its own variable, that copy holds its compile-time value until
   the owning subsystem reads the console variable. Do that in the subsystem's constructor; on a fresh
   install there is no `user.ltx` line to replay at all.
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

**Vanilla: `axr_main.config` is `gamedata\configs\axr_options.ltx`, behind a per-instance cache.**
`ini_file_ex` (`_g.script`) caches every `r_value` / `w_value` per instance (`self.cache[s.."&"..k]`).
A wrap of the instance's methods sits above that cache. `ui_mcm.get` asserts while dxml gathers and
writes a missing key's default back to the store; `ui_options.get` does neither.

**Vanilla: `init_opt_coder` cannot be re-run, so a page is appended without it.** It addresses vanilla
subtrees by hard-coded index (`options[5].gr[3]…`, `options[2].gr[3]`) and appends another
`playlist_name_*` set on each run. A page is therefore added with `table.insert(ui_options.options, …)`
inside an `init_opt_base` wrap (`modxml_xrr_options.script` `on_xml_read`). `ui_options.get` cannot
read such a page's rows, since its missing-key fallback needs `init_opt_coder`'s index: read the
console variable instead.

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

## Map spots

**Vanilla: a map spot's owner object can be null.** The `CMapLocation` constructor
(`map_location.cpp`) looks its object id up in the local A-Life with `objects().object(id, true)`,
which returns null when the id is absent. Vanilla creates spots only for objects present in the local
A-Life; xrRazom also creates spots for ids a peer's A-Life does not hold. Every dereference of
`m_owner_se_object` in `map_location.cpp` is null-guarded. Keep new ones guarded: `UpdateSpot` runs
every frame through the minimap (`CUIMiniMap` in `ui/UIMap.cpp` → `CMapLocation::UpdateMiniMap`), even
with the PDA closed.

**Vanilla: a spot on an id the client has no object for tracks its server object.** When `net_Find`
returns null, `CMapLocation::CalcPosition` falls back to `m_owner_se_object->draw_level_position()`, and
`CMapLocation::Update` marks the spot actual whenever `m_owner_se_object` exists.

## The PDA taskboard

**Vanilla (GAMMA): the PDA Taskboard rewires "who is the player talking to" for the whole game.**
`478- Custom iTheon's PDA Taskboard` replaces, in `z_taskboard_overrides.create_overrides`, the three
functions every mod uses to ask that question. While `pda_taskboard.get_currently_processed_npc_id()`
returns an id:
- `_G.get_speaker` and `mob_trade.GetTalkingNpc` return that NPC;
- `db.actor:is_talking()` returns true.

The mod sets that private local only inside its own `prepare_task`, `accept_task` and
`trigger_generate_available_tasks`. Making `get_currently_processed_npc_id` return an id at any other
time, even for one call, puts the actor "in conversation" game-wide. A peer that did this to render a
task got a PDA that opened empty, with no tabs and no cursor, and no Lua error.

**xrRazom: never fake `get_currently_processed_npc_id`.** `xrr_patch_pda_taskboard.script` renders a
peer's task row from the host's capture instead. Treat any mod global that answers "who is the player
talking to" the same way: design the peer path so it needs no speaker.

**xrRazom: whether a giver offers sim tasks is decided by the giver NPC's section name.**
`xrr_patch_quests.script` treats an NPC as a sim giver when its section contains `sim_` or `simulation_`
or is in `_G.xrr_task_sim_overrides`. `xrr_patch_pda_taskboard.script` adds the taskboard's own sim-giver
NPC sections (`ACTUALLY_IS_SIM`, a copy of its module-local `actually_is_sim`).

## Fonts and HUD text

**Vanilla: `CGameFont::Out` is printf-style.** `Out`, `OutI` and `OutNext` (`GameFont.h`) take a format
string and varargs. A `%` in a string passed as the format reads garbage varargs and crashes. Always
pass a literal format: `pFont->Out(x, y, "%s", nick)`. For several values, `xr_sprintf` into a buffer
first. Several vanilla sites still pass text as the format, among them the pickup hint
(`CActor::PickupInfoDraw`, `Actor_Feel.cpp`) and `CActor::RenderText` (`Actor.cpp`). Don't copy their
`Out` call.

**Vanilla: `pFontArial14` draws everything in capitals.** Its atlas (`ui\ui_font_arial_14_*`) holds
capitals, digits and punctuation, so mixed-case text comes out upper-case (seen in game; the atlas is a
texture, not checkable from the tree). For mixed-case HUD text use `pFontLetterica16Russian`, the font
the pickup hint draws item names with. When unsure about a font, reuse one that an existing call site
draws lower-case text with.

**Vanilla (Modded Exes): a font picks its atlas by screen height.** `GetFontTextureName`
(`GameFont.cpp`) collects candidates from the font's section in `fonts.ltx`:
- explicit `texture_h<N>` keys, authored for height N;
- one legacy key chosen by height: `texture800` below 601, `texture` up to 1023, `texture1600` up to
  1439, `texture2160` from 1440. A missing key falls back to the next lower one.

It takes the candidate whose authored height is nearest the screen height, skipping any whose atlas
file is missing, and logs the choice as `* [font] h=…`. Older engines know only the three legacy keys
below `texture2160`.

**Vanilla: a HUD font's glyph size comes from its atlas.** `CFontManager::InitializeFonts`
(`HUDManager.cpp`) builds every font with the `CGameFont(shader, texture, flags)` constructor, which
never reads a `size` key; the glyph height is the atlas's own (`CGameFont::Initialize`). The
`fsDeviceIndependent` flag that `pFontDI` and `pFontStat` carry does not change that. So text size
steps from atlas to atlas as the resolution changes, and how well a font tracks the screen depends on
which keys its `fonts.ltx` section has. Vanilla `letterica16` / `letterica18` have no `texture2160`, so
at 4K they use the 1600 atlas; `stat_font` (`pFontStat`, the Lua `GetFontSmall()`) and `hud_font_di`
have `texture` and `texture2160` only. Check the section before relying on a font at a given
resolution.

**Vanilla: font text is buffered; textured quads are not.** `CGameFont::Out` only queues a string, and
`CGameFont::OnRender` draws the queue when the HUD flushes it. So text can be issued from
`CLevel::OnRender`. `CUIStaticItem::Render` (`UIStaticItem.cpp`) draws its quad on the spot
(`UIRender->StartPrimitive` / `FlushPrimitive`), so it belongs in the UI phase,
`CHUDManager::RenderUI`.

**xrRazom: text-only overlays may draw from the level; anything with a quad draws in the UI phase.**
`xrr_render_nameplates` (text) runs from `CLevel::OnRender`. `xrr_render_tags` and
`xrr_render_wounded` (text and quads) and `xrr_render_chat` run from `CHUDManager::RenderUI`.
