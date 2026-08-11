# B — main menu: patch, not replace

Status: **skeleton, nothing designed and nothing implemented.** 2026-08-11, rev 0.
Frame and invariants: [xrr_host_authored_settings.md](xrr_host_authored_settings.md).

## 1. Goal

**TO FILL.** xrRazom's main-menu additions must survive next to any other mod that touches
the main menu, instead of shadowing it. Concretely: stop shipping whole-file copies of
`ui_main_menu.script` and `ui_mm_main_16.xml` (and, in the same class,
`ui_keybinding.xml`), and reach the same behaviour through the ecosystem's patch seams.

Scope question to settle first: does this cover *only* the main menu, or every whole-file
override xrRazom ships? §3 lists what was found; the answer sets the doc's size.

## 2. Why

**TO FILL.** The measured conflict, on the GAMMA modlist (2026-08-11):

- `ui_mm_main_16.xml` is shipped by **MCM (109)**, **G.A.M.M.A. UI**, and **xrRazom
  Co-op**. xrRazom is the top-priority MO2 mod, so xrRazom's copy wins and both of the
  others are silently discarded.
- `ui_mm_main.xml` (the 4:3 variant, which xrRazom does **not** ship) is shipped by MCM
  and by **449 — Dynamic Aspect Ratio Tweaks**. So today the two aspect variants come from
  different mods — an inconsistency that is itself a bug worth recording.
- `ui_main_menu.script` is shipped by **MCM (109)** and **xrRazom Co-op**. Ours is derived
  from MCM's, so the MCM button survives *by copy*; if MCM changes it, we shadow the change.
- `ui_keybinding.xml` was shipped by **five** other enabled mods as well as us — corrected
  2026-08-11, §3's original "vanilla only" was wrong. In modlist priority order (lower line
  = higher priority): `G.A.M.M.A. Unjam Reload on the same key` (153),
  `G.A.M.M.A. Keybinds fixes` (305), `G.A.M.M.A. Close Quarter Combat` (356),
  `G.A.M.M.A. UI` (370), `127- Toggle Scope - Ishmaeel` (682). **xrRazom Co-op is line 2**,
  so our 111-line copy — appended two `<command>` lines — was silently discarding all five.
  This is the sharpest measured instance of the failure class B exists to close: the cost of
  a whole-file override is not "we might shadow a future change", it is **four mods' keybinds
  gone today**, invisibly. Fixed for this one file by A (§3); the two menu files remain.

Sizes, to argue the cost/benefit honestly:

- xrRazom's `ui_mm_main_16.xml` differs from MCM's by **three lines** — the same
  `<btn name="btn_multiplayer" caption="ui_xrr_connect"/>` inserted into three button
  lists. 137 lines shipped to add 3.
- MCM's `ui_main_menu.script` differs from vanilla by ~27 diff lines. xrRazom's differs
  from MCM's by ~813 — but most of that is reformatting; the genuinely new behaviour is
  small and enumerated in §4.

## 3. Inventory — every whole-file override xrRazom ships in this class

**TO FILL / verify.** Found so far:

| File | Layer | Also shipped by | Real delta |
| --- | --- | --- | --- |
| `ui_main_menu.script` | `xrRazom/gamedata/scripts/` | MCM 109 | §4 |
| `ui_mm_main_16.xml` | `xrRazom/gamedata/configs/ui/` | MCM 109, G.A.M.M.A. UI | 3 × `btn_multiplayer` |
| ~~`ui_keybinding.xml`~~ | ~~`xrRazom/gamedata/configs/ui/`~~ | **5 GAMMA mods** (§2), not "vanilla only" | **DONE by A 2026-08-11** — file deleted, the `kb_grp_xrrazom` group is now a dxml `on_xml_read` injection in `modxml_xrr_options.script` |

Check the rest of `xrRazom/gamedata/configs/ui/` and `xrRazom/gamedata/scripts/` for other
files whose name matches a vanilla or mod-shipped file (`chatbox.xml`,
`ui_xrrazom_*.xml` are ours by name and are fine).

Note the ones already done right, as the pattern to copy: `xrr_patch_*.script` monkey-patch
via `module.ClassName`, and message boxes live in our own XML namespace
(`ui_xrrazom_message_box.xml`) rather than vendoring `message_box*.xml`.

## 4. What xrRazom actually adds to the menu

**TO FILL** — this list is the requirements spec for the patched version. From
[ui_main_menu.script](../../xrRazom/gamedata/scripts/ui_main_menu.script):

1. `Update()` — per-frame `gm:Update()` pump, nickname refresh (session-gated),
   `ConsumePendingAutoRejoin` → `StartGame`, `ConsumeShowConnecting` → connecting dialog,
   connect-failure fallback, `PendingError` surfacing (`:235-294`).
