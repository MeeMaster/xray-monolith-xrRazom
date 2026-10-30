# Phase-4 review: package S (session lifecycle)

Reviewer: independent, code-reading pass. Inputs: `git diff` of `docs/guides/session_lifecycle.md`,
`docs/engine/threads-timing.md`, `docs/engine/ui-dxml-fonts.md`; the S ledgers; the code. No file was
edited. Severities: **wrong** / **misleading** / **missing** / **style** / **cut-candidate**.

## ML12 trace: `replay_deferred_load_level` keeps only the newest held `LOAD_LEVEL`

**Verdict: real gap, narrow.** Reachable only through a chain of three code behaviours; never seen
in-game. Same timing family as the open "PS (DETACH flush)" row. Belongs in
`code_issues_to_revalidate.md`, not in the guide as fact.

Code facts, in order:

1. **A DETACH is deferred only if it reaches a peer with `boot_in_flight` set.** `dispatch_typed`
   (`net/xrr_net_rpc.cpp`) defers a `LOAD_LEVEL` (and a `WORLD_CREATE` / `WORLD_ROWS` / actor-state
   message behind one) while `xrr_world_entry().boot_in_flight()`. The host sends a DETACH only after
   `xrr_block_host_save_load` passes, i.e. every character peer `is_live` (`xrr_level_any_peer_in_flight`,
   `net/xrr_net_level_change.cpp`). `boot_in_flight` is cleared in `XrrNetManager::set_game_loaded(true)`
   before PEER_LIVE can be sent. So the barrier alone would make a deferred DETACH impossible.
2. **The barrier leaks: PEER_LIVE goes out in the same tick a replayed `LOAD_LEVEL` starts a new boot.**
   `XrrNetManager::update` runs, inside one `if (game_live)` block, `replay_deferred_load_level` and then
   `send_peer_live_if_settled`. The latter checks only `m_is_host || m_live_sent || !is_session_active()`
   and "restore pending && actor alive"; `handle_load_level` has just run `reset_level_state()` (which
   clears `m_pending_restore`) and `set_game_loaded(false)`, and the actor object still exists until the
   ChangeLevel / `disconnect` lands. So the host gets PEER_LIVE, `mark_live`s the peer, and its barrier
   opens while the peer is in a ChangeLevel or fresh-rejoin boot. `handle_load_level`'s own warning ("the
   host let a transition through before PEER_LIVE") shows the authors expected the barrier to cover this.
   The first deferral in a chain needs no barrier: a `handle_client_ready` wrong-level redirect is not
   gated on liveness, and it arrives mid-boot by construction (the `CLIENT_READY` is sent at actor
   `net_Spawn`).
3. **What the newer TRANSITION carries.** `on_host_level_change` sends cross-level moves with
   `with_seed=false, pd=nullptr`; `handle_client_ready`'s redirect is the same shape. So its stream is
   `LOAD_LEVEL`, `WORLD_CREATE` (lease, clock, faction, health, `u32 len 0` m_data, **no gear block**),
   the actor snapshot (host essentials + a `RESTORE` the peer only uses as a baseline, because
   `handle_load_level`'s ChangeLevel branch sets `set_own_pstor_kept(true)`). No cut.
4. **Two outcomes when a DETACH is overtaken:**
   - (a) **Dropped by `replay_deferred_load_level`** (both held during a non-building ChangeLevel boot;
     `xrr_await_world_cut` returns `PROCEED` for `builds == false` even with a deferred `LOAD_LEVEL`).
     The replay drops the DETACH and its `WORLD_CREATE` + snapshot (the flush from
     `xrr_level_flush_save_load_notify`), then runs the TRANSITION: `was_in_game`, not same level, not
     `is_save_load` → local `lua_change_level` from the **pre-load world**. The peer keeps the
     discarded timeline's a-life registry, inventory (ids minted in the old world, which is exactly why
     a save load always rebuilds), pstor and m_data; the host's PeerDb is the loaded sidecar. Its next
     pstor `DELTA` / m_data sweep then overwrites the loaded PeerDb record with old-timeline state.
     Concrete chain: building boot lands on `fake_start` → redirect T1 deferred → world-live replays T1
     (ChangeLevel) + premature PEER_LIVE → host quickloads → DETACH deferred into that ChangeLevel boot →
     its `CLIENT_READY` reports the pre-load level ≠ host's loaded level → redirect T2 deferred behind the
     DETACH → replay picks T2.
   - (b) **Superseded out of a building boot** (DETACH boot, newer cross-level TRANSITION arrives after
     a premature PEER_LIVE lets the host transition): `boot_abort_superseded`
     (`net/xrr_net_level_change.cpp`) requeues the TRANSITION; at the menu `handle_load_level` takes the
     pre-game branch (`peer_arm_expected()`), no cut arrives, `xrr_await_world_cut` →
     `boot_abort_no_cut` → `ui_xrr_session_lost_during_load`. Session lost, not wrong world. A same-level
     TRANSITION carries seed + `pd` and heals.

