# Anomaly Modding Book — study notes

Source: <https://github.com/TheParaziT/anomaly-modding-book>, cloned at
`D:\Playground\anomaly-modding-book`. Read at commit `3e94db6` (2026-05-14).

Why it is worth trusting on the parts we care about: the contributor list includes
**demonized** (author of the modded exes this engine forks), **Ishmaeel** (DLTX/DXML),
and **NLTP_ASHES** (MCM). The plumbing chapters are written by the people who wrote
the plumbing. The rest — Blender, level compiling, textures, audio, SDK — is ~70% of
the book by volume and has no bearing on us.

Everything below was cross-checked against the actual engine source, the vanilla
scripts, and our own tree. Where the book and our notes disagreed, the source
decides; those verdicts are recorded, not hidden.

---

## 1. Capabilities we ship and do not use

### 1.1 Lua Variables Unlocalizer — the missing tool for `local` patch targets

`src/xrServerEntities/script_storage.cpp:820-876`. At VM build, `CScriptStorage::do_file`
scans `$game_config$\unlocalizers\*.ltx` (root only, no subfolders, merged across the
whole db0 + loose-gamedata override chain) and text-rewrites the named script *before*
compiling it:

```ini
[some_mod_script]        ; section = script filename without .script
some_local_table         ; one bare name per line
some_local_function
```

Supported shapes: `local x = v`, bare `local x`, `local a,b,c`, `local a,b,c = v1,v2,v3`,
`local function f`. Silently ignored: `local x; local y` and any multi-`local`-per-line form.

Two properties that make it usable for us:

- **Sections merge additively.** `script_storage.cpp:859-869` — the `.clear()` only runs
  when the section is seen for the first time; every file then `insert`s. An `xrr_*.ltx`
  can extend a section the upstream modded-exes files already declare without clobbering it.
- **Line numbers are preserved** (the rewrite is in-place on the same line), so stack
  traces stay meaningful.

Status: repo-root `gamedata/configs/unlocalizers/` carries 14 upstream files.
`xrRazom/gamedata/` has never authored one.

This is the answer to the case our `xrr_patch_*.script` function-wrapping idiom
structurally cannot reach: **the patch target is a variable, not a function**. It is
config-only, per-engine rather than per-mod, and does not fork the mod's file.

Fallback when unlocalizing is unwanted: the book's own trick — a `local` function often
only delegates to a non-local one (`actor_effects.actor_on_item_use` → `play_item_fx`);
patch the callee instead.

### 1.2 PDB is built every time and never deployed

`_build/_game/bin_dbg/AnomalyDX11AVX.pdb` exists (234 MB, matching the current build).
`build.ps1` and `build_gamma.ps1` contain **zero** references to `pdb` — the exe is
copied, the symbol file beside it is not. No `.pdb` exists in any install's `bin/`.

The engine already asks for it: on an unhandled exception it prints
`SymInit: … PDB: '.\AnomalyDX11AVX.pdb'` and then either a full
`file (line): Function` callstack or a bare `at address 0x…`. We have been getting the
bare form, for free, on every CTD.

Placement is simply "next to the exe you launch" (`bin/`). Our PDB is the *exact-match*
one for our own exe, unlike the generic modded-exes PDB the book's readers download —
theirs would mismatch our added xrRazom code, ours would not.

Cost: one `Copy-Item` in the deploy step, 234 MB per install.

### 1.3 LuaPanda script debugger is already wired into the repo

`gamedata/scripts/.vscode/`, `LuaPanda.lua`, `global.lua`, and `imgui_lua_debug.script`
(which exposes `debugger_attach()` / `debugger_stop()` / `debugger_reconnect()` in the
ImGui Debug menu) all ship in the companion gamedata.

Workflow: install the Lua + LuaPanda VSCode extensions, **Open Folder** on
`gamedata/scripts` (multi-root workspaces are unsupported), F5, then in-game
`lua_debug 1` and reload — or auto-attach with the `-ldbg` launch argument. Must be
re-enabled on every new game/load unless auto-attaching.

