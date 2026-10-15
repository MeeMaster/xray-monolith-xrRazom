# Map marks and co-op map layer — design

Status: **implemented**, branch `feat/map-marks`; checkpoints T1–T6 passed in-game (T6 also on
GAMMA). Where the build differs from the design, §10 wins.
Origin: show which quest each other player has selected, as an extra leading arrow; grow
that into a map layer with pings and native custom marks.

| | Feature | Solo | Co-op transport |
|---|---|---|---|
| E | **Point spots** — engine map spots at a bare position | yes | — |
| M | **Map marks** — engine-owned marks: place, edit, remove, select; saved with the game | yes | `MAP_MARK` (new slot) |
| A | **Pings on the map** — `PLAYER_TAG` drawn on the map and minimap; the tag key pings from the PDA map | — | `PLAYER_TAG` (unchanged) |
| B | **Party focus** — another player's selected task or mark gets an arrow in that player's colour | — | `MAP_MARK` |

E and M are an engine feature that also works solo; co-op replicates it in C++. Lua gets the
right-click UI and a mod-facing API, not the state.

---

## 1. Current state

- **Selected task is per machine and unsynced.** `g_active_task_id` is a plain global
  (`GametaskManager.cpp:22`); the PDA list (`ui/UISecondTaskWnd.cpp:315`) and a map-spot click
  (`ui/UIMapWnd.cpp:1173`) call `SetActiveTask` with no callback. Lua can set it
  (`db.actor:set_active_task`) and test it (`is_active_task`), but cannot read it.
- **The task list is shared.** Tasks replicate by string id (`TASK_UPDATE`, `JOIN_TASK_BULK`),
  except `xrr_local_tasks` entries. Each machine resolves the target itself
  (`xrr_resolve_task_anchor`, `xrr_net_client.script:367`), so "player X's selected task" is a
  task id every machine holds with its own `LinkedMapLocation`.
- **Any given task becomes the active one.** `GiveGameTaskToActor` calls `SetActiveTask`
  unconditionally (`GametaskManager.cpp:123`, unchanged since the 1.5.1 import). A replicated
  give runs it on every machine, so when anyone takes a task, everyone's selection moves to it.
  `UpdateActiveTask` (`:214-222`) re-picks the first in-progress task whenever none is active,
  so `g_active_task_id` is never empty while tasks exist. Vanilla behaviour; stays (§7.6).
- **One arrow is a vanilla policy, not an engine limit.** Each `CMapLocation` has its own
  pointer windows and `ePointerEnabled` flag. `CGameTaskManager::UpdateTasks` calls
  `DisableAllPointers()` (`:167`) every frame and re-enables only the active task's
  `LinkedMapLocation` (`:196-204`). The arrow texture/colour comes from the spot type's
  `pointer=` attribute (`quest_pointer` white, `quest_pointer2` yellow) and is drawn only while
  the spot is **off the visible map area** (`NeedShowPointer`, `UIMap.cpp:253`, `:759`).
- **A spot needs a live object.** `CMapLocation` is actual only while `m_owner_se_object` exists
  (`map_location.cpp:338`); otherwise `CMapManager::Update` destroys it (`map_manager.cpp:308`).
  There is no position-only spot and no Lua user-mark API (`AddUserLocation` is commented out,
  `map_manager_script.cpp:15`). Today every bare-position mark mints an entity: PAW's host-only
  `script_zone` (nil on a peer, seed traffic, off-level gap, orphan anchors), or squad sync's
  peer-local `xrr_squad_beacon` (a known id squatter, `xrr_lease_survives_host_reload.md:47`).
- **Pings exist, HUD only.** `PLAYER_TAG` (`sync/xrr_tag_sync.cpp:73-90`) carries owner, nick,
  kind (entity `host_id` / spot `level_name + vec3`), hostile flag and duration; the host relays
  it. `ui/xrr_tag_render.cpp` draws it in 3D only, and expiry and death-drop live in that render
  pass (`:162-194`). Spot tags for another level are relayed but not applied (`:189-210`). The
  key is handled only in-world (`ActorInput.cpp:183`).
- **Players have no colour.** Other players are on the map as `xrr_player_location`
  (`map_spots_xrr.xml`), one orange heading arrow for everyone (`net/xrr_net_manager.cpp:978`).

