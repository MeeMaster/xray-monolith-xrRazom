# E phase 2: `docs/engine/lua-script-env.md` write report

## Changed, per section
- **Intro / Contents:** companion-Lua bullet names `callbacks_gameobject.script` / `dxml_core.script` and links the new section; Contents row added.
- **The companion gamedata (new, first body section):** companion `axr_main` keeps base names, changes only registry code (A.2); `AddScriptCallback`-added callbacks of `callbacks_gameobject` / `dxml_core` (A.3); xrRazom's companion-only registrations with their live senders, `doesn't exist!` + call stack drop (A.4, E-LS2); "check `callbacks_gameobject` before a new injection point" as a sentence; `modxml_*` glob loading + `options_builder` use, linked to ui-dxml-fonts (A.5, A.6); `_g_patches` / `aaaa_script_fixes_mp` / `modded_exes_migration` (A.7); `lua_help_ex` / `ltx_help_ex` as the fork's manual (A.8, one line).
- **The script VM and its lifetime:** `lua_debug 1` gates `global.lua` / `dynamic_callbacks.lua` / `socket.lua` / `LuaPanda.lua`; `-ldbg` → `DebuggerAttach` (L3).
- **Modules, namespaces and globals:** `-_g` picks `file_header_new` (L5, one clause).
- **Rewriting a script at load:** unlocalizer folder root only, list rebuilt per VM (L6).
- **luabind binding rules:** NULL fact step 3 now names `CGameTaskManager::RPC_UpdateTaskName`, `CStringTable::translate`, `xr_ToUTF8` (`x_ray.cpp`) (C.1–2); new paragraph on the `snprintf` format-string half, `rsDiscord` default on (C.3–5).
- **Callbacks and registries:** `dynamic_callbacks.lua` fixed — loads only under `lua_debug 1` (E-MB18/L4); new `AddScriptCallback` fact + xrRazom's ten file-scope names (L1, E-MB6); fixed-order fact relabelled "Vanilla (modded exes)", base 1.5.3 walks `pairs` (E-LS5, E-MB5); time events extended: real time, sleep pause, delay 0 = next frame, `ResetTimeEvent` / `RemoveTimeEvent`, queue dies with the VM (L2); new ltx-functor by-name vs value-held registrations fact (D.1, D.2, D.4, D.5) and the `lua_use_functor_cache` caveat (D.3, E-LS10).
- **Monkey-patching and capture timing:** wrapper that skips its original drops earlier wraps (`eva_evaluate` / PBA), plus the sanctioned-suppression sentence (vanilla-substitution audit).
- **Vanilla script state traps:** `xr_logic` "nil" save poison (B adjusted): four lazy binders only, no smart-terrain (E-LS6); "a few seconds after the actor's first update", no ~6 s (E-LS9, user answer 4); heal is a text scan, also solo (E-LS8, B.10); `try_apply_logic_section` named, linked to world_sync_objects (E-LS7).
- **Strings and formatting:** one-line cross-link to the format-string trap.

## † applied
- `add_functor` re-registration in `xrr_patch_mags_redux.script` (Mags Redux never run in-game).
- `lua_use_functor_cache` cache-on behaviour (static only).

## Not written, and why
- A.1 file count (ledger: not worth a number). A.8 `_imgui_groups.script`, LuaPanda/ImGui/`crash_save` adoption ideas: tooling, dropped by the ledger.
- L7 `alun_utils` stub: optional, low value; left out.
- E-LS11 (`intercepts` never reset): unsettled, per brief.
- D open item (does any tester run `lua_use_functor_cache 1`?): close-out question.
- C open item (any real `%` title in GAMMA tables): no evidence; not written.
- Modding-book O1–O11 and the "Decisions" list: routed to other engine docs / modding guide (O3 also covered by the new save-poison fact's `save_obj` / `load_obj` mechanism; not written separately).
- Vanilla-substitution facts for `alife-objects-ids.md` / `actor-avatar-npc.md` (E-VS1, `alife_release` gap, rank-name gap, `eva_evaluate` known gap in "Meet, talk"): other writers.

## Close-out items
- `code_issues_to_revalidate.md` rows proposed by the ledgers (not mine to write): task title as `snprintf` format + `xr_ToUTF8` no null check (C); `-ldbg` without `lua_debug 1` attach error (modding-book); time-event userdata closures (low); `character_profile` random pick on mirrors; vanilla-substitution rows 1–9 (incl. `eva_evaluate`, E-VS5 low).
- Memory edits: `bug_host_static_objects_destroyed.md` pointer + stale `try_apply_door_state` name (B); `memory_I_items.md` "intercepts never reset" (E-LS11, ask package I / the user).
- `docs/README.md`: drop the `modded_exes_gamedata_audit.md` row.
- Heal (`xrr_patch_logic_heal.script`) in-game status not re-verified by the ledger; no † added — confirm with the user if it matters.
- Optional, not written: `-overlaypath` / `-fsltx` (lead: CLAUDE.md "Logs" proposal); DLTX → `ui-dxml-fonts.md` (lead decision).
