# Ledger: docs/designs/session/xrr_coop_save_gate.md

Package S, target `docs/guides/session_lifecycle.md`, section "Saves". `CC` =
`src/xrGame/console_commands.cpp`; `RPC` = `src/xrGame/xrRazom/net/xrr_net_rpc.cpp`; `NM` =
`src/xrGame/xrRazom/net/xrr_net_manager.cpp`; bare `*.script` = `xrRazom/gamedata/scripts/`.

## 1. Verdict

**TRIM → `guides/session_lifecycle.md` (Saves).** F1–F3 are built (b2e0aaa18 smart-terrain stub,
d442b6234 save gate) and the refusal carrier was later moved to the script event channel
(fd20e5b19). **F4 (world-mode flags reach the peer) is not built**: `game_mode_flags` is still bits
0/1 (story, warfare) on `SHOW_START` only (`net/xrr_net_send_level.cpp`
`xrr_level_send_show_start`, `net/xrr_rpc_join.cpp` `write_game_mode_config`); nothing carries
`enable_campfire_mode` or the other `Is*Mode()` flags. Two smaller residues are open too (silent
host-side denials; the load-side chain bypass).

Unbuilt remainder for a short proposed doc (or, if the user prefers, a guide known-gaps bullet; it is
small enough):
- **F4:** one world-modes field carrying every boolean `alife_storage_manager` new-game flag
  (`enable_campfire_mode`, `enable_survival_mode`, `enable_azazel_mode`, `enable_conditions_mode`,
  `enable_warfare_mode`, `story_mode_disabled`, …) on **both** join paths (`SHOW_START` and the
  returning-peer `LOAD_LEVEL`/`WORLD_CREATE`), **applied** into the peer's `get_state()` so the vanilla
  `Is*Mode()` predicates read the host's world. `ironman` (a table) and `enable_timer_mode` (a number)
  are out of scope. MCM-driven gates (YACS) are not part of it: the MCM overlay already covers
  declared prefixes. Note: `opened_routes` is already replicated by `JOIN_ROUTES`
  (`sync/xrr_route_sync.*`), so the design's list is partly obsolete.

## 2. Facts to fold

