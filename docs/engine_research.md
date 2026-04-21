# Engine Research: xray-monolith & Lua Binding Mechanism

## Engine Identity

STALKER Anomaly 1.5.3 uses **X-Ray Monolith Edition** (`xray-monolith`) — a 64-bit community
fork of X-Ray 1.6.02, derived from Call of Chernobyl 1.4.22 modifications on top of the base
Call of Pripyat engine. It is **not** the same codebase as OpenXRay/xray-16; it diverged before
OpenXRay's major refactoring.

## Source Availability

| Repository | URL | Notes |
| --- | --- | --- |
| Canonical upstream | [bitbucket.org/anomalymod/xray-monolith](https://bitbucket.org/anomalymod/xray-monolith) | Access sometimes restricted |
| Primary community fork | [github.com/themrdemonized/xray-monolith](https://github.com/themrdemonized/xray-monolith) | Most active; latest release 2026-03-29, VS2022 |
| LuaJIT GC64 fork | [github.com/dtrail/xray-monolith-gc64-update](https://github.com/dtrail/xray-monolith-gc64-update) | Breaks 2 GB Lua limit; TBB malloc |
| GNS fork (stale) | [github.com/xrLil-Batya/xray-monolith](https://github.com/xrLil-Batya/xray-monolith) | Had GNS integrated; no longer maintained |
| OpenXRay (COP lineage) | [github.com/OpenXRay/xray-16](https://github.com/OpenXRay/xray-16) | ~3500 stars; different branch but same LuaBind patterns |

**License:** Non-commercial use only (all forks). Acceptable for xrRazom as a free mod.

## Lua Binding Mechanism

### Library

X-Ray uses **LuaBind** — a customized deboostified fork:
[OpenXRay/luabind-deboostified](https://github.com/OpenXRay/luabind-deboostified).
Anomaly's xray-monolith uses a further-optimized version (functor cache patch by themrdemonized).

### Registration Pattern

Every subsystem that exposes C++ to Lua has a `static void script_register(lua_State* L)`
function in a `*_script.cpp` file:

```cpp
// Example from level_script.cpp
using namespace luabind;
module(L, "level")
[
    def("get_weather",      &get_weather),
    def("set_time_factor",  &set_time_factor),
    class_<xrTime>("CTime")
        .def(constructor<>())
        .def("get", &xrTime::get)
];
```

In xray-monolith the registrations chain through `CScriptGameObject::script_register()` across
hundreds of `*_script.cpp` files. Adding a new class means:

1. Create `src/xrGame/steam_manager_script.cpp` with the `script_register` function.
2. Add a `class_<T>("SteamGameManager").def(...)` binding.
3. Wire it into the registration chain.
4. Recompile xrGame.dll.

### Key Source Paths (xray-monolith)

```text
src/xrGame/script_game_object.cpp        — root of game object Lua API
src/xrGame/script_game_object_script.cpp — method registrations
src/xrGame/level_script.cpp              — level/game/relation_registry modules
src/xrGame/*_script.cpp                  — per-subsystem registrations (hundreds)
src/xrScriptEngine/ScriptExporter.hpp    — node/macro system (OpenXRay pattern)
```

## Engine Integration Options

### Option A — Fork xray-monolith and recompile (RECOMMENDED)

Our fork: **[github.com/Riabkov/xray-monolith-xrRazom](https://github.com/Riabkov/xray-monolith-xrRazom)**,
based on `themrdemonized/xray-monolith` (VS2022, 2026-03-29 — the active upstream; xrLil-Batya is stale).
Add new `*_script.cpp` files implementing `SteamGameManager`, `ServerSocket`, `ClientSocket`,
`PlayerManager` bound via LuaBind, wrapping **Valve's open-source GameNetworkingSockets**
(BSD licensed: [github.com/ValveSoftware/GameNetworkingSockets](https://github.com/ValveSoftware/GameNetworkingSockets)).
GNS integration needs to be done manually (not present in themrdemonized upstream).

Pros: clean, maintainable, fully owned, no injection hacks, same pattern as all existing mods.
Cons: requires C++ build toolchain (VS2022), distributing modified exe.

### Option B — DLL injection + lua_State hook

Inject a DLL into the Anomaly process, locate the `lua_State*` via xrScriptEngine.dll exports,
call `luabind::module(state)[...]` from injected code. Demonstrated by
[alpet83/Lua-Interceptor](https://github.com/alpet83/Lua-Interceptor) (Delphi/SoC proof-of-concept).

Pros: no recompile needed.
Cons: fragile, injection is a code smell, requires process-level access, anticheat-hostile.

### Option C — INC (Universal Modular Infrastructure)

Proprietary closed-source host that wraps the Anomaly engine. Strictly prohibited for use in
third-party projects. **Not viable.**

## Networking Library

**GameNetworkingSockets (GNS)** — [github.com/ValveSoftware/GameNetworkingSockets](https://github.com/ValveSoftware/GameNetworkingSockets)

- BSD licensed (open source, free for any use)
- **Not** present in vanilla Anomaly — added by STogether. Source from the official Valve GNS release (see [Build Integration](build_integration.md))
- Provides: reliable UDP, NAT traversal, AES-GCM-256 encryption, Steam P2P identity
- STogether's networking is built on GNS — we can use the same library

**StalkerSteamTunnel** (already in this repo's parent) provides a C# UDP↔Steam P2P bridge
that is complementary and can serve as the relay tier if needed.

## Notable Precedents

| Project | Relevance |
| --- | --- |
| themrdemonized modded exes | Pattern for adding Lua callbacks and new C++ objects to xray-monolith |
| xrMPE | Replaced DirectPlay with GNS in a full engine recompile — architectural reference |
| Ray of Hope | 64-bit X-Ray fork for MMO/co-op; closed-source but confirms viability of deep engine changes |
