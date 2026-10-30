# Ledger: docs/designs/features/xrr_coop_map_marks.md

Package U, target `docs/guides/coop_ui.md` (new section "Map marks, pings on the map and party focus";
the guide today has none of it). Engine paths are relative to `src/xrGame/`; `MMS` =
`xrRazom/sync/xrr_map_mark_sync.cpp`, `TAG` = `xrRazom/sync/xrr_tag_sync.cpp`. Scripts are in
`xrRazom/gamedata/scripts/` unless marked repo-root `gamedata/`. Line numbers in brackets are notes
only; the anchors are the functions.

Also covers the stray `docs/handoffs/xrr_map_marks_implementation_task.md` (HISTORY): it is the
implementation brief for this design's §8 commits; it carries no open item beyond the test
checkpoints, which are listed in §4 below. Delete it with the design.

## 1. Verdict

**FOLD → `guides/coop_ui.md`.** Built (commits incl. e2f8b71b6 focus, a22ee58aa PAW, 5ead14080 ltx
config, 21b616865 review fixes, 950310068 `sticky_pointers.list()`). §10 "As built" is correct as
far as it goes, but several earlier-section claims are stale beyond what §10 lists (see §5). The
Lua API is already in `guides/lua_api.md` (`map_marks` and `sticky_pointers` sections, plus
`XrrPlayers():MyColor`); the guide should link there, not re-list it.

## 2. Facts to fold

### Point spots (E1, engine)
- `CPointMapLocation` (`map_location.h` / `.cpp`): a `CMapLocation` with object id `u16(-1)` that
  renders a `(kind, id)` pair: `EPointKind { eMark, ePing, eFocus }`, `PointKind()` / `PointID()`
  (u64). Position and level are cached by `SetPoint`; `Update()` only sets actuality, so the spot is
  never dropped for a missing owner. `Restyle()` (called from its `UpdateMiniMap` / `UpdateLevelMap`)
  re-applies the selection border and the hint text each draw, because `ReloadSpots` rebuilds
  spots from XML. New.
- Add / find / remove: `CMapManager::AddPointLocation(spot_type, kind, id, level, pos)` raises no
  `eMapLocationAdded` / `COnMapLocationAdded` (mods persist what that callback reports);
  `GetPointLocation(kind, id)` scans `Locations()` for id `u16(-1)` entries; `RemovePointLocation`.
  (`map_manager.cpp`.) New.
- 0xFFFF guards: `CMapManager::RemoveMapLocation(spot_type, id)`, `RemoveAllMapLocationsById` and
  `RemoveMapLocationByObjectID` all return early for `u16(-1)` — so object destruction and a mod's
  `level.map_remove_all_object_spots(65535)` never remove a point spot. (Design named only two of
  the three; the `(spot_type, id)` overload is guarded too.) New.
- Cross-level arrow: `CPointMapLocation::RouteTarget` uses `nearest_game_vertex(level, pos)` (cached
  per level/pos) so a point spot on another level gets the vanilla level-changer route arrow;
  `CMapLocation::UpdateSpot` calls the virtual `RouteTarget` (NULL-owner safe) instead of reading
  `m_owner_se_object`. New; overrides the design's "no minimap arrow" limit (§5 C1).
- No `store=` attribute on the marks / ping / focus spot XML: `SLocationKey::load` would re-create a
  stored spot as a plain object spot with id 0xFFFF (comment in `map_spots_marks.xml`). New.
- PDA map clicks (`ui/UIMapWnd.cpp`):
  - `CUIMapWnd::GatherSpotsUnderCursor` dedups point spots by location, not by object id, so
    overlapping marks each get a menu entry.
  - `CUIMapWnd::ActivatePropertiesBox`: a mark spot adds its menu through `AddMarkProperties` →
    `_G.COnMapMarkRightClick(box, mark_id)` → callback `on_map_mark_right_click(property_ui, mark_id)`;
    a click on one of its items raises `on_map_mark_menu_clicked(property_ui, mark_id, text, tag)`
    (repo-root `gamedata/scripts/callbacks_gameobject.script`). Pings and focus frames get no menu.
    When the top spot is a point spot, the empty-map `COnRightClickMap` dispatch is skipped (mods read
    object id 65535 as "empty map").
  - `CUIMapWnd::SpotSelected`: a left-click on a point spot looks through it — a mark under the cursor
    is selected (`MapMarks().select`), a ping or focus frame passes the click to the object spot
    beneath it. A task-spot click (`SetActiveTask`) also clears the mark selection; so does a task
    click in the task list (`ui/UISecondTaskWnd.cpp`).
  - `CUIMapWnd::ObjectUnderCursor` skips point spots and edge arrows.

