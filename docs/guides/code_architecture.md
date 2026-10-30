# Code architecture: how xrRazom's C++ is organised

How xrRazom's own C++ (`src/xrGame/xrRazom/`) is cut into pieces, and why. It covers what
`XrrNetManager` still is and what moved off it, where message writers and readers live, how an inbound
message reaches its handler, the parts of the message table that CLAUDE.md does not cover, and the
item and container module map. The folder list, the engine-bridge rule, the four steps of adding a
message and the Lua accessor table are in [CLAUDE.md](../../CLAUDE.md) ("xrRazom C++ layout", "Engine
injection pattern", "Message protocol", "Lua scripts") and are not repeated here. Which hook runs on which
thread is in [threads-timing.md](../engine/threads-timing.md); what the network threads do is in
[networking.md](../engine/networking.md).

Paths are relative to `src/xrGame/xrRazom/` unless stated otherwise.

**In short:** the engine sees one flat header of free functions. Behind it, each replicated domain is a
module of free functions that holds its own state, its reader and its writers. `XrrNetManager` is what
is left over: a process-lifetime composition root that owns the shared sub-objects, the session
sequencer that runs `update()` and `end_session()`, and the routing primitives every writer sends
through. State that lives through a lifecycle is split by role, not by layer: `XrrLink` for the socket
thread, `XrrHostTransition` for the host's level change, and `XrrWorldEntry` for a peer's entry into a
world. The inbound path is a chain of plain switches, not a registry.

## Contents

- [The engine boundary](#the-engine-boundary)
- [XrrNetManager](#xrrnetmanager)
- [What moved off the manager](#what-moved-off-the-manager)
- [Routing primitives](#routing-primitives)
- [Writers beside readers](#writers-beside-readers)
- [Inbound dispatch](#inbound-dispatch)
- [The message table](#the-message-table)
- [Reflexive-broadcast guards](#reflexive-broadcast-guards)
- [Item and container modules](#item-and-container-modules)
- [Decisions that stand](#decisions-that-stand)
- [Known gaps](#known-gaps)

## The engine boundary

Engine files include `core/xrr_engine_bridge.h` and nothing else of xrRazom ([CLAUDE.md](../../CLAUDE.md),
"Engine injection pattern"). There is one deliberate exception. `xrEngine/x_ray.cpp` includes
`net/xrr_net_init.h`, which only declares `xrr_net_global_init` / `xrr_net_global_shutdown`; the include
is commented as a non-bridge include. No engine file includes `net/xrr_net_manager.h`, and inside
xrRazom only `.cpp` files include it, never a header.

## XrrNetManager

`net/xrr_net_manager.{h,cpp}`. One instance for the whole process (`XrrNetManager::instance`, which
creates it on first call, `get`, `destroy`; `xrr_net_global_shutdown` in `net/xrr_net_init.cpp` destroys
it). The class comment states the contract: pointers into it stay valid, and `end_session` clears what
they point at. Lua sees it as `XrrNet()`, whose binds cover session, connection and config only (see
[Known gaps](#known-gaps) for the few strays).

**What it owns, by value**, each handed out whole through one accessor, never re-exported method by
method: `XrrPlayerManager m_players` (`get_player_manager`), `XrrPeerDb` (`peer_db`), the dispatcher
`XrrRpcDispatcher m_rpc`, the three broadcasters `XrrAiBroadcast` / `XrrPhysBroadcast` /
`XrrCorpseBroadcast` (`ai_broadcast`, `phys_broadcast`, `corpse_broadcast`), `OnlineBulkAccumulator`
(`online_bulk`), `MirrorRegistry` (`mirrors`), `XrrPlayerDummyRegistry` (`dummies`), `XrrPendingJoin`
(`pending_join`), `XrrPendingRestore` (`pending_restore`), and `XrrLink m_link`. `m_link` is declared
**last**: its constructor starts the poll thread, so every sibling must already exist, and its destructor
joins that thread before any sibling dies. The dummy registry cannot add or remove on its own:
`register_player_dummy` / `release_player_dummy` are its only writers (`friend class XrrNetManager` in
`player/xrr_player_dummy_registry.h`), because they also keep the mirror registry, map markers and the
wounded set in step. `m_rpc` and `m_link` stay private; the few outside needs go through named forwards
(`poll_boot_message`, `requeue_superseded_boot`, `close_peer_conn`), each commented with the reason.

**Its own state** is a handful of session flags (`m_is_host`, `m_game_loaded`, `m_live_sent`,
`m_host_directed_level_change`, `m_peer_chain_window`, the save/load cooldown), the actor-shot
accumulator (`note_actor_shot`, `flush_actor_shots`), the scheduler's peer-view cache (`PeerView`,
`sched_peer_views`), queued join notices, the pending error, and the Lua session-flag mirror. The class has
no `std::thread`, `std::atomic` or `std::mutex` member. Most outside calls on it ask "who am I":
`is_host()` and `is_session_active()`.

**`lua_state()` is never cached.** It returns `ai().script_engine().lua()` on every call, because the
engine re-creates the VM on every new game and load. `sync_lua_session_flags` writes the Lua globals
`XrrSessionActive` / `XrrHosting` / `XrrPeerCount` only on change, and is forced after a VM rebuild.

### `update()`

Every `CActor::UpdateCL` (the host actor and each avatar) calls it; only the first call per frame runs
(`m_last_update_frame`). The body is mostly named steps, declared "in tick order" in the header:

1. `service_session_lifecycle` (returns false to abandon the tick), the join-flow pull,
   `shroud_reconcile`, `maybe_host_auto_start`.
2. Inside `if (game_live)`: `check_coop_boot_landing`, `replay_deferred_client_ready`,
   `replay_deferred_load_level`, `fire_pending_join_notices`, the pending-restore tick and
   `send_peer_live_if_settled`, `dispatch_pending`, `drain_mirror_queues`, the vehicle and mounted-gun
   replay ticks, `run_frame_polls`.
3. After the block, the steps that take `game_live` as a parameter: `refresh_peer_view_caches`,
   `run_host_broadcasts`, `flush_host_npc_edges`, `run_peer_physics`, `tick_peer_world_entry`,
   `run_player_streams`.
4. Then the PDA and squad updates and `update_connection_health`.

`game_live` (`m_game_loaded && g_pGameLevel`) is computed once, never recomputed: a dispatch can flip
`m_game_loaded`, and every gate in one tick must agree. Each step owns its own role and peer guard. Most
per-frame module tickers run from a step (the container and intent tickers all from `run_frame_polls`);
the vehicle, mounted-gun replay, PDA and squad ticks are still called inline in `update()`.
`pump_join_flow` is the join-flow half alone, for the loading pump where `update()` never runs.

### `end_session()`

The header says "Idempotent", and it is: it returns at once unless a session is active or the link holds a
parked lost connection (`m_link.has_parked_lost_conn()`, which keeps the mods-diff salvage running after
the session already reads inactive). Then five steps in teardown order: `send_final_peer_reports`,
`notify_and_close_peer_links` (`SESSION_RESET`, `OnSessionEnd`, the peer's MCM reset, `close_session`),
`reset_session_flags`, `reset_session_modules`, `reset_owned_subsystems`. The order is fixed because the
reports and the peer notify read `m_is_host`, which `reset_session_flags` clears. After
`sync_lua_session_flags(true)` comes an unordered tail of module resets; any reset with an ordering
constraint lives in the steps. `request_session_reset()` defers the whole thing to the next `update()`, so
a session never tears down in the middle of a dispatch batch. `m_peer_save_load_cooldown_ms`,
`m_show_marks` and `m_last_update_frame` are deliberately not reset: a 3 s anti-spam window, the drawn-marks
state that `set_draw_player_marks` acts on as an edge, and the per-frame dedup key.

### Level teardown

Two phases ([threads-timing.md](../engine/threads-timing.md) has the level loader). Among other things:

- `reset_level_state()` (phase 1) calls `m_mirrors.begin_level_teardown()`, `clear_level_sync_state()` (the
  per-level module caches) and the two role objects' `reset_for_level()`.
- `on_level_objects_removed()` (phase 2) runs at the end of `CLevel::remove_objects`, after every `CObject`
  is destroyed. It clears the mirrors and the dummies and ends the peer world (`xrr_peer_world_end`).

The peer-world flag stays set until the objects die, or un-gated vanilla `UpdateCL` on a live mirror
crashes. The host's own transition writes `m_game_loaded = false` directly in `on_host_level_change`,
because the host never calls `set_game_loaded(false)` for its own change.

## What moved off the manager

| What | Now | Shape |
|---|---|---|
| Sockets, poll thread, GNS / Steam callbacks, handoff queues | `net/xrr_link.{h,cpp}` `XrrLink` | A concrete class. Its header says everything the poll thread and the callbacks reach is a member there, so the thread boundary is enforced by the type, not by a comment. The main thread drains it: `drain_accepts`, `take_disconnects`, `take_session_lost`, `take_client_connected`, `take_steam_join`, `drain_lost_connection` |
| One host level transition | `net/xrr_host_transition.h` `XrrHostTransition`, a file static in `net/xrr_net_level_change.cpp` behind `xrr_host_transition()` | `begin()` once `LOAD_LEVEL` is out, `on_level_live` arms the settle deadline (`XRR_TRANSITION_SETTLE_MS`), `abort()` for a change that never began (barrier refusal in `xrr_level_change_refused`, or no peer left), the deferred `CLIENT_READY`, redirect counts, the save-load notify queue; `reset()` / `reset_for_level()`. The manager keeps one wrapper with content, `host_broadcast_settling()` |
| One peer's entry into a world | `net/xrr_world_entry.h` `XrrWorldEntry`, a file static in `net/xrr_rpc_join.cpp` behind `xrr_world_entry()` | join health, faction and eco tier, the boot latches, the await-bundle hold, the deferred `LOAD_LEVEL`, the held actor-state group, the hold shroud, `join_complete`; `reset()` / `reset_for_level()` |
| The `LOAD_LEVEL` target | `net/xrr_pending_join.h` `XrrPendingJoin` | level, lvid, gvid, position, yaw |
| Rank and reputation, stats and condition blobs, peer vars | `sync/xrr_peer_report.{h,cpp}` | `xrr_peer_progress_poll`, `xrr_handle_peer_progress`, `xrr_send_peer_stats_restore`, `xrr_send_peer_condition_restore`, `xrr_peer_report_session_reset` |
| Connection-health throttle | `net/xrr_net_health.{h,cpp}`, `xrr::nethealth` | the manager keeps only `update_connection_health` |
| Player-sync state | `player/xrr_player_sync.h` `XrrPlayerSyncState`, a file static behind `xrr_player_sync_state()` | reset by `xrr_player_sync_reset` |
| Teleport | `sync/xrr_teleport_sync.{h,cpp}` | the `TELEPORT_ALL` / `PEER_TELEPORT_REQUEST` pair, `XrrTeleportWire`, the dedup state; `xrr_teleport_sync_reset()` from `end_session` |
| Peer-proxy coordination | `player/xrr_peer_proxy.{h,cpp}` | free functions (`xrr_proxy_spawn`, `xrr_proxy_release`, `xrr_proxy_emit_join_sync_to`, …); the host actor's wire id is a file static |
| Level-transition writers and seams | `net/xrr_net_level_change.{h,cpp}`, `net/xrr_net_send_level.cpp` | `xrr_level_send_load_level`, `xrr_level_send_world_create`, `xrr_level_send_show_start`, `xrr_level_on_host_save_load`, `xrr_level_handle_peer_request`, … |
| The reflexive-broadcast guards | the module that owns each message | [Reflexive-broadcast guards](#reflexive-broadcast-guards) |
| The Lua bind table | `net/xrr_net_script.cpp` `xrr_script_register(lua_State*)` | one `module(L)[…]` for all seven accessors; not a class member |
| MCM and the actor's PDA record in Lua | `XrrMcm()`, `XrrPda()`; teleport and the blobs on `XrrPlayers()` | [CLAUDE.md](../../CLAUDE.md) accessor table |

Every lifecycle latch here is host-only or peer-only, so each role gets one object with one `reset()`.
Staggered lifetimes inside a role stay explicit. For example, `XrrWorldEntry` keeps the join faction apart
from `XrrPendingJoin`, because the engine's `ChangeLevel` path clears the target before the new level's
`on_game_load` reads the faction.

## Routing primitives

The manager's public send surface (block "Routing primitives" in the header), which every writer uses.

**Reach** is a typed tier, `enum class XrrReach { Ready, World, Connected }`:

- `Ready`: peers past `CLIENT_READY`.
- `World`: adds peers that hold a row-built world but are not ready yet.
- `Connected`: adds every peer still joining.

`ready_conns(exclude, reach)` lists the connections. It returns a main-thread scratch buffer that the next
call overwrites, so never hold it across a nested send.

| Primitive | Reach and behaviour |
|---|---|
| `send_rpc_all`, `send_rpc_all_except`, `send_rpc_all_unreliable` | Ready. A joining peer must not get deltas ahead of its bulk |
| `send_rpc_all_incl_joining` | Connected; only for handlers that tolerate arriving mid-join |
| `send_rpc_world`, `send_rpc_world_to_conn` | World. A failed send to a world-subscribed, not-ready peer closes it, because its row-built world has nothing that would repair the lost delta |
| `send_rpc_to`, `send_rpc_to_conn`, `send_rpc_to_conn_unreliable` | one peer |
| `send_to_host_reliable`, `send_to_host_unreliable` | peer → host through `XrrLink::send_to_host`, which delegates to the dispatcher's send, so peer → host traffic is in the RPC-out stats |
| `send_up_or_fanout` | host `send_rpc_all`, peer sends up |
| `route_any_to_any` | host fans out excluding the originator (Ready, or Connected with `include_joining`), peer sends up. This and `send_up_or_fanout` reach the host through `send_to_host_reliable`, so there is one peer → host lane |
| `relay_player_state_to_all_except` | always Connected |
| `relay_raw_reliable_except` | Connected by default; with `World` it closes a not-ready peer whose send failed, like `send_rpc_world` |

Both relays forward an already-framed packet through `XrrLink::send_raw`, which bypasses the stats because
the packet was counted on its way in.

`XrrRpcDispatcher::send_reliable` / `send_unreliable` are static, so a writer can send without the manager
(`xrr_send_hello`, `net/xrr_net_handshake.cpp`, does).

## Writers beside readers

The filing rule is CLAUDE.md "Adding a message", step 2: a writer is a free function
`xrr_<domain>_<verb>(XrrNetManager* mgr, …)` in its domain module, and it is a manager method only if it
must touch manager-private state. Two things it does not spell out:

- **The destination is the domain module that parses the message**, so a protocol review finds writer and
  reader together (`netproto-reviewer` checks the pair). Usually that is one file:
  `sync/xrr_teleport_sync.cpp` holds the teleport pair; `sync/xrr_mutant_loot_sync.h` holds the
  `xrr_mutant_loot_send_*` writers beside `xrr_handle_mutant_loot`. Some domains split the send half into a
  sibling TU: `sync/xrr_alife_send.*` beside `net/xrr_rpc_alife.cpp`, `net/xrr_net_send_level.cpp` beside
  `net/xrr_rpc_join.cpp`, and the container writers in `sync/xrr_container_intent.cpp` /
  `sync/xrr_container_sync.cpp` beside their readers in `net/xrr_rpc_npc_trade.cpp`. The item-intent writers
  for the actor's own items are `net/xrr_item_intent_send.{h,cpp}` (`xrr_item_intent_pickup`, `_give`,
  `_gift_section`). There is no central send TU.
- **Some writers are bridge entry points**, so they carry a bridge name and have no domain header:
  `xrr_relay_npc_hit_to_peer` (defined in `net/xrr_rpc_npc_hit.cpp`), `xrr_send_grenade_throw` /
  `xrr_send_player_grenade_throw` (`sync/xrr_grenade_send.cpp`), `xrr_on_npc_sound_play`
  (`sync/xrr_sound_send.cpp`).

Senders that stay on the class for a private-state reason: `flush_actor_shots` (the shot accumulator),
`check_peer_save_load_cooldown` (writes the cooldown), `send_peer_live_if_settled` (writes `m_live_sent`;
the only one whose declaration comment says so). The rest stay without one ([Known gaps](#known-gaps)).

## Inbound dispatch

`XrrRpcDispatcher::dispatch_one` (`net/xrr_net_rpc.cpp`) is a wrapper. It sets the current receive time
and sequence, builds the reader past the type byte, calls `dispatch_typed`, and logs the message as
malformed if the handler read past its end. `dispatch_typed` runs in four stages:

1. **Pre-gates.** HELLO is skipped. The peer's actor-state hold (`is_actor_state_msg`) applies. On a peer
   with a boot in flight, `LOAD_LEVEL` is held; `WORLD_CREATE` and `WORLD_ROWS` are held only behind an
   already-held `LOAD_LEVEL`, and otherwise run inline because the boot waits for them. The host defers
   `CLIENT_READY` while settling or before the m_data prime.
2. **The `ITEM_INTENT` op switch** routes each op: container ops to `xrr_handle_container_intent` and buy
   and sell to `xrr_handle_trader_intent` (both `net/xrr_rpc_npc_trade.cpp`), add / remove / mutate to
   `xrr_handle_inv_item_op`, ground take and drop to `xrr_handle_player_item_pickup` / `_drop`
   (`net/xrr_rpc_player_sync.cpp`), and give to `handle_peer_give_item`.
3. **The per-domain dispatchers**, chained. Each returns false for a message that is not its own:
   `xrr_dispatch_join_msg`, `xrr_dispatch_alife_msg`, `xrr_dispatch_player_sync_msg`,
   `xrr_dispatch_world_msg`, `xrr_dispatch_pda_msg`, `xrr_dispatch_npc_trade_msg` (in `net/xrr_rpc_*.cpp`).
4. **A residual switch** for the rest.

Sub-batches such as `NPC_EDGE_BATCH` dispatch their inner types through their own switch. CLAUDE.md's "the
`dispatch_one` switch case" means "a case in this chain".

## The message table

CLAUDE.md "Message protocol" covers the model: one row per slot in `net/xrr_msg_table.h`, no wire value,
the order hashed into HELLO, HELLO pinned to row 0. The mechanics behind it:

- A row is `XRR_MSG(name, jf, short_name)`: the enum name, the join-flow flag, the RPC-stats name. The macro
  is fixed-arity, because the project does not set `/Zc:preprocessor` and MSVC's traditional preprocessor
  mishandles variadics.
- The file has no include guard. Each expansion site defines and undefines `XRR_MSG`: the enum in
  `net/xrr_net_rpc.h`; the short-name list (`k_all_shorts`), the hash (`xrr_msg_table_hash`), the name
  lookup (`xrr_msg_type_name`) and the join-flow table in `net/xrr_net_rpc.cpp`. An `__INTELLISENSE__` stub
  keeps the standalone parse quiet.
- `static_assert`s in `net/xrr_net_rpc.cpp`: the row count is at least 100 (an empty or partial expansion
  fails the build), short names are unique, and `HELLO` is 0.
- The fingerprint (`xrr_msg_table_fingerprint`) is FNV-1a over the row **names** in order. `xrr_send_hello`
  sends it after the config fingerprint; `xrr_on_hello_received` rejects a mismatch with
  `ui_xrr_version_mismatch`, since to the player a table skew is a version skew. The `jf` flags and short
  names are not hashed ([Known gaps](#known-gaps)).
- RPC stats are an array of 256 entries indexed by the raw type byte (`by_type`), so nothing needs the enum
  dense.

## Reflexive-broadcast guards

"Don't echo what you are applying from the wire." Each guard is a file static in the module that owns the
message, read through a function:

- **Info portions.** `InfoPortionApplyScope` sets `s_applying_remote_info_portion`, read by
  `xrr_applying_remote_info_portion()` (`net/xrr_rpc_join.{h,cpp}`).
- **Achievements.** `AchievementApplyScope` sets `s_applying_remote_achievement`, read by
  `XrrAchievementSync::applying_remote()` (`sync/xrr_achievement_sync.{h,cpp}`).
- Lua reads both through `XrrPda():IsApplyingRemoteInfo()` / `IsApplyingRemoteAchievement()`.
- **News.** `XrrNewsBroadcastSuppress` and `XrrNewsBroadcastShare` (`net/xrr_rpc_world.{h,cpp}`) are
  **depth counts**, not bools, because they wrap arbitrary re-entrant Lua: a bool's inner scope would
  re-enable broadcast under a live outer one. Lua enters them only through `xrr_without_news_broadcast(fn,
  …)` / `xrr_with_news_broadcast(fn, …)` (`lua_news_scope`, `net/xrr_net_script.cpp`). Which news crosses
  is [quest_task_sync.md](quest_task_sync.md)'s subject.

Two rules hold for the news scopes:

- **`lua_error` is raised outside the scope block** (commented in `lua_news_scope`). x64 LuaJIT unwinds a
  Lua error as a foreign SEH exception, and under `/EH-` MSVC runs no destructor, so an error raised inside
  would pin news off for the whole process.
- **The message handler is a print-only traceback (`news_scope_traceback`), not
  `CScriptEngine::lua_pcall_failed`.** That function `Debug.fatal`s in builds without `XRAY_EXCEPTIONS`
  (`xrServerEntities/script_engine.cpp`) and would turn an error an outer `pcall` catches into a crash.

## Item and container modules

Which file owns what; the mechanisms are in [item_sync.md](item_sync.md) and
[world_sync_objects.md](world_sync_objects.md). The split is by side and concern: shared vocabulary, host
emit, peer apply, join.

| File | Owns |
|---|---|
| `sync/xrr_item_facts.{h,cpp}` | The shared vocabulary of the fact channel (`ITEM_SPAWN` / `MOVE` / `REMOVE` / `STATE`). Includes the one parent classifier both ends ask (`xrr_classify_holder`, `XrrHolder`), the live-container classifier `xrr_container_kind`, `XrrItemPlacement`, the frame-clocked queue shape (`XrrDeferred` + `xrr_drain_deferred`: waits a frame, retried per tick, dropped loudly at its deadline), the log budget `xrr_log_budget`, and the one clear `xrr_item_facts_clear` (host + peer + `xrr_intent_clear_all_inflight`, run from both the level and the session path) |
| `sync/xrr_item_facts_host.{h,cpp}` | The host's emit side: every entry point is a no-op off-host, outside a session or with no world (`host_session()`). The suppression ledger, channel membership (`xrr_item_rides_world_channel`), the engine seams (`xrr_on_world_item_*`, `xrr_on_item_created_in_parent`, …), the one `ITEM_SPAWN` writer, `ITEM_STATE` broadcast, eager box loot, `xrr_item_facts_host_tick` |
| `sync/xrr_item_facts_peer.{h,cpp}` | The peer's apply side: the fact handlers, parent resolution, ground copies, parented spawns and their park queue, placement fixups. A copy that cannot take a fact is kept, not replaced; ids are the host's on both machines |
| `sync/xrr_item_join.{h,cpp}` | Player inventories only (`xrr_send_join_player_items`); everything else reaches a joiner as rows (`sync/xrr_world_rows.*`) and, mid-session, as creation rows (`sync/xrr_creation_rows.*`) |
| `sync/xrr_possession.*` | The parent-transfer verbs (`xrr_transfer_item` on the host, `xrr_move_item` on the peer) |
| `sync/xrr_item_snapshot.*` | `XrrItemSnapshot`, `xrr_spawn_item_with_snapshot` |
| `sync/xrr_item_se_data.*` | Per-item Lua state that travels with an item |
| `sync/xrr_entity_release.*` | Online-safe teardown: `xrr_release_entity`, `xrr_destroy_client_object` (Lua keeps the name `xrr_force_destroy_object`, bound to a gated wrapper) |
| `sync/xrr_container_sync.{h,cpp}` | The open channel, peer request to host answer: `CONTAINER_OPEN` → `CONTAINER_READY` (flags, money, trade config; items never ride it). Host `xrr_send_container_ready` with the deferred box and trader replies, peer `xrr_receive_container_ready`, UI refresh, synced-container TTL, the open-partner refresh, the deferred item-props queue |
| `sync/xrr_container_intent.{h,cpp}` | Every container `ITEM_INTENT` op (its inbound switch, `xrr_handle_container_intent`, is in `net/xrr_rpc_npc_trade.cpp`). Peer: the in-transfer suppression map, routing seams (`xrr_route_transfer_item`, `xrr_route_ground_pickup`, `xrr_route_weapon_unload`), per-frame take batching (a Take-All is one message per container), the put notify, detach / mutate / unload / disassemble. Host: `xrr_held_item_by_id` + `XrrItemResolve` (shared with `sync/xrr_trade_sync.cpp`), the take / put apply and the host halves |
| `net/xrr_item_intent_send.{h,cpp}` | The `ITEM_INTENT` send half for the actor's own items |

Shape rules that keep this split from collapsing back into one file:

- **Two kind vocabularies, never merged.** `XrrSnapKind` (`Box`, `Corpse`, `Npc`,
  `sync/xrr_container_sync.h`) is the open / ready kind byte; `XrrIntentContKind` (`XRR_CONT_BOX`,
  `_CORPSE`, `_GROUND`, `_NONE`, in `net/xrr_net_rpc.h`) is the intent's. Value 2 means a different thing in
  each, and no code converts one into the other; the deferred box send stores a plain 0 / 1 and re-types it
  as `XrrSnapKind` in `xrr_tick_deferred_box_send`.
- **`xrr_container_kind` is not `xrr_classify_holder`.** The holder classifier answers Player for a peer
  avatar before liveness; the container classifier answers Corpse for a dead one, which is what lets a peer
  loot a dead peer.
- **`sync/xrr_item_facts.h` does not include `net/xrr_net_rpc.h`**, which would pull the Steam headers in
  through `xrr_transport.h`. It forward-declares `XrrIntentContKind` with its fixed underlying type. The
  classifier sits there rather than in the intent header so that facts-host and the intent TU need not
  include each other.
- **The container deferrals stay millisecond-clocked**, per queue, rather than moving onto the
  frame-clocked `xrr_drain_deferred`. Changing the clock would change timing by frame rate inside a join
  window.
- **Two suppression ledgers with the same 2 s TTL**: the intent's in-transfer map and the facts-host
  sender exclusion. They answer different questions, so both stay. The intent map expires on its own tick
  (`xrr_tick_container_suppression`), because `xrr_tick_intent_takes` returns on an empty batch.
- **A bridge function and a same-named implementation never share a TU** ([CLAUDE.md](../../CLAUDE.md)).
  That is why the id-taking teardown is `xrr_destroy_client_object`: the bridge already declares
  `xrr_force_destroy_object(CObject*, const Fvector&)`.

## Decisions that stand

**No layered architecture.** No interfaces with one implementation, no DI container, no service or
repository layer, no `INetManager`, no sender class or grown send interface.
- Each such interface would have exactly one implementation.
- Virtual dispatch would sit on per-tick paths: the NPC bulk runs per NPC per frame.
- It fights an engine that is C with classes, which xrRazom has to align with.
- The one send interface that existed (`XrrSendChannel`) got no uptake and was deleted rather than grown.
- What does port from those patterns is lifecycle-scoped ownership, explicit dependencies and an
  executable seam, and the code takes those instead.

**The bridge stays flat.** One header of free functions is the only boundary the engine sees. Never wrap
it in objects.

**The dispatch switches stay.** A tag-to-handler switch compiles to a jump table; a registration map would
add indirection on the inbound path. The protocol is not in one place: it is spread over the pre-gates,
the per-domain dispatchers and a residual switch, so don't claim otherwise.

**Free functions grouped per domain; `sync/` split by domain.** Split by who owns the state, never by
architectural layer. Measure a split by whether its state and logic can be named and whether it makes a
defect class impossible, not by line or method count.

**A filing rule, not a relocation, stops the class regrowing.** What grew on `XrrNetManager` was stateless
senders, and no one-off move fixes a growth rate. The rule (CLAUDE.md, "Adding a message", step 2) did:
writers live beside the reader TU. Adding a public accessor so a sender can leave does not count as a
private-state reason.

**A complete domain gets a file; orphan fields do not.** A new module is right when its logic, its
serializer, its wire pair and its state travel together; `sync/xrr_teleport_sync.*` is the example. A file
that only re-parks a field whose logic lives elsewhere is not.

**State splits by role.** Every lifecycle latch is host-only or peer-only, so `XrrHostTransition` and
`XrrWorldEntry` each own one role with one `reset()`. Join and level change are one cluster (a transition
is a re-join, and both write the same latches), so they were not split from each other. A disconnect is
cross-cutting by nature and stays on the manager (`drain_pending_disconnects`).

**`update()` and `end_session()` are a cross-cut, not a responsibility.** By construction they touch most
state, and extracting them would mean extracting everything. Their steps are named instead, and the
teardown order is stated where it matters.

**`end_session` is idempotent by a derived predicate, not a latch.** A repeat call would otherwise run
peer-only branches with `m_is_host` already false and fire `OnSessionEnd` twice.

**The singleton stays.** Passing `XrrNetManager* mgr` into a writer is a filing and explicitness choice,
not decoupling.

**Lua facades split by domain owner, never renamed.** `XrrNet()` keeps session, connection and config;
anything else goes to the facade of the module that owns it (`XrrMcm()`, `XrrPda()`, `XrrPlayers()`). A
renamed catch-all would refill the way `XrrNet()` did.

**Hand out owned objects; never re-export them member by member** (`mgr->pending_join().x()`, not
`pending_join_x()`). A run of forwards on the class is the sign of an unextracted unit. Fix it by
extracting the unit, never by reordering access blocks to look tidy. To decide whether a member can leave,
read its body: a member can leave only if every field it names has a public accessor. Also check its bare
calls. A bare call to another member that still compiles because a same-named free function is visible
silently runs a different function.

**Routing refusals.**
- Don't collapse `send_rpc_all` into `send_rpc_all_except(Invalid)`: every common call site would then
  spell out the invalid handle.
- Don't merge the `send_to_host_*` pair into one with a bool.
- Don't factor the shared prefix of the `LOAD_LEVEL` / `SHOW_START` writers: that would couple two
  independent wire formats.
- The relays reach joining peers on purpose: a mid-join peer still needs a relayed packet. Filtering them
  would be a behaviour change, not a dedup.

**`on_host_level_change` keeps its raw `m_game_loaded = false`.** A narrow setter would be a third spelling
of `set_game_loaded(false)`. Splitting `set_game_loaded`, the hinge between world entry, host transition and
broadcasts, was refused as standalone work.

**Slot numbers are not kept stable.** With no value column and the fingerprint in HELLO (CLAUDE.md), a
stable-numbers policy and retired-slot placeholders buy nothing; don't reintroduce them.

**Migrations are hard cut-overs.** A migration is one gated stage per commit, each deleting what it
replaces, and never two models behind a runtime flag. The possession rewrite is the example. It replaced
four destroy-and-re-mint channels with one parent transfer of the host's item, in stages, and each stage
retired the machinery it superseded.
- A session flag would have doubled every possession seam: drop, pickup, container take and put, trade,
  death loot, PeerDb restore, avatar materialise and the `flCanSave` toggles.
- Both readers would have stayed on the wire.
- Host and peer would have had to agree on the flag, and bugs would hide in how the two models interact.
- The rollback unit is `git revert`. No legacy toggle exists in `core/xrr_settings.h` or
  `console_commands.cpp`.

**A move is behaviour-neutral.** A migration commit changes no wire and no Lua surface, and carries no fix
along: a migration that is also a fix is neither. Review it as a diff under a stated transform. Where a moved
sender has to replace private access with a public route, check that the route gates the same way:
`send_rpc_all` adds an `is_ready` filter that a raw per-peer loop does not. Gate a commit that moves state
with a second world entry, because a slip in reset code stays silent until re-entry.

## Known gaps

**Filing-rule residue.**
- **Senders on `XrrNetManager` with no private-state reason:**
  - `rpc_sleep_request` and `rpc_sleep_begin`;
  - `send_peer_quicksave_request`, `send_peer_load_last_save_request` and `broadcast_game_saved`;
  - `send_client_ready` (in `net/xrr_net_send_level.cpp`);
  - `send_peer_goodwill`. Every input it reads has a public accessor, and its only caller is
    `sync/xrr_relation_sync.cpp`, which already holds the reader.

  They are owed a move to their domain modules.
- **The save/load bridge entry points live in `mirror/xrr_mirror_registry.cpp`**, not a save or session
  module: `xrr_broadcast_game_saved`, `xrr_send_peer_quicksave_request`,
  `xrr_send_peer_load_last_save_request`, `xrr_on_host_save_load`, `xrr_on_alife_save`.
- **A few `XrrNet()` binds are not session or connection:** `PackI18nText` / `UnpackI18nText`,
  `ResyncDifficulty`, `SetClientCreateGate`, `PendingJoinFaction`, `HostEcoTier` (`net/xrr_net_script.cpp`).
- **Units still on the class:**
  - the three broadcasters plus the actor-shot accumulator;
  - the scheduler peer-view cache (`PeerView`, `refresh_sched_peer_views`), read only by
    `mirror/xrr_mirror_registry.cpp`;
  - `set_pending_join_steam64` forwarded from `m_link`.
- `OnlineBulkAccumulator` holds a back-reference to the manager (`m_online_bulk{ *this }`,
  `sync/xrr_online_bulk.h`).
- `xrr_player_sync_state()` returns a mutable reference: the write surface moved off the class but was not
  narrowed.

**Lifecycle untidiness.** Nothing here is a live defect; each is a review hazard.
- **Reset seams have no stated rule.** The seams: the `end_session` steps and tail,
  `clear_level_sync_state`, `reset_level_state`, `on_level_objects_removed`, `set_game_loaded(false)`, and
  the role objects' `reset` / `reset_for_level`. Many modules are reset from both
  `clear_level_sync_state` and `reset_session_modules`. One object is reset under two names: direct
  `phys_broadcast().reset()` vs `xrr_physics_sync_reset`, which also resets telekinesis.
  `xrr_world_objects_clear` and `xrr_world_objects_reset_maps` have identical bodies
  (`sync/xrr_world_objects.cpp`).
- **Several predicates mean "the peer is in the world":** `is_join_complete` (true solo and on the host),
  `world_sync_ready`,
  `XrrWorldEntry`'s `pending_world_sync` / `join_bulk_received` / `boot_in_flight`, `m_game_loaded`,
  `XrrPlayerManager::is_ready`, `has_character`. A new `game_live` step must also test
  `xrr_world_entry().pending_world_sync()`, or it runs behind the load screen.
- **"Not handleable yet" has three owners with three replay rules:** the dispatcher (queue, join-flow
  resplice, boot cut), `XrrWorldEntry` (deferred `LOAD_LEVEL`, newest wins; the actor-state hold) and
  `XrrHostTransition` (deferred `CLIENT_READY`).
- **Ordering constraints are held by comment and position, none asserted.** Examples: `flush_edges` before
  `flush_npc_shots` in `flush_host_npc_edges`, the close reason before the session-lost store in `XrrLink`,
  and the `end_session` step order.
- **Long multi-job bodies:**
  - `handle_load_level` and `handle_client_ready` (`net/xrr_rpc_join.cpp`);
  - `xrr_level_on_host_save_load` (`net/xrr_net_level_change.cpp`);
  - `set_game_loaded(bool)`, which is still two procedures under one name.
- **The peer's world-entry phases are independent bools in `XrrWorldEntry`**, not one explicit state
  (idle, rejoin queued, booting, holding, live). One explicit state is a possible future improvement, to be
  made only if it proves to help.
- **Dummy identity is four containers for one number** in `XrrPlayerDummyRegistry` (host ids, client ids,
  netid → host, netid → client), kept apart because the host reads one side and the peer the other. "Who
  is connected" is `peers()` on the host (host-populated only) and `XrrLink::is_peer_connected` on a peer,
  joined in `has_active_peers`.
- **`XrrRpcDispatcher::m_mutex` looks vestigial.** `enqueue` is called only from `pull_inbound_messages`
  and the only `queue_size()` caller is a log line in `XrrNetManager::set_game_loaded`, both on the main
  thread.
- **The deferred item-props queue is never cleared.** `s_pending_props` (`sync/xrr_container_sync.cpp`) is
  cleared by neither `xrr_clear_synced_containers` nor `xrr_item_facts_clear`, so an entry can outlive a
  session by up to its 120 s deadline. Two drops guard the apply: a missing CSE and a section mismatch
  (`xrr_tick_pending_item_props`).
- `mirrors()` is a public mutable sub-object. `xrr_physics_sync_reset` and `xrr_corpse_sync_reset` reach
  through the singleton to reset objects the manager owns.

**Protocol and streams.**
- **No writer ↔ reader symmetry audit has been run.** Nobody has checked every domain writer against its
  reader in `net/xrr_rpc_*.cpp` / `net/xrr_net_rpc.cpp`, or built the `AiStateMask` bit × field-width table.
  Only spot checks exist.
- **Some unreliable streams carry no sequence check.** The NPC bulk (by `server_tick`, `last_tick` in
  `mirror/xrr_mirror_apply.cpp`), `PHYS_STATE_BULK` (`sync/xrr_physics_sync.cpp`) and `CORPSE_POSE`
  (`sync/xrr_corpse_sync.cpp`) drop reordered packets. `PLAYER_STATE`, `VEHICLE_STATE` (a queue-age drop
  only), `HELI_STATE` (receive-time stamps), `ARTIFACT_POS` and `MOUNTED_GUN_STATE` do not, so a late packet
  can overwrite newer state, or land on the successor of a recycled id. Stale state of this kind has been
  seen in play.
- **The table fingerprint hashes row names only.** Two builds that differ only in a row's `jf` flag pass
  HELLO, and that message then drains on different sides of the first-update gate.
- **The NPC bulk's amortisation cap stretches emit intervals under load.** `XRR_AMORT_CAP`
  (`ai/xrr_ai_broadcast.h`) round-robins NPC emits, so with many NPCs each one's interval grows. Watched, not
  fixed.
- `xrr_player_sync_send_full` (`player/xrr_player_sync.cpp`) hand-rolls its host → peer reliable send (a peer
  loop and a raw `SendMessageToConnection`) instead of `send_rpc_to`, so those sends are missing from the
  RPC-out stats.

**Peer-side world logic is muted by enumeration.** Stalker planners never run on a peer, but binder-driven
Lua that authors world state still does. `xrr_patch_client.script` mutes it row by row, so a mod's new
world-authoring Lua runs on the peer until it gets a row, or until the C++ create gate
(`xrr_client_alife_create_blocked`, `mirror/xrr_mirror_registry.cpp`) refuses its spawn.

**Dead code.** `XrrHostTransition::save_load_notify_pending` has no caller.

**Later investigation: a C++ test seam.** There is no executable C++ test. Tests today are the in-game
Lua harness (`test.ps1`, `tools/xrr_test/`). A unit-test exe was sketched but never built: it would test
`XrrWriter` / `XrrReader`, `xrr_str_to_u64`, the pstor key and patch math and the NPC delta encoder. The
recipe:
- Compile the tested `.cpp` into the harness; never link `xrRazom.lib`, or a green run could be testing
  stale code.
- Link the prebuilt `xrCore.lib` with `/LTCG`, and stub the few symbols xrCore needs from upward modules.
- Assert on return values, never on `VERIFY`.
- Testing the delta encoder needs `AiStateMask` moved out of `net/xrr_net_rpc.h`, whose includes pull in
  the Steam SDK.