Fix direction (not for this pass): gate `send_peer_live_if_settled` on `m_game_loaded &&
!boot_in_flight()`, and/or make `replay_deferred_load_level` prefer a held DETACH over a later
cross-level TRANSITION (or treat a TRANSITION behind a DETACH as needing a rebuild).

## Findings: Roles, The main menu, Connect, rename

Checked against `xrr_menu.script` (whole file), `xrr_on_hello_received` / `xrr_log_config_manifest_diff` /
`xrr_local_spawn_fingerprint` (`net/xrr_net_handshake.cpp`), `CInifile::record_loaded_file` / `Load` /
`loadFile` (`src/xrCore/Xr_ini.cpp`), `xrr_settings_on_player_name_changed` (`core/xrr_settings.cpp`),
`host_apply_name_change` / `validate_name_collision` / `sanitize_player_name` /
`xrr_handle_player_name_change` (`sync/xrr_rename_sync.cpp`). The check table's order, reason tokens
and the inline/repeated-HELLO behaviour match the code exactly; the rename flow matches.

- **R1 — style.** *The main menu*, "`Update` drives the rest from polls": the bullets list the
  auto-rejoin poll last; the code runs it first (`cls.Update`, `xrr_menu.script`). Harmless as an
  unordered list; say "in this order" only if it is reordered.
- **R2 — style.** *Connect*, step 3, "Every reject but the repeated-`HELLO` case also queues a host
  join notice": also true of no notice for an empty or malformed `HELLO` (`bad hello`, closed without
  `queue_join_notice`). Either add "and a malformed one" or leave; the table row already covers the
  repeated case.

## Findings: Join

Checked against `OnPlayerConnected` / `has_peer_file` / `deferred_tip` (`xrr_net_server.script`),
`lua_players_send_load_level` (`net/xrr_net_script.cpp`), `handle_show_start`,
`handle_peer_character_select`, `fire_peer_new_character`, `handle_world_create`, `handle_load_level`,
`handle_client_ready`, `xrr_dispatch_join_msg`, `XrrWorldEntry::reset` / `arm_await_bundle`
(`net/xrr_rpc_join.cpp`), `xrr_level_send_load_level` / `xrr_level_send_world_create` /
`on_local_actor_net_spawned` (`net/xrr_net_send_level.cpp`), `xrr_send_actor_snapshot`
(`sync/xrr_join_sync.cpp`), `dispatch_typed` / `is_actor_state_msg` (`net/xrr_net_rpc.cpp`),
`xrr_await_world_cut` / `xrr_boot_hold` / `boot_abort_*` / `xrr_seed_join_health` /
`xrr_inject_peer_gear` (`net/xrr_net_level_change.cpp`), `CLevel::xrr_net_start_await_cut` /
`xrr_net_start_hold` (`Level_start.cpp`), `XrrNetManager::set_game_loaded` / `update` /
`tick_peer_world_entry` / `check_coop_boot_landing` / `replay_deferred_load_level`
(`net/xrr_net_manager.cpp`), `XrrWorldEntry` (`net/xrr_world_entry.h`), `XrrPendingRestore`
(`player/xrr_pending_restore.cpp`), `net/xrr_msg_table.h` rows. Stream order, the 0x10000 synthetic
keys, health-as-stored + 0.01 seed + world-live kill, the two await flags, the 120 s ceiling, the
discarded stray `WORLD_CREATE`, the superseded-boot abort and the quickslot skip all match.

