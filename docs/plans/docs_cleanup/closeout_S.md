# Close-out: package S (session lifecycle)

Status: phases 1, 2 and 4 done; phase-3 shared edits proposed below for the governing session.

## (a) Files changed and deleted

Changed:
- `docs/guides/session_lifecycle.md` (542 → 1131 lines): new sections The main menu, The nickname is
  the identity, The load-screen hold, Join notices, Decisions that stand; Join, Moving the party, Saves,
  Host-authored rules and Actor pstor and m_data rewritten; Known gaps rebuilt; every link to a
  deleted source removed.
- `docs/engine/threads-timing.md`: the level loader's shroud details.
- `docs/engine/ui-dxml-fonts.md`: new "The main menu" section; options-store additions.
- Code comments only: see (g).

Created (ledger, deleted with the scope doc after phase 4): `docs/plans/docs_cleanup/` S ledgers
(17), `contradictions_S.md`, `review_S.md`, this file.

Deleted (plain `rm`): `docs/designs/session/{xrr_actor_pstor_ownership, xrr_actor_state_before_first_update,
xrr_coop_save_gate, xrr_host_authored_settings, xrr_join_notify_and_ready_barrier, xrr_load_hold_shroud,
xrr_main_menu_patch_not_replace, xrr_mcm_host_authority, xrr_settings_migration_from_mcm}.md`,
`docs/designs/session/xrr_dbg_pstor_patch.diff`, `docs/designs/architecture/xrr_config_manifest_exact.md`,
`docs/designs/features/xrr_player_rename.md`, `docs/designs/peer-authority/xrr_peer_mdata_sweep.md`,
`docs/audits/xrr_actor_pstor_stage0_results.md`, `docs/audits/shipped_host_save_considerations_2026-10-17.md`.
No TRIM remainder: the save gate's unbuilt F4 became issue
https://github.com/Riabkov/xray-monolith-xrRazom/issues/100 (user's request).
`designs/session/peer_rep_rank_persistence.md` is package P's and stays.

## (b) README edits

Remove these rows (all sources deleted):
- `designs/architecture/`: `xrr_config_manifest_exact.md` (line ≈48).
- `designs/features/`: `xrr_player_rename.md` (≈79).
- `designs/peer-authority/`: `xrr_peer_mdata_sweep.md` (≈117).
- `designs/session/`: `xrr_actor_pstor_ownership.md`, `xrr_actor_state_before_first_update.md`,
  `xrr_coop_save_gate.md`, `xrr_dbg_pstor_patch.diff`, `xrr_host_authored_settings.md`,
  `xrr_join_notify_and_ready_barrier.md`, `xrr_load_hold_shroud.md`, `xrr_main_menu_patch_not_replace.md`,
  `xrr_mcm_host_authority.md`, `xrr_settings_migration_from_mcm.md` (≈129–138). Only
  `peer_rep_rank_persistence.md` (package P) is left in `designs/session/`.
- `audits/`: `shipped_host_save_considerations_2026-10-17.md` (≈167), `xrr_actor_pstor_stage0_results.md` (≈172).

Change the `session_lifecycle.md` row (≈227) to:

`| [session_lifecycle.md](guides/session_lifecycle.md) | reference | A session from the main menu to quit: the connect UI, the HELLO checks and the nickname identity, join and character select, the boot hold and the load-screen hold, join notices, the LOAD_LEVEL branches, the loading-peer barrier and the host's save load, saves and the PeerDb sidecar, host-authored settings (console variables, the MCM/options overlay, the read-only lock, difficulty, the clock), actor pstor and the m_data sweep, decisions and known gaps |`

The `ui-dxml-fonts.md` row (≈209) gains "the main-menu patch" after "the options store and console variables".
`threads-timing.md` row: no change needed.

## (c) Inbound links to deleted sources (outside files package S may edit)

