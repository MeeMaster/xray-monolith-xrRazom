# xrRazom — Weak Points and Improvement Options

## Summary

This document analyses the inherited and structural weaknesses of the xrRazom architecture,
categorised by severity, and proposes concrete improvement options for each.

---

## 0. AI Sync — Animation Layer 3 Not Replicated (Medium, 2026-04-23)

**Three-layer animation architecture** — the host drives NPC torso animations from three independent layers. Layers 1 and 2 are now shipped; Layer 3 remains.

- **Layer 1** ✅ — base pose loop (stand/walk/run/crouch) selected from `body_state`, `mental_state`, `movement_type`, `slot`, `strapped`. Shipped via `AI_FLAGS` + `force_sync_anim_state()` + `animation().update()`.
- **Layer 2** ✅ — planner-driven torso animations (draw, holster, aim, fire). Shipped 2026-04-23 via `AI_PLANNER_STATE = 0x0080` mask bit. `CStalkerAnimationManager::mirror_planner_state()` feeds the network-received state into `unknown_object_animation()` instead of the real planner. Verified: draw animation plays on peer within ~33 ms of host transition. Commits: `d4961a5c`, `21c03721`.
- **Layer 3** ❌ — script-queue animations (scratch head, check watch, stretch, campfire sit, scripted gestures). Pushed into `m_script_animations` by Lua schemes (`xr_idle`, `xr_meet`, smart_terrain) calling `npc:play_cycle(...)`. Schemes don't run on mirror NPCs → deque stays empty → **idle mirrors look static between planner state transitions**.

**Why state-snapshot sync cannot fix Layer 3:**
Layer 3 is edge-triggered by Lua schemes intentionally disabled on mirrors. The trigger (scheme deciding to push an animation) is the information we need — sampling after the fact loses it. Solution is **command replication**: intercept `play_cycle` calls on the host for host-owned NPCs and broadcast the animation name.

**MotionID is not portable** — `MotionID.val` is an index into a specific `IKinematicsAnimated` instance's runtime table; applying a host's MotionID to the peer's separately-loaded skeleton crashes with `_Xrange`. Layer 3 uses animation name strings (interned to `u16` index) instead.

**Remaining fix (Layer 3):**
See [`ai_sync_design.md §13.5 Step 3`](ai_sync_design.md): hook the Lua binding for `play_cycle` / `add_animation` on host-owned NPCs; broadcast dictionary-interned animation name via new `AI_SCRIPT_ANIM` mask bit; peer calls the same API on the mirror.

**Shipped mitigations (2026-04-23):**

- Idle animation freeze: `animation().update()` now called every frame in the mirror block after `force_sync_anim_state()` ([ai_stalker.cpp](../src/xrGame/ai/stalker/ai_stalker.cpp)). Commit `d4961a5c`.
- `weapon_bones()` strapped_mode overwrite: short-circuited for mirrors via `xrr_is_mirror_npc`; trusts RPC-set value ([object_handler.cpp](../src/xrGame/object_handler.cpp)). Commit `d4961a5c`.

---

## 1. String-Eval RPC (Critical / Architectural)

**What it is:**
All cross-machine function calls use `GameManager:OnICustomScriptAction(module, func, args_string, ...)`.
The DLL constructs `module.func(loadstring("return " .. args_string)())` and executes it on the
remote machine. Arguments are serialised to a Lua source string by `serialize_table_simple`.

**Problems:**
- Any string value in `args_string` that contains Lua syntax can execute arbitrary code on the
  receiving machine. There is no input validation layer.
- Debugging is extremely difficult: stack traces reference dynamically compiled strings, not
  source lines.
- The serialisation round-trip is fragile: `serialize_table_simple` produces table constructors
  that must be valid Lua literals. Non-string keys, nested userdata, and cyclical references
  all silently produce broken payloads.
- Module and function names are plain strings with no validation — a typo silently does nothing.

**Current mitigation:** None. The design is inherited from STogether and cannot be changed
without a new DLL.

**Future fix options:**
- Replace the DLL with one that accepts structured binary messages (e.g. MessagePack or a custom
  TLV format). The Lua side would build a typed message table; the DLL would deserialise and
  dispatch to a registered handler table — no `loadstring`.
- Short term: add a wrapper that validates module and function names against a whitelist before
  calling `OnICustomScriptAction`, to at least fail loudly on bad calls.

---

## 2. DLL is a Black Box (Critical / Long-term Risk)

**What it is:**
The networking layer is a compiled, closed-source C++ DLL. xrRazom depends on it entirely for
host/client detection, Steam P2P transport, ID translation, entity spawn routing, and more.

**Problems:**
- No source → no bug fixes, no feature additions, no port to non-Steam platforms.
- Steam dependency: the mod cannot run on GOG or standalone builds.
- The DLL's internal ID-translation tables can desync if the host and client have different
  mod configurations (missing sections → crash/hang with no useful error).
- If Valve changes GameNetworkingSockets' API the DLL silently breaks.
- Binary is Windows x86 only — no Linux/Proton path without a compatibility shim.

**Future fix options:**
- Write a replacement DLL (C++ or Rust with FFI) that implements the same Lua API surface
  (documented in `architecture.md`). The DLL API contract is now fully documented from the
  reverse-engineering effort.
- Use a pure-Lua networking layer for non-critical channels (e.g. LuaSocket for a local relay)
  for development/testing without Steam.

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
