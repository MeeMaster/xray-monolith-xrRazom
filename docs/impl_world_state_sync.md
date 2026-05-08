# World State Sync — Implementation Log

> Reference: [investigation_world_state_sync.md](investigation_world_state_sync.md)  
> Started: 2026-05-04

---

## 9. Weather, Time, Emissions

**Status: Shipped (2026-05-04)**

### What was built

New file: `xrRazom/gamedata/scripts/xrr_patch_weather.script` — loaded via
`xrr_callbacks.script` `[HOOK 1b-weather]`.

**Host-side patches:**
- `surge_manager.CSurgeManager:start/end_surge` — broadcast `EMISSION(is_psy=false, active)` on surge start/stop
- `psi_storm_manager:start/finish` — same for psi-storms (`is_psy=true`)
- `ui_sleep_dialog.dream_callback2` — broadcast `TIME_SYNC` + `WEATHER_SYNC` after sleep
- `level_weathers.WeatherManager.select_weather` — broadcast `WEATHER_SYNC` on every weather transition (hourly, post-emission, post-sleep)

**Peer-side patches:**
- Surge/psi `start()` blocked unless `force=true` (host initiates via EMISSION message)
- Surge/psi `end_surge()`/`finish()` NOT blocked — peer's own timer drives the full lifecycle including afterglow weather FX
- `WeatherManager.select_weather` suppressed after first init call; only runs when `_G.xrr_weather_forced` is set by an incoming WEATHER_SYNC

**Receive handlers (Lua, exported to `_G`):**
- `OnTimeChanged(delta_sec, host_tf)` — applies time delta via `level.change_game_time()`, syncs time factor
- `OnWeatherChanged(forced, weather_name)` — applies weather via `level.set_weather()` or forced `select_weather`; ignores WEATHER_SYNC while surge/psi-storm is active on peer
- `OnEmissionPsy(is_psy, active)` — starts surge/psi on peer; stop signal is intentionally ignored (peer ends naturally)
- `OnEmissionPsyTarget(netid, is_psy, active)` — join-time variant, delegates to `OnEmissionPsy`

**C++ changes:**

| File | Change |
|------|--------|
| `xrr_net_manager_send.cpp` | `rpc_time_changed()` now sends `{u64 game_time_ms, f32 time_factor}` via ALife time manager; `rpc_weather_changed()` now also sends `{str weather_name}` |
| `xrr_net_rpc.cpp` | `handle_time_sync` computes host-vs-local delta, passes `(delta_sec, host_tf)` to Lua; `handle_weather_sync` passes weather name string as 2nd arg |
| `xrr_join_sync.cpp` | Added `time_sync()` and `weather_sync()` — read ALife time and `CEnvironment::GetWeather()`, send via existing `TIME_SYNC`/`WEATHER_SYNC` message types |
| `xrr_join_sync.h` | Declarations for `time_sync()` and `weather_sync()` |
| `xrr_player_manager.cpp` | `sync_join_all()` Phase B: replaced `emission()` call with `time_sync()` + `weather_sync()` |

### Deviations from investigation plan

| Investigation said | What we did | Why |
|--------------------|-------------|-----|
| `WEATHER_SYNC { string weather_name, bool forced }` | Sends `{bool forced, string weather_name}` (bool first) | Matches existing `rpc_weather_changed(bool)` wire order; backward-compat with empty-name fallback |
| Suppress peer weather via `level.set_weather = NOP` | Suppress `WeatherManager.select_weather` instead, allow first call | `set_weather` NOP is too coarse (blocks our own receive handler); `select_weather` gating preserves init and allows forced re-selection |
| Emission sync at join time | Removed from join sync | Mid-emission join can't reconstruct surge lifecycle (phase, timers, weather FX); forcing start from scratch causes worse desync than skipping |
| Peer emission stop via `end_surge(true, true)` | Peer ignores EMISSION(active=false) entirely | `manual=true` calls `level.stop_weather_fx()` which kills afterglow; peer's own timer ends the surge naturally with proper FX lifecycle |
| `EMISSION_STATE { u8 type, bool started }` | Uses existing `EMISSION` (0x06) and `EMISSION_SYNC_WITH` (0x0E) types | Message types already existed; no new enum entries needed |
| Time sync "once at join, then periodic corrections" | Join + on sleep + on host time change (no periodic heartbeat) | Sufficient for current gameplay; time factor sync keeps clocks aligned between events |

### Known limitations

- **Debug weather editor** (console `sv_setweather` / MCM) bypasses `select_weather` — changes won't replicate to peer. Accepted: debug-only path.
- **Mid-emission join**: peer joining during active surge/psi-storm won't see it. Accepted: rare edge case, and partial reconstruction would cause worse problems.
- **Intra-surge timing drift**: surge timer runs independently on each machine. Start is synced but intermediate waves may be slightly offset. Acceptable for visual-only effects.
- **No periodic time correction heartbeat**: clocks can drift if time factor differs slightly. Not observed in testing; add heartbeat if it becomes a problem.

---

## 10. Activatable Objects (Campfires, Doors, Buttons, Instruments)

**Status: Shipped (2026-05-04)**

### What was built

New file: `xrRazom/gamedata/scripts/xrr_patch_activatables.script` — loaded via
`xrr_callbacks.script` `[HOOK 1b-world]`, runs before `xrr_patch_client.apply()`.

**Patched vanilla functions (host + peer):**
- `bind_campfire.campfire_go_on/go_off/actor_on_item_use/use_campfire` — calls `GameManager:OnIInteract(id, 0, state)` on campfire toggle
- `ph_door.action_door:use_callback` — calls `GameManager:OnIInteract(id, 1, closed)` after door use
- `ph_door.try_to_open_door / try_to_close_door` — NPC door open/close with interact broadcast
- `ph_button.ph_button:use_callback` — calls `GameManager:OnIInteract(id, 2, true)` on button press
- `itms_manager.use_guitar / use_harmonica` — calls `GameManager:OnICustomAnimation()` for instrument sync

**Real-time sync (INTERACT message):**
- `rpc_interact(obj_id, type, state)` in `xrr_net_manager_send.cpp` — peer→host via `send_to_host_reliable`, host→peers via `send_rpc_all`
- Host relay in `xrr_net_rpc.cpp` INTERACT dispatch — re-broadcasts to all peers except sender
- Lua receive: `OnPlayerInteracted` dispatches to `OnPlayerOpenDoor` / `OnPlayerSwitchButton` / campfire handler (exported to `_G`)

**Join-time bulk sync (JOIN_INTERACTABLES 0x33):**
- `xrr_collect_interactable_states()` in `xrr_patch_activatables.script` — collects campfire on/off + door open/closed into flat array `{id, type, state, ...}`
- `XrrJoinSync::interactables()` in `xrr_join_sync.cpp` — reads Lua collector, serializes, sends to joining peer
- `handle_join_interactables()` in `xrr_rpc_join.cpp` — reads bulk, calls `OnJoinInteractable` per entry
- `OnJoinInteractable()` in `xrr_net_client.script` — delta check (only applies when state differs from default)

**C++ changes:**

| File | Change |
|------|--------|
| `xrr_net_rpc.h` | Added `JOIN_INTERACTABLES = 0x33` to `XrrMsgType` |
| `xrr_net_manager_send.cpp` | `rpc_interact` — added peer→host path via `send_to_host_reliable` |
| `xrr_net_rpc.cpp` | Added `#include "xrr_net_manager.h"`; INTERACT case now relays to other peers on host |
| `xrr_rpc_join.cpp` | `handle_join_interactables()` reader + dispatch in `xrr_dispatch_join_msg` |
| `xrr_join_sync.cpp` | `interactables()` — Lua collector → serialize → send |
| `xrr_join_sync.h` | Declaration for `interactables()` |
| `xrr_player_manager.cpp` | `sync_join_all()` — added `interactables()` call |

### Critical peer fix: binder `self.loaded = false`