| File | Link to | Replace with |
|---|---|---|
| `docs/guides/quest_task_sync.md` "designs" table (top) | `xrr_actor_pstor_ownership.md` | drop the row; the model is in `session_lifecycle.md#actor-pstor-and-m_data` |
| `docs/guides/quest_task_sync.md` pstor paragraph ("the design is …") | `xrr_actor_pstor_ownership.md` | delete the clause; the preceding link to `session_lifecycle.md#actor-pstor-and-m_data` stays |
| `docs/gamma/PEER_PERSISTENCE.md` stale-mechanism banner | `xrr_actor_pstor_ownership.md` | `docs/guides/session_lifecycle.md#actor-pstor-and-m_data` (package G; banner also cites commits) |
| `docs/gamma/SUPPORT_STATUS.md` follow-up 6 | `xrr_coop_save_gate.md` | `../guides/session_lifecycle.md#saves`; F4 → issue https://github.com/Riabkov/xray-monolith-xrRazom/issues/100 (package G) |
| `docs/designs/peer-authority/xrr_item_mdata.md` Meat Spoiling row | `xrr_actor_pstor_ownership.md` (`PEER_PERSISTENCE.md:126` context) | `../../guides/session_lifecycle.md#the-peers-m_data` (package I; the doc itself is being folded) |
| `docs/designs/architecture/xrr_world_connect_spawn.md` header | `shipped_host_save_considerations_2026-10-17.md` | `../../guides/session_lifecycle.md#decisions-that-stand` (package W1; the doc is ABSORBED anyway) |
| `docs/designs/architecture/xrr_world_connect_spawn_plan.md` header + ≈3993 | `shipped_host_save_considerations…`, `xrr_join_notify_and_ready_barrier.md:90` | none needed: HISTORY, being deleted by W1 |
| `docs/plans/docs_cleanup_scope.md` §2 rows | all S sources | inventory, governing session's call |
| memory `memory-index-project-history.md` line 46 | `xrr_actor_state_before_first_update.md §7` | see (d) |

`git grep` found no hits in `.claude/` or `tools/`.

## (d) Memory edits

**`project-peer-mdata-copy-class-staleness.md`.** The user confirmed sleep → crash → rejoin, faction
change across a rejoin, and an ended disguise rejoining undisguised, all run in-game. New description:
"Peer sleep/thirst revert on crash-rejoin: one value on two channels; fixed f860ff4ce, verified
in-game; two copy-class keys deferred". New body:

> GAMMA report: a peer sleeps, crashes, rejoins at pre-sleep tiredness. Cause: `sleep` / `drink`
> rode both `PEER_CONDITION` and the peer m_data manifest, and the m_data copy was stale (the mods
> rebuild their table inside `save_state`, which the 5 s sweep never fires). Fixed by dropping both
> keys from the manifest (f860ff4ce); verified in-game.
>
> Mechanism, manifest rules, alias vs copy class: `docs/guides/session_lifecycle.md` "The peer's m_data".
>
> **How to apply:** before adding a manifest key, check that no other channel replicates it, and
> whether the mod aliases its live table into m_data (exact to 5 s) or rebuilds it in `save_state`
> (copy class, fresh only at boundaries).
>
> Deferred with the user: `disguise_state` and `RF_freq` are copy class (GAMMA's winning copies of
> `gameplay_disguise.script` and `item_radio.script` rebuild in `save_state`): changes since the last
> boundary are lost on a crash. `disguise_state` is also restored by `xrr_patch_disguise`, a second
> channel (`code_issues_to_revalidate.md`; the ended-disguise rejoin passed in-game).

**`memory-index-project-history.md` line 46.** The boot-hold §7 residuals were dropped by the user as
outdated, so drop that pointer: "… review gates in
`docs/designs/peer-authority/xrr_peer_item_fact_authority.md` §7." (that pointer is package W1's to repoint).

**`project-peers-have-no-loadable-saves.md`.** One change: "Mechanics (a peer's only save is the engine's
ChangeLevel autosave): `docs/guides/session_lifecycle.md#saves`."