- **R3 — misleading.** *Known player or new character*, "Host: `OnPlayerConnected` … routes by PeerDb":
  true only while the host is in a level (`level.present() and level.name() ~= "fake_start" and
  db.actor`); otherwise the connected peer gets neither `LOAD_LEVEL` nor `SHOW_START` from this call.
  The notice table says "(host in a level)" but the routing paragraph does not. Proposed: "…routes by
  PeerDb, when the host is in a level (not `fake_start`):".
- **R4 — misleading.** *Join* boot-hold bullet, "A building boot overtaken by a newer `LOAD_LEVEL`
  aborts (`boot_abort_superseded`)": the check runs only in `xrr_await_world_cut`, i.e. before the
  server exists, and only for a boot that builds from a cut (`peer_rows_expected()`). A ChangeLevel
  boot is never superseded (it proceeds and the newer one replays from world-live), and a building
  boot past the cut await is not either. Proposed: "A boot that builds from a cut and finds a newer
  `LOAD_LEVEL` while it awaits the cut aborts (`boot_abort_superseded`, from `xrr_await_world_cut`): …
  A ChangeLevel boot proceeds, and the newer move replays once its world is live." (Also relevant to
  the ML12 trace.)
- **R5 — misleading.** *Moving the party*, "Every `LOAD_LEVEL` receipt, of any kind, first flushes the
  peer's pstor and m_data to the host and disarms both (`xrr_dispatch_join_msg`)", and the same phrase in
  *The peer's own pstor* ("and at every `LOAD_LEVEL` receipt"): the flush
  (`xrr_peer_pstor_on_level_change`) runs when the message *dispatches*. One deferred by `dispatch_typed`
  mid-boot flushes only at its replay; one dropped by `replay_deferred_load_level` or requeued past by
  `boot_abort_superseded` never flushes. Proposed: "Every dispatched `LOAD_LEVEL` …"; the deferral
  nuance can stay implicit.
- **R6 — missing (code finding, not guide text).** `XrrNetManager::send_peer_live_if_settled` runs in
  the same `game_live` block right after `replay_deferred_load_level`, with no `m_game_loaded` /
  `boot_in_flight` check, so a replayed `LOAD_LEVEL` is followed by a PEER_LIVE for a world the peer is
  leaving. That opens the host's loading-peer barrier mid-boot (see the ML12 trace). → 
  `code_issues_to_revalidate.md`. The guide's "Nothing moves while a peer is still loading" is the
  intent; do not add the defect to the guide body beyond a Known-gaps line if the user wants one.
