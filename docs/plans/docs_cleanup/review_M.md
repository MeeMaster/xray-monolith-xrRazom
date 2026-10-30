# Review — package M (modding_guide.md, lua_api.md, four code comments)

Independent read of `git diff` against the code. Verified-true claims are listed at the end, so
the close-out can see what was checked. Severity: **error** (says something the code does not do),
**imprecise** (true for the common case, misleads at an edge), **loss** (a fact or decision dropped).

## Findings

### F1 — error — modding §4.4 table, `teleport_object` row; lua_api engine-class `alife():teleport_object` row
- Text (modding): "`alife():teleport_object(...)` | sent to the host, which moves it and tells everyone".
  Text (lua_api): "In a session the host moves the object and tells the peers; a peer's call asks the host."
- Code: `xrr_alife_teleport_routed` (`sync/xrr_alife_teleport.cpp`) routes **world fixtures only**
  (`fixture_se` → `xrr_is_world_fixture_se`: parentless, not actor/avatar, not owned by another channel).
  On a peer, a host-owned non-fixture (mirror NPC, host squad) is **refused** ("not moved: the host owns
  it"); a peer-local non-fixture runs vanilla. On the host a non-fixture runs vanilla and is not
  replicated. The host also refuses a request whose target is off its level or a vehicle someone sits
  in (`host_on_request`), and a peer's own level-change hook leaves it to the host.
- Fix (modding row): "`alife():teleport_object(...)` on a world object (a prop, a car, a stash) | sent
  to the host, which moves it and tells everyone. On a mirror NPC or a squad: refused." lua_api row:
  "In a session a world fixture's move goes through the host, which moves it and tells the peers; on a
  peer a host-owned NPC or squad is refused. Anything else is the vanilla call."

### F2 — error — modding §10 "Time events are neither saved nor game-time"
- Text: "The delay is real milliseconds (`time_global()`)".
- Code: `_G.CreateTimeEvent` (repo-root `gamedata/scripts/_g_patches.script`) stores
  `timer = time_global() + timer * 1000` — the argument is **seconds**, measured on the real-time
  millisecond clock. `ResetTimeEvent` likewise. (`xrr_use_intent.request` passes `poll_s = 0.5`.)
- Fix: "The delay is in real-time seconds (`time_global()`, not game time)".

### F3 — error — lua_api, the new "vanilla callbacks on a peer" paragraph
- Text: "Some vanilla callbacks also fire on a peer for an event the host drove, not the peer's own
  player: `actor_on_sleep` …, `actor_on_interaction` for `"anomalies"` and `"pulse"` …,
  `npc_on_fighting_actor` and `npc_on_death_callback` (`xrr_patch_common.script`)."
- Code: `npc_on_fighting_actor` is sent from the wrapped `process:enemy_callback` when the enemy is an
  avatar, and `npc_on_death_callback` from the wrapped `motivator_binder.death_callback` when the killer
  is an avatar (`patch_motivator_death_dispatch`). NPC combat AI and binders run on the **host** (mirrors
  run no binder schemes), so these two fire on the host for something *a peer's player* did — the
  mirror image of the first two. `actor_on_interaction` is one call: type `"anomalies"`, obj `nil`,
  name `"pulse"` (`xrr_patch_anomalies.script`).
- Fix: split the sentence: "On a peer, for an event the host drove: `actor_on_sleep` (…),
  `actor_on_interaction("anomalies", nil, "pulse")` (…). On the host, for an NPC fighting or killed by a
  peer's avatar: `npc_on_fighting_actor`, `npc_on_death_callback` (`xrr_patch_common.script`)." Consider
  adding the host-side `on_before_save_input` sent for a peer's quicksave request
  (`xrr_net_server.script`) and the peer-side `on_option_change` after an MCM overlay
  (`xrr_net_client.script`) if the paragraph means to be complete.

### F4 — imprecise — modding §4.4 table, unload/detach row
- Text: "... `weapon_addon_detach` on a weapon in a box or corpse ... On a live NPC's weapon: refused".
- Code: `xrr_route_weapon_unload` (`sync/xrr_container_intent.cpp`) refuses unload on any host-owned
  parent without a container channel (live NPC, another player). `xrr_route_container_addon_detach`
  returns false for a non-container parent, so `weapon_addon_detach` on a live NPC's weapon is **not**
  refused — it runs the vanilla detach locally.
- Fix: "On a live NPC's weapon, unload is refused." (and decide whether the detach gap is a defect →
  close-out).

### F5 — imprecise — modding §4.4 table, `ammo_set_count` row
- Text: "on an ammo box not in your own inventory (a box, corpse, NPC or world fixture) | ignored, with a log line".
- Code: `xrr_script_ammo_write_refused` → `xrr_is_host_owned_entity` → `host_owns`: any non-actor parent
  (also another player's inventory), or a parentless entity a channel voiced (fixture, world row,
  creature, squad, avatar). A host-dropped loose ammo box on the ground is **not** refused — the same
  exception the note below the table gives for release. The log line is rate-limited to one per second.
- Fix: "on an ammo box the host owns (in a box, corpse, NPC or another player's inventory, or a world
  fixture) | ignored, with a log line (at most one a second)", and widen the note under the table to
  cover ammo writes too.

