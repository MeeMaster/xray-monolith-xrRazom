# xrRazom — Architecture

## Technology Stack

| Layer | Technology |
|---|---|
| Game engine | X-Ray Engine (STALKER Anomaly 1.5.3) |
| Script runtime | Lua 5.1 (embedded in engine) |
| Networking | Custom C++ DLL via Steam GameNetworkingSockets (P2P) |
| UI framework | Engine-native CUI (`CUIScriptWnd`, `CScriptXmlInit`) |
| Settings | Anomaly MCM (Mod Configuration Menu) |
| IDE | VS Code + sumneko Lua LSP (`.luarc.json`, `.vscode/settings.json`) |

The game has no native multiplayer. The C++ DLL inserts itself between the engine and the Lua
scripts, intercepting alife events and routing them over Steam P2P sockets.

---

## Host/Client Model

STogether (and by extension xrRazom) use a **listen-server** model — one player is both
host and client simultaneously:

```
Host player
├─ Runs full X-Ray alife simulation (AI, physics, spawning)
├─ Receives all game events first
└─ Replicates state to connected clients via DLL

Client players
├─ X-Ray alife simulation is mostly disabled (NOPed by xrr_patch_client)
├─ Receive entity spawn/despawn events from host
└─ Request host to perform privileged operations (spawn, task give, etc.)
```

Clients are "dumb renderers": they display what the host tells them. All authoritative
state lives on the host.

---

## Module Layers

```
┌─────────────────────────────────────────────────────┐
│  xrr_callbacks.script  — single on_game_start()     │  Entry point
│  Applies all patches; registers all callbacks        │
└─────────────────┬───────────────────────────────────┘
                  │ calls apply() on each patch module
┌─────────────────▼───────────────────────────────────┐
│  Patch layer                                         │  Monkey-patching
│  xrr_patch_game.script    — shared game patches      │
│  xrr_patch_quests.script  — quest/task/trade sync    │
│  xrr_patch_client.script  — client NOP patches       │
│  xrr_patch_server.script  — server patches           │
└─────────────────┬───────────────────────────────────┘
                  │ patches call into / reference
┌─────────────────▼───────────────────────────────────┐
│  Core layer                                          │  Foundations
│  xrr_core.script                                     │
│  ├─ Constants: INVALID_ID=65535, MCM_PATH="xrrazom"  │
│  ├─ DLL handles: GameManager, ServerSocket,          │
│  │               ClientSocket                        │
│  ├─ Type helpers: IsStalker, IsFood, IsWeapon…       │
│  ├─ Position extraction helper (_extract_pos)        │
│  └─ alife_create_* / alife_release_* wrappers        │
└─────────────────┬───────────────────────────────────┘
                  │ LuaBind API calls
┌─────────────────▼───────────────────────────────────┐
│  C++ engine layer  (xray-monolith-xrRazom)           │  C++ / Steam GNS
│  XrrNetManager  → SteamGameManager() Lua global     │
│  XrrServer      → SteamServer()      Lua global     │
│  XrrClient      → SteamClient()      Lua global     │
│  XrrRpcDispatcher — typed binary RPC (xrr_buf.h)    │
│  XrrPlayerManager — peer registry, ID translation   │
└─────────────────────────────────────────────────────┘

┌─────────────────────────────────────────────────────┐
│  Network event receivers (DLL → Lua callbacks)       │  Net I/O
│  xrr_net_client.script  — OnPlayerConnected, etc.   │
│  xrr_net_server.script  — OnPlayerConnected (host), │
│                           IsUsedStorage             │
└─────────────────────────────────────────────────────┘

┌─────────────────────────────────────────────────────┐
│  Specialised subsystems                              │  Features
│  xrr_binder_player.script  — remote actor binder    │
│  xrr_pda_sync.script       — map marker sync        │
│  xrr_chat.script           — in-game chat UI        │
│  xrr_mcm.script            — MCM settings           │
└─────────────────────────────────────────────────────┘
```

---

## Data Flow: Client Spawning an Entity

```
Client calls alife_create_client(section, pos, lid, gid)
    │
    └─► GameManager:OnQuestSpawner(se_obj)   [RPC to host]
            │
            └─► Host: spawns entity via normal alife()
                    │
                    └─► GameManager:OnEntitySpawned(se_obj, netid)  [notify client]
                            │
                            └─► Client: OnEntitySpawned() sets AwaitThing = se_obj
                                    │
                                    └─► alife_create_awaite callback fires
```

---

## Data Flow: Task Sync on Player Join

```
Host: OnPlayerConnected fires (xrr_net_server)
    │
    ├─ PlayerManager:SyncTaskWith(netid, task, giver, stage)  for each active task
    ├─ xrr_patch_quests.sync_task_variables(task_id, netid)   pstore vars
    ├─ PerformRespawnTaskObjects(tma, netid)                   entity visibility
    ├─ remote_sync_ongoing_tasks → dialogs.remote_sync_ongoing_tasks
    ├─ sync_map_spots(netid)     → xrr_pda_sync
    ├─ sync_story_npc_markers(netid) → xrr_pda_sync
    ├─ sync_array_diffs → game_difficulties.sync_array_diffs
    ├─ treasure_manager.sync_all_stashes(netid)
    └─ item_backpack.sync_all_stashes(netid)
```

