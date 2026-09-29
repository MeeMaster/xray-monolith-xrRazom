# B — main menu: patch, not replace

Status: **implemented 2026-08-11, uncommitted.** Rev 1 + §4.3a. Two-machine run 22:36
(non-GAMMA host + peer 1, **MCM absent** — so the patch attached to *vanilla's*
`ui_main_menu.script`): connect flow user-verified; **G4, G6, G7 pass on the logs** (§7).
Not yet run: G1, G2, G3's failure paths, G5, G9, G10 — and **the MCM-present path is
entirely untested**, which is the one GAMMA actually uses (MCM at modlist 699).
Frame and invariants: [xrr_host_authored_settings.md](xrr_host_authored_settings.md).
Worked precedent for the target pattern, already in-tree:
[modxml_xrr_options.script](../../../xrRazom/gamedata/scripts/modxml_xrr_options.script) (A §6).

## 1. Goal

xrRazom stops shipping whole-file copies of `ui_main_menu.script` and
`ui_mm_main_16.xml`, and reaches the same behaviour through the ecosystem's patch seams:
a dxml `on_xml_read` injection for the button, `main_menu_on_init` for the per-instance
setup, and class-method assignment on `ui_main_menu.main_menu` for the twelve methods whose
behaviour changes. The network pump moves to C++, because it must not depend on a Lua patch
installing at all (§4.1).

### Scope — settled by measurement

The scope question was *"only the main menu, or every whole-file override we ship?"*.
The measurement (§3) answers it: **xrRazom ships 80 files into GAMMA; seven of them collide
with an enabled mod (six distinct files — `st_items_money.xml` in two locales). Every one
discards at least one mod, because `xrRazom Co-op` is the first entry in `modlist.txt` —
the highest-priority mod of the 800-line list.** There is no such thing here as a whole-file
override that happens to be harmless.

So the *rule* is general and the *design* is not:

- **General, effective immediately:** whole-file override of a vanilla-or-mod-shipped file
  is not an acceptable delivery mechanism in this repo. New UI/script deltas go through a
  seam. This is umbrella invariant 7, and §3's table is the standing list of debts against it.
- **Designed here:** the two menu files only. The other four (§3.2) each need their own
  investigation — a task script is not a menu, and a string table has a locale trap the
  menu does not (§5). Folding four unrelated fixes into one doc would produce four bad ones.

The menu two are first because their failure mode is the worst of the six: the main menu is
where hosting and joining live, and one of them (§4.1) currently makes the network pump's
correctness depend on winning a file-priority fight.

## 2. Why — the measured conflict

Two separate costs. The first is the one A discovered while closing `ui_keybinding.xml`,
and it is the reason this doc exists rather than being a tidiness exercise.

### 2.1 Today, in GAMMA, our copy deletes another mod's work

`ui_mm_main_16.xml` is shipped by three enabled mods. In MO2 priority order
(lower line number = higher priority):

| line | mod |
| --- | --- |
| **2** | **xrRazom Co-op** ← wins |
| 370 | G.A.M.M.A. UI |
| 699 | 109- MCM Mod Configuration Menu |

Our copy is derived from **MCM's**, not from G.A.M.M.A. UI's. So every GAMMA co-op session
to date has been running MCM's menu layout with GAMMA UI's discarded. Diffed, that is
**seven visible losses**:

| what | G.A.M.M.A. UI | what the player actually sees today |
| --- | --- | --- |
| background | `ui\ui_background_new` 1920×1080 | vanilla `ui\ui_actor_main_menu` 1280×768 |
| title art | `GAMMAMainMenuLogo.dds`, 650×375 at (185,2) | **absent** — no GAMMA logo at all |
| badge row | `LogoAMCM` at x=130, `LogoGAMMA` at x=180 | `moty2022` at x=125, `LogoAMCM` at x=180 — no GAMMA badge |
| `shniaga_wnd` | x=394 | x=400 |
| `buttons_region` | y=3 | y=0 |
| `button h` | 26 | 24 |
| `static_disclaimer` | (350,740), align l, complex_mode 0 | (256,640) 512×100, align c, complex_mode 1 |

This is the same shape as the keybinding finding (A §10 rev 2, item 1), one layer more
visible: **the GAMMA main menu is not GAMMA's main menu when xrRazom is installed.** All of
it to add three `<btn>` lines — and one of the three is dead (§3.1).

`ui_main_menu.script` is shipped by MCM (699) and by us (2). Ours is derived from MCM's, so
the MCM button survives *by copy* — but the copy is a snapshot, and §2.2 shows what a
snapshot costs.

### 2.2 A copy silently loses upstream lines — measured, not hypothetical

Diffing our `ui_main_menu.script` against the MCM copy it was forked from turns up **five
lines lost and one defect introduced**. None was a decision; all six are drift:

1. `mcm_log.close_logs()` in `OnMsgOk` (quit-confirm path) — **lost**.
2. `mcm_log.close_logs()` in `OnMessageQuitWin` — **lost**. MCM's log files are not closed
   on quit in any xrRazom install.
3. `self.mcm_dlg = nil` in `on_localization_change` — **lost**. Change language, reopen MCM:
   the cached dialog still holds the old locale's strings.
4. `device():pause(false)` in `StartGame` — **lost at the first import**
   (`29fe1a508`), never as a decision.
