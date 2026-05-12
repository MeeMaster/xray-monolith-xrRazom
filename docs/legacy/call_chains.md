# xrRazom — Call Chains

This document traces execution flow for every major path in the mod.
Legend: `→` means "calls/invokes", `⇒` means "RPC over DLL to remote machine".

---

## 0. Module load order

Lua modules are loaded by the engine on demand when first referenced. No patching
happens at module load time. The only side effects at load are in `xrr_core.script`:
- DLL handles acquired: `GameManager`, `ServerSocket`, `ClientSocket`
- Global state initialized: `GameLoaded = false`, `IDead = false`, etc.
- All alife wrappers, type helpers, and settings globals defined.

---

## 1. Startup — `on_game_start()`

**Entry:** engine calls `xrr_callbacks.on_game_start()`

```
xrr_callbacks.on_game_start()
  → xrr_patch_game.apply()
      (wraps: surge, psi-storm, sounds, door, button, campfire, sleep,
              inventory, workshop, treasure, PDA, rankings, news, rewards)
      → xrr_patch_quests.apply()          ← chained at end of game patch
          (wraps: task give/check, NPC busy state, trade sync, task generation)
          → GameManager:BlockInfoPortion() ← blocks host-only story flags from broadcasting
  → [if host] xrr_patch_server.apply()   ← placeholder, currently empty
  → [if client] xrr_patch_client.apply() ← NOPs ~50 evaluators/scheme callbacks
  → xrr_patch_quests.on_game_start()
      → RegisterScriptCallback("GUI_on_show",  ...)  ← NPC dialog open handler
      → RegisterScriptCallback("GUI_on_hide",  ...)  ← NPC dialog close handler
  → xrr_pda_sync.on_game_start()
      → RegisterScriptCallback(...)                  ← map spot callbacks
  → RegisterScriptCallback("actor_on_first_update", actor_on_first_update)
  → RegisterScriptCallback("on_game_load",          on_game_load)
  → RegisterScriptCallback("actor_on_item_take",    actor_on_item_take)
  → RegisterScriptCallback("actor_on_item_use",     actor_on_item_use)
  → RegisterScriptCallback("on_key_press",          on_key_press)
  → RegisterScriptCallback("actor_on_interaction",  actor_on_interaction)
  → RegisterScriptCallback("actor_on_sleep",        actor_on_sleep)
  → RegisterScriptCallback("on_option_change",      RestoreSettings)

xrr_patch_game.on_game_start()   ← registered separately inside apply()
  → [on game load, host only]
      RegisterScriptCallback("npc_on_death_callback",     on_entity_death)
      RegisterScriptCallback("monster_on_death_callback", on_entity_death)
  → RegisterScriptCallback("actor_on_item_take_from_box", ...)
  → RegisterScriptCallback("save_state", ...)
  → RegisterScriptCallback("load_state", ...)
```

**After `actor_on_first_update` fires (actor is ready):**
```
actor_on_first_update()
  → GameLoaded = true
  → GameManager:SetGameLoaded(true)
  → GameManager:OnRequest()       ← DLL signals host/peers this client is ready
```

**After `on_game_load` fires (savegame loaded):**
```
on_game_load()  [xrr_callbacks]
  → alife():actor():set_character_name(GameManager:GetNickName())
  → GlobalLastPosition = db.actor:position()
  → save_var(db.actor, "force_all_talk", true)

on_game_load()  [xrr_patch_game]
  → [host only] register death callbacks
```

---

## 2. Player connects to session

### 2a. DLL → Lua: connection confirmed

```
DLL fires xrr_net_client.OnConnected(state)
  → [if in level] news_manager.send_tip(...)     ← "Connected as host/client"
  → [if not in level yet] show faction select UI
```

### 2b. Host side: new client joins