### Sticky pointers (E2, engine)
- `map_sticky_pointers.{h,cpp}`: arrows that survive the task manager's per-frame
  `DisableAllPointers`, optionally tinted. Entries (`SStickyPointer`) are ids — `ePoint`
  (point kind + id) or `eObject` (spot type + object id) — resolved every pass by
  `sticky_pointers::resolve`; nothing holds a `CMapLocation*` across frames. Three sources
  (`ESource`: marks, pings, party), each replaced whole by `sticky_pointers::publish(source, entries,
  hide_active_task)`; on a target named twice the earlier source wins. New.
- Threading: `publish` runs on the main thread and swaps a `shared_ptr` snapshot under `s_lock`;
  `sticky_pointers::update` reads only the snapshot. `update` runs right after `UpdateTasks()` in
  both callers: `CHUDManager::OnFrameMT` (GameThread) when `mt_TaskManager`, else `CLevel::OnFrame`.
  The pass also counts changes of `g_active_task_id` (`active_task_generation`, rebased by
  `rebase_active_task` after a world load). (Thread placement read from those two call sites; the
  frame model itself not re-derived beyond `docs/engine/threads-timing.md`.) New.
- Tint: `CMapLocation::SetPointerColor` keeps each pointer's alpha (the distance fade); the base
  colour is restored by `RestorePointerColor`, called from `DisablePointer` — so the vanilla
  per-frame `DisableAllPointers` untints and the pass re-tints. `hide_active_task` makes the pass
  `DisablePointer` the active task's `LinkedMapLocation`. New.
- Lua read: `sticky_pointers.list()` (`map_manager_script.cpp`), documented in `lua_api.md`.

### Map marks (M, engine — solo and co-op)
- `CMapMarkManager` / `MapMarks()` (`map_marks.{h,cpp}`), main thread only: `xr_map<u32, SMapMark>`
  (`id, level, pos, icon u8, text, owner u64, argb`), `m_next_id`, `m_selected`. `max_marks` 256 (add
  refused, not truncated), `max_text` 64 (cut). New.
- Lifetime: `MapMarks().clear()` in `CALifeSimulatorBase::unload` (`alife_simulator_base.cpp`; that
  it also runs before a new game was not traced); `save()` right before
  `CALifeStorageManager_before_save` and `load()` right after `CALifeStorageManager_load`
  (`alife_storage_manager.cpp`, inside `ENGINE_LUA_ALIFE_STORAGE_MANAGER_CALLBACKS`). The board lives
  in `m_data.map_marks` via `alife_storage_manager.get_state()` (`push_m_data`; never cached, the
  table is replaced on load); an empty board writes nil. Owner is saved as a decimal string (u64-safe).
  New.
- Spots are derived, not state: `load()` only sets `m_spots_dirty`; `CMapMarkManager::on_frame`
  (from `CLevel::OnFrame`) `rebuild_spots()` removes every `eMark` point spot and re-adds one per mark,
  on every level (`add_spot` → `AddPointLocation`, `SetSpotColor(argb)`, `SetText`, `SetSelected`).
  Reason (§10, confirmed by the comment on `hides_active_task`): during the a-life load the map
  manager's storage isn't bound yet. New.
- Selection: `select(id)` is local and never sent as such (it reaches others only as FOCUS); it
  publishes one `eSourceMarks` entry with `hide_active_task = hides_active_task()`, true when the mark
  is on this level or `Routable()` from here. `on_frame` clears the selection when the pass's task
  generation moved and `g_active_task_id` differs from the task at select time. Selection is saved
  (`selected`). New.
