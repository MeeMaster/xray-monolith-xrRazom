# Modded-exes bundled gamedata audit

**Scope:** `gamedata/scripts/` at repo root — the Lua gamedata bundled with the modded-exes engine fork (themrdemonized/xray-monolith), 68 files. This is *not* xrRazom's own script tree (`xrRazom/gamedata/scripts/`).

**Question answered:** does this bundle bring tools/utilities we should use, or are already using without knowing it?

**Audited:** 2026-07-04.

---

## 1. Silent dependencies — we already rely on these

### 1.1 Modded `axr_main.script` callbacks (hard dependency)

The bundled `axr_main.script` is a modded replacement of Anomaly's version. It declares callbacks that do **not** exist in vanilla Anomaly (fired from the modded engine):

| Callback | Registered by xrRazom |
| --- | --- |
| `on_console_execute` | yes |
| `on_localization_change` | yes |
| `on_before_save_input` | yes |
| `on_before_load_input` | yes |
| `actor_on_weapon_zoom_in` | yes |
| `actor_on_stash_remove` | yes |

xrRazom scripts register all six. They work **only** because this bundled gamedata is deployed and the modded engine fires them. If the bundle were ever removed or the base install swapped to stock Anomaly gamedata, these registrations would silently no-op (vanilla `axr_main` drops registrations for unknown callback names).

### 1.2 Global monkey-patches under everything we run

- `aaaa_script_fixes_mp.script` — monkey-patch fixes to vanilla scripts; loads before most modules (aaaa prefix).
- `_g_patches.script` — patches `_g.script` globals; defines `_G.MODDED_EXES_VERSION` via `get_modded_exes_version()` (an engine export).
- `aaa_sound_object_patch.script`, `axr_beh_patches.script` — smaller vanilla patches.
- `modded_exes_migration.script` — applies per-version console-command defaults on game start (e.g. `g_legs_fwd_offset`, `r_wallmarks_ssa_k`).

All xrRazom Lua executes on top of this patched baseline.

---

## 2. Unused tools worth adopting

### 2.1 LuaPanda — VSCode Lua debugger

Files: `LuaPanda.lua` (Tencent, BSD-3), `socket.lua`, `imgui_lua_debug.script`.

In-game attachable debugger for VSCode: breakpoints, stepping, variable inspection, `LuaPanda.BP()` forced breaks — including inside coroutines. Started/stopped from the ImGui **Debug → LuaDebug** menu. Would replace printf-and-relaunch cycles when debugging xrRazom scripts. A `.vscode/` folder ships alongside the scripts.

### 2.2 In-game ImGui framework

Files: `imgui_helper.script` (50 KB helper layer), `_imgui_groups.script` (`ImGui.Groups.Widget(...)` registration), `zz_ui_debug_inputs.script`; engine fires the `imgui_on_render` callback.

Unused by xrRazom. Natural fit for a live debug panel — session state, peer/proxy list, mirror registry counts, RPC throughput, join-phase status — on both host and peer, instead of log-diving two processes.

### 2.3 Engine callbacks in `callbacks_gameobject.script`

Modded-exes adds script callbacks fired from C++:

- `game_object_on_net_spawn` / `game_object_on_net_destroy`
- `server_object_on_register` / `server_object_on_unregister`
- `on_before_hit_after_calcs`
- `bullet_on_init` / `bullet_on_update` / `bullet_on_impact` / `bullet_on_remove`
- `on_loading_screen_key_prompt` / `on_loading_screen_dismissed`
- `actor_on_changed_slot`, `actor_on_item_state_switch`, `npc_on_item_before_pickup`, `explosive_item_on_explode`, and more (see the file and `axr_main.script` for the full set)

xrRazom hooks spawn/die in C++ via `xrr_engine_bridge.h` — correct per project policy (heavy sync logic belongs in C++). But these are worth knowing before adding a new engine edit: if a needed hook already exists as a modded-exes callback, a thin Lua registration may beat a new engine injection point. The loading-screen pair in particular could gate join-phase UX without touching engine files.

### 2.4 Reference documentation scripts

- `lua_help_ex.script` — documents all modded-exes console commands and Lua exports. Notables: `crash_save` / `crash_save_count` (auto-save on crash — useful for peer-crash triage), `demo_record_*` family (scripted camera control with input propagation), `snd_doppler_*`, shader-scope (`sds_*`) and zoom options.
- `ltx_help_ex.script` — documents modded-exes LTX params: `ignore_collision`, `legs_visual` (first-person legs), per-weapon `base_hud_offset_*`, `scope_*_alt`, `silenced_tracers`, `fire_point_silencer`, etc.

Treat both as the canonical quick-reference for what the engine fork exposes.

### 2.5 DXML (`dxml_core.script`)

Runtime XML patching via the `on_xml_read` callback (see also root `DXML.md`). xrRazom currently overrides `ui_main_menu.script` wholesale instead. Fine as-is, but DXML is the lighter-touch option for future UI/config XML tweaks — no full-file overrides to keep in sync with upstream.

---

## 3. Not utilities — gameplay content, ignore

`true_first_person_death`, `scopeRadii`, `fakelens`, `se_projector`, `se_stmgun`, `item_weapon`, `xr_combat_ignore`, `bind_monster`, `callbacks_gameobject` gameplay portions, and the `options_builder.script` + `options_modded_exes_*` family (modded-exes' own options-menu framework — xrRazom uses MCM instead).

---

## 4. Recommendations

1. **Document the dependency** (done here; consider a line in CLAUDE.md): the six `axr_main` callbacks in §1.1 require the bundled modded-exes gamedata.
2. **Try LuaPanda** next time a Lua-side bug needs more than log statements.
3. **Consider an ImGui xrRazom panel** for live session introspection on host + peer.
4. **Check §2.3's callback list before adding any new engine injection point.**
5. Consider enabling `crash_save 1` on test installs to aid crash triage.