Real breakpoints and stepping in `xrr_net_client.script` / `xrr_net_server.script` RPC
handlers. Nothing in `docs/` references it as a workflow.

### 1.4 ImGui

`imgui_on_render(name)` fires per named pass (`"Main"`, `"MenuBar"`, `"MenuFile"`, or any
custom name pushed via `SendScriptCallback`); `AddUniqueCall(fn)` draws every frame
*outside* the F11 overlay, i.e. a permanently-visible panel. Scripted API uses XRay types
(`vector2`, `vector`, `fcolor`) and swaps some return-value orders vs C++
(`InputTextMultiline` returns `text, changed`). Reference: `lua_help_imgui.script`,
`imgui_helper.script`.

Zero ImGui usage anywhere in xrRazom today. Noted as an available capability, not a
recommendation — and note the book's "GAMMA testers already have Imgui Debug Tools" is
**not** true of our 577-mod inventory; that mod isn't in it.

---

## 2. Corrections to the book (our notes held up)

Each of these was checked against engine/script source, not argued from memory.

| # | Book claim | Verdict |
|---|---|---|
| 3 | "Patching a base class reaches classes inherited from it, unless overridden" | **Book is wrong for luabind.** `luabind/src/create_class.cpp:63-107` — `class "Sub" (Base)` runs `copy_member_table()` once at subclass-definition time, copying entries by value. `class_rep.cpp:1183-1240` (`lua_class_gettable`) resolves through the *instance's own* class table and never chains to a base. The book's same-class half ("objects instanced before the patch") **is** correct. Our `engine_lua_class_method_copy.md` stands. |
| 9 | `!!` section deletion presented as unconditional | **We're right.** `Xr_ini.cpp:1322` (`Load` → `bIsRootFile=true`) vs `:350` (`loadFile` → `false`); the `mod_*` sibling scan at `:530/537/567` is gated on `bIsRootFile`. The constraint applies to *every* DLTX directive, not just `!!`. |
| 8 | `insertElementBefore` not mentioned at all | Book doesn't cover it. Bug independently re-confirmed at `dxml_core.script:597-634` — writes into `el.parent`'s array part, not `.kids`, so slaxml never serializes it. |
| 14 | "DXML won't process translation strings other than eng/rus" | **Our stored note was already precise**; only the loose restatement was wrong. `dxml_core.script:980-985` guards on `xml_file_name:find([[^text\]])` — the filter never fires for `ui\*.xml` or `gameplay\dialogs.xml`. |
| 17 | "Markers can exclusively be placed on top of game objects" | **Book is wrong.** `map_location.cpp:246-269, 321-350` — when `net_Find` returns null the marker falls back to `m_owner_se_object->draw_level_position()` and still marks itself actual. A marker tracks fine on a server-object-only id. |
| 2 | Every worked example captures the original at file scope | Fine for a single patch layer; it never anticipates GAMMA's stub-method-then-`zz*`-overwrite case. Our apply()-time capture is a hardening on top, not a misreading. |

Nothing in the book required us to change a belief.

---

## 3. Mechanisms worth knowing

### Patching and load order

- **Alphabetical load; last patch wins.** The `z`/`zzz` prefix convention exists precisely
  to win that race — so GAMMA mods loading *after* our `xrr_*` files is the normal case,
  not an edge case.
- **Touching an unloaded script's namespace force-loads it.** A file-scope
  `some_script.field` reference in any `xrr_patch_*.script` pulls that script in ahead of
  its alphabetical position — a way we can silently perturb someone else's load order.
- **Callback firing order across scripts is explicitly unspecified.** The documented fix
  when order matters: `UnregisterScriptCallback` the vanilla handler, then call it
  directly from your own at the point you need. We already do this in
  `xrr_patch_client.script`; it isn't written down anywhere as the general recipe.
- `AddScriptCallback` is 1.5.2+ and must be registered from `on_game_start`. We mint zero
  custom callbacks — portable by construction.