```
DLL fires xrr_net_server.OnPlayerConnected(player_netid, nickname)
  → [skip if self]
  → for each active task in tm.task_info:
      PlayerManager:SyncTaskWith(netid, task, giver_id, stage)
      xrr_patch_quests.sync_task_variables(task_id, netid)
        → GameManager:OnICustomScriptAction("dialogs","remote_task_var_sync", ...)
                                                  ⇒ client dialogs.remote_task_var_sync()
      CreateTimeEvent → xrr_patch_quests.PerformRespawnTaskObjects(tma, netid)
        → GameManager:OnEntitySpawned(se_obj, netid)
                                                  ⇒ client OnEntitySpawned()
  → GameManager:OnICustomScriptAction("dialogs","remote_sync_ongoing_tasks", ...)
                                                  ⇒ client dialogs.remote_sync_ongoing_tasks()
  → PlayerManager:SyncEmissionPsy(netid, false, surge_active)
  → PlayerManager:SyncEmissionPsy(netid, true,  psi_active)
  → CreateTimeEvent "Sync_Spots":
      xrr_pda_sync.sync_map_spots(netid)          ⇒ client rsm()/rcm()
      xrr_pda_sync.sync_story_npc_markers(netid)  ⇒ client
  → GameManager:OnICustomScriptAction("game_difficulties","sync_array_diffs", ...)
                                                  ⇒ client game_difficulties.sync_array_diffs()
  → CreateTimeEvent "Sync_Stashes":
      treasure_manager.sync_all_stashes(netid)    ⇒ client treasure_manager.remote_sync_treasure_caches()
      item_backpack.sync_all_stashes(netid)       ⇒ client item_backpack.receive_backpacks_data()
```

### 2c. Client side: host notifies all peers of new player

```
DLL fires xrr_net_client.OnPlayerConnected(player_netid, nickname)
  → news_manager.send_tip(...)                   ← "Player X connected"
  → SendScriptCallback("onmp_player_connected", ...)
```

### 2d. Remote player actor spawns (engine binder)

```
engine calls xrr_binder_player.actor_init(npc)
  → npc:bind_object(actor_binder_mp(npc))

actor_binder_mp:net_spawn(se_abstract)
  → level.map_add_object_spot(...)               ← green dot on map
  → set callbacks: hit, item_to_ruck, item_take, item_from_box,
                   item_drop, weapon_fired, weapon_no_ammo, item_use, item_to_slot
  → db.actors[id] = { object, st, netid }

actor_binder_mp:net_destroy()
  → level.map_remove_object_spot(...)
  → clear all callbacks
  → db.actors[id] = nil
```

---

## 3. Client spawns an entity

### 3a. Simple spawn (fire and forget)

```
code calls alife_create_client(sec, pos, lid, gid)
  → [if host] → alife_create(...)               ← standard host path
  → [if client]
      _do_create(sec, pos, lid, gid)             ← local provisional object
      GameManager:OnQuestSpawner(se_obj)         ⇒ host takes ownership
      [if stalker/monster] alife():release(se_obj) ← remove local copy
```

### 3b. Spawn with callback (alife_create_awaite)

```
code calls alife_create_awaite(funca, sec, pos, lid, gid)
  → [if host]
      alife_create(...)
      funca(se_obj)                              ← immediate callback
  → [if client]
      _do_create(sec, pos, lid, gid)
      GameManager:OnQuestSpawner(se_obj)         ⇒ host takes ownership
      alife():release(se_obj)
      CreateTimeEvent("TIME_EVENT_AWAIT", 0.1, poll):
          polls AwaitThing:section_name() == sec (5 s timeout)
          when match: funca(AwaitThing)

DLL fires xrr_net_client.OnEntitySpawned(se_obj)  ← host notifies client
  → AwaitThing = se_obj                           ← semaphore set; poll unblocks
  → SendScriptCallback("onmp_entity_spawned", se_obj)
```

### 3c. Spawn with pre-release mutation (alife_create_special_awaite)

```
alife_create_special_awaite(funca, special, sec, ...)
  → [client]
      _do_create(...)
      special(se_obj)                            ← mutate SE object before host gets it
      GameManager:OnQuestSpawner(se_obj)         ⇒ host
      alife():release(se_obj)
      CreateTimeEvent poll → funca(AwaitThing)
```

### 3d. Client requests host to despawn

```
alife_release_client(se_obj)
  → [if host] alife_release(se_obj)
  → [if client] GameManager:RequestEntityDespawn(se_obj)  ⇒ host
```

---

## 4. Player opens NPC dialog