5. `elseif (bind == key_bindings.kQUICK_LOAD) then self:OnButton_last_save()` in the
   cold-start branch of `OnKeyboard` — **lost**. The quick-load key does nothing at the
   main menu.
6. `self:OnButton_return_game()` became `self.OnButton_return_game()` — **defect
   introduced**. ESC in game fires `SendScriptCallback("main_menu_on_quit", nil)` instead
   of passing the menu, so every `main_menu_on_quit` handler in the stack receives nil.

Deleting the file fixes all six for free. That is the honest cost/benefit: the copy is not
"137 lines to add 3" or "328 diff lines to add a connect button" — it is those *plus* a
silent, unbounded, growing divergence from a file we do not own.

### 2.3 Corrections to rev 0

Rev 0's §2 was wrong on one point and incomplete on another:

- **"the two aspect variants come from different mods — an inconsistency that is itself a
  bug"** — no. `ui_mm_main.xml` is a **one-line file** in vanilla (31 B), in MCM (31 B) and
  in *449- Dynamic Aspect Ratio Tweaks* (34 B, and disabled at line 150): all three are
  `#include "ui\ui_mm_main_16.xml"`. There is no 4:3 layout to be inconsistent with. What
  this changes for the design is in §4.2 — it makes the "cover both variants" constraint
  cheap, not hard.
- **"ours differs from MCM's by ~813 lines"** — 328 whitespace-insensitive diff lines, 333
  against vanilla. The reformatting is most of it either way; §4 is the real list.

## 3. Inventory — every whole-file override xrRazom ships