- `lua_help.script` holds engine-imported namespaces; the book's warning about colliding
  there is blunt ("otherwise death is imminent"). Backs our `Xrr`-prefix rule.

### Time events (`_g.script`)

`CreateTimeEvent(event_id, action_id, delay, fn, ...)`:

- **Do not persist across save/load** — a pending 60 s event is silently lost.
- Once fired, `fn` re-runs every update until it returns `true`.
- `delay = 0` means "next frame" — the book's own idiom for polling an `alife_create`d
  object until its `game_object` comes online.
- ⚠ **Passing userdata (`game_object`, `alife_object`, `vector`) through the closure rather
  than as trailing args exposes you to a pure-virtual call if the engine destroys the
  object while the event is pending.** We use closures at ~20 sites; the ones spot-checked
  (`xrr_net_server.script:111,122`, `xrr_patch_anomalies.script:79`) capture ids and
  strings only. A full sweep has **not** been done.
- `ResetTimeEvent` restarts the countdown; the `(event_id, action_id)` pair must be unique.

### Animations

- `game.play_hud_motion` (*.omf) can only be stopped by **`game.stop_hud_motion()`, which
  is global** — it cancels whatever hand motion is playing, including another mod's (the
  book's example is exactly an FDDA collision). `game.play_hud_anm` (*.anm) is per-path
  stoppable and layerable. A real GAMMA-compat landmine if we ever reset a peer's hand
  state that way.
- Weapon ltx already maps movement state → animation (`movement_layer_0..5` for
  aim-walk / aim-crouch / crouch / walk / run / sprint). No need to hand-roll that table.
- Control-lock playbook: `game.only_allow_movekeys(true)`, `hide_hud_inventory()`,
  `db.actor:activate_slot(0)`, detector via `switch_state(2)`/`(1)`.

### Condlists

- Formal grammar: `{...}` condition (AND of `xr_conditions.*`), `%...%` effect
  (`xr_effects.*`, return ignored), trailing value; statements comma-separated, first true
  wins. Actions: `+info`, `-info`, `~N`, `=fn(a:b:c)`, `!fn(...)`. Params are
  colon-separated **strings only**.
- **`~N` is inverted**: `~30` compiles to `math.random(1,100) > 30`, i.e. a **70 %** chance.
  Smaller N = more likely.
- Task-lifecycle condlists (`on_init`/`on_complete`/`on_fail`) run with **actor = nil,
  npc = nil** — a custom `xr_effects` function called from one must use `db.actor`.
- `xr_logic.parse_condlist` and `alun_utils.parse_condlist` both parse a raw string; we use
  the former, some mods use the latter.
- A logic scheme's **current section is save-persisted per object and never rewinds** — a
  scheme rewrite that renames the section an object is parked in strands it.

### UI

- `CUIScriptWnd.Update()` is called **four times per frame**, and you must call
  `CUIScriptWnd.Update(self)` inside your override or child elements stop working.
- `Register_UI()`/`Unregister_UI()` maintain global `_GUIs` / `_GUIsInstances` tables of
  every live GUI instance — ours and any mod's. That is a ready-made mod-agnostic sweep if
  we ever need to force-close stuck dialogs on disconnect.
- The book recommends `actor_on_net_destroy` → close your GUI, or risk a crash on level
  transition / save load. `xrr_peer_hud.script` already does this.
- `<options_item>` XML cvar binding is flagged **legacy** — script-side console-cvar
  read/write (what `modxml_xrr_options.script` does) is the modern idiom.

### Configs / DLTX

- Five directives, total: `!` override, `!!` section delete, `@` create-or-override,
  `>` CSV add, `<` CSV remove. Overriding a section must **not** re-list its parent chain;
  parents change via `![sec]:new_parent` (add) or `![sec]:!old_parent` (remove).
- `@` is 1.5.2-modded-exes-and-later. DLTX itself has had feature revisions.
- Naming is fixed: `mod_[RootFileName]_[Suffix].ltx`, **in the same directory as the root
  file**.