The peer's new-game flow for Loner faction loads the same level twice (faction start location → force-redirect to host's position on same level). The second load triggers a save/load cycle that leaves `self.loaded = true` with empty saved state on ALL physics objects and restrictors. `xr_logic.initialize_obj` with `loaded=true` uses the empty `st.loaded_active_section` instead of falling back to custom data, so all schemes stay `nil` — no door hints, no restrictor logic, no crow spawner.

Fix in `xrr_patch_client.apply()`: monkey-patches `generic_physics_binder.update` and `restrictor_binder.update` to force `self.loaded = false` before the first init tick (when `not self.initialized and db.actor`). This ensures all objects always initialize from fresh custom data on the peer.

### NPC / smart-terrain campfire sync (2026-05-05)

The original campfire sync only covered player-initiated lighting (`campfire_go_on`/`campfire_go_off`). Two other paths mutate campfire state without sending INTERACT:

1. **NPC lighting** (`axr_turn_on_campfire.light_campfire`) — NPC walks to campfire, plays `light_campfire` animation, calls `CFZone:turn_on()` directly after a 10-second timer.
2. **Smart-terrain extinguish** (`bind_campfire.turn_off_campfires_by_smart_name`) — called from `smart_terrain:shedule_Update` every 12000 game-seconds, randomly turns off campfires.

**Approach chosen: host-side state poller** via `actor_on_update` with a 1-second throttle. Iterates `bind_campfire.campfires_all`, compares each campfire's `is_on()` against the previous snapshot, and broadcasts `OnInteract(id, 0, state)` on change.

**Why polling instead of wrapping the call sites:**

| Attempt | Result | Problem |
|---------|--------|---------|
| Wrap `axr_turn_on_campfire.light_campfire` | Not called | Module-level `light_campfire(npc)` inside `execute()` resolves through Lua's environment table, not through `axr_turn_on_campfire.light_campfire` — X-Ray's `vfSetNamespace` moves new symbols from `_G` into the namespace, but closures resolve globals via the environment they were compiled with |
| Override `act_turn_on_campfire:execute()` | Override fires, but `is_on()` never transitions | The action calls `execute()` every frame during NPC approach; `light_campfire()` only triggers after a 10s timer in animation state — test sessions confirmed the override works but is fragile to timing |
| Override `campfire_binder:update()` | Never called | Engine doesn't reliably call `update()` on zone-type binders (`CZoneCampfire` → `CMosquitoBald` → `CCustomZone`) — they use `shedule_Update` with no Lua dispatch |

The poller is negligible overhead (~10-30 campfires per level, one `is_on()` bool read each, once per second). Player-initiated changes still send immediately via the existing `campfire_go_on`/`go_off` overrides; a suppression set (`cf_suppress`) prevents the poller from sending a duplicate for those.

### Known limitations

- **Button state not tracked at join time** — buttons are fire-and-forget (no persistent open/closed state), so JOIN_INTERACTABLES only covers campfires and doors.
- **Instrument animations are fire-and-forget** — peer joining mid-song won't see/hear it. Accepted: very short duration.
- **Crows don't fly on peer** — `CAI_Crow : CEntity` (not `CBaseMonster`), can't join NPC bulk sync. Crow objects exist on peer (confirmed in logs) but flight AI doesn't tick. Needs C++ investigation into `shedule_Update` / `UpdateWorkload` scheduling for peer-side crows. Parked for now.
- **Campfire poller latency** — NPC/smart-terrain campfire changes are detected within 1 second (poll interval). Player-initiated changes are immediate.

---

## 11. Anomaly Zones (Zone Layers + Dynamic Anomalies)

**Status: Shipped (2026-05-05)**

### What was built

New file: `xrRazom/gamedata/scripts/xrr_patch_anomalies.script` — loaded via
`xrr_callbacks.script` between activatables and weather patches.

**Two sync concerns addressed:**

1. **Zone layers**: multi-layer anomaly zones (`bind_anomaly_zone`) randomly pick `cur_layer` via `math.random(1, layers_count)` at `__init()`. Host sends `{zone_id, layer_num}` for each multi-layer zone — peer overrides its random choice, updates binder fields (`respawn_tries`, `max_artefacts`, forces), and calls `disable_anomaly_fields()` to activate the correct layer.

2. **Dynamic anomalies**: spawned by `bind_anomaly_field` on host only (peer NOPs all spawn/shuffle/update/refresh). Host sends `{section, x, y, z, lvid, gvid, enabled}` per anomaly. Peer creates via `xrr_alife_create_orig` (bypassing the `alife_create` block) + deferred `enable_anomaly()`/`disable_anomaly()`. Position string (`"%.1f,%.1f,%.1f"`) serves as shared key (deterministic from anomaly field configs).

**Host-side:**
- `collect_anomaly_zone_states()` — builds flat table: iterates `db.anomaly_by_name` for multi-layer zones + `bind_anomaly_field.dyn_anomalies[level]` for dynamic anomalies
- `on_emission_end_sync()` — `actor_on_interaction` callback catches `emission_end`/`psi_storm_end`, schedules 3s delayed broadcast via `GameManager:OnAnomalyZonesSync()` (lets shuffle complete before collecting)

**Peer-side:**
- `OnAnomalyZoneLayer(zone_id, layer_num)` — finds zone by ID in `db.anomaly_by_name`, overrides `cur_layer` + all layer-dependent fields
- `OnDynAnomaly(section, x, y, z, lvid, gvid, enabled)` — position-keyed: first call spawns via `xrr_alife_create_orig` + shape setup + deferred enable/disable; subsequent calls (post-emission) update enable/disable state only

**C++ changes:**

| File | Change |
|------|--------|
| `xrr_net_rpc.h` | Added `ANOMALY_ZONES_SYNC = 0x34` to `XrrMsgType` |
| `xrr_net_manager.h` | Declaration for `rpc_anomaly_zones_sync()` |
| `xrr_net_manager_send.cpp` | `rpc_anomaly_zones_sync()` — calls Lua collector, writes zone layers as `{u16 id, u8 layer}` + dynamic anomalies as `{str section, f32 x/y/z, u32 lvid, u16 gvid, u8 enabled}`, broadcasts to all peers |
| `xrr_net_rpc.cpp` | `handle_anomaly_zones_sync()` — reads packet, dispatches to `OnAnomalyZoneLayer` (2 args) and `OnDynAnomaly` (7 args) per entry |
| `xrr_net_script.cpp` | Added luabind `.def("OnAnomalyZonesSync", ...)` |
| `xrr_join_sync.cpp` | `anomaly_zones()` — same collector/writer for join-time bulk |
| `xrr_join_sync.h` | Declaration for `anomaly_zones()` |
| `xrr_player_manager.cpp` | `sync_join_all()` Phase B: added `anomaly_zones()` call |

### Bugs found and fixed during testing

| Bug | Root cause | Fix |
|-----|-----------|-----|
| All 44 dynamic anomaly spawns fail on peer | Peer's `alife_create` override in `xrr_patch_client` blocks all non-whitelisted sections | Use `xrr_alife_create_orig(alife(), ...)` to bypass the block |
| `alife_create_local` crashes (`create_local` is nil) | STogether leftover — `alife():create_local()` was never bound in our engine | Removed dead function from `xrr_core.script` |
| `printf` shows `%d` literally in logs | Anomaly's `printf` only substitutes `%s` (custom gsub), not `string.format` specifiers | Changed all `%d` to `%s` |

### STogether dead code cleanup (xrr_core.script)

Removed 5 functions that only had callers in `_stash/` files — all leftovers from the string-eval RPC era:
- `alife_create_local` — called non-existent `alife():create_local()` engine binding
- `alife_create_client` — quest-spawn forward via `OnQuestSpawner`
- `alife_create_awaite` / `alife_create_special_awaite` — async spawn-and-wait with `AwaitThing` polling
- `serialize_table_simple` — old string-eval RPC serializer
- `AwaitThing` global — semaphore for the dead awaite functions

Updated `xrr_patch_client.script` alife whitelist to route through `xrr_alife_create_orig` directly instead of the removed `alife_create_local`.