---

## 2. Classification

| # | Change | Class |
|---|---|---|
| E1 | Ownerless point map location | engine extension (new code; vanilla paths unchanged) |
| E2 | Sticky-pointer pass after `UpdateTasks` | engine extension |
| E3 | Tag key on the PDA | engine seam, guarded on session-active |
| M | Map mark manager + save + Lua API | engine feature, solo and co-op |
| M-net, A, B | `MAP_MARK` replication, pings on the map, party focus | xrRazom co-op |
| P | PAW switched off in sessions | mod patch (§6) |

No mod-facing seam (world m_data manifest, use intents) is used: those are for mods. Marks are
engine state and replicate through their own message.

---

## 3. Engine primitives

### 3.1 E1 — point spots

`CPointMapLocation`, a `CMapLocation` subclass (precedent: `CRelationMapLocation`,
`map_location.h:126-148`) holding a fixed `level_name + Fvector` and the id of what it renders
(mark id, or ping owner). `Update()` (virtual) sets `m_cached.m_Actuality`,
`m_cached.m_LevelName`, `m_position_global` and `m_cached.m_Position` from the stored values. The
remaining non-virtual paths are null-owner safe: the ctor's `objects().object(0xFFFF, true)` is
NULL, `CalcPosition` / `CalcDirection` / `CalcLevelName` are no-ops or neutral for it, and
`UpdateSpot` already guards a null owner (`map_location.cpp:365`, `:370`, `:448`).

- **Own add path.** `AddMapLocation` `xr_new`s the base class and raises
  `actor_map_location_added` (`map_manager.cpp:123-131`), which mods consume and persist
  (Tactical Compass `tc_markers.script:125-129`, Wearable Devices `wd_map_spots.script`). Point
  spots go through `CMapManager::AddPointLocation(spot_type, level, pos, owner_id)`, which pushes
  the key and raises nothing.
- **Id 0xFFFF.** `object_id` is `0xFFFF` (no object has it), so object destruction never removes
  a point spot. `RemoveMapLocationByObjectID` and `RemoveAllMapLocationsById`
  (`map_manager.cpp:184-212`) early-return for `0xFFFF`, so a mod's
  `level.map_remove_all_object_spots(65535)` cannot wipe marks and pings. Behaviour-identical for
  vanilla, which never has that id.
- **No cached pointers.** The engine destroys locations behind any holder: on non-actuality
  (`:308-315`, freed next frame at `:293`), on level teardown (`~CMapManager`,
  `SLocationKey::destroy` `:79-82`), and on task completion/retarget
  (`RemoveMapLocation(CMapLocation*)` `:214-227`). So nothing holds a `CMapLocation*` across
  frames. A point spot is found by scanning the map manager for `(type, 0xFFFF, owner_id)` —
  a few hundred entries at most — and a task's spot through `LinkedMapLocation()` each time.
- **No `eTTL`.** Expiry is done by the owner (ping/mark code), which removes the spot itself
  before anything else could. The marks spot XML carries no `store=` attribute: `LoadSpot` sets
  `eSerailizable` from it (`map_location.cpp:109-113`), and `SLocationKey::load` would then
  re-create the spot as a base `CMapLocation` with id 0xFFFF.
- **Clicks.** `ActivatePropertiesBox` (`UIMapWnd.cpp:699-754`) and `SpotSelected` (`:1161-1181`)
  have the `CMapLocation*` in hand before any Lua dispatch. For a point spot:
  - left-click: the engine selects the mark itself (§4.1) — no Lua round trip;
  - right-click: raises `on_map_mark_right_click(mark_id, map_table)` for the menu, and
    **returns before the empty-map Lua dispatch** (PAW's `on_map_right_click` keys on
    `object_id == 65535`).
- **Spots under the cursor.** `GatherSpotsUnderCursor` dedups by object id (`UIMapWnd.cpp:668-671`),
  which would collapse overlapping marks and pings into one; it dedups point spots by location.
- **Hint text** goes through `CStringTable().translate` (`map_location.cpp:648`): a mark text that
  equals a string-table id shows its translation. Accepted.
- **Limit:** the cross-level minimap arrow (`map_location.cpp:448`) needs an owner object, so a
  point spot on another level shows no minimap arrow. Its PDA-map spot still shows on that
  level's map.