- `#include` supports `*` wildcards (`#include "tables/gun_*.ltx"`) — Anomaly-specific.
  One more way files fold silently into the merged `pSettings` our CRC32 fingerprint walks.
- Translation XML: cp1251, and **one global string-id namespace per language across all
  files** — ids must be unique project-wide, not per file.
- `character_desc_general.xml` bypasses DXML entirely; it has two dedicated callbacks,
  `on_specific_character_init(character_id, data)` and
  `on_specific_character_dialog_list(character_id, dialog_list)`. Both are plain Lua hooks
  that run identically on host and peer, so a specific-character mod is symmetric by
  construction unless its own callback body is non-deterministic.

### MCM

- Auto-loads any script named `*mcm.script` and calls its `on_mcm_load()`, which must
  return an options tree (`id` + at least one `gr`).
- `ui_mcm.get()` **deliberately crashes** if called during `on_mcm_load` —
  `assert(not gathering, "ui_mcm.get() cannot be called during script load or on_mcm_load()!")`.
  A greppable signature that tells you instantly it is a mod's ordering bug, not ours.
- Storage: `axr_options.ltx` normally; `cmd`-backed options go to `appdata/user.ltx` and
  need no `def`. `curr` affects **only the MCM panel's display**, never what `get()`
  returns or what persists.
- `key_bind` requires `val = 2`; `curr`/`functor` do not work on it. Confirms
  `xrr_mcm_authority.script` is right to skip keybinds as per-machine.
- MCM is **not** in vanilla Anomaly (no `*mcm*` file anywhere in the unpacked base game).
  That, not preference, is why our 16 settings are console vars with our own Options page —
  a vanilla-only install still has to reach them.

### Console / engine

- No collisions: every vanilla console command uses `g_ r_ r1_..r4_ rs_ ai_ al_ mt_ snd_
  cl_ ph_ cam_ hud_ discord_ demo_ ik_ dbg_` — none start with `xrr_`.
- `clear_log` wipes **both** the console and the on-disk `.log` at runtime — a tester can
  destroy evidence mid-session, separate from the launch-time truncation we already know about.
- Command-line switches are only `-_g`, `-dbg`, `-dbgdev`. Nothing for a log-path or
  appdata override — confirms separate install dirs per peer is the only route, not a
  workaround.
- Coordinate system: right-handed, **+X right, +Y up, +Z forward**.
- `CActor` and `CAI_Stalker` are **siblings** under `DLL_Pure`, not parent/child.

### Crash-list → signature table

`references/crash-list/` maps engine source lines to causes. The ones that matter here:

- **Host/peer file-mismatch class** — `alife_spawn_registry.cpp` 60 (`SPAWN_CHUNK_DATA`),
  86 (`Can't find spawn file`), 111 (`Saved game doesn't correspond to the spawn`),
  141/147 (`Spawn version mismatch - REBUILD SPAWN!`); `ai_space.cpp:116`
  (`cross_table doesn't correspond to the AI-map`). All are guid/version mismatches between
  a level's compiled binaries and the session — exactly what a peer on a stale build or a
  different mod set produces. Our HELLO fingerprint CRCs the merged **ltx** only, not these
  binaries; if a join CTD ever lands on one of these instead of a clean fingerprint
  rejection, that is a fingerprint-coverage gap, not a session bug.
- **Peer-rig class** — `ModelPool.cpp:120` missing .ogf; `player_hud.cpp:136`
  `has no bone`; `SkeletonAnimated.cpp:406` `missing bone/wrong armature`;
  `player_hud.cpp:459` `has no motion`; `SkeletonAnimated.cpp:784` missing .omf;
  `:857` motion-count assert. Directly the failure modes of an OMF re-export or bone rename
  on the peer avatar.
- **Lua** — `script_engine.cpp:204`, wording `LUA error: <path>.script:<line>: <message>`.
  Confirms the anchor our `log-errors` tooling greps for is the canonical one.
- `xrXMLParser.cpp:137` — malformed locale XML, i.e. what a bad hand-edited `ukr`
  `ui_xrrazom.xml` produces.

