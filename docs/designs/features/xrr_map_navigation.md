# Map navigation: fewer steps to an arrow

Status: pieces 2, 3 and 5 built, not run in-game; the mechanism is in
[coop_ui.md](../../guides/coop_ui.md#map-marks) and
[gamma/mods/fair_fast_travel.md](../../gamma/mods/fair_fast_travel.md). Pieces 1 and 4 are on hold
until someone asks for them. The quick mark's shape (shared, one per player, followed by its placer)
stays decided.

Personal Adjustable Waypoint (PAW) was popular in GAMMA because a player could get an arrow to any
spot in one or two clicks, and Fair Fast Travel could then take them there. In co-op PAW is off
([coop_ui.md](../../guides/coop_ui.md#paw-is-off-in-co-op)) and map marks replace it. Marks already
draw the arrow: a selected mark takes the player's arrow through the sticky pointers, routes to other
levels through `CPointMapLocation::RouteTarget`, and hides the active task's arrow
(`CMapMarkManager::hides_active_task`). So what is missing is not an arrow but steps. Today, going
somewhere means: right-click the map, Place mark, fill the dialog, OK, right-click the mark, Select.

This design removes steps. It changes no mechanism the guide describes. It adds a quick mark, a way to
follow an existing map spot, a list, and a debug teleport.

## Order

| # | Piece | State | Wire | Notes |
|---|---|---|---|---|
| 1 | [Quick mark](#1-quick-mark) | on hold | `MAP_MARK` record + proto bump | Shared, one per player, moved on each placement, followed by its placer |
| 2 | [Debug teleport to a mark](#2-debug-teleport-to-a-mark) | built † | none | `DEV_DEBUG` only; in a session it moves the party |
| 3 | [Follow an existing map spot](#3-follow-an-existing-map-spot) | built † | FOCUS kind + proto 149 | Non-creature objects: smart terrains, stashes, level changers |
| 4 | [Mark list](#4-mark-list) | on hold | none | Lua only; after 3 |
| 5 | [Fair Fast Travel to marks](#5-fair-fast-travel-to-marks) | built † | none | A mod patch; lands at `travel_point`, without quick marks |

As built, differing from the text below: `map_marks.travel_point(id)` returns a table
`{ pos, lvid, gvid }`, and on the current level it lands on the mark's AI node, not its raw position.
The travel helper in `xrr_patch_fasttravel.script` moves and drags only; each caller vetoes.
Piece 3 follows on a left-click of a spot with no task, in place of the "Navigate here" menu item,
which was dropped; the followed spot's menu keeps only "Stop following". The creature rule is one
C++ predicate, `CMapMarkManager::followable`. Piece 5
has no quick marks to restrict travel to, so every mark is a target, landing on the AI graph; that
is decided, and travel limited to the player's own marks was declined.

Marks placed through the dialog keep today's behaviour: they are not followed automatically.

## 1. Quick mark

**A quick mark is an ordinary shared mark with a `quick` flag. Each player has at most one. Placing a
new one moves the old one, and the placer follows it.** This keeps the standing decisions (the host
owns the board, every mark is shared, last write wins,
[coop_ui.md](../../guides/coop_ui.md#decisions-that-stand)) and stops quick taps from leaving dead
pins on everyone's map.

### Rules

- **One per owner, enforced by the host.** In `CMapMarkManager::add` on the host, or solo, a quick
  add whose owner already has a quick mark **updates that mark in place**: same id, new level and
  position, the placer's colour, the quick icon, empty text. It goes out as one `UPSERT`; there is no
  remove. A peer cannot enforce this itself: it learns its mark's id only from the host's answer, so a
  peer-side remove-then-add races two quick taps.
- **The id is kept on purpose.** Anyone following that player's quick mark sees it move with them,
  which is what following a teammate's waypoint should mean.
- **A moved mark republishes its arrow.** `CMapMarkManager::put` calls `publish_selection()` when the
  mark it writes is the selected one. `sticky_pointers::publish` stores `hide_active_task` at publish
  time, and until now only `select`, `clear` and `rebuild_spots` republished, because no edit could
  change a mark's level or position. Without this, a followed quick mark moved to a level with no route
  keeps the task arrow hidden while showing none of its own, and the reverse shows both. It applies on
  every machine, through `apply_upsert` → `put`.
- **Naming it keeps it.** `change` (the edit dialog) clears the flag, so a quick mark someone decides
  to keep becomes a normal mark and the next tap creates a new quick mark. A select or deselect does
  not change the flag.
- **It outlives its owner's session.** A player who leaves keeps their quick mark on the board, and
  the same netid finds it again on rejoin (colours rely on the same fact).
- **Board full.** A quick add with no existing quick mark is refused when the board holds 256 marks,
  like any add. A move is never refused for space. `add` checks the board size before
  `xrr_map_mark_forward`, so the quick path skips that check before forwarding; the host checks space
  only after it found no quick mark to move.

### Following it

- **Solo and host:** the quick-place path gets the id back from `add` and calls `select(id)`.
- **Peer:** the id comes with the host's `UPSERT`. The pending state lives in
  `sync/xrr_map_mark_sync.cpp`, not in `map_marks.cpp`: `xrr_map_mark_forward` sets it when it
  forwards a quick add, and `xrr_map_mark_receive` selects an upserted mark that is quick and owned by
  `mgr->get_my_snetid()` while it is set, then clears it. One flag is enough: two quick taps in flight
  both land on the same id. It is cleared on world entry and session reset as well.
- Only a quick add follows. `map_marks.add`, which mods call, never takes the arrow.

### Data

- `SMapMark` (`map_marks.h`) gets `bool quick`.
- **Save:** `CMapMarkManager::save` and `load` write and read a `quick` key in `m_data.map_marks`. An
  old save has no key and loads as normal marks.
- **Wire:** `write_mark` and `read_mark` (`sync/xrr_map_mark_sync.cpp`) carry one more `u8` (flags,
  bit 0 = quick). `UPSERT`, `SNAPSHOT` and peer requests all use them, so the join snapshot carries
  the flag too. This changes an existing payload: bump `XRR_PROTOCOL_VERSION`
  (`xrr_net_handshake.cpp`). No new message slot.
- `host_handle_request` passes the flag into `add`. The owner stays stamped from the connection, so a
  peer cannot move someone else's quick mark. An edit (id ≠ 0) goes to `change`, which ignores the
  peer's flag.

### Placing one

- **A key binding**, `xrr_quick_mark`, unbound by default, declared beside `xrr_tag`
  (`xr_level_controller.*`) and listed in the keybind group by `modxml_xrr_options.script`. Marks work
  solo, so this key works solo as well, unlike the ping key.
  - In the world: `ActorInput.cpp`, the crosshair pick with the ping key's range (0.5 to 400 m). Out
    of range places nothing.
  - On the PDA map: keys there reach `CUIPdaWnd::OnKeyboardAction`, and a mouse-button binding
    reaches `CUIPdaWnd::OnMouseAction`; neither goes through the actor's input. Both get a branch
    beside `TryMapPing`'s, without its session gate. The cursor point comes from
    `CUIMapWnd::CursorWorldPoint`, through a sibling of `PingAtCursor` (which is wired to
    `xrr_tag_place_from_map`).
- **A menu item**, "Quick mark", next to "Place mark" in `on_map_right_click`
  (`xrr_map_marks.script`).

### Config and API

- `[map_marks] quick_icon` (`mod_system_xrr_map_marks.ltx`): the icon index a quick mark uses, from
  the existing append-only `spots` list. The colour is the placer's (`XrrPlayers():MyColor()`, else
  the first palette entry).
- Lua: `map_marks.add_quick(level, pos)` returns what `add` returns and follows the mark.
  `map_marks.get` and `list` gain `quick`. `lua_api.md` documents both, and corrects the `change` and
  `get` rows: a quick mark's level and position can now change under the same id, so a mod that caches
  a mark's position by id must re-read it.
- Strings (eng, rus, ukr): the key name and the menu item.

## 2. Debug teleport to a mark

A mark's menu (`on_map_mark_right_click`) gets a fast-travel item when `DEV_DEBUG` is on, as vanilla
`game_fast_travel` does for any object spot.

- **One travel helper, not a copy.** `xrr_patch_fasttravel.script` today does two things in
  `property_box_clicked_wrapper`: the gathered-party veto (`veto_travel`), and after the move the party
  drag (`SendTeleportAll` / `SendTeleportRequest` under the `sync_teleport` rule). The mark menu
  dispatches through `COnMapMarkMenuClicked`, and `CUIMapWnd::SendMessage` returns before
  `pda.property_box_clicked`, so neither runs for a mark. The wrapper's body becomes one helper in that
  patch, `travel_to(level, pos, lvid, gvid)`: veto, move, drag. The property box and the mark item both
  call it.
- **Same level:** the helper moves the actor to the mark's position.
- **Another level:** `ChangeLevel(pos, lvid, gvid, VEC_ZERO, true)`. In a session this moves the whole
  party: the host's `ChangeLevel` takes everyone, and a peer's is caught by `xrr_intercept_level_change`
  (`net/xrr_net_level_change.cpp`) and becomes `PEER_LEVEL_REQUEST`.
- **Where it lands off-level:** at the nearest game vertex's `level_point()`, with its level vertex.
  A mark placed from another level's map has the cursor's x and z, which may be off the AI mesh or
  inside geometry; vanilla only ever travels to se-object positions. The vertex rule is the one in
  `CUIMapWnd::CursorWorldPoint` (`nearest_game_vertex(level, pos)` in `map_location.cpp`, then the
  vertex's level vertex and height); it moves out of that member into a free function both use, and
  Lua gets it as `map_marks.travel_point(id)` returning `pos, lvid, gvid`.
- No game time passes. Vanilla's debug travel advances time unless `notime` is set; for a debug
  teleport that is not wanted.

**Why marks get no fast-travel item today, and keep it that way.** `CUIMapWnd::ActivatePropertiesBox`
sends a mark only to `AddMarkProperties`; `map_spot_menu_add_property` never fires for it, because
mods read id 65535 as an empty map. Even if it fired, every fast-travel reader (vanilla
`game_fast_travel`, Fair Fast Travel, Limited Fast Travel) resolves the target with
`alife_object(id)` and travels to the se-object's position and vertices. A mark has no se-object by
design ([coop_ui.md](../../guides/coop_ui.md#decisions-that-stand)). There is no structural fix short
of minting objects, so non-debug travel is [piece 5](#5-fair-fast-travel-to-marks).

## 3. Follow an existing map spot

A player can follow a smart terrain, a stash, a level changer or another non-creature object without
placing a mark. Creatures (traders, squads) are left out: a peer holds a creature only after the host
had it online ([world_sync_creatures.md](../../guides/world_sync_creatures.md)), so a creature target
may not exist there. Pings and tasks cover them.

- **Selection becomes a target, not only a mark id:** none, a mark id, or an object id. It is still
  per player, never sent, cleared by a task click or a task change, and saved: `selected` keeps the
  mark id and a new `selected_object` key holds the object id, so an older save loads unchanged.
- **Lua:** `map_marks.selected()` keeps returning the followed mark id, 0 otherwise.
  `map_marks.selected_object()` returns the followed object id, 0 otherwise.
- **The arrow:** an object target gets an object spot of a new type, `xrr_waypoint_location`, added
  on that id through `AddObjectLocation` (no add callback, so mods do not persist it). Its XML carries
  a pointer. The sticky entry is `(xrr_waypoint_location, id)` in the marks source, with the same
  `hides_active_task` rule. Off-level routing is vanilla's object-spot route.
  - Why not the clicked spot's own type: vanilla `map_spots.xml` gives `fast_travel` (smart terrains)
    and `primary_object` no `pointer=`, and trader spots have one only on the minimap. The menu
    handler also receives only the id and the hint, not the spot type.
- **After a load:** the spot has no `store` attribute, so the engine does not persist it.
  `rebuild_spots` re-adds it for an object selection, as it does for marks.
- **When the object is gone:** `CMapManager::OnObjectDestroyNotify` removes the spot and tells
  `CMapMarkManager` nothing. `on_frame` therefore checks that the waypoint spot still exists for the
  followed id and clears the selection when it does not, as when a selected mark is removed.
- **The menu:** "Navigate here" from the existing `map_spot_menu_add_property` registration in
  `xrr_map_marks.script`, offered only when the object is not a creature. The engine already merges
  menus for stacked spots and replays the clicked spot's context (`pda.set_map_spot_context`), so it
  works under overlapping spots.
- **Party focus:** a third kind, `FOCUS_OBJECT`, with the host id as the target text
  (`sync/xrr_map_mark_sync.cpp`: `Focus`, `my_focus`, `focus_target`, `receive_focus`, which today
  drops `kind > FOCUS_MARK`). `focus_target` reads the object's position. A new kind value is a
  payload change: proto bump, shared with piece 1's if they ship together.

**Rejected:** "Navigate here" placing a mark on the object. It puts a shared pin on the board for one
player's private choice, and the same target would then live in two places.

## 4. Mark list

A window on the PDA map tab listing the board's marks (`map_marks.list()`), quick marks by owner, and
after piece 3 the object this player follows. Each row: follow or unfollow, centre the map, edit,
remove. Lua only; a user-driven window, so the no-round-trip rule is not involved.

## 5. Fair Fast Travel to marks

Deferred; build only on request.

Fair Fast Travel lets a player travel to PAW's **quick** pins when `allow_pin_travel` is on in a
travel type's section (`[ftcfg]`, `[bpcfg]`, `[gtcfg]` in `travel_settings.ltx`; on for fast and
guide travel by default). Switching PAW off in co-op took that away. Two facts make a patch larger
than "pass a position instead of an se-object":

- **No hook fires for a mark.** `map_spot_menu_property_clicked` in Fair Fast Travel's
  `game_fast_travel.script` returns on a missing se-object before it sends `on_try_fast_travel`, and
  the trip's tail reads `trip.dest`'s vertices. A mark's click never reaches that function anyway. The
  patch would build the trip and drive Fair Fast Travel's own checks, costs and time advance itself.
- **Pin travel is limited to where the player stood.** PAW's pins are real se-objects, and Fair Fast
  Travel accepts only quick pins (`tasks_placeable_waypoints.valid_travel_target`), because a quick
  pin is dropped at the player's own position and so is known to be in the playable area. A quick mark
  placed at the crosshair or the map cursor has no such guarantee. Parity means travel only to marks
  placed at the player's own position, or a position check before travel.

It stays a dedicated mod patch (`mod_patches/xrr_patch_fair_fast_travel.script`): only Fair Fast
Travel has pin travel.

## Open questions

- Piece 1: the quick-mark key works solo but sits in the "xrRazom Co-op" keybind group. Keep it there
  or give marks a group of their own.
- Piece 1: a quick mark's hint: empty, or the owner's nick, so others can tell whose waypoint it is.
- Piece 3: should a followed object also show in other players' mark lists, or only as their focus
  marker?
- Piece 4: placement on the map tab, and whether active tasks are listed beside marks.

## Testing

Scripted (`tools/xrr_test`) where it can be: the host rule (two quick adds from one owner leave one
mark with the first id; a named quick mark is kept; a full board still moves a quick mark), save and
load of the flag, an old save without the key, the arrow republished when a followed mark moves to
another level. In-game, host + 1 peer: quick key in the world and on the PDA map (keyboard and mouse
button), the peer follows its own quick mark, a mod's `map_marks.add` does not take the arrow, others
see a quick mark move, a rejoin finds the same quick mark, the debug teleport on the same level and on
another level with the party following.
