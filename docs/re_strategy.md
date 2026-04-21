# Replacement Strategy: Owning the Engine Layer

## Goal

Eliminate every dependency on STogether's closed-source modified executables. Own the full
stack: engine bindings, network transport, and wire protocol. No binary blobs, no black boxes.

---

## What Needs to Be Replaced

| STogether component | What it does | Our replacement |
|---|---|---|
| Modified Anomaly exe | Registers `SteamGameManager`, `ServerSocket`, `ClientSocket`, `PlayerManager` Lua types via LuaBind | Fork xray-monolith, add `*_script.cpp` files |
| Internal C++ networking | Wraps GameNetworkingSockets into the Lua API | Our C++ layer wrapping GNS directly |
| String-eval RPC | `OnICustomScriptAction(mod, fn, args_str)` executes arbitrary Lua on remotes | Typed binary protocol over GNS |

---

## Phase 1 — Recover the Lua API Surface (Reverse Engineering)

The Lua-facing contract is already 80% known from reading xrRazom scripts. The remaining
unknowns are internal behavior and wire format.

### Known API surface (from xrr_*.script)

**GameManager (`SteamGameManager()`)**
```
:GetFlag()                              → bool (true = this instance is host)
:GetNickName()                          → string
:GetMySNETID()                          → number (Steam network ID)
:GetPlayerManager()                     → PlayerManager
:SetGameLoaded(bool)
:SetMaxPlayers(n)
:SetFriendFire(bool)
:SetSectionMissmatchCheck(bool)
:SetTransferToAnotherLVL(bool)
:SetDrawPlayerMarks(marks, names)
:SetDrawNetworkStats(bool)
:OnRequest()                            — signals host this client is ready
:OnICustomScriptAction(mod, fn, args, exec_on_self [, netid])  — RPC
:OnICustomAnimation(anim, section, exec_on_self, duration [, sound])
:OnIInteract(obj_id, type, state)       — sync door/button/campfire (type: 0=fire,1=door,2=btn)
:OnIDrop(obj_id, target_id)            — sync item drop
:OnIGetTask(task, giver_id, stage)     — sync task to all clients
:OnForcedTaskState(task_id, state)     — force complete/fail
:OnQuestSpawner(se_obj)                — client requests host to spawn entity
:OnEntitySpawned(se_obj [, netid])     — host notifies client entity is ready
:OnEmissionPsy(is_psy, active)         — sync surge/psi-storm
:OnCustomSound(name, pos, se_obj)      — broadcast sound
:OnTimeChanged()                       — sync game time after sleep
:OnWeatherChanged(bool)                — sync weather
:RequestEntityDespawn(se_obj)          — client requests host to release entity
:BlockInfoPortion(name)                — prevent info_portion from broadcasting
```

**ServerSocket (`SteamServer()`)**
```
:IsSteamSocketOpen()  → bool
:CloseListenSocket()
```

**ClientSocket (`SteamClient()`)**
```
:IsConnected()  → bool
:Disconnect()
```

**PlayerManager (from `GameManager:GetPlayerManager()`)**
```
:SyncTaskWith(netid, task, giver_id, stage)
:SyncEmissionPsy(netid, is_psy, active)
:HasItem(section)  → bool  (checks if any connected player has item)
```

**ID translation (GameManager)**
```
:GetLocalIDByServerID(srv_id)   → local_id
:GetServerIDByLocalID(local_id) → srv_id
```

### Recovering wire format via reverse engineering

The goal is confirming the internal packet encoding, not rediscovering the Lua API (already known).

