# E — lua-script-env.md sources (phase 1 check)

Target: `docs/engine/lua-script-env.md`. Vanilla = `D:\Playground\anomaly_unpacked\scripts\` (base 1.5.3);
companion = repo-root `gamedata/scripts/`; ours = `xrRazom/gamedata/scripts/`.

## A. `docs/audits/modded_exes_gamedata_audit.md`

**Verdict:** MOVE → `lua-script-env.md`, but only a small part survives. §1.1 (its headline claim) is
wrong, §2.5 and §3 are stale, §2/§4 are adoption recommendations (no mechanism). New section proposed:
**"The companion gamedata"**, placed right after the intro's "Where files live" list (or as the first
body section before "The script VM and its lifetime"); the intro bullet on `axr_main.script` /
`_g_patches.script` / `dynamic_callbacks.lua` links to it.

### Facts to fold (each verified today)

1. **Size.** Repo-root `gamedata/scripts/` holds 72 files (71 `.script`/`.lua` + `.vscode/`), not 68.
   Not worth a number in the doc; state "the companion tree" only.
2. **The companion `axr_main.script` declares the same callback names as vanilla, plus nothing.**
   Its intercept table (`axr_main.script`, the `intercepts` table literal) lists 140 names, all also in
   vanilla 1.5.3 `axr_main.script`. What it changes is the registry *code*: `callback_set` takes
   `before_funcs` / `after_funcs` / `priority`, and `make_callback` walks `spairs(intercepts[name],
   sort_func_values_ascend)`; vanilla's `make_callback` walks plain `pairs` (hash order) and its
   `callback_set(name, func_or_userdata)` takes no ordering. → "Callbacks and registries": the
   existing "handlers run in a fixed order, not hash order" fact is labelled **Vanilla**; add that the
   ordering is the companion `axr_main.script`'s — base 1.5.3 dispatches in `pairs` order. (The intro's
   definition of "Vanilla" includes companion behaviour, so the label is not wrong, but the mechanism
   only exists because the companion tree overrides base `axr_main`.)
3. **The modded-exes callbacks are added by `callbacks_gameobject.script` and `dxml_core.script`, not
   `axr_main`.** Each calls `AddScriptCallback("<name>")` (vanilla `_g.script` `AddScriptCallback` →
   `axr_main.callback_add`) at file scope. Examples: `game_object_on_net_spawn` /
   `game_object_on_net_destroy` (fired from C++ via the `_G.CGameObject_NetSpawn` /
   `_G.CGameObject_NetDestroy` functors in `CGameObject` `GameObject.cpp`), `server_object_on_register`
   / `_unregister`, `on_before_hit_after_calcs`, `bullet_on_*`, `on_loading_screen_key_prompt` /
   `on_loading_screen_dismissed`, `on_map_right_click` / `on_map_mark_right_click` /
   `on_map_mark_menu_clicked`, `imgui_on_render` (C++: `callbacks_gameobject.on_imgui_render` functor in
   `GamePersistent.cpp`), `on_luabind_fatal_error`; `dxml_core.script` adds `on_xml_read`,
   `on_specific_character_dialog_list`, `on_specific_character_init`. → new "companion gamedata"
   section.
4. **The hard dependency is real, but on those two files, not on `axr_main`.** xrRazom registers
   companion-only callbacks: `on_loading_screen_dismissed` (`xrr_patch_paw.script`),
   `game_object_on_net_spawn` (`xrr_patch_hf_gadgets.script`), `game_object_on_net_destroy`
   (`xrr_patch_anomalous_stash.script`), the three `on_map_*` right-click/menu callbacks
   (`xrr_map_marks.script`), and `on_xml_read` via the `modxml_xrr_*.script` files. Each has a live
   sender: `_G.OnLoadingScreenDismissed`, `_G.CGameObject_NetSpawn` / `_G.CGameObject_NetDestroy`,
   `_G.COnRightClickMap` and `pda.property_box_clicked` (all `callbacks_gameobject.script`), and
   `dxml_core.xml_object` / `openXMLFile` for `on_xml_read`. Without the
   companion tree, `callback_set` prints `![axr_main callback_set] callback %s doesn't exist!` and
   returns (both vanilla and companion `callback_set`), so the registration is dropped with only that
   log line. → new section.
