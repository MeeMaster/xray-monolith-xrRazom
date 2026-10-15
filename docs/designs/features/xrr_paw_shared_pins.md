# Shared PAW map pins — design

Status: **superseded** by [xrr_coop_map_marks.md](xrr_coop_map_marks.md): PAW is switched off in
co-op sessions and shared map marks replace its pins. Never implemented.
Mod: `330- Personal Adjustable Waypoint - Catspaw` (PAW 2.4.3, rel 20260517), script
`tasks_placeable_waypoints.script` (cited below as `twp:<line>`).

Scope agreed with the user: **map pins only.** The PAW waypoint stays a local task
(`xrr_local_tasks`, [xrr_patch_paw.script:56](../../../xrRazom/gamedata/scripts/xrr_patch_paw.script:56))
and is left for later. Map "ping" (`ping_area_around`) is out of scope.

---

## 1. Goal

One pin board for the whole session, owned by the host:

- every pin any player places is visible to every player, with its icon, name, text and colours;
- any player can edit or delete any pin (PAW's own lock still applies);
- the board survives in the host's save and reaches a joining peer;
- every machine renders the board through **its own PAW**, so PAW's whole pin UI (menu,
  settings window, HUD pin, label) works everywhere.

The host's PAW owns all pins, including the ones peers placed: its save, temp-pin expiry and
clear-on-death act on them. That is intended.

---

## 2. Current state

| | Host | Peer |
|---|---|---|
| Pin at an empty map position (right-click, quick pin on self) | works, host-only | **silently fails** |
| Pin on an existing object (NPC, stash, smart, reticle tag) | works, host-only | works, peer-only |
| Pins after a rejoin | kept (host save) | lost |
| Seen by others | never | never |

- **Peer free placement fails.** PAW anchors every free-position pin on a `script_zone` it mints
  in `register_script_zone` (`twp:1181`). On a peer `_G.alife_create` returns nil
  ([xrr_patch_client.script:137](../../../xrRazom/gamedata/scripts/xrr_patch_client.script:137)),
  so `on_map_right_click` (`twp:5030`) bails before any menu opens.
- **Host pins are invisible to peers.** The spot seam forwards only the smart-terrain, role and
  stash families ([xrr_pda_sync.cpp:58](../../../src/xrGame/xrRazom/sync/xrr_pda_sync.cpp:58));
  PAW icons match none of them. The anchor entity itself does replicate (§3).
- **A spot category is the wrong layer** (decided with the user): a bare map spot on a peer is not
  a PAW pin — no delete, edit, colours or HUD pin, since PAW's UI keys off `pins[id]` — and pins
  can use any map-spot icon, including a converted stash's own `treasure` spot.

---

## 3. Anchor delivery (investigated)

A pin needs its anchor entity to exist on every machine under the same id. The host's
`script_zone` is seed-eligible (parentless, runtime-minted, `flCanSave`;
[`xrr_is_static_world_seed_se`](../../../src/xrGame/xrRazom/sync/xrr_world_seed.cpp:34)) and
reaches peers through the world seed:

- **At join:** the seed walk covers every eligible object, offline and on any level.
- **Mid-session:** the delta fires from the **online** hook
  ([xrr_world_objects.cpp:222](../../../src/xrGame/xrRazom/sync/xrr_world_objects.cpp:222)).
  That is deliberate: by `net_Spawn` the creator has finished writing the CSE, and the
  `s_host_seeded` set dedups re-onlines
  ([xrr_world_seed.cpp:241](../../../src/xrGame/xrRazom/sync/xrr_world_seed.cpp:241)).

**Same level — no gap.** `script_zone` is a `CSE_ALifeSpaceRestrictor`, which never switches
offline and is onlined unconditionally on the active level
([xrr_dyn_anomaly_seed_migration.md §12.1](../world/xrr_dyn_anomaly_seed_migration.md)). The
session is same-level by construction. Measured: zone minted 19:10:10.132, delta out
19:10:10.137 ([xrr_task_replication_guards.md §3.1](xrr_task_replication_guards.md)).