### Known limitations

- **Zone layers = 0 on Jupiter Underground**: host collected 0 multi-layer zones, suggesting all zones on that level are single-layer. The zone layer sync mechanism is correct but has nothing to sync there.
- **Dynamic anomaly shapes**: peer-spawned anomalies get a hardcoded radius=3 sphere shape via `utils_stpk`. This matches `bind_anomaly_field`'s approach but may not be perfect for all anomaly types.
- **Post-emission 3s delay**: assumes `dyn_anomalies_suffle` completes within 3 seconds. If shuffle takes longer (very unlikely), the broadcast would capture pre-shuffle state.

---

## 12. Container Sync (Inventory Boxes + Corpses)

**Status: Shipped (2026-05-06)**

### What was built

New files:

- `src/xrGame/xrRazom/sync/xrr_container_sync.h` — declarations
- `src/xrGame/xrRazom/sync/xrr_container_sync.cpp` — suppression, delta broadcast, deferred UI refresh, deferred item properties, force-destroy, corpse reconciliation

Three new message types: `CONTAINER_REQUEST (0x35)`, `CONTAINER_CONTENTS (0x36)`, `CONTAINER_DELTA (0x37)`.

**Container transfer suppression:**

- `xrr_suppress_if_container` / `xrr_is_container_transfer` — called from `move_item_from_to` (UIActorMenuDeadBodySearch) and `TransferItem` (script_game_object_inventory_owner). Prevents container-internal moves from broadcasting `PLAYER_ITEM_DROP` / `PLAYER_ITEM_PICKUP` messages.
- Time-based (2s window) rather than consume-on-first-check — handles the case where `item_money` auto-destroys ruble items after pickup, firing a second `OnItemDrop` that must also be suppressed.
- Expired entries drained in `xrr_tick_container_refresh()`.

**Full contents sync (request → response):**

- Peer opens a container (box or corpse) → `UIGameSP::StartCarBody` calls `request_container_contents(id, kind)`.
- Host receives `CONTAINER_REQUEST` → ensures corpse loot is generated (calls Lua `xrr_ensure_corpse_loot` for kind==1) → serializes inventory → sends `CONTAINER_CONTENTS`.
- Wire format per item: `{str section, f32 condition, u16 ammo_count, u8 remaining_uses}`. Kind==1 appends trailing `u32 money`.
- **Kind==0 (inv_box)**: peer-side handled in Lua `OnContainerContents` — full replace (release all existing items, spawn new ones with deferred property set via `CreateTimeEvent`).
- **Kind==1 (corpse)**: peer-side handled entirely in C++ `xrr_reconcile_corpse` — reconciles by section (keep/update/spawn/release), syncs money, sets `death_dropped` flag via `se_save_var`, schedules UI refresh.

**Delta sync (real-time item moves):**

- `xrr_notify_container_move` — called from `move_item_from_to` AFTER engine events. Classifies sides (box/corpse/actor), resolves host-side container ID (mirror translation for corpses on peer), serializes `CONTAINER_DELTA`.
- Peer→host or host→all-peers routing. Host re-broadcasts to other peers in `handle_container_delta`.
- Lua `OnContainerDelta` handles both box and corpse deltas: finds matching item by section+condition, releases (TAKE) or spawns (PUT).

**Corpse reconciliation (C++):**

- `xrr_reconcile_corpse(host_id, item_count, rd, money)` — parses host items directly from XrrReader, builds peer inventory map from `CInventoryOwner::inventory().m_all`, reconciles by section:
  - **Keep**: existing peer items matching host section — update condition/ammo/remaining_uses if changed.
  - **Spawn**: host items with no peer match — `CALifeSimulator__spawn_item2` with deferred property set.
  - **Release**: peer items not on host — `container_release_item` (GE_DESTROY for online, `alife()->release` for offline, `xrr_force_destroy_object` for orphans).
- Money synced via `CInventoryOwner::set_money`.
- `death_dropped` flag set via luabind functor calling `se_save_var` — prevents `xr_motivator` from re-running `death_manager` + `item_money` when peer opens the corpse.

**Deferred item property queue:**

- `xrr_defer_item_props` / `xrr_tick_pending_item_props` — replaces Lua `CreateTimeEvent` timers for C++ reconciliation path. Newly spawned items don't have game_objects immediately; the queue retries each tick until the object comes online (2s timeout), then applies condition/ammo/remaining_uses.

**Dead mirror table:**

- `MirrorRegistry::move_to_dead(host_id)` — preserves host→client ID mapping after NPC death in `m_dead_host_to_client`.
- `client_id_including_dead` / `host_id_including_dead` — lookup across both live and dead tables.
- Used by corpse container sync (ID translation), `ENTITY_RELEASED` (cleanup), `CONTAINER_DELTA` (corpse moves on peer).

**Join-time sync:**

- `XrrJoinSync::containers()` — iterates online `CInventoryBox` objects with items, serializes as kind==0 `CONTAINER_CONTENTS` per box.
- Added to `sync_join_all()` in `xrr_player_manager.cpp`.
- Corpse inventory is pushed proactively by `xrr_on_host_npc_death` (death callback) via `BroadcastContainerContents(npc_id, 1)` after a 0.2s delay (lets ItemProcessor finish applying conditions).

**C++ changes:**

| File | Change |
|------|--------|
| `xrr_container_sync.h/cpp` | New: suppression, delta, UI refresh, deferred props, reconciliation |
| `xrr_net_rpc.h` | 3 new `XrrMsgType` entries (0x35–0x37) |
| `xrr_net_rpc.cpp` | `handle_container_request/contents/delta` handlers |
| `xrr_net_manager.h` | Container sync API: request/send/broadcast/mark/is_synced, `m_synced_containers` |
| `xrr_net_manager.cpp` | Tick calls for container refresh + pending item props; session-end clears synced set |
| `xrr_net_manager_send.cpp` | `request_container_contents`, `send_container_contents`, `broadcast_container_contents` |
| `xrr_net_script.cpp` | Lua bindings: `MirrorClientIdDead`, `MirrorHostIdDead`, `BroadcastContainerContents`, `xrr_force_destroy_object` |
| `xrr_mirror_registry.h/cpp` | Dead mirror table: `move_to_dead()`, `*_including_dead()` lookups |
| `xrr_mirror_spawn.cpp` | `move_to_dead` instead of `remove` for dead-on-arrival mirror entries |
| `xrr_rpc_alife.cpp` | `NPC_DIED` uses `move_to_dead`; `ENTITY_RELEASED` uses `client_id_including_dead` |
| `xrr_join_sync.h/cpp` | `containers()` function for join-time box sync |
| `xrr_player_manager.cpp` | `containers()` added to `sync_join_all` |
| `UIGameSP.cpp` | `request_container_contents` hooks in both `StartCarBody` overloads |
| `UIActorMenuDeadBodySearch.cpp` | `xrr_suppress_if_container` + `xrr_notify_container_move` in `move_item_from_to` |
| `UIActorMenu.h` | `RefreshContainerUI` declaration |
| `script_game_object_inventory_owner.cpp` | Suppress/notify in `TransferItem` |
| `xrr_peer_proxy.cpp` | `serialize_inventory_to_string` gets `filter` bool param |

**Lua changes:**

| File | Change |
|------|--------|
| `xrr_net_client.script` | Container sync Lua handlers and helpers |
| `xrr_callbacks.script` | `RegisterScriptCallback` for `xrr_on_host_npc_death` on host |

### Bugs found and fixed

| Bug | Root cause | Fix |
|-----|-----------|-----|
| Extra PDA + 11 grenades on peer corpse | Online entities need GE_DESTROY, not `release(se, true)` | Send GE_DESTROY event for online entities |
| Ruble spawning on host ground | One-shot suppression consumed before auto-destroy callback | Time-based 2s suppression window |

### Known limitations