5. **`dxml_core.script` loads every root `modxml_*.script` by glob** (`file_list_open_ex("$game_scripts$",
   FS_ListFiles|FS_RootOnly, "modxml_*.script")`) and calls its `on_xml_read`. xrRazom ships four:
   `modxml_xrr_main_menu`, `modxml_xrr_map_spots`, `modxml_xrr_mcm_authority`, `modxml_xrr_options`;
   the file name prefix is what makes them load. → new section (one line; dxml detail belongs to
   `ui-dxml-fonts.md`, link it).
6. **`options_builder.script` is used by xrRazom.** `modxml_xrr_options.script` builds the Options →
   xrRazom page with `options_builder` (`ob.input`, `ob.track`, …). → new section, one line, link
   `ui-dxml-fonts.md`.
7. **Global patches under all Lua:** `_g_patches.script` sets `_G.MODDED_EXES_VERSION =
   get_modded_exes_version()` (engine export) and redefines `_g.script` globals (already covered for
   `RegisterScriptCallback` / `CreateTimeEvent`); `aaaa_script_fixes_mp.script` (vanilla-script fixes,
   sorts first); `modded_exes_migration.script` `on_game_start` runs per-version `exec_console_cmd`
   defaults keyed on `axr_main.config` `[modded_exes] version` (e.g. `r_wallmarks_ssa_k`,
   `g_legs_fwd_offset`). → new section, short list.
8. **Debug tooling present, unused by xrRazom:** `LuaPanda.lua` + `socket.lua`, attached from the
   ImGui `LuaDebug` menu (`imgui_lua_debug.script` → `debugger_attach`, defined in `global.lua`); `_imgui_groups.script` (`ImGui.Groups.Add`, widget ids = `imgui_on_render` ids);
   `lua_help_ex.script` / `ltx_help_ex.script` document the fork's console commands, Lua exports and ltx
   params (`crash_save`, `crash_save_count` are real cvars, `console_commands.cpp` `CMD4(CCC_Integer,
   "crash_save", &crash_saving::enabled …)`). → new section, at most 3 lines ("reference: these two
   files are the fork's own manual").

### Decisions worth keeping
- "Check the companion callback set (`callbacks_gameobject.script`) before adding a new engine
  injection point; a Lua registration may be enough" — still valid, fits CLAUDE.md's
  align-with-vanilla rule. One sentence in the new section.

### Open items + destination
- §2.1 "try LuaPanda", §2.2 "ImGui xrRazom panel", §4.5 "enable `crash_save 1` on test installs" are
  tooling ideas, not mechanism. Destination: drop, or one memory/tooling note if the user wants them
  (ask at close-out). Not folded.
- §4.1 "consider a line in CLAUDE.md": CLAUDE.md already describes repo-root `gamedata/` and its
  override position. Done; drop.

### Contradictions (doc-says / code-does)
- **A1.** §1.1: the six callbacks `on_console_execute`, `on_localization_change`,
  `on_before_save_input`, `on_before_load_input`, `actor_on_weapon_zoom_in`, `actor_on_stash_remove`
  "do not exist in vanilla Anomaly" and work only because of the bundle → all six are in vanilla 1.5.3
  `axr_main.script`'s intercept table and are fired by vanilla scripts (`_g.script`, `ui_options.script`,
  `level_input.script` / `ui_main_menu.script`, `level_input.script`, `bind_stalker_ext.script`,
  `item_backpack.script` respectively). Removing the companion tree would not break them. Settled by
  code.
- **A2.** §2.5: "xrRazom currently overrides `ui_main_menu.script` wholesale" → xrRazom ships no
  `ui_main_menu.script`; `xrr_menu.script` installs 12 methods on `ui_main_menu.main_menu`, and xrRazom
  uses DXML (`modxml_xrr_*.script`, four files). Settled.
- **A3.** §3: "`options_builder` family … xrRazom uses MCM instead" → `modxml_xrr_options.script`
  builds xrRazom's options page with `options_builder`. Settled.
- **A4.** §2.5 cites "root `DXML.md`" → no `DXML.md` at the repo root (only in stale
  `.claude/worktrees/*`). Settled.
- **A5.** §3 lists `xr_combat_ignore` among the companion files → no `xr_combat_ignore.script` in the
  companion tree today. Settled (minor).
- **A6.** "Vanilla `axr_main` drops registrations for unknown callback names" → correct, but it logs
  `callback %s doesn't exist!` with a callstack; "silently" is wrong. Settled.

