# Ledger: docs/designs/session/xrr_main_menu_patch_not_replace.md

Package S, targets `docs/guides/session_lifecycle.md` (connect UI, "C++ and Lua" main-menu phase) and
`docs/engine/ui-dxml-fonts.md` (the patch mechanism). `MM` = `xrRazom/gamedata/scripts/xrr_menu.script`,
`MX` = `xrRazom/gamedata/scripts/modxml_xrr_main_menu.script`; engine paths relative to `src/xrGame/`.
Vanilla reference: `D:\Playground\anomaly_unpacked\scripts\ui_main_menu.script`; MCM copy:
`3rd party mods/MCM/gamedata/scripts/ui_main_menu.script`.

Extra tag used here for the second target: **[in-engine-doc: <section>]** / **[missing-from-engine-doc]**.
Each fact is also marked **(guide)** = session flow or **(engine)** = UI/engine mechanism, which says
which target it belongs in.

## 1. Verdict

**FOLD → `session_lifecycle.md` + `engine/ui-dxml-fonts.md`.** Built (aa2a56d50, then comment sweeps
5bab0bd88 / f9f299377). Neither `ui_main_menu.script` nor `ui_mm_main*.xml` is in `xrRazom/gamedata/` or
repo-root `gamedata/`; `MX` + `MM` exist; `xrr_menu_tick` is in the bridge and `CMainMenu::OnFrame`;
the anchor is `xrr_menu.INSTANCE` in both C++ lookups and all three Lua readers. Most of the
mechanism is already in `ui-dxml-fonts.md` (callback registry, re-registration, aspect files) and
`networking.md` (the menu pump, polling). What is missing is the **connect UI flow** (guide) and a
handful of engine facts (below). The §3.2 "four other whole-file overrides" are still shipped: they
are not part of this design's built scope and go to known gaps (see §4), not a TRIM.

## 2. Facts to fold

### The patch seams (engine)
- `MX` `on_xml_read` registers `inject_button` on `on_xml_read` and `xrr_menu.on_main_menu_init` on
  `main_menu_on_init`, only when `get_console_cmd(0, "xrr_player_name")` answers (no xrRazom dll → no
  button). [missing-from-engine-doc] (the dll gate) (engine)
- `dxml_core` loads `modxml_*.script` from the `$game_scripts$` root only (`dxml_core.script`
  `FS_RootOnly` glob). [in-engine-doc: dxml and XML loading]
- `inject_button` matches `ui\ui_mm_main_16.xml` and `ui\ui_mm_main.xml`; lists `menu_main` and
  `menu_main_last_save` only; inserts before `btn_quit` (append if absent) with `insertElement(BTN,
  list, pos)`; skips a list that already has `btn_multiplayer`; logs `menu: injected btn_multiplayer
  into …` (`MX` `inject_list`, `inject_button`). [in-engine-doc: dxml and XML loading] for the
  two-name rule (it cites `modxml_xrr_main_menu.script`); the list choice and the `btn_quit` anchor are
  [missing-from-engine-doc] (engine, one line).
- `CUIMMShniaga::InitShniaga` (`ui/UIMMShniaga.cpp`) builds from `menu_main` / `menu_main_last_save`
  (no level, by last-save validity), `menu_new_game`, `menu_main_single` / `menu_main_single_dead`,
  `menu_main_mm`, `menu_network_game`; `menu_main_logout` appears nowhere in `src/`. So Connect is
  absent from the in-game ESC menu by construction. [missing-from-engine-doc] (engine)
- Class-method assignment works because luabind's `call_member` looks the name up on the class every
  call (`luabind/src/wrapper_base.cpp`). [in-engine-doc: Script windows]
- Registry captures the function value; `on_main_menu_init` re-registers 8 entries per instance
  (`btn_multiplayer`, `btn_load`, `btn_save`, `btn_lastsave`, `msg_box` YES / QUIT_GAME / QUIT_WIN,
  `xrr_msg_box` OK) (`MM` `on_main_menu_init`). `AddCallback` replaces a (control, event) pair.
  [in-engine-doc: Script windows] (both rules, and "xrRazom: a patched window method is re-registered").
- `main_menu_on_init` is sent from `main_menu:__init` after `InitControls()` and `InitCallBacks()`
  (vanilla `ui_main_menu.script` `__init`, line 26; MCM line 27). It is **not** the last statement:
  vanilla then registers `on_localization_change` and runs `xrs_debug_tools.on_game_start()`.
  [missing-from-engine-doc] (engine). See code findings (a).