### 3.2 E2 — sticky pointers

A set of targets whose pointer (with an optional tint) survives `UpdateTasks`. Entries are
**ids, not pointers**: `task <id>`, `mark <id>`, `ping <owner>`, each with an ARGB. The pass
resolves each to its location (§3.1), enables the pointer and applies the tint. A location that
leaves the set, or whose spot visuals are reloaded (`ReloadSpots`, `map_manager.cpp:327-334`,
on options/locale change), takes its colour back from the spot type; the pass re-tints it next
frame. The tint survives the per-frame alpha: `UpdateSpotPointer` uses `subst_alpha`
(`map_location.cpp:572-583`).

It runs right after `UpdateTasks()` in both callers (`Level.cpp:1049`, `HUDManager.cpp:162`) —
not inside it: `:170` returns early when there are no tasks.

**Threads.** With `mt_TaskManager` the pass runs on the game thread
(`EngineThreading.cpp:253` → `HUDManager.cpp:161-162`), sequentially with `CMapManager::Update`
(seqParallel, `EngineThreading.cpp:281-284`); network handlers run on the main thread. So:

- The main thread builds the set and publishes it by snapshot swap; the pass reads only the
  published snapshot.
- `g_active_task_id` is written on the game thread (`SetTaskState` `:144`,
  `UpdateActiveTask` `:217-221`). The pass compares it with the last value it saw and publishes
  a "changed" flag; the main thread reads the flag and sends FOCUS (§4.4).
- Creating and destroying locations, and every network send, stay on the main thread.

### 3.3 E3 — tag key on the PDA

Every mouse button except the first three arrives at an open dialog as a key code:
`CLevel::IR_OnMousePress` maps buttons to `MOUSE_1..MOUSE_8` (`Level_input.cpp:89`), and
`CDialogHolder::IR_UIOnKeyboardPress` (`src/xrGame/UIDialogHolder.cpp:311-337`) tries a UI mouse
action only for `MOUSE_1..3`, then hands every code to `OnKeyboardAction`. So the tag key works on
the map whether it is a keyboard key, a side button (`MOUSE_4..8`) or the middle button (the map
has no `WINDOW_CBUTTON_DOWN` handler, so it falls through). Only LMB/RMB cannot be used: the map
owns them.

The hook goes in `CUIPdaWnd::OnKeyboardAction` (`ui/UIPdaWnd.cpp:511`), before it branches:
with the 3D PDA on (`AF_3D_PDA`) keys go to `CPda::Action` and never reach the map window. When
the action is `kXRR_TAG`, a session is active and the map tab is shown
(`m_pActiveDialog == pUITaskWnd`), it calls the map's ping-at-cursor and consumes the key. The
cursor → world conversion is factored out of `AddRightClickMapProperties` (`UIMapWnd.cpp:775-953`:
level name, position with a raycast on the current level, `lvid`, `gvid`). Over an object spot
(NPC, stash) it sends an entity tag for that id; otherwise a spot tag.

---

## 4. Features

### 4.1 M — map marks (engine, solo and co-op)

**Manager:** `CMapMarkManager`, game-global, owning `mark id (u32) → { level, pos, icon u8,
text ≤ 64, owner u64, argb }`, the next id, and the locally selected mark. Icon is an index into
a small set of vanilla map-spot textures (pin, danger, stash, camp, target), one spot type each in
a marks spot XML (injected like `map_spots_xrr.xml`), each with `pointer="quest_pointer"`.

**Lifetime.**

- The board is cleared when the a-life world is unloaded or reloaded
  (`alife_storage_manager.cpp:224-225`) and on a new game, which never runs the load step; it is
  filled only by the load step below.
- Spots are not owned state. On level entry the manager adds one point spot per mark on that
  level; level teardown destroys them with `CMapManager`. A level change is an autosave plus an
  a-life reload (`alife_update_manager.cpp:429`), so the board comes back from `m_data`.

**Save, without touching the save format.** The manager writes its board into vanilla's own
open-ended Lua save, `m_data` (`<save>.scoc`):