### Tested / untested
- All facts are static reads; nothing needs in-game confirmation.

## B. W1 hand-off F6: the `xr_logic` "nil" save poison

Sources: `memory_W1_connect_spawn.md` §2 (proposed paragraph + proposed memory pointer), memory note
`bug_host_static_objects_destroyed.md`. Checked against vanilla `xr_logic.script` (`save_obj`, `load_obj`,
`initialize_obj`, `activate_by_section`, `configure_schemes`), the binders, `smart_terrain.script`,
`xrr_patch_logic_heal.script`, `xrr_patch_logic_section.script`.

**Verdict:** fold → `lua-script-env.md` "Vanilla script state traps", as a new fact after the timer-section
one. W1's paragraph is right in mechanism; four details need correcting (below), so use the adjusted text.

### Sentence-by-sentence check of W1's paragraph
1. "Restrictor, physic-object, heli, car and smart-terrain binders initialise `xr_logic` on their first
   update" → **true for four, wrong for smart-terrain.** `restrictor_binder:update`
   (`bind_restrictor.script`), `generic_physics_binder:update` (`bind_physic_object.script`),
   `heli_binder:update` (`bind_heli.script`), `car_binder:update` (`bind_car.script`) each run
   `if not self.initialized and db.actor then … xr_logic.initialize_obj(...)`. Stalker / monster / trader /
   smart heli logic is set up at `net_spawn` through `smart_terrain.setup_gulag_and_logic_on_spawn`
   (`xr_motivator.script`, `bind_monster.script`, `bind_trader.script`, `bind_heli.script`), not lazily.
   Drop "smart-terrain". Full sweep of `anomaly_unpacked\scripts\*.script` and the companion tree for
   `xr_logic.initialize_obj(` / `not self.initialized and db.actor`: the four `:update` sites above; the
   `net_spawn` sites (`motivator_binder:net_spawn`, `generic_object_binder:net_spawn`,
   `trader_object_binder:net_spawn`, `heli_binder:net_spawn` for non-story helis) via
   `setup_gulag_and_logic_on_spawn`; `se_smart_terrain:unregister_npc`. `bind_smart_terrain.script` calls
   no `initialize_obj`; the companion tree has none.
2. "up to ~6 s after the actor's" → **not derivable from code** (depends on the object's update
   cadence); observed figure from the original session. Drop the number or mark it observed. Untested.
3. "A save in that window stores `active_section = ""` and `section_logic = ""`" → **true.** `save_obj`
   writes `st.ini_filename or ""`, `st.section_logic or ""`, `st.active_section or ""`; before
   `initialize_obj` only `load_obj`'s `loaded_*` fields are set, so a loaded object's saved state is
   overwritten with blanks.
4. "on load `load_obj` turns `""` into the string `"nil"`" → **true for `active_section` only.**
   `load_obj`: blank `ini_filename` → nil, blank `section_logic` → nil, blank `active_section` → `"nil"`.
5. "`initialize_obj` never re-derives" → **true.** `local section = loaded and st.loaded_active_section or
   determine_section_to_activate(...)`: `"nil"` is truthy, so `determine_section_to_activate` never runs;
   `activate_by_section(…, "nil", …)` sets `active_section` / `active_scheme` to nil and returns.
6. "One more load-save cycle makes it read `section_logic = "logic"`, `active_section = ""`" → **true,
   mechanism:** with `loaded_section_logic == nil`, `initialize_obj` passes `"logic"` to
   `configure_schemes`, which stores `st.section_logic = section_logic`; `active_section` stays nil, so the
   next `save_obj` writes `"logic"` / `""`. That is what a one-shot that legitimately switched to `nil`
   saves.
7. "a peer's save request makes the host save seconds after a load" → **true:** `PEER_QUICKSAVE_REQUEST`
   (`net/xrr_msg_table.h`). In-game timing untested here.
8. "`xrr_patch_logic_heal.script` heals both forms (the second only when the logic ini has no reachable
   whole-word `nil`)" → **wording off.** `healed_initialize_obj`: gen1 = `loaded_active_section == "nil"`
   and `loaded_section_logic == nil` → re-derive (`loaded = false`). gen2 = `loaded_section_logic` set,
   the logic ini (`resolve_logic_ini`: `spawn_ini`, or the `[logic] cfg`-linked file) has `[logic] active`,
   and `logic_can_reach_nil` finds no whole-word `nil` in **any value of any section** (a text scan, not
   condlist reachability; an unreadable ini counts as "can reach nil" → honoured).