**`feedback-no-main-menu-wait.md`.** Drop the reference to the superseded
`docs/designs/ids/xrr_static_id_table.md`; replace "How to apply" with: "the boot already has two
waits: `CLevel::xrr_net_start_await_cut` (before `net_start1`, for data needed before the server
connect) and `CLevel::xrr_net_start_hold` (after `net_start2`, for `WORLD_CREATE` and the snapshot),
both in `src/xrGame/Level_start.cpp`; the loading screen is up from `pApp->LoadBegin()` in
`CLevel::net_Start`. Add a new wait as a step there, never at the menu. Mechanics:
`docs/guides/session_lifecycle.md#join`." Keep the Why and the related link.

**`build_stale_objs_on_layout_change.md`** cites `session_lifecycle.md#host-authored-rules`: the anchor
still exists, no change.

## (e) Suspected code defects (rows for `code_issues_to_revalidate.md`)

Rows in that file's table format. Full reasoning in the named ledger's §8b.

| Issue | Where | Status | Found by |
|---|---|---|---|
| The locked session page on a peer shows the host's value for rescue, rescue medkit, party fast travel and gather radius only. Friendly fire, peer save/load, sync teleport and teleport radius show the peer's own cvar, and the peer's own sync teleport / teleport radius still govern its teleport requests. Intent (user): the whole page is host-synced | `modxml_xrr_options.script` `xrr_session` rows (`chk` default `curr`), `sync/xrr_teleport_sync.cpp` `xrr_teleport_send_request` | confirmed in code, against intent | S |
| `xrr_ui_option_lock` never disables lists, inputs or radios on a locked panel; a value is protected only where a store or setter gate exists | `xrr_ui_option_lock.script` | mechanism confirmed; no unprotected row found in the panels locked today | S |
| A peer's load request ignores a load-gating mod's veto: the Lua `on_before_load_input` handler sends the request even when another handler vetoed | `xrr_callbacks.script`, the `on_before_load_input` handler | confirmed in code | S |
| The peer save/load cooldown is spent before the host's own save gate runs, so a refused save burns it | `net/xrr_net_rpc.cpp` `check_peer_save_load_allowed` | confirmed in code | S |
| The save refusal is routed to the netid in the payload, not to the sending connection | `net/xrr_net_rpc.cpp` `handle_peer_quicksave_request` | confirmed in code, low impact | S |
| Files rewritten at load (`xrr_rewrites`) count toward the config fingerprint but are missing from the manifest: a difference only there rejects with a "please report" line and names no file; those files are also hashed with CR bytes | `net/xrr_net_handshake.cpp` fingerprint / manifest | confirmed in code | S |
| The `HELLO` nickname is not cleaned the way a rename is (no `%`/`"` strip, no trim) | `net/xrr_net_handshake.cpp` `xrr_on_hello_received` vs the rename path | confirmed in code | S |
| On a host save load, the peer's `LOAD_LEVEL`-time pstor / m_data flush of its pre-load state can be stored over the loaded PeerDb record; keys the save lacks are never deleted and come back at the next rejoin | `xrr_level_on_host_save_load`, `sync/xrr_peer_pstor.cpp` `handle_delta`, `xrr_peer_mdata_handle` | reasoning only, timing-dependent; low–medium | S |
| A peer still on the faction screen keeps info-portion deltas from the discarded timeline across a host save load; they replay over the loaded world's snapshot when it selects a character | `net/xrr_net_rpc.cpp` `dispatch_typed` hold, `xrr_level_on_host_save_load` ("keeping pending peer") | path read end to end, not run; medium | S |
| `disguise_state` comes back through two channels at a join: the m_data blob can restore a stale `is_disguised = true` that the host's disguise restore leaves untouched when the host's record says "not disguised" | `xrr_peer_mdata.script` `manifest`, `xrr_patch_disguise.script` `apply_pending_restore` | medium-low; the user's ended-disguise rejoin passed in-game, so likely withdraw | S |
| After a cross-level transition the m_data cache is seeded empty, so a key a mod nil'd is never deleted host-side (restored at the next fresh rejoin) | `sync/xrr_peer_mdata.cpp` `xrr_peer_mdata_apply` | low | S |
| An over-cap m_data entry in a v14+ sidecar returns from `XrrPeerDb::load`, dropping every later peer record in the file | `player/xrr_peer_db.cpp` `XrrPeerDb::load` | mitigated by the peer-side cap and the migration trim; low | S |
| `send_peer_live_if_settled` runs in the same `game_live` block right after `replay_deferred_load_level`, with no `m_game_loaded` / `boot_in_flight` check, so a replayed `LOAD_LEVEL` is followed by a `PEER_LIVE` for the world the peer is leaving. The host's loading-peer barrier opens mid-boot | `net/xrr_net_manager.cpp` `XrrNetManager::update`, `send_peer_live_if_settled` | traced in code (review R6), not run | S |
| ML12: `replay_deferred_load_level` keeps only the newest held `LOAD_LEVEL`. With the early `PEER_LIVE` above, a chain (wrong-level redirect deferred → host quickload → DETACH deferred → second redirect behind it) replays a cross-level TRANSITION over the DETACH: the peer ChangeLevels from the pre-load world with old gear, ids, pstor and m_data against the loaded PeerDb. If the DETACH boot is superseded while still building, the result is `boot_abort_no_cut` (session lost). Fix direction: gate `send_peer_live_if_settled` on `m_game_loaded && !boot_in_flight()`, and/or prefer a held DETACH | `net/xrr_net_manager.cpp` `replay_deferred_load_level`; `net/xrr_net_level_change.cpp` `boot_abort_superseded` | traced in code (review), narrow, never seen; same family as the DETACH-flush row | S |
| The host's "joined" tip repeats after every host transition and save load: `OnClientReady`'s dedup is a Lua local (`player_ready`) and every host world entry builds a new Lua VM | `xrr_net_server.script` `OnClientReady` | confirmed in code; not checked in-game | S |
| A peer whose `HELLO` is accepted while the host is between levels or on `fake_start` gets neither `SHOW_START` nor `LOAD_LEVEL` from `OnPlayerConnected`, and nothing found re-routes it later | `xrr_net_server.script` `OnPlayerConnected` | read only (review R3); unknown whether it sits on the connecting box until timeout | S |