**Another level — real gap.** The PDA's right-click works on any level's map and resolves
`lvid`/`gvid` there ([UIMapWnd.cpp:859-945](../../../src/xrGame/ui/UIMapWnd.cpp:859)). A zone
minted on another level stays offline on the host, so no delta fires until the party travels
there; a connected peer lacks it until then or until it rejoins.

This is not PAW-specific: it breaks the seed's contract (peer registry == host registry) for any
fixture a mod creates off-level mid-session. It gets a structural fix (G1).

A second latent defect sits on the same path: the peer's delta apply calls `add_online`
unconditionally ([xrr_world_seed.cpp:486](../../../src/xrGame/xrRazom/sync/xrr_world_seed.cpp:486)).
Harmless today, since every delta is for an object on the active level; wrong once G1 sends
off-level ones.

---

## 4. Classification

| # | Change | Class |
|---|---|---|
| G1 | Seed delta for fixtures created off the active level | general gap, structural |
| G2 | Script callback when a world-manifest key is applied on a peer | general gap, structural |
| P | Host-owned pin board in `xrr_patch_paw` | mod patch |

No new `XrrMsgType`, no payload change, no protocol bump. P rides two existing general rails:
the world m_data manifest (host → peers, with join replay) and `xrr_use_intent` (peer → host).

---

## 5. Design

### 5.1 G1 — off-level seed announce

**Host.** In `CALifeSimulatorBase::spawn_item`'s registration branch
([alife_simulator_base.cpp:141](../../../src/xrGame/alife_simulator_base.cpp:141)), call a new
bridge function that, on a host with active peers, records `{id, section}` in a pending list.
Lua's `alife_create(sec, pos, lvid, gvid)` reaches this branch: the binding
`CALifeSimulator__spawn_item` calls `spawn_item`, whose `registration` defaults to `true`
([alife_simulator_base.h:122](../../../src/xrGame/alife_simulator_base.h:122)).
`xrr::worldseed::tick()` drains it on the next tick. For each entry still present with the same
section, seed-eligible, offline, and on a level other than the active one, it calls
`xrr_send_world_seed_delta`.

- **Why defer one tick:** the creator writes the CSE synchronously after `alife_create`
  returns, so the next tick sees it complete — the same guarantee the online hook relies on.
- **Why section-fingerprinted:** ids recycle within a tick window
  (deferred id-keyed queue rule).
- **Same-level creations are skipped:** the online hook already covers them.
- **No double send:** a saveable fixture lands in `s_host_seeded`, so its later online on
  arrival stays quiet; the peer keeps it across the transition autosave
  ([xrr_seed_transition_skip.md §2](../world/xrr_seed_transition_skip.md)).
- **Release** already works for offline objects: `STATIC_RELEASED` fires from
  `xrr_on_alife_entity_release` for every seed-eligible release.

**Peer.** In `apply_seed_entries`, gate `add_online` on the entity's game vertex being on the
active level. An off-level fixture registers offline and the peer's own a-life onlines it on
arrival.

### 5.2 G2 — world-manifest apply callback

`xrr_world_mdata_apply` ([xrr_world_mdata.script:39](../../../xrRazom/gamedata/scripts/xrr_world_mdata.script:39))
replaces a key with no notification today, and the modding guide (§5.6) documents that. Add
`AddScriptCallback("xrr_on_world_mdata_applied")` and send it with the key after each apply.
Update guide §5.6: "read at the point of use" stays the default; reacting to the callback is
the option for a mod that renders the registry.

### 5.3 P — the pin board

**Key:** `xrr_paw_pins` — `id → record`. `xrr_patch_paw` inserts it into
`xrr_world_mdata.manifest` from `on_game_start`. The rotation reads the manifest once when it
arms, and `TouchWorldMData` refuses an unlisted key. Record fields:
`name, text, icon, colors{a,r,g,b}, custom_colors, locked, hud, show_label, quick`.

Not carried:

