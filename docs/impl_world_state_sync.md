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
