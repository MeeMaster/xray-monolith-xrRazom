# E → M: mod-author advice from `anomaly_modding_book_notes.md`

From package E (engine) for package M (`guides/modding_guide.md`). Source:
`docs/audits/anomaly_modding_book_notes.md`, which E deletes at close-out — do not link it.
Every item below was checked against the tree on 2026-10-30. Where the source was wrong, the
**corrected** fact is given (marked *source was wrong*). Anchors are file + function; no line
numbers. "Guide:" says what `modding_guide.md` already has.

Bare `*.script` = vanilla base (`D:\Playground\anomaly_unpacked\scripts\`); `gamedata/scripts/` =
repo-root companion (modded exes); `xrRazom/gamedata/scripts/` = ours; `src/` = engine.

## Patching and load order

**M1. Capture the original at `apply()` / `on_game_start` time, not at file scope.** Mods patch from
`zz*`/`zzz*` files, which sort after `xrr_*`; `axr_main.on_game_start` runs every file scope
(pass 1, name order) before any `on_game_start` (pass 2), so a file-scope capture misses later
replacements. Anchor: `gamedata/scripts/axr_main.script` `on_game_start`;
`xrRazom/gamedata/scripts/xrr_patch_client.script` `_old_item_parts_evaluate`.
Guide: rule 6 ("save the original function into a local") says *what*, not *when* — add the timing.
Engine detail already in `engine/lua-script-env.md` § Monkey-patching and capture timing; link it.

**M2. Naming a module loads it — including the "is the mod installed?" check.** Reading a global
that `_G` lacks runs `auto_load` → `CScriptEngine::process_file_if_exists` (`script_engine.cpp`),
which loads `<name>.script` if it exists. So `if not some_mod then return end` at file scope pulls
`some_mod` in ahead of its alphabetical turn. Do the check inside `apply()`/`on_game_start`, where
every file has already loaded. Use the lowercased namespace (`_G.tb_rf_receiver_packages`).
Guide: rule 5 recommends the check but not where to put it. Engine detail: lua-script-env.md
§ Modules, namespaces and globals.

**M3. A `local` patch target: wrap the callee, else unlocalize it.** A `local function` often only
calls a module field (`actor_effects.script`: local `actor_on_item_use` → `play_item_fx`); wrap
that. If the target really is a local variable/function, ship
`configs/unlocalizers/<anything>.ltx` (root of that folder only — `FS_RootOnly`) with a section named
after the script and one bare name per line; `CScriptStorage::do_file` (`script_storage.cpp`) strips
the column-0 `local` at load, line numbers kept. Sections merge across files. xrRazom examples:
`xrRazom/gamedata/configs/unlocalizers/unlocalizer_xrr_*.ltx` (five files).
Guide: not covered (§4.5 covers `xrr_rewrites` only). Engine detail: lua-script-env.md § Rewriting
a script at load.

**M4. Callback order is fixed, so don't fight it with load-order tricks.** *Source was wrong*
("unspecified"). `axr_main.callback_set` orders by tier (`RegisterScriptCallbackPre` / normal /
`Post`, `gamedata/scripts/_g_patches.script`), then the `before`/`after` lists given at
registration, then registration order. When your handler must run around another mod's: pass
`before`/`after`, or unregister theirs and call it yourself from yours
(`xrRazom/gamedata/scripts/xrr_patch_client.script` `unregister_cb`, and its
`tasks_defense` / `tasks_guide` `actor_on_first_update` unregistrations).
Guide: not covered. Engine detail: lua-script-env.md § Callbacks and registries.

**M5. Never NOP a module field after it was registered.** The registry keys on the function value
(`axr_main.callback_set`); `mod.handler = NOP` leaves the original running and breaks the matching
`UnregisterScriptCallback`. Anchor: `xrr_patch_client.script` `unregister_cb`.
Guide: not covered. Engine detail: lua-script-env.md § Callbacks and registries.

**M6. Declaring a custom callback: `AddScriptCallback(name)` before anyone registers.** *Source was
wrong* ("must be from `on_game_start`"; "xrRazom mints none"). `AddScriptCallback` (`_g.script`) is
`axr_main.callback_add`, which only creates the handler table; a `RegisterScriptCallback` for a
name not yet added logs `callback %s doesn't exist!` and is dropped (`axr_main.callback_set`).
File scope is the safe place — it runs before every `on_game_start`. xrRazom declares ten this way:
`xrr_callbacks.script` (`avatar_on_footstep`, `_jump`, `_land`, `_attach_vehicle`,
`_detach_vehicle`), `xrr_net_server.script` (`xrr_on_peer_item_take`, `_drop`,
`xrr_on_peer_new_character`), `xrr_patch_weather.script` (`xrr_on_time_advanced`),
`xrr_wounded.script` (`xrr_on_actor_revived`).
Guide: §4.6/§4.7 use these callbacks but never say how a mod declares its own.

**M7. Prefix your globals.** Engine-exported namespaces are listed in `lua_help.script` (base) and
companion `lua_help_ex.script` / `lua_help_imgui.script`; a mod global with one of those names
shadows the engine. xrRazom's own rule is the `Xrr`/`xrr_` prefix. Low priority.
Guide: not covered.

## Time events

**M8. Time events are not saved and are real-time.** The live `CreateTimeEvent` is the companion one
(`gamedata/scripts/_g_patches.script` `_G.CreateTimeEvent` / `ProcessEventQueue`): events live in
the file-local `ev_queue` and are gone after any save load or level change (new VM). The delay is
`time_global()` (real ms), and every pending event is pushed back while `has_alife_info("sleep_active")`.
`delay = 0` fires on the next frame (the check is strict, `tg <= node.timer` breaks), so it is the
idiom for polling until an `alife_create`d object comes online. `f` re-runs every frame until it
returns exactly `true`; a second create with the same `(ev_id, act_id)` is ignored;
`ResetTimeEvent` restarts the countdown. Persist anything that must survive in `m_data`.
Guide: not covered (only §6's internal use of `CreateTimeEvent`).

**M9. Pass ids, not userdata, into a time event.** Capture `obj:id()` and re-resolve with
`level.object_by_id` when it fires; a `game_object` / server object captured in the closure can
outlive the engine object. The source's "pure virtual call" mechanism is from the book and was not
reproduced here; the advice stands on its own. xrRazom's spot-checked sites capture ids
(`xrr_net_server.script`, `xrr_patch_anomalies.script`); no full sweep was done.
Guide: not covered.

## Condlists and logic

**M10. `~N` is an N % chance.** *Source was wrong* (it said `~30` = 70 %).
`xr_logic.pick_section_from_condlist` fails the condition when `infop[3] < math.random(100)`, so
`~30` passes 30 % of the time; larger N = more likely. Parser: `xr_logic.extract_conditions`.
Guide: not covered.

**M11. Condlist function params are converted with `tonumber` where possible.** *Source was wrong*
("strings only"). `xr_logic.extract_conditions` builds params with `tonumber(p) or p`, so
`=fn(5:abc)` passes `5` (number) and `"abc"`.

**M12. Task condlists get the actor as both arguments.** *Source was wrong* ("actor = nil, npc = nil").
`task_objects.script` (`on_init`, `on_fail`, `on_reversed`, rewards) and `task_manager.script`
(`on_complete`) call `xr_logic.pick_section_from_condlist(db.actor, db.actor, …)`. On a host, that
is the host's actor even when a peer did the work — which is the co-op relevance.

**M13. Two parsers, different signatures.** `xr_logic.parse_condlist(npc, section, field, src)` and
`utils_data.parse_condlist(src)`. *Source was wrong* about `alun_utils.parse_condlist`: vanilla
`utils_obj.script` replaces `_G.alun_utils` with a stub holding only `get_reputation_name`.
xrRazom uses the first (`xrr_patch_quests.script`).

**M14. A logic scheme's active section is saved per object.** `xr_logic.save_obj` writes
`st.active_section`; `load_obj` restores it as `st.loaded_active_section`, used instead of
re-evaluating `active`. Renaming a section in a scheme rewrite strands objects saved in it.

## UI

**M15. Call the base `Update` in a window override.** `CUIScriptWnd.Update(self)` inside your
`:Update()` (vanilla does it in ~68 scripts; ours: `xrr_peer_hud.script`,
`xrr_ui_peer_faction.script` `UIPeerFaction:Update`). The source's "called four times per frame"
was not confirmed — dropped.

**M16. Close your GUI on `actor_on_net_destroy`.** A window left open across a level change or save
load references a destroyed actor. xrRazom: `xrr_peer_hud.script` registers `deactivate_hud` on it.
Vanilla `Register_UI(name, path, instance)` (`_g.script`) tracks live windows in `_GUIs` /
`_GUIsInstances` — register yours so the global sweeps see it.
Guide: not covered.

## Configs (DLTX) and strings

**M17. DLTX has six forms, not five.** *Source was wrong* (omitted key delete). In
`CInifile::LTXLoad` (`src/xrCore/Xr_ini.cpp`): `![sec]` override, `@[sec]` create-or-override,
`!![sec]` section delete, `!key` key delete (`bIsDelete` → `DLTX_DELETE`), `>key = a, b` /
`<key = a` list add/remove (`CInifile::insert_item`). An override names no parent chain; parents
change via `![sec]:new_parent` / `![sec]:!old_parent` (`MergeParentSet`). Overriding an existing
section without `!`/`@` is a fatal "Duplicate section" error.

**M18. `mod_<root>_*.ltx` only patches a root file, and only from the same folder.**
`CInifile::LTXLoad` scans `mod_<FileName>_*.ltx` beside the file only when `bIsRootFile` (a file
opened through `CInifile::Load`, not one reached via `#include`). So target the root (`system.ltx` →
`mod_system_*.ltx`), not an included file. `#include "dir/*.ltx"` wildcards work (the `*.ltx`
branch of the include handler in `LTXLoad`).
Guide: §8 shows a `mod_system_*.ltx` override but not the root-file rule;
`guides/money_icons.md` states it from a real failure.

**M19. String ids are one namespace per language.** `CStringTable::Init` / `Load`
(`string_table.cpp`) load every `text\<lang>\*.xml` into one `m_StringTable`; a duplicate id is only
a debug-build `VERIFY`, and in a shipping build the later file silently wins. Prefix your ids.
Files are cp1251. (DXML edits of string tables only run for `eng`/`rus` —
`dxml_core.script` `COnXmlRead` filter; documented in `engine/ui-dxml-fonts.md`.)

**M20. Specific characters have their own two hooks.** `CSpecificCharacter` (`src/xrServerEntities/specific_character.cpp`)
calls `_G.CSpecificCharacterInit` / `_G.CSpecificCharacterDialogList`, which the companion
`dxml_core.script` turns into the callbacks `on_specific_character_init(character_id, data)` and
`on_specific_character_dialog_list(character_id, dialog_list)`. The source's "symmetric on host and
peer by construction" was not checked — dropped.

## MCM

**M21. MCM loading and the `get()` trap.** MCM loads root-level `*mcm.script` and calls
`on_mcm_load()` (`3rd party mods/MCM/gamedata/scripts/ui_mcm.script`, the `*mcm.script` file list);
`ui_mcm.get()` asserts `ui_mcm.get() cannot be called during script load or on_mcm_load()!` while
gathering. That assert text in a log means a mod ordering bug. `key_bind` options are per-machine:
`xrRazom/gamedata/scripts/xrr_mcm_authority.script` always treats them as local.
Guide: §8 covers `xrr_mcm_authority.declare`; the assert and the key_bind rule are not there.
MCM is a third-party mod, absent from base Anomaly (no `*mcm*` script in the unpacked base).

## HUD animation

**M22. `game.stop_hud_motion()` is global; `game.stop_hud_anm(name)` is not.** `StopHudMotion`
(`level_script.cpp`) calls `g_player_hud->StopScriptAnim()`, cancelling whatever `play_hud_motion`
clip is running, another mod's included (FDDA etc.). `play_hud_anm` / `stop_hud_anm(name, force)` /
`stop_all_hud_anms` work per `.anm`. Prefer the `.anm` API when you only need to stop your own.
Guide: not covered. Local-player HUD only, so low co-op relevance.

## Debugging and logs (for §10 Testing)

**M23. Lua debugger (LuaPanda).** The companion tree ships `gamedata/scripts/LuaPanda.lua`,
`global.lua` (`debugger_attach` / `debugger_stop` / `debugger_reconnect`), `.vscode/launch.json`, and
an ImGui "LuaDebug" menu (`imgui_lua_debug.script`). Set the console var `lua_debug 1`
(`console_commands.cpp`); it is read when the VM is built (`CScriptStorage::reinit`,
`script_storage.cpp`), so it takes effect on the next new game / load. `-ldbg` on the command line
auto-attaches (`CScriptEngine::init` → `CScriptStorage::DebuggerAttach`). VSCode: Lua + LuaPanda
extensions, Open Folder on `gamedata/scripts` (the source says multi-root is unsupported; not
checked). Caveat: `debugger_attach` lives in `global.lua`, which loads only under `lua_debug 1`, so
`-ldbg` alone looks like a call to a nil global (not tested).
Guide: not covered.

**M24. `clear_log` does not erase the log file.** *Source was wrong.* `CCC_ClearLog`
(`console_commands.cpp`) clears the console history (`CConsole::ClearLog`) and then calls
`xrLogger::FlushLog`, which writes buffered lines to disk. The launch-time truncation (§10 item 4)
is the only file wipe.

**M25. One install, several log/appdata roots: `-overlaypath <dir>`.** *Source was wrong* ("no
log-path or appdata override"). `CLocatorAPI` (`src/xrCore/LocatorAPI.cpp`, after FS init) re-roots
`$logs$` and `$app_data_root$` to `<dir>` under `-overlaypath`; `-fsltx <file>` (`x_ray.cpp`) picks a
different `fsgame.ltx`. Not tried for co-op testing — separate installs remain the documented
route. Worth a user decision before the guide recommends it.

## Dropped (not confirmed or not mod advice)

- `<options_item>` XML binding is "legacy" — no source for the claim.
- "GAMMA testers lack Imgui Debug Tools" — not checked against the MO2 list.
- `AddUniqueCall` as an ImGui API — it is `_g.script`'s generic per-frame `level.add_call` wrapper
  (runs until `fn` returns true); `_imgui_groups.script` merely uses it.
- Weapon ltx `movement_layer_0..5` — those are global `[hud_movement_layers]` in `defines.ltx`,
  read in `player_hud`'s constructor (`player_hud.cpp`); HUD bob, not weapon config.
- Control-lock playbook (`only_allow_movekeys`, `hide_hud_inventory`, `activate_slot(0)`) — the
  bindings exist (`level_script.cpp`), but it is generic, not co-op advice.