- **Backpack stash entities** (`inv_box_*` from player-placed stashes) only exist on host. Peer gets PDA map spot via `STASH_ADD` but no entity to interact with. Fix requires broadcasting entity creation + join-time sync. Not yet implemented.
- **Concurrent multi-peer access**: if two peers open the same corpse simultaneously, both request `CONTAINER_CONTENTS` and both reconcile independently. The reconciliation is idempotent (same host state → same result), but interleaved `CONTAINER_DELTA` during reconciliation could cause brief visual glitches. Acceptable for 2-player sessions.
- **Container sync cache**: `m_synced_containers` prevents re-requesting the same container within a session. If host modifies a box's contents without the peer having it open (no delta sent), the peer's cached state becomes stale. The cache is cleared on session end.

---

## 13. NPC Interaction Lock

**Status: Shipped (2026-05-07)**

### What was built

New files:

- `src/xrGame/xrRazom/sync/xrr_npc_lock.h` — declarations
- `src/xrGame/xrRazom/sync/xrr_npc_lock.cpp` — host-side lock table + local "busy NPC" set

Three new message types: `NPC_LOCK (0x3B)`, `NPC_LOCK_RESULT (0x3C)`, `NPC_UNLOCK (0x3D)`.

**Host-side lock table:**

- `xrr_npc_lock_try(npc_host_id, holder)` — grants exclusive access to one connection at a time.
- `xrr_npc_lock_release(npc_host_id)` — released when dialog/trade ends.
- `xrr_npc_lock_release_all(holder)` — called on peer disconnect to prevent leaked locks.
- `xrr_npc_lock_tick()` — 5-minute safety timeout per lock (handles crashed peers).
- Host self-locks on its own dialog via `RunTalkDialog` → broadcasts NPC_LOCK to all peers.

**Peer request flow:**

1. Peer talks to NPC → `actor_communication.cpp::RunTalkDialog` sends NPC_LOCK request (defers dialog open).
2. Host grants → sends NPC_LOCK_RESULT(granted) → broadcasts NPC_LOCK to other peers.
3. Peer receives grant → opens the deferred dialog (`m_pending_talk_partner`).
4. If denied: Lua `xrr_on_npc_lock_denied()` shows a news tip ("NPC is busy").
5. On dialog close → `UITalkWnd::HideDialog` sends NPC_UNLOCK → host releases + broadcasts unlock.

**Local "busy NPC" set:**

- `xrr_npc_busy_add/remove/is_busy(local_id)` — prevents Anomaly scripts from re-enabling `enable_talk()` on locked NPCs.
- `Actor.cpp::CanTalkToNPC()` returns false for busy NPCs + shows "NPC is busy" HUD hint.
- NPC_LOCK/UNLOCK handlers on peer side call `disable_talk()` / `enable_talk()` on the local NPC object.

**C++ changes:**

| File | Change |
|------|--------|
| `xrr_npc_lock.h/cpp` | New: lock table, busy set, tick, clear |
| `xrr_net_rpc.h` | 3 new `XrrMsgType` entries (0x3B–0x3D) |
| `xrr_net_rpc.cpp` | `handle_npc_lock`, `handle_npc_lock_result`, `handle_npc_unlock` |
| `xrr_net_manager.h` | `request_npc_lock`, `send_npc_unlock`, pending lock host/local ID fields |
| `xrr_net_manager.cpp` | Lock tick in update loop, clear on session end |
| `xrr_net_manager_send.cpp` | `request_npc_lock`, `send_npc_unlock` senders |
| `actor_communication.cpp` | `RunTalkDialog` — peer defers dialog until lock granted; host self-locks |
| `Actor.h/cpp` | `CanTalkToNPC` — reject busy NPCs with HUD hint |
| `UITalkWnd.cpp` | `HideDialog` → sends NPC_UNLOCK on close |

**Lua changes:**

| File | Change |
|------|--------|
| `xrr_net_client.script` | `_G.xrr_on_npc_lock_denied` — shows "NPC is busy" game news |

### Known limitations

- **5-minute timeout**: if a peer opens dialog and goes AFK for 5+ minutes, the lock auto-releases. Other player can then talk to the same NPC (no conflict in practice, but lock is lost).
- **Host self-lock is fire-and-forget**: host doesn't wait for anything — it locks locally and broadcasts. If broadcast fails, peer might also try to talk (extremely unlikely timing).

---

## 14. Trader Stock Sync (NPC Trade Inventories)

**Status: Shipped (2026-05-07)**

### What was built

New files:

- `src/xrGame/xrRazom/sync/xrr_trade_sync.h` — declarations
- `src/xrGame/xrRazom/sync/xrr_trade_sync.cpp` — reconciliation, delta, pending stock, trade transfer notification, host buy/sell processing

Five message types: `TRADER_STOCK (0x3E)`, `TRADER_STOCK_RESP (0x3F)`, `TRADER_BUY (0x40)`, `TRADER_SELL (0x41)`, `TRADER_DELTA (0x42)`.

**Architecture — host-authoritative:**

- Peer-side `buy_supplies` suppressed via `trade_manager.update` override in `xrr_patch_client.script`.
- NPC trade inventories are fully managed by the host.
- On first trade open, peer requests full stock from host; subsequent opens are instant (deltas keep it current).

**On-demand stock sync (first trade per NPC):**

1. Peer clicks "trade" in dialog → `UIGameSP::StartTrade` checks `s_synced_traders` set.
2. If NPC not synced: sends `TRADER_STOCK` request → returns (no trade UI yet).
3. Host receives request → verifies NPC lock held → calls `xrr_send_trader_stock(conn, npc_host_id)`.
4. `xrr_send_trader_stock` serializes full `CInventory::m_all` → sends `TRADER_STOCK_RESP`.
5. Peer receives → `reconcile_trader_inventory`: destroy-all + spawn-all → marks NPC as synced → schedules deferred trade UI open (500ms).
6. If NPC not yet spawned (mirror pending): queues to `s_pending_stocks`, applied once mirror appears via `xrr_tick_pending_trader_stock`.

**Join-time sync (CAI_Trader only):**

- `XrrJoinSync::traders()` sends `TRADER_STOCK_RESP` for all `CAI_Trader` entities (e.g. Sidorovich).
- Stalker-type traders (technician, barman, etc.) are NOT synced at join — their mirror spawn races with pending stock application. They get synced on first trade open instead.

**Real-time delta sync (TRADER_DELTA):**

- `xrr_notify_trade_transfer` hooked in `CScriptGameObject::TransferItem` — detects actor↔live-NPC transfers.
- `OnBtnPerformTradeBuy/Sell` in `UIActorMenuTrade.cpp` — captures items before `TransferItems` clears the list, sends `send_trader_buy`/`send_trader_sell` (peer) or `xrr_host_broadcast_trade_delta` (host).
- Host receives `TRADER_BUY` → `xrr_host_process_buy` → removes item via `xrr_force_destroy_object` → broadcasts delta (excluding buyer).
- Host receives `TRADER_SELL` → `xrr_host_process_sell` → spawns item in NPC → broadcasts delta (excluding seller).
- Peer receives `TRADER_DELTA` → `xrr_apply_trader_delta` → destroys/spawns item in local NPC inventory. Also updates pending stock queue if NPC not yet spawned.

**Synced-trader tracking:**

- `s_synced_traders` (`xr_set<u32>` by host_id) — prevents re-requesting stock for NPCs already reconciled.
- Set after reconciliation (both direct and pending-stock paths).
- `xrr_trade_is_synced(host_id)` checked in `StartTrade` — if synced, trade UI opens immediately.

**Peer restock suppression (`xrr_patch_client.script`):**

```lua
trade_manager.update = function(npc, force_refresh)
    -- Pre-set resupply_time to block buy_supplies on next call
    _orig_trade_update(npc, false)
end
```

Allows `setup_buy_sell_conditions` (needed for pricing) but pre-sets `resupply_time` to prevent `buy_supplies` from running. Note: first call for each NPC still runs `buy_supplies` — but since `alife():create` is blocked on peer, no items actually spawn.

**C++ changes:**

