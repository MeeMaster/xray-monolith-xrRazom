# xrRazom — Weak Points and Improvement Options

## Summary

This document analyses the inherited and structural weaknesses of the xrRazom architecture,
categorised by severity, and proposes concrete improvement options for each.

---

## 0. NPC AI Sync — All Layers Shipped ✅ (2026-04-24)

**Three-layer animation architecture** — all layers shipped.

- **Layer 1** ✅ — base pose loop via `AI_FLAGS` + `force_sync_anim_state()` + `animation().update()`. Commits: `f47e6f3e`, `d4961a5c`.
- **Layer 2** ✅ — planner-driven animations (draw, holster, aim) via `AI_PLANNER_STATE = 0x0080`. `mirror_planner_state()` feeds received state into `unknown_object_animation()`. Commits: `d4961a5c`, `21c03721`.
- **Layer 3** ✅ — script-queue animations (`play_cycle`, `add_animation`, `clear_animations`) via `ALIFE_NPC_SCRIPT_ANIM (0x1E)`. Hooks on host side in `script_game_object2/3.cpp` and `stalker_animation_script.cpp`; dispatched to mirror's `add_script_animation()` / `clear_script_animations()`. Commit: `6dc0ad27`.
- **Weapon fire** ✅ — `FLAG_FIRING = 0x40` in flags byte; edge-detected on peer to call `inventory().Action(kWPN_FIRE, CMD_START/STOP)` directly. Damage gated: mirror bullets visual-only. `RefillMagazineForMirror()` prevents ammo depletion. Commit: `c4bc33ff`.
- **Reload animations** ✅ — `AI_WEAPON_STATE = 0x0100` carries `EWeaponStates` + `EWeaponSubStates`. Excluded from heartbeat to prevent re-triggering. Commit: `c4bc33ff`.
- **Inventory + visual sync** ✅ — `ALIFE_NPC_INVENTORY (0x20)` full inventory on join; `visual_name`/`character_name` in bulk; `ALIFE_NPC_WEAPON_CHANGE (0x1F)` for runtime weapon switches. Commits: `efdc42e6`, `2c5de77f`.

**Remaining NPC sync work:** Grenade throw sync + monster attack sync — see `docs/impl_grenade_mutant_sync.md`.

---

## 1. Legacy String-Eval RPC Calls (Medium / Ongoing Migration)

**What it is:**
The old STogether DLL provided `GameManager:OnICustomScriptAction(module, func, args_string, ...)` which executes `module.func(loadstring("return " .. args_string)())` on the remote machine. xrRazom replaced this DLL with the open-source `XrrNetManager` (typed binary protocol over GNS), but some Lua scripts may still have legacy calls that were not yet migrated to typed messages.

**Current status:** Most paths now use typed `XrrMsgType` messages (0x00–0x20). Remaining `OnICustomScriptAction` calls (if any) are in Lua-side script patches not yet promoted from `_patches/`.

**Risks of remaining calls:**

- No input validation — any Lua syntax in `args_string` can execute arbitrary code on receiver.
- `serialize_table_simple` silently produces broken payloads for non-string keys / nested userdata.

**Fix:** Continue migrating remaining Lua RPC calls to typed messages during the Phase 5.6 pass.

---

## 2. Reconnect Identity (High)

**What it is:**
`m_lan_id` is persisted to `$app_data_root$/xrrazom_lan_id.bin` so peer identity survives process restart. However, reconnecting within the same host session re-runs full sync from scratch — no reconnect detection.

**Problems:**

- Host has no way to distinguish a returning peer from a brand-new peer with the same LAN ID.
- All join-time sync (tasks, map spots, entity mirrors) fires again on reconnect.
- NPC mirrors from the first join are not cleaned up before re-creation.

**Current mitigation:** Deferred — STogether has the same problem (workaround: `disconnect_save.scop` requiring server restart). Acceptable until level-load flow is fully stable.