---

## RPC Mechanism

All cross-machine calls use **typed binary messages** over GNS reliable transport.
Format: `[1 byte: message_type][LE binary payload]`. See [protocol_spec.md](protocol_spec.md)
for the full message table and field encoding.

Outbound: Lua calls a method on `GameManager` (e.g. `OnIInteract`, `OnCustomSound`).
C++ packs the fields with `XrrWriter`, prepends the type byte, and sends via GNS.

Inbound: `XrrRpcDispatcher` drains the thread-safe queue each tick, decodes with
`XrrReader`, and calls the appropriate Lua callback (`OnPlayerInteracted`, `OnPlaySound`,
etc.) via `lua_pcall`.

`OnICustomScriptAction` (string-eval RPC) is a **no-op** in Phase 2 — it compiles for
backward compatibility but logs a warning and sends nothing. Callers must be migrated to
typed messages.

---

## Key Global State (set in xrr_core)

| Global | Type | Purpose |
|---|---|---|
| `GameManager` | userdata | Main DLL controller (host & client) |
| `ServerSocket` | userdata | Server socket handle |
| `ClientSocket` | userdata | Client socket handle |
| `GameLoaded` | boolean | True after `actor_on_first_update` fires |
| `GlobalLastPosition` | vector | Last saved actor position (save/load bridge) |
| `AwaitThing` | se_obj | Semaphore: entity the DLL just spawned for us |
| `IDead` | boolean | Actor is dead |
| `AllowResurrect` | boolean | MCM: allow resurrection |
| `ResurrectTimeout` | number | MCM: seconds before resurrect |
| `ShowMarks` | boolean | MCM: show player map marks |
| `ShowNames` | boolean | MCM: show player names |
| `ClearInvOnDeath` | boolean | MCM: clear inventory on death |
| `DropInvOnDeath` | boolean | MCM: drop inventory on death |
| `MaxPlayers` | number | MCM: max simultaneous players |
| `FriendlyFire` | boolean | MCM: friendly fire on/off |
| `TransitToLevel` | boolean | MCM: sync level transitions |
| `SectionCheck` | boolean | MCM: section mismatch validation |
| `ChatKeyBind` | number | MCM: DIK key for chat toggle |
| `ShowStats` | boolean | MCM: network stats overlay |

---

## DLL API Surface

Full contract documented in `xrr_core.script` comments. Key calls:

| Call | Direction | Purpose |
|---|---|---|
| `SteamGameManager()` | → DLL | Get singleton controller |
| `GameManager:GetFlag()` | → DLL | True if this instance is host |
| `GameManager:GetMySNETID()` | → DLL | This player's Steam Net ID |
| `GameManager:OnICustomScriptAction(mod,fn,args,self[,id])` | → DLL | String-eval RPC |
| `GameManager:OnICustomAnimation(anim,sec,bool,dur)` | → DLL | Broadcast animation |
| `GameManager:OnIChatMSG(text)` | → DLL | Send chat |
| `GameManager:OnEntitySpawned(se_obj,netid)` | → DLL | Notify client of spawn |
| `GameManager:OnQuestSpawner(se_obj)` | → DLL | Client requests host spawn |
| `GameManager:RequestEntityDespawn(se_obj)` | → DLL | Client requests despawn |
| `GameManager:GetLocalIDByServerID(id)` | → DLL | ID translation: server→local |
| `GameManager:GetServerIDByLocalID(id)` | → DLL | ID translation: local→server |
| `GameManager:BlockInfoPortion(name)` | → DLL | Prevent info portion broadcast |
| `GameManager:SetDrawPlayerMarks(m,n)` | → DLL | HUD player markers |
| `PlayerManager:SyncTaskWith(netid,t,giver,stage)` | → DLL | Send task to one player |
| `PlayerManager:SyncEmissionPsy(netid,psy,active)` | → DLL | Sync surge/psi-storm |
| `OnEntitySpawned(se_obj)` | DLL → | Host spawned entity for client |
| `OnPlayerConnected(netid,name)` | DLL → | Player joined |
| `OnPlayerDisconnected(netid,name)` | DLL → | Player left |
| `OnPlayerTask(...)` | DLL → | Task state update from host |
| `OnForcedTaskState(netid,id,state)` | DLL → | Task force-completed/failed |
| `OnPlayerInteracted(netid,type,id,state)` | DLL → | Campfire/door/button used |
| `OnPlaySound(name,pos,npid)` | DLL → | Play sound on client |
| `IsUsedStorage(npc)` | DLL → | Host: does this corpse/box have loot? |