| File | Change |
|------|--------|
| `xrr_trade_sync.h/cpp` | New: full trade sync implementation |
| `xrr_net_rpc.h` | 5 new `XrrMsgType` entries (0x3E–0x42) |
| `xrr_net_rpc.cpp` | `handle_trader_stock/stock_resp/buy/sell/delta` handlers |
| `xrr_net_manager.h` | `request_trader_stock`, `send_trader_buy/sell`, `pending_npc_lock_host_id()` |
| `xrr_net_manager.cpp` | Tick calls for trade open + pending trader stock |
| `xrr_net_manager_send.cpp` | `request_trader_stock`, `send_trader_buy`, `send_trader_sell` |
| `xrr_join_sync.h/cpp` | `traders()` — CAI_Trader join-time sync |
| `xrr_player_manager.cpp` | `traders()` added to Phase B |
| `UIGameSP.cpp` | `StartTrade` — on-demand stock request with synced-trader bypass |
| `UIActorMenuTrade.cpp` | Delta hooks in `OnBtnPerformTradeBuy/Sell` |
| `script_game_object_inventory_owner.cpp` | `xrr_notify_trade_transfer` hook in `TransferItem` |

**Lua changes:**

| File | Change |
|------|--------|
| `xrr_patch_client.script` | `trade_manager.update` smart override |
| `xrr_net_client.script` | `_G.xrr_on_npc_lock_denied` handler |

### Deviations from plan

| Plan said | What we did | Why |
|-----------|-------------|-----|
| Join-time sync for all traders (CAI_Trader + stalker-type) | CAI_Trader only | Mirror NPC spawn races with pending stock; equipment arrives after reconciliation → doubled stock. On-demand sync after full spawn is reliable. |
| Distinguish join-time vs on-demand via `is_join_complete()` | Use `s_stock_pending` flag | `is_join_complete()` was already true during Phase B (spurious trade UI open) |
| `handle_trader_stock_resp` always `open_trade_ui=true` for on-demand | Flag-gated: `xrr_trade_is_stock_pending()` clears after first response | Clean separation between join-time (no UI) and on-demand (open UI) |
| Smart reconciliation (keep matching items) | Destroy-all + spawn-all | Different random starting weapons with same section caused keep-logic to retain wrong items. Full replace is simpler and correct. |
| `GE_TRADE_SELL` event for host buy processing | `xrr_force_destroy_object` | Malformed packet (item_id in owner_id slot) silently failed; force_destroy is proven. |

### Bugs found and fixed

| Bug | Root cause | Fix |
|-----|-----------|-----|
| Only Sidorovich synced at join | `is_trader_npc()` filter missed some sections + `<15` threshold too strict | Removed stalker-type join sync entirely; rely on on-demand |
| Different starting weapon on peer | Reconciliation kept items by section match; random initial weapon differed | Switched to destroy-all + spawn-all |
| Delta not propagating (both directions) | Anomaly Lua trade UI bypasses engine C++ trade; hook in `TransferItem` added | Added `xrr_notify_trade_transfer` + hooks in `UIActorMenuTrade.cpp` |
| Peer→host delta silent | `xrr_host_process_buy` used malformed GE_TRADE_SELL packet | Replaced with `xrr_force_destroy_object` |
| Stock doubled + stalker gear on tech | Pending stock applied before mirror NPC's equipment fully spawned | Removed join-time sync for stalker-type traders |
| Loud item drop sounds on every trade open | Full reconciliation on every `StartTrade` call | Added `s_synced_traders` — only reconcile first time |
| `broadcast_trade_delta_impl` undeclared | Static function defined after callers | Reordered: definition moved above callers |
| Sell broadcasts delta on spawn failure | `broadcast_trade_delta_impl` called unconditionally | Guarded with early return on `se == nullptr` |

### Known limitations

- **First trade open has ~200ms latency**: stock request round-trip before trade UI appears. Acceptable for a once-per-NPC cost.
- **Item matching uses section + condition (±0.01) + ammo_count**: two non-ammo items of identical section and condition are indistinguishable. First match wins. In practice, trade items are sufficiently differentiated.
- **Peer restock suppression first-call race**: the first `trade_manager.update` call for each NPC lets `buy_supplies` run — but `alife():create` is blocked on peer so no items actually spawn.
- **Host NPC must be restocked before peer trade**: if neither player has visited a trader, both see only personal equipment. Host visiting first (triggering `buy_supplies`) populates the stock for both.
- **Money sync timing**: `get_money()` is read at serialize time; Lua `give_money` calls that run in the same frame but after our serialize may not be captured. Acceptable — money is re-synced on next full stock request.

---

## 15. Destroyable Objects Sync

**Status: Shipped (2026-05-07)**

### What was built

New files:

- `src/xrGame/xrRazom/sync/xrr_destroyable_sync.h` — declarations
- `src/xrGame/xrRazom/sync/xrr_destroyable_sync.cpp` — destroyed-ID tracking, peer explosion flag, bridge implementations, runtime + join-time handlers

Four new message types: `PEER_DESTROYABLE_HIT (0x43)`, `DESTROYABLE_DESTROY (0x44)`, `EXPLOSIVE_EXPLODE (0x45)`, `JOIN_DESTROYED_OBJECTS (0x46)`.

**Three object types synced:**

| Object type | Class | Peer intercept | Host broadcast | Peer receive |
|---|---|---|---|---|
| Breakable crates | `CDestroyablePhysicsObject` | `Hit()` after `inherited::Hit` (keeps physics impulse), before `m_fHealth -= power` | `Destroy()` after `CPHDestroyable::Destroy()` | `ForceDestroy(hit_dir)` — sets health=0, fake SHit, calls `Destroy()` |
| Explosive barrels | `CExplosiveItem` | `Hit()` before `inherited::Hit` (condition stays at 1.0, fuse never triggers) | `OnEvent(GE_GRENADE_EXPLODE)` after `Explode()` | `xrr_force_explode_object` — `SetInitiator` + `ExplodeParams` + `Explode()` |
| Glass/windows | `CBreakableObject` | `Hit()` before `CheckHitBreak` | `Break()` before `SheduleRegister` | `ForceBreak()` — idempotent wrapper around `Break()` |

**Peer explosion flag (`s_peer_explosion_in_progress`):**

When the peer receives `EXPLOSIVE_EXPLODE`, it calls `CExplosive::Explode()` with the flag set. `Explosive.cpp` checks `xrr_is_peer_explosion()` at two gates:
1. Fragment loop — `SendHits = false` (suppresses frag damage)
2. Blast wave section — `return` (skips blast damage)

This ensures the peer gets full VFX (sound, particles, light, debris) without double-applying damage. Chain reactions work because the host broadcasts each explosion independently.

**Bridge function pattern:**

`xrr_destroyable_sync.cpp` lives in the xrRazom subproject and cannot include engine-side headers (`DestroyablePhysicsObject.h`, `BreakableObject.h`, etc.) due to deep include chains. Type-dependent operations go through bridge functions declared in `xrr_engine_bridge.h` and implemented in the engine-side `.cpp` files:

| Bridge function | Implemented in | Purpose |
|---|---|---|
| `xrr_force_destroy_object` | `DestroyablePhysicsObject.cpp` | `smart_cast<CDestroyablePhysicsObject*>` → `ForceDestroy()` |
| `xrr_force_break_object` | `BreakableObject.cpp` | `smart_cast<CBreakableObject*>` → `ForceBreak()` |
| `xrr_force_explode_object` | `ExplosiveItem.cpp` | `smart_cast<CExplosive*>` → `SetInitiator` + `ExplodeParams` + `Explode()` |
| `xrr_hide_explosive_object` | `ExplosiveItem.cpp` | `smart_cast<CExplosiveItem*>` → `setVisible(FALSE)` + `setEnabled(FALSE)` |
| `xrr_is_explosive_item` | `ExplosiveItem.cpp` | Filters `EXPLOSIVE_EXPLODE` broadcast to exclude grenades |

**Join-time sync:**

