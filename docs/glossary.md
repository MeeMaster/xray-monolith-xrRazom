# Glossary

## A

**A-Life** (Artificial Life)
X-Ray engine's simulation system that manages all NPC and creature behavior across the entire game world, even in areas the player isn't in. On host it runs fully; on clients it is NOPed out by xrRazom's patch layer.

**Alife object / SE object** (Server Entity)
An object registered in the A-Life simulation. Has a stable server-side ID that is consistent across all machines. Distinct from a *local object* (the renderable game entity that only exists on the machine where the object is currently loaded).

**Anomaly** (STALKER Anomaly)
A standalone free mod/total conversion of S.T.A.L.K.E.R.: Call of Pripyat, version 1.5.3. The base game xrRazom runs on top of.

## B

**Binder**
A Lua class attached to a game object via `object:bind_object(binder)` that receives engine lifecycle callbacks: `net_spawn`, `net_destroy`, `update`, etc. `xrr_binder_player.script` implements the remote player binder.

## C

**CUI** (Custom UI)
X-Ray's engine-native UI framework used to build in-game windows, HUD elements, and dialogs in C++/Lua.

**clsid** (Class ID)
An integer constant identifying an object's C++ class in the X-Ray engine (e.g. `clsid.actor`, `clsid.online_offline_group`). Used for fast type checks without string comparisons.

## D

**DLL** (Dynamic-Link Library)
A Windows binary that exposes functions/types to other executables at runtime. In xrRazom's context: the closed-source STogether modification compiled into the Anomaly `.exe` that exposes `SteamGameManager`, `SteamServer`, `SteamClient` to Lua.

**DLTX**
LTX differential loading — a themrdemonized xray-monolith extension that lets mods patch individual LTX config keys instead of replacing entire files.

**DXML**
Lua-driven XML manipulation — a themrdemonized xray-monolith extension that lets mods patch UI XML at runtime.

## G

