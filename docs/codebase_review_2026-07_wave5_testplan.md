# Wave 5 (Stages 7+8) — test plan

Wave 5 is behaviour-preserving by construction: every refactor serializes
byte-identically and executes logically identically, with ONE intended
observable change (send_full velocity source — scenario C4). If anything else
differs from the pre-wave build, that is a regression.

Logs:
- Host: `D:\Games\Anomaly xrRazom\appdata\logs\xray_riabk.log`
- Peer (canonical, Sandboxie): `C:\Sandbox\riabk\AnomalyClient\drive\D\Games\Anomaly xrRazom Peer\appdata\logs\xray_riabk.log`
  (never read the unsandboxed `D:\Games\...Peer` copy — stale)

Build: full C++ build (`.\build.ps1`) — this wave touches engine files
(level_script.cpp, stalker_animation_torso.cpp, PhysicsShellHolder.cpp comment)
and ~25 xrRazom C++ files, plus 3 Lua scripts.

---

## S — Solo smoke (wave must be invisible)

**S1. Solo session, 15 min.** New game or existing save, any level. Fight one
NPC squad + one mutant pack, trade once, use PDA map, quicksave/quickload.
- Expected: identical to pre-wave. No `[xrRazom]` errors.
- Grep (host log): `!` prefixed `[xrRazom]` lines — expect none new.

**S2. Solo map spots.** Trigger a quest that adds/removes PDA map spots; if any
mod uses `map_remove_all_object_spots`, exercise it (or skip — the removed seam
was a no-op either way).
- Expected: spots add/remove normally.

---

## C — Co-op smoke over the consolidated paths

Host + 1 peer unless noted. Join into a mid-game save.

**C1. Inventory mutate / trade / container flows (begin_inv_mutate, trade/container
helpers, CONTAINER_DELTA routing).**
Peer: fire a magazine dry, reload (ammo+count mutate), toggle a scope
(addon mutate), repair an item at a workshop (condition + deferred parts
resync), eat a multi-use food item (remaining_uses), move an item ruck↔slot
(slot/place), install an upgrade at a mechanic. Then: trade with an NPC trader
(buy + sell same-section items of differing condition), loot a corpse, put/take
items in an inventory box, "Take All" a stash.
- Expected: host PeerDb tracks every change (rejoin restores the same gear);
  trader stock reconciles without duplicate/vanishing items; corpse/box moves
  replicate.
- Grep (host): `REQUEST_INVENTORY` — expect none (an unknown-pid MUTATE storm
  means a wire regression in INV_ITEM_OP); `[xrRazom] reconcile_trader` counts.

**C2. Relation / goodwill (peer_data_for_conn).**
Peer: complete a quest with a goodwill reward; report rank/rep (kill NPCs);
put on a disguise, get exposed; change true faction if a cf-task is available.
- Expected: host log shows PeerDb writes; peer crosshair colours match host;
  exposure banner fires on peer.
- Grep (host): `PEER_CHARACTER_SELECT`, `RELATION_SYNC` sends; no `netid_by_conn`-
  related drops.

**C3. Achievements / routes / encyclopedia bulks (string-list pair) + info portions.**
Join a save with several achievements/routes/encyclopedia entries unlocked, then
unlock one of each live on BOTH sides (host-origin and peer-origin — exercises
route_any_to_any originator exclusion; with 2 peers, verify the originator does
not receive its own echo).
- Grep (peer): `OnAchievementBulk: applied N`, `OnRouteBulk`, `OnEncyclopediaBulk:
  applied N` — counts must match host state.
- Grep (host): `AchievementEarned: applied`, `RouteOpened: applied`,
  `EncyclopediaUnlocked: applied`.

**C4. Player state tick + full snapshot (write_player_state) — THE one expected
observable change.**
Peer joins while the host is WALKING (and vice versa). Also: peer opens PDA,
holsters, leans, sprints, reloads; host watches the proxy.
- Expected: normal proxy animation/pose; on join, the mover's proxy no longer
  gets a one-off velocity sample with different semantics (send_full now ships
  commanded acceleration like the tick — the receiving side may show a slightly
  different first-frame push on the proxy at join; everything after the first
  tick is unchanged).
- Grep: `send_full to peer=` / `send_full to host` present exactly as before.

**C5. Mirror apply paths (xrr_resolve_mirror_obj).**
Fight stalkers + a burer/controller/bloodsucker near the peer: scripted anims
(campfire guitar), NPC reload/fire (NPC_SHOTS), monster jump/psy/threaten edges,
planner-state torso overlays.
- Expected: mirrors animate as pre-wave; no frozen mirrors.
- Grep (peer): `MONSTER_CONTROL_EDGE unknown action` — none.

**C6. INTERACT / DOOR_STATE relay (3-player if possible).**
Peer A toggles a campfire and a mechanical door; verify host AND peer B see it;
verify peer A gets no echo-loop re-toggle.
- Expected: state matches on all three; single toggle per action.

**C7. World items (read_world_item_wire).**
Peer drops a weapon with upgrades + loaded GL, host picks it up; host drops an
item, peer picks it up; second peer (or rejoin) receives JOIN_WORLD_ITEMS.
- Expected: sections/condition/ammo/upgrades intact both directions.
- Grep: `WorldItemSpawn STALE MAP` / `WorldItemRemove` anomalies — none new.

**C8. Physics push scenarios (detect_contact_push removal is inert).**
Host and peer each walk/sprint into barrels and boxes; peer watches host-pushed
props and vice versa; shoot + grenade a prop cluster; let props settle 5+ s,
then push again.
- Expected: pushes work exactly as pre-wave (the deleted code was already
  disabled — both call sites were commented out). Props on peer play back
  host-authoritative motion smoothly; no "tumbling" or skyward ratcheting.
- Grep (both): `PHYS_IMPULSE` handling unchanged; no new `!` physics lines.

**C9. Join/rejoin regression sweep.**
Full join into a late-game save (exercises JOIN_ACHIEVEMENTS/ROUTES/
ENCYCLOPEDIA/WORLD_ITEMS/PHYS_OBJECTS + anomaly zones + artifact paths via the
xrr_lua_collect_table refactor), then disconnect + rejoin.
- Expected: identical world state after rejoin; gear restored (pending_restore
  M_SPAWN header removal is inert — Spawn_Write builds its own header).
- Grep (peer): `SyncJoin*` lines with sane counts; `JoinWorldItems: received N`.

---

## Pass criteria

All scenarios behave identically to the pre-wave build except C4's documented
first-sample velocity semantics at join. Zero new `![xrRazom]` log lines on
either side.