Static `xr_set<u16> s_destroyed_ids` tracks all destroyed object IDs on the host. `JOIN_DESTROYED_OBJECTS` sends the bulk list to joining peers. Peer-side handler type-checks each ID: `CDestroyablePhysicsObject` → `ForceDestroy(up)`, `CBreakableObject` → `ForceBreak()`, `CExplosiveItem` → hide (no explosion effects for past events).

**CExplosive::Explode() visibility:**

Changed from `private` to `public` in `Explosive.h` — needed for `xrr_force_explode_object` to call it externally. `Explode()` already sets `m_fExplodeDuration = m_fExplodeDurationMax` internally, so no external access to protected members is needed.

**C++ changes:**

| File | Change |
|------|--------|
| `xrr_destroyable_sync.h/cpp` | New: tracking, explosion flag, handlers, join-time bulk |
| `xrr_engine_bridge.h` | 8 new bridge declarations (3 outbound + 5 inbound) |
| `xrr_net_rpc.h` | 4 new `XrrMsgType` entries (0x43–0x46) |
| `xrr_net_rpc.cpp` | 3 runtime dispatch cases + include |
| `xrr_rpc_join.cpp` | `JOIN_DESTROYED_OBJECTS` dispatch + include |
| `xrr_net_manager.cpp` | `xrr_destroyed_clear()` in `end_session()` |
| `xrr_join_sync.h/cpp` | `destroyed_objects()` function |
| `xrr_player_manager.cpp` | `destroyed_objects()` added to Phase B after `world_items` |
| `DestroyablePhysicsObject.h/cpp` | `ForceDestroy()`, peer intercept in `Hit()`, broadcast in `Destroy()`, bridge impl |
| `ExplosiveItem.cpp` | Peer intercept in `Hit()`, 3 bridge impls |
| `Explosive.h` | `Explode()` moved to `public` |
| `Explosive.cpp` | Frag gate + blast wave gate + broadcast in `OnEvent` |
| `BreakableObject.h/cpp` | `ForceBreak()`, peer intercept in `Hit()`, broadcast in `Break()`, bridge impl |
| `xrRazom.vcxproj` | New files registered |
| `xrRazom.vcxproj.filters` | New files in sync/ filter |

### Bugs found and fixed

| Bug | Root cause | Fix |
|-----|-----------|-----|
| Build error: base class undefined | `xrr_destroyable_sync.cpp` included `DestroyablePhysicsObject.h` — deep include chains not available in xrRazom subproject | Bridge function pattern: type-dependent calls in engine-side .cpp files |
| Build error: `HSteamNetConnection` undeclared | `xrr_destroyable_sync.h` used `HSteamNetConnection` without include | Added `#include <steam/steamnetworkingtypes.h>` |
| Build error: `Hit` not member of `CObject` | `Hit()` is on `CGameObject`, not `CObject`; `net_Find` returns `CObject*` | Added `GameObject.h` include, `smart_cast<CGameObject*>` |
| Build error: `m_fExplodeDuration` protected | External access to `CExplosive` protected member | Removed redundant line — `Explode()` already sets it internally |
| Peer physics crash (use-after-free in `play_object`) | Pre-existing bug in container sync orphan path: `DropItem` activates physics shell, `setDestroy` queues teardown, ODE thread collides with stale geom | Simplified orphan path: `H_SetParent(NULL)` + `setVisible(FALSE)` + `setEnabled(FALSE)` + `setDestroy(TRUE)` — no `DropItem` |

### Known limitations

- **Collision-triggered breaks**: a physics object flying into glass on peer only — collision damage is suppressed on peer (peer intercept catches `Hit()`), NOT forwarded to host (self-hit attacker != local actor). The break is lost on that peer. Acceptable: rare, cosmetic.
- **Object offline**: if target went offline before host processes forwarded hit, hit is silently dropped.
- **Debris physics**: skeleton replacement objects (`GenSpawnReplace`) spawn independently on each side with their own physics. Cosmetic — no position sync needed.
- **Explosive barrels not yet found in testing**: destroyable crates and glass confirmed working; explosive barrel test pending (need to locate one on a shared level).

---

## 16. Physics Object Sync

**Status: Shipped (2026-05-08)**

### What was built

New files:

- `src/xrGame/xrRazom/sync/xrr_physics_sync.h` — `XrrPhysBroadcast` class, `PhysSyncEntry`, bridge declarations
- `src/xrGame/xrRazom/sync/xrr_physics_sync.cpp` — host/peer tick loops, impulse bridge, handlers, item freeze, join-time bulk

Three message types: `PHYS_STATE_BULK (0x47)`, `PHYS_IMPULSE (0x48)`, `JOIN_PHYS_OBJECTS (0x49)`.

### Architecture — three layers

**Layer 1 — Bidirectional impulse replication** (reliable, event-driven):

When any player kicks/shoots a physics prop, `PHHit` calls `xrr_on_phys_impulse()` which sends the actual impulse parameters (hit_pos, dir, magnitude, bone_id) via `PHYS_IMPULSE`. The remote machine applies the same impulse via `shell->applyHit()`. ODE handles the resulting trajectory naturally on both sides.

- Host → all peers (broadcast)
- Peer → host only (host decides truth)
- CEntity and CInventoryItem objects are excluded (entities have their own sync; items are frozen)

**Layer 2 — Host-authoritative velocity correction** (unreliable, 10 Hz):

Host scans for displaced physics objects within 50m of either player at 1 Hz, then sends `PHYS_STATE_BULK` at 10 Hz with position + quaternion + velocity for tracked objects. Peer applies velocity correction instead of position snapping:

- `error < 5cm` → ignore (within tolerance)
- `5cm–50cm` → velocity nudge: `linear_vel += error * VEL_CORRECTION_K(5.0)` + quat slerp(0.08). Object drifts naturally toward host position.
- `error > 50cm` → hard snap via `set_State()` (something went very wrong)

Objects stop being tracked after 3s with no movement (settled). Re-tracked if they move >30cm from settled position.

**Layer 3 — Contact push state reports** (reliable, 10 Hz when pushing):

Proxy stalker dummies don't physically push objects (their character controller doesn't generate `TTestDepthCallback` contacts on the remote machine). `detect_contact_push()` on the peer detects when the local player is walking into a physics prop (proximity + movement direction heuristic) and sends the crate's actual position + velocity to the host via `PHYS_IMPULSE` with `bone_id = 0xFFFF` sentinel.