**Fix:** On `dispatch_hello_from_peer`, check `m_players` for existing entry with same `m_lan_id`. If found, treat as reconnect: skip `SHOW_START`, send `LOAD_LEVEL` directly to the peer's last known level, skip full re-sync if a peer save file exists.

---

## 3. Host Is a Single Point of Failure (High)

**What it is:**
All authoritative state — alife simulation, AI, physics, task state, economy — lives exclusively
on the host. Clients are dumb renderers.

**Problems:**
- If the host disconnects, the session ends. There is no host migration.
- The host player experiences much higher CPU load (running full AI simulation for all players),
  causing lag that all clients feel.
- The host's save file is the only persistent state; clients have no independent save.
- Any desync between host and client is unrecoverable without reconnecting.

**Improvement options:**
- **Host migration:** On host disconnect, elect the lowest-latency connected client as new host.
  Requires the DLL to support transferring the authoritative simulation state. Hard without DLL
  changes.
- **Dedicated headless host:** A stripped-down Anomaly instance with no rendering, running only
  alife. Clients connect to it. Reduces host-player lag; solves persistence. Requires DLL support.
- **Short term:** Add a graceful host-disconnect handler that saves a snapshot and notifies
  clients, so they can continue as singleplayer rather than crashing.

---

## 4. Full-State Sync on Every Join (High)

**What it is:**
When a client connects, `xrr_net_server.OnPlayerConnected` sends every active task, all map
spots, all stash caches, and the full difficulty table in a burst.

**Problems:**
- On a long-running session (many tasks, many stashes) this is a large serialised payload sent
  over the DLL's `OnICustomScriptAction` channel in a single frame.
- `serialize_table_simple` has O(n²) behaviour on deeply nested tables.
- If a second player joins while the first join-sync is in flight, `CreateTimeEvent` timers
  keyed on `"Sync_Spots"` and `"Sync_Stashes"` collide (same key → second timer clobbers first).

**Fix options:**
- Use player-netid-namespaced timer keys: `"Sync_Spots_" .. player_netid`.
- Implement delta sync: only send task data that changed since the last sync checkpoint.
- Chunk large payloads across multiple frames using `CreateTimeEvent` with a delay.

---

## 5. ID Translation on Every Access (Medium)

**What it is:**
Server-side object IDs differ from client-side local IDs. Every cross-machine reference requires
`GameManager:GetLocalIDByServerID(id)` or `GetServerIDByLocalID(id)`, which are DLL calls with
Lua→C++ crossing overhead.

**Problems:**
- Hot paths (task check, map spot render, PDA sync) call these translation functions in tight
  loops.
- If the DLL's internal translation table has not yet received an object (race condition on join)
  the function returns `65535` (INVALID_ID), which is then silently used as a real ID.

**Fix options:**
- Cache translations in a Lua-side table `local id_cache = {}` and only call the DLL on miss.
  Invalidate the cache entry on `OnEntitySpawned` / `alife_release`.
- Add explicit null-checks on the result of every translation call (currently inconsistent —
  some call-sites check `~= 65535`, others do not).

---

## 6. Remaining O(n) Scan in Quest Patches (Medium)

**What it is:**
`dialogs_mlr.give_task_fanat_training_2` in `xrr_patch_quests.script` still iterates all
65534 alife slots to find the `"secret_fanat"` stash by name.

**Why it was left:**
The stash may be offline (not in `db.storage`), and `get_story_object` requires a story ID,
not an object name. The scan is a host-only, one-time operation (triggered by a dialog choice),
so it does not affect frame time.

**Fix option:**
Register a known server ID or story ID for `secret_fanat` in a config, or iterate
`alife():object_by_name("secret_fanat")` if the engine exposes that API. If not, keep the scan
but document it and add a short-circuit `break` (already present).

---

## 7. Client NOP Completeness (Medium)