### The save path
- Peer `save` (any caller: F5 via `level_input`, F6, menu dialog, mods' `exec_console_cmd("save …")`)
  reaches `CCC_ALifeSave::Execute` (`CC`) only after the peer's own `on_before_save_input` chain
  allowed it; the peer branch (`xrr_is_peer_session()`) calls `xrr_send_peer_quicksave_request()`
  and returns. **[in-guide: Saves]** (F5 → `PEER_QUICKSAVE_REQUEST` from `CCC_ALifeSave`); the
  "after the peer's own chain" half is **[missing]**: this is why the delegation lives in C++ and not in
  a callback.
- A peer's named save is not honoured: the save name in `args` is dropped, the host always writes a
  quicksave (`OnPeerQuicksaveRequest`, `xrr_net_server.script`). **[missing]**.
- Wire: `PEER_QUICKSAVE_REQUEST` payload = `u64` requester snetid
  (`XrrNetManager::send_peer_quicksave_request`, `NM`); `PEER_LOAD_LAST_SAVE_REQUEST` is empty.
  **[missing]** (one line).
- Host: `handle_peer_quicksave_request` (`RPC`) → `check_peer_save_load_allowed` (host only;
  `xrr_allow_peer_save_load`; then `check_peer_save_load_cooldown`, 3 s, `PEER_SAVE_LOAD_COOLDOWN_MS`
  in `NM`) → Lua `OnPeerQuicksaveRequest(requester)`. **[in-guide: Saves]** (setting + cooldown); the
  3 s value is **[missing]**.
- **The host's own chain is the second gate.** `OnPeerQuicksaveRequest` fires
  `SendScriptCallback("on_before_save_input", flags, 2, …)` on the host; if `flags.ret`, it logs
  `PEER_QUICKSAVE_REQUEST refused by host save gate` and sends script event `xrr:save_refused` to the
  requester (`xrr_script_event.send`); the peer's handler (`xrr_net_client.script`) shows
  `st_xrr_save_refused_by_host` (eng/rus/ukr present) via `actor_menu.set_msg`. Otherwise it picks
  the next `quicksave_N` (by `ui_options other/quicksave_cnt`) and runs `save <user> - quicksave_N`.
  Rule: a save happens only if the requester and the host both pass their own local gate.
  **[missing]**.
- Host `CCC_ALifeSave` then calls `xrr_broadcast_game_saved(S)` → `HOST_GAME_SAVED` (`send_rpc_all`)
  with the save name; the peer's `handle_host_game_saved` (`RPC`) shows the native `game_saved` static
  with `st_game_saved: <name>`. **[in-guide: Saves]**.

### The load path
- Peer F9 / quickload: the Lua `on_before_load_input` handler in `xrr_callbacks.script` sets
  `flags.ret = true` and sends `SendPeerLoadLastSaveRequest()` on any peer. Main menu "Last save"
  (`xrr_menu.script` `OnButton_last_save`) does the same; `load_last_save` on a peer
  (`CCC_LoadLastSave`, `CC`) calls `xrr_send_peer_load_last_save_request()`. A peer's `load <name>`
  (`CCC_ALifeLoadFrom`) is refused with "Load blocked". The menu's save and load buttons are disabled
  and their handlers return on a peer in game (`xrr_menu.script`). **[in-guide: Saves]** for "F9 and
  Load Last Save go to the host"; that F9 goes through a Lua callback, not the C++ chokepoint, and
  that named loads are refused, are **[missing]**.
- Host `handle_peer_load_last_save_request` (`RPC`): same `check_peer_save_load_allowed`, then
  `xrr_arm_host_menu_block()`, `main_menu off`, `load_last_save`. **[in-guide: The host's save load]**
  covers the menu block; the order here is **[missing]** (one line).

### Smart-terrain stub (F1, peer)
- `xrr_patch_client.script` replaces `se_smart_terrain:update` on the peer with one that keeps only
  `dist_to_actor` and `smart_terrain.nearest_to_actor_smart` (verbatim vanilla geometry) and sets
  `disabled = true`; `try_respawn` and `register_npc` are no-ops; `smart_terrain_on_update` is not
  raised. Readers it keeps alive: YACS `is_within_friendly_base`, vanilla `axr_companions` escort,
  `xr_conditions` dist-to-smart condlists. **[missing]** in this guide; it belongs more naturally in
  `world_sync_overview.md` / the peer world-sim stubs (package W1) — governing session decides; at
  minimum one line under Saves explaining the YACS CTD class.
- The warfare `smart_terrain_on_update` is now removed with `unregister_cb(...)`
  (`xrr_patch_client.script`), not the module-field `NOP` the design flagged as unsound. **[missing]**
  (only relevant if the stub is described).

### PeerDb sidecar (checked while here, `player/xrr_peer_db.cpp`)
- `XrrPeerDb::save(save_name, host_car, host_seat)` writes `$game_saves$\<save>.xrr_peers`
  (`XRR_PEERS_EXT`), version 19, loader accepts 9..19 (`XRR_PEERS_VERSION_MIN`) and migrates on next
  save; only records with `has_character`; host seat as a `SEAT` trailer. Called from
  `xrr_on_alife_save` (`mirror/xrr_mirror_registry.cpp`, from `alife_storage_manager.cpp`), which first
  snapshots every avatar's relations and stamps `last_seen` on connected records. **[in-guide: Saves]**
  ("versioned `.xrr_peers` sidecar"); version range, `has_character` filter and the relations snapshot
  are **[missing]**.
- With no character and no host seat, `save` **deletes** an existing sidecar of that name, so a stale
  one cannot resurrect a previous session's peers. **[missing]**.
- The sidecar floors health at 0.01: a live 0 keeps a rejoin dead, but a saved 0 would make
  `load_last_save` restore a dead peer into a reload loop (`XrrPeerDb::save`). **[missing]**; the guide's
  Join section says "Health is sent as stored, 0 included" without this save-side exception.
- `xrr_level_on_alife_load` (`net/xrr_net_level_change.cpp`): on a host level **transition**
  (`consume_peerdb_keep_live`) the live PeerDb is kept and the sidecar is not reloaded (the live set is
  a superset: departing peers' m_data/pstor flushes); otherwise `clear()` then `load(game_name)` when
  loading from a save. **[missing]** (the guide's save-load step 2 says "reads PeerDb from the save's
  sidecar" but not the transition exception).
- On a peer, `xrr_on_alife_save` still runs at its transition autosave: PeerDb is empty there, so it
  writes no sidecar (and deletes a same-name stale one); it notes the seat in memory instead. **[missing]**
  (supports "a peer's autosave is a transport artifact").

## 3. Decisions worth keeping

None of these is in the guide yet.
- **The peer's save delegation sits in `CCC_ALifeSave`, after the whole Lua veto chain, never in an
  `on_before_save_input` handler.** `axr_main.make_callback` calls every handler with no early-out on
  `flags.ret`, so a handler inside the chain cannot see the chain's verdict and would overrule every
  save-gating mod. The `SendPeerQuicksaveRequest` Lua binding was removed for the same reason: any
  script calling it would bypass the chain.
- **Both machines gate:** the peer's chain decides whether to ask, the host's chain whether to save.
  Rejected: "all connected players must pass" (N-way request/reply with timeouts for a hole that
  barely exists; revisit only if 3-player play shows it matters).
- **The refusal is a screen notice to the requester only**, composed in the peer's locale. (The design
  chose a generalised `PEER_SCREEN_MSG`; the tree now sends it as script event `xrr:save_refused`.)
- **The peer smart-terrain stub keeps actor-local geometry and drops only simulation.**
  `dist_to_actor` / `nearest_to_actor_smart` have a correct peer-side answer, and vanilla and mods read
  them; `smart_terrain_on_update` and `actor_on_interaction("smarts")` stay unraised (they wake mod
  simulation / encyclopedia side effects).
- **No per-mod patch for YACS:** it read a vanilla field xrRazom had stopped maintaining, through a
  vanilla callback xrRazom had stopped honouring; both are fixed structurally.
- **MCM-driven save gates stay per machine:** each player's own request is gated by its own rules, so
  divergent MCM settings are harmless (the MCM overlay can still author them if declared).

## 4. Open items / known gaps

| Item | Code confirms open? | In-game status claimed | Home |
|---|---|---|---|
| F4: world-mode flags (`IsCampfireMode()` etc.) never reach a peer; `game_mode_flags` only on `SHOW_START`, bits story/warfare | yes (`xrr_level_send_show_start`, `write_game_mode_config`) | — | proposed-design remainder (§1) + guide known gaps line |
| Host-side denials are silent: `check_peer_save_load_allowed` refuses on the setting or cooldown with a host log line only; the peer sees nothing | yes (`RPC`) | — | guide known gaps |
| The 3 s cooldown is consumed before the host's Lua gate runs, so a host-refused save still burns it and a quick retry is dropped silently | yes: `check_peer_save_load_cooldown` stamps `m_peer_save_load_cooldown_ms` on pass, before `OnPeerQuicksaveRequest` | — | guide known gaps |
| Load-side bypass: the peer's `on_before_load_input` handler delegates regardless of other handlers' veto (the same in-chain shape F2 removed for saves); the host's `load_last_save` runs no load chain either | yes (`xrr_callbacks.script`, `handle_peer_load_last_save_request`) | — | guide known gaps |
| `smart_terrain_warfare.smart_terrain_on_update = NOP` unsound | **closed**: replaced by `unregister_cb` | — | drop |
| `actor_on_interaction("smarts")` not raised on the peer (guide-article unlock / statistics) | yes, by design | — | guide decisions (accepted), or known gaps if the user wants peer article discovery |

## 5. Contradictions (prefix CS)

- **CS4 refusal carrier.** Doc §9.1: refusal = `PEER_SCREEN_MSG` kind 1 (`WARFARE_TIP` generalised,
  kind 0 = warfare capture). Code: the host sends script event `xrr:save_refused`
  (`OnPeerQuicksaveRequest`); `OnPeerScreenMsg` (`xrr_net_client.script`) handles only kind 2
  (transition wait); `PEER_SCREEN_MSG` is still a slot (`xrr_msg_table.h`). Doc stale; code right
  (fd20e5b19 "screen notices ride it").
- **CS5 status.** Doc header: "Nothing here has been run in-game" (§0) vs "F1–F3 implemented and
  verified in-game 2026-08-10" (status) — internal, §0 predates the run. Not a code contradiction.
- **CS6 SUPPORT_STATUS.** `docs/gamma/SUPPORT_STATUS.md` YACS row (≈ line 222): "co-op save gate F1-F3
  implemented but uncommitted/untested … campfire-save mods stay a real crash risk". Same file's
  follow-up 6 (≈ lines 81-83) and the code: shipped (d442b6234, b2e0aaa18), verified. The row is stale.
- **CS7 code comment.** `xrr_menu.script` above `OnButton_load_clicked`: "Peer saves live host-side
  and the console commands are blocked." `save` is not blocked on a peer, it delegates
  (`CCC_ALifeSave`); only `load <name>` is blocked. Comment half-wrong (also §8a).

## 6. In-game test status (verbatim-ish)

- Status: "F1–F3 implemented and verified in-game 2026-08-10 (rev 2; see §9). F4 remains design-only."
- §0: "Nothing here has been run in-game" (rev 1, pre-implementation).
- §9.3 gates, run 2026-08-10, GAMMA `G.A.M.M.A` profile, YACS on: 1 peer in friendly base F5 PASS;
  2 peer far from campfire PASS (request never reached the host); 3 both at lit campfires PASS (save
  written); 4 peer at campfire, host in the open PASS (2× refused, no save file); 5 warfare
  auto-capture tip on plain Anomaly PASS.
- Not re-run after the refusal moved to `xrr:save_refused` (fd20e5b19): the gate-4 refusal message on
  the peer screen is the part to ask about.
- Questions for the user: (1) has a host-refused peer save been seen since fd20e5b19 (peer screen shows
  "save refused by host")? (2) is F4 still wanted, or does it become a known gap only?

## 7. Drop list

- §0 evidence note (lost peer log, flatten clobber).
- §1 GAMMA profile analysis (YACS / Anti Savecum / Cooking Overhaul layer table, profile names) — mod
  note material, already in `docs/gamma/SUPPORT_STATUS.md`.
- §2 CTD trace walk-through and line numbers; the reader table can shrink to the one-line reader list
  in §2 above.
- §3 pre-fix bypass analysis (the old Lua handler) beyond the decision.
- §5 code sketches, §6 walk-through, §7 staging table, §8 triage table, §9.1 proto 76 / slot numbers,
  §9.2 deviation note (kept as a decision), §9.3 evidence lines.
- Hex slot numbers (0x06, 0x08, 0x82, 0x54, 0xB4) everywhere: slots have no wire value now.

## 8. Code findings

(a) Wrong code comments:
- `xrr_menu.script`, above `OnButton_load_clicked` / `OnButton_save_clicked`: "the console commands
  are blocked" — `save` delegates on a peer; only `load` is blocked (CS7).

(b) Suspected defects:
- **Load-side chain bypass** (`xrr_callbacks.script` `on_before_load_input` handler): delegates the
  load even when another handler vetoed; mirror of the save defect F2 fixed. Sure (read); impact only
  with a load-gating mod.
- **Cooldown consumed before the host's gate** (`check_peer_save_load_allowed` → `check_peer_save_load_cooldown`,
  `RPC` / `NM`): a refused save burns the 3 s window; the cooldown is also one shared stamp for saves and
  loads across all peers. Sure (read); design-known, low impact.
- **Requester taken from the payload** (`handle_peer_quicksave_request`, `RPC`): the refusal is routed
  to the `u64` the peer wrote, not to the sender connection. The guide's own rule ("a netid in a
  payload is only a claim", Ids in a session) says read it from the connection. Harmless today (only a
  refusal notice is misrouted), low.
- Placement only: the save/load bridge functions (`xrr_broadcast_game_saved`,
  `xrr_send_peer_load_last_save_request`, `xrr_on_alife_save`) live in `mirror/xrr_mirror_registry.cpp`,
  which is not the mirror domain. Not a defect; note for package C (code architecture).

## 9. Stale claims in other docs

- `docs/gamma/SUPPORT_STATUS.md` YACS row "F1-F3 implemented but uncommitted/untested" — stale (CS6);
  follow-up 6 in the same file is right.
- `docs/gamma/INVESTIGATION_RESULTS.md` YACS row: verdict `VERIFY` "Confirm it doesn't block xrRazom's
  save flow on host" — answered by the save gate (both gates run; host-side YACS refusal is intended).
- `docs/designs/session/xrr_actor_pstor_ownership.md` cites "the co-op save gate" as a companion
  design — repoint at phase 3.