## (f) Stale claims in docs other packages own

| Doc | Stale claim | What the code does | Owner |
|---|---|---|---|
| `gamma/PEER_PERSISTENCE.md` body | Pstor replicates wholesale; `xrr_local_` is "stripped from both sync paths"; arena bridge at `xrr_patch_common ~520`; id-keyed tables bridgeable as-is; PER_PLAYER count too high (dead writers) | Host → peer is an allowlist; a peer's `xrr_local_` keys go into PeerDb; see guide "Actor pstor and m_data" | G |
| `gamma/SUPPORT_STATUS.md` YACS row | Save gate "uncommitted/untested" | Shipped, tested in-game; F4 is issue #100 | G |
| `gamma/SUPPORT_STATUS.md` follow-up 6 | "F4 … still open" with a link to the deleted design | Still open, now issue #100 | G |
| `guides/lua_api.md` actor-pstor paragraph under the PeerVar table | "`xrr_local_` never crosses the wire"; "saved … every few seconds" | A peer's `xrr_local_` keys go into PeerDb; keys reach the host every 5 s and disk only at a host save | M |
| `guides/modding_guide.md` §5.2 | "this blob applies last" | The m_data blob applies first, at world create | M |
| `designs/architecture/xrr_world_connect_spawn.md` decision 2 | Duplicates "why the peer doesn't load the host's save" | Now a short entry in `session_lifecycle.md` "Decisions that stand"; W1 should keep its long form in `world_sync_overview.md` and point at the guide, not write it a third time | W1 |
| `docs/engine/networking.md` actor-state hold | Lists five held types, leaves `INFO_PORTION_DISABLE` implicit; the loading-peer barrier does not say peers without a character are exempt | See the guide's Join / Who starts a transition | E (networking.md writer) |

