# Ledger: `docs/audits/anomaly_modding_book_notes.md` (package E, phase 1)

Checked against the tree on 2026-10-30. Anchors are file + function. Vanilla base =
`D:\Playground\anomaly_unpacked\scripts\`; companion = repo-root `gamedata/scripts/`; ours =
`xrRazom/gamedata/scripts/`.

## Verdict

**MOVE confirmed, mostly ABSORBED on the engine side.** `engine/lua-script-env.md` already states,
with anchors, the unlocalizer (incl. section merge and xrRazom's own files), the luabind subclass
member copy, fixed callback order, registry keyed on the function value, `unregister_cb`, the
time-event basics, the two-pass loader and `zz*` apply-time capture. What remains:
- (b) mod-author advice → handed to package M in
  [E_to_M_modding_book.md](E_to_M_modding_book.md) (25 items, 9 of them corrections of the source).
- A small residue for `lua-script-env.md` (below, 6 facts + 1 correction of the target).
- Facts that belong in *other* engine docs (routed below, one writer per file).
- 18 contradictions (17 against the source, 1 against the target), nearly all "source stale or wrong, code right".
- Source §1.2 (PDB), §1.3 (LuaPanda), §1.4 (ImGui) are tooling ideas, not mechanism.

Overlap: the sibling ledger [E_lua_script_env_sources.md](E_lua_script_env_sources.md) (modded-exes
audit) already carries the companion callbacks (`AddScriptCallback` at file scope in
`callbacks_gameobject.script` / `dxml_core.script`, incl. `on_specific_character_*`), LuaPanda's
presence and the companion-vs-base `axr_main` ordering (E-LS5). Facts below don't repeat those; the
lua-script-env writer should merge both ledgers.

## Facts to fold into `engine/lua-script-env.md`

| # | Fact | Anchor | Section |
|---|---|---|---|
| L1 | **Custom callback names must be added before anyone registers; file scope is the safe place.** `AddScriptCallback(name)` (`_g.script`) is `axr_main.callback_add`, which only creates the handler table (logs `already exists!` on a repeat). A `RegisterScriptCallback` for a name not yet added logs `callback %s doesn't exist!` and is dropped. xrRazom adds ten at file scope: `xrr_callbacks.script` (`avatar_on_footstep/_jump/_land/_attach_vehicle/_detach_vehicle`), `xrr_net_server.script` (`xrr_on_peer_item_take/_drop`, `xrr_on_peer_new_character`), `xrr_patch_weather.script` (`xrr_on_time_advanced`), `xrr_wounded.script` (`xrr_on_actor_revived`). | `axr_main.callback_add`, `callback_set` (companion `axr_main.script`); listed files | Callbacks and registries (merge with E_lua_script_env_sources A.3) |
| L2 | **Time events: real time, paused for sleep, next-frame at delay 0, gone with the VM.** In `_g_patches.script`: `timer = time_global() + delay*1000`; `ProcessEventQueue` pushes every pending timer back by `device().time_delta` while `has_alife_info("sleep_active")`; the loop breaks on `tg <= node.timer`, so `delay = 0` fires on the next frame, never the same one; `ResetTimeEvent` re-arms from now, `RemoveTimeEvent` drops. `ev_queue` is a file-local, so pending events die with the VM (every save load / level change) — state the save/load consequence explicitly. | `_G.CreateTimeEvent`, `ResetTimeEvent`, `RemoveTimeEvent`, `ProcessEventQueue` (`_g_patches.script`) | Callbacks and registries, extend the existing time-event fact |
| L3 | **The Lua debugger is built into the VM only under `lua_debug 1`.** `CScriptStorage::reinit` reads the `lua_debug` cvar (`console_commands.cpp`) and only then loads `global.lua`, `dynamic_callbacks.lua`, `socket.lua` and `LuaPanda.lua` into `_G`. `-ldbg` makes `CScriptEngine::init` call `CScriptStorage::DebuggerAttach`, which runs `debugger_attach()` (defined in `global.lua` only). Being read at VM build, the cvar takes effect from the next world entry. | `CScriptStorage::reinit`, `CScriptStorage::DebuggerAttach` (`script_storage.cpp`); `CScriptEngine::init` (`script_engine.cpp`) | The script VM and its lifetime |
| L4 | **Correction of the target:** "Callbacks and registries" says `dynamic_callbacks.lua` "loads before `_g.script`". It loads only under `lua_debug 1` (L3); otherwise it never loads at all. The conclusion (not the live registry) holds. | `CScriptStorage::reinit` | Callbacks and registries, first fact |
| L5 | **`-_g` switches the per-file header.** `reinit` uses `file_header_new` under `-_g`, else `file_header_old` (the one the Modules section describes). Optional — one clause. | `CScriptStorage::reinit` | Modules, namespaces and globals |
| L6 | **Unlocalizer files: folder root only.** `do_file` lists `unlocalizers\` with `FS_RootOnly`; a subfolder is ignored. The list is rebuilt per VM (`unlocalizerPassed` / `unlocalizers` cleared in `CScriptEngine::init`). | `CScriptStorage::do_file`; `CScriptEngine::init` | Rewriting a script at load |
| L7 | **`alun_utils` is a stub.** `utils_obj.script` assigns `_G.alun_utils = { get_reputation_name = … }` because the engine calls `alun_utils.get_reputation_name`; nothing else lives there in base Anomaly. Optional. | `utils_obj.script` (file scope) | Modules, namespaces and globals |

## Facts for other engine docs (other E writers)

| # | Fact | Anchor | Target |
|---|---|---|---|
| O1 | Condlist grammar as Anomaly compiles it: `extract_conditions` types `+`/`-`/`=`/`!`/`~` as 1–5; params `tonumber(p) or p`; `~N` fails when `N < math.random(100)` → N % chance. | `xr_logic.extract_conditions`, `pick_section_from_condlist` | `vanilla-game-logic.md` (no condlist section yet; new short section) |
| O2 | Task condlists (`on_init`, `on_complete`, `on_fail`, `on_reversed`, reward condlists) are evaluated with `(db.actor, db.actor)` — on a host, the host's actor regardless of which player acted. | `task_objects.script`, `task_manager.script` (`on_complete`) | `vanilla-game-logic.md`, same section |
| O3 | A logic scheme's active section is saved per object (`save_obj` → `st.active_section`; `load_obj` → `loaded_active_section`, used instead of re-picking `active`). | `xr_logic.save_obj` / `load_obj` | `vanilla-game-logic.md` (or lua-script-env "Vanilla script state traps", which already holds the `on_timer` fact) |
| O4 | `game.stop_hud_motion()` stops any scripted hand motion globally (`g_player_hud->StopScriptAnim`); `stop_hud_anm(name, force)` / `stop_all_hud_anms` act on `.anm` blends. | `StopHudMotion`, `StopBlendAnm` (`level_script.cpp`) | `render-physics-anim.md` § First-person camera and HUD |
| O5 | `[hud_movement_layers] movement_layer_0..5` (`defines.ltx`) are global HUD bob `.anm`s read in `player_hud`'s constructor — not per-weapon. Low value; optional. | `player_hud.cpp` (movement-layer loop) | `render-physics-anim.md`, optional |
| O6 | DLTX forms: `![sec]`, `@[sec]` (create if absent), `!![sec]`, `!key`, `>key`/`<key`; parents via `![sec]:new` / `:!old`; a non-override duplicate section is fatal; `mod_<root>_*.ltx` beside the file only when `bIsRootFile`; `#include "…*.ltx"` globbing. | `CInifile::LTXLoad`, `insert_item`, `MergeParentSet` (`src/xrCore/Xr_ini.cpp`) | **No engine doc owns ltx loading.** E lead decides: a short section in `alife-objects-ids.md`? `build-configs.md`? or leave to `guides/money_icons.md` (root-file rule) + modding guide (M17/M18). |
| O7 | String tables: one `m_StringTable` per language; duplicate ids are a debug-only `VERIFY`, last file wins in shipping; `use_english_text_for_missing_translations` loads `eng` first. | `CStringTable::Init`, `Load` (`string_table.cpp`) | `ui-dxml-fonts.md` § Fonts and HUD text (or dxml section) |
| O8 | Map spot on a server-only id tracks: `CMapLocation::CalcPosition` falls back to `m_owner_se_object->draw_level_position()` when `net_Find` is null, and `Update` marks it actual whenever `m_owner_se_object` exists. | `CMapLocation::CalcPosition`, `CMapLocation::Update` (`map_location.cpp`) | `ui-dxml-fonts.md` § Map spots (complements the null-owner fact) |
| O9 | `Register_UI` / `Unregister_UI` keep `_GUIs` / `_GUIsInstances` of live script windows. | `_g.script` | `ui-dxml-fonts.md` § Script windows, optional |
| O10 | `-overlaypath <dir>` re-roots `$logs$` and `$app_data_root$` after FS init; `-fsltx <file>` picks the fsgame ltx. | `CLocatorAPI` FS init (`src/xrCore/LocatorAPI.cpp`); `x_ray.cpp` (`fsgame_ltx_name`) | `build-configs.md` or CLAUDE.md "Logs" — **user decision** (see Open items) |
| O11 | Crash signatures by message (not line): `Can't find spawn file`, `Spawn version mismatch - REBUILD SPAWN!`, `Saved game doesn't correspond to the spawn`, `Spawn doesn't correspond to the graph` (`CALifeSpawnRegistry`, `alife_spawn_registry.cpp`); `cross_table doesn't correspond to the AI-map` (`ai_space.cpp`); `has no bone` / `has no motion alias` (`player_hud.cpp`). HELLO now carries `xrr_local_spawn_fingerprint` (all.spawn header CRC), so a spawn mismatch should be refused at the handshake; the AI-map/cross-table is still not fingerprinted. | as listed; `xrr_local_spawn_fingerprint` (`net/xrr_net_handshake.cpp`) | `networking.md` (handshake) or `session_lifecycle.md`, which already names the spawn fingerprint — check there first; else drop |