**GNS** (GameNetworkingSockets)
Valve's open-source (BSD licensed) networking library providing reliable UDP transport, NAT traversal, and AES-GCM-256 encryption. **Not** shipped with vanilla Anomaly — added to the STogether distribution's `bin/` as `GameNetworkingSockets.dll` + deps (`libcrypto-3-x64.dll`, `libprotobuf.dll`). xrRazom sources GNS from the [official Valve release](https://github.com/ValveSoftware/GameNetworkingSockets/releases) rather than copying from STogether.

**GVid / game_vertex_id**
A vertex in the game's navigation graph used by A-Life for inter-level routing. Required alongside `level_vertex_id` when spawning objects.

## H

**Host**
The player whose machine runs the full A-Life simulation. Also acts as a normal client simultaneously (listen-server topology). If the host disconnects, the session ends — there is no host migration.

## I

**info_portion**
A named flag stored on the actor used by X-Ray's dialog/quest system to track story state (e.g. `"barrier_defense_zombie_finished"`). Gives and disables replicate bidirectionally any↔any, except for names in the send filter (`net/xrr_info_filter.cpp`) — per-machine state that must never reach the wire. `XrrNet():BlockInfoPortion(name)` is the hook that adds to that filter, i.e. it *prevents* propagation.

**INVALID_ID**
The sentinel value `65535` used by X-Ray to mean "no object" or "not found." A known race condition exists where `GetLocalIDByServerID()` returns `65535` before the DLL's translation table is populated, silently treating it as a real ID.

## L

**Listen-server**
A network topology where one player's machine acts as both the game server (running simulation) and a client (playing the game). xrRazom uses this model — one player is host, others are clients.

**Local ID**
The object ID valid only on the current machine. Differs from server ID across machines. Every cross-machine object reference must go through `GetLocalIDByServerID()` / `GetServerIDByLocalID()` translation.

**LuaBind**
The C++ template library X-Ray uses to expose C++ classes and functions to Lua. Class registrations live in `*_script.cpp` files and use `luabind::module(L)[ class_<T>("Name").def(...) ]`.

**LVid / level_vertex_id**
A navigation mesh vertex on the current level used for pathfinding and spawn placement.

## M

**MCM** (Mod Configuration Menu)
A standard Anomaly addon providing an in-game settings UI for mods. xrRazom uses it to expose settings like `MaxPlayers`, `FriendlyFire`, `ResurrectTimeout`, `ChatKeyBind`, etc. Settings fall back to hardcoded defaults if MCM is not installed.

**MessagePack**
A compact binary serialization format (like JSON but smaller/faster). Planned replacement for `serialize_table_simple()` in xrRazom's typed protocol rewrite.

**Monkey-patching**
Replacing a function on an existing Lua table at runtime without modifying the original file. xrRazom's entire patch layer works this way: `local _orig = module.func; module.func = function(...) ... _orig(...) end`.

## N

**NOP** (No Operation)
Replacing a function with one that does nothing (or returns a fixed value). xrRazom's client patch layer NOPs ~50 evaluator functions to prevent clients from running host-only simulation code.

## P

**P2P** (Peer-to-Peer)
A network architecture where machines connect directly to each other rather than through a central server. xrRazom uses Steam P2P (via GNS) for the actual packet transport.

**pstor** (Persistent Storage)
X-Ray's per-actor key-value store (`db.storage[actor_id].pstor`) used to persist task variables, quest state, etc. across saves.

**PDA**
The in-game personal device UI showing the map, contacts, tasks, and rankings. `xrr_pda_sync.script` handles synchronizing map markers to joining clients.

## R

**RPC** (Remote Procedure Call)
Calling a function on another machine as if it were local. xrRazom currently uses a string-eval RPC: `GameManager:OnICustomScriptAction(module, func, args_string)` causes the remote to execute `module.func(loadstring("return " .. args_string)())`. This is the primary security and debuggability weak point, targeted for replacement with a typed binary protocol.

## S

**SE object** — see *Alife object*

**Server ID**
The object ID that is consistent across all machines in the session. Assigned by the A-Life simulation. Clients must translate to local IDs before interacting with objects.

**SIMBOARD**
The global `sim_board` instance managing squad-smart-terrain relationships. `SIMBOARD.smarts_by_names` and `SIMBOARD.smarts` are frequently accessed in task sync code.

**STogether** (STALKER Together)
The Russian co-op mod (by Werasik2aa / Monokit) that xrRazom is a rewrite of. Its modified Anomaly executables are the closed-source dependency xrRazom aims to eliminate.

**String-eval RPC** — see *RPC*

## U

**UE4SS** (Unreal Engine 4 Script System / now UE5SS)
A Lua scripting framework for Unreal Engine games via DLL injection. Relevant to the STALKER 2 co-op planning docs but not to xrRazom (which runs on X-Ray).

## W

**Wire format / wire protocol**
The binary layout of data as it travels over the network. STogether's wire format is opaque (closed source). xrRazom's replacement plan defines its own typed protocol (message type byte + MessagePack payload) instead of inheriting STogether's format.

## X

**X-Ray Engine**
The game engine used by all three original S.T.A.L.K.E.R. games. Version 1.6.02 (Call of Pripyat) is the base for xray-monolith.

**xray-monolith**
The community 64-bit fork of X-Ray 1.6.02 used by STALKER Anomaly. Open source (non-commercial). Primary development fork and our upstream base: `github.com/themrdemonized/xray-monolith` (VS2022, active). Our fork: `github.com/Riabkov/xray-monolith-xrRazom`. GNS is integrated manually from the official Valve release — see [build_integration.md](build_integration.md). (The xrLil-Batya fork previously listed as a GNS source was investigated and contains zero GNS integration.)

**xrRazom**
This project. A co-op multiplayer mod for STALKER Anomaly. Ukrainian rewrite of STogether. Name: `xr` (X-Ray prefix) + *Razom* (Разом = "together" in Ukrainian).