**What it is:**
`xrr_patch_client.apply()` disables ~50 engine systems by overriding their Lua evaluator
functions to return `false`. The list is hand-maintained and based on Anomaly 1.5.3.

**Problems:**
- Anomaly addons can register new evaluators or override existing ones after `apply()` runs.
  If an addon introduces a new AI evaluator after the client NOP pass, clients will run AI
  they should not.
- There is no mechanism to re-apply or diff the NOP list when addons load.

**Fix options:**
- Move client NOP to a hook that fires after all addon `on_game_start` callbacks complete
  (i.e. run it last, not first).
- Alternatively, hook `action_base.initialize` globally and return false for any evaluator
  not on a whitelist of client-permitted evaluators.

---

## 8. Chat Module Global State (Low)

**What it is:**
`xrr_chat.script` stores the ChatBox instance in a module-level `_instance` variable and
exposes it via `get_chat_box()`. The original had an implicit `GUI` global.

**Problem:**
If the game level unloads and reloads (level transition), the `_instance` reference may point
to a destroyed C++ object, causing a crash on next `open_close()` call.

**Fix:**
Add a validity check: `if _instance and not _instance:IsShown() then _instance = nil end`
before constructing a new instance, or hook `on_level_destroy` to nil the reference.

---

## 9. MCM Key Reading (Low)

**What it is:**
`RestoreSettings` in `xrr_core.script` reads MCM values and writes them to globals (`ChatKeyBind`,
`MaxPlayers`, etc.). It is called from `on_option_change`. The globals are read by all modules.

**Problem:**
If MCM is not installed (optional dependency), `SYS_GetParam` returns nil and the globals are
never set, leaving them in whatever state xrr_core initialised them to (the defaults). There is
no explicit "MCM missing" warning.

**Fix:**
Wrap the MCM read block in `if ui_mcm then ... end` and log a one-time warning when MCM is
absent, so the user knows they are running on defaults.

---

## 8. Entity Iteration Performance — xrServer::GetEntity() is O(N²) ✅ (2026-05-08)

**What it was:**
`xrServer::GetEntity(u32 Num)` iterates a `xr_hash_map` from `begin()` to find the Nth element — O(N) per call. Any indexed loop over server entities (`for idx = 0..N: GetEntity(idx)`) becomes O(N²). With ~3000 server entities this caused ~540M wasted iterator increments/s and a visible, continuous FPS drop on the host whenever a peer was connected.

**Where it hit:**
`XrrAiBroadcast::on_host_tick()` used two `GetEntity()` loops (NPC counting + broadcast) running at 30 Hz. The NPC counting loop also ran every frame, even on ticks where no broadcast occurred.

**Fix applied:**
Replaced both loops with `Level().Objects.o_get_by_iterator(i)` which is O(1) array access. Merged NPC counting into the broadcast loop. Moved the period gate before iteration so non-tick frames do zero work.

**Rule for future code:**
Never use `xrServer::GetEntity(idx)` in a loop — it is O(N) per call, making any loop O(N²). Always iterate `Level().Objects` via `o_get_by_iterator(i)` for online objects (O(1) access), or use a direct iterator over `srv->entities` if server-entity fields are truly needed.

---

## Prioritised Improvement Roadmap

| Priority | Item | Effort | Impact |
|---|---|---|---|
| 1 | Replace DLL with open-source networking | Very High | Eliminates items 1, 2, 3 |
| 2 | Fix timer key collision on multi-join | Low | Prevents state corruption |
| 3 | Client NOP runs last (after addons) | Low | Correctness for modded setups |
| 4 | ID translation cache | Medium | Performance |
| 5 | ChatBox level-unload guard | Low | Crash prevention |
| 6 | MCM-absent warning | Trivial | User experience |
| 7 | Delta sync for tasks/stashes | High | Scalability |
| 8 | Host-disconnect graceful handler | Medium | User experience |