9. "and carries the loaded state through a pre-init `save_obj`" → **true:** `carried_save_obj` writes the
   `loaded_*` fields when `st.section_logic == nil and st.loaded_active_section ~= nil`, then clears them
   back.
10. **Missing:** the heal is **not session-gated** (file header; `on_game_start` installs unconditionally),
    so it changes solo behaviour too, deliberately. And both wraps are module-field replacements of
    `xr_logic.initialize_obj` / `save_obj`, reached because every binder calls them through the module
    field at call time.

### Adjusted paragraph (for "Vanilla script state traps")

> **Vanilla: a save before a binder's first update poisons its logic.** The restrictor, physic-object,
> heli and car binders (`restrictor_binder:update`, `generic_physics_binder:update`, `heli_binder:update`,
> `car_binder:update`) call `xr_logic.initialize_obj` on their first update with an actor, not at
> `net_spawn`. Until then the object's `db.storage` entry holds only `load_obj`'s `loaded_*` fields, and
> `save_obj` writes `section_logic` and `active_section` as `""`. On the next load `load_obj` reads a blank
> `section_logic` as nil but a blank `active_section` as the string `"nil"`. `initialize_obj` takes that
> truthy string as the section to activate, never calls `determine_section_to_activate`, and
> `activate_by_section` leaves the object with no active scheme. `configure_schemes` meanwhile stores
> `section_logic = "logic"`, so the next save writes `"logic"` and `""`: the same bytes a one-shot saves
> after it legitimately switched to `nil`.
>
> xrRazom: `PEER_QUICKSAVE_REQUEST` lets a peer make the host save seconds after a load, so co-op hits the
> window. `xrr_patch_logic_heal.script` wraps `xr_logic.initialize_obj` and `save_obj` in every role, solo
> included. It re-derives the first form (`loaded_section_logic` nil). It re-derives the second only when
> the object's logic ini (`spawn_ini`, or the file its `[logic] cfg` names) has `[logic] active` and no
> whole-word `nil` in any value. A `save_obj` that runs before `initialize_obj` writes the `loaded_*` state
> instead of blanks.

### Memory note `bug_host_static_objects_destroyed.md`: fact check
- The trap paragraph: as above (smart-terrain and ~6 s corrections apply).
- The heal paragraph: correct except the door guard: **`xrr_patch_activatables.try_apply_door_state` does
  not exist.** The guard is `try_apply_logic_section` in `xrr_patch_logic_section.script` (entry
  `_G.xrr_apply_logic_section`); it refuses `"nil"` for doors only, and refuses a section missing from the
  receiver's ini for doors and restrictors. Already documented in `guides/world_sync_objects.md`
  "Section replication: `LOGIC_SECTION`". W1 §2 repeats the stale name ("the door-state apply's guard is
  `xrr_patch_activatables.try_apply_door_state`").
- Open backlog (pickup direct path; `OnEntityDespawnRequest`): W1 re-checked; not E's domain, unchanged.

### Proposed memory pointer (W1's, adjusted)

> The vanilla `xr_logic` "nil" save poison and its heal (`xrr_patch_logic_heal.script`) are in
> `docs/engine/lua-script-env.md` ("Vanilla script state traps"); the door / restrictor section guard on
> replication is in `docs/guides/world_sync_objects.md` ("Section replication").
>
> **Open:** the pickup direct path may release whatever id a peer names — not re-audited since the
> shared-id rework; check before acting. (The despawn request moved to `code_issues_to_revalidate.md`.)

Frontmatter `description` should drop "behind host-side dead doors / sleep zones … release-path hardening
backlog unverified" in favour of "pointer: xr_logic nil save poison → lua-script-env.md; open: pickup
direct path". Applied at close-out (memory edits are not this agent's).

### Contradictions
- **B1.** W1 §2 / memory note: lazy init includes "smart-terrain" binders → NPC logic is set up at
  `net_spawn` (`smart_terrain.setup_gulag_and_logic_on_spawn`); the lazy four are restrictor, physic
  object, heli, car. Settled.
- **B2.** Memory note + W1 §2: door guard is `xrr_patch_activatables.try_apply_door_state` → it is
  `try_apply_logic_section` (`xrr_patch_logic_section.script`). Settled.
- **B3.** "heals the second form only when the ini has no **reachable** whole-word nil" →
  `logic_can_reach_nil` is a whole-file text scan of every value; no reachability analysis. Settled.

### Tested / untested
- Static: everything except the "~6 s" window and the co-op timing (observed in the original session; no
  log re-read here). Heal behaviour in-game not re-verified by this check.

## C. Package Q hand-off: the format-string half of the `xr_ToUTF8` chain

Sources: `closeout_Q.md` (f) (proposed text), `xrr_task_replication_guards.md` "Engine (Gap B)". Checked
against `src/xrGame/GametaskManager.cpp`, `src/xrEngine/x_ray.cpp`, `src/xrGame/Actor.cpp`,
`src/xrGame/string_table.cpp`, `src/xrGame/console_commands.cpp`, `src/xrGame/GameTask.h`.

**Verdict:** fold → `lua-script-env.md` "luabind binding rules", as a follow-on to the existing "nil or
false reaches a `const char*` parameter as NULL" fact (its step 3 already names the Discord block and
`xr_ToUTF8`). One short paragraph; nothing for "Strings and formatting" (that section is Lua-side
`strformat` / `printf`; add at most a one-line cross-link).

