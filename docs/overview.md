# xrRazom — Project Overview

## Origin and Motivation

xrRazom is a co-op multiplayer mod for **STALKER Anomaly**, itself a community continuation of
the STALKER trilogy developed by **GSC Game World, Kyiv, Ukraine**.

It originated as a reverse-engineering exercise targeting **STogether** — a Russian-made co-op mod
by *Werasik2aa* and *Monokit* — whose authors publicly disregard GSC's attribution requirements
for derivative works. The decision to take the mod as a "war trophy," strip it to its
architecture, and rewrite it cleanly under Ukrainian authorship is both a technical and political
act.

The name **xrRazom** combines:
- `xr` — the X-Ray engine prefix, conventional in Anomaly modding
- `Razom` (Разом) — Ukrainian for *together*; also the solidarity slogan "Разом нас багато"
  (*Together we are many*)

## Goals

| Goal | Status |
|---|---|
| Full rewrite of all 12 Lua script files | Complete |
| New naming convention (`xrr_*`) | Complete |
| Known bugs fixed (e.g. undefined `cls` in alife_release) | Complete |
| MCM namespace changed from `werasik2aa` → `xrrazom` | Complete |
| DLL API surface documented | Complete |
| Single patch entry point (no duplicate `Patch()` calls) | Complete |
| O(n=65534) scan replaced in `sync_story_npc_markers` | Complete |
| Original files preserved as reference | Complete |
| Originals deleted after validation | Pending |
| C++ engine layer (GNS + LuaBind replacement for STogether DLL) | Complete — `XrrNetManager` live; LAN host+peer verified |
| Client level load — peer joins host's level | Complete (Sprint B, 2026-04-21) — peer spawns at host position, both logs clean |

## What Was Not Changed

- The compiled C++ DLL (`STogether_DLL.dll` or equivalent) — **replaced in Phase 2.**
  `xray-monolith-xrRazom` now provides `XrrNetManager`, `XrrServer`, `XrrClient` as
  open-source C++ registered via LuaBind, exposing the same `SteamGameManager()` /
  `SteamServer()` / `SteamClient()` Lua globals. Zero STogether binary code ships.
- The `configs/`, `textures/`, `meshes/`, `sounds/`, `db/` directories — untouched.
  Only `gamedata/scripts/` is in scope.
- Animation section names in `GameManager:OnICustomAnimation(...)` calls — these reference
  NPC animation configs and cannot be renamed without touching config files outside scope.

## File Map: Original → New

| Original (STogether) | New (xrRazom) | Role |
|---|---|---|
| `MPMain_STOGETHER.script` | `xrr_core.script` | Globals, constants, alife wrappers, type helpers |
| `MPMain_Client_STOGETHER.script` | `xrr_patch_client.script` | Client-side NOP patches |
| `MPMain_Server_STOGETHER.script` | `xrr_patch_server.script` | Server-side patches |
| `MPMain_GamePatches_STOGETHER.script` | `xrr_patch_game.script` | Shared game patches |
| `MPMain_QuestPatches_STOGETHER.script` | `xrr_patch_quests.script` | Quest/task/trade sync |
| `MPCallbacks_STOGETHER.script` | `xrr_callbacks.script` | Single entry point |
| `MClientCall_STOGETHER.script` | `xrr_net_client.script` | Incoming net event handlers |
| `MServerCall_STOGETHER.script` | `xrr_net_server.script` | Outgoing server event handlers |
| `MBindStalker_STOGETHER.script` | `xrr_binder_player.script` | Remote player actor binder |
| `SpotsSync.script` | `xrr_pda_sync.script` | PDA/map marker sync |
| `MChatbox_STOGETHER.script` | `xrr_chat.script` | In-game chat UI |
| `radmp_multiplayer_mcm.script` | `xrr_mcm.script` | MCM settings (id: `xrrazom`) |