## (g) Code comments fixed

Each checked with `git diff -- <file>` first (no other session's edits). Comment-only; no behaviour change.

| File | Function / site | Was | Now | Ledger |
|---|---|---|---|---|
| `xrRazom/gamedata/scripts/modxml_xrr_main_menu.script` | above `inject_list` | "insertElementBefore is broken (never reaches .kids), hence insertElement + pos." | line deleted (upstream 2180e9839 fixed it) | ML1 |
| `xrRazom/gamedata/scripts/xrr_menu.script` | above `on_main_menu_init` | "Fires as the last statement of main_menu:__init" | "Fires from main_menu:__init after InitControls and InitCallBacks" | ML2 |
| `xrRazom/gamedata/scripts/xrr_menu.script` | above `OnButton_load_clicked` | "Peer saves live host-side and the console commands are blocked." | "A peer has no saves of its own: the save and load dialogs stay shut." (`save` is delegated, not blocked) | CS7 |
| `src/xrGame/xrRazom/net/xrr_net_rpc.h` | `XrrPeerPstorSub::XRR_PSTOR_MDATA` | "the restore direction rides the LOAD_LEVEL gear bundle" | "the restore direction rides WORLD_CREATE" | PS / MB |
| `src/xrGame/xrRazom/net/xrr_net_manager.cpp` | `XrrNetManager::send_final_peer_reports` | "The only boundary that runs the registry fire; a skip here is an error." | "The last boundary: a skip here is an error." | PS / MB |
| `src/xrGame/xrRazom/net/xrr_net_manager.cpp` | `XrrNetManager::set_game_loaded` | "From here a save load's second LOAD_LEVEL (the gear bundle) is not a boot request." | "From here a LOAD_LEVEL is a new move, not this boot's request." | MB14 |
| `src/xrGame/xrRazom/net/xrr_net_send_level.cpp` | `xrr_level_send_world_create` | "Sent even when empty: its delivery arms the peer's harvest." | "… lets the peer's m_data sweep arm." | MB |
| `src/xrGame/xrRazom/net/xrr_rpc_join.cpp` | `handle_world_create` | "its delivery arms the harvest" | "its delivery lets the sweep arm" | MB |
| `src/xrGame/xrRazom/net/xrr_net_rpc.cpp` | `dispatch_typed` (SNAPSHOT_END hold) | "The boot hold after a DETACH waits for this terminator." | "Every boot hold waits for this terminator." | MB |
| `xrRazom/gamedata/scripts/xrr_peer_mdata.script` | `MAX_DEPTH` | "the engine side passes the same 8" | counts the enclosing m_data table; the engine passes 7 per value | MB |
| `src/xrGame/xrRazom/net/xrr_rpc_join.cpp` | `handle_client_ready` | "Lua's player_ready survives ChangeLevel" | "Lua's player_ready dies with the host's VM at every world entry; …" | review R30 |
| `xrRazom/gamedata/scripts/xrr_peer_mdata.script` | above `manifest` | "Never list a key another channel replicates live — this blob applies last and would beat it." | "Never list a key another channel replicates live." (the blob applies first; reason dropped) | MB6 |

Not fixed (unsure or minor): `set_game_loaded` "Second seam for the LOAD_LEVEL lease" (the first lease
rides `WORLD_CREATE`; whether the seam is still needed is unchecked); `pstor_strip_key` header wording;
`xrr_peer_mdata.h` "save_state scales with online-NPC count" (measurement, unverifiable from the tree);
`xrr_mcm_authority.script` / `modxml_xrr_mcm_authority.script` headers; `CCC_RegisterCommands` block comment.

## (h) User's answers about in-game status

Asked 2026-10-30. **User: all 10 were executed in-game.** No † carries over for lines 1–10.
D1: the user believed the flags already reach the peer; the code says they don't (see (i)). D2: leave
the hosting page as is. D3: the whole session page should stay locked and host-synced; the code syncs
only four of its eight rows (see (e)). D4, D5: explained, user's call pending.

1. Main menu on GAMMA (MCM present): skin, 4:3, last-save list, failure paths, no double tick, solo pause restore. → ___
2. Load-screen hold: peer join shows input locked behind the load image, sound back at the prompt; host quits mid-hold → peer keeps input and sound. → ___
3. Loading-peer barrier seen holding a host transition since it keys on `PEER_LIVE`. → ___
4. Host save load with a peer connected (either race order), a double quickload, host killed mid-boot-hold (120 s ceiling). → ___
5. m_data: sleep → crash → rejoin since f860ff4ce; an ended disguise rejoining undisguised; a faction change surviving rejoin; the per-key sweep build run at all. → ___
6. pstor: a peer's own task field surviving a `TASK_UPDATE`; Doom-like inspection not replaying on join. → ___
7. Settings: migration on a fresh install and on an upgrade; MCM-absent run; checkboxes greyed on a locked MCM panel; the later rules (fast/backpack travel, gather radius, party fast travel, rescue, friendly fire host-only) on a peer. → ___
8. Rename mid-session through the `xrr_player_name` setting. → ___
9. A host-refused peer save seen since fd20e5b19. → ___
10. Config diff shown on a real mod mismatch. → ___

Decisions (intent):
- D1 Save gate F4 (new-game world-mode flags reaching the peer): build later, or known gap? → ___
- D2 Hosting page on a peer (ST13): lock it, or leave? → ___
- D3 Friendly fire, peer save/load, sync teleport, teleport radius under the lock (ST15): push like the four overlaid rules, or document as peer-local? → ___
- D4 Arena-bridge collapse: keep the plan, or drop? → ___
- D5 "A snapshot into a world that then ChangeLevels": keep as a known gap, or drop? → ___

D4 → arena bridge kept as a decision, collapse plan dropped. D5 → the old boot-hold residuals dropped
entirely (user: "too outdated"); the `SNAPSHOT_END`-live loose end is not carried forward either.

## (i) Unresolved

- **Guide length.** 1131 lines. Review cut candidates applied: R7, R8, R17, R32, R35. Not applied, for
  the governing session's call: R16 (manifest rule stated in section + Decision), R31 (host gates also in
  `networking.md`), R33 (lists/inputs/radios stated three times), R34 (MCM snapshot timing three times),
  R36 (body log strings that the log table repeats).
