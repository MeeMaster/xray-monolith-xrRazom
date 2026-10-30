# Ledger: docs/designs/session/xrr_mcm_host_authority.md

Package S, target `docs/guides/session_lifecycle.md`, sections "The MCM overlay" and "The read-only
lock". Prefix `ST`, numbered after the umbrella ledger (ST1–ST3). `MS` = `sync/xrr_mcm_sync.cpp`;
C++ under `src/xrGame/xrRazom/`, bare `*.script` under `xrRazom/gamedata/scripts/`. MCM's own scripts
are in `3rd party mods/MCM/gamedata/scripts/`.

## 1. Verdict

**FOLD → `guides/session_lifecycle.md`** (README ⚠ `implemented`). Built and since extended: the overlay
now also carries vanilla `[options]` keys and xrRazom's own session rules under an `options/` prefix
(ST4), and the lock's checkbox gap the doc ships as known is closed (ST8). Fold the as-built version.
Nothing unbuilt remains as a design; G6/G8 never-run gates and the lists/inputs/radios lock gap go to
known gaps.

## 2. Facts to fold

### Host: what is authored (`xrr_mcm_authority.script`)
- `declare(prefix, "host"|"local")`; `resolve` picks the longest prefix matching whole path
  components; undeclared → local. **[in-guide: The MCM overlay]**
- Exported as `_G.XrrMcmDeclare`; a patch running before the module is referenced calls
  `xrr_mcm_authority.declare`, which loads it. **[missing]**
- Seed list is far wider than the doc's "DAO only": `drx_da`, `body_health_system`,
  `craft_from_stashes`, `customsquadsize`, `dit`, `dph_loot_cond`, `outfitdrop`, `fftd`,
  `extra_level_transitions`, `milpda/progressive`, `new_tasks_addon`, `pda_taskboard`,
  `perk_based_artefacts`, `item_artefact`, `exo`, `meat_spoiling`, `smooth_prog`, `skill_system`,
  `yasc`, `auto_looter/delete_*`, each with its `"local"` exclusions; `xrr_patch_zcp.script` declares
  `SMR` (+ two local keys) at its own load. **[missing]** — the guide should say where the list lives
  and the rule for adding a line, not copy it.
- Second "command wearing a checkbox": `extra_level_transitions/delete_level_transitions` is local for
  the same reason as `drx_da/delete_dynamic_anomalies`. **[in-guide: The MCM overlay]** names only the
  DAO one; fine.
- `collect` walks `ui_mcm.options` (building it with `ui_mcm.init_opt_base()` when empty), not the
  stored section, so a never-opened key still gets its default via `ui_mcm.get`; skips `key_bind` and
  any option with `cmd`; pushes through `push_authored` → `XrrMcm():AuthoritySetBool/Number/String`;
  sends `AuthorityRemove` for keys no longer authored; `AuthorityFlush`; logs
  `mcm authority: collected N keys (M skipped key_bind/cmd)`. **[missing]** (guide has the rule, not
  the walk or the log line).
- `may_push` = not a connected peer: **the host fills its map in solo too**, so it is ready before
  anyone joins. **[missing]**
- Runs from `apply()`, called by `xrr_callbacks.on_game_start` (so per level load); registers
  `mcm_option_change` (re-push intersect with `_authored`, one flush per Apply) and `actor_on_update`
  (late-declaration flush, 250 ms debounce). **[in-guide: The MCM overlay]** for the re-collect;
  the late-declaration path **[missing]**.

### C++ map and wire (`MS`, `XrrMcmSync` namespace)
- One `xr_map<path, McmValue>` (tag bool/number/string): host = its authored set, peer = the
  received overlay; namespace statics, not `XrrNetManager` members (ST5). **[in-guide: C++ and Lua]**
  ("the MCM overlay map … C++").
- Host setters `store` only on a real change (`unchanged`) and mark pending. **[in-guide: Traps]**
- `flush`: one `DELTA` for pending upserts and one `REMOVE` for pending removes, via
  `send_rpc_all_incl_joining`, only when host + session active; pending sets cleared either way
  ("a peer that joins later gets the map itself"). **[in-guide: Traps]** (incl_joining); the
  cleared-anyway rule **[missing]**.