### Facts to fold
1. **The chain, named.** `CGameTaskManager::UpdateActiveTask` (`GametaskManager.cpp`) calls
   `RPC_UpdateTaskName` when `psDeviceFlags2.test(rsDiscord)`; the actor's Discord update in `Actor.cpp`
   calls it too (`Level().GameTaskManager().RPC_UpdateTaskName()`). `RPC_UpdateTaskName` does
   `snprintf(discord_gameinfo.task_name, 128, xr_ToUTF8(*CStringTable().translate(tr->m_Title)))`.
   → the existing fact's step 3 can name `CGameTaskManager::RPC_UpdateTaskName` instead of "the Discord
   presence block".
2. **Null half (already in the doc; confirmed).** `CStringTable::translate` returns `str_id` itself when
   it is not in the table, so a null `m_Title` (`CGameTask::SetTitle_script`, `GameTask.h`) stays null;
   `xr_ToUTF8` (`x_ray.cpp`) calls `strlen(input)` with no null check.
3. **Format-string half (missing).** The converted title is passed to `snprintf` **as the format**, with
   no arguments. A `%` in a translated title is read as a conversion: `%s` / `%c` read a vararg that is
   not there (garbage or a crash), `%%` collapses. `xr_ToUTF8` returns `input` unchanged on a conversion
   error, so the same applies to the raw string.
4. **Default on.** `console_commands.cpp` sets `psDeviceFlags2.set(rsDiscord, TRUE)` (cvar
   `discord_status`, `CCC_DiscordStatus`), so this path runs in a default install, solo included. Vanilla
   (modded-exes engine), not xrRazom.
5. **Same shape elsewhere, lower risk.** `Actor.cpp` uses `snprintf(…, xr_ToUTF8(translate(…)))` as the
   format for the level name, game mode, faction, rank and reputation; `string_table.cpp` for the fixed
   `discord_strings.*` ids. Their inputs are engine ids / fixed string-table ids, not Lua-authored text;
   the task title is the one fed by Lua functors. Mention in one clause, no list.

### Proposed text (adjusts Q's, for the end of the existing NULL fact)

> The same call has a second trap: `CGameTaskManager::RPC_UpdateTaskName` passes the converted title to
> `snprintf` as the format string, with no arguments, so a `%` in a translated title is read as a
> conversion. Discord presence is on by default (`rsDiscord`, set in `console_commands.cpp`), so both
> traps run in solo too. Keep `%` out of task titles a functor builds; the other Discord fields in
> `Actor.cpp` use the same shape, but with engine-chosen string ids. A fix belongs in `xr_ToUTF8`
> (`x_ray.cpp`) and its callers together.

### Decisions
- Q: "if either half is ever fixed, fix both together". Kept as the last sentence. Not a code change in
  this pass. `code_issues_to_revalidate.md` has only the PAW-waypoint null-`m_Title` row (Q), not the
  format-string defect or the missing null check in `xr_ToUTF8`. Proposed new row (Found by = E): "Task
  title used as the `snprintf` format; `xr_ToUTF8` has no null check | `GametaskManager.cpp`
  `CGameTaskManager::RPC_UpdateTaskName`, `x_ray.cpp` `xr_ToUTF8` | confirmed in code; no live `%` title
  found; vanilla (modded-exes)". Close-out decides.