## Decisions worth keeping (→ "Decisions" of the noted doc)

- **`server_entity_on_register/unregister` is observe-only, not a gate.** It is sent from inside each
  `se_*.script` `on_register` (`se_stalker.script` et al.), after the engine committed; the
  host-ownership gate (`xrr_is_host_owned_entity`, `core/xrr_engine_bridge.h`, plus the
  `_G.alife_release` wrapper in `xrr_core.script`) runs before the mutation. → `alife-objects-ids.md`.
- **`se_actor_on_STATE_Write/Read` cannot carry save bytes**: `se_actor.script` sends only `self`.
  → `alife-objects-ids.md` (saving).
- **`custom_ui_func` is first-person only** (`CHudItem::Load` reads it; HUD paths gated by
  `GetHUDmode`, `HudItem.cpp`); peers see the world model. → `render-physics-anim.md` decisions, one line.
- **Avatar props use `script_attachment::SetParentBone`, not `bone_callback`**
  (`xrr_attach_prop`, `player/xrr_avatar_prop.cpp`; also `player/xrr_avatar_detector.cpp`).
  → `render-physics-anim.md` § Visuals and attachments, one line.
- **No task-schema signal tells a sim task**: the discriminator is the section-name prefix, hence
  `_G.xrr_task_sim_overrides` (`xrr_patch_pda_taskboard.script`). → `guides/quest_task_sync.md`
  decisions (package Q is done; small edit at close-out) or `ui-dxml-fonts.md` § PDA taskboard.