- Icons and palette are config: `system.ltx [map_marks]` in
  `xrRazom/gamedata/configs/mod_system_xrr_map_marks.ltx` — `spots` (spot types in
  `configs/ui/map_spots_marks.xml`), `textures` (dialog icons), `palette` (RRGGBB, first = host);
  order is identity, append never reorder (`CMapMarkManager::icon_count` / `spot_type` /
  `icon_texture` / `palette_color`, read once). Marks use `pointer="quest_pointer"`.
  `modxml_xrr_map_spots.script` injects both `map_spots_xrr.xml` and `map_spots_marks.xml` into every
  map_spots variant. New.
- UI: `xrr_map_marks.script` — "Place mark" on an empty-map right-click (`on_map_right_click`, only
  `object_id == 65535` on a level map), the place/edit dialog (`ui_xrr_map_mark.xml`; default colour
  `XrrPlayers():MyColor()`, else palette[1]), and the mark menu (select/deselect, edit, remove). Off
  with a log line when `[map_marks]` has no icons or palette. New.
- Lua API → `lua_api.md` (already there; includes `takes_arrow`, `palette`, `icons`, the peer's
  `4294967295` "requested" return).

### `MAP_MARK` (co-op)
- Row `MAP_MARK` in `// Map / PDA / notifications`, join-flow 0 (`net/xrr_msg_table.h`). Reader:
  `xrr_dispatch_pda_msg` (`net/xrr_rpc_pda.cpp`) → `xrr_map_mark_receive`. Sub-action byte
  `XrrMapMarkOp { UPSERT, REMOVE, SNAPSHOT, FOCUS }` (`MMS` header). No Lua handler. New.
- Record: `u32 id, str level, vec3 pos, u8 icon, str text, u64 owner, u32 argb` (`write_mark` /
  `read_mark`). SNAPSHOT: `u32 next_id, u16 count, records` (count > 256 drops it). FOCUS:
  `u64 owner, u8 kind (0 none / 1 task / 2 mark), str id` (mark id as decimal text). New.
- Peer edit path: `CMapMarkManager::add/change/remove` call `xrr_map_mark_forward`; on a peer whose
  join is complete it sends `xrr_map_mark_send_request` (owner forced 0, new mark id 0) and changes
  nothing locally. Before join completes the peer's edit applies to its own board (overwritten by the
  SNAPSHOT). New.
- Host: `host_handle_request` stamps the owner from `netid_by_conn` (unknown connection → dropped)
  for a new mark; `change` keeps the original owner. Any player may edit or remove any mark; last
  write at the host wins. The host's own owner is 0. Every applied host edit (own or requested) is
  broadcast by `xrr_on_map_mark_applied` → `xrr_map_mark_send_upsert/remove` (`send_rpc_all`, ready
  peers). A refused request gets no answer (§10 known limit, confirmed). New.
- Peer apply: `apply_upsert` / `apply_remove` / `apply_snapshot` (same validation as `load`).
- Join: `XrrPlayerManager::sync_join_all` sends, in Phase B, `xrr_map_mark_send_snapshot`, then
  `xrr_player_roster_on_join`, then `xrr_map_focus_send_join`. Level transitions re-run it
  (`clear_ready`). New.
- Peers don't own the board: in a peer session `load()` ignores `m_data.map_marks` except its
  `selected`, kept as `m_pending_select`; `clear()` also carries the current selection into
  `m_pending_select` on a peer; `apply_snapshot` re-selects it if the mark still exists. So a peer
  keeps its followed mark across a transition or rejoin. New.

### Pings on the map (A + E3)
- Already in guide (correct): tag key on the PDA map via `CUIPdaWnd::TryMapPing`; 8 s arrow in the
  owner's colour; spot tags keep their level and are map-only elsewhere.