---

## 4. Ideas checked and rejected

Recorded so they don't get re-proposed.

- **`server_entity_on_register/unregister` as a general alife-lifecycle listener** — the
  callback is real and fires from every `se_*.script`, but it fires *inside* the class's own
  `on_register`/`on_unregister`, i.e. after the engine has committed. It can observe, never
  veto. Our shipped host-ownership gate (`xrr_is_host_owned_entity`,
  `xrr_engine_bridge.h:1069`, plus the `_G.alife_release` wrapper) is a *pre*-mutation gate.
  Adopting the callback would be a downgrade.
- **`se_actor_on_STATE_Write/Read` as a hidden actor-persistence channel** — the callback
  passes only `self`; the packet is never forwarded. A listener structurally cannot read or
  write save bytes through it. Premise doesn't hold.
- **Keying a peer-visible-weapon fix on `custom_ui_func`** — that whole mechanism is scoped
  to the local player's first-person HUD model (`HudItem.cpp:89-101, 649-694`, gated by
  `GetHUDmode()`). Peers only ever see the third-person world model. There is no bug class
  to generalize.
- **`bone_callback` as our mirror-bone-attach primitive** — we don't use `bone_callback`
  anywhere; `xrr_mirror_prop.cpp:79` / `xrr_mirror_detector.cpp:56` use `SetParentBone`,
  which already covers single-bone follow. `bone_callback` would only matter for a
  genuinely multi-bone tracked model.
- **Deriving "is this a sim task" from the task schema** to retire
  `_G.xrr_task_sim_overrides` — `precondition`/`repeat_timeout`/`stage_complete` are shared
  by *both* the `simulation_task_*` and `<npc>_task_*` pools. The discriminator is the
  section-name prefix, which is a property of the giver NPC, not of the task config. No
  schema signal exists.

---

## 5. Small triage additions worth making

Two cheap, real ones (not yet applied):

1. `docs/gamma/HOOK_SURFACE.md` — grep a new addon's gamedata for `mod_*_*.ltx` to see
   which root config sections it patches, before tracing `#include` chains by hand.
   (`find D:\GAMMA\mods -iname "mod_*.ltx"` → 1391 hits today.)
2. `docs/gamma/INVESTIGATION_GUIDE.md` step 2 — alongside the existing script-tree grep,
   grep the mod's own `.ltx` for `_functor =` and condlist fields (`buy_condition`,
   `sell_condition`, `precondition_functor`, `effect_functor`, `prereq_functor`). Anomaly
   routes config-driven custom behaviour through dotted `module.function` strings stored in
   the ltx, so that field is a direct pointer to the mod's Lua entry point.

---

## 6. Global-state coverage check

Scanned the book's class index for classes owning state visible to every player, then
grepped our tree. Covered: `CSurgeManager`, `CPsiStormManager`, `WeatherManager`,
`DynamicNewsManager`, `simulation_board` / `sim_squad_scripted`, `Crelease_body`,
`Cwound_manager`, encyclopedia. Known-open: warfare state (matches
[gamma/mods/warfare.md](../gamma/mods/warfare.md)). Deliberately out of scope: `CAbuseManager` — the code
comment at `xrr_patch_meet.script:~518` says so explicitly.

Two that came out **unverified rather than known-good**, worth a look if a report ever
touches them:

- **`PhantomManager` / `Phantom`** — a monster spawning a second `cse_alife_monster_phantom`
  at runtime. Assumed to ride the generic entity-spawn mirroring path; not confirmed.
- **`PsyAntenna`** — per-actor psy postprocess/hit from proximity. Should be locally
  computed per client from a synced zone; not confirmed on a peer standing in one.

And one open question the book raised that we have not answered:

- **`character_profile` picks one of several `specific_character` entries at random.** If
  that roll happens at spawn time in script/engine logic rather than being baked into the
  persisted CSE data our mirror-apply copies, a peer's mirror could roll a *different*
  visual/voice than the host's NPC. Not investigated.