Measured 2026-08-11 by indexing all 80 files under `xrRazom/gamedata/` against every mod
directory in `D:\GAMMA\mods\`, then filtering to modlist-enabled mods.

### 3.1 The two this doc designs

| File | Also shipped by (line) | Real delta | Verdict |
| --- | --- | --- | --- |
| `configs/ui/ui_mm_main_16.xml` | G.A.M.M.A. UI (370), MCM (699) | 3 × `btn_multiplayer` | delete; dxml injection (§4.2) |
| `scripts/ui_main_menu.script` | MCM (699) | §4 | delete; `main_menu_on_init` + method assignment (§4.3) |
| ~~`configs/ui/ui_keybinding.xml`~~ | 5 GAMMA mods | `kb_grp_xrrazom` | **DONE by A** — dxml injection |

**One of the three `btn_multiplayer` insertions is dead.** `CUIMMShniaga::InitShniaga`
builds its list from `menu_main`, `menu_main_last_save`, `menu_new_game`,
`menu_main_single`, `menu_main_single_dead`, `menu_main_mm` and `menu_network_game`
(`UIMMShniaga.cpp:78-97`). **`menu_main_logout` is never read by the engine** — the string
does not appear anywhere in `src/`. So the injection targets two lists, not three.

### 3.2 The other four — same class, not designed here

Each discards at least one enabled mod. Delta counts are whitespace-insensitive changed
lines against the copy we would inherit if ours vanished.

| File | Discards (line) | Our delta vs theirs | Likely seam |
| --- | --- | --- | --- |
| `scripts/ea_prefetcher.script` | FDDA Redone (173), FDDA (765) | 14 | smallest of the four; check whether the 14 lines are still needed at all |
| `scripts/tasks_stash.script` | 463- Tasks QoL Pack (132) | 183 (theirs is 75 lines off vanilla) | `xrr_patch_*.script` monkey-patch via `module.ClassName` |
| `scripts/tasks_pump_station_defense.script` | G.A.M.M.A. Quests Rebalance (307) | 82 (theirs is 10 off vanilla) | `xrr_patch_*.script`; theirs is a 10-line rebalance we are throwing away |
| `configs/text/{eng,rus}/st_items_money.xml` | 287- Massive Text Overhaul (174) | 86 (theirs is 83 off vanilla) | dxml `on_xml_read` — **but see the locale trap in §5**; ours is only 17 lines off vanilla, so we discard 83 to add 17 |

Not collisions, correctly ours by name and fine as-is: `chatbox.xml`,
`ui_xrrazom_*.xml`, `ui_mm_xrr_peer_faction.xml`, and the whole
`xrr_*.script` set. The pattern to copy is already here: `xrr_patch_*.script` monkey-patches
via `module.ClassName`, and message boxes live in our own XML namespace
(`ui_xrrazom_message_box.xml`) rather than vendoring `message_box*.xml`.

## 4. What xrRazom adds to the menu, and which seam replaces it

Derived from the current file (post-A: A already deleted the four MCM player-name readers,
so rev 0's §4 line anchors are stale). Line refs are to
[ui_main_menu.script](../../xrRazom/gamedata/scripts/ui_main_menu.script).

| # | Behaviour | Seam |
| --- | --- | --- |
| 1 | `Update()` → `gm:Update()` network pump (`:227`) | **C++** — `CMainMenu::OnFrame` (§4.1) |
| 2 | `Update()` → 4 edge-flag polls (`:230-264`) | method assignment on `Update` |
| 3 | `btn_multiplayer` row in `menu_main` / `menu_main_last_save` | dxml `on_xml_read` (§4.2) |
| 4 | `OnButton_multiplayer_clicked` + saved-IP recall (`:140-149`) | new method — plain assignment |
| 5 | `OnMsgYes` mbox_mode 4, the connect itself (`:334-364`) | method assignment, delegate other modes |
| 6 | `xrr_msg_box` create + `Register` + OK callback (`:66-67`, `:115`) | `main_menu_on_init`, per instance |
| 7 | `OnXrrMsgOk` / `OnXrrConnectFailed` (`:372-393`) | new methods — plain assignment |
| 8 | Peer save/load greying (`:58-61`) | `main_menu_on_init`, per instance |
| 9 | `OnButton_load_clicked` / `OnButton_save_clicked` peer guards (`:152`, `:277`) | method assignment, pre-guard then delegate |
| 10 | `OnButton_last_save` peer delegation (`:164-169`) | method assignment, pre-guard then delegate |
| 11 | `ShowFactionUI` peer branch (`:433-449`) | method assignment, peer branch then delegate |
| 12 | `xrr_end_session_safe()` before disconnect/quit (`:404-412`) | method assignment, pre-hook then delegate |
| 13 | `StartGame` connecting-teardown + `main_menu off` removal (`:415-425`) | method assignment — **replacement, not delegation** (§4.4) |
| 14 | `xrr_patch_currency.apply_menu()` (`:35`) | `main_menu_on_init`, install-once |
| 15 | `INSTANCE = self` (`:41`) | `main_menu_on_init` — **and the anchor moves** (§4.5) |
| 16 | `on_localization_change` clears `peer_faction_dlg` (`:457`) | own `on_localization_change` registration — no wrap |
| 17 | `if ui_mcm then ui_mcm.init_opt_base() end` guard (`:29`) | **none needed** (§4.6) |
| 18 | `OnButton_mcm_clicked` `if not ui_mcm` guard (`:122`) | **none needed** (§4.6) |
| 19 | `Dispatch(cmd==2)` → multiplayer box (`:460-465`) | **none needed** — vanilla already routes here (§4.6) |
| 20 | `OnMsgCancel` extra `HideDialog()` (`:324`) | **dropped** — redundant (§4.6) |
| 21 | Eight per-instance `AddCallback` registrations — `btn_multiplayer` + `xrr_msg_box` (new) and the six patched methods the base already registered | `main_menu_on_init`, per instance (§4.3a) |

**Install point for everything Lua: `main_menu_on_init`.** It fires as the last statement
of `__init`, after `InitControls()` and `InitCallBacks()`, in vanilla and in MCM's copy
alike — so `self.shniaga`, `self.message_box` and the callback table all exist when our
handler runs. Method assignments are install-once (module-local flag); rows 6, 8, 15 and 21
are per-instance and run on every fire, because the menu object is destroyed and rebuilt.
Row 21 is per-instance for the same reason row 6's OK callback is: the click-callback
registry lives on the window instance (row 19's `Dispatch(cmd == 2)` route is reached only
by the dormant vanilla MP failure paths, never by a click). Its scope is larger than
"register the new button" — see §4.3a.

**Why method assignment is a real seam and not a hack.** `class "main_menu" (CUIScriptWnd)`
is luabind's `create_class`; the engine's virtual `Update`/`Dispatch` reach Lua through
`call_member`, whose `do_call_member_selection` does
`crep()->get_table(L); lua_pushstring(name); lua_gettable(-2)` on **every call**
(`luabind/src/wrapper_base.cpp:33`). There is no per-instance method cache, so reassigning
`ui_main_menu.main_menu.Update` after the class is defined takes effect for existing and
future instances. The in-tree precedent is
[xrr_ui_option_lock.script](../../../xrRazom/gamedata/scripts/xrr_ui_option_lock.script),
which does exactly this to `ui_options.UIOptions.Reset_opt`.

Deferring the assignment to `main_menu_on_init` — rather than doing it at `on_xml_read`
time — avoids force-loading `ui_main_menu` at dxml gather, and guarantees we patch whichever
copy of the file actually won the layer chain. That is what makes the patch load-order
independent: there is exactly one `ui_main_menu.script` at runtime, and we arrive after it.

**Two files.** `xrRazom/gamedata/scripts/modxml_xrr_main_menu.script` — thin: the XML
injection, and `RegisterScriptCallback("main_menu_on_init", xrr_menu.on_main_menu_init)`.
The file name is load-bearing for the same reason A's is (`dxml_core` globs
`modxml_*.script` at the `$game_scripts$` root, `dxml_core.script:166-185`). The behaviour —
the wraps, the handlers, the connect flow — lives in `xrRazom/gamedata/scripts/xrr_menu.script`,
a normally-named module, because it is not XML work.

### 4.1 The per-frame pump: move it to C++

`gm:Update()` is bound to `XrrNetManager::tick()` (`xrr_net_script.cpp:1145`). It is the
network pump, not menu UI, and today its correctness rests on two accidents:

- **It only runs while our copy of `ui_main_menu.script` wins the layer chain.** That is the
  thing B is deleting. A patch that reinstalls the pump by wrapping `Update` would work,
  but it would leave a can't-connect bug one failed `RegisterScriptCallback` away.
- **It stops whenever a sub-dialog is up.** `OnButton_options_clicked`,
  `OnButton_load_clicked` and `ShowFactionUI` all call `self:HideDialog()`, which removes
  the menu from the dialog holder — so its `Update` stops being called. That is why
  [xrr_ui_peer_faction.script:189](../../../xrRazom/gamedata/scripts/xrr_ui_peer_faction.script:189)
  carries **a second copy of `gm:Update()`**: the peer's join screen had to re-establish the
  pump the menu stopped driving. Two Lua sites pumping one engine concept is CLAUDE.md's
  named smell, and it is a symptom of the pump living in the wrong place.

**Design:** add `void xrr_menu_tick();` to `xrr_engine_bridge.h` and call it from
`CMainMenu::OnFrame()`:

```cpp
if (IsActive() && (!g_pGameLevel || !g_pGameLevel->bReady))
    xrr_menu_tick();                       // xrRazom: menu-time network pump
