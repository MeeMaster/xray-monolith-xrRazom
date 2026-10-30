# Contradictions — package U (`guides/coop_ui.md`)

Doc-says / code-does pairs from the four package-U sources. Engine paths relative to `src/xrGame/`.
Details and context are in each source's ledger.

## xrr_coop_map_marks.md

| # | Doc says | Code does |
|---|---|---|
| C1 | §3.1: a point spot on another level shows no minimap arrow (needs an owner object) | `CPointMapLocation::RouteTarget` → `nearest_game_vertex`, used by `CMapLocation::UpdateSpot`, gives it the level-changer route arrow; `CMapMarkManager::hides_active_task` uses `Routable()` (`map_location.cpp`, `map_marks.cpp`) |
| C2 | §3.3: the middle button reaches `OnKeyboardAction` as a key code | `CUIPdaWnd::OnMouseAction` catches `WINDOW_CBUTTON_DOWN/UP` and calls `TryMapPing(MOUSE_3, …)` (`ui/UIPdaWnd.cpp`) |
| C3 | §3.2/§4.4: the pass publishes a "changed" flag; the main thread reads it and sends FOCUS | `xrr_map_focus_update` compares `g_active_task_id` directly each frame; `active_task_generation()` is used only by `CMapMarkManager::on_frame` to drop a mark selection |
| C4 | §4.1: board cleared at `alife_storage_manager.cpp:224-225` | `MapMarks().clear()` in `CALifeSimulatorBase::unload` (`alife_simulator_base.cpp`) |
| C5 | §4.2: FOCUS = `kind, id`; the host prepends the owner | `send_focus` always writes `u64 owner` first; a peer writes 0, the host stamps from the connection (`xrr_map_mark_sync.cpp` `receive_focus`) |
| C6 | §4.2: reader is a `dispatch_one` case in `xrr_net_rpc.cpp` | case in `xrr_dispatch_pda_msg` (`xrRazom/net/xrr_rpc_pda.cpp`) |
| C7 | §4.3: an entity tag adds `xrr_ping_location` on the local id | neutral or `xrr_ping_hostile_location`, only while the se-object exists, re-added after the engine drops it (`keep_entity_spot`, `xrr_tag_sync.cpp`) |
| C8 | §3.1: right-click raises `on_map_mark_right_click(mark_id, map_table)` | `on_map_mark_right_click(property_ui, mark_id)` via `_G.COnMapMarkRightClick`, plus `on_map_mark_menu_clicked(property_ui, mark_id, text, tag)` (repo-root `gamedata/scripts/callbacks_gameobject.script`, `CUIMapWnd::AddMarkProperties`) |
| C9 | §3.1: guards on `RemoveMapLocationByObjectID` and `RemoveAllMapLocationsById` | also on `CMapManager::RemoveMapLocation(spot_type, id)` (additive) |
| C10 | §4.4, §7.3–4: focus = the task's vanilla arrow, tinted | `xrr_focus_location` point spot + `xrr_white_pointer` (§10 records it) |
| C11 | §5: chat nick and 3D tag coloured; index in the player registry | only map arrow, focus, ping arrows, mark defaults; own `PLAYER_ROSTER` message (§10 records it) |
| C12 | §6/§8: `SUPPORT_STATUS.md` documents PAW off in co-op | `docs/gamma/SUPPORT_STATUS.md` has no PAW entry; only `guides/hosting_guide.md` says it |
| C13 | Status: implemented on branch `feat/map-marks` | code is on `develop-mt` |

## xrr_paw_shared_pins.md