- `cleanup` — temp-pin expiry is host housekeeping;
- `oname`, `clsid` — derived from the anchor;
- `label` — a runtime UI object;
- pins with `converted` or `backpack` set — a converted stash already replicates through the
  stash family, and a second `AddMapLocation` would draw a duplicate icon: the engine does not
  dedup ([map_manager.cpp:123](../../../src/xrGame/map_manager.cpp:123)).

**One apply function, both sides:** `apply_pin(id, rec)` and `drop_pin(id)`, built on PAW's own
`init_new_pin` (`twp:1138`), `add_mapspot` / `remove_mapspot` / `change_mapspot` (`twp:895-947`),
`set_pin_colors`, `show_hud_pin` / `hide_hud_pin`, `show_pin_label` and `func_pn_del`
(`twp:1579`). The host runs it for intents; peers run it for reconcile. A peer's `drop_pin`
passes `syscall = true`, or a locked local copy would refuse the board's delete.

#### Host

- **Export.** Rebuild `m_data.xrr_paw_pins` from `tasks_placeable_waypoints.pins` (a module
  global, current after `load_state` reassigns it, `twp:326`), then
  `XrrWorld():TouchWorldMData("xrr_paw_pins")`. The touch diffs bytes, so an unchanged board
  sends nothing. The 5 s rotation is the safety net.
- **Export gating.** Export only while hosting (`XrrIsHosted()`), so a solo save never gains the
  key. Export once when hosting starts too, not only on change: the join push reads live m_data,
  so the board must exist before the first peer's join bulk.
- **Export triggers.** Post-wrap these entry points:
  - `do_paw_action` (`twp:1712`) — every menu action, plus the syscall deletes from
    clear-on-death and temp expiry;
  - `drop_quick_pin` (`twp:1921`) — the reticle-tag path, which bypasses `do_paw_action`;
  - `UIPinSettingsWnd.OnAccept` (`twp:3720`) — writes fields directly.

  All three resolve through the module table at call time, so table wraps intercept them.
  `npc_on_death_callback` is registered by value and can't be wrapped, but it deletes through
  `do_paw_action`.
- **Intents** (`xrr_use_intent.register`). Handlers check the anchor exists, apply, and
  re-export:

  | Verb | `obj_id` | args | Host action |
  |---|---|---|---|
  | `paw:pin_set` | pin id | record | create or update the pin on an existing anchor |
  | `paw:pin_place` | 65535 | placement + record | `register_script_zone(pos, lvid, gvid)`, then `apply_pin` on the new id |
  | `paw:pin_del` | pin id | — | `func_pn_del{id}` without syscall, so a lock refuses it |

  The args codec is a flat string in the patch; every field is a scalar except the ARGB tuple.

#### Peer