```
engine fires GUI_on_show("Dialog")              ← xrr_patch_quests callback
  → mob_trade.GetTalkingNpc() → PBusied_NPC = npc
  → GameManager:OnICustomScriptAction("dialogs","remote_configure_npc",
        {id=srv_id, busy=true, netid=my_netid}, false)
                                                ⇒ ALL: dialogs.remote_configure_npc()
                                                       npc:set_nonscript_usable(false)
                                                       npc:disable_talk()
  → [if client only]
      GameManager:OnICustomScriptAction("dialogs","request_trade_data",
            tostring(my_netid), true)           ⇒ HOST: dialogs.request_trade_data(netid)
          → mob_trade.GetTalkingNpc(netid)
          → GameManager:OnICustomScriptAction("trade_manager","sync_trade_data", ...)
                                                ⇒ CLIENT: trade_manager.sync_trade_data()
          → GameManager:OnICustomScriptAction("game_difficulties","sync_array_diffs", ...)
                                                ⇒ CLIENT

      GameManager:OnICustomScriptAction("dialogs","remote_request_generate_tasks",
            tostring(my_netid), true)           ⇒ HOST: dialogs.remote_request_generate_tasks(netid)
          → mob_trade.GetTalkingNpc(netid)
          → PBusied_NPCS[_TEMP_NPC_KEY] = { id, busy=true, netid }
          → axr_task_manager.generate_available_tasks(npc, is_sim)
          → axr_task_manager.generate_ongoing_tasks(npc, is_sim)
          → for each available task:
              sync_task_variables(tid, netid)   ⇒ CLIENT: dialogs.remote_task_var_sync()
          → GameManager:OnICustomScriptAction("dialogs","remote_sync_available_tasks", ...)
                                                ⇒ CLIENT: dialogs.remote_sync_available_tasks()
          → PBusied_NPCS[_TEMP_NPC_KEY] = nil

engine fires GUI_on_hide("Dialog")
  → GameManager:OnICustomScriptAction("dialogs","remote_configure_npc",
        {id=srv_id, busy=false, ...}, false)    ⇒ ALL: npc re-enabled
  → PBusied_NPC = nil
```

---

## 5. Player accepts a task

### 5a. Host accepts

```
task_manager.CRandomTask:give_task(task_id, task_giver_id)  [host]
  → give_task_client(task_id, task_giver_id)    ← stores in task_info
  → sync_task_variables(task_id)                ⇒ ALL: dialogs.remote_task_var_sync()
  → CreateTimeEvent → PerformRespawnTaskObjects(task_info[task_id])
      → GameManager:OnEntitySpawned(se_obj)     ⇒ ALL: clients get entity
      → GameManager:OnIGetTask(t, giver, stage) ⇒ ALL: clients get task object
```

### 5b. Client accepts

```
task_manager.CRandomTask:give_task(task_id, task_giver_id)  [client]
  → sync_task_variables(task_id)                ← local vars (noop without host data yet)
  → GameManager:OnICustomScriptAction("task_manager",
        "get_task_manager():give_task_client",
        payload, true)                          ⇒ HOST: give_task_client() + PerformRespawnTaskObjects()
```

---

## 6. Task state changes (host polling)

```
task_objects.CGeneralTask:check_task(tm)  [called every update on host]
  → _orig_check_task(self, tm)
  → [if title/desc/stage/target changed]
      sync_task_variables(self.id)              ⇒ ALL: dialogs.remote_task_var_sync()
      GameManager:OnIGetTask(t, giver, stage)   ⇒ ALL: clients update task display
      CreateTimeEvent → PerformRespawnTaskObjects(self)
```

### 6a. Task forced complete/fail

```
task_manager.CRandomTask:set_task_completed(task_id)
  → task_info[task_id].forced_status = "complete"
  → GameManager:OnForcedTaskState(task_id, "complete")  ⇒ ALL

DLL fires xrr_net_client.OnForcedTaskState(netid, task_id, task_state)
  → tsk.forced_status = task_state
  → [if complete] strip reward/removal effects from on_complete
                  so clients don't double-apply rewards
```

---

## 7. Player death