None against the code: "superseded, never implemented" matches (no `xrr_paw_pins`, no `paw:pin_*`
intents, no `xrr_on_world_mdata_applied`). G1's off-level gap is now carried by creation rows
(`xrr_on_alife_object_added` → `xrr_creation_rows_host_tick`); the no-level-filter claim was read from
`guides/world_sync_objects.md`, not the drain code (W1's check).

## locale_sync_deferred.md

| # | Doc says | Code does |
|---|---|---|
| L1 | `map_change_spot_hint` is not seamed; only add/remove travel; close by seaming it in `level_script.cpp` | seamed: `map_change_spot_hint` → `xrr_on_lua_spot_hint_changed` → `MAP_SPOT_DELTA` `MAP_SPOT_HINT` with i18n parts (`sync/xrr_pda_sync.cpp`, a463b4fb2). Warfare `circle_*` refresh is still missing only because `sterrain_host_hint` skips `circle_*` |
| L2 | hints composed before the session (join discovery sweep) stay literal | `XrrNewsI18n::decompile` looks the remaining literals up in the reverse string-table index (`ensure_reverse_index`), so exact plain-id pieces are recovered; only pieces with arguments stay literal |
| L3 | ranking `rank_name` / `rep_name` could be sent as string ids later | already ids, translated on the reader (`pda.coc_rankings_set_description` wrapper, `xrr_patch_pda.script`); only `name` is literal |
| L4 | branch `feat/locale-independent-strings`, "proto 45" | stale references; dropped |

## party_hud_player_distinction_options.md

None: proposed, not built, as its status says.

## Existing coop_ui.md claims checked against the code

No contradiction found in the overlapping claims (ping key on the PDA via `CUIPdaWnd::TryMapPing`,
8 s owner-colour arrow, spot tags keeping their level, `xrr_render_tags` from `CHUDManager::RenderUI`,
`PLAYER_ROSTER` + `xrr_player_color`, index 0 = host, kept across rejoin, `xrr_player_location`
added in `xrr_net_manager.cpp`, `OnWarfareSpotApplied` from `sync/xrr_pda_sterrain.cpp`, the
journal and reverse index). Gaps rather than errors: the guide has no map marks / focus / sticky
pointer / PAW section at all, and its Locale known-gap bullet lacks `%s%s` and the warfare-hint items.

## Suspected code defects

- **Low confidence.** `xrr_player_location` (other players' map arrows) is added with
  `CMapManager::AddMapLocation` (`xrRazom/net/xrr_net_manager.cpp`, two sites), which raises
  `eMapLocationAdded` / `_G.COnMapLocationAdded`. The engine's own comment on `AddObjectLocation` /
  `AddPointLocation` says mods persist the spots that callback reports, by object id, and would
  restore a transient spot as a permanent one (the design names Tactical Compass `tc_markers.script`
  and Wearable Devices `wd_map_spots.script`). An avatar's arrow could therefore be persisted by such
  a mod. Not checked whether either mod actually filters by spot type; no in-game report.
- Nothing else found. The sticky-pointer pass iterating `Locations()` on `GameThread` inherits
  vanilla's `UpdateTasks` placement (per `docs/engine/threads-timing.md`); no new concurrency class,
  nothing checked beyond that.

## Wrong code comments

- `map_marks.h`, `CMapMarkManager::add` comment: lists refusals as "board full, icon out of range, no
  level" — `add` also refuses a non-finite position (`!_valid(pos)`). Should say "board full, icon out
  of range, no level or an invalid position". (Minor.)

## Questions for the user

1. **Map marks T1–T6.** The design says checkpoints T1–T6 passed in-game, T6 also on GAMMA. Did gates
   8–13 (party focus) run under both `mt_task_manager 0` and `1`, as §9 requires?
2. **Gate 14** — tag key on the PDA map with a side mouse button, the middle button, and the 3D PDA on;
   and over another level's map. Which of these were tried?
3. **Gate 17** — changing options or language with a tinted arrow on screen (tint restored next frame):
   run or not?
4. **Cross-level mark arrow** — the build routes a selected mark on another level through the
   level-changer arrow (design said no arrow). Seen working in-game?
5. **Hint-edit sync** (a463b4fb2, `MAP_SPOT_HINT`): memory "Anomalous Stash + map-spot seams" says
   unverified. Has a stash or smart hint edit been seen reaching a peer since?
6. Which backend / setup did T1–T6 run on (vanilla pair vs GAMMA pair), so the guide's `†` marks can be
   set per section?
