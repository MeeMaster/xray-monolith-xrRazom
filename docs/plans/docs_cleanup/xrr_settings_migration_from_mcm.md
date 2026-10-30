# Ledger: docs/designs/session/xrr_settings_migration_from_mcm.md

Package S. Two targets: `docs/guides/session_lifecycle.md` "xrRazom's own settings" (who owns which
setting, the pages, the peer lock) and `docs/engine/ui-dxml-fonts.md` "The options store" (how the
options menu and console variables behave). Prefix `ST`, numbered after the overlay ledger
(ST1–ST10). C++ under `src/xrGame/xrRazom/`; `CC` = `src/xrGame/console_commands.cpp`; `OPT` =
`xrRazom/gamedata/scripts/modxml_xrr_options.script`; vanilla `ui_options.script` checked in the
unpacked base scripts and in G.A.M.M.A. UI's copy.

## 1. Verdict

**FOLD** (README `implemented †`). Built, then extended by five more settings (ST11) and by the
overlay-backed session rules. Fold the as-built page, store and lock into the guide; fold the
options-menu mechanism facts the engine doc lacks (tagged below, five small additions). The `†`
carries to the guide section unless the user says the A gates were run.

## 2. Facts to fold

### The settings (guide)
- 21 console variables: `xrr_player_name` (`CCC_XrrPlayerName`, `string64`); 15 bools as
  `CCC_XrrMask` bits of `g_xrr_flags` (`XrrSettingsFlag`, `core/xrr_settings.h`); five `CCC_Integer`
  (`xrr_host_lan_port` 1024..65535, `xrr_max_players` 1..4, `xrr_teleport_radius` 0..200,
  `xrr_gather_radius` 5..250, `xrr_tag_duration` 5..300). Registered in `CC` `CCC_RegisterCommands`;
  defaults are the initialisers in `core/xrr_settings.cpp`. **[in-guide: xrRazom's own settings]**
  (without the list; the guide should not copy it).
- The page `xrrazom` has three sub-pages, one per authority class (`OPT` `build_page`):
  `xrr_player` (name, marks, names, players' HP, net health, tag duration, chat, chat sound),
  `xrr_hosting` (host session, Steam, LAN port, max players), `xrr_session` (friendly fire, rescue,
  rescue medkit, peer save/load, sync teleport, teleport radius, party fast travel, gather radius).
  `xrr_skip_mod_check` has no row: console only. **[missing]**
- `tag_duration` sits on Player though it is wire-carried: it is the placer's own value, so a peer keeps
  authoring it (`OPT` comment). **[missing]** (Decision).
- On a connected peer the `xrr_session` panel is locked (`lock_session_panel`: path
  `xrrazom/xrr_session` and `XrrNet():IsConnected()`), note `ui_xrr_session_host_owned`. **[missing]**
- Four session rows render the host's value on a peer through their `curr` functor
  (`curr_rescue`, `curr_rescue_medkit` → `XrrPlayers():RescueEnabled/RescueNeedsMedkit`;
  `curr_party_fast_travel`, `curr_gather_radius` → `xrr_group_action`). The other four
  (`friendly_fire`, `allow_peer_save_load`, `sync_teleport`, `teleport_radius`) show the peer's own
  console value. **[missing]** (and see ST15).
- `rescue_medkit` is enabled only while the `rescue` checkbox is ticked, read from the captured
  `_Check` controls (`install_medkit_row_dependency`, installed after the lock). **[missing]** (small).
- Where each value is read, by class — see the umbrella ledger §2 (host-evaluated: save/load, max
  players, skip mod check, friendly fire; carried: teleport radius, tag duration, sync teleport as the
  initiator's gate; overlaid: rescue, rescue medkit, party fast travel, gather radius).
  **[guide-wrong: xrRazom's own settings]** — the guide's host-evaluated list omits friendly fire.
- The peer's join screen persists three local prefs (`COOP_OPTS` = show marks / names / players' HP)
  with `exec_console_cmd("xrr_<key> on|off")` + `cfg_save` (`xrr_ui_peer_faction.script`); friendly
  fire is not on it; the name shown is `XrrNet():GetNickName()`. **[missing]**
- `XrrNetManager` constructor seeds `m_nickname` from `g_xrr_player_name` ("Player" if empty), seeds
  `m_show_marks`, and calls `xrr_settings_apply_all()` (nameplates, net health, chat sound), because a
  fresh install has no `user.ltx` line to replay (`net/xrr_net_manager.cpp`). **[in-engine-doc: The
  options store]** (rule 1 of the replay, generically); xrRazom instance **[missing]**, one line.
- A name change: `xrr_settings_on_player_name_changed` sets the nickname directly out of session; in
  session it sends the host-validated rename (`xrr_request_name_change`), or before join complete
  restores the name in use (`xrr_settings_persist_player_name` → `cfg_save`). **[missing]**; belongs
  with the rename fold (`xrr_player_rename.md` → this guide), cite only.
- One-shot migration off MCM (`OPT` `migrate_from_mcm` / `persist_migration`): unless
  `axr_options.ltx [xrrazom] settings_migrated` is set, read the 16 old `[mcm] xrrazom/<id>` keys
  (unquote the name; missing → compiled default) and `exec_console_cmd` each at gather; at
  `main_menu_on_init` run `cfg_save` (only if something moved) and write the marker. Old keys are left
  as the rollback path. **[missing]** — one short paragraph, with the ordering trap (below) as the
  reason for the split.
- Keybind group `kb_grp_xrrazom` injected into `ui\ui_keybinding.xml` by `OPT` `inject_keybinds`; no
  whole-file `ui_keybinding.xml` ships (gone from `xrRazom/gamedata/configs/ui/`). **[missing]** (one
  line; captions are in the additive `ui_xrrazom.xml`, so the eng/rus-only text filter does not apply).
- `xrr_mcm.script`, `RestoreSettings`, the `_G` settings globals and the `Set*` setters are gone
  (grep: no hits). Nothing to fold.

### Options-menu mechanism (engine doc), tagged against `docs/engine/ui-dxml-fonts.md`
- Two stores; `curr` suppresses the `axr_options.ltx` write; `def` + Default writes a second copy;
  `options_builder.check` forces `def`. **[in-engine-doc: The options store]**
- `on`/`off` vs `CCC_Integer atoi`; bools as `CCC_Mask`. **[in-engine-doc: The options store]**
- `CCC_Mask::Execute` sets every time; `CCC_XrrMask` / `CCC_XrrPlayerName` act on change only.
  **[in-engine-doc: The options store]**
- `user.ltx` replayed once in `Startup()`; `cfg_save` before it writes defaults over the player's
  settings; saved on Apply and at exit. **[in-engine-doc: The options store]** The concrete instance —
  dxml gather (script-engine init) runs before `execUserScript`, which is why the migration's
  `cfg_save` moved to `main_menu_on_init` — **[missing-from-engine-doc]**: the doc says "never save
  before it" but not that dxml gather *is* before it. One clause.
- `on_xml_read` is called only for root-level `modxml_*.script` plus the `force_load` table.
  **[in-engine-doc: dxml and XML loading]**
- Only `_Track` is ever filled; `capture_checks` fills `_Check`; the three lock steps.
  **[in-engine-doc: The options store]** Missing consequence: `_List`, `_Input`, `_Radio` stay empty,
  so a locked panel's lists, inputs and radios stay enabled. **[missing-from-engine-doc]**
- `init_opt_coder` addresses vanilla subtrees by hard-coded index (`options[5].gr[3]…` warfare,
  `options[2].gr[3]` radio) and is not idempotent (each run appends another `playlist_name_*` set), so
  a page is appended with `table.insert(ui_options.options, …)` inside an `init_opt_base` wrap and
  `init_opt_coder` is not re-run (`OPT` `on_xml_read`). Consequence: `ui_options.get` cannot read an
  appended page's rows (its missing-key fallback needs `init_opt_coder`'s index;
  `xrr_travel_settings_authority.push_session_rules` comment) — read the cvar instead.
  **[missing-from-engine-doc]**
- Caption key `ui_mm_<path with / → _>`, description `…_desc`; `hint` overrides the caption key only,
  `UIOptions:Update` builds the desc key from the path regardless. **[missing-from-engine-doc]**
- `options_builder.page` force-prefixes the slide id `slide_modded_exes_` and defaults the text key to
  `ui_mm_<id>_modded_exes`, so a non-modded-exes page writes its heads and slides by hand (`OPT`
  `slide`). **[missing-from-engine-doc]**
- G.A.M.M.A. UI's `UIOptions:Callback_Input` coerces to a number on `v.val == 1`; vanilla on
  `v.val == 2`. An input that must behave the same under both uses `val = 0` and lets the console
  variable range-check (`OPT` `host_lan_port`). **[missing-from-engine-doc]**
- `CCC_String` round-trips a value with spaces through `user.ltx`: `CCC_LoadCFG` feeds raw lines to the
  console, `text_editor::remove_spaces` (`src/xrEngine/line_edit_control.cpp`) collapses runs of
  spaces and trims the edges, `split_cmd` splits at the first space, `CCC_String` sets
  `bLowerCaseArgs = FALSE` (`xr_ioc_cmd.h`). So `"a  b"` becomes `"a b"`; no quoting needed (quoting
  is a `CInifile` writer property). **[missing-from-engine-doc]** (verified `remove_spaces`,
  `CCC_String`; `CCC_LoadCFG` not re-opened).
- `ui_mcm.get` asserts during gather (`assert(not gathering, …)`) and writes a missing key's default
  back to the store; `ui_options.get` has no such assert. **[missing-from-engine-doc]** — optional;
  MCM is not engine. Could go with the overlay in the guide instead.
- `ini_file_ex` (`_g.script`) caches every `r_value`/`w_value` per instance (`self.cache[s.."&"..k]`)
  and `axr_main.config` is `gamedata\configs\axr_options.ltx`. **[missing-from-engine-doc]** — this is
  the mechanism the guide's "above the per-instance read cache" relies on; one fact.
- `get_console_cmd(0, "<cmd>")` is false when the command does not exist (vanilla exe), which `OPT`
  uses to ship no page. **[missing-from-engine-doc]** (one line; optional).

## 3. Decisions worth keeping (guide has none of these)

- **All of xrRazom's settings are console variables in one store (`user.ltx`)**; nothing in
  `axr_options.ltx`. A value lives where C++ reads it; a second store is a second source of truth.
  Motivations: no hard MCM dependency, findable outside ~100 GAMMA MCM pages, page nesting for the
  class split, and "MCM exists for mods without engine code".
- **A received (host) value is never written to the peer's cvar.** `cfg_save` runs on every Apply and
  on clean exit, so a cvar write is a persist into the peer's `user.ltx`. The peer reads a session
  value from the overlay map with its own cvar as fallback. (Guide has this as a trap only.)
- **Page boundary = authority class = lock boundary.** Insert at the end, never in the middle; never
  re-run `init_opt_coder`.
- **Migration over reset**: players set the name and hosting triple deliberately; resetting would start
  every upgraded install as "Player". Old `[mcm]` keys kept as rollback.
- **Grey and show, not hide** for a locked panel (vanilla's `precondition` + `output` hides what the
  host chose). Design also chose `output` for the host-only page — not built (ST13).
- **No `def` on any of our rows**: with no `def` the Default button only re-reads the live value
  (already in the engine doc).

## 4. Open items / known gaps

| Item | Code confirms open? | In-game status claimed | Home |
|---|---|---|---|
| Locked session panel shows the peer's own values for FF, peer save/load, sync teleport, teleport radius | yes (ST15) | — | guide known gaps |
| `sync_teleport` / `teleport_radius` lock freezes the peer's own value, which still governs its own teleport requests | yes, `teleport_actor_wrapper` reads the local cvar; `xrr_teleport_send_request` sends `g_xrr_teleport_radius`; host relays it unchanged | — | guide known gaps (or decide: overlay them like the four) |
| Hosting page editable on a peer | yes, no lock or precondition (ST13) | G7 expected "not applicable" panel | ask user; guide known gaps |
| Migration file "delete after two releases" | still present (`migrate_from_mcm`) | — | memory open item / drop |
| `build.ps1` staleness guard for `XrrNetManager` layout changes | not checked here | — | already memory `build_stale_objs_on_layout_change.md`; drop |
| Gates G1–G9 | — | open (see §6) | ask user |

## 5. Contradictions

- **ST11 setting count.** Doc §1/§3/rev 2: 16 options, 11 flag bits, "1 string + 4 ints + 11 bools".
  Code: 21 = 1 string + 5 ints + 15 bits; added `xrr_skip_mod_check` (43e835a30),
  `xrr_party_fast_travel`, `xrr_gather_radius` (bc7bee58a, a62958b4f), `xrr_rescue`,
  `xrr_rescue_medkit` (bdd6afd3e). Growth, doc stale.
- **ST12 session-effective value.** Doc §4.0 Q4: "a separate C++ field consulted through an accessor
  (`xrr_session_friendly_fire()` etc.) that returns the host overlay". Code: no such accessor; FF is
  host-evaluated (ST1); four rules read the overlay map with cvar fallback (`session_rule` in
  `sync/xrr_wounded.cpp`, `xrr_group_action.overlay`). Built differently, doc stale.
- **ST13 host-only page on a peer.** Doc §7 policy and G7: "Use vanilla's [`precondition` + `output`]
  only for the host-only page on a peer (`xrr_hosting`)", "Hosting page shows its 'not applicable'
  panel". Code: `xrr_hosting` has no precondition and no lock; a connected peer can edit and Apply all
  four rows. Harm looks small (`XrrNetManager::host_session_intended` needs
  `!m_link.is_peer_connected()`;
  `max_players`/port are read only when hosting), but **cannot tell whether dropped on purpose or
  never built — ask.**
- **ST14 UIOptions registries.** Doc §7 correction box: "`ui_options.UIOptions` is unaffected — it
  really does populate all six, which is why A's own bindings verified clean." Code: vanilla and
  G.A.M.M.A. UI `UIOptions:Reset_opt` empty six registries but only `Register_Track` fills one
  (`_Track`); `Register_Check/List/Input/Radio` pass the control only to `self:Register`. The engine
  doc already says this correctly. Doc wrong.
- **ST15 lock display.** Doc §7: "Until C's overlay lands the lock reflects only 'a session is active';
  C adds the authored-value display on top." Code: host values shown for four rows only (the
  overlay-backed ones); the other four show the peer's leftover local value under a "host-owned" note.
  Doc's plan half built. Code or design gap — ask whether those four should be pushed too.
- **ST16 `max_players` scope.** Doc §3: "read in exactly one place, the host's HELLO accept". Code:
  also `xrr_gear_reserve_floor` (`sync/xrr_possession.cpp`). Still host-only; doc incomplete.

## 6. In-game test status (verbatim-ish)

- Header: "first in-game run 2026-08-11 found two defects; one fixed in Lua, one needs a clean
  rebuild. rev 3, uncommitted. Gates G1–G9 still open."
- rev 2: "Verified by execution before the build (in-game gates G1–G9 remain open)": `check-cpp`,
  luajit parse, locale ids, stubbed harness of `on_xml_read`.
- §8: "Name with a space … Traced but untested in-game — gate G4."
- rev 3 D1: migration `cfg_save` wiped settings on first launch — fixed, "Verified by harness".
- rev 3 D2: host + peer crash on join from a stale incremental build — "NEEDS A CLEAN REBUILD"
  (no record that the rebuild was run and the join retested).
- README row: `implemented †`.
- Gates to ask about, one batch: G1 fresh install, G2 upgrade migration, G3 MCM absent, G4 name
  with spaces, G5 host auto-start from the cold menu, G6 mid-session rename persists, G7 peer lock
  (incl. the hosting-page expectation, ST13), G8 peer `user.ltx` has no changed `xrr_*` line after a
  session, G9 solo unchanged + keybind group present (and *more* GAMMA binds than before).
- Not in the doc: the five later settings (ST11) and the four overlay-backed session rows — **ask
  whether they were run on a peer** (shared question with the overlay ledger).

## 7. Drop list

- Status block; §2 motivation prose (one Decision line kept); §3 inventory table with old MCM ids and
  stale line anchors (`xrr_net_handshake.cpp:452`, `xrr_rpc_npc_hit.cpp:220,399,456`, …); §3.1 the
  old join-screen and HUD readers.
- §4.0 Q1 (old Lua chain), Q3 boot order (already in the engine doc), Q5 count; "What this deletes";
  the `x_ray.cpp`, `xrGame.cpp`, `XR_IOConsole.cpp` line numbers.
- §4.1 tree diagram (stale), "7th of 8" placement, string-key list (keep only the rule), the
  `on_xml_read` code block, "Which layer ships it" (already a CLAUDE.md rule).
- §5 the four player-name readers table (all deleted), `XRR_PLAYER_NAME_MAX`.
- §6 keybinds narrative beyond the one fact; §7 correction box (ST14); §8 risks restated elsewhere;
  §9 gates as a plan; §10 rev history, deviations 1–11 (2, 3, 5, 6 survive as facts above), the deploy
  hashes, the three environment items (peer-2, GAMMA rebuild, the stale `ui_keybinding.xml` copies and
  the five GAMMA mods it shadowed — that last is B's evidence, B ledger), D2's staleness rule (memory
  `build_stale_objs_on_layout_change.md` already holds it).

## 8. Code findings

(a) Wrong code comments:
- `xrr_settings.h` header: "Engine-owned store for xrRazom's player-facing options" — fine;
  `xrr_skip_mod_check` is console only but still user-facing. No change.
- `CC` near `CCC_RegisterCommands`: "the player-facing settings, edited through Options → xrRazom" —
  `xrr_skip_mod_check` in that block has no Options row. Minor inaccuracy.

(b) Suspected defects:
- ST15: locked `xrr_session` rows `friendly_fire`, `allow_peer_save_load`, `sync_teleport`,
  `teleport_radius` display the peer's local value as if host-owned. Cosmetic for the two
  host-evaluated ones; for `sync_teleport` / `teleport_radius` the displayed (frozen) peer value is
  the one actually used for that peer's teleport requests, so the lock both misleads and blocks the
  peer from changing a value that is effectively its own. Sure of the reads; whether it is a defect
  depends on intent.
- ST13: hosting page editable on a peer. Probably harmless; unsure whether intended.

## 9. Stale claims in other docs

- `docs/README.md` row: `implemented †` "Move xrRazom options from MCM to engine console variables
  and an Options page" — accurate; goes with the fold.
- `docs/guides/session_lifecycle.md` "Known gaps": "A locked difficulty check or list control still
  toggles visually on a peer" — checks are now disabled (`capture_checks` on `UIOptions`); lists and
  inputs still toggle. Guide stale on the check half.