```
bind_stalker_ext.actor_on_before_death(binder, whoID)
  → [if IDead] return                          ← debounce
  → IDead = true
  → [if AllowResurrect == false]
      death_manager_mp(true, true)             ← show death screen
      GameManager:OnICustomScriptAction("bind_stalker_ext","death_manager_mp","true,true",false)
                                               ⇒ ALL: show death screen
      db.actor:kill(db.actor, true)
      return
  → [if DropInvOnDeath]
      alife_create_awaite(funca, "inv_backpack", pos, ...)
        → [awaits backpack SE to arrive]
        → level.map_add_object_spot_ser(...)   ← mark on map
        → transfer inventory to box
  → [elif ClearInvOnDeath]
      db.actor:iterate_ruck → alife_release_full(item)
  → CreateTimeEvent "xrr_resurrect" (ResurrectTimeout):
      death_manager_mp(false, false)           ← teleport to nearest friendly smart/campfire
      IDead = false
      GameManager:OnICustomAnimation("waunded_1_idle_0", ...)   ⇒ ALL: play animation
  → GameManager:OnICustomAnimation("waunded_1_idle_0", ..., 340000)  ⇒ ALL: hold animation
  → death_manager_mp(false, true)             ← show death overlay locally

bind_stalker_ext.death_manager_mp(reload, show_message)
  → [reload=false, show_message=false] teleport actor to nearest safe spot
  → [reload=true] [host] reconnect after ResurrectTimeout
  → [no safe spot found] kill actor, broadcast death_manager_mp(true,true)
```

---

## 8. Campfire toggle

```
bind_campfire.campfire_go_on(obj, cf)
  → cf:turn_on()                              ← local state change
  → GameManager:OnIInteract(obj:id(), 0, true)  ⇒ ALL

DLL fires xrr_net_client.OnPlayerInteracted(netid, typea=0, obj_id, state)
  → level.object_by_id(obj_id)
  → cf:turn_on() / cf:turn_off()             ← replicated state change
  → SendScriptCallback("onmp_player_interact", ...)

bind_campfire.campfire_go_off(cf, obj)        ← symmetric, state=false
```

---

## 9. Door / button interaction

```
ph_door.action_door:use_callback()
  → self:try_switch()                         ← local physics
  → GameManager:OnIInteract(obj:id(), 1, self.st.closed)  ⇒ ALL

DLL fires OnPlayerInteracted(netid, typea=1, door_id, state)
  → OnPlayerOpenDoor(netid, door_id, state)
  → db.storage[door_id].ph_door.door_action:open_door(false) / :close_door(false)

ph_button.ph_button:use_callback()
  → GameManager:OnICustomAnimation("knopka_0", ...)  ⇒ ALL: animation
  → GameManager:OnIInteract(obj:id(), 2, true)       ⇒ ALL

DLL fires OnPlayerInteracted(netid, typea=2, button_id, state)
  → OnPlayerSwitchButton → button:try_switch()
```

---

## 10. Sound broadcast

```
xr_sound.set_sound_play(npc_id, sound, ...)   ← patched
  → _orig_set_sound(...)                      ← play locally
  → [if host] GameManager:OnCustomSound(sound, pos, se_obj)  ⇒ ALL clients

xr_effects.play_sound(actor, obj, p)          ← patched
  → _orig_play_sound(...)
  → [if client] GameManager:OnCustomSound(...)  ⇒ NOTE: sends from client too

DLL fires xrr_net_client.OnPlaySound(sound_name, position, np_id)
  → [if .ogg exists] snd:play_no_feedback(...)
  → [else] xr_sound.set_sound_play_client(...)  ← bypasses re-broadcast
```

---

## 11. Surge / psi-storm sync

```
surge_manager.CSurgeManager:start(manual, force)  ← patched
  → [client without force] return early (client cannot start surge)
  → _orig_surge_start(self, manual, force)
  → GameManager:OnEmissionPsy(false, true)    ⇒ ALL

DLL calls mp_set_state_surge(active) on all clients:
  → surge_manager.start_surge(true) / stop_surge(true)  ← force=true bypasses client guard
```

---

## 12. Workshop craft / repair

```
ui_workshop.UIWorkshopCraft:Craft()
  → [for each ingredient]
      [host or local item] alife_release(obj)
      [remote item on client] add srv_id to payload
  → alife_create_item(result_section, db.actor)  ← create result locally
  → GameManager:OnICustomScriptAction("ui_workshop","silent_craft_item",payload,false)
                                               ⇒ HOST: silent_craft_item()
      → for each srv_id: alife_release_id(id)  ← host removes items from alife
      → refresh UI if open

ui_workshop.UIWorkshopRepair:Repair()          ← symmetric; payload = part srv_ids + toolkit
  → obj:set_condition(final_con)
  → item_parts.set_parts_con(id, result_parts)
  → GameManager:OnICustomScriptAction("ui_workshop","silent_craft_item",payload,false) ⇒ HOST
```