Host detects the sentinel and applies the same velocity-correction mechanism (position-proportional nudge + 30% velocity blend toward peer's reported velocity). This is host-authoritative and N-player safe — each peer's state reports are processed independently as velocity nudges, host physics runs the solver, and the result is broadcast to all peers.

**Item freeze** (both host and peer):

`CInventoryItem` objects on the ground are made fully static after ODE disables them (settled). A 1 Hz scan checks `get_State().enabled == false`, then:
1. Sets `frozen_item_contact_cb` on all elements (rejects all contacts)
2. Disables gravity on all elements
3. Calls `shell->Disable()` to remove from physics simulation

Frozen items are immune to all forces including explosions — `PHHit` returns early for frozen IDs. Pickup still works because it uses `ISpatial` (not physics collision).

**Item ID translation**:

Ground items have mismatched IDs between host and peer (each machine assigns its own alife IDs). Two public functions in `xrr_world_items.cpp`:
- `xrr_host_to_local_item_id(u32 host_id)` — peer receiving from host
- `xrr_local_to_host_item_id(u16 local_id)` — peer sending to host

Used in `resolve_object()` (bulk/impulse handlers) and `detect_contact_push()` / `xrr_on_phys_impulse()` (outbound peer messages).

**Proxy physics box overrides** (`mod_system_xrr_proxy.ltx`):

Stalker capsule (radius 0.20) is 33% narrower than the actor capsule (radius 0.30). Proxy sections now inherit from a shared `stalker_xrr_proxy_base` that overrides `ph_box0/1_size` and `ph_mass` to match actor dimensions. This ensures the proxy pushes objects with the same footprint as the real player on the host.

**Mirror NPC physics capsule position** (`ai_stalker.cpp`):

Added `SetPosition(NET_Last.p_pos)` alongside the existing `XFORM().translate_over()` for mirror NPCs. Without this, the physics capsule stayed at the spawn position while the visual was teleported — the proxy couldn't push objects because its collision body wasn't where it appeared to be.

**Join-time bulk** (`JOIN_PHYS_OBJECTS`):

Host sends all displaced physics objects (>10cm from alife spawn position) to joining peers. Uses `set_State()` snap — acceptable at join time when objects haven't been interacted with yet.

**Proxy free-space spawn** (`xrr_peer_proxy.cpp`):

`find_free_spawn_pos()` adjusts proxy spawn position away from the host actor when they'd overlap (<1.5m). Tries 8 directions at 2m offset, picks the one farthest from the actor. Prevents capsule overlap which would cause both players to be pushed apart on spawn.

### Wire formats

**PHYS_IMPULSE** (32 bytes, reliable):
```
u16  target_id     (2)
f32  pos.x/y/z     (12)  bone_space_position (or crate position for state reports)
f32  dir.x/y/z     (12)  impulse direction (or crate velocity for state reports)
f32  impulse        (4)   magnitude (0 for state reports)
u16  bone_id        (2)   target bone (0xFFFF = contact push state report)
```

**PHYS_STATE_BULK** (variable, unreliable):
```
Header: u32 server_tick (4) + u16 count (2)
Per entry:
  u16  object_id       (2)
  u8   flags           (1)  bit0=enabled, bit1=has_linear_vel, bit2=has_angular_vel
  f32  pos.x/y/z       (12)
  u8   quat.x/y/z/w    (4)  Q8 [-1,1]
  [if bit1] u16 vel.x/y/z  (6) Q16 [-32,32] m/s
  [if bit2] u16 avel.x/y/z (6) Q16 [-32,32] rad/s
```

Bandwidth: 20 objects × 25 bytes × 10 Hz ≈ 5 KB/s = 40 kbps.

### C++ changes

| File | Change |
|------|--------|
| `xrr_physics_sync.h/cpp` | New: full physics sync implementation |
| `xrr_engine_bridge.h` | 4 new bridge declarations: `xrr_is_host`, `xrr_on_phys_impulse`, `xrr_mark_phys_explosion`, `xrr_is_item_frozen` |
| `xrr_mirror_registry.cpp` | `xrr_is_host()` bridge implementation |
| `xrr_net_rpc.h` | 3 new `XrrMsgType` entries (0x47–0x49) |
| `xrr_net_rpc.cpp` | 2 runtime dispatch cases + include |
| `xrr_rpc_join.cpp` | `JOIN_PHYS_OBJECTS` dispatch + include |
| `xrr_net_manager.h` | `XrrPhysBroadcast` member + `phys_broadcast()` accessor + include |
| `xrr_net_manager.cpp` | Host/peer tick calls, reset on level transition |
| `xrr_join_sync.h/cpp` | `physics_objects()` function |
| `xrr_player_manager.cpp` | `physics_objects()` added to Phase B after `destroyed_objects` |
| `xrr_world_items.h/cpp` | `s_local_to_host` reverse map, `xrr_host_to_local_item_id()`, `xrr_local_to_host_item_id()` |
| `xrr_destroyable_sync.cpp` | `xrr_mark_phys_explosion(pos, 10.f)` in `xrr_on_explosive_exploded` |
| `xrr_buf.h` | Q8/Q16 quantized float read/write + `w_i16`/`r_i16` helpers |
| `PhysicsShellHolder.cpp` | `PHHit` — frozen item guard + impulse bridge call (excludes CEntity/CInventoryItem) |
| `ai_stalker.cpp` | Mirror NPC `SetPosition` for physics capsule sync |
| `xrr_peer_proxy.cpp` | `find_free_spawn_pos()` — proxy anti-overlap placement |
| `xrRazom.vcxproj` | New files registered |
| `xrRazom.vcxproj.filters` | New files in sync/ filter |
| `mod_system_xrr_proxy.ltx` | Proxy physics box overrides: actor-matching capsule + mass |

### Evolution from plan to final implementation

| Plan said | What we did | Why |
|-----------|-------------|-----|
| 5 Hz correction via `applyForce()` spring | 10 Hz correction via velocity nudge (`error * K` added to `linear_vel`) | `applyForce` + `set_State` combination was too aggressive. Velocity nudge lets ODE drift the object naturally — no visible stutter. |
| Peer authority window (1.5s grace after peer impulse) | No peer authority — host is always authoritative | Doesn't scale to N players. Peer authority blocked ALL corrections while contact push was active, creating permanent desync. |
| Position lerp (25% blend via `set_State`) | Velocity correction | Position lerp at any blend rate caused visible teleport every tick. Velocity correction is visually smooth. |
| Synthetic impulse for contact push (applyHit with estimated force) | Actual crate state reports (position + velocity with bone_id=0xFFFF sentinel) | TTestDepthCallback applies ~98N via `dBodyAddForce` at 50Hz — very different from impulse-style `applyHit` which divides by `fixed_step`. Magnitude matching was impractical. Sending actual state and letting host apply velocity nudge works reliably. |
| CInventoryItem participates in physics sync | CInventoryItem frozen (excluded from sync) | Items were being kicked around by explosions, flying off the ground, and fighting correction. Freezing them after settling is simpler and more robust. |

### Tunable constants

| Constant | Value | Purpose |
|----------|-------|---------|
| `TICK_PERIOD_MS` | 100 | Correction frequency (10 Hz) |
| `SCAN_EVERY_N_TICKS` | 10 | Proximity scan rate (1 Hz) |
| `SCAN_RANGE` | 50m | Radius around each player to scan for displaced objects |
| `CULL_RANGE_SQ` | 100² | Stop tracking objects beyond this range (3s grace) |
| `VEL_CORRECTION_K` | 5.0 | Velocity nudge strength (closes gap in ~0.2s) |
| `QUAT_SLERP_FACTOR` | 0.08 | Rotation correction blend per tick |
| `CORRECTION_MIN_SQ` | 0.05² | Below this: ignore drift |
| `CORRECTION_SNAP_SQ` | 0.50² | Above this: hard snap |
| `PUSH_RANGE_SQ` | 1.2² | Player-to-object range for push detection |
| `PUSH_DEBOUNCE_MS` | 100 | Min ms between push reports per object |
| `PUSH_VEL_BLEND` | 0.3 | How much to blend toward peer velocity in state reports |
| `FREEZE_SCAN_MS` | 1000 | Item freeze scan interval |
| `SETTLE_MS` | 3000 | How long an object must be still before settling |

### What is NOT synced

- Ragdolls (cosmetic, many bones, bandwidth heavy)
- Multi-bone objects (only root element 0)
- Objects that never moved from spawn position
- Sleeping objects that were never touched
- Explosion impulse details (randomized per machine — correction handles drift)
- CInventoryItem objects (frozen after settling)

### Known limitations

- **Initial position/rotation desync**: if host and peer have slightly different starting positions for objects (floating point, load order), the initial correction can cause a visible shift. Corrects quickly via velocity nudge.
- **Explosion scatter**: ODE randomizes fragment scatter. Both machines see different trajectories but the 10 Hz correction brings them back in line within 1-2 seconds.
- **No angular velocity correction in velocity-nudge path**: quaternion is gently slerped but angular velocity isn't explicitly corrected. Objects spinning in place may take slightly longer to converge.
- **Contact push detection uses proximity heuristic**: if the player is near but not touching an object (e.g., standing beside it while crouching), no push report is sent. Only direction-of-movement towards-object checks fire.

---

## 17. Artifact Sync

**Status: Shipped (2026-05-08)**

### What was built

New files:

- `src/xrGame/xrRazom/sync/xrr_artifact_sync.h` — declarations
- `src/xrGame/xrRazom/sync/xrr_artifact_sync.cpp` — position broadcast, reveal sync, beep sync, lifecycle

Four new message types: `JOIN_ARTIFACT_PATHS (0x4A)`, `ARTIFACT_POS (0x4B)`, `ARTIFACT_REVEAL (0x4C)`, `DETECTOR_BEEP (0x4D)`.

### Architecture — five phases

**Phase A — Unfreeze artifacts** (`xrr_physics_sync.cpp`):

`XrrPhysBroadcast::freeze_settled_items()` was freezing all `CInventoryItem` objects including artifacts. Added `if (smart_cast<CArtefact*>(obj)) continue;` to exclude artifacts from the freeze scan — keeps their physics shell active so anomaly forces can drive `FollowByPath` movement.

**Phase B — Patrol path replication** (join-time + post-emission):

Artifacts in anomaly zones follow random patrol paths driven by `SArtefactDetectorsSupport::UpdateOnFrame()` — each machine picks random waypoints independently via `Random.randI()`. Fix: replicate path name, waypoint index, and anomaly forces so both sides call `FollowByPath` with identical parameters.

- `xrr_collect_artifact_paths()` in `xrr_patch_anomalies.script` — iterates `bind_anomaly_zone.artefact_ways_by_id`, returns flat table: `{count, id, path, wp, fxz, fy, ...}`
- `XrrJoinSync::artifact_paths()` in `xrr_join_sync.cpp` — calls collector, serializes as `{u16 count, u32 host_id, str path, u16 wp, f32 fxz, f32 fy, ...}`, sends `JOIN_ARTIFACT_PATHS` reliable at join time
- `XrrNetManager::rpc_artifact_paths_sync()` in `xrr_net_manager_send.cpp` — same collector/writer for post-emission broadcast
- JOIN_ARTIFACT_PATHS dispatch in `xrr_rpc_alife.cpp` — translates `host_id → local_id` via world-items map, calls Lua `OnArtifactPath(local_id, path, wp, fxz, fy)`
- `on_artifact_path()` in `xrr_patch_anomalies.script` — calls `artefact:FollowByPath()`, populates `artefact_ways_by_id` / `artefact_points_by_id` / `parent_zones_by_artefact_id` for cleanup on pickup. Defers via `apply_af_path_pending()` + `CreateTimeEvent` if object not yet online.
- Post-emission: `on_emission_end_sync()` schedules zones sync at +3s and paths sync at +5s (gives new artifact objects time to come online).

**Phase C — Position correction** (5 Hz, host → peer, unreliable):

`xrr_artifact_pos_host_tick()` iterates online `CArtefact` objects with no parent and `CanBeInvisible()`, sends batched `ARTIFACT_POS`: `{u8 count, [u16 id, f32 x/y/z, u16 patrol_vertex_id] × count}`.

Peer handler `xrr_handle_artifact_pos()`:

- `vertex_changed` → `SyncPatrolVertex(host_vertex)` + unconditional `ForceTransform` (stops wrong-direction travel immediately)
- `dist > 0.5m` → `ForceTransform` snap
- `0.1m–0.5m` → `applyGravityAccel` impulse (gentle nudge)
- `dist < 0.1m` → skip

`SyncPatrolVertex()` / `GetPatrolVertexId()` added as public methods on `CArtefact` (accessing protected `m_detectorObj` from sync code directly was not possible).

**Phase D — Reveal sync** (bidirectional, reliable + keepalive unreliable):

`SArtefactDetectorsSupport::SetVisible(true)` hooks `xrr_on_artifact_revealed()`. Echo suppression via `s_remote_reveals` (6s expiry) prevents re-broadcast when the local player sees a remotely-triggered reveal.

- `xrr_on_artifact_revealed()` — sends `{u32 host_id}` reliable to host (peer) or broadcast (host)
- `xrr_handle_artifact_reveal()` — translates id, calls `SwitchVisibility(true)`
- `xrr_reveal_keepalive()` — called from `UpdateAf()` in all three detector classes (Simple, Advanced, Elite) at 500ms intervals while artifact is visible, sends unreliable keepalive to sustain visibility on the remote side

**Phase E — Detector beep sync** (bidirectional, unreliable, 100ms rate limit):

`xrr_on_detector_beep()` hooked in `UpdateAf()` of all detector classes at the `HUD_SOUND_ITEM::PlaySound` call site. `xrr_handle_detector_beep()` finds the sender's proxy dummy position and plays `detectors\da-2_beep` at that position if the local actor is within 30m.

### C++ changes

| File | Change |
|------|--------|
| `xrr_artifact_sync.h/cpp` | New: all artifact sync implementation |
| `xrr_net_rpc.h` | 4 new `XrrMsgType` entries (0x4A–0x4D) |
| `xrr_rpc_alife.cpp` | JOIN_ARTIFACT_PATHS, ARTIFACT_POS, ARTIFACT_REVEAL, DETECTOR_BEEP dispatch |
| `xrr_net_manager.h` | Include + `xrr_artifact_sync_clear()` in `end_session()` |
| `xrr_net_manager.cpp` | `xrr_artifact_pos_host_tick()` in update loop; `xrr_artifact_sync_clear()` in `end_session()` |
| `xrr_net_manager_send.cpp` | `rpc_artifact_paths_sync()` for post-emission broadcast |
| `xrr_net_script.cpp` | `OnArtifactPathsSync` luabind |
| `xrr_join_sync.h/cpp` | `artifact_paths()` join function |
| `xrr_player_manager.cpp` | `artifact_paths()` added to Phase B join sequence |
| `xrr_physics_sync.cpp` | `CArtefact` excluded from `freeze_settled_items()` |
| `Artefact.h/cpp` | `GetPatrolVertexId()` and `SyncPatrolVertex(u16)` public methods |
| `SimpleDetector.cpp` | `xrr_reveal_keepalive` + `xrr_on_detector_beep` hooks in `UpdateAf()` |
| `AdvancedDetector.cpp` | Same hooks |
| `EliteDetector.cpp` | Same hooks in `CEliteDetector::UpdateAf()` and `CScientificDetector::UpdateWork()` |

### Lua changes

| File | Change |
|------|--------|
| `xrr_patch_anomalies.script` | `collect_artifact_paths()`, `on_artifact_path()`, `apply_af_path_pending()`, `make_zone_stub()`, post-emission paths broadcast in `on_emission_end_sync()` |

### Bugs found and fixed

| Bug | Root cause | Fix |
|-----|-----------|-----|
| Peer crash on artifact pickup | Host still sends `ARTIFACT_POS` for artifact; peer calls `ForceTransform` → `VERIFY(PPhysicsShell())` fires with null shell | Added `if (af->H_Parent()) continue;` guard in `xrr_handle_artifact_pos` |
| Keepalive never reached host | Elite detector (`EliteDetector.cpp`) was missing the `xrr_reveal_keepalive` hook entirely | Added hook to both `CEliteDetector::UpdateAf` and `CScientificDetector::UpdateWork` |
| `m_detectorObj` inaccessible | `SArtefactDetectorsSupport* m_detectorObj` is protected on `CArtefact`; sync code can't access it directly | Added `GetPatrolVertexId()` and `SyncPatrolVertex()` as public methods |
| Artifacts frozen immediately on peer | `freeze_settled_items()` matched `CInventoryItem` (base class of `CArtefact`) | Added `CArtefact` exclusion before `CInventoryItem` check |

### Known limitations

- **Waypoint timing drift**: both sides independently check `distance_to(m_destPoint) < 2.0f` to pick the next waypoint. If the vertex sync packet arrives slightly late, the peer may pick a different next vertex for one cycle before correction arrives. The 5 Hz tick + unconditional snap on vertex change suppresses this to near-invisible.
- **Artifact reveal range**: the keepalive only fires when the artifact is within `m_fAfVisRadius` of the detector holder. If the peer moves away, the reveal fades and must be re-triggered on approach. This is intentional — the artifact is genuinely invisible out of detector range.
- **Beep sound is always `da-2_beep`**: regardless of which detector type the remote player holds. Acceptable — the 3D positional audio is the key signal; the exact sound variant is cosmetic.