- **Settings are console vars, not MCM, because base Anomaly has no MCM** (no `*mcm*` in the
  unpacked base; MCM lives in `3rd party mods/MCM/`). Already implied in CLAUDE.md; one line in
  `ui-dxml-fonts.md` § The options store if absent. (Source's "16 settings" is stale: 32 `xrr_*`
  commands in `console_commands.cpp`; give no count.)
- **PDBs stay in the build tree except for ProfiledDX11** — already the code comment on
  `Copy-XrrBuiltExe` / `New-XrrZip` (`lib/xrr-common.ps1`). Nothing to fold.

## Open items and where they go

| Item | Destination |
|---|---|
| Time-event closures capturing userdata: source says ~20 sites, spot-checked 3, no sweep. | `docs/plans/code_issues_to_revalidate.md`, low |
| `-ldbg` without `lua_debug 1`: `DebuggerAttach` runs `debugger_attach()`, which only `global.lua` defines, and `global.lua` loads only under `lua_debug` — looks like an error on attach. Untested. | `code_issues_to_revalidate.md`, low (upstream modded-exes code; per memory, never report upstream) |
| `character_profile` random pick: narrowed. `CSE_ALifeTraderAbstract::specific_character` rolls with `Random.randI` and stores via `set_specific_character`; `STATE_Write` persists `m_SpecificCharacter`. The mirror spawn (`mirror/xrr_mirror_spawn.cpp`) copies the visual and `m_character_name_str` explicitly but not `m_SpecificCharacter`, so a peer mirror may roll its own specific character (voice / icon / dialogs could differ; visual and name do not). Not run. | `code_issues_to_revalidate.md`, medium-low; relates to memory "Mirror spawn CSE blob" design |
| `PhantomManager` / `PsyAntenna` unverified on a peer. | `guides/world_sync_creatures.md` known gaps (package W2 done → close-out edit) |
| Source §5 triage additions (grep `mod_*_*.ltx`; grep `_functor =` / condlist fields in a mod's ltx) — not applied; HOOK_SURFACE / INVESTIGATION_GUIDE have no such step. | package G ledger (gamma docs) |
| Warfare state open; `CAbuseManager` out of scope (comment in `xrr_patch_meet.script`). | already in `gamma/mods/warfare.md`; nothing new |
| `-overlaypath` for multi-install testing (O10 / M25): contradicts the "separate install dirs only" belief; untested in co-op. | **user decision** before any doc recommends it |
| ImGui / LuaPanda / PDB adoption ideas. | drop (tooling, not mechanism), as the sibling ledger did |

## Contradictions (doc-says / code-does)

Also appended to [contradictions_E.md](contradictions_E.md) as E-MB1…E-MB18.

1. Source §1.1: `xrRazom/gamedata/` never authored an unlocalizer / five `unlocalizer_xrr_*.ltx` in `xrRazom/gamedata/configs/unlocalizers/` (lua-script-env already names one). Settled: source stale.
2. Source §1.2: build scripts have zero `pdb` references / `Copy-XrrBuiltExe` copies the pdb for ProfiledDX11, Release pdbs stay in the build tree on purpose, `New-XrrZip` skips `*.pdb` (`lib/xrr-common.ps1`). Settled: source stale.
3. Source §2 row 8: `insertElementBefore` writes into `el.parent`'s array part / `dxml_core.script` `insertElementBefore` does `table_insert(parent.kids, pos, args)`. Settled: bug fixed in the companion tree.
4. Source §2 row 3 cites `engine_lua_class_method_copy.md` / file absent; content lives in lua-script-env § luabind binding rules. Settled: link dead.
5. Source §3: callback firing order is unspecified / companion `axr_main.callback_set` + `make_callback` order by tier, `before`/`after`, index (base 1.5.3 uses `pairs` — E-LS5). Settled.
6. Source §3: `AddScriptCallback` must be registered from `on_game_start`; xrRazom mints zero / `callback_add` only needs to precede registrations; ten xrRazom names added at file scope. Settled.
7. Source §3: `~30` = 70 % / `pick_section_from_condlist`: fail when `N < math.random(100)` → 30 %. Settled: source inverted.
8. Source §3: condlist params are strings only / `extract_conditions` uses `tonumber(p) or p`. Settled.
9. Source §3: task-lifecycle condlists run with actor = nil, npc = nil / `(db.actor, db.actor)` in `task_objects.script` / `task_manager.script`. Settled.
10. Source §3: `alun_utils.parse_condlist` parses a raw string / `_G.alun_utils` is a one-field stub (`utils_obj.script`); the raw-string parser is `utils_data.parse_condlist(src)`; `xr_logic.parse_condlist` takes `(npc, section, field, src)`. Settled (a mod may define its own `alun_utils`; not checked).
11. Source §3: `clear_log` wipes the on-disk log / `CCC_ClearLog` clears console history, then `xrLogger::FlushLog` writes the buffer to disk. Settled: opposite.
12. Source §3: command-line switches are only `-_g`, `-dbg`, `-dbgdev`; no log/appdata override / `ECoreParams` (`xrParams.h`) has ~100, incl. `-keep_lua`, `-ldbg` (string test), `-overlaypath` (re-roots `$logs$` / `$app_data_root$`), `-fsltx`. Settled for the code; the *practice* consequence is a user decision.
13. Source §3 crash list: HELLO CRCs ltx only, not spawn binaries / `xrr_local_spawn_fingerprint` CRCs the all.spawn header and HELLO carries it (plus msg-table and pstor-sections CRCs). Settled: gap closed for spawn; AI-map not covered.
14. Source §4: `xrr_mirror_prop.cpp` / `xrr_mirror_detector.cpp` use `SetParentBone` / files are `player/xrr_avatar_prop.cpp` / `xrr_avatar_detector.cpp`. Settled: anchor moved.
15. Source §3: weapon ltx maps movement state (`movement_layer_0..5`) / global `[hud_movement_layers]` in `defines.ltx`, `player_hud.cpp`. Settled.
16. Source §3: `CActor` and `CAI_Stalker` are siblings under `DLL_Pure` / closest common base is `CEntityAlive` (`Actor.h`; `CAI_Stalker` → `CCustomMonster` → `CEntityAlive`). Settled: imprecise.
17. Source §3: DLTX has five directives / six — `!key` key delete (`bIsDelete` → `DLTX_DELETE`, `LTXLoad`) omitted. Settled.
18. Target `lua-script-env.md`: `dynamic_callbacks.lua` loads before `_g.script` / it loads only under `lua_debug 1` (`CScriptStorage::reinit`). Settled: target imprecise (L4).

Also stale, minor: source §1.4 treats `AddUniqueCall` as ImGui API (it is `_g.script`'s generic
`level.add_call` wrapper); source §3 vanilla console prefix list is incomplete (`lua_`, `hit_`, …) but
no command starts with `xrr_` except ours.

## In-game-status claims

- Source's README row marks it `reference †`; it makes no tested/untested claims about features.
- No disagreement found with other records.
- Source §1.3 LuaPanda workflow (VSCode, `-ldbg` auto-attach) is from the book, not run here (see
  the `-ldbg` open item).

## Dropped as unconfirmed

`CUIScriptWnd.Update` "four times per frame"; `<options_item>` "legacy"; "GAMMA lacks Imgui Debug
Tools"; specific-character callbacks "symmetric by construction"; the book's userdata-closure
"pure virtual" mechanism (advice kept, mechanism not); MCM storage split (ui-dxml-fonts § The options
store is the stronger source).