- New detail: `TryMapPing` is called first in `CUIPdaWnd::OnKeyboardAction` (ahead of the 3D PDA,
  which would take every key) and from `CUIPdaWnd::OnMouseAction` for the middle button, which reaches
  a dialog as `WINDOW_CBUTTON_DOWN`, not as a key code. Gate: action `kXRR_TAG`, map tab shown
  (`m_pActiveDialog == pUITaskWnd`), `xrr_session_active()`. → `CUIMapWnd::PingAtCursor` →
  `CursorWorldPoint` + `ObjectUnderCursor` → `xrr_tag_place_from_map` (`TAG`): an object spot under
  the cursor that is a live host-addressable creature becomes an entity tag, anything else a spot tag.
- Map spot per tag (`TAG` `keep_map_spot`): entity tag → object spot `xrr_ping_location` /
  `xrr_ping_hostile_location` via `AddObjectLocation` (no add callback), re-added each
  `xrr_tag_update` if the engine dropped it and the se-object exists again (`keep_entity_spot`); spot
  tag → `ePing` point spot keyed by owner. Hint = nick. Icons are the 3D tag icons, untinted; pointer
  `xrr_white_pointer` (`ui_xrr_map_pointer`), tinted through the sticky pointers (`publish_arrows`,
  `eSourcePings`). New.
