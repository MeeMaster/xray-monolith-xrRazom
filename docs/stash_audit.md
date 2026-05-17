# _stash Scripts Audit

Generated: 2026-05-16

Inventory of `xrRazom/gamedata/scripts/_stash/` — what was already implemented
in the live codebase (C++ or Lua) and what functionality gaps remain.

---

## Files in _stash (31 total)

### Category A — Stale duplicates (older versions of live scripts)

These use the old `SteamGameManager()` API. The live versions use `XrrNet()` /
`XrrPlayers()` / `XrrWorld()` / `XrrAlife()`. Safe to delete.

| _stash file | Live equivalent |
|---|---|
| `xrr_binder_player.script` | `xrRazom/gamedata/scripts/xrr_binder_player.script` |
| `xrr_net_client.script` | `xrRazom/gamedata/scripts/xrr_net_client.script` |
| `xrr_net_server.script` | `xrRazom/gamedata/scripts/xrr_net_server.script` |
| `xrr_patch_client.script` | `xrRazom/gamedata/scripts/xrr_patch_client.script` |
| `ui_main_menu.script` | `xrRazom/gamedata/scripts/ui_main_menu.script` |

### Category B — Fully superseded (functionality ported to C++ or new Lua)

| _stash file / feature | Where it lives now | Notes |
|---|---|---|
| `xrr_patch_server.script` | n/a | Empty placeholder — nothing to port |
| `xrr_patch_world.script` — campfire/door/button/instruments | `xrr_patch_activatables.script` (live Lua) | Reimplemented with `XrrWorld():SendInteract()` |
| `xrr_patch_world.script` — death/resurrection | C++ `xrr_peer_db.cpp` | Resurrection logic in C++ |
| `xrr_pda_sync.script` — faction spots, NPC role markers, smart-terrain spots, stash spots | C++ `xrr_pda_sync.cpp` (1246 lines), split into `xrr_pda_sterrain.cpp`, `xrr_pda_role.cpp`, `xrr_pda_faction.cpp`, `xrr_pda_stash.cpp` | Callbacks in stash version were already commented out |
| `xrr_patch_game.script` — surge/psi-storm sync | `xrr_patch_weather.script` (live Lua) | Reimplemented with `XrrWorld():SendEmissionPsy()`. Live version also adds peer-side suppressions the stash lacked |
| `xrr_patch_game.script` — sleep sync | `xrr_patch_weather.script` (live Lua) | `dream_callback2` + `OnButtonSleep` both covered |
| `xrr_patch_game.script` — `xr_conditions` patches (`see_actor`, `actor_in_zone`, `killed_by_actor`, etc.) | `xrr_patch_client.script` (live Lua) | Handled via NOP or C++ mirror-aware paths |
| `xrr_patch_game.script` — safe release guard | `xrr_patch_common.script` (live Lua) | `death_manager` proxy guard present |
| `xrr_patch_game.script` — quick save/load | `ui_main_menu.script` + C++ peer-save (`PEER_SAVE/LOAD_REQUEST/LOAD_ACK` 0x54–0x56) | Full F5/F9/LoadLastSave delegation |
| `xrr_patch_game.script` — task give/check broadcast | `xrr_patch_tasks.script` (live Lua) | Slim version using `XrrAlife():SendGetTask()` |
| `xrr_patch_items.script` — inventory drop sync | C++ `xrr_net_manager_send.cpp:375` `xrr_on_actor_item_drop()` → `PLAYER_ITEM_DROP (0x2A)` | Engine bridge injection, no Lua needed. Receiver in `xrr_rpc_player_sync.cpp:291` |
| `xrr_patch_items.script` — item condition/parts/uses in containers | C++ `xrr_container_sync.cpp` `xrr_defer_item_props(u16, XrrItemSnapshot)` | Container PUT/TAKE serializes the full `XrrItemSnapshot` (section + condition + ammo + uses + addon_state + upgrades) |
| `xrr_patch_items.script` — backpack deploy (peer side) | `xrr_patch_client.script:336` | Uses `XrrWorld():SendPeerStashDeploy()` |
| `xrr_patch_items.script` — treasure stash found | `xrr_patch_client.script:417` | `actor_on_item_take_from_box` + `SendPeerStashCleaned` |
| `item_tent.script` | `xrr_patch_client.script:435` | Tent deploy forwarded via `SendPeerStashDeploy` |
| 15× `tasks_*.script` | Not shipped (intentional) | Community quest-type content scripts, not MP-layer. Documented in `docs/legacy/unported_scripts.md` |

### Category C — NOT implemented (functionality gaps)