- `send_snapshot` from `xrr_on_hello_received` right after `players.add_peer`/`peer_db().ensure`,
  before `OnPlayerConnected` (`net/xrr_net_handshake.cpp`), sent even when empty, via
  `XrrRpcDispatcher::send_reliable` to that connection. **[in-guide: Connect]**
- Wire: `u8 sub` (`XRR_MCM_SNAPSHOT/DELTA/REMOVE`, `net/xrr_net_rpc.h`), `u16 count`, entries =
  `str path, u8 tag, value` (bool / f64 / str); REMOVE carries paths only. Row
  `MCM_AUTHORITY, jf=1` in `net/xrr_msg_table.h`; dispatched in `net/xrr_rpc_world.cpp`. **[missing]**
  (guide names the message and join-flow flag only; wire shape is optional for the guide).
- Peer `XrrMcmSync::handle`: drops it on a host (logged); SNAPSHOT parses into a fresh map and swaps
  whole (a truncated snapshot leaves the old overlay); DELTA upserts (prefix apply on truncation);
  REMOVE erases; DELTA/REMOVE then `notify`. **[missing]**
- `notify` runs only with a level and `mgr->is_game_loaded()` (the join gate), and calls
  `_G.OnMcmAuthorityDelta(csv)` (`xrr_net_client.script`), which sends `mcm_option_change` (if
  `ui_mcm`) and `on_option_change` (if `level.present()`). Functors are not run. **[guide-wrong: Traps]**
  in wording only: guide says "once its world is loaded"; the gate is the join gate
  (`is_game_loaded`), deliberately, because a delta can land mid-Phase-A.
- `reset()` on a peer only, from `XrrNetManager::end_session` (`net/xrr_net_manager.cpp`), logs
  `mcm overlay: cleared (session end), N keys`; it fires no callback (ST7). **[missing]**