```

Delete `gm:Update()` from both Lua sites. The level guard is not decoration: mid-game the
level drives `XrrNetManager::update(L)`, which is a superset of `tick()`, and it keeps
running behind the ESC menu because of the existing xrRazom edit in `CMainMenu::Activate` —
`if (b_is_single && !xrr_active) Device.seqFrame.Remove(g_pGameLevel)`
(`MainMenu.cpp:249-253`), where `b_is_single` is itself `IsGameTypeSingle() &&
!xrr_has_active_peers()`. So during a session the level stays in the frame loop and
`update(L)` keeps running; without the guard a mid-game menu would tick twice per frame.
Solo, the level *is* removed — and there is no session to pump, so the guard is correct
there too.

**The four polls stay in Lua**, inside the assigned `Update`. They are UI reactions
(raise the connecting dialog, dismiss it on failure, surface `PendingError`), they touch
Lua-owned `CUIMessageBoxEx` objects, and converting them to C++ pushes means three new
C++→Lua entry points and a rework of the error model for no behaviour change. Not now,
deliberately — recorded here so the next person does not re-derive it. If it is ever done,
the shape already exists: `try_show_faction_ui` in `xrr_rpc_join.cpp:191`.

### 4.2 The button: dxml injection, and how "both aspect variants" is satisfied

`ui_main_menu:InitControls` calls `xml:ParseFile("ui_mm_main.xml")`. The resolution chain:

1. `CScriptXmlInit::ParseFile` → `CXml::Load(CONFIG_PATH, UI_PATH, "ui_mm_main.xml")`.
2. `correct_file_name("ui", …)` → `ui_core::get_xml_name` (`ui_base.cpp:292`) applies the
   aspect suffix: **16:9 → `ui_mm_main_16.xml`; 4:3 → `ui_mm_main.xml`**. (21:9 asks for
   `ui_mm_main_21.xml`, does not find it, and the `_16` retry builds the malformed
   `ui_mm_main.xml_16` — so 21:9 also lands on `ui_mm_main.xml`. Vanilla quirk, not ours.)
3. `m_xml_file_name` is set to the **resolved** name (`xrXMLParser.cpp:123`).
4. `ParseFile` expands every `#include` **textually** into one flat string.
5. `XMLLuaCallback` fires **once**, with the resolved name and the fully expanded string
   (`xrXMLParser.cpp:143`) → `_G.COnXmlRead` → `on_xml_read` callbacks.

So the injection must match **both** `ui\ui_mm_main_16.xml` and `ui\ui_mm_main.xml`, and the
payload is identical for both — because the 4:3 file is a one-line include of the 16 file in
vanilla, in MCM and in 449 alike (§2.3), so the node tree the callback sees is the same
either way. If some future mod ships a real 4:3 layout, the injection still works: it
anchors on node names, not positions.

**It cannot double-inject.** The callback fires once per `CXml::Load`, under the outer name
only — the include is expanded in step 4, before step 5, and never produces a second
callback. On 4:3 our handler matches `ui\ui_mm_main.xml` and injects once; on 16:9 it matches
`ui\ui_mm_main_16.xml` and injects once.

```lua
local BTN   = [[<btn name="btn_multiplayer" caption="ui_xrr_connect"/>]]
local FILES = { [ [[ui\ui_mm_main_16.xml]] ] = true, [ [[ui\ui_mm_main.xml]] ] = true }
local LISTS = { "menu_main", "menu_main_last_save" }   -- menu_main_logout is dead (§3.1)
```

For each list node, insert **before the `btn` whose `name` is `btn_quit`**, falling back to
append. A structural anchor, not an index — Quit is last in every variant of every copy, and
another mod inserting its own button does not move ours relative to it.

**Not with `insertElementBefore` — that function is broken.** `dxml_core.script:617` does
`table_insert(el.parent, pos, args)`, writing into the parent *element table's* array part
instead of its `.kids` list, which is the only thing slaxml's `simple_xml` serializes
(`slaxml.script:713-719`). The node is inserted into the DOM and then silently dropped from
the output. Identical in the repo copy and the deployed one, so it is broken everywhere.
Use `insertElement(args, list, pos)` with `pos` found by walking the list's children — same
structural anchor, and `insertElement` writes to `where.kids` correctly. **This matters
beyond the menu:** §3.2's remaining four overrides are the same class of work, and
`insertElementAfter` delegates straight to the broken function.

**Skip the list if it already contains a `btn_multiplayer`.** Not defensive
programming for its own sake: A hit exactly this, where a stale deployed
`ui_keybinding.xml` still carried `kb_grp_xrrazom` and would have made the gate pass without
the injection running (A §10 rev 2, item 1). `build.ps1` copies configs with `-Force` and
never prunes, so a stale `ui_mm_main_16.xml` will survive in every install until deleted by
hand — see §7's pre-gate step.

`ui_xrr_connect` already ships in `configs/text/{eng,rus,ukr}/ui_xrrazom.xml` (verified, all
three), so the injection carries no strings and the eng/rus dxml filter never applies.

