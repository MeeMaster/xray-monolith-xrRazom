# xrRazom sync-coverage inventory (Wave 0 of the final audit)

Read this END-TO-END before auditing. A "gap" you report that is already covered
here is a false positive. Generated 2026-07-12 from develop @ 6a60cbdc4.

## 1. Architecture facts you must assume

- **Host is authoritative** for alife, simulation, quests, economy, NPC AI.
- **Peer = fresh new_game join**: on connect/level change the peer starts a clean
  game and receives host bulk (Phase A) then a real-time delta stream (Phase B).
  Peer-side persistent identity lives in the host's PeerDb (`.xrr_peers` sidecar).
- **Mirror NPCs**: peer spawns local `CAI_Stalker`/monster clones of the host's
  online entities; their AI is severed in C++ (`xrr_is_mirror_npc` cuts
  UpdateCL/shedule_Update). State arrives via `ALIFE_NPC_STATE_BULK` deltas.
- **Player avatars**: host spawns a CAI_Stalker-backed `CProxyStalker` per peer;
  each side sees the other player through it (position, anim, weapon-state edges,
  strap/torch/launcher, throw edges — all shipped).
- **`xrr_patch_client.script` disables host-controlled simulation systems on the
  peer wholesale.** Before reporting "peer runs vanilla system X unsynced", check
  whether client-patch already suppresses it.
- Mirrors/proxies spawn `flCanSave=FALSE` — they never enter saves.
- `IsGameTypeSingle()` is always true; vanilla MP paths (`Local()`/`Remote()`)
  are dormant and irrelevant.

## 2. Cross-cutting mechanisms (cover whole categories implicitly)

| Mechanism | What it covers |
|---|---|
| **Info portions** | `give_info`/`disable_info` replicate bidirectionally any↔any (CActor hooks in `inventory_owner_info.cpp`; `ui_*`/BlockInfoPortion filtered). Any feature whose shared state is *only* an info portion is already synced. |
| **pstor serializer** | Actor pstor: join bulk (strip-list applied). NPC pstor: snapshot rides `NPC_LOCK_RESULT` on dialog grant + `__help_wounded` delegation. |
| **Condlist proximity** | `xrr_condlist_proximity` makes peer presence count for actor-proximity condlists; host-only-spawn sections suppressed via `xrr_suppress_condlist_info_sync`. |
| **Quest wraps** | Shared journal; any player's kills/fetches/visits count; item-by-id tasks re-anchored across host→peer→host moves; RIOC/delivery/measure/fate/scanner wraps; DRX dialog delegation via pseudo-id; task guards on peer. |
| **Map spots** | `MAP_SPOT_DELTA` (role/faction/sterrain/stash add+remove) + Lua-spot seam `xrr_on_lua_spot_added/removed` + join bulks. |
| **Item identity** | `mirror_map` keys item/object mirrors; item snapshots carry condition/ammo/addons/upgrades/uses (INV_F_* flags); upgrades persist onto CSE. |
| **World items** | Ground items ride WORLD_ITEM_SPAWN/REMOVE + PHYS_STATE_BULK (incl. planted explosives, deployed beds/tents via stash channel). |
| **Containers/corpses** | CONTAINER_REQUEST/CONTENTS/DELTA + box add/remove seams; corpse pose/drag synced. |
| **NPC dialog lock** | NPC_LOCK gives a peer exclusive dialog + pstor snapshot; trade rides TRADER_* with on-demand stock. |
| **Interactables** | Doors/campfires/buttons/instruments: `xrr_patch_activatables` + INTERACT + JOIN_INTERACTABLES + DOOR_STATE. |
| **Physics** | PHYS_STATE_BULK corrections, PHYS_IMPULSE, destroyables/breakables/explosives/lamps via force-destroy bridge fns, telekinesis, wild artifacts. |
| **Sounds/news** | NPC sound play seam (`CSoundPlayer::play`); GAME_NEWS carries PDA notifications; STORY_NEWS wrap for condlist news. |
| **Relations** | Community goodwill + rep/rank cascade via RELATION_SYNC; personal goodwill fallback for proxies; faction change both directions. |
| **Squads** | SQUAD_REGISTRY + join bulk (PDA/map domain). |
| **Stats/progress** | STAT_INCREMENT, PEER_PROGRESS/PEER_STATS with baseline re-sync, rankings, encyclopedia, achievements. |

## 3. Message-channel inventory (XrrMsgType, 15 sections)

Full list with per-slot comments: `src/xrGame/xrRazom/net/xrr_net_rpc.h` (read the
enum if a domain below touches your slice). Section → representative coverage:

- **Session/lifecycle** 0x00–0x08: hello/fingerprint, level transitions, group
  transition requests, save/load delegation.
- **Join bulk** 0x09–0x1D: online NPCs, looted boxes/corpses, actor pstor, tasks,
  map/faction/stash spots, info portions, interactables, world items, world
  objects, destroyed objects, phys objects, artifact paths, torrid zones,
  explosives auth, achievements, routes, difficulty.
- **World/env** 0x1E–0x22: time, weather, emissions, anomaly zone layers +
  dynamic anomalies.
- **Tasks/quests** 0x23–0x2A: task updates, forced tasks, quest list/accept/skip
  via NPC lock, reward distribution.
- **Player sync** 0x2C–0x3A: state stream, equip, death, PvP hit, grenades,
  drop/pickup, inventory snapshot + INV_ITEM_OP deltas, quickslots, item-use
  anims, push, give-item.
- **NPC/alife** 0x3B–0x49: mirror lifecycle (online/released/offline), per-tick
  state bulk, script anims (+prop attach sentinels), weapon change, NPC
  inventory, grenade, death (both directions), hit relay both ways, monster
  control edges (jump/rotation/psy/threaten/fake-death), planner edges, ability
  effects, sounds.