### F6 — imprecise — code comment, `xrr_patch_milspec_pda.script` `on_game_start`
- Text: "Milspec's show() skips monster squads before it asks; the registry holds none to ask about."
- Code: true — `classify_squad` (`sync/xrr_squad_sync.cpp`) drops monster and zombied squads. But the
  comment sits on `faction ~= "monster"`, which it now declares dead; a reader cannot tell why the test
  stays.
- Fix: delete the `faction ~= "monster"` test and the comment (simplest), or keep it with
  "Milspec's own show() skips monster squads; kept should the registry ever carry them."

### F7 — imprecise — code comment, `xrr_script_event.script` `send`
- Text: "false with no session or when refused (empty/oversized name or args, …)".
- Code: `xrr_script_event_send` (`net/xrr_rpc_world.cpp`) refuses an empty **name**; empty args are
  legal (`send` passes `""` by default).
- Fix: "(an empty or oversized name, oversized args, a target the sender can reject)".

### F8 — imprecise — code comment, `xrr_patch_common.script` `patch_arena_gear_ownership`
- Text: "The host's copy is actor pstor, which never goes host -> peer."
- Code: host-owned actor pstor families do go host → peer (`XrrPstorEssentials`); this key is simply
  not one of them. Read as written, the comment states a false rule about actor pstor.
- Fix: "The host's copy is an actor pstor key outside the host-owned families, so no peer receives it."

### F9 — imprecise (rule) — code comment, `alife_simulator_script.cpp` above `xrr_gated_create`
- The edited line is correct (`create_on_level` → `xrr_gated_spawn_on_level*` are gated; `create(spawn_id)`
  → `xrr_gated_create` always blocked). But the touched block is 7 lines, over the 3-line cap the
  comment rule applies to any comment an edit touches, and the edited line now runs ~100 columns.
- Fix: cut to ≤3 lines, e.g. "xrRazom: on a connected peer Lua-facing creates and registers are refused
  unless actor-parented; the host owns spawning. Armed from xrr_patch_client.apply. Escapes:
  xrr_create_direct and the peer-chain window (XrrNet():SetPeerChainWindow)."

### F10 — imprecise — lua_api `GatherPartyItems` row
- Text: "Move up to `count` units of `section` from the connected peers into the host actor; returns the units moved."
- Code: `xrr_gather_party_section` (`sync/xrr_possession.cpp`) moves whole candidates until `moved >= want`;
  an unsplittable last instance moves whole, so the result can exceed `count`. For a multi-use section
  the unit is a use, not an item.
- Fix: "Move at least `count` units (uses for a multi-use section; the last item moves whole, so it can
  overshoot) … returns the units moved, 0 off the host."

### F11 — imprecise — lua_api `CompanionKnownCount` row
- Text: "Every companion this peer knows of, live mirror or not."
- Code: `XrrNpcInfoSync::companion_known_count` counts a companion whose creature is absent **or** live;
  one whose mirror is present but dead is excluded.
- Fix: "Every companion this peer knows of that is not a dead mirror — offline ones included."

### F12 — imprecise — modding §5.1 pstor limits
- Text lists 4 KB / 256 keys / 64 KB total / 64-byte names / depth 3, then says what happens past the
  value, count and name caps, but not past the 64 KB total.
- Code: `xrr_pstor_store_delta_entries` (`sync/xrr_peer_pstor.cpp`) drops a key that would push the total
  past 64 KB, logging only on the **host** ("over bucket cap — dropped"); the peer's baseline has already
  moved on, so the key is not retried until its value changes.