- `install_methods` (`MM`) assigns 12 methods once per Lua VM (module flag `mm_class`): `Update`,
  `OnMsgYes`, `OnButton_multiplayer_clicked`, `OnXrrMsgOk`, `OnXrrConnectFailed`,
  `OnButton_load_clicked`, `OnButton_save_clicked`, `OnButton_last_save`, `ShowFactionUI`,
  `OnMessageQuitGame`, `OnMessageQuitWin`, `StartGame`; logs `menu: 12 methods installed on
  ui_main_menu.main_menu` (count matches the design's 12; `OnXrrConnectFailed` has no registry entry and
  is called by name, so class assignment alone reaches it; ML3 retired). The install line is once per Lua VM, not per launch (the VM is rebuilt at
  level load / disconnect) — so an in-game ESC menu shows the injection line without the install line.
  [missing] (guide log table) / engine doc only has the re-registration rule.
- `StartGame` is a full replacement, not a wrap: clears the connecting dialog, `disconnect` if
  `alife()`, `device():pause(false)`, `start server(all/single/alife/new) client(localhost)` — and
  **no** `main_menu off` (vanilla `StartGame` ends with it) (`MM` `StartGame`). [missing] (guide)
- `Dispatch(cmd == 2)` in vanilla and MCM calls `self:OnButton_multiplayer_clicked()`, which neither
  defines; `MM` defines it, so that path now opens the direct-IP box. Callers are the dormant vanilla
  MP failure paths via `CMainMenu::SwitchToMultiplayerMenu`. [missing-from-engine-doc] (engine, low
  value; optional)
- `CUIMessageBoxEx::SendMessage` (`ui/UIMessageBoxEx.cpp`) calls `HideDialog()` on CANCEL / QUIT_WIN /
  QUIT_GAME before the Lua callback. [missing-from-engine-doc] (engine)
- xrRazom engine addition: `CUIMMShniaga::SetButtonDisabled` / `IsButtonDisabled` grey a button by name
  and `OnBtnClick` swallows a click on a greyed one (`ui/UIMMShniaga.cpp`, exported in
  `ui/UIWindow_script.cpp`). `on_main_menu_init` greys `btn_save` / `btn_load` on a peer
  (`XrrIsClient() and level.present()`). [missing-from-engine-doc] (engine) + [missing] (guide, Saves:
  "ESC menu Save/Load grey on a peer").
- `dxml_core`'s `insertElementBefore` / `insertElementAfter` now write `parent.kids` correctly
  (repo-root `gamedata/scripts/dxml_core.script`, fixed upstream in 2180e9839). The design's "broken"
  claim is stale — see ML1. Nothing to fold beyond "use either".