- **NPC interaction** 0x4A–0x52: dialog lock, trader stock/buy/sell/delta,
  relation sync.
- **Map/PDA** 0x53–0x59: spot deltas, game news, stats, rankings, PDA info,
  stash/route/rf reveal actions.
- **Containers/world** 0x5A–0x64: interact, container flows, world item/object
  spawn/remove, stash deploy (beds/tents/backpacks), despawn requests.
- **Physics/destroyables** 0x65–0x6E: phys bulk/impulse, destroyable/explosive
  destroy, artifact pos/reveal, detector beep, telekinesis grab/release.
- **Helicopter** 0x6F–0x73: kinematic mirror, lifecycle, peer hits.
- **Cross-cutting deltas** 0x74–0x97: info disable, achievements, routes, mines,
  sleep, teleports, shot counters, pulse anomaly, progress/stats, warfare tips,
  character select, player tags, encyclopedia, door state, chat, item condition,
  entity offline, disguise (5 slots), faction change, RF bind, world HUD timers,
  world effectors, party item consume, corpse pose/drag.
- **Squad registry** 0x98–0x99. **Weapon-state edge** 0x9A. **Transition
  pending** 0x9B.
- **Player rename** 0x9C: mid-game nickname change (sub-action byte
  REQUEST/NOTIFY/REJECT; `sync/xrr_rename_sync`, PeerDb re-key).

## 4. Lua patch domains (xrRazom/gamedata/scripts/xrr_patch_*.script)

activatables (campfire/instruments/button/door) · anomalies (zone layers +
dynamic) · client (disables host-controlled sim systems on peer) · common
(both-sides vanilla tweaks) · companions (recruit/dismiss delegation) · currency
(display unit) · disguise (v1 peer→proxy community + v2 expose/suspicion/mirror)
· effects (WORLD_EFFECTOR cosmetic relay) · encyclopedia (recipes/notes/articles)
· inventory ("Send to peer" + gift snapshot baking) · meet (NPC meet reactions to
proxies) · mines (txr_mines plant forwarding) · pda (rankings + NPC PDA messages)
· quest_drx · quest_spawns (host-only spawn effects) · quest_story_dialogs
(Yantar/MLR) · quest_story_effects (storyline rewards/attribution) · quests
(shared journal) · radio (RF receiver) · routes (transition accessibility) ·
task_guards (peer functor guards) · teleport (intra-level actor teleports) ·
warfare (multi-actor auto-capture) · weather (time/emission/sleep) · workshop
(craft/cook/repair) · wounded (help-wounded delegation).

Other own scripts: `xrr_callbacks` (lifecycle), `xrr_net_client`/`xrr_net_server`
(RPC handlers), `xrr_binder_player`, `xrr_silent_restore_tasks`, `xrr_peer_anchors`
(100m perception sphere), chat/MCM/UI.

## 5. C++ sync subsystems (src/xrGame/xrRazom/sync/)

achievement · alife_send · artifact · chat · container · corpse · destroyable ·
encyclopedia · entity_release · grenade_send · heli · item_se_data ·
item_snapshot · join_sync · mirror_map · npc_lock · online_bulk · pda
(role/stash/sterrain) · physics · pstor_serialize · relation · route ·
send_to_peer · sound_send · squad · sync_uid · tag · telekinesis · trade ·
world_items · world_objects. Plus `ai/xrr_ai_broadcast` (per-tick NPC delta
encoder) and `player/` (avatar, peer_db, player_sync).

## 6. Engine seams (~90 engine files include xrr_engine_bridge.h)

Free-function surface (full list in `core/xrr_engine_bridge.h`, 1010 lines) —
grouped: predicates (host/mirror/dummy/session) · hit & damage relay (NPC↔peer,
actor, destroyable, heli) · grenades & missiles · monster abilities
(vampire/polter/psy/jump/threaten/fake-death edges) · inventory & item seams
(take/drop/use/place/condition/uses/upgrades/addons/reload/GL/shot) · world
items (reject/taken/offline/destroy) · containers & trade (capture/commit/
suppress/notify) · corpse drag · artifacts & detectors · interactable locks &
talk locks · spots & news · sound play · entity lifecycle (net_spawn, die,
release, offline) · heli · physics (impulse, explosion mark, kinematic props) ·
crow set · level-change intercept · info portions.

Engine files already instrumented include: Actor*, Inventory*, Weapon* (all
variants), Missile/Bolt/Explosive*, monsters (zombie, polter, gigant, controller,
dog, burer, bloodsucker, psy_dog, base_monster), ai_stalker*, stalker_animation*,
CustomMonster, entity_alive, alife_* managers, Level*, GameObject, HangingLamp,
BreakableObject, DestroyablePhysicsObject, InventoryBox, UIActorMenu(Trade/
DeadBodySearch), UITalkWnd, UIGameSP, sound_player, relation_registry,
enemy_manager, object_handler, Helicopter*, detectors, HUDManager, MainMenu,
GamePersistent, console_commands, script_game_object*.

## 7. Known deliberate gaps & WIP — do NOT report

- Restrictor catch-up on join (STORY_NEWS wrap shipped; catch-up DEFERRED).
- Corpse weapon-geom UAF (committed d776bdf93, deprioritized).
- Wounded/rescue teammate feature — plan approved, not implemented.
- Item condition *restore* full-fidelity + custom player rig — known remaining work.
- First shot after fresh launcher equip can dud once — known residual.
- GAMMA compat / develop-gamma branch — out of scope entirely.
- Peer-far NPC perception tier A/B — pending experiment, not a gap.