- **Review findings not applied:** R1, R2 (style, harmless); R25–R27 (minor dropped decisions: raw bytes
  over parsed-item CRC, "maintain the vanilla field, don't patch the reader" for YACS, "no `def` on our
  option rows", two protocol-reuse notes); R28 (cosmetic pending-changes count on a locked MCM panel:
  dropped as cosmetic).
- **R29:** "boundary harvest can be poorer than the sweep" is superseded by the guide's alias/copy-class
  paragraph; the unreproduced "peer ends in `fake_start` after death + autosave load" report is in
  neither guide nor memory. Governing session: add it to a memory open item if still wanted.
- **Ledger error caught by review (R12):** `xrr_coop_save_gate.md` ledger says any peer `save` runs the
  peer's `on_before_save_input` chain; a direct `exec_console_cmd("save")` runs none. Guide fixed; the
  ledger is left as is (deleted with the folder).
- **Unfixed doubtful comment:** `XrrNetManager::set_game_loaded` "Second seam for the LOAD_LEVEL lease:
  net_start2 misses it on a save-load rejoin" — the first lease rides `WORLD_CREATE`; whether this seam
  is still needed was not checked.
- **`contradictions_S.md`:** ML12 is now traced (see (e)); ST13 / ST15 settled by the user (D2, D3).