### Open items
- Is there a real title with `%`? Static grep of `D:\Playground\anomaly_unpacked\configs\text\eng\*task*.xml`
  found no title/name string containing `%`; GAMMA / mod string tables not checked. Untested in-game.
  Destination: none (the doc states the rule; no evidence of a live hit).

### Contradictions
- None. (`xrr_task_replication_guards.md` cites line numbers, which the doc must not.)

### Tested / untested
- Static only.

## D. Package I hand-off: `useN_action_functor` resolves by name; registrations hold the value

Sources: `closeout_I.md` row (lua-script-env), `memory_I_items.md` row on `setfenv` / functors. Checked
against vanilla `ui_inventory.script` (`UIInventory:Action_Custom`), `src/xrGame/ui/UIActorMenuInventory.cpp`
(`CUIActorMenu::ProcessPropertiesBoxClicked`), `src/xrServerEntities/script_engine_inline.h`
(`CScriptEngine::functor`, `invalidate_functor_cache`), `script_engine.cpp` (`function_object`, `init`),
`script_storage.cpp`, `console_commands.cpp`, GAMMA `custom_functor_autoinject.script`
(`D:\GAMMA\mods\GAMMA.Mags.Reloaded-1.05\gamedata\scripts\`; 11 mods ship a file of that name, not
compared),
`xrr_patch_mags_redux.script`.

**Verdict:** fold → `lua-script-env.md` "Callbacks and registries", next to the time-event fact (whose
closing line "whether a wrap is seen depends on when the code reads `mod.fn`" is the same rule). Claim
confirmed, with one engine caveat Package I did not have (fact 3).

### Facts to fold
1. **Lua reader: by name at call time.** `UIInventory:Action_Custom` (`ui_inventory.script`) reads
   `SYS_GetParam(0, sec, "use"..i.."_action_functor")` on each click, splits it at `.` and calls
   `_G[mod][fn](obj)`. A wrap that replaces `mod.fn` is seen on the next click.
2. **C++ reader: also present, by name.** `CUIActorMenu::ProcessPropertiesBoxClicked`
   (`UIActorMenuInventory.cpp`) reads `use1_action_functor` … `use10_action_functor` with
   `READ_IF_EXISTS(pSettings, …)` and resolves it through `ai().script_engine().functor(functor_name, …)`
   (`CScriptEngine::functor` → `function_object`). Not established that Anomaly ever reaches this legacy
   properties-box path; the live inventory is the Lua `ui_inventory` window (GAMMA's autoinject wraps its
   `Action_Custom`). Word it as "the engine's own actor menu does the same", not as a second live reader.
3. **Caveat: the engine functor cache.** `script_engine.h` defines `USE_LUA_FUNCTOR_CACHE`. When the cvar
   `lua_use_functor_cache` is on (default `FALSE`, `script_storage.cpp`; exposed in the modded-exes
   Optimizations options page, `options_modded_exes_optimizations.script`) and `g_bootComplete`,
   `CScriptEngine::functor` caches the resolved function per dotted name + result type, and returns the
   cached value until `CScriptEngine::init` (`invalidate_functor_cache`, i.e. the next VM rebuild). With
   the cache on, every C++ `functor("<mod>.<fn>")` lookup is by value after its first call, so a wrap
   installed after that is not seen by C++ callers. The Lua `Action_Custom` path is unaffected. This is
   general (every `CScriptEngine::functor` user, e.g. `_G.CGameObject_NetSpawn`), not ltx-specific. →
   state it once, in "Modules, namespaces and globals" or right under fact 2; note that xrRazom's own C++
   → Lua calls go through `lua_getglobal` (`core/xrr_lua_call.h`), not `functor()`, so they never hit it.
   Weight: `CScriptEngine::init` clears the cache, and xrRazom's `apply()` wraps run right after, at
   `on_game_start` inside the `CALifeSimulator` constructor, before any UI click of that VM, so the cache
   cannot hold a pre-wrap value for a UI functor. It matters only for a wrap installed later (a time event, `actor_on_first_update`, a
   lazy patch).
4. **`custom_functor_autoinject.add_functor` holds the values.** GAMMA's `custom_functor_autoinject.script`
   wraps `ui_inventory.UIInventory:Action_Custom` / `Name_Custom` to call
   `self.custom_functor[i].func_action(...)`; `add_custom_functor` stores `cond_name`, `func_name`,
   `cond_action`, `func_action` as values. Calling `add_functor` again with the same `name` overwrites the
   four in place (the `custom_functor_names[name]` branch), which is how a wrap takes effect:
   `xrr_patch_mags_redux.script` replaces `magazines.eject_magazine` and then re-calls
   `add_functor("mags_load", …)`. Mod-provided, not vanilla; name it as "GAMMA's" in the doc.
5. **`RegisterScriptCallback` holds the value** — already in the doc ("the registry keys on the function
   value, so rebinding the module field does nothing"). Only cross-reference it.

### Proposed text (for "Callbacks and registries", after the time-event fact)

> **Vanilla: an ltx functor name is resolved at each call.** An item's `useN_action_functor = mod.fn` is
> looked up by name on every use: `UIInventory:Action_Custom` (`ui_inventory.script`) indexes
> `_G[mod][fn]` (the engine's own actor menu, `CUIActorMenu::ProcessPropertiesBoxClicked`, does the same
> through `CScriptEngine::functor`). Replacing `mod.fn` is seen on the next use. Registrations that take a function instead
> hold its value: `RegisterScriptCallback` (above), and GAMMA's `custom_functor_autoinject.add_functor`,
> which stores the functions per slot. A wrap reaches those only when it re-registers; calling
> `add_functor` again with the same name replaces the stored functions (xrRazom:
> `xrr_patch_mags_redux.script`).
>
> **Vanilla (modded exes): `lua_use_functor_cache` turns `CScriptEngine::functor` into a by-value lookup.**
> With the option on (default off), the engine caches each resolved name until the next VM build
> (`invalidate_functor_cache` in `CScriptEngine::init`), so a wrap installed after a name's first C++ call
> is not seen from C++. Wraps installed in `apply()` precede every lookup of that VM, and xrRazom's own
> C++ → Lua calls use `lua_getglobal`, so only a wrap installed later is exposed.

### Decisions
- None new.

### Open items + destination
- Whether any tester runs with `lua_use_functor_cache 1` (GAMMA defaults not checked: no GAMMA
  `axr_options` / `user.ltx` read here). Destination: one line under the caveat or a memory open item;
  ask the user at close-out. Untested.
- `memory_I_items.md` row "`axr_main`'s `intercepts` registry is file-local and never reset" conflicts with
  this doc's "The script VM and its lifetime" (VM rebuilt on every world entry, so `intercepts` starts
  empty). Logged as contradiction D1; I's package owns that ledger; the doc stays as is.

### Contradictions
- **D1.** `memory_I_items.md` (I): `intercepts` "never reset" across loads → `CScriptEngine::init` →
  `CScriptStorage::reinit` closes the Lua state on every world entry (doc, "The script VM and its
  lifetime"); except under `-keep_lua`. The doubled-registration symptom it describes is consistent only
  with `-keep_lua` or with re-registration inside one VM. Not settled by this check (the original
  observation is I's); flag to the user if the memory note still says so.
- **D2.** The hand-off implies C++ ltx functor resolution is always by name → true only with
  `lua_use_functor_cache` off (the default). Settled by code; folded as the caveat.

### Tested / untested
- Static only. Neither the cache-on behaviour nor the Mags Redux re-registration has been run in-game here
  (Mags Redux is disabled in the GAMMA profile, per memory).

## Inbound links to `modded_exes_gamedata_audit.md`

Outside `docs/plans/docs_cleanup/` and `docs/audits/` (searched the repo excluding `.claude/worktrees/`,
plus `.claude/commands`, `.claude/agents`, `tools/`, `CLAUDE.md` and the memory folder):
- `docs/README.md` — the audits-table row `[modded_exes_gamedata_audit.md](audits/modded_exes_gamedata_audit.md)`.
  Close-out: drop the row (the audits section goes).
- `docs/plans/docs_cleanup_scope.md` — the inventory row (scope doc, not a link; deleted with the
  folder).

No guide, engine, gamma or mt doc links it; no memory note names it.