**Toolchain:**
- **Ghidra 11.2** (free, NSA — [ghidra.re](https://ghidra.re)) for static analysis
- **x64dbg** for dynamic analysis / breakpoints on `SteamNetworkingSockets::SendMessageToConnection`
- **Wireshark** with Steam P2P decryption (GNS key logging) if needed

**Steps:**
1. Load STogether exe in Ghidra. Search string literals: `"SteamGameManager"`, `"SteamServer"`,
   `"SteamClient"`, `"OnICustomScriptAction"` — these appear in LuaBind registration code.
2. From each string's xref, recover the `class_<T>(name).def(method_name, &fn)` chain. Each
   `.def()` call reveals the actual C++ function pointer.
3. Decompile the C++ functions to understand packet serialization.
4. Instrument `SendMessageToConnection` in x64dbg to capture raw packets during a live session,
   then decode manually.

**Priority:** Low for full wire-format RE. The three behavioral unknowns that cannot
be recovered from script reading alone (`GetMySNETID`, `SetGameLoaded`, `OnIInteract`
type values) have been resolved as of 2026-04-17 — see
[re_findings.md](re_findings.md#resolved-behavioral-unknowns) for decompiled bodies,
analysis, and implications for the C++ layer. Phase 2 C++ work is now unblocked on
that front.

---

## Pre-Phase-2 Decision: NAT Traversal Path

**Decide before writing any C++ networking code.** The GNS API surface, connection
establishment code, and peer identity type are entirely different between options.

### Option A — Steam Datagram Relay (SDR) ← recommended for first release

GNS routes traffic through Valve's relay network. Peers connect using `SteamNetworkingIdentity`
(Steam ID), not IP:port.

**Pros:** Guaranteed connectivity behind any NAT, no port-forwarding, encryption built-in,
Valve handles relay infrastructure.
**Cons:** Requires active Steam session; adds ~30–60ms on top of direct ping; requires
`SteamNetworkingUtils()->InitRelayNetworkAccess()` at engine startup before any Lua loads.

```cpp
SteamNetworkingIdentity identity;
identity.SetSteamID64(hostSteamId64);
SteamNetworkingSockets()->ConnectP2P(identity, 0, 0, nullptr);
```

### Option B — Direct UDP

Peers connect by IP:port.

**Pros:** Lowest latency, no Valve infrastructure dependency at runtime.
**Cons:** Requires port-forwarding or cooperative NAT; no automatic traversal for general users.

### Option C — StalkerSteamTunnel relay tier

Use the `StalkerSteamTunnel` C# bridge (present in this workspace) as a fallback relay
when direct connectivity fails.

**Pros:** No Valve infrastructure dependency.
**Cons:** Adds a third moving part; C# bridge must be hosted somewhere.

**Chosen option: A — SDR via Steam Datagram Relay.**

- **MVP**: Option A only. Connections use `ConnectP2P` with `SteamNetworkingIdentity`.
- **Post-MVP backup**: Option B (direct UDP) may be added later as an alternate path
  for LAN / closed-network play. Not in the first release.
- **Out of scope**: Option C (StalkerSteamTunnel relay tier). Not in MVP; may be
  revisited if SDR is ever unavailable in the target deployment.

Rationale: SDR gives us NAT traversal, identity, and AES-GCM encryption in one layer
with zero hosted infrastructure on our side. Cost is a runtime Steam dependency, which
matches the expected deployment model — xrRazom ships alongside a Steam-owned Anomaly
install. Decision recorded 2026-04-17.

#### App ID & Steam identity

SDR requires a valid Steam app_id for relay access.

- **Initial development**: use Spacewar (`480`) — Valve's public test app_id. No
  registration, works immediately, suitable for MVP closed testing.
- **Pre-release**: decide between continuing on Spacewar vs. a dedicated app_id (or
  impersonating an existing STALKER app). Record the final choice in
  `re_findings.md` and the engine repo README. Changing app_id later breaks all
  active sessions, so this decision should be made before the first public release.
- **Peer identity**: `SteamNetworkingIdentity::SetSteamID64(hostSteamId64)` — the
  host's Steam64 ID is the canonical address. Our `XrrNetManager::get_my_snetid()`
  returns this value (see `re_findings.md` for confirmation of STogether's behavior).

---

## Phase 2 — Engine Fork & C++ Implementation

### Repository
**[github.com/Riabkov/xray-monolith-xrRazom](https://github.com/Riabkov/xray-monolith-xrRazom)** — our fork. Kept as a **separate repository** from xrRazom (Lua scripts). The two repos are linked by a version pin, not a git submodule:

- Engine repo publishes compiled `AnomalyDX*.exe` as a GitHub Release artifact
- xrRazom documents the required engine tag in `bin/engine_version.txt`
- Different build cadences: engine changes are infrequent (C++ bindings); script changes are frequent (Lua)

Upstream base: **[github.com/themrdemonized/xray-monolith](https://github.com/themrdemonized/xray-monolith)**
(latest release 2026-03-29, VS2022). GNS must be integrated manually from the official Valve release —
xrLil-Batya was investigated and has zero GNS integration. See [Build Integration](build_integration.md).

### New source files to add

```
src/xrGame/
  xrr_net_manager.h           — SteamGameManager C++ class declaration
  xrr_net_manager.cpp         — GNS session management, host/client logic
  xrr_net_manager_script.cpp  — LuaBind registration
  xrr_player_manager.h
  xrr_player_manager.cpp      — per-player state, task sync, emission sync
  xrr_player_manager_script.cpp
  xrr_net_sockets.h           — ServerSocket / ClientSocket wrappers
  xrr_net_sockets.cpp
  xrr_net_sockets_script.cpp
  xrr_net_rpc.h               — typed RPC dispatcher (replaces string-eval)
  xrr_net_rpc.cpp
```

### LuaBind registration pattern

```cpp
// xrr_net_manager_script.cpp
#include "xrr_net_manager.h"
#include <luabind/luabind.hpp>

void xrr_net_manager_script_register(lua_State* L)
{
    using namespace luabind;
    module(L)
    [
        class_<XrrNetManager>("SteamGameManager")
            .def("GetFlag",               &XrrNetManager::is_host)
            .def("GetNickName",           &XrrNetManager::get_nickname)
            .def("GetMySNETID",           &XrrNetManager::get_my_snetid)
            .def("GetPlayerManager",      &XrrNetManager::get_player_manager)
            .def("OnICustomScriptAction", &XrrNetManager::rpc_script_action)
            .def("OnIInteract",           &XrrNetManager::rpc_interact)
            .def("OnEntitySpawned",       &XrrNetManager::rpc_entity_spawned)
            // ... all other methods
    ];
}

// Wire into registration chain in script_game_object.cpp or equivalent entry point
```

### C++ architecture requirements

**`XrrNetManager` is a facade, not a monolith.**
The Lua API surface forces 25+ methods onto one object (matching `SteamGameManager()`).
Internally, keep subsystems as separately instantiated classes owned by `XrrNetManager`:

```
XrrNetManager          — Lua-facing facade (xrr_net_manager.h)
  XrrConnectionManager — GNS session, listen/connect, peer lifetime
  XrrPlayerRegistry    — per-player state, ID translation table
  XrrRpcDispatcher     — typed message routing, thread-safe receive queue
  XrrBulkSync          — join-time state snapshot (Phase 3)
```

**`GetPlayerManager()` lifetime contract.**
`get_player_manager()` must return a pointer valid for the entire Lua state lifetime.
If `XrrPlayerManager` is a value member of `XrrNetManager`, a raw pointer is safe as long
as `XrrNetManager` outlives all Lua references. Assert in the destructor that no Lua
references remain. Never return a pointer to a temporary.

**RPC receive thread-safety.**
LuaJIT's Lua state is not thread-safe. GNS message polling must follow this pattern:

1. Poll/callback thread reads GNS messages → enqueues into a lock-free ring buffer.
2. Main game update tick drains the ring buffer → dispatches to Lua callbacks.

Dispatching directly to Lua from a GNS callback thread causes memory corruption.

### Wire protocol

The STogether string-eval RPC is the single biggest security and debuggability problem.
Replace with a typed binary protocol over GNS reliable messages. Full specification:
**[protocol_spec.md](protocol_spec.md)**

Summary: `[1 byte: message_type][msgpack payload]`. `HELLO` handshake on connect,
all wire IDs are server IDs, no open string-eval dispatch. Payload library: MessagePack
(header-only, MIT).

---

## Phase 2.5 — Compatibility Shim (Bridge Period)

Before removing STogether workarounds from the Lua layer, run a bridge period where the
new C++ types coexist under temporary names. This allows one-module-at-a-time migration
rather than a risky simultaneous cutover.

**Approach:**

1. Register new types under prefixed names alongside the old ones:
   - `XrrGameManager` (becomes `SteamGameManager` in Phase 3)
   - `XrrPlayerManager`, `XrrServer`, `XrrClient`

2. Port `xrr_core.script` first — it is the lowest-level dependency.

3. Port each `xrr_*.script` one by one. Both type-sets are callable during this period.

4. Run integration tests against the `Xrr*` types for each module before moving to the next.

**Exit condition:** All `xrr_*.script` modules pass using `XrrGameManager` types.
No remaining calls to the STogether `SteamGameManager()` constructor. Only then does
Phase 3 rename `XrrGameManager` → `SteamGameManager` and delete the shim registrations.

---

## Phase 3 — Xray-monolith Lua Script Updates

Once the new C++ layer is in place, update `xrr_core.script` to remove workarounds that exist
only because of STogether limitations:

- Remove `serialize_table_simple()` — replaced by MessagePack at C++ layer
- Remove `OnICustomScriptAction` string-eval calls — replaced by typed RPC methods
- Remove `INVALID_ID` race workarounds — fix at the C++ ID translation layer
- The `AwaitThing` semaphore pattern can stay but becomes a proper callback registration

---

## Phase 4 — Anomaly exe distribution

The resulting artifact is a set of modified `AnomalyDX*.exe` files (all 8 renderer variants)
built from our xray-monolith fork. Ship them alongside `gamedata/scripts/xrr_*.script`.

**Note:** GNS and its runtime deps are NOT part of vanilla Anomaly — they were added by STogether.
Do not copy DLLs from the mod. Source each from its official origin.

Vanilla Anomaly `bin/` that we keep as-is: `icudt65.dll`, `icuuc65.dll`, `discord_game_sdk.dll`,
`soft_oal.dll`, `tbb.dll`.

Checklist:

- [ ] Our modified Anomaly executables (all 8 DX variants) — built from our xray-monolith fork
      _(xrGame, xrCore, etc. are static libs linked into the exe — no separate DLLs to ship)_
- [ ] GameNetworkingSockets.dll — official [Valve GNS release](https://github.com/ValveSoftware/GameNetworkingSockets/releases)
- [ ] libcrypto-3-x64.dll — bundled with official GNS release (OpenSSL dep)
- [ ] libprotobuf.dll — bundled with official GNS release
- [ ] steam_api64.dll — Steamworks redistributable
- [ ] gamedata/scripts/xrr_*.script (the Lua mod layer)
- [ ] No STogether files, no mod-sourced DLLs, no OptickCore.dll

**Runtime requirement (SDR):** xrRazom networking requires the Steam client to be
running and the user logged in. SDR has no offline path. Document this in the user-facing
README as a hard prerequisite, not an "optional" feature. If Steam is unavailable at
launch, `XrrNetManager::instance()->is_online()` should return `false` and the co-op
menu should surface a clear error rather than silently failing.

---

## Summary: Build from scratch → typed protocol → clean distribution

```
themrdemonized/xray-monolith  (our upstream base, VS2022 2026-03-29)
  + GNS headers + import lib  (official Valve release, see build_integration.md)
  + src/xrGame/xrr_net_*.cpp  (our C++ binding layer)
  ↓ compile (VS2022)
Our AnomalyDX*.exe (all 8 variants)  ← xrGame.lib statically linked in
  + gamedata/scripts/xrr_*.script
  + GameNetworkingSockets.dll + libcrypto + libprotobuf  (official Valve GNS release)
  + steam_api64.dll                                      (Steamworks redistributable)
= xrRazom release — zero STogether code
```

---

## Related documents

- [protocol_spec.md](protocol_spec.md) — full wire protocol specification
- [build_integration.md](build_integration.md) — GNS vcxproj integration and version pinning