### The menu pump (engine / guide)
- `CMainMenu::OnFrame` (`MainMenu.cpp`) calls `xrr_menu_tick()` when `IsActive() && (!g_pGameLevel ||
  !g_pGameLevel->bReady)`; `xrr_menu_tick` → `XrrNetManager::tick()` (defined in
  `mirror/xrr_mirror_registry.cpp`). `IsActive()` stays true behind Options / MCM / the faction screen,
  so a hidden sub-dialog no longer stalls the pump. [in-engine-doc: networking.md "The inbound queue and
  the dispatch pumps" item 1]; the "behind sub-dialogs" point is [missing-from-engine-doc] (one clause).
- The level guard exists because during a session `CMainMenu::Activate` (`MainMenu.cpp`) neither
  pauses (`if (!xrr_active) Device.Pause(...)`) nor removes the level from `seqFrame`
  (`if (b_is_single && !xrr_active)`, `b_is_single = IsGameTypeSingle() && !xrr_has_active_peers()`),
  so `xrr_tick` keeps running behind the ESC menu. [missing-from-engine-doc] (engine; neither
  networking.md nor ui-dxml-fonts.md states the Activate edit). The guide's host-save-load section
  says "co-op does not pause" [in-guide: The host's save load], without the mechanism.
- No second pump in Lua: `xrr_ui_peer_faction.script` `UIPeerFaction:Update` calls no `XrrNet():Update`.
  The `Update` luabind def (`net/xrr_net_script.cpp`, bound to `XrrNetManager::tick`) still exists with
  no Lua caller. (code finding b)

### Connect UI flow (guide, "C++ and Lua" main-menu row / "Connect")
All [missing] unless noted.
- **Connect button → direct-IP box.** `OnButton_multiplayer_clicked` opens `message_box` with template
  `msg_box_xrr_direct_ip` (`configs/ui/ui_xrrazom_message_box.xml`), pre-fills the saved address and
  ticks Remember when one is saved, `mbox_mode = 4` (`MM`).
- **Saved address** lives in `axr_options.ltx` `[xrrazom] last_ip` via `axr_main.config`
  (`xrr_saved_ip` / `xrr_store_ip`); empty = Remember unchecked. `GetHost()` reformats `IP:PORT` as
  `IP/port=PORT`, so the stored form is converted back.
- **OK = connect.** `OnMsgYes` mode 4: trims input, default `127.0.0.1`, stores/clears the address,
  `pcall(gm.Connect, gm, input)`. A throw → `SetPendingError`; not connected after the call →
  `ui_xrr_invalid_address` box. Other modes delegate to the base `OnMsgYes`.
- **Connecting dialog.** `Update` (after the base `Update`) raises `msg_box_xrr_connecting`
  (`ui_xrr_connecting`, `mbox_mode = 5`) on the `ConsumeShowConnecting` edge; OK on it =
  `OnXrrMsgOk` → `EndSession` (cancel the connect). `ShowFactionUI` and `StartGame` both clear it
  (`clear_connecting`). [in-guide: C++ and Lua] lists the polls but not the dialog.
- **Failure paths.** `Update` falls back to `OnXrrConnectFailed(PendingError())` when connecting and
  `not IsConnected()`; otherwise a non-empty `PendingError()` (from a mid-game loss, persisted across
  disconnect) is shown in `message_box_ok` and cleared. `OnXrrConnectFailed` translates a token, else
  shows the text, else `ui_xrr_connection_failed`. `xrr_net_client.script` `OnSessionReset` /
  `OnSessionLost` / `close_faction_screen` reach the menu through `xrr_menu.INSTANCE` (fast paths:
  connecting → `OnXrrConnectFailed`; faction screen open → `CloseToMenu` + queued error). The guide's
  `PendingError` mention is [in-guide: Connect: the HELLO checks] (step 2).
- **Auto-rejoin.** `Update` runs `StartGame` when `not level.present()` and
  `ConsumePendingAutoRejoin()`. [in-guide: LOAD_LEVEL and its three branches]
- **Faction screen branch.** `ShowFactionUI` on a connected non-host peer builds/caches
  `xrr_ui_peer_faction.UIPeerFaction(self)` in `self.peer_faction_dlg`, refreshes name + difficulty
  (`RefreshPlayerName`, `UpdateAll`), shows it and hides the menu; host and solo get the base
  `UINewGame`. `on_localization_change` (`MM`) clears `INSTANCE.peer_faction_dlg`. [in-guide: Known
  player or new character] says "opens the faction screen" only — the host/solo split is [missing].
- **Peer guards.** `OnButton_load_clicked` / `OnButton_save_clicked` are no-ops on a peer;
  `OnButton_last_save` sends `XrrPlayers():SendPeerLoadLastSaveRequest()`. [in-guide: Saves] for the
  request; the guard/greying is [missing].
- **Quit tears the session down.** `OnMessageQuitGame` / `OnMessageQuitWin` run
  `xrr_end_session_safe()` (pcall `EndSession`) before the base body, so the other side sees an
  application close (GNS end reason 1000), not a timeout.
- **`INSTANCE` anchor.** `xrr_menu.INSTANCE = menu` per construction; C++ `try_show_faction_ui` /
  `try_start_game` (`net/xrr_rpc_join.cpp`) walk `xrr_menu.INSTANCE`. [in-guide: C++ and Lua]
- `xrr_patch_currency.apply_menu()` runs at every menu construction (the faction screen is pre-game,
  `on_game_start` is too late). [missing] (guide, one line, or skip)

### Build/deploy facts (neither target; CLAUDE.md already holds them)
- Deploy prunes `*.script` but overlays configs (`lib/xrr-deploy.ps1`). In CLAUDE.md.
- `build.ps1 -MCM` is opt-in; omitting it prunes MCM's scripts back out (`build.ps1` header). In the
  script header.

## 3. Decisions worth keeping

Guide/engine doc state none of these as decisions.
- **Never ship a whole-file copy of a vanilla- or mod-shipped file; patch through a seam** (dxml
  injection, script callback, class assignment). Measured reason: `xrRazom Co-op` is the top MO2
  priority, so a copy always discards another mod (GAMMA UI's whole menu skin; MCM drift: five lost
  lines + one introduced `self.OnButton_return_game()` defect). Belongs in the guide or CLAUDE.md
  (it is a repo-wide rule; check `docs/gamma/HOOK_SURFACE.md` too).
- **Patch at `main_menu_on_init`, not at dxml gather**: patches whichever `ui_main_menu.script` won the
  layer chain, and does not force-load it at gather. (engine doc, one line)
- **The network pump is C++, not a Lua `Update` wrap**: a Lua wrap stops whenever a sub-dialog hides the
  menu and makes connect depend on a patch installing. (guide/engine)
- **The four menu polls stay in Lua** (they drive Lua-owned message boxes); converting them to C++
  pushes would add three C++→Lua entry points for no behaviour change. (guide, C++ and Lua)
- **`StartGame` replaces, does not delegate**: `main_menu off` removed deliberately (31e595f61),
  `device():pause(false)` restored (lost by accident in the first import). (guide)
- **No `btn_multiplayer` in the in-game lists** (Connect only at the cold-start menu).
- **Rejected: a dxml injection for `st_items_money.xml`** — dxml text edits are eng/rus only, so it
  would drop the ukr locale (`dxml_core.script` `COnXmlRead` filter). (Engine doc already has the
  filter; the decision belongs to the remaining-overrides gap.)

## 4. Open items / known gaps

| Item | Code confirms open? | In-game status claimed by the source | Home |
|---|---|---|---|
| Four other whole-file overrides still shipped: `ea_prefetcher.script`, `tasks_stash.script`, `tasks_pump_station_defense.script`, `configs/text/{eng,rus,ukr}/st_items_money.xml` (each discards a GAMMA mod's copy) | yes, all four present in `xrRazom/gamedata/` (st_items_money now in ukr too) | — | guide known gaps (or a short proposed design if someone wants the inventory kept) |
| MCM-present path (the one GAMMA uses) "entirely untested" | n/a | untested | ask user |
| `INSTANCE` never cleared in `__finalize` | yes (no finalize hook in `MM`) | — | drop (harmless: reassigned at every construction) |
| `RELIABLE SEND FAILED … receiver will desync` logged for a send to an already-closed connection on disconnect | yes, text unchanged (`net/xrr_net_rpc.cpp` `send_reliable_pkt`) | seen in the 2026-08-11 run | code_issues_to_revalidate |
| `XrrNet():Update` luabind def has no caller | yes | — | code_issues_to_revalidate (dead binding) |

## 5. Contradictions

- **ML1 `insertElementBefore` "broken".** Doc §4.2 and code comment in `MX` `inject_list`
  ("insertElementBefore is broken (never reaches .kids)"): the function wrote `el.parent`'s array part.
  Code now: repo-root `gamedata/scripts/dxml_core.script` `insertElementBefore` does
  `table_insert(parent.kids, pos, args)` (upstream fix 2180e9839, "Several mutation functions violate
  their own DOM invariants"); the deployed host install has the fixed copy. Code is right, doc and
  comment are stale. Our `insertElement` + pos still works, so no behaviour issue.
- **ML2 "fires as the last statement of `__init`".** Doc §4 ("Install point") and `MM` comment above
  `on_main_menu_init`. Vanilla `__init` sends `main_menu_on_init`, then registers
  `on_localization_change` and runs `xrs_debug_tools.on_game_start()`. Harmless (what matters is after
  `InitControls`/`InitCallBacks`, which holds), but the wording is wrong.
- **ML4 doc line anchors.** §4 table cites `xrRazom/gamedata/scripts/ui_main_menu.script` lines (deleted
  file) and `xrr_net_client.script:1188/1229/1171`, `xrr_rpc_join.cpp:191/193/217`,
  `xrr_ui_peer_faction.script:189`. All stale (readers now at `OnSessionReset` / `OnSessionLost` /
  `close_faction_screen`; C++ at `try_show_faction_ui` / `try_start_game`). Drop.
- **ML5 status "uncommitted".** Doc status says implemented 2026-08-11, uncommitted; it is committed
  (aa2a56d50). Drop.

## 6. In-game test status (verbatim-ish)

- Status block: "Two-machine run 22:36 (non-GAMMA host + peer 1, MCM absent …): connect flow
  user-verified; G4, G6, G7 pass on the logs."
- Status block: "Not yet run: G1, G2, G3's failure paths, G5, G9, G10 — and the MCM-present path is
  entirely untested, which is the one GAMMA actually uses."
- §7 G1 (GAMMA menu skin back), G2 (button in both aspect variants + last-save list, absent in ESC),
  G3 (connect, connecting, failure: dead address, fingerprint mismatch translated), G5 (faction screen
  branch + locale rebuild of peer screen and MCM dialog), G8 (patch installed at all — implied passed
  by the G4 run's seam markers, but not stated as a gate pass), G9 (pump survives hidden menu; no
  double tick mid-game), G10 (solo unchanged incl. `device():pause(false)` restore, `main_menu_on_quit`
  receives the menu, quick-load key at cold-start menu, MCM logs closed on quit).
- §8 2026-08-11 22:36: "gates G4, G6, G7 pass", with log evidence (G4 load-last-save →
  `fresh rejoin`; G6 end reason 1000; G7 no `ui_mcm` error).
- §8 implemented: "found in-game: the button opened the direct-IP box but OK did nothing" (pre-fix;
  fixed by §4.3a).
- Questions for the user: has GAMMA (MCM present) been run with this menu since 2026-08-11 — do G1
  (GAMMA skin), G2 (4:3), G3 failure paths, G5, G9, G10 hold? Practically every GAMMA session since
  exercises G1/G3/G5 — the user can probably confirm in one answer.

## 7. Drop list

- Status block, §8 status log (history, review notes, the "measured" narrative).
- §2.1 the seven-row GAMMA UI loss table and MO2 line numbers (history of why; keep one sentence for the
  decision).
- §2.2 the six drift items (keep only as the decision's evidence, one clause).
- §2.3 rev-0 corrections.
- §3 inventory measurement method, 80-file count, `D:\GAMMA\mods\` paths; §3.1 table (done).
- §4 21-row table with stale line refs; §4.3 counting prose; §4.5 dead-branch story (fixed).
- §5 constraints already satisfied (pre-game, load order, MCM optional) beyond the two decisions.
- §6 risks (`flags.cache` note is already in the engine doc); §7 gates as a plan, pre-gate install
  cleanup steps with machine paths.
- `insertElementBefore` broken warning (stale, ML1).

## 8. Code findings

(a) Wrong code comments (not fixed):
- `MX` `inject_list`: "insertElementBefore is broken (never reaches .kids), hence insertElement + pos."
  `dxml_core.script` `insertElementBefore` now inserts into `parent.kids` (ML1). The `insertElement`
  choice is still fine; the comment's reason is false.
- `MM` comment on `on_main_menu_init`: "Fires as the last statement of main_menu:__init". It fires
  after `InitControls`/`InitCallBacks`; two statements follow (ML2). Suggested: "Fires from
  main_menu:__init after InitControls and InitCallBacks, so …".

(b) Suspected code defects (not fixed):
- `send_reliable_pkt` (`net/xrr_net_rpc.cpp`) logs "receiver will desync" also for a send to an
  already-closed connection at disconnect (seen as `ENT_RELEASE` res=8 in the design's run). Log noise
  / misleading text; not re-run. Sure it is still the code; unsure how often it fires.
- `XrrNet():Update` (`net/xrr_net_script.cpp`, `.def("Update", &XrrNetManager::tick)`) has no Lua
  caller in the repo since the pump moved to C++. A mod or future script calling it during a session
  would double-tick. Low.
- `xrr_menu_tick` lives in `mirror/xrr_mirror_registry.cpp` beside `xrr_tick`; placement only, not a
  defect.

## 9. Stale claims in other docs

- `docs/designs/session/xrr_host_authored_settings.md` (~line 309): "B is untouched:
  `ui_main_menu.script` is still a whole-file override." Stale: B is built (aa2a56d50). That doc is
  another S source; its ledger owner should drop or correct the line.
- `docs/engine/ui-dxml-fonts.md` "Script windows": "`OnKeyboard`'s Q key calls `self:OnMessageQuitWin()`"
  — correct (vanilla and MCM both have the `DIK_Q` branch). No change.