- Save: in `CALifeStorageManager::save`, right before the engine calls
  `alife_storage_manager.CALifeStorageManager_before_save` (`alife_storage_manager.cpp:76`),
  which raises `save_state` and encodes `m_data` without resetting it, the manager sets
  `m_data.map_marks` through `alife_storage_manager.get_state()`.
- Load: in `CALifeStorageManager::load`, right after the engine calls
  `CALifeStorageManager_load` (`:137`), which replaces `m_data` wholesale, the manager reads it.
- Unknown keys are ignored, so a save stays loadable without the feature, and Anomaly's own
  handling of `.scoc` (deletion in `ui_load_dialog.script:36-38`, ironman) covers it. GAMMA's
  "Alife fixes" override of `alife_storage_manager.script` keeps the same structure. Moving it
  into an engine save chunk later changes nothing else. It depends on `USE_MARSHAL`, which
  Anomaly ships on.

The `.xrr_peers` sidecar is not used: it holds peer state and is deleted when no peer record
exists (`xrr_peer_db.cpp:273-278`).

**Lua API** (mods and the UI): `map_marks.add(level, pos, icon, text, argb) → id`,
`map_marks.change(id, …)`, `map_marks.remove(id)`, `map_marks.select(id)`, `map_marks.get(id)`,
`map_marks.list()`. In co-op the mutating calls become requests to the host (§4.2); the manager
applies the host's answer.

**UI** (PDA map):

- Right-click empty map → "Place mark" → dialog (icon, text, colour) — Lua.
- Right-click a mark (`on_map_mark_right_click`) → Edit / Remove / Select — Lua menu over the API.
- Left-click a mark → the engine selects it in `SpotSelected`, mirroring a task-spot click.
- **Select:** the mark gets my arrow (E2) and the active task's arrow is suppressed while a mark
  is selected — one arrow, like selecting a task. The task stays active in the engine (it is
  never empty while tasks exist, §1). A change of `g_active_task_id` (task clicked, given, or
  completed) clears the mark selection.

### 4.2 M-net — `MAP_MARK` (co-op)

One slot in `net/xrr_msg_table.h` (section *Map / PDA / notifications*, join-flow 0), leading
sub-action byte:

| Sub | Payload | Direction |
|---|---|---|
| `UPSERT` | mark record (id 0 = new) | peer → host request; host → all |
| `REMOVE` | mark id | peer → host request; host → all |
| `SNAPSHOT` | next id + every record | host → one ready joiner, once, after `JOIN_PRE_COMPLETE` |
| `FOCUS` | kind u8 (0 none / 1 task / 2 mark), id str | peer → host; host → all with owner prepended |

- **Code:** writers are free functions `xrr_map_mark_send_*` in `sync/xrr_map_mark_sync.{h,cpp}`,
  the reader is a `dispatch_one` case in `xrr_net_rpc.cpp` calling that module's handler. No Lua
  handler: the manager is C++.
- **Authority:** the host mints ids, applies and broadcasts; a peer's request changes nothing
  locally until the host's `UPSERT`/`REMOVE` comes back. Any player can edit or remove any mark;
  last write at the host wins. All marks are shared; there are no private marks.
- **Owner:** never written by a peer. On every relayed leg the host stamps it from the
  connection (`netid_by_conn`, as `SCRIPT_EVENT` does) and re-serializes; the host's own owner is
  `0`, as in `PLAYER_TAG` (`xrr_tag_sync.cpp:138`). `route_any_to_any` relays raw payloads
  (`xrr_net_manager.cpp:1097-1113`), so FOCUS is not sent through it.
- **Join:** `SNAPSHOT` and every player's FOCUS go to a joiner from `sync_join_all`
  (`xrr_player_manager.cpp:86-107`), which level transitions re-run (`clear_ready`,
  `xrr_net_level_change.cpp:516`, `:701`). Join-flow 0 messages are held until the world is live
  (`xrr_net_rpc.cpp:660-690`).
- **Peers do not own the board.** On a peer in a session the manager ignores the board in its
  own `m_data` on load and waits for `SNAPSHOT`, so a transition reload cannot resurrect a stale
  board. Their autosaves may still carry a copy; it is never read in a session.
- Cap: 256 marks; past it a placement is refused, not truncated.
- No protocol bump: a new row changes the table fingerprint.

### 4.3 A — pings on the map (co-op)