---

## 13. Loot / stash opening (client)

```
client opens corpse or box
  → DLL calls xrr_net_server.IsUsedStorage(npc)  [HOST]
      → [stalker alive] trade_manager.update(npc, false); return false
      → [stalker dead]  death_manager.create_release_item(npc)
                        return not se_load_var(id, name, "death_dropped")
      → [inv_box]       treasure_manager.try_spawn_treasure(npc)
                        se_save_var(id, name, "loot_dropped", true)
                        return caches[npc:id()]

actor_on_item_take_from_box  [all]
  → [if box is known stash]
      GameManager:OnICustomScriptAction("treasure_manager","remote_client_clear_treasure",srv_id,false)
                                               ⇒ ALL: remove map spot, increment statistic
```

---

## 14. PDA ranking request (client)

```
pda.calculate_rankings()  [patched, client]
  → pda.coc_ranking_list[size+1] = 0           ← placeholder
  → GameManager:OnICustomScriptAction("pda","host_request_ranking",
        {netid, rank=actor:character_rank()}, true)  ⇒ HOST

pda.host_request_ranking(data)  [host]
  → _orig_calculate_rankings()
  → iterate alife (65534 slots) to find client's rank position
  → build top[] table with names/icons/ranks for all top entries
  → GameManager:OnICustomScriptAction("pda","client_receive_ranking",
        {top, place}, false, netid)            ⇒ CLIENT

pda.client_receive_ranking(payload)  [client]
  → populate pda.network_ranking_top and pda.coc_ranking_list
  → pda.coc_rankings_* functions read from network_ranking_top at render time
```

---

## 15. Item animation broadcasts

```
actor_on_item_take(item)
  → GameManager:OnICustomAnimation("werasik2aa_pickup", item:section(), true, 1)  ⇒ ALL

actor_on_item_use(item)
  → GameManager:OnICustomAnimation(<anim>, item:section(), true, duration)  ⇒ ALL
  (animation name depends on item kind: tablets / drink / food / cigar / drugs / bandage / medkit)

actor_on_interaction(temp="mutants", ...)
  → GameManager:OnICustomAnimation("dinamit_0", "", true, 2)  ⇒ ALL

actor_on_sleep(hour)
  → GameManager:OnICustomAnimation("sleep_idle_0", "", true, 1.6)  ⇒ ALL

itms_manager.use_guitar(obj)
  → GameManager:OnICustomAnimation("guitar_0", section, true, period/1000, sound)  ⇒ ALL
```

---

## 16. Chat

```
on_key_press(ChatKeyBind)
  → xrr_chat.open_close()                     ← toggle ChatBox UI

user submits message
  → GameManager sends chat packet to all peers

DLL fires xrr_net_client.OnPlayerChatted(netid, nickname, msg)
  → news_manager.send_tip(...)                 ← HUD toast
  → xrr_chat.get_chat_box():AddMessage(text)   ← scrollable chat window
  → SendScriptCallback("onmp_player_chatted_message", ...)
```

---

## 17. Disconnect

```
xr_effects.game_disconnect()
  → [host] ServerSocket:CloseListenSocket()
  → [client] ClientSocket:Disconnect()
  → exec_console_cmd("disconnect")

DLL fires xrr_net_server.OnPlayerDisconnected(netid, nickname)  [host]
  → release any NPC that player had locked in dialog
      npc:set_nonscript_usable(true); npc:enable_talk()
```

---

## RPC reference

All cross-machine calls follow this pattern:

```lua
GameManager:OnICustomScriptAction(module, func, args_string, exec_on_self [, netid])
-- DLL executes on remote: module.func(loadstring("return " .. args_string)())
-- exec_on_self=true  → runs on sender too
-- exec_on_self=false → runs only on remotes (or only on netid if specified)
-- netid omitted/0    → broadcast to all connected peers
```

Arguments serialized with `serialize_table_simple()` which has **O(n²) behavior on
deeply nested tables** — avoid passing large nested structures via RPC.