### 4.3 The methods

Twelve method assignments on `ui_main_menu.main_menu`, installed once, across nine rows of
§4's table: six rows delegate to the captured original (2, 5, 9, 10, 11, 12 — eight methods,
since 9 and 12 cover a pair each), two rows are new methods (4, 7 — three methods), one row
replaces (13). The delegating shape is the one A already extracted:

```lua
local orig = cls.OnButton_load_clicked
cls.OnButton_load_clicked = function(self, ...)
    if XrrIsClient and XrrIsClient() then return end
    return orig(self, ...)
end
```

Delegation is what makes §2.2's five lost lines come back: `OnMessageQuitGame` /
`OnMessageQuitWin` pre-hook `xrr_end_session_safe()` and then run MCM's body, so
`mcm_log.close_logs()` executes again. Rows 14–16 and the two guards are not method work at
all — 14, 15 and 21 are `main_menu_on_init` statements, 16 is our own
`RegisterScriptCallback("on_localization_change", …)` clearing
`INSTANCE.peer_faction_dlg`.

`Update` delegates first, then runs the four polls — the same order as today
(`CUIScriptWnd.Update(self)` precedes the xrRazom block).

### 4.3a Class assignment reaches only half of them — measured in-game

Rev 1 was wrong to treat the twelve assignments as sufficient. They are not, and the failure
is silent: the patched body simply never runs.

`CUIDialogWndEx::AddCallback` stores the **resolved function value**
(`UIScriptWnd.cpp:52` → `cb->m_callback.set(functor, object)`), and the base copy's
`InitCallBacks` runs *before* `main_menu_on_init`. So `self.OnMsgYes` was looked up against
the class at that moment and captured as the original. Reassigning the class afterwards
cannot reach it — dispatch goes through the stored functor, not a name lookup. §4's
"Why method assignment is a real seam" is correct but describes only `call_member`.

Two dispatch modes, and every patched method belongs to one or both:

| resolved by NAME at call time — class assignment works | captured by VALUE into the registry — needs re-registration |
| --- | --- |
| `Update` (`call_member`), `StartGame`, `ShowFactionUI`, `OnXrrConnectFailed` | `OnMsgYes`, `OnButton_load_clicked`, `OnButton_save_clicked`, `OnButton_last_save`, `OnMessageQuitGame`, `OnMessageQuitWin` |

`OnButton_multiplayer_clicked` and `OnXrrMsgOk` are in neither column only because we
register them ourselves — which is why the button worked while `OnMsgYes` did not.

Both class assignment *and* re-registration are needed for the six: `OnKeyboard`'s DIK_Q
calls `self:OnMessageQuitWin()` and MCM's cold-start `kQUICK_LOAD` branch calls
`self:OnButton_last_save()` by name, so the name path is live too.

Re-registration is safe and idempotent: `AddCallback` replaces an existing
`(control_id, event)` entry rather than appending (`UIScriptWnd.cpp:52-68`, and the C++
`AddCallbackStr` at `UIWndCallback.cpp:67` does the same), so no double dispatch.

Checked against the base's full `InitCallBacks` list: those six are the complete set of
patched methods carrying a registry entry. The other nine entries
(`btn_newgame`, `btn_options`, `btn_mcm`, `btn_originals`, `btn_quit`, `btn_quit_to_mm`,
`btn_ret`, `OnMsgOk`/`OnMsgCancel`/`OnMsgNo`, `MAIN_MENU_RELOADED`) are methods we do not
patch, so their captured originals are correct.

### 4.4 `StartGame` — the one that cannot delegate

Ours differs from MCM's in three ways, and they are not all the same kind:

| delta | origin | verdict |
| --- | --- | --- |
| connecting-dialog teardown added | deliberate, `31e595f61` | keep |
| `exec_console_cmd("main_menu off")` removed | deliberate, `31e595f61` ("unified session cleanup") | keep |
| `device():pause(false)` removed | **accidental**, lost at first import `29fe1a508` | **restore** |

A pre/post wrap cannot express "remove a line from the middle of the original", so
`StartGame` is assigned as a full replacement — three statements, written out. That is still
patch-not-replace at the granularity that matters: one method instead of 564 lines.

Restoring `device():pause(false)` is a behaviour change in solo play and needs its own gate
(§7 G10). If it turns out to break something, the finding is that the accidental removal was
load-bearing — which is worth knowing either way.

### 4.5 `INSTANCE` — the anchor moves, and two dead branches get fixed

C++ reaches the menu through `lua_getglobal(L, "ui_main_menu")` → `INSTANCE` →
`ShowFactionUI` / `StartGame` (`xrr_rpc_join.cpp:193, 217`). Once we no longer own
`ui_main_menu.script`, writing `INSTANCE` into another module's table from
`main_menu_on_init` is legal Lua but a namespace we do not own.

**Move the anchor to `xrr_menu.INSTANCE`** and repoint the two C++ lookups. Two string edits
and three Lua call sites — and it fixes a live defect found while tracing this:

```lua
xrr_net_client.script:1188   local mm = main_menu and main_menu.INSTANCE
xrr_net_client.script:1229   local mm = main_menu and main_menu.INSTANCE
```