2. `btn_multiplayer` + `OnButton_multiplayer_clicked` — direct-IP message box
   (`msg_box_xrr_direct_ip`), saved-IP recall from `axr_options.ltx` section `xrrazom`
   (`:24-35`, `:152-161`).
3. `OnMsgYes` mbox_mode 4 — the connect itself (`:354-387`); mbox_mode 5 = connecting.
4. Peer save/load gating — `SetButtonDisabled("btn_save"/"btn_load")` (`:70-73`),
   early-return guards in `OnButton_load_clicked` / `OnButton_save_clicked`,
   `OnButton_last_save` delegating to the host (`:175-181`).
5. `ShowFactionUI` peer branch → `xrr_ui_peer_faction.UIPeerFaction` (`:450-475`).
6. `xrr_end_session_safe()` before `disconnect` / `quit` (`:418-435`).
7. Currency rebrand call `xrr_patch_currency.apply_menu()` in `__init` (`:47`).
8. `xrr_msg_box` registration + its callbacks.

For each: **which seam replaces the copy?** Candidate seams to evaluate —

- `SendScriptCallback("main_menu_on_init", self)` — already fired by vanilla; gets us
  `__init`-time work (7, 8, and the button-disable in 4) with no file copy.
- Class-method wrapping after load — `ui_main_menu.main_menu.Update = …` etc., the pattern
  [xrr_patch_difficulty.script:99](../../xrRazom/gamedata/scripts/xrr_patch_difficulty.script:99)
  already uses on `ui_options.UIOptions.Reset_opt`. Mind the known trap: a Lua class copies
  methods at definition time, so wrap the class that is actually instantiated.
- dxml `on_xml_read` injection for the button and the keybind group — the established
  ecosystem pattern; this repo already ships
  [modxml_inject_keybinds.script](../../gamedata/scripts/modxml_inject_keybinds.script) in
  the companion layer and GAMMA has ~20 `modxml_*` mods doing exactly this.
- Anything with **no** seam — list it explicitly. If the per-frame `Update` pump has no
  callback, decide between wrapping the method and moving the pump to C++ (note: the
  current `Update` → `gm:Update()` shape is Lua→DLL, fine; a C++→Lua→C++ round trip would
  not be).

## 5. Constraints

**TO FILL.** Known ones:

- The menu runs **pre-game**: no `alife()`, `ui_mcm.get` asserts, `db.actor` is nil. Any
  patch has to install from a callback that exists at that point
  (`main_menu_on_init`, `on_xml_read`), not from `on_game_start`.
- dxml text-file edits are eng/rus-only (`modxml_*` skips ukr) — irrelevant for
  `ui_mm_main*.xml` but relevant if any string table gets pulled in.
- Load order: our patch must not depend on being last. If MCM is absent, the menu still has
  to work (umbrella invariant 2).
- 4:3 vs 16:9: whatever replaces the XML copy must cover **both** `ui_mm_main.xml` and
  `ui_mm_main_16.xml` (see §2 — today we only ship the 16 variant).

## 6. Risks

**TO FILL.** Regression surface is the whole menu, and the menu is where join/host lives —
a broken patch is a can't-play bug, not a cosmetic one. Also: `dxml_core` availability
(it is in the companion layer, and MCM's own `dxml` checkbox is precondition'd on it), and
what happens when two mods inject into the same button list.

## 7. Gates

**TO FILL.** At minimum: menu renders with MCM present and absent; `btn_multiplayer` shows
in both aspect variants; connect / connecting / failure dialogs behave; peer save/load
greying; faction screen branch; quit and disconnect close the session; and a GAMMA run with
G.A.M.M.A. UI's `ui_mm_main_16.xml` no longer shadowed (**name what visibly changes** so
the gate is checkable).

## 8. Status log

- **2026-08-11** — skeleton created; §2/§3 conflict inventory measured against
  `D:\GAMMA\mods\` and the vanilla unpacked reference.
- **2026-08-11** — one of B's three files closed by **A**: `ui_keybinding.xml` deleted and
  replaced by a dxml injection. Correcting §3 in the process turned up the measurement B's
  §2 was missing — five enabled GAMMA mods ship that file and our copy outranked every one
  of them, so the override was *actively removing* their keybinds, not merely at risk of
  shadowing a future change. Treat `ui_mm_main_16.xml` (MCM + G.A.M.M.A. UI) as the same
  situation until measured otherwise: it is the same shape at the same priority.
  **Scope question in §1 is now easier to answer** — the class is worth closing wholesale.