- Fix: add "Past 64 KB in total the host drops the key and only the host's log says so."

### F13 — loss — modding §7 "Why it is shaped this way" vs deleted design §4/§5
- All six rejected alternatives and review decisions 1–3 survive (4–6 are placement/binding details,
  fine to drop). Dropped: alternative 3's second reason ("an unknown name gets no loud drop" with one
  shared callback) and the non-goals list (no acks, request/response, chunking, persistence, rate
  limit). The guide covers persistence and rate limit elsewhere; acks and chunking are not said.
- Fix (optional): append "There are no acks and no chunking: an event over 4096 bytes is refused, not split."

### F14 — loss (outside M's files) — `docs/gamma/PEER_PERSISTENCE.md`, Body Health System row
- Still recommends "the `XrrIsConnected() ? SetPeerVar/GetPeerVar : xrr_local_ pstor pattern`" and points at
  `xrr_patch_common.script ~line 520`. After the user decision (no machine-local actor pstor) the
  "xrr_local_" half is a plain host key; the pattern still works but the name implies a mechanism that
  doesn't exist. Carry to close-out for the owner of that file.

### F15 — imprecise — modding §11 Testing, item 5
- Text: "the host refuses a peer whose merged system configs …, script rewrites, task configs or spawn file
  differ, unless the host has switched the mod check off."
- Code: `xrr_net_handshake.cpp` HELLO handling — `xrr_skip_mod_check` waives only the config fingerprint
  (merged `pSettings` minus `[string_table]` and `localization.ltx`, plus the rewrite files). A task-ltx
  mismatch (`XrrPstorEssentials::sections_crc`) and a world mismatch (all.spawn, spawn overlays/packs,
  `game.ltx` levels) reject regardless.
- Fix: "… the host refuses a peer whose merged system configs or script rewrites differ (unless the host
  has switched the mod check off), and always one whose task configs or world spawn data differ."

### F16 — imprecise — modding §11 Testing, item 4
- Text: "The `clear_log` console command clears only the console; it does not touch the file."
- Code: `CCC_ClearLog::Execute` (`console_commands.cpp`) calls `Console->ClearLog()` then
  `xrLogger::FlushLog()` — it does write the buffered lines to the file (it never truncates it).