- Readers `overlay_tag/bool/number/string` coerce across tags (`overlay_string` of a number uses
  `%.14g`, Lua's own format). Lua: `XrrMcm():OverlayTag/Bool/Number/String`. **[missing]**; also in
  `guides/lua_api.md`.

### Peer: the store wrap (`modxml_xrr_mcm_authority.script` `install`)
- Installed in the module body at dxml gather; wraps the `axr_main.config` **instance**'s `r_value` /
  `w_value` (instance fields shadow the class; the class would hit every ini), above `ini_file_ex`'s
  per-instance read cache, so a host value never reaches cache or file. **[in-guide: The MCM overlay]**
- `overlay_key`: section `mcm` → key as is; **section `options` → `"options/" .. key`, only while
  connected**; anything else passes. **[missing]** — this is the biggest omission (ST4).
- `authored(k)` answers only while `XrrNet():IsConnected()` (the host's own map is never read through
  the wrap) and `OverlayTag(k) >= 0`. Read coerces by `typ` (1 bool, 2 number, else string); logs
  `mcm overlay: <key> → host` once per key per VM. A write to an authored key is dropped and logged
  `mcm overlay: write to host-owned <key> dropped`. **[in-guide: The MCM overlay]** for the behaviour;
  the two log lines **[missing]** from "Log lines that prove it".

### The `options/` channel (`xrr_travel_settings_authority.script`) — all **[missing]**
- Host pushes vanilla `ui_options` keys `gameplay/fast_travel/{state,on_combat,on_overweight,
  on_damage,on_emission,long_names,visit_message,time}` and `gameplay/backpack_travel/{…,time}` via
  `push_authored(ui_options.get, path, "options/" .. path)`.
- `push_session_rules` pushes xrRazom's own `options/xrrazom/xrr_session/{gather_radius,
  party_fast_travel,rescue,rescue_medkit}` from the cvars (`ui_options.get` can't reach the appended
  xrRazom page, because `init_opt_coder` is not re-run for it).
- Host re-collects on every `on_option_change` (it carries no changed set), debounced 250 ms on
  `actor_on_update`; C++ drops unchanged values.
- Peer reads: through the store wrap for the vanilla travel keys; directly through
  `XrrMcmSync::overlay_*` / `XrrMcm():Overlay*` with cvar fallback for the four session rules
  (`session_rule`, `sync/xrr_wounded.cpp`; `xrr_group_action.script` `gather_radius`,
  `party_fast_travel`).
- Lock: `should_lock` true on a connected peer for panels `fast_travel` / `backpack_travel`, note
  `ui_xrr_travel_host_owned`.
- `apply()` runs from `xrr_callbacks.on_game_start` right after `xrr_mcm_authority.apply()` ("Must
  run after xrr_mcm_authority installs").
- So the guide's "Keybinds and options that run a console command are never authored" holds for the
  MCM walk only: xrRazom's own cvar-backed session rules are authored, by explicit push, and the peer
  never writes them to its cvar. The guide sentence needs that qualifier.

### Peer UI lock (`xrr_ui_option_lock.script`)
- `install(ui_module, class_name, should_lock, note_key)` wraps `Reset_opt`; on a locked render:
  strip `presets`, insert a `desc` note at `gr[1]`, call the original under `pcall`, remove the note,
  restore presets, then `lock_panel_controls`. **[in-guide: The read-only lock]**
- `capture_checks` (once per class) wraps `Register_Check` and shadows `self.Register` for that call to
  store the checkbox as `_Check["<path>/<opt>"]`. **[in-guide: The read-only lock]**, but the guide
  says this is about MCM; it is installed on both `UIOptions` and `UI_MCM` (vanilla
  `UIOptions:Register_Check` keeps no handle either).
- Lists, inputs and radios are never put in any registry (neither vanilla `ui_options.script` nor
  G.A.M.M.A. UI's copy nor MCM fills `_List/_Input/_Radio`; only `_Track` is filled), and nothing
  captures them, so they stay enabled on a locked panel. **[guide-wrong: The read-only lock]** —
  step 3 "disables every control in the panel's registries … so Apply and Default do nothing" reads
  as "every control"; true for tracks and checks only. Values stay correct where a gate sits behind
  the control: the `w_value` gate (MCM and `options/` authored keys), the difficulty setters.
- MCM binding: `xrr_mcm_authority` `should_lock` = connected peer and any `path/<id>` in
  `curr_tree.gr` has `OverlayTag >= 0` (panel granularity: a mixed panel over-locks its local
  keys' controls; their values stay the peer's). Note `ui_xrr_mcm_host_owned`. **[missing]**
- Four installs chain on `UIOptions` (session page, difficulty, travel) and one on `UI_MCM`;
  "Chaining several installs is safe only while the panels they claim are disjoint" (`install`
  comment). **[missing]** — worth one line.
- Host values display for free on a locked MCM panel: `Reset_opt` renders through `ui_mcm.get` →
  `r_value` → the wrap. **[missing]**

## 3. Decisions worth keeping (check: guide has none of these as decisions)

- **Wrap the store instance, not `ui_mcm.get`/`set`.** `On_Accept` writes `w_value` directly,
  `dph_mcm_save_storage` and third-party mods read `r_value` directly, and `ini_file_ex`'s read cache
  sits under all of them; one instance wrap covers every reader and writer, needs nothing from MCM
  (works with MCM absent), and makes "never written to the peer's store" hold by construction.
  Swapping the store object was rejected (fights every `save()`, keeps the cache).
- **The peer needs no list:** the keys in the received map are its authored set. Mod-set drift
  (a key on one side only) is therefore harmless.
- **Snapshot at HELLO accept, before `OnPlayerConnected`/`SHOW_START`, into C++**, not a Phase-A
  `JOIN_*` message: Phase A lands after the peer's world exists, too late for mods that read at module
  load. `PEER_VAR` was rejected (wrong direction, host-persisted).
- **Full string paths on the wire, three value tags** (no interning: a realistic set is ~1 KB).
- **Delta apply fires the change callbacks, never the functors** (arrival is not an Apply). A mod whose
  effect lives only in its functor keeps its local behaviour until it next re-reads — accepted class.
- **Lock granularity is the panel**; per-control locking was deferred until a mod needs it.
- **Never author `key_bind` or `cmd`-backed MCM options** (per-machine; a store overlay would split a
  `cmd` option from the cvar the engine reads, and writing the cvar persists via `cfg_save`).

## 4. Open items / known gaps

| Item | Code confirms open? | In-game status claimed | Home |
|---|---|---|---|
| Lists / inputs / radios stay clickable on a locked panel (MCM, difficulty, travel) | yes, `lock_panel_controls` only reaches `_Track` + captured `_Check` | checkbox half measured 2026-08-12 (since fixed by `capture_checks`) | guide known gaps (generalise the existing difficulty bullet) |
| Functor-only mods keep local behaviour after a delta | yes, `OnMcmAuthorityDelta` fires callbacks only | — | guide known gaps (accepted) |
| A mod with its own `ini_file_ex("axr_options.ltx")` bypasses the wrap | yes (instance wrap) | no known case | guide known gaps |
| Session end fires no re-read callback | yes (`XrrMcmSync::reset`) | G5 "teardown clean" | probably harmless (peer returns to menu, game VM dies); see ST7 |
| `Callback_BtnAll` / Default can leave a cosmetic "pending changes" count on a locked panel | not re-checked | — | drop or known gap (cosmetic) |
| Gates G1 behavioural half, G3, G6, G8 | — | unproven / untested | memory or guide † |

## 5. Contradictions

- **ST4 overlay scope.** Doc §4: wrap "filtered to section `"mcm"`", "`s == "mcm"` as its first test".
  Code: `overlay_key` also maps section `options` to `options/<k>` while connected
  (`modxml_xrr_mcm_authority.script`), used by `xrr_travel_settings_authority.script`
  (bc7bee58a, a62958b4f) and the rescue rules (bdd6afd3e). Extension, doc stale.
- **ST5 ownership and Lua surface.** Doc §4.1/§5: map "`XrrNetManager`-owned"; setters
  `XrrNet():McmAuthoritySet{Bool,Number,String}`; accessors `McmOverlayGet(path)`, `McmOverlayHas`.
  Code: `XrrMcmSync` namespace statics (`MS`); facade `XrrMcm()` with `AuthoritySet*`,
  `AuthorityRemove`, `AuthorityFlush`, `OverlayTag/Bool/Number/String` (`net/xrr_net_script.cpp`).
  `guides/lua_api.md` already records the rename (`Mcm` prefix dropped). Doc stale.
- **ST6 delta callback gate.** Doc §4.2/§8: callbacks fire when `level.present()` is true mid-session.
  Code: `notify` requires `g_pGameLevel` and `is_game_loaded()`; `OnMcmAuthorityDelta` adds
  `level.present()` only for `on_option_change`. Doc stale (the stricter gate is the fix for a
  mid-Phase-A delta).
- **ST7 teardown and rejoin.** Doc §4.2: at session end "if a VM is live, fire `mcm_option_change`
  over the formerly-authored set"; "Same-level rejoin: disconnect clears the map, the rejoin HELLO
  re-delivers it". Code: `reset()` clears silently; a fresh rejoin keeps the GNS link (no
  `end_session`, no new HELLO, guide "Moving the party"), so the map simply survives. The
  missing callback: cannot tell whether intended — after session end the peer returns to the menu
  (`OnSessionLost`), so in-game caches die with the VM; probably harmless. Ask only if it matters.
- **ST8 lock checkbox gap.** Doc §6 ⚠ "KNOWN GAP … only trackbars actually grey … checkboxes stay
  clickable", G9 "PARTIAL FAIL, shipped". Code: `capture_checks` implements exactly the fix the doc
  sketches (shadow `self.Register` around `Register_Check`), so checkboxes are disabled. Lists, inputs,
  radios remain uncovered. Doc stale; the gap is half closed.
- **ST9 seed list.** Doc §3: "Seed: DAO … The exact DAO exclusion list is implementation-time work."
  Code: ~20 mod prefixes in the seed plus `SMR` from `xrr_patch_zcp`. Growth, not a regression; and
  the doc's `smr_*` naming is wrong — the declared tree id is `SMR`.
- **ST10 dispatch site.** Doc §5: readers in `dispatch_one` (`xrr_net_rpc.cpp`). Code: the
  `MCM_AUTHORITY` case is in `net/xrr_rpc_world.cpp`. Trivial; anchor the guide there.

## 6. In-game test status (verbatim-ish)

- Header: "designed 2026-08-11, rev 1 — nothing implemented." (stale; README ⚠ `implemented`).
- §6 ⚠: "KNOWN GAP, measured 2026-08-12, shipped deliberately … only trackbars actually grey."
- §9 G9: "RUN 2026-08-12: PARTIAL FAIL, shipped as a known gap." — **ask: has the lock been re-run
  since `capture_checks` (checkboxes greyed on an MCM panel)?**
- §10 2026-08-12: "implemented and first GAMMA run. Mechanism passes end to end." Snapshot at menu
  before `LOAD_LEVEL`, 22 substitutions before first update, a real `On_Accept` write dropped, delta
  round trip 13 ms, DAO re-ran its registration (G4 behavioural), "Teardown clean" (G5).
- §10: "G1's behavioural half and G3 remain unproven and unprovable on this rig" (hardlinked peer had
  identical DAO values).
- §10: "G6 and G8 untested." (G6 MCM absent; G8 late declaration → DELTA/REMOVE.)
- G2 (negative control) and G7 (exclusion hook) — no result recorded (22 keys collected with the three
  local DAO keys absent covers G7's host half).
- Not in any doc: the `options/` channel (fast/backpack travel settings, gather radius, party fast
  travel, rescue rules — bc7bee58a, a62958b4f, bdd6afd3e). **Ask whether those were run on a peer.**

## 7. Drop list

- Status block, §1 goal prose, §2 MCM 1.7.1 line-anchor table (`ui_mcm.script:704/758/2393/196/…`),
  the "Defeated" bullets beyond the one Decision above.
- §3.1 mod survey (counts kept only in the umbrella Decision); "player-avatar feel mods stay local"
  (true, but not code — could be one Decision line if the guide wants it).
- §4.1 pseudo-code, §4.2 ordering narrative (guide's step list already has it), §4.3 restated in known
  gaps.
- §5 slot number 0xB4, proto 76 / no bump, `netproto-reviewer` note, sizing arithmetic.
- §7 invariants-to-prove and §9 gates as a plan (unrun ones in §6 above); §10 status log, the
  millisecond timeline, "six deviations … in the memory topic file" (no such memory note exists now).

## 8. Code findings

(a) Wrong code comments:
- `xrr_mcm_authority.script`, header: "Host half of host-authored MCM config" — the module also owns
  the peer `UI_MCM` lock (`should_lock`, `apply`). Minor; arguably fine.
- `modxml_xrr_mcm_authority.script`, header: "while connected, reads of host-authored keys answer
  with the host's values" — accurate, but "MCM overlay" no longer covers only MCM (`[options]` too).
  Minor.

(b) Suspected defects:
- Lists / inputs / radios are never disabled by `xrr_ui_option_lock` (any locked panel). Values are
  protected only where a store or setter gate exists; a locked `UIOptions` list whose key is neither
  authored nor setter-gated would apply locally. Sure of the mechanism; no concrete unprotected row
  found in the panels currently locked.
- `XrrMcmSync::flush` writes `u16(s_pending_upsert.size())` as the count but skips any path missing
  from `s_map`; a path can't be in `s_pending_upsert` without being in `s_map` (`remove` erases from
  both), so no mismatch today. Not a defect; noted because the count and the loop are decoupled.

## 9. Stale claims in other docs

- `docs/README.md` row: "Host authors peer MCM values through a store-instance overlay and a
  MCM_AUTHORITY message" — incomplete (also `[options]`), disappears with the fold.
- `docs/designs/features/xrr_rescue_options.md` and `xrr_proximity_voice_chat.md` cite
  `push_session_rules` — consistent with the code (the latter is a proposed design).