- Lifetime is off the render pass: expiry, death-drop and arrow timeout run in `xrr_tag_update`
  (main thread, from the net manager's per-frame tick, `xrr_net_manager.cpp`); `xrr_render_tags`
  (`ui/xrr_tag_render.cpp`, from `CHUDManager::RenderUI`) only reads `xrr_tags()`. Removal paths:
  `erase_tag` (REMOVE, replace, expiry, death), `xrr_tags_on_level_change` (entity tags),
  `xrr_tags_clear`. Partly in guide; the "only reads" fact is new.

### Party focus (B)
- `xrr_map_focus_update` (`MMS`, per frame from the net manager tick, after join complete): reads
  `g_active_task_id` and `MapMarks().selected()` directly and sends FOCUS when `my_focus()` changes
  (mark beats task). Re-announced after every world entry (`xrr_map_focus_on_world_entry` clears
  `s_sent_valid`; a peer also clears its focus table and gets it back from the host's join set). New.
- Host on a peer's FOCUS (`receive_focus`): stamps the owner from the connection, stores it, relays to
  everyone else (`send_focus` with `except`). Peer: stores every owner but itself. A leaving peer's
  focus is cleared and FOCUS_NONE broadcast (`xrr_map_focus_on_peer_left`). New.
- Render (`update_markers`): per other player, sorted by palette index, one `eFocus` point spot of type
  `xrr_focus_location` at the target's current position (`focus_target`: the mark's position, or the
  task's `LinkedMapLocation()` level/position, so it follows a moving or off-level target), tinted
  `xrr_player_color(owner)`, plus a sticky arrow in that colour (`eSourceParty`). Skipped when the
  target is the viewer's own (own selected mark, or own active task while no mark takes the arrow),
  when another player with a lower index already marks the same target, or when it does not resolve
  here. Spot XML: blinking frame (`light_anim="ui_slow_blinking_alpha"`), pointer `xrr_white_pointer`
  (`map_spots_xrr.xml`). Matches §10.
- `xrr_map_focus_reset` at session end (`xrr_net_manager.cpp`).

### Player colours
- Already in guide (correct): `PLAYER_ROSTER` host → all on each join, `player/xrr_player_roster.cpp`,
  index 0 host, kept across rejoin unless nothing else is free, `xrr_player_color(netid)`.
- New detail: the index lives in the peer's PeerDb record (`PeerPlayerData::palette_index`, saved in
  the sidecar, `xrr_peer_db.cpp` v19); `assign` keeps an offline player's index reserved while others
  are free. `xrr_player_palette_index(0)` = 0 (owner 0 = host on tags, marks and focus). The roster
  re-tints every `xrr_player_location` spot on receipt (`xrr_player_roster_tint_arrows`). The palette
  itself is `[map_marks] palette`.

### PAW switch-off (mod patch)
- `xrr_patch_paw.script` `switch_off_in_session`, from its `on_game_start` on every world load (outside
  the `_applied` guard), when `XrrWillHost()` or `XrrIsConnected()`: calls PAW's
  `unregister_all_callbacks()`, unregisters `on_option_change` and `on_localization_change`, sets
  `paw_enabled = false`, re-registers nothing (so `m_data.pawsys` round-trips untouched), shows
  `st_xrr_paw_disabled` after the loading screen (all three locales present). PAW names checked in
  GAMMA's `330- Personal Adjustable Waypoint - Catspaw/.../tasks_placeable_waypoints.script`
  (`paw_enabled` :81, `on_option_change` :2690, `on_localization_change` :5468,
  `unregister_all_callbacks` :5472, the two outside registrations :5524-5525). Also keeps
  `xrr_local_tasks["task_placeable_waypoint"]`. Hosting guide already says PAW is off in co-op.
  New for coop_ui.md (or a one-line pointer; the patch is also listed in `modding_guide.md` and
  `quest_task_sync.md`).

## 3. Decisions worth keeping

- **Ownerless point spots, not minted entities** (no id-pool cost, no host-only `script_zone` /
  peer-local beacon).
- **Point spots raise no `eMapLocationAdded`**: mods persist what it reports and would restore a
  transient spot as a permanent one.
- **Spots are never cached; arrows are ids resolved each pass**, published by snapshot swap — the
  engine frees locations behind any holder.
- **Marks in `m_data`, not a save chunk or the `.xrr_peers` sidecar**: unknown keys are ignored, so
  saves stay loadable without the feature and `.scoc` deletion/ironman cover it; the sidecar holds peer
  state and is deleted when no peer record exists.
- **Host owns the board; all marks shared; any player edits any mark; last write wins.** Peers never
  read their own saved board in a session.
- **Owner is never trusted from a peer**: the host stamps it from the connection.
- **Focus is its own spot type with a white tintable arrow**, not a tinted `quest_pointer`: vanilla's
  texture is red and a tint only darkens it (§10).
- **Ping map icons stay untinted** so map and world pings read the same.
- **Icons and palette are config, append-only**, so a mod can add icons and colours.
- **Task auto-select stays vanilla** (`GiveGameTaskToActor` → `SetActiveTask`), so a give moves
  everyone's selection and arrows converge.
- **PAW is switched off, not patched**, in every co-op session (host and peer); solo untouched.
  Why: a peer's pins silently fail, pins live on one machine and are lost on rejoin, a ping mints
  ~300 `script_zone`s that replicate as seed traffic, and its menu and waypoint arrow compete with
  marks. Its GAMMA readers (Fair Fast Travel, Milspec kill tracker, Interaction Dot Marks) guard
  `paw` and ship their own Catspaw utils (design claim, not re-grepped). Re-registering `save_state`
  would run `script_zone_cleanup(true)` (alife releases on a peer) on every save, so nothing is
  re-registered.

## 4. Open items / known gaps

| Item | Code confirms open? | In-game | Home |
|---|---|---|---|
| A mark's `argb` alpha is ignored (`TintSpot` / `SetPointerColor` keep the spot's own alpha) | yes | — | guide known gaps (lua_api already says it) |
| A peer's add the host refuses (full, bad icon, no level, bad pos) is dropped silently; the peer's dialog shows no "full" message because `add` returns `requested` | yes (`host_handle_request`, `xrr_map_marks.script` `OnAccept`) | — | guide known gaps |
| A PAW waypoint task from the save stays dormant in the host's task list during a session | yes (local task, nothing removes it) | — | guide known gaps |
| An entity ping on an object whose se-object this machine lacks shows no map spot | yes (`keep_entity_spot` returns) | — | guide known gaps (accepted) |
| Peers' own autosaves still carry a copy of the board (never read in a session) | yes | — | guide note |
| Handoff step 8 / design §8 docs: `modding_guide.md` has no map-marks pointer; `docs/gamma/SUPPORT_STATUS.md` has no PAW row (C12); `docs/README.md` status rows not checked | yes (grep over `docs/guides`) | — | package M / close-out |
| Converting existing PAW pins to marks | not built | — | drop or memory (design said "possible later") |
| Gates 8–13 under both `mt_task_manager 0` and `1`; gate 14 (side button, middle button, 3D PDA, other level's map); gate 17 (options/language change with a tinted arrow); gate 2, 4, 21 | — | design says T1–T6 passed (T6 also on GAMMA); per-gate record not in the doc | ask user (contradictions_U.md) |

## 5. Contradictions (also in `contradictions_U.md`)

- **C1 cross-level arrow.** §3.1 Limit: a point spot on another level shows no minimap arrow (needs an
  owner object). Code: `CPointMapLocation::RouteTarget` → `nearest_game_vertex`, used by
  `CMapLocation::UpdateSpot`; `CMapMarkManager::hides_active_task` takes the arrow when `Routable()`.
- **C2 middle button.** §3.3: the middle button falls through to `OnKeyboardAction` as a key code. Code:
  `CUIPdaWnd::OnMouseAction` handles `WINDOW_CBUTTON_DOWN/UP` with `TryMapPing(MOUSE_3, …)` — the
  middle button reaches the dialog as a mouse action.
- **C3 focus change detection.** §3.2 / §4.4: the pass publishes a "changed" flag; the main thread reads
  it and sends FOCUS. Code: `xrr_map_focus_update` compares `g_active_task_id` directly each frame;
  `active_task_generation()` is consumed only by `CMapMarkManager::on_frame` (clearing a mark
  selection).
- **C4 where the board is cleared.** §4.1: cleared at `alife_storage_manager.cpp:224-225`. Code:
  `MapMarks().clear()` in `alife_simulator_base.cpp` (a-life unload).
- **C5 FOCUS payload.** §4.2: `kind, id str`, owner prepended by the host on the relayed leg. Code:
  `send_focus` always writes `u64 owner` first (a peer writes 0; the host ignores it and stamps).
- **C6 reader.** §4.2: a `dispatch_one` case in `xrr_net_rpc.cpp`. Code: case in `xrr_dispatch_pda_msg`
  (`net/xrr_rpc_pda.cpp`), reached from `dispatch_one`.
- **C7 entity ping spot.** §4.3: an entity tag adds `xrr_ping_location` on the local id. Code: neutral or
  `xrr_ping_hostile_location`, added only while the se-object exists and re-added each update after
  the engine drops it (`keep_entity_spot`).
- **C8 right-click callback.** §3.1: raises `on_map_mark_right_click(mark_id, map_table)`. Code:
  `on_map_mark_right_click(property_ui, mark_id)` via `_G.COnMapMarkRightClick`, plus
  `on_map_mark_menu_clicked(property_ui, mark_id, text, tag)`.
- **C9 0xFFFF guards.** §3.1 names `RemoveMapLocationByObjectID` and `RemoveAllMapLocationsById`. Code
  also guards `RemoveMapLocation(spot_type, id)`. (Additive; vanilla never uses that id.)
- **C10 focus look.** §4.4 / §7.3–4: task's own vanilla arrow, tinted. Code: `xrr_focus_location` point
  spot + `xrr_white_pointer` (§10 already records it).
- **C11 colour surfaces.** §5: chat nick and 3D tag coloured, index in the player registry, stored "on
  first join". Code: only map arrow, focus, ping arrows and mark defaults; own `PLAYER_ROSTER`
  message (§10 records both).
- **C12 docs claim.** §6 / §8: `SUPPORT_STATUS.md` says PAW is off in co-op. Tree:
  `docs/gamma/SUPPORT_STATUS.md` has no PAW entry (the hosting guide does).
- **C13 status.** Design status line says branch `feat/map-marks`; the code is on `develop-mt`.

## 6. Drop list

- §1 "Current state" (pre-build: no colour, HUD-only pings, `xrr_squad_beacon` squatter note, line
  refs into `GametaskManager.cpp` / `UIMap.cpp`).
- §2 classification table; §8 commit order and checkpoint table; §9 gates as a plan (unrun ones are
  in §4 above).
- All line-number anchors (`map_manager.cpp:308`, `UIMapWnd.cpp:699-754`, PAW `:5297`, etc.).
- "No protocol bump: a new row changes the table fingerprint."
- §4.4 "two players on one task share one arrow" wording (replaced by the as-built marker rule above).
- The handoff doc entirely (worktree setup, subagent instructions, step order).