- **R7 — cut-candidate.** *One ordered stream* item 4 ends with the `NPC_INFO_PORTION`-is-`jf=0` note,
  and *Peer: actor-scoped state waits* restates "So actor state rides the snapshot. The join bulk
  follows `CLIENT_READY`, too late for the first update"; the same rule is in *Cross-module invariants*
  ("Actor state rides the snapshot, never the join bulk") and *Decisions* ("Actor state rides the
  world-create stream, not Phase A"). Keep the Decision (it has the why) and the invariant bullet; cut
  the two sentences from the Join paragraph.
- **R8 — cut-candidate.** The superseded-boot case is described twice: boot-hold bullet ("A building
  boot overtaken …") and actor-state-hold lifetime bullet ("…and so does a superseded boot"), plus the
  deferred-queue bullet. Fine as cross-reference, but the deferred-`LOAD_LEVEL` bullet ("`replay_deferred_load_level`
  … later runs only the newest held `LOAD_LEVEL`") belongs with the superseded-boot bullet, not inside
  the actor-state-hold list. Merge into one "A move that arrives mid-boot" paragraph.

## Findings: The load-screen hold, Join notices, Ids

Checked against `xrr_should_hold_load` (`mirror/xrr_mirror_registry.cpp`), `CGamePersistent::game_loaded`
(`GamePersistent.cpp`), `XrrNetManager::shroud_reconcile` / `shroud_release`, `xrr_intercept_level_change`,
`handle_load_level` (arming per branch), `deferred_tip` / `OnClientReady`, `queue_join_notice` /
`fire_pending_join_notices`. Arming per branch, the clears, the shroud and the changer drop match.

- **R9 — wrong.** *Join notices* table, row "Waiting | a [loading-peer refusal]", and *Who starts a
  transition*, "Each refusal also queues a 'waiting' join notice": only two of the three gates queue
  it. `xrr_level_change_refused` and `xrr_block_host_save_load` (`net/xrr_net_level_change.cpp`) call
  `queue_join_notice(…, "waiting", …)`; `xrr_level_handle_peer_request` only sends the requester
  `PEER_SCREEN_MSG` kind 2 and returns. Proposed: "A refused host transition or save load also queues a
  'waiting' [join notice](#join-notices) on the host; a refused peer request answers only the
  requester." Table row: "Waiting | a refused host transition or save load ([the barrier](#who-starts-a-transition))".
- **R30 — wrong (in-game unverified).** *Join notices* table, row "Joined (first ready of the session
  only) | `OnClientReady`": the dedup is `local player_ready = {}` in `xrr_net_server.script`, and every
  host world entry (level change, save load) builds a new Lua VM
  ([lua-script-env.md](../engine/lua-script-env.md#the-script-vm-and-its-lifetime)), so the table is
  empty again at each post-transition `CLIENT_READY` and `ui_xrr_join_joined` repeats after every host
  transition and save load. `handle_client_ready`'s comment "Lua's player_ready survives ChangeLevel"
  (`net/xrr_rpc_join.cpp`) is wrong for the same reason → fix the comment with the package, and ask the
  user whether the repeat tip is seen. Proposed row: "Joined (first ready per host world) | `OnClientReady`".

## Findings: Moving the party

Checked against `handle_load_level`, `lua_change_level` (`net/xrr_rpc_join.cpp`), `on_host_level_change`,
`xrr_level_change_refused`, `xrr_block_host_save_load`, `xrr_level_handle_peer_request`,
`xrr_level_any_peer_in_flight`, `xrr_level_on_host_save_load`, `xrr_level_on_alife_load`,
`xrr_level_flush_save_load_notify`, `XrrHostTransition::begin` (`net/xrr_net_level_change.cpp`),
`CALifeUpdateManager::change_level` (`alife_update_manager.cpp`), the `M_LOAD_GAME` / `M_RELOAD_GAME`
branch (`Level_network_messages.cpp`), `xrr_on_alife_load` (`mirror/xrr_mirror_registry.cpp`),
`handle_peer_load_last_save_request` (`net/xrr_net_rpc.cpp`), `xrr_arm_host_menu_block` /
`xrr_host_menu_blocked` (`net/xrr_net_manager.cpp`), `xrr_clear_host_menu_block`'s call in
`CGamePersistent::game_loaded`, `OnPeerProgressRestore` (`xrr_net_client.script`),
`OnTransitionPending` / `OnTransitionCancel` (`xrr_patch_common.script`), `xrr_patch_routes.script`. The
three branches, the refused-ChangeLevel rollback, the redirect (≤3, character only, reset on a match),
the save-load steps 1–5, the no-peers PeerDb reload and the 30 s menu block all match.

- **R10 — style.** *Who starts a transition*, "`xrr_level_change_refused()`, the first check in
  `CALifeUpdateManager::change_level`": it follows the `m_changing_level` re-entry guard. Proposed:
  "checked in `CALifeUpdateManager::change_level` before the Lua before-change hook".
- **R11 — style.** *The host's save load* step 3, "else at the host's": it is the host's *saved*
  position (`CSavedGameWrapper::actor_position`), not the live host actor. Proposed "else at the save's
  actor position".

## Findings: Saves

Checked against `CCC_ALifeSave::Execute`, `CCC_ALifeLoadFrom`, `CCC_LoadLastSave` (`console_commands.cpp`),
`check_peer_save_load_allowed` / `handle_peer_quicksave_request` (`net/xrr_net_rpc.cpp`),
`XrrNetManager::check_peer_save_load_cooldown` (`PEER_SAVE_LOAD_COOLDOWN_MS`), `OnPeerQuicksaveRequest`
(`xrr_net_server.script`), the `on_before_load_input` handler (`xrr_callbacks.script`), `xrr_on_alife_save`,
`XrrPeerDb::save` (`player/xrr_peer_db.cpp`), `XrrLink::close_session` (`net/xrr_link.cpp`),
`CSE_ALifeCreatureActor::can_save` (`xrServer_Objects_ALife_Monsters.h`). Cooldown, the refusal event,
the sidecar's character-only rows, the 0.01 floor and the same-name delete match.

- **R12 — misleading.** *Saves*, "Any `save` on a peer (F5, F6, a mod's `exec_console_cmd("save …")`)
  reaches `CCC_ALifeSave::Execute` only once the peer's own `on_before_save_input` chain has let it
  through": the chain is fired by the Lua callers — `level_input` (F5) and `ui_main_menu`'s save
  dialog (`SendScriptCallback("on_before_save_input", …)`), not by `CCC_ALifeSave`. A mod's direct
  `exec_console_cmd("save …")` reaches `CCC_ALifeSave::Execute` with no chain run on the peer. The
  ledger (`xrr_coop_save_gate.md`, line "Peer `save` (any caller …)") carries the same wording, so this
  is the pilot's failure mode again. Proposed: "A peer's F5 or save-dialog save runs the peer's own
  `on_before_save_input` chain first (`level_input`, `ui_main_menu`). Whatever reaches
  `CCC_ALifeSave::Execute` (`console_commands.cpp`) on a peer — those, F6, or a mod's
  `exec_console_cmd("save …")`, which runs no chain — sends `PEER_QUICKSAVE_REQUEST` and returns."
  (A dead peer's save stops at vanilla's dead-actor check above the peer branch.)
- **R13 — missing.** *Known gaps*, "Host-side save and load denials are silent on the peer":
  `OnPeerQuicksaveRequest` also returns without any refusal event when the host's actor is dead (`not
  (db.actor and db.actor:alive())`). Add "or while the host is dead".
- **R14 — style.** *Saves*, "`load_last_save` (`CCC_LoadLastSave`) send[s] the same": only without an
  argument; with one it only stores `g_last_saved_game`, as vanilla. Optional "(argument-less)".

## Findings: Host-authored rules

Checked against `CCC_RegisterCommands` (21 rows: name + 15 `CCC_XrrMask` + 5 `CCC_Integer`; `xrr_max_players`
1–4), `modxml_xrr_options.script` (whole file), `xrr_ui_option_lock.script` (whole file),
`xrr_mcm_authority.script`, `xrr_travel_settings_authority.script`, `xrr_group_action.script`
`party_fast_travel` / `gather_radius`, `session_rule` (`sync/xrr_wounded.cpp`), `xrr_handle_peer_actor_hit`
/ `xrr_relay_npc_hit_to_peer` (`net/xrr_rpc_npc_hit.cpp`), `XrrMcmSync` (`sync/xrr_mcm_sync.cpp`; dispatched
in `net/xrr_rpc_world.cpp`), `send_snapshot` before `OnPlayerConnected` (`xrr_on_hello_received`). The page
classes, the overlay paths, the lock mechanics, the migration and the delta/snapshot rules match.

- **R15 — misleading.** *The MCM overlay* step 4, "`XrrMcmSync::reset` clears the map silently at
  `end_session`": it logs `mcm overlay: cleared (session end), N keys`, which the guide's own log table
  lists. "Silently" means "fires no change callbacks". Proposed: "…clears the map at `end_session`
  without firing change callbacks."

## Findings: Actor pstor and m_data

Checked against `is_essential` / `ensure_ready` / `TASK_KEY_SUFFIXES` / `ESSENTIAL_LITERALS` (six) /
`ESSENTIAL_FAMILIES` (`sync/xrr_pstor_essentials.*`), `XrrJoinSync::actor_pstor` (`sync/xrr_join_sync.cpp`),
`write_task_pstor_family` (`net/xrr_rpc_pda.cpp`), `xrr_peer_pstor_on_level_change` / `apply_own_overlay` /
caps (`sync/xrr_peer_pstor.*`), `XrrPeerPstorSub` (0x00/0x01/0x02/0x04; 0x03 unused), the whole sweep /
arm / apply / host-store path in `sync/xrr_peer_mdata.cpp` (`MDATA_VALUE_DEPTH = 7`, 32 KB value cap, the
empty-manifest refusal, the sub-filter skip, the orphan delete, the over-cap log-once), the Lua decoder's
`MAX_DEPTH = 8`, `pstor_strip_key` (`sync/xrr_pstor_serialize.cpp`), `pstor_write_mdata_value`'s luabind
class-name test, `xrr_patch_common.script`'s arena bridge. No wrong mechanism found.

- **R16 — cut-candidate.** The "never list a key another channel replicates" rule appears three times:
  *The peer's m_data* ("Never list a key that another channel replicates … sleep and drink …"), the
  Decision "Never list a key in the manifest that another channel replicates live", and the trap
  paragraph on `tb_relations` overlaps the Decision's world-table list. Keep the Decision with the full
  exclusion list; in the section keep one sentence + the `sleep`/`drink` example.
- **R17 — cut-candidate.** CTime / encoder facts: "Values are encoded in C++" paragraph, the closing
  "Nested Lua tables cross the wire through `pstor_write_value` …" paragraph, and the Decision "CTime is
  matched by luabind class name". Fold the closing paragraph's "reuse it rather than writing a new table
  encoder" into "Values are encoded in C++" and drop the rest of it.
- **R18 — style.** *Actor pstor and m_data* last line: "`docs/gamma/PEER_PERSISTENCE.md` predates this
  model" — exists (`docs/gamma/PEER_PERSISTENCE.md`), but it is cited as a bare path rather than a link;
  make it a link like the guide's other cross-references.

## Findings: engine-doc edits

`threads-timing.md` (the level loader): checked `shroud_reconcile` / `shroud_release` (incl. the
"session teardown" call in `XrrNetManager::reset_session_flags`), `xrr_should_hold_load`'s ready branch,
`IR_Capture()` in `ui/UIGameTutorial.cpp`, `set_master_volume(1.f)` in `src/xrEngine/device.cpp`,
`CActorCondition::GodMode` (`AF_GODMODE | AF_GODMODE_RT`), `show_indicators` (`level_script.cpp`). All
correct.

`ui-dxml-fonts.md` (new *The main menu* section and options-store additions): checked
`CUIMMShniaga::InitShniaga` list names, `SetButtonDisabled` export (`ui/UIWindow_script.cpp`) and the
greyed-click swallow (`ui/UIMMShniaga.cpp`), `CMainMenu::Activate` / `OnFrame` (`MainMenu.cpp`),
`modxml_xrr_main_menu.script`'s gate on `xrr_player_name`, vanilla `ini_file_ex` cache key
(`self.cache[s.."&"..k]`), `options_builder` `slide_modded_exes_` / `_modded_exes`, vanilla
`Callback_Input` (`v.val == 2`), `remove_spaces` (`src/xrEngine/line_edit_control.cpp`).

- **R19 — wrong.** *The main menu*, "`CUIMessageBoxEx::SendMessage` (`ui/UIMessageBoxEx.cpp`) hides the
  box before the Lua callback on CANCEL, QUIT_WIN and QUIT_GAME": the code hides it on all six button
  messages — OK, YES, NO, CANCEL, QUIT_WIN, QUIT_GAME — and then forwards to the message target (the
  menu's registered callbacks). The ledger (`xrr_main_menu_patch_not_replace.md` §2) carries the
  three-case wording. Proposed: "**Vanilla: `CUIMessageBoxEx::SendMessage` (`ui/UIMessageBoxEx.cpp`)
  hides the box before forwarding a button message to its target** (OK, YES, NO, CANCEL, QUIT_WIN,
  QUIT_GAME), so a menu callback that wants the box back must show it again."
- **R20 — misleading.** *The main menu*, "`CMainMenu::Activate` skips `Device.Pause` while
  `xrr_session_active()`": it skips only the first pause (`mm_activate1`); the second (`mm_activate2`)
  and the `seqFrame` removal are gated on `b_is_single = IsGameTypeSingle() && !xrr_has_active_peers()`
  (the seqFrame removal additionally on `!xrr_active`). So a hosting session with no peers yet still
  pauses at `mm_activate2`. The section's heading sentence ("in a session with peers") is right; the
  detail sentence over-states. Proposed: "`CMainMenu::Activate` skips its first `Device.Pause` while
  `xrr_session_active()`, and its second pause and the `seqFrame` removal whenever a peer is connected
  (`b_is_single` is `IsGameTypeSingle() && !xrr_has_active_peers()`), so …"
- **R21 — cut-candidate.** The new last paragraph's `xrr_menu_tick()` condition repeats
  [networking.md](../engine/networking.md#the-inbound-queue-and-the-dispatch-pumps) pump 1; keep the
  "IsActive() stays true behind Options, MCM and the faction screen" fact (not in networking.md) and link
  for the rest.

## Ledger §3 / §4 sweep

Per ledger, every §3 decision and every §4 item routed to "guide known gaps" was grepped in the guide.
Closeout §h overrides applied (hosting page not a gap; old boot-hold §7 residuals dropped, incl. the
untested 120 s / second-DETACH rows, since the user ran all ten checks; arena bridge is a decision;
world-mode flags are issue 100).

- **R22 — missing (no recorded disposition).** `xrr_actor_state_before_first_update` §4, "A snapshot
  delivered into a world that then ChangeLevels strands the next world's first-update wait" (verdict
  "cannot tell"; closeout §h D5, user's call pending). It is in neither the guide nor memory per the
  closeout. Not a guide error; record the D5 answer before commit. Related: the ML12 trace above is the
  same family and has a concrete path.
- **R23 — missing (decision).** No *Main menu* group in *Decisions that stand*. Dropped from
  `xrr_main_menu_patch_not_replace` §3: "never ship a whole-file copy; patch through a seam" (only
  implied by the Known-gaps override list and the keybind line); "the network pump is C++, not a Lua
  `Update` wrap — a Lua wrap stops whenever a sub-dialog hides the menu"; "the four menu polls stay in
  Lua (they drive Lua-owned message boxes)"; "no `btn_multiplayer` in the in-game lists"; "rejected: a
  dxml injection for `st_items_money.xml` (dxml text edits skip `ukr`)" — the last survives only as a
  parenthesis in Known gaps. The "patch at `main_menu_on_init`" decision is in `ui-dxml-fonts.md`, fine.
  Proposed: a four-bullet **Main menu** group.
- **R24 — missing (decision, minor).** `xrr_load_hold_shroud` §3 "game time advancing during the hold is
  not a leak: the peer's clock is host-authoritative". One clause on the *No engine pause* decision.
- **R25 — missing (decision, minor).** `xrr_config_manifest_exact` §3: "raw bytes, not a CRC of the
  parsed items" and "replace the winner CRC, don't ship both". The guide keeps only bytes-vs-winners.
  One clause each, or accept the loss.
- **R26 — missing (decision, minor).** `xrr_coop_save_gate` §3 "no per-mod patch for YACS: it read a
  vanilla field xrRazom had stopped maintaining". The *Saves* paragraph names YACS but not the rule
  "maintain the vanilla field, don't patch the reader".
- **R27 — missing (decision, minor).** `xrr_settings_migration_from_mcm` §3 "no `def` on any of our rows"
  (a `def` forks a second copy into `axr_options.ltx`). Fits under "All of xrRazom's settings are console
  variables…". `xrr_join_notify_and_ready_barrier` §3 "the peer refusal reuses `PEER_SCREEN_MSG` with a
  kind byte, no new message" and `xrr_player_rename` §3 "one message with a sub-action byte; `NOTIFY`
  carries `old` so the notice never races" are protocol-reuse decisions also dropped; low value given
  CLAUDE.md's reuse rule.
- **R28 — missing (gap, cosmetic).** `xrr_mcm_host_authority` §4 "`Callback_BtnAll` / Default can leave a
  cosmetic pending-changes count on a locked panel" — routed "drop or known gap"; dropped silently. Say
  which in the close-out.
- **R29 — check.** `xrr_actor_pstor_ownership` §4 "boundary harvest can be poorer than the sweep (a mod
  nils its own key inside `save_state`; `disguise_state` suspected)" and `xrr_join_notify_and_ready_barrier`
  §4 "Report 3 (peer ends in fake_start after death + autosave load) unreproduced" were routed "memory or
  guide". Neither is in the guide; confirm they landed in memory. `memory_S_mdata_boot` §4's "a stale
  `is_disguised` does not self-correct" is likewise only in the ledger (MB18 → code issue).

All other §4 "guide known gaps" items are present (checked one by one: id-bearing keys, the
`load_state`-after-`on_game_start` prime, task-field pruning, copy-class crash loss, the cross-level nil,
lists/inputs/radios, `ini_file_ex` bypass, the four session rows and the teleport half, the four
overrides, the hold's no-timeout and unconditional release, `change_level_now`, the task-ltx/world crcs,
`xrr_rewrites`, issue 100, silent denials + cooldown, the load-side chain, the pre-rename save).

## Rule compliance

Grepped every added line of the three docs for `file:NNN`, "line N", 7–12-hex hashes, dates, "rev N",
"wave", "PR N", "stage N", `†`, `designs/`, `audits/`: no hits. No link to a deleted source; the only
hit for a deleted basename is the function `xrr_join_notify_transition_cancel`. Every relative link and
anchor in the guide resolves (scripted check against the target headings). No finding.

## Duplication and cut candidates (guide is ~1120 lines)

Besides R7, R8, R16, R17, R21:

- **R31 — cut-candidate.** *Who starts a transition*, "Nothing moves while a peer is still loading":
  the two host gates (`xrr_level_change_refused`, `xrr_block_host_save_load`), the retracted notice and
  "refuses, never queues" are stated in [networking.md](../engine/networking.md#gates-around-a-transition).
  Keep the in-flight definition, the faction-screen exemption, the peer-request gate (not in
  networking.md) and the fade paragraph; link for the host gates. Also drop Known gaps' "A refused
  scripted `change_level_now` is lost" (networking.md has it) or keep it as a pointer.
- **R32 — cut-candidate.** *The load-screen hold* second paragraph (shroud: mute, input, `AF_GODMODE_RT`,
  changer drop) now duplicates the expanded [threads-timing.md](../engine/threads-timing.md#the-level-loader)
  paragraph. Keep one sentence ("While it is up, the shroud seals the peer, see …") plus the
  changer-drop rationale, which is session logic.
- **R33 — cut-candidate.** "Lists, inputs and radios stay enabled" appears in *The read-only lock*,
  *Known gaps* and the new `ui-dxml-fonts.md` paragraph. Keep the engine fact in ui-dxml-fonts, the gap
  line in Known gaps, and cut the clause from *The read-only lock* to a link.
- **R34 — cut-candidate.** The MCM snapshot timing is told three times: *Connect* step 3, *The MCM
  overlay* step 2 ("The snapshot goes right after `HELLO` is accepted … dispatches at the menu") and the
  Decision "The MCM snapshot goes at `HELLO` accept". Keep step 2 and the Decision; step 3 can keep just
  the call name.
- **R35 — cut-candidate.** *Moving the party* "Persistence follows the branch" restates the table's
  "A new-game boot … gear rebuilt from PeerDb" and *Saves* "A peer's autosave is a transport artifact".
  Merge the `flCanSave` rule into the *Saves* autosave paragraph and drop the rest.
- **R36 — cut-candidate.** *Log lines that prove it* has 34 rows; several restate a sentence in the
  body verbatim (e.g. `LOAD_LEVEL | ChangeLevel not issued`, `PEER_LEVEL_REQUEST suppressed`,
  `PEER_QUICKSAVE_REQUEST refused by host save gate`, the two `hold shroud` lines). That is the table's
  purpose, so keep it; but the body can then drop the quoted log strings where the table carries them.
- **R37 — misleading.** *Log lines*, row `menu: 12 methods installed …`: "(the install line once per Lua
  VM, so an in-game ESC menu shows only the injection)". `install_methods`' `mm_class` guard is once per
  VM, and the game VM is not the menu VM, so the first in-game ESC menu logs the install line again.
  Proposed: "(the install line once per Lua VM)".

## Summary

| Severity | Count | Ids |
|---|---|---|
| wrong | 3 | R9, R19, R30 |
| misleading | 7 | R3, R4, R5, R12, R15, R20, R37 |
| missing | 9 | R6 (code finding), R13, R22, R23, R24, R25, R26, R27, R28 (+ R29 to confirm in memory) |
| style | 6 | R1, R2, R10, R11, R14, R18 |
| cut-candidate | 11 | R7, R8, R16, R17, R21, R31–R36 |

ML12: real gap, narrow (see the trace at the top); its enabler is R6. The chain's `CLIENT_READY` hop
holds: `xrr_relocate_join_actor` runs from `CALifeGraphRegistry::update` on every a-life build with a
pending join (ChangeLevel reload included), so `on_local_actor_net_spawned` finds `m_pending_join`
cleared and sends `CLIENT_READY`.

Open question from R3: a peer whose `HELLO` is accepted while the host is between levels (or on
`fake_start`) gets neither `SHOW_START` nor `LOAD_LEVEL` from `OnPlayerConnected`, and nothing read in
this review re-routes it later. Worth asking whether that peer sits on the connecting box until it
times out.