- Each applied `PLAYER_TAG` also adds a map spot: an entity tag adds `xrr_ping_location` on the
  local id of `host_id`; a spot tag adds a point spot. Tint = the owner's colour, hint = nick.
- **Lifetime moves out of the render pass.** Expiry and death-drop run in a main-thread tag
  update, which removes the map spot and the 3D tag together; the render pass only reads. Also
  removed on REMOVE, level change and session end.
- An entity ping on an object this machine does not have shows no map spot there (`Update()`
  needs the object, `map_location.cpp:338`). Accepted: the ping is about something near the
  pinger, and the 3D tag behaves the same way.
- Spot tags for another level are applied **to the map only**, not to the 3D overlay.
- The tag key pings from the PDA map (E3). No context-menu entry.
- A new ping's arrow is on for a few seconds (E2 entry `ping <owner>`), so an off-screen ping is
  findable.

### 4.4 B — party focus (co-op)

**Detect:** the E2 pass flags a change of `g_active_task_id` (§3.2); mark selection changes on
the main thread. The main thread then sends FOCUS. The "last sent" value is reset on every world
entry, so a player re-announces after a join or transition.

**After a join** selections differ at once: `JOIN_TASK_BULK` gives run `SetActiveTask` per task
(`GametaskManager.cpp:123`), so a joiner's active task is the last one in the bulk, not the
host's. The joiner's first FOCUS goes out right after join, and the host's arrives in the join
set, so both see each other's arrows from the start.

**Render**, per other player:

- **Task focus → the task's own arrow, tinted.** The task id resolves locally to its
  `LinkedMapLocation()`; it goes into the E2 set in that player's colour. No extra icon: the
  vanilla quest arrow, recoloured.
- If it is also my active task (and I have no mark selected), my vanilla colour wins.
- Two other players on one task share one arrow; the lower palette index wins. The spot's hint
  is the task's own and is not changed.
- Nothing when the task has no map location, its spot type has no `pointer=`, or it is
  local/absent here.
- **Mark focus →** that mark's arrow, tinted the same way.
- Re-resolved every pass, so a retargeted, completed or removed target simply drops out.

Later in a session, a give moves everyone's selection (§1), so arrows converge until someone
picks a different task or mark again.

---

## 5. Player colour and identification

A fixed palette of ~6 distinct colours. The host is index 0; a peer gets the lowest free index
on its first join, stored in its PeerDb record so a rejoiner keeps its colour
(`XrrPlayerManager::m_peers` reorders on rejoin, so join order is not stable). The host sends
the index with the player registry, so every machine agrees. It is shown on surfaces xrRazom
owns, so no mod can take it away:

1. the `xrr_player_location` map arrow — the anchor: "the green arrow on the map is Ivan";
2. pings (map spot and 3D tag) and focus arrows;
3. the nick in chat (`ui/xrr_chat_render.cpp`) and on the 3D tag;
4. marks default to their author's colour.

The party HUD is left out for now: it is built on the companion UI, which mods replace. A
colour swatch there belongs with
[party_hud_player_distinction_options.md](party_hud_player_distinction_options.md).

---

## 6. PAW

Marks replace PAW's purpose: placeable map pins and a selectable waypoint. PAW is switched off in
co-op sessions, and this supersedes [xrr_paw_shared_pins.md](xrr_paw_shared_pins.md).

Disabling PAW breaks no other GAMMA mod. Its readers guard the global and carry their own copies
of the Catspaw util libraries:

| Mod | Use of PAW | Guarded |
|---|---|---|
| Fair Fast Travel 2.7+ | `paw.valid_travel_target` (`game_fast_travel.script:801`, `:898`) | `paw and …` |
| Milspec PDA (kill tracker) | PAW body icons (`ish_kill_tracker.script:263`) | `if paw and …` |
| Interaction Dot Marks | `paw` patches (`dotmarks_main.script:421`) | `if paw and …` |

All three ship their own `utils_catspaw_mapspots` / `utils_catspaw_hudmarks`.

**Why off, not patched:** in a session a peer's free pins silently fail, pins stay on one machine
and are lost on rejoin, a ping mints ~300 `script_zone`s that replicate as seed traffic, and its
empty-map menu and waypoint arrow compete with marks. Solo play is untouched.

