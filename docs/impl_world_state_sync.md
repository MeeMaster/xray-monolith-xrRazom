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

### Known limitations

- **Button state not tracked at join time** — buttons are fire-and-forget (no persistent open/closed state), so JOIN_INTERACTABLES only covers campfires and doors.
- **Instrument animations are fire-and-forget** — peer joining mid-song won't see/hear it. Accepted: very short duration.
- **Crows don't fly on peer** — `CAI_Crow : CEntity` (not `CBaseMonster`), can't join NPC bulk sync. Crow objects exist on peer (confirmed in logs) but flight AI doesn't tick. Needs C++ investigation into `shedule_Update` / `UpdateWorkload` scheduling for peer-side crows. Parked for now.