- **Reconcile** on `xrr_on_world_mdata_applied("xrr_paw_pins")` and once after PAW's
  `actor_on_first_update` (PAW's `load_state` resets `pins` first). It diffs the board against
  PAW's `pins`:
  - local-only pins are dropped;
  - missing pins are applied;
  - changed fields are applied;
  - a pin whose anchor is absent locally is parked.

  Every mutation runs under an apply flag, so the diff below never echoes it as an intent.
- **Parked pins** retry on the next reconcile and on a 2 s time event that exists only while the
  parked set is non-empty. `script_zone` has no Lua server class, so `server_entity_on_register`
  never fires for it. With G1 an anchor lands at most a tick after its board entry.
- **Peer edits stay optimistic.** PAW mutates its local `pins` as usual. A post-wrap on the same
  three entry points diffs local against the last applied board and sends `pin_set` / `pin_del`
  for the differences. The host's echo then makes local equal the board; last writer at the host
  wins.
- **Housekeeping.** PAW's `syscall` flag means "bypass the lock", not "system-originated": the
  settings window's Delete (`twp:3813`) and `clear_nearby_pins` (`twp:1379`) pass it for user
  actions. So nothing filters on it.
  - Temp-pin expiry is host-only: wrap `temp_pin_cleanup` (`twp:1272`, reached by module lookup
    from `tick` and `actor_on_first_update`) to a no-op on the peer.
  - Clear-on-death flows through as an ordinary `pin_del` intent. The host runs the same clear
    for the same death, so the intent is idempotent, and the host's non-syscall delete still
    refuses a locked pin.
- **Free placement.** PAW's own empty-map flow can't work on a peer: its menu needs an anchor id
  before it opens, and only the host can mint one. The patch registers its own
  `on_map_right_click`; the engine raises it with `object_id == 65535` for empty map, and PAW
  rewrites that field to nil on its failed mint.
  - It adds one menu entry, "Place pin here", and remembers `pos / lvid / gvid` from
    `map_table`.
  - Its `map_spot_menu_property_clicked` handler sends `paw:pin_place` with the current icon
    choice (`pawdata.curr_ico_name`).
  - PAW's ALT+right-click shortcut maps to the same intent.

  The pin appears once the board echoes.

### 5.4 Per-player state that stays local

`pawdata`'s icon-set cursor, `welcome_msg_shown`, PAW's MCM options, and the waypoint
(`placed_waypoint`, the task). A peer can still waypoint a shared pin: its anchor exists
locally, so PAW's own local waypoint works. That is the workaround for peer free-position
waypoints until the waypoint gets its own design.

---

## 6. Decisions (defaults taken; change before implementing if wrong)

1. **HUD-pin and label visibility are shared**, per "same for all". The alternative keeps
   `hud` and `show_label` per viewer: drop them from the record and from the diff.
2. **Temp (auto-tag) pins are shared.** They time out on the host and the board follows.
   Bounded by the manifest cap: 64 KB per key, a few hundred pins.
3. **Converted stash pins are excluded** (§5.3).

---

## 7. Commits

Three commits, in this order; G1 and G2 never mixed with the patch.

1. **G1** — host off-level announce + peer `add_online` level gate (C++, `check-cpp`).
2. **G2** — `xrr_on_world_mdata_applied` callback + guide §5.6.
3. **P** — `xrr_patch_paw.script` (board, intents, reconcile, menu entry) + a
   `SUPPORT_STATUS.md` row update.

---

## 8. Verification gates (host + 1 peer, GAMMA)

| # | Scenario | Expect |
|---|---|---|
| 1 | Host pins an empty spot on the current level | peer sees icon + name within ~1 s |
| 2 | Host pins a spot on **another level's** map | peer sees it without travelling (G1); host log `worldseed delta` for the zone; peer `delta applied` with no `add_online` |
| 3 | Party travels to that level | no second delta (dedup); pin still single on the peer |
| 4 | Peer "Place pin here" on empty map, same and other level | pin appears on both machines |
| 5 | Peer pins an NPC with the reticle | pin on both; NPC dies → pin gone on both |
| 6 | Either side edits text, colour, icon, lock | the other matches; a locked pin refuses the peer's delete |
| 7 | Peer deletes a host pin; host deletes a peer pin | gone on both, anchor released on both |
| 8 | Peer rejoins after pins exist on several levels | full board on first update |
| 9 | Host saves, reloads, peer rejoins | board intact; no duplicate icons |
| 10 | Solo | behaviour identical to unpatched PAW; the save carries no `xrr_paw_pins` key |

---

## 9. Known limits, not addressed

- **Map ping** (`ping_area_around`, cartography mode) mints roughly 300 `script_zone`s per ping.
  Each one near the party already replicates and releases as seed traffic; with G1, a ping on
  another level does too. It is invisible to peers either way. Separate fix.
- **Empty-map right-clicks on the host** mint a temp zone for PAW's menu, which replicates and
  is released on cleanup. Low volume.
- **PAW anchor leak (vanilla PAW).** `script_zones` is not saved, so after a host reload
  deleting a pin no longer releases its anchor (`func_pn_del` only releases zones in that
  table). In co-op each leaked anchor is one more seed entry per join.
- **Brief flicker on a peer edit.** A rotation board that left the host between the peer's
  intent and the host applying it reverts the peer's optimistic change until the echo lands.
  It converges; not a bug.
- **Pins on an object a peer doesn't hold** (e.g. an offline NPC on another level that the
  peer's registry lacks) stay parked until the object arrives.
