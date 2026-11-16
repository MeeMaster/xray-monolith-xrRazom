# Guard audit: `src/xrGame/xrRazom/{net,player,mirror,ai,core}`

Read-only. Repo state: `develop-mt` at `bee90da32`, clean. Scope: 1427 functions in 98 files (`ls net player mirror ai core | grep -cE "\.(cpp|h)$"`). `sync/` and `ui/` are excluded, but call edges into and out of them were followed. The analysis scripts are kept outside the repository, in a folder referred to below as `netaud\`; the outputs kept are in `tools/xrr_audit/guards_net/` (`na_parse.py`: function extractor; `na_graph.py`: call graph and entry contexts; `na_guards.py`: guard detector; `na_q4*.py`, `na_lua.py`, `na_stack.py`, `na_q7.py`, `na_shapes.py`: per-question passes).

**Method and its limits.** Comments, strings and preprocessor lines are stripped, then functions are extracted by brace matching. A "guard site" is an `if (…)` condition holding one of the guard terms. It is an "early-return guard" when the `if` is followed by `return`/`continue`/`break`, or by a block of ≤4 statements ending in `return`.

Entry contexts come from a call graph over every `.cpp`/`.h`/`.inl` under `src/`, seeded with these roots:
- **dispatch:** `dispatch_typed` and the `xrr_dispatch_*_msg` functions.
- **tick:** `XrrNetManager::update`, `XrrNetManager::pump_join_flow`.
- **bridge:** a free function declared in `core/xrr_engine_bridge.h` with a call site in an engine file outside `xrRazom/`.
- **lua:** a function referenced in a luabind `def("…", &fn)`.
- **engine virtual:** the `CXrrPeerAvatar` overrides.

Edges to free functions and file statics are reliable. Edges to methods are matched by name and receiver, so they over-connect where several classes share a method name. Every context claim in §3–§6 that carries a proof was checked by reading the code, and the file + function is cited, except where a row says otherwise.

**The context letters are not the brief's.** In §2 and the Appendix, "c" and "d" mean *reached only through* bridge or Lua entries, so they include internal helpers, and "e" means "no caller found". Here is the brief's split (entry vs helper), over the 247 guarded functions:

| | Direct entry | Internal helper reached only from that context |
|---|---|---|
| Bridge (declared in the bridge header, called from an engine file) | 52 | 11 |
| Lua (luabind `def`) | 10 | 21 |
| Dispatch: dispatcher (`dispatch_typed`, `xrr_dispatch_*_msg`) | 3 | 70 handlers and handler helpers |
| Tick: `XrrNetManager` step methods | 14 | 25 callees |

---

## 1. Guard counts

### 1a. Raw token counts (grep, scope = the five folders, `*.cpp` + `*.h`)

Command form: `grep -rPo --include=*.cpp --include=*.h '<pattern>' net player mirror ai core | wc -l` (the number of files is from `grep -rlP`).

| Term | Pattern | Occurrences | Files |
|---|---|---|---|
| manager fetched | `XrrNetManager::get\(\)` | 197 | 23 |
| ↳ as local `mgr` | `(XrrNetManager\*\|auto\*\|auto) +mgr *= *XrrNetManager::get\(\)` | 190 | 23 |
| ↳ in `if (auto* mgr = …get())` | `if \((auto\|XrrNetManager)\s*\*\s*mgr\s*=\s*XrrNetManager::get\(\)\)` | 25 | – |
| ↳ inline as an argument | (the remainder) | 7 | 4 (`xrr_rpc_npc_trade.cpp` `xrr_handle_trader_intent`, `xrr_rpc_world.cpp` `xrr_on_weather_fx_started`, `xrr_player_manager.cpp` ×3, `xrr_mirror_apply.cpp` ×2) |
| `XrrNetManager::get()->` | `XrrNetManager::get\(\)->` | 0 | 0 |
| manager created | `XrrNetManager::instance\(\)` | 4 | 4 |
| manager as a parameter | `XrrNetManager\* *mgr[,)]` | 203 | 29 |
| Lua `M()` (= `instance()`) | `\bM\(\)` in `xrr_net_script.cpp` | 99 | 1 |
| null test, true form | `!mgr\b(?!->)` | **128** | – |
| `!mgr->…` (not a null test; a naive `!mgr\b` counts both, 265) | `!mgr->` | 137 | – |
| `if (mgr)` | `if \(mgr\)` | 11 | 4 |
| `mgr ?` | `\bmgr \?` | 11 | 5 |
| `mgr &&` | `\bmgr &&` | 33 | 11 |
| `mgr == nullptr` etc. | `mgr == nullptr\|mgr != nullptr` | 0 | 0 |
| role | `\bis_host\(\)` | 167 | 21 |
| role, negated | `!\s*[a-z_>.-]*is_host\(\)` | 78 | 20 |
| role, bridge form | `\bxrr_is_host\(\)` | 5 | 3 |
| session | `is_session_active\(\)` | 64 | 17 |
| session, bridge form | `xrr_session_active\(\)` | 4 | 4 |
| peers | `has_active_peers\(\)` | 11 | 7 |
| world | `g_pGameLevel` | 107 | 25 |
| world | `ai\(\)\.get_alife\(\)` | 38 | 15 |
| world | `is_game_loaded\(\)` / `is_join_complete\(\)` / `world_sync_ready\(\)` | 8 / 4 / 4 | 4 / 4 / 4 |
| world | `xrr_peer_world\(\)` / `xrr_peer_world_live\(` | 3 / 5 | 3 / 2 |

The manager-pointer variable names across scope (`grep -rhoE "XrrNetManager\s*(const\s*)?[*&]\s*\w+"`): `* mgr` 331, `* m` 6 (Lua binds' luabind `self`), `& mgr` 2. In practice every acquisition is spelled `mgr`.

### 1b. Guard sites (tool: `na_guards.py`)

Terms per category:
- **mgr:** a true null test (`!mgr`, `mgr &&`, `if (mgr)`, `mgr ?`, `if (auto* mgr = get())`).
- **role:** `is_host()`, `xrr_is_host()`, `xrr_is_peer_session()`, `m_is_host`.
- **session:** `is_session_active()`, `xrr_session_active()`, `has_active_peers()`, `xrr_has_active_peers()`.
- **world:** `g_pGameLevel`, `ai().get_alife()`, `is_game_loaded()`, `is_join_complete()`, `world_sync_ready()`, `xrr_peer_world()`, `xrr_peer_world_live(`, `m_game_loaded`.

| | mgr | role | session | world | any |
|---|---|---|---|---|---|
| `if` conditions holding the term | 150 | 194 | 65 | 105 | **366** conditions |
| …of which early-return | 132 | 119 | 58 | 85 | **267** |
| term occurrences outside `if` (return expressions, ternaries, `&&` chains, assignments) | 60 | 23 | 8 | 61 | – |
| functions with ≥1 such `if` | 138 | 164 | 63 | 95 | **247 of 1427** |

**Bundling helpers in scope** (bool, ≤3 statements, body only guard terms; `na_guards.py`-style scan):
- bridge: `xrr_is_host`, `xrr_session_active`, `xrr_is_peer_session`, `xrr_has_active_peers`, `xrr_is_player_dummy`, `xrr_friendly_fire` (`mirror/xrr_mirror_registry.cpp`).
- local:
  - `xrr_inv_send_ready(mgr)` (`net/xrr_item_intent_send.cpp`) = `mgr && is_session_active() && !is_host()`, i.e. `xrr_is_peer_session` re-spelled with a parameter.
  - `hosting_peers()` (`net/xrr_rpc_world.cpp`) = `mgr && is_host() && has_active_peers()`.
  - `hosting_in_level()` (`player/xrr_player_manager.cpp`), returning the manager or null.
  - `check_peer_save_load_allowed` (`net/xrr_net_rpc.cpp`), `!mgr || !is_host()` plus settings and cooldown.
  - `sender_avatar_id` (`net/xrr_rpc_npc_trade.cpp`), `!mgr || !is_host()`.
  - `XrrNetManager::is_join_complete`, `host_broadcast_settling`.

**Most frequent early-return shapes** over mgr/role/session terms, normalised, with `M` = the manager pointer (`na_shapes.py`; 211 sites):

| n | shape |
|---|---|
| 37 | `!M` |
| 20 | `!M \|\| !M->is_session_active()` |
| 20 | `!M \|\| !M->is_host()` |
| 16 | `M->is_host()` |
| 13 | `!M->is_host()` |
| 11 | `!M \|\| !g_pGameLevel` |
| 10 | `!M \|\| M->is_host()` |
| 6 | `!M \|\| !M->is_session_active() \|\| M->is_host()` (either order), which is exactly `!xrr_is_peer_session()` spelled out |
| 5 | `!M \|\| !M->is_host() \|\| !M->is_session_active()`: the session term is dead (see §6) |
| 4 | `!xrr_is_peer_session()` |

---

## 2. Entry context of every guarded function

Context letters: **a** = dispatch; **b** = tick; **c** = bridge (reached only through bridge entry points); **d** = Lua; **e** = no caller found; **f** = mixed; **virt** = an engine virtual on `CXrrPeerAvatar`.

| file | guarded fns | a | b | c | d | e | f |
|---|---|---|---|---|---|---|---|
| `net/xrr_item_intent_send.cpp` | 22 | 0 | 1 | 15 | 3 | 0 | 3 |
| `net/xrr_rpc_player_sync.cpp` | 20 | 18 | 0 | 1 | 1 | 0 | 0 |
| `net/xrr_rpc_world.cpp` | 23 | 11 | 2 | 2 | 8 | 0 | 0 |
| `net/xrr_rpc_join.cpp` | 12 | 8 | 0 | 0 | 1 | 0 | 3 |
| `net/xrr_net_level_change.cpp` | 12 | 1 | 0 | 11 | 0 | 0 | 0 |
| `net/xrr_rpc_alife.cpp` | 3 | 3 | 0 | 0 | 0 | 0 | 0 |
| `net/xrr_rpc_npc_trade.cpp` | 8 | 7 | 1 | 0 | 0 | 0 | 0 |
| `net/xrr_net_script.cpp` | 12 | 0 | 0 | 0 | 12 | 0 | 0 |
| `mirror/xrr_mirror_registry.cpp` | 21 | 0 | 2 | 16 | 0 | 0 | 3 |
| `player/xrr_player_sync.cpp` | 12 | 1 | 4 | 3 | 0 | 0 | 4 |
| `player/xrr_peer_proxy.cpp` | 6 | 4 | 1 | 1 | 0 | 0 | 0 |
| **11 files, exhaustive** | **151** | 53 | 11 | 49 | 25 | 0 | 13 |
| rest of scope (15 files with guards), tool only | 96 | 20 | 28 | 14 | 6 | 5 | 23 |
| **all scope** | **247** | 73 | 39 | 63 | 31 | 5 | 36 |

The per-function table for the 11 files is in the Appendix: context, guard kinds, leading kinds, how `mgr` is obtained, and direct callers.

For the rest of scope, the "sample" is the whole remainder classified by the tool, not hand-checked. Hand reading covered the 11 files plus `net/xrr_net_manager.cpp` (`update`, `run_frame_polls`, `run_player_streams`, `run_host_broadcasts`, `set_game_loaded`, `end_session`, `reset_owned_subsystems`) and `net/xrr_net_rpc.cpp` (`dispatch_pending`, `dispatch_pending_join`).

**Uncertainty.** The 36 "mixed" functions are where name-matched method edges can over-connect. Example: `MirrorRegistry::resolve_obj` reads f(a+b), which is believed real. `xrr_on_alife_actor_item_release` reads f(c+a+d+b): it is a bridge hook, and also called from `xrr_release_entity` in `sync/`, which has every context. Treat "mixed" as an upper bound. The single-context classes are reliable for free functions and file statics, which are most of the guarded set: 165 of the 247 obtain `mgr` by a local `get()` inside a free or static function.

---

## 3. Redundant vs load-bearing, by entry context

### 3.0 When can `XrrNetManager::get()` return null?

`get()` returns `s_instance` (`net/xrr_net_manager.h`). `s_instance` is set only by `XrrNetManager::instance()` and nulled only by `XrrNetManager::destroy()` (`net/xrr_net_manager.cpp`). `destroy()` is called only from `xrr_net_global_shutdown` (`net/xrr_net_init.cpp`).

**`xrr_net_global_init` does not create the manager.** It only calls `XrrLink::init_gns` and `xrr_handshake_log_identity`. The comment in `xrEngine/x_ray.cpp` `InitEngine` says the order "must precede xrr_net_global_init so XrrNetManager ctor's … works", but no constructor runs there.

The only `instance()` callers in `src/`:
1. `xrr_steam_init` (`net/xrr_steam.cpp`), only when the command line has `+connect <steam64>`.
2. `M()` in `net/xrr_net_script.cpp`, behind every `XrrNet()` bind and every facade bind that calls `M()`.
3. `xrr_players_nearest_dist_sq` (`player/xrr_player_manager.cpp`), reached only from the Lua bind `lua_players_nearest_dist_sqr` (`net/xrr_net_script.cpp`).

**The constructor is not a third null window.** `instance()` assigns `s_instance` only after `new XrrNetManager()` returns, so `get()` is null while the constructor runs. The constructor calls `set_nickname` and `xrr_settings_apply_all` (→ `xrr_nameplates_set_show`, `xrr::nethealth::set_show`, `xrr_chat_set_sound`). None of those bodies, and nothing in `net/xrr_link.cpp` (whose constructor starts the poll thread), calls `XrrNetManager::get()`. The constructors of the other by-value members were not checked.

So there is **no C++ path that creates the manager before a level runs**. Creation is a side effect of the first Lua call into an `M()`-based bind.

In the newest local log of a base-Anomaly install (one session; not attributed by `cwd` line):

| Log line | Event |
|---|---|
| 125 | `net global init` |
| 152 | the console replay of user.ltx (`friendly_fire = on`, 14:22:05.593) |
| 960 | the scripts start loading (14:22:07) |
| 1185 | `Starting Main Loop` (14:22:07.627) |
| 1208 | the main menu is built (`menu: 12 methods installed`, 14:22:10.416) |
| **1215** | **`self_id=…` (14:22:10.430), the constructor's line** |
| 2777 | `xrr_core.script` loads (14:22:24) and calls `XrrNet()` at module level, inside the first level load |

The exact Lua call site that created the manager at 10.430 was not pinned.

**Null states:**
- **S0 (process start until the first `M()` call).** Observed to span engine init, the console replay of user.ltx, script loading, and the start of the main menu. `+connect` launches leave S0 inside `xrr_steam_init`.
- **S1 (after `xrr_net_global_shutdown`).** That runs right after `Device.Run()` returns (`xrEngine/x_ray.cpp`), again in `destroyEngine`. `CCC_Quit::Execute` defers `KERNEL:disconnect` before `KERNEL:quit`, so on a normal quit the level is gone before `Device.Run` returns.
  - Unproven: whether anything that fires a bridge hook runs during `DEL_INSTANCE(g_pGamePersistent)` / `xr_delete(pApp)`, which come after the shutdown.
- **Otherwise non-null** for the rest of the process.

Which contexts can run in S0 / S1:

| Context | Can run with null manager? | Evidence |
|---|---|---|
| **a dispatch** | **No** (provable) | `XrrRpcDispatcher` has exactly one instance, the by-value member `XrrNetManager::m_rpc` (`grep -rnE "XrrRpcDispatcher\s+\w+\|XrrRpcDispatcher\s*[*&]"` gives only `net/xrr_net_manager.h`). `dispatch_one` is a non-static member, called only from `XrrRpcDispatcher::dispatch_pending` / `dispatch_pending_join` and from `XrrNetManager::set_game_loaded` / `replay_deferred_client_ready` / `replay_deferred_load_level` on `m_rpc`. While a member of `*s_instance` runs, `s_instance` is non-null, because `destroy()` nulls it only after `delete` returns. |
| **b tick** | **No** (provable) | `update()` runs only on the instance, through `xrr_tick` (`if (XrrNetManager* mgr = XrrNetManager::get()) mgr->update(L)`), through `xrr_menu_tick` → `tick()` (same `if (mgr)` form, `mirror/xrr_mirror_registry.cpp`), and through the Lua bind `Update` = `&XrrNetManager::tick`. `pump_join_flow` runs only from `xrr_boot_hold` after `if (!mgr …) return` (`net/xrr_net_level_change.cpp`). |
| **c bridge** | **Yes**, for hooks that fire at boot, the menu or the console | `xrr_settings_on_flag_changed` / `xrr_settings_on_player_name_changed` (console, `xrGame/console_commands.cpp`) run during the user.ltx replay before the manager exists. `core/xrr_settings.cpp` comments its `if (!mgr) return;` as exactly that. `xrr_rewrite_script_source` runs during script loading (it has no manager term). For **in-level hooks**, null is excluded only by Lua behaviour (the main-menu scripts and `xrr_core.script` call `XrrNet()`), not by any C++ invariant, so redundancy is **unproven** in C++ terms. |
| **d Lua** | **Mixed** | `XrrNet()` binds get `self` from `M()` = `instance()`, which is never null. Facade binds (`XrrPlayers()`, `XrrAlife()`, …) return file-static facades and **do not** create the manager unless their body calls `M()`. Example: `lua_players_any_inside` → `xrr_players_any_inside` → `hosting_in_level()` → `get()`. A facade bind can run before any `M()` call (`modxml_xrr_options.script` calls `XrrPlayers():RescueEnabled()` from a menu xml hook), so a `get()` null check behind a facade is **not provably redundant**. |
| **virt** | **No in practice, unproven in C++** | A `CXrrPeerAvatar` exists only through a host spawn in a session, but the overrides fetch `get()` themselves. |

### 3.1 World-liveness facts the proofs rest on (`net/xrr_net_manager.cpp` `XrrNetManager::update`, `net/xrr_net_rpc.cpp`)

**When `update()` runs.**
- From `CActor::UpdateCL` (`xrGame/Actor.cpp`), in every game including solo, and from `CXrrPeerAvatar::UpdateCL`.
- From `CMainMenu::OnFrame` → `xrr_menu_tick` whenever the menu is active and `!g_pGameLevel || !g_pGameLevel->bReady` (`xrGame/MainMenu.cpp`). **`update()` therefore runs with no level.**

**Callers of the two pumps.** `grep -rnE "dispatch_pending(_join)?\(" src/xrGame/xrRazom` finds:
- `m_rpc.dispatch_pending(L)` only once, in `XrrNetManager::update` inside `if (game_live)`;
- `m_rpc.dispatch_pending_join(L)` twice: in `update` before the `game_live` block, and in `XrrNetManager::pump_join_flow`.

**`game_live` and what it gates.**
- `game_live = m_game_loaded && g_pGameLevel` is computed once, then re-computed after the replay block.
- Inside `if (game_live)`: `m_rpc.dispatch_pending(L)`, `drain_mirror_queues()`, `run_frame_polls(L)`.
- Outside it, every frame and every role: `service_session_lifecycle`, `pull_inbound_messages`, `m_rpc.dispatch_pending_join(L)`, `shroud_reconcile`, `maybe_host_auto_start`, and the `game_live`-parameter steps.

**`dispatch_pending_join` and the join-flow types.**
- It dispatches only `is_join_flow_candidate` types, the 13 rows with `jf=1` in `net/xrr_msg_table.h`: SHOW_START, LOAD_LEVEL, WORLD_CREATE, SESSION_RESET, MCM_AUTHORITY, JOIN_ACTOR_PSTOR, JOIN_TASK_BULK, JOIN_INFO_PORTIONS, WORLD_ROWS, JOIN_PRE_COMPLETE, PEER_PSTOR, ALIFE_TELEPORT, INFO_PORTION_DISABLE.
- The same pump runs during the level load through `xrr_boot_hold` → `pump_join_flow` (`xrGame/Level_start.cpp`).

**Session state.**
- `is_session_active()` = `m_is_host || m_link.is_peer_connected()`, and `is_host()` = `m_is_host` (`net/xrr_net_manager.h`). So **`is_host()` ⇒ `is_session_active()`**.
- A solo game is neither host nor session.
- `!is_host()` alone is true both on a peer and in solo.
- `has_active_peers()` = `is_peer_connected() || !peers().empty()`: on a peer it equals "session active"; on a host it means "≥1 peer".
- `end_session` → `reset_owned_subsystems` → `m_rpc.flush()` clears the queue and the deferred backlog. `dispatch_pending` dispatches from a local copy, though, so the rest of an in-flight batch would still dispatch after a direct `end_session()`. That can come from the Lua `EndSession` bind called from a handler's Lua callback. `request_session_reset()` itself defers to the next `update()`.

### 3.2 Verdict per context

| Context | Term | Verdict | Proof / reason |
|---|---|---|---|
| **a dispatch** | `!mgr` (57 dispatch-only functions; 53 of them via a local `get()`) | **Redundant (provable)** | §3.0 row a |
| a | `!g_pGameLevel` in handlers of **non-jf** types | **Redundant at batch start, provable; unproven within a batch** | Non-jf types reach `dispatch_typed` only through `dispatch_pending` (inside `if (game_live)`), the held actor-state replay in `set_game_loaded(true)` (raised from Lua `actor_on_first_update`), or `replay_deferred_*` (inside `if (game_live)`). `dispatch_pending` does not re-test `g_pGameLevel` per message, and no handler was proven unable to destroy the level synchronously mid-batch. Affected (dispatch-only, in scope): PEER_NPC_HIT, PEER_ACTOR_HIT, NPC_HIT_PEER, PEER_NPC_HIT_ECHO, NPC_LOCK_RESULT, PLAYER_STATE, PLAYER_EQUIPPED, PLAYER_GRENADE_THROW, PLAYER_DIED, PEER_ANIM, PEER_PUSH, ACTOR_SHOTS, WPN_STATE_EDGE, LOGIC_SECTION, PEER_CHARACTER_SELECT, CLIENT_READY, JOIN_TORRID_ZONES, and the `xrr_dispatch_alife_msg` cases. |
| a | `!g_pGameLevel` / `is_game_loaded()` in **jf** handlers. Only `handle_load_level` (LOAD_LEVEL) carries one; the other jf handlers in scope (`handle_world_create`, `handle_show_start`, `handle_session_reset`, `handle_join_actor_pstor`, `handle_join_task_bulk`, `handle_join_info_portions`, `handle_info_portion_disabled`, `handle_join_pre_complete`) carry none | **Load-bearing** | `dispatch_pending_join` runs from the main-menu tick and the loading pump, with no level |
| a | `ai().get_alife()` | **Unproven** | Nothing in the dispatch chain tests it; only that `g_pGameLevel` is set is known |
| a | session terms (4 dispatch-only functions) | **Unproven** (likely redundant) | A message implies a link, but the in-batch `end_session` case in §3.1 is open |
| a | role terms (52 functions) | **Load-bearing as written**; they encode message direction (§4) | Nothing in the local call graph stops a remote from sending a wrong-direction type |
| **b tick** | `!mgr` (12 tick-only functions: 9 via a local `get()`, 3 via a parameter) | **Redundant (provable)** | §3.0 row b. Parameter cases: `xrr_player_sync_tick(this)` (`XrrNetManager::run_player_streams`), `xrr_player_sync_poll_equipped(this)` and `xrr_player_quickslots_poll(this)` (`XrrNetManager::run_frame_polls`) |
| b | `!g_pGameLevel` in callees of `run_frame_polls` / `drain_mirror_queues` / `dispatch_pending` | **Redundant (provable, same mid-frame caveat)** | All three run inside `if (game_live)`. Examples: `xrr_player_sync_poll_equipped` (`!g_pGameLevel`); `MirrorRegistry::drain_pending_mirror_spawns`, `drain_pending_mirror_setups`, `drain_pending_grenades`, `drain_pending_slot_activations`, `drain_pending_weapon_changes`, `drain_spawned_script_anims` |
| b | `!g_pGameLevel` in the steps after the block (`refresh_peer_view_caches`, `run_host_broadcasts`, `flush_host_npc_edges`, `run_peer_physics`, `tick_peer_world_entry`, `run_player_streams`, `update_connection_health`, `sample_stats`) | **Load-bearing** at step level | They run every frame, including at the menu. Each step tests `game_live` itself; their callees are then covered (see §6, chains 1–4) |
| b | session / role | **Load-bearing at step level** | `update()` runs in solo with no session (`CActor::UpdateCL`), and `run_frame_polls` has no session test. Callee re-tests are redundant only where the step already tested them (§6) |
| **c bridge** | `!mgr` | **Load-bearing** for boot, console and menu hooks (`core/xrr_settings.cpp`, `xrr_menu_tick`); **unproven** for in-level hooks | §3.0 row c. 47 bridge-only functions test it |
| c | session | **Load-bearing** | Bridge hooks fire in solo games: the engine call sites in `Weapon*.cpp`, `Inventory.cpp`, `Actor.cpp`, `alife_*` are ungated |
| c | role | **Load-bearing** | Hooks fire on both roles |
| c | `g_pGameLevel` | **Hook-specific**, not classified per hook | Hooks called from `alife_*` save/load, `Level_start.cpp` and `GamePersistent.cpp` can run with no ready level |
| **d Lua** | `!m` / `!mgr` on an `M()`-derived pointer | **Redundant (provable)** | `M()` = `instance()` never returns null. `lua_alife_party_item_count`, `lua_alife_peer_record_holds` (`!m` with `m = M()`), `lua_players_nearest_in_range_xz` (`!mgr` with `mgr = M()`), `lua_net_join_settling` (`mgr &&` on luabind `self`) |
| d | `get()` null checks behind facade binds | **Unproven** | §3.0 row d |
| d | role, session, `g_pGameLevel` | **Load-bearing** | Lua calls these in solo, on both roles and at the menu |

**Totals that are provably redundant:**
- `!mgr`: 57 dispatch-only + 12 tick-only + 1 Lua-only on `M()` (`lua_players_nearest_in_range_xz`) = **70 of the 138** functions with a null test in an `if` (51%).
- Three more dead null tests fall outside that 138, because they test `m`, or test inside a `return`: `lua_alife_party_item_count`, `lua_alife_peer_record_holds`, `lua_net_join_settling`.
- The other 68 of the 138 are bridge-only (47), mixed, or Lua helpers reached through facades or parameters. None was proven redundant.
- `!g_pGameLevel`: about 25 dispatch-only, non-jf functions and the 6–8 `run_frame_polls` / `drain_mirror_queues` callees, all with the mid-batch caveat. This was not counted exhaustively per site.

---

## 4. Dispatch handlers: role checks, sender resolution

**Scope note.** 151 distinct handler names appear in the `case` bodies of `dispatch_typed` and the six `xrr_dispatch_*_msg` functions. 93 of them are defined in scope; 58 live in `sync/` and are **excluded** from these counts.

This base is a **lower bound**:
- It holds only case-body callees whose names match `handle_*` / `xrr_handle*` / `xrr_*_handle*`. Callees named otherwise, e.g. `xrr_apply_npc_state_bulk`, `xrr_teardown_mirror`, `xrr_offline_mirror`, are outside it.
- With fall-through `case` groups, every label of the group is credited, but only to calls in the last label's body.

### 4a. Role check as the first act (after payload reads, before any side effect) — 20

All of these encode the message direction by hand (`na_q4b.py`, then checked by reading).

**Host-only (`!mgr || !mgr->is_host()` or `!mgr->is_host()`) — 15:**

| # | Message | Where the check is |
|---|---|---|
| 1 | PEER_LEVEL_REQUEST | `xrr_level_handle_peer_request` (`net/xrr_net_level_change.cpp`) |
| 2 | SLEEP_REQUEST | `handle_peer_sleep_request` (`net/xrr_net_rpc.cpp`) |
| 3 | PEER_TELEPORT_REQUEST | `handle_peer_teleport_request` (`net/xrr_net_rpc.cpp`) |
| 4 | PEER_QUICKSAVE_REQUEST | `handle_peer_quicksave_request`, through `check_peer_save_load_allowed` (`net/xrr_net_rpc.cpp`) |
| 5 | PEER_LOAD_LAST_SAVE_REQUEST | `handle_peer_load_last_save_request`, through `check_peer_save_load_allowed` (`net/xrr_net_rpc.cpp`) |
| 6 | PEER_CHARACTER_SELECT | `handle_peer_character_select` (`net/xrr_rpc_join.cpp`) |
| 7 | CONTAINER_OPEN | `handle_container_open` (`net/xrr_rpc_npc_trade.cpp`) |
| 8 | ITEM_INTENT container ops | `xrr_handle_container_intent` (`net/xrr_rpc_npc_trade.cpp`): not a single first act. Each op branch (`XRR_INTENT_DETACH_ADDON`, `_UNLOAD`, …) reads its snapshot, then tests `mgr && mgr->is_host()` before doing anything |
| 9 | ITEM_INTENT add/remove/mutate | `xrr_handle_inv_item_op` (`net/xrr_rpc_player_sync.cpp`) |
| 10 | ITEM_INTENT drop | `xrr_handle_player_item_drop` (`net/xrr_rpc_player_sync.cpp`) |
| 11 | ITEM_INTENT ground take | `xrr_handle_player_item_pickup` (`net/xrr_rpc_player_sync.cpp`) |
| 12 | DESPAWN_REQUEST | `handle_despawn_request` (`net/xrr_rpc_world.cpp`) |
| 13 | TIME_ADVANCE_REQUEST | `handle_time_advance_request` (`net/xrr_rpc_world.cpp`) |
| 14 | WORLD_USE_INTENT | `handle_use_intent` (`net/xrr_rpc_world.cpp`) |
| 15 | PEER_LIVE | dispatcher-level: the case body in `xrr_dispatch_join_msg` (`mgr && mgr->is_host()`) |

**Not counted: ITEM_INTENT buy/sell.** `xrr_handle_trader_intent` (`net/xrr_rpc_npc_trade.cpp`) has no direction check of its own. It calls `sender_avatar_id(XrrNetManager::get(), sender)`, which returns `u16(-1)` when `!mgr || !is_host()`, and then calls `xrr_host_process_buy` / `_sell` whatever that result is. Whether those two test the role was not checked.

**Peer-only (`!mgr || mgr->is_host()`) — 5:**

| # | Message | Where the check is |
|---|---|---|
| 1 | SLEEP_BEGIN | `handle_sleep_begin` (`net/xrr_net_rpc.cpp`) |
| 2 | LOAD_LEVEL | `handle_load_level` (`net/xrr_rpc_join.cpp`) |
| 3 | WORLD_CREATE | `handle_world_create` (`net/xrr_rpc_join.cpp`) |
| 4 | NPC_FLAGS | `handle_npc_flags` (`net/xrr_rpc_npc_trade.cpp`) |
| 5 | RESTRICTOR_EFFECT | `handle_restrictor_effect` (`net/xrr_rpc_world.cpp`) |

**Role tests that are not a first-act direction check** (role branches, see §7):
- dispatcher-level relays: INTERACT and LOGIC_SECTION (`mgr && mgr->is_host()` → `relay_raw_reliable_except`) and TRANSITION_PENDING, all in `xrr_dispatch_world_msg` / `xrr_dispatch_join_msg`;
- SCRIPT_EVENT: `handle_script_event` runs the peer branch on `!is_host()`, otherwise relays;
- PLAYER_GRENADE_THROW: a role test after side effects;
- PEER_ACTOR_HIT: `is_host() && !xrr_friendly_fire()` is a rule, not a direction.

### 4b. `netid_by_conn` callers (`na_sites.py netid_by_conn`)

36 call sites in xrRazom; 26 are in scope.

**In-scope handlers or their dispatcher — 14:**

| Message | Function (file) |
|---|---|
| ID_LEASE_REFILL | `xrr_handle_id_lease_refill` (`core/xrr_id_space.cpp`) |
| PEER_LEVEL_REQUEST | `xrr_level_handle_peer_request` (`net/xrr_net_level_change.cpp`) |
| PEER_QUICKSAVE_REQUEST | `handle_peer_quicksave_request` (`net/xrr_net_rpc.cpp`) |
| PEER_LIVE | `xrr_dispatch_join_msg` (`net/xrr_rpc_join.cpp`) |
| NPC_LOCK | `handle_npc_lock` (`net/xrr_rpc_npc_trade.cpp`) |
| container intent | `xrr_handle_container_intent` (`net/xrr_rpc_npc_trade.cpp`), ×2 |
| MAP_SPOT_DELTA | `handle_map_spot_delta` (`net/xrr_rpc_pda.cpp`) |
| PLAYER_INVENTORY | `handle_player_inventory` (`net/xrr_rpc_player_sync.cpp`) |
| inv op | `xrr_handle_inv_item_op` (`net/xrr_rpc_player_sync.cpp`) |
| drop | `xrr_handle_player_item_drop` (`net/xrr_rpc_player_sync.cpp`) |
| pickup | `xrr_handle_player_item_pickup` (`net/xrr_rpc_player_sync.cpp`) |
| SCRIPT_EVENT | `handle_script_event` (`net/xrr_rpc_world.cpp`) |
| WORLD_USE_INTENT | `handle_use_intent` (`net/xrr_rpc_world.cpp`) |

**In-scope resolver helpers used by handlers — 4:**
- `sender_avatar_id` (`net/xrr_rpc_npc_trade.cpp`, for CONTAINER_OPEN and buy/sell);
- `host_can_peer_interact` (`net/xrr_rpc_npc_trade.cpp`);
- `xrr_peer_data_for_conn` (`player/xrr_player_manager.cpp`, used by six `sync/` handlers);
- `XrrPlayerManager::sent_by` itself.

**Other in-scope callers (not handlers) — 8:**
- `XrrNetManager::drain_pending_disconnects`, `relay_raw_reliable_except`, `replay_deferred_client_ready`, `send_rpc_world_to_conn` (`net/xrr_net_manager.cpp`);
- `client_ready_passes_discard`, `keeps_wire_order` (`net/xrr_net_rpc.cpp`);
- `lua_players_peer_local_id_by_conn`, `lua_players_peer_netid_by_conn` (`net/xrr_net_script.cpp`).

**Outside scope — 10 call sites in `sync/`:** `xrr_tick_deferred_trader_ready`, `host_handle_request`, `receive_focus`, `xrr_handle_mutant_loot` ×2, `xrr_handle_peer_goodwill`, `xrr_handle_player_name_change`, `host_on_seat`, `xrr_handle_vehicle_state`, `xrr_vehicle_sender_drives`.

### 4c. `sent_by`

4 call sites in all of xrRazom. **1 in scope:** `xrr_handle_peer_npc_hit` (PEER_NPC_HIT, `net/xrr_rpc_npc_hit.cpp`). 3 in `sync/`: `xrr_handle_peer_npc_use` (PEER_NPC_USE) and `xrr_wounded_handle_msg` ×2 (RESCUE_REQUEST / RESCUE_RESULT).

---

## 5. Lua binds in `net/xrr_net_script.cpp`

- `def("` lines: **192** (`grep -c 'def("'`). Of these, **176** bind a `lua_*` function in this file. The other 16 bind manager methods directly (`&XrrNetManager::is_host`, `::tick`, `::end_session`, …) or free functions from elsewhere (`&xrr_release_entity`, `&xrr_is_host_owned_entity`, …).
- Body size of the 176 (statements): 1 → **136**; 2 → 8; 3 → 6; 4 → 6; ≥5 → 20. So 136 (77%) are one-statement forwards.
- **Leading early-return guard on a guard term: 8 binds.** `na_lua.py` finds 7 in the single-statement `if (…) return` form. The 8th, `lua_players_set_peer_var_of`, has the block form `if (!mgr->is_host()) { Msg(…); return false; }`. Another 3 binds lead with a non-guard argument check.

Histogram of the leading guards:

| n | guard | binds |
|---|---|---|
| 3 | `!g_pGameLevel` | `lua_players_avatar_move_state`, `lua_players_proxy_safemode`, `lua_players_proxy_strapped` |
| 2 | `!section \|\| !section[0] \|\| !m \|\| !m->is_host()` | `lua_alife_party_item_count`, `lua_alife_peer_record_holds`. `!m` is dead: `m = M()` |
| 1 | `!mgr->is_host() \|\| !nickname \|\| …` | `lua_players_get_peer_var_of` (`mgr = M()`) |
| 1 | `!mgr->is_host()`, block form with a log | `lua_players_set_peer_var_of` (`mgr = M()`) |
| 1 | `host_id > 0xFFFF \|\| !g_pGameLevel` | `lua_alife_local_item_by_host` |

**Guard terms that are not a leading early return** (7 more binds):
- `lua_IsListening` / `lua_IsConnected`: the predicate is the return value.
- `lua_players_my_color`: a ternary on session && !host.
- `lua_players_set_peer_var`: a role and session test after the argument checks.
- `lua_players_nearest_in_range_xz`: `!mgr || !mgr->is_host() || !g_pGameLevel` after a buffer init; `!mgr` is dead.
- `lua_players_get_peer_faction_at`: a role branch.
- `lua_net_join_settling`: `mgr &&` on luabind `self`, which is dead.

**Fact.** The guard preamble is almost never in the bind. 161 of 176 binds have no guard term at all (15 have one: 8 leading + 7 elsewhere). The guards sit in the forwarded-to writer, e.g. `xrr_world_send_*` in `net/xrr_rpc_world.cpp` (8 Lua-only writers that guard on `!mgr->is_host()`), `xrr_item_intent_give` / `_gift_section`, `xrr_player_send_money_transfer`, `xrr_script_event_send`.

---

## 6. Stacked guards: the 15 clearest verified chains

Each chain was read. "X ⇒ Y" means the caller's test already implies the callee's.

| # | Caller (its test) | Callee (re-test) | Redundant term |
|---|---|---|---|
| 1 | `XrrNetManager::run_player_streams` (`net/xrr_net_manager.cpp`): `game_live && (m_is_host ? !peers().empty() : m_link.is_peer_connected())` | `xrr_player_sync_tick(this)` (`player/xrr_player_sync.cpp`): `!mgr`, `!mgr->is_session_active()`, `!is_host() && !is_connected_to_host()`, `!g_pGameLevel` | All four. The third is `!is_session_active()` restated, so it is redundant inside the callee as well |
| 2 | `xrr_player_sync_tick`: `!mgr`, `!session` | `xrr_player_sync_on_local_death(mgr)`: `!mgr \|\| !mgr->is_session_active()` | mgr, session |
| 3 | `XrrNetManager::run_frame_polls` (inside `if (game_live)`, passes `this`) | `xrr_player_sync_poll_equipped`: `!mgr \|\| !session`, `!g_pGameLevel` | mgr, level |
| 4 | `xrr_player_sync_poll_equipped`: `!mgr \|\| !session`, `!g_pGameLevel` | `xrr_player_sync_send_equipped(mgr, …)`: `!mgr \|\| !session`, `!g_pGameLevel` | mgr, session, level |
| 5 | `XrrNetManager::run_host_broadcasts`: `!m_is_host \|\| !game_live \|\| peers().empty()` | `xrr_heli_host_tick(…, this)` (`sync/xrr_heli_sync.cpp`): `!mgr \|\| !mgr->is_host() \|\| !mgr->has_active_peers()` | all three |
| 6 | same | `xrr_mounted_gun_host_tick(…, this)` (`sync/xrr_mounted_gun_sync.cpp`): same triple | all three |
| 7 | same (`m_ai_broadcast.on_host_tick(Device.dwTimeDelta, this)` in `run_host_broadcasts`) | `XrrAiBroadcast::on_host_tick` (`ai/xrr_ai_broadcast.cpp`): `!g_pGameLevel`, `!mgr->has_active_peers()` | level, peers |
| 8 | `XrrAiBroadcast::queue_edge`: `!mgr \|\| peers().empty()` | `XrrAiBroadcast::flush_edges(mgr)`: `!mgr` | mgr (its other caller, `XrrNetManager::flush_host_npc_edges`, passes `this`) |
| 9 | `handle_peer_teleport_request` (`net/xrr_net_rpc.cpp`): `!mgr \|\| !mgr->is_host()` | `xrr_teleport_handle_request(mgr, …)` (`sync/xrr_teleport_sync.cpp`): `!mgr->is_host()` | host |
| 10 | `handle_time_advance_request` (`net/xrr_rpc_world.cpp`): `!mgr \|\| !mgr->is_host()` | `xrr_time_advance_host_apply` (`net/xrr_time_authority.cpp`): `!xrr_is_host()` | host. It re-fetches through the bridge predicate, which also answers true for a null manager |
| 11 | `xrr_on_engine_time_advanced` (`net/xrr_time_authority.cpp`): `!xrr_is_host() \|\| !xrr_has_active_peers()` | the same function's next line: `if (XrrNetManager* mgr = XrrNetManager::get())` | mgr. `xrr_has_active_peers()` true ⇒ manager non-null. The same shape is at the next `!xrr_is_host() \|\| !xrr_has_active_peers()` site in that file |
| 12 | `handle_container_open` (`net/xrr_rpc_npc_trade.cpp`): `!mgr \|\| !mgr->is_host()` | `sender_avatar_id(mgr, sender)`: `!mgr \|\| !mgr->is_host()` | mgr, host |
| 13 | `xrr_on_item_condition_set` (`net/xrr_item_intent_send.cpp`): `!mgr \|\| !session` first, then `if (mgr->is_host()) … else if (own) … else xrr_send_container_mutate(…)`, so the call is on the non-host side of a session | `xrr_send_container_mutate` (`sync/xrr_container_intent.cpp`): `!mgr \|\| !session \|\| is_host()` (the callee re-fetches `get()`) | mgr, session, role. The tool reports the same pair for `xrr_on_remaining_uses_changed`, which was not hand-checked |
| 14 | `MirrorRegistry::drain_pending_slot_activations` (`mirror/xrr_mirror_weapon.cpp`; itself inside `game_live` through `drain_mirror_queues`): `!g_pGameLevel` | `MirrorRegistry::spawn_weapon_entity`: `!g_pGameLevel` | level (twice redundant) |
| 15 | Intra-function, `is_host()` ⇒ `is_session_active()`: `xrr_item_intent_gift_section` (`!is_host()` then `!is_session_active()`), `xrr_level_change_refused` and `xrr_block_host_save_load` (`!mgr \|\| !is_host() \|\| !is_session_active()`) | – | session. The tool lists 11 functions with this pattern; besides those three: `xrr_send_monster_control_edge`, `xrr_on_item_ammo_set`, `xrr_join_resync_difficulty`, `xrr_broadcast_monster_ability_effect`, `xrr_on_pseudogiant_stomp`, `xrr_relay_npc_hit_to_peer`, `xrr_proxy_emit_join_sync_to`, `xrr_proxy_spawn`. Only the three named were hand-checked |

**Tool totals** (`na_stack.py`; caller's leading guard term re-tested by a callee's leading guard, with the call after the guard):
- 64 pairs over 48 distinct callees, by repeated term: mgr-null 38, host 16, level 14, session 10, peer 3, alife 1.
- Known false positives: the `xrr_dispatch_alife_msg` → handler pairs (mgr). The dispatcher's `!mgr` tests sit in other `case` bodies, not before those calls. Example: ALIFE_NPC_STATE_BULK calls `xrr_apply_npc_state_bulk` with no `mgr` test of its own.

---

## 7. Functions that run in both roles with a role branch inside

- **57 functions** (`na_q7.py`) have a role term in a non-early-return `if` or in a ternary. Most: `net/xrr_rpc_player_sync.cpp` 16 (most handlers relay on the host, then apply on both sides), `net/xrr_net_manager.cpp` 12.
- **12 more** take the block form: `if (mgr->is_host()) { host work; return; }`, then peer work.
  - the 8 item hooks in `net/xrr_item_intent_send.cpp` (`xrr_on_weapon_reload`, `_gl_grenade_change`, `_weapon_addon_change`, `_addon_attached`, `_addon_detached`, `_item_upgrade_installed`, `_remaining_uses_changed`, `xrr_on_alife_actor_item_release`);
  - `XrrNetManager::route_any_to_any`;
  - `lua_players_get_peer_faction_at`;
  - `xrr_script_event_send`, `handle_script_event`.
- **Total ≈ 69.** These are heuristic counts.
  - Not counted: 7 block-form matches that are guard-plus-log, not branches (`handle_peer_sleep_request`, `handle_sleep_begin`, `handle_peer_teleport_request`, `handle_use_intent`, `handle_time_advance_request`, `lua_players_set_peer_var_of`, `XrrNetManager::on_host_level_change`).
  - Pure predicates are excluded.
- The full list is in `tools/xrr_audit/guards_net/na_q7.txt`.

---

## 8. Session and role predicates

**Where they live.**
- The manager-level predicates are inline in `net/xrr_net_manager.h`: `is_host`, `is_session_active`, `has_active_peers`, `is_connected_to_host`, `is_listening`, `host_session_intended`, `will_host`.
- `is_join_complete` and `world_sync_ready` are in `net/xrr_net_manager.cpp`.
- All core bridge predicates are defined in `mirror/xrr_mirror_registry.cpp`. `s_peer_world` is the flag behind `xrr_peer_world` and is set and cleared by `xrr_peer_world_begin` / `_end`.

**The bridge header** declares 77 `bool xrr_*` functions (`grep -nE '^\s*(inline\s+)?(bool|BOOL)\s+xrr_' core/xrr_engine_bridge.h | wc -l`). The side-effect-free queries are below. The rest send, log, mutate state or route (`xrr_corpse_drag_*`, `xrr_route_*`, `xrr_trade_*`, `xrr_level_change_refused`, `xrr_intercept_level_change`, `xrr_should_hold_load`, `xrr_block_host_save_load`, `xrr_time_*`, `xrr_*_write_refused`, `xrr_client_alife_create_blocked`, `xrr_peer_release_blocked*`, `xrr_peer_online_waits`, `xrr_force_*`, …).

Use counts: E = call sites in engine files, X = call sites in xrRazom (`grep -rnE "\bNAME\("`).

**Session and role** (all defined in `mirror/xrr_mirror_registry.cpp` unless a file is named):

| Predicate | Body | E / X |
|---|---|---|
| `xrr_is_host()` | `!mgr \|\| mgr->is_host()`. **True with a null manager, false in solo once it exists**, as its header comment says | 6 / 7 |
| `xrr_session_active()` | `mgr && mgr->is_session_active()` | 22 / 5 |
| `xrr_is_peer_session()` | `mgr && mgr->is_session_active() && !mgr->is_host()` | 15 / 19 |
| `xrr_has_active_peers()` | `mgr && mgr->has_active_peers()` | 3 / 3 |
| `xrr_zone_state_is_remote()` (`sync/xrr_zone_state_sync.cpp`) | `mgr && !mgr->is_host() && mgr->is_session_active()` | 2 / 0 |
| `xrr_is_mirror_heli(u16)` (`sync/xrr_heli_sync.cpp`) | `return xrr_is_peer_session();` (the id is ignored) | 13 / 0 |
| `xrr_friendly_fire()` | `mgr && mgr->friendly_fire()` | 0 / 2 |

**Peer world, mirrors and avatars** (all in `mirror/xrr_mirror_registry.cpp`):

| Predicate | Body | E / X |
|---|---|---|
| `xrr_peer_world()` | `s_peer_world` | 31 / 1 |
| `xrr_peer_world_live(e)` | `s_peer_world && e && e->g_Alive() && s_host_death_id != e->ID()` | 14 / 7 |
| `xrr_is_npc_mirror(o)` | `s_peer_world && o && (CLS_ID == CLSID_AI_CROW \|\| cast_custom_monster())` | 1 / 19 |
| `xrr_is_host_creature_se(se)` | `s_peer_world && se && xrr_creature_is_mirrored(se) && !s_task_shadows.count(id)` | 1 / 7 |
| `xrr_is_host_squad_se(se)` | `s_peer_world && se && is CSE_ALifeOnlineOfflineGroup && !task shadow` | 0 / 2 |
| `xrr_is_remote_authored(o)` | `o && (CLS_ID == CLSID_XRR_PEER_AVATAR \|\| (xrr_is_npc_mirror(o) && xrr_peer_world_live(o)))` | 13 / 0 |
| `xrr_is_remote_authored_or_corpse(o)` | `o && (avatar clsid \|\| xrr_is_npc_mirror(o))` | 4 / 3 |
| `xrr_is_remote_authored_or_corpse_se(se)` | `se && (avatar clsid \|\| xrr_is_host_creature_se(se))` | 1 / 1 |
| `xrr_is_remote_authored_or_corpse_at(id)` | object by id (if `g_pGameLevel`) → `_or_corpse`, else the `_se` form on `xrr_server_entity(id)` | 2 / 0 |
| `xrr_is_player_dummy(id)` | `mgr && mgr->dummies().is_dummy(id)` | 29 / 17 |
| `xrr_is_remote_actor(a)` | `a != g_actor` (no session term) | 4 / 0 |
| `xrr_peer_wants_crow_id(id)` | binary search in `s_crow_set` | – |
| `xrr_peer_blocks_online(id)` | `mgr && session && !host && !xrr_host_creature_at(id) && !dummies().is_dummy(id)` | 2 / 0 |

**Ownership** (`sync/xrr_entity_release.cpp`):

| Predicate | Body | E / X |
|---|---|---|
| `xrr_is_host_owned_entity(id)` | `xrr_is_peer_session() && host_owns(xrr_server_entity(id))` | 0 / 4 |
| `xrr_server_entity_lost(o)` | `g_pGameLevel && xrr_session_active()`, then a server/alife lookup and a section compare | – |

**Other pure queries:**

| Predicate | File | Body |
|---|---|---|
| `xrr_npc_info_write_blocked(id, info)` | `sync/xrr_npc_info_sync.cpp` | `!s_applying && is_npcx(info) && mgr && !is_host() && is_session_active() && remote_owned(mgr, id)` (**inline peer-session test**) |
| `xrr_npc_is_busy(id)` | `sync/xrr_npc_lock.cpp` | `s_busy_npcs.count(id) > 0` |
| `xrr_npc_talk_allowed(id)` | `sync/xrr_npc_lock.cpp` | true unless a peer session (**inline: `!mgr \|\| !session \|\| is_host()` → true**) and the target is an `xrr_is_npc_mirror` whose flags lack TALKABLE or that is hostile to the local entity |
| `xrr_talk_host_is_locked(id)` | `sync/xrr_npc_lock.cpp` | `mgr && is_session_active() && is_host() && xrr_npc_lock_is_held(id)` (**inline host-session test**) |
| `xrr_avatar_weapon_in_hands(a)` | `player/xrr_peer_avatar.cpp` | avatar cast && `!xrr_weapon_strapped()` && the active item is a `CWeapon` |
| `xrr_proxy_goodwill_fallback(from, to, &gw)` | `sync/xrr_relation_sync.cpp` | `xrr_is_player_dummy(to)` and the local actor's personal-relation entry from `from`; the result goes to the out parameter (a query) |
| `xrr_any_player_sees(obj)` | `mirror/xrr_mirror_registry.cpp` | loops `live_players(…)`: true if any `CActor`'s `memory().visual().visible_now(obj)` |
| `xrr_is_peer_explosion()` | `sync/xrr_destroyable_sync.cpp` | `s_peer_explosion_in_progress` |
| `xrr_heli_get_mirror_state(id, …)` | `sync/xrr_heli_sync.cpp` | looks up `s_snaps[id]` and interpolates into out parameters (a query) |
| `xrr_local_actor_mans(holder)` | `sync/xrr_mounted_gun_sync.cpp` | `g_pGameLevel && holder &&` the current entity is the actor in `holder`, seat 0 for a car |
| `xrr_car_gun_authority(holder)` | `sync/xrr_mounted_gun_sync.cpp` | `!xrr_session_active() \|\| xrr_local_actor_mans(holder) \|\| (xrr_is_host() && holder && !holder->Engaged())` (**inline session and role test**) |
| `xrr_vehicle_is_kinematic(id)` | `sync/xrr_vehicle_sync.cpp` | `s_cars[id].kinematic` if present |
| `xrr_is_peer_kinematic_prop(id)` | `sync/xrr_physics_sync.cpp` | `mgr && (phys_broadcast().is_body_disabled(id) \|\| xrr_vehicle_is_kinematic(id))` |
| `xrr_peer_world_build_active()` | `sync/xrr_alife_send.cpp` | `s_build_active` |
| `xrr_peer_dialog_active()` | `net/xrr_net_manager.cpp` | `s_peer_dialog_active` |
| `xrr_wounded_rescue_locks_input(a)` | `sync/xrr_wounded.cpp` | `a == g_actor && s_hold_was_valid` |
| `xrr_is_player_downed(e)` | `sync/xrr_wounded.cpp` | local actor `m_xrr_wounded`, or the avatar's wire mstate WOUNDED bit |
| `xrr_peer_keeps_row_client_data(id)` | `sync/xrr_world_rows.cpp` | `s_row_data_kept.count(id)` |
| `xrr_peer_wants_crow_id(id)` | `mirror/xrr_mirror_registry.cpp` | binary search in `s_crow_set` |
| `xrr_arena_walkin_active()` | `xrGame/ai/monsters/monster_enemy_manager.cpp` (engine file) | actor present and arena info portions |
| `xrr_is_explosive_item(o)` | `xrGame/ExplosiveItem.cpp` (engine file) | `smart_cast<CExplosiveItem*>(o) != nullptr` |
| `xrr_host_menu_blocked()` (near-pure) | `net/xrr_net_manager.cpp` | `s_host_menu_block` until `s_host_menu_block_until`, then clears it |
| `xrr_is_remote_reveal(id)` (near-pure) | `sync/xrr_artifact_sync.cpp` | scans `s_remote_reveals` for `id`, erasing expired entries |

**Reconciliation of the 77 `bool xrr_*` declarations.**

*44 are queries:* the 20 rows of the session/role and peer-world tables, the 2 ownership rows, and the 22 "other" rows not already listed. `xrr_peer_wants_crow_id` appears in two tables. 2 of the 44 are near-pure.

*33 act* (send, log, lock, route or mutate):
- `xrr_script_health_write_refused`, `xrr_script_ammo_write_refused`: throttled log;
- `xrr_corpse_drag_capture`, `_release`, `xrr_relay_mirror_npc_use`, `xrr_send_peer_destroyable_hit`;
- `xrr_force_destroy_object`, `_break_`, `_explode_`, `xrr_hide_explosive_object`, `xrr_force_kill_lamp`;
- `xrr_level_change_refused`, `xrr_intercept_level_change`, `xrr_relocate_join_actor`;
- `xrr_trade_request_stock_if_needed`, `xrr_trade_acquire_lock`;
- `xrr_route_transfer_item`, `_ground_pickup`, `_weapon_unload`, `_container_addon_detach`;
- `xrr_map_mark_forward`;
- `xrr_client_alife_create_blocked`, `xrr_peer_release_blocked_se`, `xrr_peer_release_blocked`: counters and log;
- `xrr_alife_teleport_routed`;
- `xrr_peer_online_waits`: mutates a static map;
- `xrr_should_hold_load`: clears the pending flag;
- `xrr_block_host_save_load`: queues a notice;
- `xrr_time_advance_blocked`, `xrr_time_advance_host_apply`, `xrr_time_factor_blocked`, `xrr_device_time_factor_blocked`: log or apply;
- `xrr_rewrite_script_source`: an output buffer.

Several of these acting functions open with an inline copy of a predicate, e.g. `!mgr || mgr->is_host() || !mgr->is_session_active()` in the four `sync/` senders and the `xrr_route_*` group.

**Near-synonyms (facts from the bodies above):**
- **Identical:** `xrr_is_peer_session()` ≡ `xrr_zone_state_is_remote()` ≡ `xrr_is_mirror_heli(any id)`.
  - Two local spellings say the same thing: `xrr_inv_send_ready(mgr)` (`net/xrr_item_intent_send.cpp`), and the inline shape `!mgr || !is_session_active() || is_host()` (= `!xrr_is_peer_session()`) at 6 sites (§1b).
  - It is also embedded inline in `xrr_npc_info_write_blocked` and `xrr_npc_talk_allowed`.
  - The host-session form (`mgr && session && is_host()` = `mgr && is_host()`, since host implies session) is inline in `xrr_talk_host_is_locked`, and as a parameter version in `hosting_peers()` (`net/xrr_rpc_world.cpp`, with `has_active_peers`).
  - `xrr_car_gun_authority` combines `xrr_session_active` and `xrr_is_host` inline.
- **Same on a peer, different on a host:** `xrr_has_active_peers()` vs `xrr_session_active()`. On a peer both reduce to `is_peer_connected()`. On a host the first needs ≥1 peer, the second does not.
- **Asymmetric under a null manager:** `xrr_is_host()` is true with no manager, while `xrr_session_active()`, `xrr_is_peer_session()` and `xrr_has_active_peers()` are false. So `xrr_is_host()` and `!xrr_is_peer_session()` agree before the manager exists and disagree in solo afterwards.
- **One family, nested:**
  - `xrr_is_npc_mirror(o)` ⊂ `xrr_is_remote_authored_or_corpse(o)`;
  - `xrr_is_remote_authored(o)` = avatar ∪ (`xrr_is_npc_mirror` ∩ `xrr_peer_world_live`);
  - the `_se` / `_at` variants restate the same two classes for a server entity or an id;
  - `xrr_is_host_creature_se` is the `CSE_Abstract` counterpart of `xrr_is_npc_mirror` (the header says they "must stay equal" to `xrr_creature_is_mirrored`).
- **Two lifetimes:** `xrr_peer_world()`-based predicates stay true past the session's end, until `on_level_objects_removed` → `xrr_peer_world_end`. `xrr_is_peer_session()`-based ones turn false at `end_session`. `xrr_is_player_dummy` turns false when the session's registry clears, while `xrr_is_remote_authored`'s avatar term is the class and outlives the session.

---

## What I did not check

1. **Rest of scope (96 guarded functions in 15 files)** is tool-classified only. Exception: `net/xrr_net_manager.cpp` steps and `net/xrr_net_rpc.cpp` dispatch loops, which were read. Its "mixed" counts are upper bounds, because method edges are matched by name.
2. **The Lua call that first creates the manager** at main-menu init was not pinned to a line. The S0 window comes from one local log, not attributed by its `cwd` line. That the main menu always precedes a level, e.g. with `-start` command lines, was not checked.
3. **Post-shutdown hooks.** Whether any bridge hook fires during `DEL_INSTANCE(g_pGamePersistent)` / `xr_delete(pApp)` after `xrr_net_global_shutdown` was not traced. Nor was a crash or abnormal exit path.
4. **Mid-batch level teardown.** Whether any dispatch handler can destroy `g_pGameLevel` synchronously within one `dispatch_pending` batch was not proven either way. This is the caveat on every "level redundant in dispatch" verdict.
5. **Mid-batch session end.** Whether a handler's Lua callback can call `EndSession` mid-batch, or whether any does, was not checked. This leaves dispatch session guards "unproven".
6. **Writer-side direction.** Whether the peer never writes a host-to-peer type, and the reverse, was not checked. So the direction role checks in §4a were not evaluated against the writers.
7. **`ai().get_alife()`** guarantees on host and peer were not established.
8. **`XrrLink` callbacks and threads.** Poll-thread and GNS callbacks were not given a context label; none of the guarded functions appeared reachable only from them. `xrr_peer_anchors` is called from `xrEngine/EngineThreading.cpp`; whether that call is off the main thread was not checked.
9. **Inline `case` bodies** were scanned for role tests (§4a, PEER_LIVE / INTERACT / LOGIC_SECTION / TRANSITION_PENDING) but not for every mgr or world test. Dispatcher-level `!mgr` checks in `xrr_dispatch_alife_msg` cases were counted at function level only.
10. **`sync/` handlers** (58 handler names) are excluded from §4 by scope. They hold 3 of the 4 `sent_by` calls and 10 of the 36 `netid_by_conn` call sites.
11. **Heuristic counts.** §7 and the "early-return" classification are heuristics: a block of ≤4 statements ending in `return`. They can miss guards written as `if (…) { …long… return; }` or as `do/while`.
12. **Helper call sites are not counted as guards in §1b.** The term lists cover the manager methods and the bridge predicates, but not calls to the local bundling helpers: `xrr_inv_send_ready`, `hosting_peers`, `hosting_in_level`, `check_peer_save_load_allowed`, `sender_avatar_id`. Nor do they cover the `m_players.peers().empty()` / `is_connected_to_host()` / `m_link.is_peer_connected()` spellings of the peer and session tests. §1b therefore undercounts guard sites, mostly in `net/xrr_net_manager.cpp`.
13. **The creating Lua call** at main-menu init is not pinned to a line. The candidates are the menu methods installed by `xrr_menu.script` and the `modxml_xrr_*.script` hooks; none was traced.
14. **`xrr_host_process_buy` / `_sell`** were not read for their own role test (§4a, buy/sell).

---

## Appendix: guarded functions in the 11 exhaustively traced files

Columns:
- **ctx:** a = dispatch, b = tick, c = bridge, d = Lua, f(…) = mixed.
- **guard kinds:** the kinds in any `if`.
- **leading kinds:** the kinds in the leading early returns.
- **mgr from:** how `mgr` is obtained.
- **direct callers:** `ENGINE:` lists engine files.

#### `net/xrr_item_intent_send.cpp` (22 guarded functions)

| function | ctx | guard kinds (if-conditions) | leading early-return kinds | mgr from | direct callers |
|---|---|---|---|---|---|
| `xrr_on_actor_item_drop` | c | mgr, role, session | mgr, role, session | local get() | ENGINE:Actor.cpp |
| `xrr_on_actor_item_spent` | c | mgr, role, session | mgr, role, session | local get() | ENGINE:Grenade.cpp |
| `xrr_on_actor_item_take` | c | mgr, role, session, world | mgr, role, session | local get() | ENGINE:Actor.cpp |
| `xrr_host_free_standing_item` | f(c+b) | mgr, role | mgr, role | local get() | xrr_own_item_to_voice |
| `xrr_own_item_to_voice` | f(c+b) | mgr, role | - | local get() | host_voices_item; xrr_on_actor_item_place_changed; xrr_on_gl_grenade_change (+8) |
| `xrr_on_actor_item_place_changed` | c | mgr, role, session | mgr, role, session | local get() | ENGINE:Inventory.cpp |
| `xrr_on_weapon_reload` | c | mgr, role, session | mgr, role, session | local get() | ENGINE:WeaponMagazined.cpp |
| `xrr_note_own_weapon_shot` | c | mgr, role | mgr, role | local get() | xrr_on_weapon_shot |
| `xrr_on_weapon_fire_end` | c | mgr, role, session | mgr, role, session | local get() | ENGINE:WeaponFire.cpp |
| `xrr_on_gl_grenade_change` | c | mgr, role, session | mgr, role, session | local get() | ENGINE:WeaponMagazinedWGrenade.cpp |
| `xrr_on_weapon_addon_change` | c | mgr, role, session | mgr, role, session | local get() | ENGINE:Weapon.cpp |
| `xrr_on_weapon_addon_attached` | c | mgr, role, session | mgr, role, session | local get() | ENGINE:WeaponMagazined.cpp,WeaponMagazinedWGrenade.cpp |
| `xrr_on_weapon_addon_detached` | c | mgr, role, session | mgr, role, session | local get() | ENGINE:WeaponMagazined.cpp,WeaponMagazinedWGrenade.cpp |
| `xrr_on_item_upgrade_installed` | c | mgr, role, session | mgr, role, session | local get() | ENGINE:inventory_upgrade_manager.cpp |
| `xrr_on_remaining_uses_changed` | c | mgr, role, session | mgr, role, session | local get() | ENGINE:eatable_item.cpp,script_game_object3.cpp |
| `xrr_enqueue_parts_resync` | d | mgr, session | mgr, session | local get() | xrr_mark_se_object_dirty |
| `xrr_tick_pending_parts_resync` | b | mgr, role, session | mgr, session | local get() | XrrNetManager::run_player_streams |
| `xrr_on_item_condition_set` | c | mgr, role, session | mgr, session | local get() | ENGINE:inventory_item.cpp,script_game_object.cpp |
| `xrr_on_item_ammo_set` | c | mgr, role, session | mgr, role, session | local get() | ENGINE:WeaponAK74.cpp,script_game_object.cpp,script_game_object3.cpp |
| `xrr_on_alife_actor_item_release` | f(c+a+d+b) | mgr, role, session, world | mgr, role, session | local get() | ENGINE:alife_simulator_base.cpp,alife_simulator_script.cpp; xrr_release_entity |
| `xrr_item_intent_give` | d | role, session, world | session, world | param | lua_players_send_give_item |
| `xrr_item_intent_gift_section` | d | role, session | role, session | param | lua_players_send_gift_section |

#### `net/xrr_rpc_player_sync.cpp` (20 guarded functions)

| function | ctx | guard kinds (if-conditions) | leading early-return kinds | mgr from | direct callers |
|---|---|---|---|---|---|
| `finish_player_state` | a | role | - | param | handle_player_state |
| `handle_player_state` | a | mgr, world | - | local get() | xrr_dispatch_player_sync_msg |
| `handle_player_equipped` | a | mgr, role, world | - | local get() | xrr_dispatch_player_sync_msg |
| `handle_player_grenade_throw` | a | mgr, role, world | - | local get() | xrr_dispatch_player_sync_msg |
| `handle_player_died` | a | mgr, role, world | mgr, world | local get() | xrr_dispatch_player_sync_msg |
| `xrr_handle_player_item_drop` | a | mgr, role, world | - | local get() | dispatch_typed |
| `xrr_handle_player_item_pickup` | a | mgr, role | - | local get() | dispatch_typed |
| `handle_player_inventory` | a | role | - | local get() | xrr_dispatch_player_sync_msg |
| `handle_request_inventory` | a | role | - | local get() | xrr_dispatch_player_sync_msg |
| `xrr_handle_inv_item_op` | a | mgr, role | mgr, role | local get() | dispatch_typed |
| `handle_player_quickslots` | a | role | - | local get() | xrr_dispatch_player_sync_msg |
| `handle_peer_anim` | a | mgr, role, world | - | local get() | xrr_dispatch_player_sync_msg |
| `handle_peer_push` | a | mgr, role, world | mgr, world | local get() | xrr_dispatch_player_sync_msg |
| `xrr_player_send_money_transfer` | d | role, session, world | session, world | param | lua_players_send_money |
| `handle_money_transfer` | a | mgr, role | mgr | local get() | xrr_dispatch_player_sync_msg |
| `handle_actor_shots` | a | mgr, role, world | - | local get() | xrr_dispatch_player_sync_msg |
| `xrr_send_local_weapon_state_edge` | c | mgr, session | mgr, session | local get() | ENGINE:Missile.cpp,Weapon.cpp,WeaponMagazinedWGrenade.cpp |
| `handle_weapon_state_edge` | a | mgr, role, world | - | local get() | xrr_dispatch_player_sync_msg |
| `handle_player_tag` | a | mgr, role | mgr | local get() | xrr_dispatch_player_sync_msg |
| `handle_player_chat` | a | mgr, role | mgr | local get() | xrr_dispatch_player_sync_msg |

#### `net/xrr_rpc_world.cpp` (23 guarded functions)

| function | ctx | guard kinds (if-conditions) | leading early-return kinds | mgr from | direct callers |
|---|---|---|---|---|---|
| `send_game_news` | b | role | role | param | xrr_tick_pending_news |
| `xrr_tick_pending_news` | b | mgr | mgr | local get() | XrrNetManager::run_frame_polls |
| `xrr_on_campfire_toggle` | c | mgr, role, session | mgr, role, session | local get() | ENGINE:ZoneCampfire.cpp |
| `xrr_world_apply_campfire` | a | world | world | - | handle_interact; handle_join_interactables |
| `handle_use_intent` | a | mgr, role | - | local get() | xrr_dispatch_world_msg |
| `xrr_world_send_logic_section` | d | role | - | param | lua_world_send_logic_section |
| `handle_logic_section` | a | mgr, role, world | mgr, role, world | local get() | xrr_dispatch_world_msg |
| `xrr_world_send_restrictor_effect` | d | role | role | param | lua_world_send_restrictor_effect |
| `xrr_world_send_restrictor_effect_to` | d | role | role | param | lua_world_send_restrictor_effect_to; xrr_world_send_restrictor_effect |
| `handle_restrictor_effect` | a | mgr, role | - | local get() | xrr_dispatch_world_msg |
| `xrr_world_request_entity_despawn` | d | role | role | param | lua_alife_request_despawn |
| `handle_despawn_request` | a | mgr, role | - | local get() | xrr_dispatch_world_msg |
| `xrr_world_send_time_advance_request` | c | role | role | param | xrr_time_advance_blocked |
| `handle_time_advance_request` | a | mgr, role | mgr, role | local get() | xrr_dispatch_world_msg |
| `xrr_world_send_effector` | d | role | role | param | lua_world_send_world_effector |
| `xrr_world_send_peer_screen_msg` | a | role | role | param | xrr_level_handle_peer_request |
| `xrr_script_event_send` | d | mgr, role, session | mgr, session | param | lua_players_send_script_event |
| `handle_script_event` | a | mgr, role | - | local get() | xrr_dispatch_world_msg |
| `xrr_world_send_anomaly_zones_sync` | d | role | role | param | lua_world_send_anomaly_zones |
| `handle_pulse_anomaly` | a | mgr, role | - | local get() | xrr_dispatch_world_msg |
| `xrr_world_send_mine_plant` | d | role | role | param | lua_world_send_peer_mine_plant |
| `handle_session_reset` | a | mgr, role | mgr | local get() | xrr_dispatch_world_msg |
| `xrr_dispatch_world_msg` | a | mgr, role | - | local get() | dispatch_typed |

#### `net/xrr_rpc_join.cpp` (12 guarded functions)

| function | ctx | guard kinds (if-conditions) | leading early-return kinds | mgr from | direct callers |
|---|---|---|---|---|---|
| `xrr_infoportion_diag_event` | f(c+a) | mgr, session | mgr, session | local get() | handle_info_portion_payload; send_info_portion; send_info_portion_disabled |
| `send_info_portion` | f(c+a) | role | role | param | handle_info_portion_payload; xrr_on_actor_info_portion |
| `send_info_portion_disabled` | f(c+a) | role | role | param | handle_info_portion_payload; xrr_on_actor_info_portion_disabled |
| `handle_info_portion_payload` | a | mgr, role | - | local get() | handle_info_portion_disabled; handle_join_info_portions |
| `handle_world_create` | a | mgr, role | mgr, role | local get() | xrr_dispatch_join_msg |
| `handle_load_level` | a | mgr, role, world | mgr, role | local get() | xrr_dispatch_join_msg |
| `handle_peer_character_select` | a | mgr, role, world | - | local get() | xrr_dispatch_join_msg |
| `xrr_join_resync_difficulty` | d | role, session | role, session | param | lua_net_resync_difficulty |
| `handle_client_ready` | a | mgr, world | - | local get() | xrr_dispatch_join_msg |
| `handle_join_bulk_complete` | a | mgr | mgr | local get() | xrr_dispatch_join_msg |
| `handle_join_torrid_zones` | a | world | world | - | xrr_dispatch_join_msg |
| `xrr_dispatch_join_msg` | a | mgr, role | - | local get() | dispatch_typed |

#### `net/xrr_net_level_change.cpp` (12 guarded functions)

| function | ctx | guard kinds (if-conditions) | leading early-return kinds | mgr from | direct callers |
|---|---|---|---|---|---|
| `xrr_level_change_refused` | c | mgr, role, session | mgr, role, session | local get() | ENGINE:alife_update_manager.cpp |
| `xrr_intercept_level_change` | c | mgr, role, session | mgr | local get() | ENGINE:alife_update_manager.cpp |
| `xrr_relocate_join_actor` | c | mgr | mgr | local get() | ENGINE:alife_graph_registry.cpp |
| `xrr_seed_join_health` | c | mgr, role, world | mgr, role, world | local get() | ENGINE:Level_start.cpp |
| `xrr_await_world_cut` | c | mgr, role | mgr, role | local get() | ENGINE:Level_start.cpp |
| `xrr_boot_hold` | c | mgr, role | mgr, role | local get() | ENGINE:Level_start.cpp |
| `xrr_apply_world_create` | c | mgr, role, world | mgr, role | local get() | ENGINE:Level_start.cpp |
| `XrrNetManager::on_host_level_change` | c | role | role | - | xrr_intercept_level_change |
| `xrr_block_host_save_load` | c | mgr, role, session | mgr, role, session | local get() | ENGINE:Level_network_messages.cpp |
| `xrr_level_on_host_save_load` | c | role | role | param | xrr_on_host_save_load |
| `xrr_level_on_alife_load` | c | role | - | param | xrr_level_on_host_save_load; xrr_on_alife_ids_restored |
| `xrr_level_handle_peer_request` | a | role | role | param | xrr_dispatch_join_msg |

#### `net/xrr_rpc_alife.cpp` (3 guarded functions)

| function | ctx | guard kinds (if-conditions) | leading early-return kinds | mgr from | direct callers |
|---|---|---|---|---|---|
| `xrr_teardown_mirror` | a | mgr, world | mgr, world | local get() | xrr_dispatch_alife_msg |
| `xrr_offline_mirror` | a | mgr, world | mgr, world | local get() | xrr_dispatch_alife_msg |
| `xrr_dispatch_alife_msg` | a | mgr, world | mgr | local get() | dispatch_typed; xrr_handle_npc_edge_batch |

#### `net/xrr_rpc_npc_trade.cpp` (8 guarded functions)

| function | ctx | guard kinds (if-conditions) | leading early-return kinds | mgr from | direct callers |
|---|---|---|---|---|---|
| `sender_avatar_id` | a | mgr, role | mgr, role | param | handle_container_open; xrr_handle_trader_intent |
| `handle_container_open` | a | mgr, role | mgr, role | local get() | xrr_dispatch_npc_trade_msg |
| `xrr_handle_container_intent` | a | mgr, role | - | local get() | dispatch_typed |
| `handle_npc_lock` | a | mgr, role | mgr | local get() | xrr_dispatch_npc_trade_msg |
| `handle_npc_lock_result` | a | mgr, world | mgr | local get() | xrr_dispatch_npc_trade_msg |
| `xrr_host_force_unlock_npc` | b | mgr, role | mgr, role | local get() | XrrNetManager::drain_pending_disconnects; xrr_npc_lock_tick |
| `handle_npc_unlock` | a | mgr, role | mgr | local get() | xrr_dispatch_npc_trade_msg |
| `handle_npc_flags` | a | mgr, role | mgr, role | local get() | xrr_dispatch_npc_trade_msg |

#### `net/xrr_net_script.cpp` (12 guarded functions)

| function | ctx | guard kinds (if-conditions) | leading early-return kinds | mgr from | direct callers |
|---|---|---|---|---|---|
| `lua_players_avatar_move_state` | d | world | world | - | luabind def |
| `lua_players_get_peer_var_of` | d | role | role | M() | luabind def |
| `lua_players_set_peer_var_of` | d | role | role | M() | luabind def |
| `lua_players_proxy_safemode` | d | world | world | - | luabind def |
| `lua_players_proxy_strapped` | d | world | world | - | luabind def |
| `lua_players_nearest_in_range_xz` | d | mgr, role, world | mgr, role, world | M() | luabind def |
| `resolve_dummy_at_index` | d | world | world | - | lua_players_get_peer_health_at; lua_players_get_peer_nickname_at |
| `lua_players_get_peer_faction_at` | d | role | - | M() | luabind def |
| `lua_alife_local_item_by_host` | d | world | world | - | luabind def |
| `host_bake_item` | d | mgr, role, session, world | mgr, role, session, world | local get() | lua_alife_set_ammo_count; lua_alife_set_item_condition |
| `lua_alife_party_item_count` | d | role | role | M() | luabind def |
| `lua_alife_peer_record_holds` | d | role | role | M() | luabind def |

#### `mirror/xrr_mirror_registry.cpp` (21 guarded functions)

| function | ctx | guard kinds (if-conditions) | leading early-return kinds | mgr from | direct callers |
|---|---|---|---|---|---|
| `MirrorRegistry::resolve_obj` | f(a+b) | world | world | - | MirrorRegistry::apply_weapon_change; MirrorRegistry::drain_pending_weapon_changes; mirror_corpse_at (+5) |
| `MirrorRegistry::teardown_registered` | f(a+b) | mgr | mgr | local get() | MirrorRegistry::apply_creature_rows; MirrorRegistry::claim_host_id; xrr_teardown_mirror |
| `MirrorRegistry::sample_stats` | b | world | world | - | XrrNetManager::update |
| `xrr_live_host_creature_at` | f(a+d) | world | world | - | MirrorRegistry::apply_creature_rows; MirrorRegistry::note_script_anim; XrrNpcInfoSync::companion_known_count (+1) |
| `xrr_is_remote_authored_or_corpse_at` | c | world | world | - | ENGINE:Explosive.cpp |
| `xrr_script_health_write_refused` | c | world | world | - | ENGINE:script_game_object.cpp,script_game_object4.cpp |
| `xrr_client_alife_create_blocked` | c | mgr, role | mgr, role | local get() | ENGINE:alife_simulator_script.cpp |
| `xrr_player_dummy_ids` | c | mgr | mgr | local get() | ENGINE:monster_enemy_memory.cpp |
| `xrr_mirror_forget` | c | mgr | mgr | local get() | ENGINE:psy_dog.cpp |
| `xrr_send_entity_released` | c | mgr, role, session | - | local get() | ENGINE:psy_dog.cpp |
| `xrr_on_alife_save` | c | mgr | mgr | local get() | ENGINE:alife_storage_manager.cpp |
| `xrr_on_alife_ids_restored` | c | mgr, role, session | mgr | local get() | ENGINE:alife_storage_manager.cpp,alife_update_manager.cpp |
| `xrr_on_alife_load` | c | mgr, role, session | mgr | local get() | ENGINE:alife_update_manager.cpp |
| `xrr_peer_blocks_online` | c | mgr, role, session | mgr, role, session | local get() | ENGINE:alife_dynamic_object.cpp,alife_online_offline_group.cpp |
| `xrr_should_hold_load` | c | mgr, world | mgr, world | local get() | ENGINE:GamePersistent.cpp |
| `xrr_broadcast_game_saved` | c | mgr, role | - | local get() | ENGINE:console_commands.cpp |
| `xrr_find_nearest_proxy` | c | mgr | mgr | local get() | ENGINE:poltergeist.cpp |
| `live_players` | c | mgr, role | - | local get() | xrr_any_player_sees; xrr_pick_player_target |
| `xrr_nearest_peer_dist_sq` | c | mgr, role | mgr, role | local get() | ENGINE:CustomMonster.cpp,CustomZone.cpp,Weapon.cpp,script_zone.cpp,step_manager.cpp; xrr_nearest_actor_distance |
| `xrr_peer_anchors` | c | mgr, role | mgr, role | local get() | ENGINE:EngineThreading.cpp |
| `xrr_crow_set_rebuild` | b | mgr, role, world | mgr, role, world | local get() | XrrNetManager::refresh_peer_view_caches |

#### `player/xrr_player_sync.cpp` (12 guarded functions)

| function | ctx | guard kinds (if-conditions) | leading early-return kinds | mgr from | direct callers |
|---|---|---|---|---|---|
| `push_detection_tick` | b | role | - | param | xrr_player_sync_tick |
| `xrr_player_sync_on_local_death` | f(c+b) | mgr, session | mgr, session | param | xrr_on_entity_die; xrr_player_sync_tick |
| `xrr_player_sync_tick` | b | mgr, role, session, world | mgr, role, session, world | param | XrrNetManager::run_player_streams |
| `xrr_player_sync_send_full` | a | mgr, role, session | mgr, session | param | finish_player_state; restore_peer_session_state |
| `xrr_local_full_body_motion` | c | session | session | - | ENGINE:ActorAnimation.cpp |
| `xrr_player_sync_send_equipped` | f(a+b) | mgr, session, world | mgr, session, world | param | xrr_player_sync_poll_equipped; xrr_player_sync_send_full |
| `xrr_player_sync_poll_equipped` | b | mgr, session, world | mgr, session, world | param | XrrNetManager::run_frame_polls |
| `send_inventory_snapshot` | f(a+d+b) | world | world | param | xrr_player_inventory_tick |
| `xrr_player_inventory_tick` | f(a+d+b) | role, world | role, world | param | XrrNetManager::run_player_streams; xrr_player_inventory_send_now |
| `xrr_player_quickslots_poll` | b | mgr, role, session, world | mgr, role, session, world | param | XrrNetManager::run_frame_polls |
| `xrr_use_gesture_on_item_take` | c | mgr, session | - | local get() | xrr_on_actor_item_take |
| `xrr_on_actor_item_use` | c | mgr, session | mgr, session | local get() | ENGINE:Inventory.cpp |

#### `player/xrr_peer_proxy.cpp` (6 guarded functions)

| function | ctx | guard kinds (if-conditions) | leading early-return kinds | mgr from | direct callers |
|---|---|---|---|---|---|
| `host_actor_wire_id` | a | role, world | role, world | param | bulk_add_host_actor |
| `bulk_add_peer_avatar` | a | world | - | param | xrr_proxy_emit_join_sync_to |
| `xrr_proxy_emit_join_sync_to` | a | role, session, world | role, session, world | param | handle_client_ready |
| `xrr_proxy_spawn` | a | role, session, world | role, session, world | param | handle_client_ready |
| `xrr_proxy_release` | b | role, world | role | param | XrrNetManager::drain_pending_disconnects |
| `xrr_proxy_snapshot_all_relations` | c | role, world | role, world | param | xrr_on_alife_save |