- Fix: "`clear_log` clears only the console; it flushes, never truncates, the file." (This also gives
  testers a way to read a running game's log, which CLAUDE.md says otherwise stays buffered.)

## Verified true (no change needed)
- §1 rules 5/6: `axr_main.on_game_start` touches `_G[file]` for every root script (auto-load via
  `CScriptEngine::process_file_if_exists`) before calling any `on_game_start`; anchor
  `../engine/lua-script-env.md#monkey-patching-and-capture-timing` resolves.
- §4.2 `callback_set` keys on the function value.
- §4.4 create row: `xrr_gated_create` (spawn_id) and `xrr_gated_spawn_on_level*` always gated;
  `register` exempt only when `ID_Parent == 0`. Release row matches `host_owns`
  (`sync/xrr_entity_release.cpp`), incl. host-dropped ground items not covered.
- §5.1: 5 s report (`REPORT_PERIOD_MS`), caps 64/4096/256/64 KB (`xrr_peer_pstor.h`), depth 3
  (`pstor_write_value(..., 3)`), over-4 KB keeps the previous baseline, over-count/over-name not captured →
  diffed as delete, log text `![xrRazom][PeerPstor] N key(s) over cap at capture`; sidecar written only at
  save (`xrr_net_level_change.cpp`).
- §5.2: restore in `XrrPendingRestore::inject_at_world_create` with the actor offline, after gear + se
  blobs (so "over the entries the gear restored" holds); empty blob → no `load_state`; arm on the first
  `game_live && !pending_world_sync` tick (`tick_peer_world_entry`) reads the manifest; level change
  disarms; key name > 64 skipped (`read_manifest`); `MDATA_VALUE_DEPTH = 7`; prime (`save_state`) at arm,
  level change, session end.
- §5.4: `xrr_local_` is stripped only by `pstor_strip_key`, called only from `write_npc_pstor_blob`.
- §5.6 depth 8 (`xrr_world_mdata.cpp VALUE_DEPTH`).
- §6.4: dedup only with `resolve`; `host_bridge` returns unless `XrrIsHosted()`; `open_box_when_online`
  default 10000 ms.
- §7: return table matches `xrr_script_event_send` / `lua_players_send_script_event` /
  `handle_script_event`; overwrite log, `_G.OnScriptEvent`, `xrr_lua_call_safe` catch, host re-checks caps,
  host stamps `from`, users `xrr:warfare_capture_tip` / `xrr:save_refused`; `PEER_SCREEN_MSG` only kind 2.
- §8: 1..43200 (`XRR_TIME_ADV_MAX_MIN`), 4 s identical-request debounce, arm consumed by one jump,
  `OnTimeAdvanced` only from `handle_time_advance_request`; `RequestContainerContents` peer-only and the
  use callbacks in `xrr_callbacks.script`; spot families (`xrr_pda_stash.cpp`, `xrr_pda_sterrain.cpp`);
  squad paragraph (monster/zombied dropped in `classify_squad`, warfare rule, per-faction verdict per
  500 ms pass on the player's level); `map_marks.add` refusals (`CMapMarkManager::add`).
- §10: unlocalizer folder/merge (`CScriptStorage::do_file`), five `unlocalizer_xrr_*.ltx`; tiers +
  before/after (`callback_set`, `_g_patches.script`); "doesn't exist!" text; the ten callbacks in the four
  files; time-event queue/sleep/`true`/duplicate/Reset facts (apart from F2); condlist `~N`, `tonumber`,
  task `(db.actor, db.actor)`, both parsers, `alun_utils` stub; DLTX forms incl. `@[`/`!![`, duplicate
  fatal, `mod_<root>_*.ltx`; string-table duplicate is a `VERIFY3`; dxml hooks; MCM loader and assert text;
  `stop_hud_motion` → `StopScriptAnim`, `play_hud_anm`/`stop_hud_anm(name, force)`.
- lua_api: `Connect` (dot test, `/port=`, 27015), `SetGameLoaded` (callers, `sync_lua_session_flags`,
  auto-host via `maybe_host_auto_start`), 21 vars / 20 on the page, `OverlayTag` shares `s_map` on the host,
  `PeerNickBy*`, `AnyPeerBeyond` / `NearestPlayerInRangeXZ` don't test alive, PeerVar host-side cap +
  log, pstor paragraph (session-end and LOAD_LEVEL flushes), `SendScriptEvent`, `CompanionCount` /
  `CompanionIdAt`, `PeerRecordHolds`, `dump_sends`, `xrr_release_entity` cases, create/release rows,
  `xrr_squad_pda_shows`.
- §11: LuaPanda files + `.vscode/launch.json` in repo-root `gamedata/scripts`; `lua_debug` read at VM
  build (`script_storage.cpp` loads `global.lua`, LuaPanda); `-ldbg` → `DebuggerAttach`; `-overlaypath`
  re-roots `$logs$` and `$app_data_root$` (`CLocatorAPI`). §4.2: `xrr_patch_paw.script` no longer uses
  `XrrAvatarAwareCall`, so dropping it from the crib list is right.
- Anchors `#54-no-pstor-key-is-machine-local`, `#10-…`, `#11-…`, `#12-…` resolve; no file in `docs/`
  links to the old `#54-machine-local-pstor-keys`, `#10-testing-your-patch` or
  `#11-things-that-are-not-yours-to-solve`.

## For the close-out
`closeout_M.md` (e) already carries every ledger defect (use-intent `on_ready`, the pstor count/name
DELETE, the 64 KB total, PeerVar, NearestPlayer, PDA-rule spam, `Connect(nil)`, the unload log line,
the dead milspec clause) and the save-refusal netid row. Add:
1. New row (F4): `weapon_addon_detach` on a live NPC's weapon is not routed on a peer
   (`xrr_route_container_addon_detach` returns false for a non-container parent), so the vanilla detach
   runs locally — suspected desync, not run in-game.
2. Raise the 64 KB-total row's confidence: the host side is now read — `xrr_pstor_store_delta_entries`
   drops the key with a host-only "over bucket cap" log, so the peer's baseline is ahead of the host
   until the value changes.
3. (f) stale claim (F14): `docs/gamma/PEER_PERSISTENCE.md` Body Health System row still recommends an
   "`xrr_local_` pstor pattern" at a stale line ref.
4. The ledger's very-low item (`_G.OnScriptEvent` absent → event dropped with no log,
   `xrr_lua_call_safe`) is not in (e); fine to leave out, but say so.
5. If F6 is fixed by deleting the dead clause, close the milspec row with it.