| # | _stash source | Feature | What it does | Impact |
|---|---|---|---|---|
| 1 | `xrr_chat.script` | **Text chat** | CUIScriptWnd "ChatBox" with send/receive via `GameManager:OnIChatMSG()`. Requires `chatbox.xml` UI definition + C++ `CHAT_MSG` RPC | No text chat between players at all |
| 2 | `xrr_patch_pda.script` | **PDA NPC tab sync** | Syncs collected PDA info (contact name, messages, stash/route reveals) host→peer. Handles `unlock_encrypted_pda`, `OnSelectMessage` stash/route reveals remotely | Peer sees empty/default contacts in PDA NPC tab |
| 3 | `xrr_patch_pda.script` | **PDA rankings** | Peer requests rankings from host; host computes place + top-N stalker list; peer renders via `coc_rankings_*` overrides | Peer's PDA rankings tab shows only local data (no peer actors, no host-side stalkers) |
| 4 | `xrr_patch_quests.script` | **NPC busy lock/unlock** | When player opens dialog, NPC is locked for other players (`set_nonscript_usable(false)`, `disable_talk()`). Broadcast via RPC | Two players can talk to the same NPC simultaneously, causing task/trade state corruption |
| 5 | `xrr_patch_quests.script` | **Remote task generation** | Client requests task list from host (`remote_request_generate_tasks`); host runs `axr_task_manager.generate_available_tasks` and syncs result back | Peer sees no available tasks when talking to quest NPCs (client-side generation is NOPed) |
| 6 | `xrr_patch_quests.script` | **Fetch-item task display** | `client_draw_postpone_locally()` renders task descriptions with fetch-item names, delivery targets, mutant info on peer | Peer gets generic/empty task descriptions in dialogs |
| 7 | `xrr_patch_quests.script` | **Trade data sync** | `request_trade_data` syncs `trade_manager` profile + `game_difficulties` eco factors to peer when opening dialog | Peer may see wrong prices or missing trader inventory |
| 8 | `xrr_patch_quests.script` | **Story quest spawns** | `drx_sl_give_sl_task`, `drx_sl_give_cf_task`, `drx_sl_give_mechanic_task`, `dialogs_yantar` helmet quests, `dialogs_mlr` spawns — all delegated to host via RPC | Story quest items/entities don't spawn when peer triggers quest dialogs |
| 9 | `xrr_patch_items.script` | **Workshop craft/repair sync** | Peer craft/repair releases consumed items on host via RPC (`silent_craft_item`). Without it, consumed items only disappear locally | Peer-crafted items: consumed ingredients reappear after save/reload |
| 10 | `xrr_patch_items.script` | **Mines sync** | `txr_mines.plant_bomb` forwarded to host; planted mine state synced via RPC | Peer-placed mines don't exist on host side |
| 11 | `xrr_patch_game.script` | **Rank sync on kill** | `on_entity_death` broadcasts killer's updated rank to all players | Rank increments from kills are host-local only; peer rank doesn't update for kills |
| 12 | `xrr_patch_game.script` | **Camper reset nil guard** | `xr_camper.action_patrol:reset_scheme` creates `move_mgr` if nil before calling original | Rare NPC crash on peer when camper scheme resets without move_mgr |

---

## Priority assessment

### High (breaks core gameplay loop)

- **#4 NPC busy lock** — without it, simultaneous NPC dialog = state corruption
- **#5 Remote task generation** — peer literally can't see/accept tasks
- **#7 Trade data sync** — peer trading is broken/wrong prices
- **#8 Story quest spawns** — story progression blocked for peer

### Medium (noticeable but workaround exists)

- **#1 Chat** — players use Discord/voice instead
- **#9 Workshop sync** — peer can craft but items desync on reload
- **#6 Fetch display** — tasks work but descriptions are wrong
- **#11 Rank sync** — cosmetic, affects PDA rankings

### Low (edge cases)

- **#2-3 PDA NPC tab + rankings** — informational only, not gameplay-critical
- **#10 Mines** — niche mechanic
- **#12 Camper nil guard** — extremely rare crash

---

## Recommendation

The quest interaction cluster (#4-5-6-7-8) is the biggest gap. These five
features form a single coherent system — NPC dialog → task generation → task
acceptance → variable sync → story spawns. The stash `xrr_patch_quests.script`
(723 lines) is the reference implementation. Promoting it requires:

1. Replacing `SteamGameManager()` / `GameManager:GetPlayerManager()` with
   `XrrAlife()` / `XrrPlayers()` / `XrrNet()` accessors
2. Replacing `RPC("module", "func", serialized_args, exec_on_self)` calls with
   the current C++ RPC or luabind-bound send methods
3. Replacing `GameManager:GetLocalIDByServerID` / `GetServerIDByLocalID` with
   current `XrrAlife()` equivalents
4. Deciding whether to keep it in Lua or promote heavy parts to C++

The stash code is a working STogether-derived implementation that was
functional before the API migration. The logic is sound; only the API surface
changed.