`main_menu` here is the **engine** luabind module (`ui_export_script.cpp:79`), which exports
only `get_main_menu`. `main_menu.INSTANCE` is therefore **always nil**, and both branches are
dead: `OnSessionReset`'s connecting-dialog fast path and `OnSessionLost`'s menu-side failure
dialog never run. Both fall through to the `PendingError` watchdog in `Update`, which is why
nobody noticed — and the comment at `:1232` rationalises the symptom ("Rarely fires here,
INSTANCE usually nil at menu") instead of the cause. `:1171` uses the correct
`ui_main_menu.INSTANCE`. One unambiguous name removes the whole confusion.

`INSTANCE` is never cleared in `__finalize` today; that is unchanged, and out of scope.

### 4.6 Behaviours that need no seam

- **`if ui_mcm then ui_mcm.init_opt_base() end`** (row 17) and **`OnButton_mcm_clicked`'s
  `if not ui_mcm then return end`** (row 18). Both exist only because our copy has to work
  in both worlds. Once we stop shipping the file there is exactly one copy at runtime and it
  is self-consistent: MCM's copy calls `init_opt_base` unguarded and MCM is installed by
  definition; vanilla's copy never mentions MCM and has no `btn_mcm` row for the injection
  to collide with. Umbrella invariant 2 is satisfied by construction, not by a guard.
- **`Dispatch(cmd == 2)`** (row 19). Vanilla and MCM already contain
  `if cmd == 2 then self:OnButton_multiplayer_clicked() end` — a leftover from the removed
  MP menu that currently throws, because neither defines the method. Defining it (row 4) makes
  vanilla's `Dispatch` correct without touching it. Its only callers are the dormant vanilla
  MP-client failure paths at `Level_start.cpp:280/300/321` via
  `CMainMenu::SwitchToMultiplayerMenu`.
- **`OnMsgCancel`'s extra `self.message_box:HideDialog()`** (row 20). Redundant:
  `CUIMessageBoxEx::SendMessage` already calls `HideDialog()` on
  `MESSAGE_BOX_CANCEL_CLICKED` before the Lua callback is dispatched
  (`UIMessageBoxEx.cpp:75-78`). Dropped — align with vanilla.

## 5. Constraints

- **Pre-game.** No `alife()`, no `db.actor`, and `ui_mcm.get` asserts
  (`ui_mcm.script:705`). Every install point used here — `on_xml_read` at dxml gather,
  `main_menu_on_init` at menu construction — exists before a level does. Nothing in this
  design reads `ui_mcm`.
- **Load order.** The patch must not depend on being last. It is not: the dxml injection
  runs against whichever `ui_mm_main*.xml` won the layer chain, and the method assignments
  run against whichever `ui_main_menu.script` won it, after that module has loaded.
- **MCM optional.** Satisfied by construction — §4.6.
- **Both aspect variants.** Satisfied by matching two file names with one payload — §4.2.
  Note that shipping only the 16 variant is *not* why this matters: on 4:3 and 21:9 the
  include inside `ui_mm_main.xml` is itself put through `correct_file_name`
  (`xrXMLParser.cpp:82-88`), resolves to `ui\ui_mm_main_16.xml`, and today lands on our
  copy — so those players already have the button. What matters is that the **callback**
  fires under the outer name, so an injection registered only on `ui_mm_main_16.xml` would
  never run for them. Matching both names is what keeps the button once the copy is gone.
- **`main_menu_on_init` must be registerable from a `modxml_*` script.** It is —
  `AddScriptCallback("main_menu_on_init")` runs before dxml gather, and A registers
  `persist_migration` on it the same way. G8 proves it for B's own registration, because A's
  is conditional (it only registers when a migration actually ran) and so does not prove the
  unconditional case.
- **dxml text-file edits are eng/rus only** (`COnXmlRead` filters `^text\` to eng|rus,
  `dxml_core.script:981`). Irrelevant to `ui\ui_mm_main*.xml`, which is not a text file —
  but it is the reason §3.2's `st_items_money.xml` needs its own design rather than a copy
  of this one: a dxml injection there would silently drop the ukr locale, against umbrella
  invariant 6.
- **Three locales** for any new string. This design adds none.

## 6. Risks

- **Regression surface is the whole menu, and the menu is where join and host live.** A
  broken patch is a can't-play bug. This is why §7 gates the boring paths (new game, load,
  save, quit) as well as the co-op ones.
- **`device():pause(false)` restored** (§4.4) — a solo-play behaviour change, gated at G10.
- **The pump's level guard** (§4.1). Get the condition wrong and either the menu stops
  pumping (connect hangs) or the game double-ticks mid-session. Gated at G8 and G9. It
  interacts with the existing `!xrr_session_active()` edit in `CMainMenu::OnFrame`.
- **`dxml_core` availability.** It ships in the repo-root companion layer
  (`gamedata/scripts/dxml_core.script`) and is packed into
  `db/mods/00_modded_exes_gamedata.db0`, so it is present in every xrRazom install by
  construction. A vanilla-exe install without the companion layer gets no injection and no
  connect button — the same failure mode A's options page already has, and acceptable for
  the same reason.
- **Two mods injecting into the same button list.** Ordering is by dxml callback
  registration order; both insertions succeed and neither is lost. The `btn_quit` anchor
  keeps ours in a sensible place regardless.
- **`flags.cache`.** If another mod's callback sets `flags.cache = true` for
  `ui_mm_main_16.xml`, later loads reuse the cached string and skip all callbacks — but the
  cached string was produced *after* every callback ran on the first load, ours included. No
  hazard; noted so it is not re-investigated.
- **Stale deployed copies.** `build.ps1` prunes scripts but **not** configs
  (`build.ps1:291-295`, `-Force` copy, no prune), so deleting
  `xrRazom/gamedata/configs/ui/ui_mm_main_16.xml` from the repo leaves it in place in every
  install. This exact trap made A's keybind gate a false pass. See §7's pre-gate step.

## 7. Gates

Two-machine GAMMA run unless stated. Each gate names what visibly changes, so it is
checkable rather than "looks fine".

**Pre-gate, mandatory.** Delete `gamedata\configs\ui\ui_mm_main_16.xml` by hand from
`D:\Games\Anomaly xrRazom`, `…\Anomaly xrRazom Peer`, `D:\GAMMA\mods\xrRazom Co-op\` and
`D:\Games\Anomaly GAMMA Peer` after the repo file is removed, and hash-compare before
deleting so no other mod's file is touched. Confirm `ui_main_menu.script` was pruned from
all four by the script sync. **Without this, G1 and G2 pass on the old copy and prove
nothing.** Also re-check the three environment items in A §10 rev 2 (peer 2 and both GAMMA
installs were on stale builds).

- **G1 — the GAMMA menu comes back.** Launch the GAMMA host. The main menu shows the
  `ui_background_new` background, the `GAMMAMainMenuLogo` title art at top-centre, and the
  `LogoGAMMA` badge in the bottom-left row. The disclaimer is left-aligned at the bottom, not
  centred at y=640. **This is the visible proof that our copy is no longer shadowing
  G.A.M.M.A. UI** — the seven rows in §2.1, checked by eye.
- **G2 — the button, both aspect variants.** 16:9: "Connect" appears in the main list
  between Original Games and Quit to Windows. Then set a 4:3 resolution and relaunch: it
  appears there too. It appears in the last-save variant of the list as well (launch with a
  save present). It does **not** appear in the in-game ESC menu.
- **G3 — connect, connecting, failure.** Click Connect: the direct-IP box opens with the
  last address pre-filled and Remember ticked. Connect to a live host: the "Connecting…"
  dialog appears, then the peer faction screen. Connect to a dead address: the dialog is
  replaced by the failure message, not left spinning. Connect to a host with a different
  config fingerprint: the mismatch reason is shown, translated.
- **G4 — peer save/load greying.** Peer in a session presses ESC: Save and Load are grey and
  unclickable; Last Save is not grey and triggers a host-side load.
- **G5 — faction screen branch.** Peer joining gets `UIPeerFaction`; host and solo get
  vanilla `UINewGame`. Change language at the menu, reopen: the peer screen is rebuilt in the
  new locale (row 16), and so is the MCM dialog (§2.2 item 3, recovered).
- **G6 — session teardown.** Quit to Windows and Disconnect from a live session both close
  the GNS connection: the other machine logs the peer leaving within a second, rather than
  timing out.
- **G7 — MCM absent.** Disable the MCM mod. The game boots, the menu renders, "Connect"
  is present and works, there is no `btn_mcm` row and no `ui_mcm` error in the log.
- **G8 — the patch installed at all.** With the file overrides gone, `Connect` exists (dxml
  fired) *and* the peer guards work (row 9: Load is a no-op on a connected peer). Together
  these prove `on_xml_read` and `main_menu_on_init` both reached us from a `modxml_*` script.
- **G9 — the pump survives a hidden menu.** Start a connect, then open Options **while the
  "Connecting…" dialog is up**. The connect still completes. Then, on the peer join screen,
  confirm progress continues with
  [xrr_ui_peer_faction.script:189](../../../xrRazom/gamedata/scripts/xrr_ui_peer_faction.script:189)'s
  `gm:Update()` deleted. Mid-game, open the ESC menu during an active session and confirm
  the log shows no doubled per-tick network work.
- **G10 — solo unchanged.** No session, MCM present. New game from the faction screen starts
  and the menu closes (this is the `device():pause(false)` restore, §4.4 — watch for a paused
  first frame). Load, Save, Last Save, Options, MCM, Original Games, Quit all behave. ESC in
  game returns to the game **and any `main_menu_on_quit` handler receives the menu, not nil**
  (§2.2 item 6). The quick-load key at the cold-start menu loads the last save (§2.2 item 5,
  recovered). MCM's log files are closed on quit (§2.2 items 1–2, recovered).

## 8. Status log

- **2026-08-11** — skeleton created; §2/§3 conflict inventory measured against
  `D:\GAMMA\mods\` and the vanilla unpacked reference.
- **2026-08-11** — one of B's three files closed by **A**: `ui_keybinding.xml` deleted and
  replaced by a dxml injection. Correcting §3 in the process turned up the measurement B's
  §2 was missing — five enabled GAMMA mods ship that file and our copy outranked every one
  of them.
- **2026-08-11 — designed, rev 1.** Scope settled by a full collision scan: **7 of the 80
  files xrRazom ships collide with an enabled GAMMA mod — six distinct files — and we
  outrank all of them** (§3).
  The rule generalises to every whole-file override; the design covers the menu two, with
  the other four given a measured cost and a named seam (§3.2).
- **2026-08-11 — design review.** One gap found and fixed: §4 had no row for the
  per-instance `AddCallback("btn_multiplayer", …)` registration (`:95`) — MCM's
  `InitCallBacks` never registers it, so the table as written produced a dead button. Added
  as row 21. Everything else verified against source and passed.

  What the measurement changed about the design:

  1. **`ui_mm_main_16.xml` is worse than rev 0 assumed.** Ours derives from MCM's, so we
     discard **G.A.M.M.A. UI's entire menu skin** — background, title art, badge, three
     layout offsets and the disclaimer block (§2.1). G1 is now a look-at-it gate.
  2. **The `ui_main_menu.script` copy has already drifted**: five upstream lines lost and one
     defect introduced, none of them decisions (§2.2). This, not the diff size, is the
     argument for deleting it.
  3. **Rev 0's aspect-variant "inconsistency" was wrong.** `ui_mm_main.xml` is a one-line
     `#include` of the 16 file in vanilla, MCM and 449 alike, so "cover both variants" costs
     one extra filename in the match (§4.2), and 4:3/21:9 players gain a connect button they
     have never had.
  4. **One of the three `btn_multiplayer` insertions is dead** — the engine never reads
     `menu_main_logout` (§3.1).
  5. **The pump moves to C++** (§4.1). Not for tidiness: `gm:Update()` currently runs only
     while our file wins the layer fight, and stops whenever a sub-dialog hides the menu —
     which is why a second copy of it exists in `xrr_ui_peer_faction`. One
     `CMainMenu::OnFrame` call replaces both.
  6. **The `INSTANCE` anchor moves to `xrr_menu`** (§4.5), which incidentally fixes two
     always-dead branches in `xrr_net_client.script` that read `main_menu.INSTANCE` — the
     engine module, not ours.
  7. **`StartGame` is a replacement, not a wrap** (§4.4): the removal of `main_menu off` was
     deliberate (`31e595f61`) but the loss of `device():pause(false)` was accidental
     (`29fe1a508`), and only a rewrite can express both.

- **2026-08-11 — implemented.** Both files deleted;
  `modxml_xrr_main_menu.script` + `xrr_menu.script` added; `xrr_menu_tick()` added to the
  bridge and called from `CMainMenu::OnFrame`; anchor moved to `xrr_menu.INSTANCE` (two C++
  lookups, three Lua sites); duplicate pump deleted from `xrr_ui_peer_faction`. No wire
  change. Two design corrections came out of it, both now folded in above:

  1. **`insertElementBefore` is broken** and would have produced no button at all (§4.2).
     Caught before testing by running the real slaxml + dxml_core + injection offline over
     MCM's and G.A.M.M.A. UI's real menu XMLs.
  2. **Class assignment reaches only half the methods** (§4.3a) — found in-game: the button
     opened the direct-IP box but OK did nothing, because `OnMsgYes` was still MCM's. Five
     further gates (G4, G6, G8) were going to fail the same silent way.

  Also worth carrying: `build.ps1` now takes `-MCM` as an opt-in (was unconditional), so the
  MCM-present and MCM-absent paths are both reachable without editing the script — G7 no
  longer needs the mod disabled by hand.

- **2026-08-11 22:36 — gates G4, G6, G7 pass**, two-machine non-GAMMA run, read from both
  logs. Evidence, so it is not re-derived:

  - Seam markers on both machines at every menu build. **The install line is once per Lua VM
    lifetime, not once per launch** (the VM is rebuilt on level load / disconnect) — peer
    6109 shows the injection without the install, which is the in-game ESC menu opening in
    an already-installed VM. §7's wording was wrong about this.
  - **G7**: no `ui_mcm.script`, no `MCMBTN press`, no MCM error; only leftover MCM
    configs/textures in the gamedata listing (`-MCM` omitted prunes scripts, not configs).
  - **G4**: host `PEER_LOAD_LAST_SAVE_REQUEST accepted — executing load_last_save` → peer
    `LOAD_LEVEL | target=l01_escape` → `fresh rejoin`. The greying half writes no log;
    the click block is engine-side (`UIMMShniaga.cpp:389` swallows clicks on greyed
    buttons), so the Lua guards cover only the other entry points.
  - **G6**: peer `end_session: is_host=0 … client_connected=1` → `OnSessionEnd` → clean
    exit; host at that instant `end_reason=1000 end_dbg='Application closed connection'`.
    **1000 is application-initiated, not a timeout** — the signature of
    `xrr_end_session_safe()` running, i.e. direct proof of the §4.3a fix. Pre-fix this
    would have been a timeout.

  Unrelated defect seen in passing, host log right after the close:
  `!…RELIABLE SEND FAILED ENT_RELEASE (5 bytes) res=8 — receiver will desync` — a reliable
  send to an already-closed connection on the disconnect path, and the "will desync" text is
  wrong there (the receiver is gone). Not from this work; worth its own look.

  Verified against source, not memory: `CXml::Load` fires `XMLLuaCallback` once, with the
  aspect-resolved outer filename and the fully `#include`-expanded string
  (`xrXMLParser.cpp:111-143`, `ui_base.cpp:292`); luabind resolves virtual method names
  through the class rep on every call, so post-definition assignment works
  (`luabind/src/wrapper_base.cpp:33`); `CUIMMShniaga::InitShniaga` never reads
  `menu_main_logout` (`UIMMShniaga.cpp:78-97`); `CUIMessageBoxEx` already hides on cancel
  (`UIMessageBoxEx.cpp:75-78`); `AddCallbackStr` records a name and does no lookup, so a
  callback for an absent button is inert (`UIWndCallback.cpp:67`).
