# xrRazom — Weak Points and Improvement Options

## Summary

This document analyses the inherited and structural weaknesses of the xrRazom architecture,
categorised by severity, and proposes concrete improvement options for each.

---

## 0. AI Sync — Animation Layers 2 & 3 Not Replicated (High, 2026-04-23)

**What it is:**
Live testing of NPC sync revealed that the host drives NPC animations through **three independent layers**, and only Layer 1 is synchronised to peers.

- **Layer 1** — base pose loop (stand/walk/run/crouch idle animations) selected from `body_state`, `mental_state`, `movement_type`, `slot`, `strapped`. Shipped; works on mirrors via `AI_FLAGS` + `force_sync_anim_state()` + `animation().update()`.
- **Layer 2** — planner-driven torso animations (unstrap, strap, aim, fire, queue-wait). Selected by `stalker.CObjectHandler::planner().current_action_state_id()` in `assign_torso_animation` ([stalker_animation_torso.cpp:150-157](../src/xrGame/stalker_animation_torso.cpp#L150-L157)). The planner never runs on mirrors → unreachable branch → **weapon teleports into hand without a draw animation**.
- **Layer 3** — script-queue animations (scratch head, check watch, stretch, campfire sit, scripted gestures). Pushed into `m_script_animations` by Lua schemes (`xr_idle`, `xr_meet`, smart_terrain) calling `npc:play_cycle(...)`. Lua schemes don't run on mirror NPCs → deque stays empty → **idle mirrors look static**.

**Why state-snapshot sync cannot fix this:**
Layers 2 and 3 are edge-triggered by subsystems (action planner, Lua schemes) that are intentionally disabled on mirrors. By the time we can sample the post-decision state, the animation has already been selected; re-deriving it on the peer requires running the disabled subsystem. Solution is **command replication**, not richer state bits.

**MotionID is not portable** — see comment at [xrr_net_rpc.cpp:633-636](../src/xrGame/xrRazom/xrr_net_rpc.cpp#L633-L636). `MotionID.val` is an index into a specific `IKinematicsAnimated` instance's runtime table; applying a host's MotionID to the peer's separately-loaded skeleton crashes with `_Xrange`. The stable addressing scheme is the tuple `(body_state, slot, category, variant)` — five `u8` indices into `m_part_animations.A[...].m_torso.A[...].A[...].A[...]`, identical on every peer that loaded the same `animation_list.ltx`.

**Planned fix:**
v2 animation sync, detailed in [`ai_sync_design.md §13`](ai_sync_design.md). Steps:

1. Expose `force_torso_motion(body_state, slot, category, variant)` override on `CStalkerAnimationManager` (used only on mirror path).
2. Broadcast `planner().current_action_state_id()` as a new `u8` under mask bit `AI_PLANNER_STATE`; peer maps to `(body_state, slot, category, variant)` and calls the override. Closes Layer 2.
3. Hook the Lua binding for `play_cycle` / `add_animation` on host-owned NPCs; broadcast dictionary-interned animation name via `AI_SCRIPT_ANIM`; peer calls the same Lua API on the mirror. Closes Layer 3.
4. Validate against: Cordon rookie fire (L2), campfire idle (L3), sleeping NPC (L3 scripted), patrol routes (L1+L2 in motion).

**Current mitigations (shipped 2026-04-23):**

- `CCustomMonster::UpdateCL` only calls `SelectAnimation()` in the NET-interpolation branch; idle mirrors only get NET entries on ~2 s heartbeats so they sat in the extrapolation branch and never ticked `animation().update()`. Fix: call `animation().update()` explicitly in the mirror block after `force_sync_anim_state()` ([ai_stalker.cpp:1102-1113](../src/xrGame/ai/stalker/ai_stalker.cpp#L1102-L1113)). Drives Layer 1 every frame on mirrors.
- `CObjectHandler::weapon_bones()` unconditionally wrote `weapon->strapped_mode(false)` every frame when `planner().m_storage.property(eWorldPropertyStrapped)` was false — which it always is on mirrors (no planner). Fix: short-circuit the write with `xrr_is_mirror_npc(planner().m_object->ID())`; trust the RPC-set value ([object_handler.cpp:166-201](../src/xrGame/object_handler.cpp#L166-L201)). Same shape of bug as the `Local()/Remote()` class — engine subsystem keys off host-only state and "corrects" the mirror. Audit other sites.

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
