# xrRazom Hook-Up Checklist

Re-enable checklist after the clean-baseline reset. Engine hooks require a rebuild; Lua hooks only need a script deploy.

---

## Engine hooks (xray-monolith-xrRazom)

Rebuild with `build.ps1` after each step. Search the comment label in the source to find all affected lines.

- [x] **ENG-1 — Lua API registration** (`src/xrServerEntities/script_engine_export.cpp`)
  Include at line 13; `XrrNetManager::script_register(L)` at line 288 — both live.
  _Verify: `SteamGameManager()` callable from Lua; `xrr_core.script` initializes DLL handles without crash._

- [x] **ENG-2 — Engine init** (`src/xrEngine/x_ray.cpp`)
  Include at line 11; `xrr_net_global_init()` at line 176 — both live.
  _Verify: GNS warmup thread starts; no crash on engine startup._

- [x] **ENG-3 — Actor update loop** (`src/xrGame/Actor.cpp`)
  Include at line 34; `nm->update(lua)` at line 1130-1131 — both live.
  _Verify: RPC messages dispatched every tick; DLL→Lua callbacks fire (OnPlayerConnected etc.)._

- [ ] **ENG-4 — Script binder MP mode** (`src/xrGame/script_binder.cpp`)
  Remove the `IsGameTypeSingle()` guard — revert to unconditional `m_object = object`.
  _Only needed when clients connect. Anomaly solo is unaffected (IsGameTypeSingle always true)._ **DISCARDED**

---

## Lua hooks (xrRazom gamedata/scripts)

Script-only deploy after each step (`build.ps1 -SkipBuild`). Search the `[HOOK N]` label in comments to find all lines.

- [x] **HOOK 4 — Core Anomaly callbacks** (`xrr_callbacks.script`)
  All `RegisterScriptCallback` lines live at lines 147-155.
  _Verify: `actor_on_first_update` fires; item-use animations broadcast to other players._

- [ ] **HOOK 1 — Shared game patches** (`xrr_callbacks.script` + `_patches/xrr_patch_game.script`)
  Move `xrr_patch_game.script` (chains pda/world/items inside) from `_patches/` back to `scripts/`.
  Uncomment `xrr_patch_game.apply()` block.
  _Verify: surge sync, sound routing, NPC conditions, sleep dialog._

- [ ] **HOOK 1 — Host patches** (`xrr_callbacks.script` + `_patches/xrr_patch_server.script`)
  Move `xrr_patch_server.script` from `_patches/` back to `scripts/`.
  Uncomment `xrr_patch_server.apply()` branch.
  _Verify: host-side spawn and NPC-control behavior unchanged._

- [ ] **HOOK 1 — Client patches** (`xrr_callbacks.script` + `_patches/xrr_patch_client.script`)
  Move `xrr_patch_client.script` from `_patches/` back to `scripts/`.
  Uncomment `xrr_patch_client.apply()` branch.
  _Verify: client spawn/loot/alife NOPs active; no double-spawning._

- [x] **HOOK 2 — MP event names** (`xrr_callbacks.script`)
  All 7 `AddScriptCallback("onmp_*")` lines live at lines 134-140.
  _Verify: `SendScriptCallback("onmp_player_connected", ...)` doesn't crash._

- [ ] **HOOK 5 — Quest sync** (`xrr_callbacks.script` + `xrr_net_server.script` + `_patches/xrr_patch_quests.script`)
  Move `xrr_patch_quests.script` from `_patches/` back to `scripts/`.
  Uncomment `xrr_patch_quests.on_game_start()` in callbacks.
  Uncomment `sync_task_variables` / `PerformRespawnTaskObjects` in `xrr_net_server.OnPlayerConnected`.
  Uncomment `get_busied_npcs` block in `xrr_net_server.OnPlayerDisconnected`.
  _Verify: tasks sync to joining client; NPC dialog lock releases on disconnect._

- [ ] **HOOK 3 — PDA sync** (`xrr_callbacks.script` + `xrr_pda_sync.script` + `_patches/xrr_patch_pda.script`)
  Move `xrr_patch_pda.script` from `_patches/` back to `scripts/`.
  Uncomment `xrr_pda_sync.on_game_start()` in callbacks.
  Uncomment the 3 `RegisterScriptCallback` lines in `xrr_pda_sync.on_game_start()`.
  _Verify: PDA NPC tab syncs; death markers appear for clients._