**Switch-off** (`xrr_patch_paw`, PAW line numbers in `tasks_placeable_waypoints.script`):

- Runs from the patch's `on_game_start` on **every world load** when a session is starting —
  `XrrWillHost()` on the host, a joining peer on the peer — not behind the per-boot `_applied`
  guard. File order puts PAW's `on_game_start` first (`axr_main.script:317-333`), so its
  callbacks are registered by then.
- Calls PAW's `unregister_all_callbacks()` (`:5472`).
- Also unregisters `on_option_change` (`:2690`) and `on_localization_change` (`:5468`), which
  PAW registers outside that function (`:5524-5525`). `on_option_change` →
  `mcm_reload_general_settings` (`:2717`, `:2461-2467`) re-reads `paw_enabled` from MCM and calls
  `on_game_start()` → `register_all_callbacks()` on an off→on edge, so leaving it registered would
  bring PAW back mid-session. It is the only re-registration path.
- Sets `paw_enabled = false` (`:81`, PAW's own kill switch): `tick` (`:2792-2795`) and
  `actor_on_first_update` (`:5324-5327`) check it.
- Nothing is re-registered. `m_data` is encoded and decoded as a whole
  (`alife_storage_manager.script:214`, `:266`), so `m_data.pawsys` round-trips untouched with no
  PAW save hook — exactly PAW's own disabled mode — and continuing the save solo brings PAW back
  with the player's pins. Re-registering `save_state` would run `script_zone_cleanup(true)`
  (`:5297`, `:1247-1270`) on every save: alife releases on a peer.
- Player-facing: one line on the host's and peer's screen at session start ("PAW is disabled in
  co-op; use map marks"); `SUPPORT_STATUS.md` and the hosting guide say so.
- A PAW waypoint task already in a save stays in the host's task list as a local task, as today.
  `xrr_patch_paw`'s existing wraps (local waypoint task, avatars as targets) stay for that case.
- Converting existing PAW pins into marks is possible later but is not part of this design.

---

## 7. Decisions

1. **Anchor:** ownerless point spots (E1). No entity minted, no id-pool cost.
2. **PAW:** replaced by marks; the shared-pins design is superseded.
3. **Arrow shape:** vanilla `quest_pointer`, tinted per player. Identification through §5.
4. **Focus look:** the task's own vanilla arrow, tinted to the player's colour.
5. **Marks persist** in the save, via `m_data` written by the engine (§4.1).
6. **Task auto-select stays vanilla.**
7. **Engine-native state and transport:** no world m_data manifest, no use intents.
8. **All marks are shared in co-op.**
9. **PAW is switched off in every co-op session** (host and peer) and documented; solo untouched
   (§6).

---

## 8. Commits (in order)

1. E1 + E2 — point spots (own add path, 0xFFFF guards, click intercepts, cursor dedup), sticky
   pointers with snapshot swap (`check-cpp`).
2. M — `CMapMarkManager`, lifetime, `m_data` save/load, Lua API, PDA UI (solo).
3. M-net — `MAP_MARK` `UPSERT`/`REMOVE`/`SNAPSHOT`.
4. Colour palette in PeerDb + `xrr_player_location` tint.
5. A + E3 — tag lifetime off the render pass, pings on the map, tag key on the PDA.
6. B — `MAP_MARK` `FOCUS` and focus arrows.
7. P — `xrr_patch_paw` session switch-off (mod patch, its own commit).
8. Docs: `lua_api.md` / `modding_guide.md` (marks API), `SUPPORT_STATUS.md` + hosting guide
   (PAW), `xrr_paw_shared_pins.md` → superseded in `docs/README.md`.

**Test checkpoints.** Commit 1 has no consumer and commit 8 is docs, so in-game tests group by
what a player can see. Each commit waits for its checkpoint to pass.

| Checkpoint | Commits | Observable | Gates (§9) |
|---|---|---|---|
| T1 | 1 + 2 | solo marks: place, edit, select (arrow via E2), save/load, level change | 1-4, 15-18, 21 |
| T2 | 3 | co-op marks on host + peer | 5-7 |
| T3 | 4 | other players' map arrows in their palette colour, kept on rejoin | 7 (colour) |
| T4 | 5 | pings on the map; tag key in the PDA | 14 |
| T5 | 6 | party focus arrows (needs T3's colours) | 8-13 |
| T6 | 7 | PAW off in sessions, back in solo | 19-20 |

---

## 9. Verification gates (solo; host + 1 peer; 2 peers for colours)

Gates 8-13 run twice: `mt_task_manager 0` and `1`.

| # | Scenario | Expect |
|---|---|---|
| 1 | Solo: place, edit, select, remove marks on this and another level; save, reload; change level | marks and their arrow survive; nothing minted (`alife` object count unchanged) |
| 2 | Solo: load an old save; load a marks save with the feature removed | no marks / save loads cleanly |
| 3 | Solo: new game after a game with marks | no marks |
| 4 | Delete a save from the load menu | its marks go with its `.scoc` |
| 5 | Co-op: peer places, edits, removes a mark; host removes a peer's mark | consistent on both |
| 6 | Host saves with peer marks, continues solo | peer-placed marks present |
| 7 | Peer rejoins; peer goes through a level transition | full board from `SNAPSHOT`; no stale board from the peer's own save; same colour after rejoin |
| 8 | Peer joins | each sees the other's focus arrow at once (selections differ after the join bulk) |
| 9 | Peer selects task X, host has Y | host sees X's arrow in the peer's colour; peer sees Y's in the host's |
| 10 | Both on X; then host takes a new task | one vanilla arrow; then both move to the new task, no focus arrows until someone reselects |
| 11 | Player with no tasks | still sees others' focus arrows |
| 12 | Peer selects a mark | peer's task arrow replaced by the mark's; host sees the mark's arrow in the peer's colour; peer clicks a task → mark selection cleared |
| 13 | Focused task completes / is retargeted; focused mark removed | arrow drops or follows; no crash |
| 14 | Tag key (keyboard, side button, middle button) on the PDA map, 2D and 3D PDA, over empty map / an NPC spot / another level's map | spot / entity / off-level ping on both maps, owner colour, gone after the duration, also with the 3D tags not drawn |
| 15 | NPCs die and objects are released near marks and pings; a mod calls `map_remove_all_object_spots(65535)` | no point spot disappears |
| 16 | Overlapping marks; right-click | every mark listed |
| 17 | Change options or language with a tinted arrow on screen | tint restored next frame |
| 18 | Right-click a mark with PAW installed (solo) | only the marks menu opens |
| 19 | Host and peer start a session with PAW installed; toggle PAW's MCM enable off/on | PAW keys, menu, HUD pins and pings stay inert on both; the switch-off line shows |
| 20 | Save in co-op, continue solo | PAW active again with the player's earlier pins |
| 21 | Solo with marks unused | single vanilla arrow; `m_data` gains only an empty or absent `map_marks` |

---

## 10. As built

Deviations from the sections above:

- **Focus look (§4.4, decisions 3–4).** Anomaly's `quest_pointer` texture is red, so a tint only
  darkens it and other players' arrows were near-invisible. Focus uses its own spot type,
  `xrr_focus_location`: a blinking selection frame in the player's colour on the focused target,
  plus a white copy of the vanilla arrow (`ui_xrr_map_pointer.dds`) that does take the tint.
  It follows a focused target to another level.
- **Colour transport (§5).** The index goes out in its own `PLAYER_ROSTER` message (host → all on
  every join, netid + palette index), not inside the player registry.
- **Colour surfaces (§5).** Only the map arrow, focus frame and arrow, ping arrows and mark
  defaults are coloured. Ping icons reuse the 3D world-ping icons and stay untinted, so map and
  world pings read the same; the chat nick and 3D tag are not coloured.
- **Icons and palette** are config, not code: `system.ltx` `[map_marks]`
  (`mod_system_xrr_map_marks.ltx`), so a mod can append icons and colours.
- **Marks load.** `MapMarks().load()` runs inside the a-life load, before the registries
  `MapManager().Locations()` depends on exist; it only marks the spots dirty, and `CLevel::OnFrame`
  rebuilds them.

Known limits:

- The alpha byte of a mark's `argb` is ignored.
- A peer's add the host refuses (board full, unknown icon, empty level, invalid position) is dropped silently.
- A PAW waypoint task from the save stays, dormant, in the host's task list during a session.
