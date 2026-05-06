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
