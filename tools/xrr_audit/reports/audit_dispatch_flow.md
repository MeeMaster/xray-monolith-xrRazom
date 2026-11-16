# Audit: inbound and outbound message paths (as built), tree at `bee90da32` (develop-mt)

Read-only audit. All paths are under `src/xrGame/xrRazom/` unless they are given in full. The analysis scripts are kept outside the repository: `audit.py` (handler map and body scan), `deep.py` (call-graph walk to depth 2 and 3), `encl.py` (call site to enclosing function), `out.py` (outbound call sites). Their outputs are `handlers.json`, `deep2.json`, `deep3.json`, `sites.json` and `multi.txt`; only `multi.txt` is kept, in `tools/xrr_audit/dispatch/`. The scripts strip comments and string literals before matching, and find bodies by brace matching.

---

## Part 1: the inbound path

### 1a. From the socket to the handler

There is **no poll-thread producer of messages.** The poll thread (`XrrLink::poll_loop`, `net/xrr_link.cpp`) does three things only:
- it calls `RunCallbacks()`;
- it sends HELLO itself (`xrr_send_hello`) when `on_connection_changed` parks a freshly connected outbound conn in `m_pending_hello_conn`;
- it parks connection events in handoff fields: `m_pending_accepts` and `m_pending_disconnects` (under `m_handoff_mutex`), and the atomics `m_pending_hello_conn`, `m_pending_lost_conn`, `m_pending_session_lost` and `m_pending_client_connected`.

The main thread reads the sockets itself.

| # | Stage (function, file) | What it can do to a message | Condition |
|---|---|---|---|
| 0 | `XrrNetManager::update` (`net/xrr_net_manager.cpp`) | runs once per `Device.dwFrame`, from every `CActor::UpdateCL` | `m_last_update_frame == Device.dwFrame` → return |
| 0' | `service_session_lifecycle` | **abandons the tick**: no pull and no dispatch this frame | `m_pending_session_reset` → `end_session()`, which runs `m_rpc.flush()` and clears `m_queue`, `m_deferred` and `m_join_flow_pending`; or `take_session_lost` → `end_session()` |
| 1 | `pull_inbound_messages` | host poll group: a **HELLO** is handled **inline** (`xrr_on_hello_received`) and never queued. Peer connection: **HELLO_MODS_DIFF** is handled inline (`xrr_peer_msg_handled_inline`). Everything else goes to `enqueue`. Zero-size messages are dropped on the host side. The peer side drains in loops of 64 until fewer than 64 arrive; the host side pulls a single batch of 64 per call | the type byte |
| 2 | `XrrRpcDispatcher::enqueue` (`net/xrr_net_rpc.cpp`) | stamps `seq = ++m_next_seq` and `recv_ms` (the transport receive time, `transport_recv_ms`), and appends to `m_queue`. It sets `m_join_flow_pending` when `k_join_flow[type]` (`jf=1`) | under `m_mutex` |
| 3 | `dispatch_pending_join` (called from `update()` every tick before the `game_live` gate, from `pump_join_flow`, and from the boot hold) | swaps the whole `m_queue` out, then for each message in order: **drop** if `is_dropped_by_watermark`; **dispatch now** if `jf=1` and not `keeps_wire_order(sender)`; otherwise **keep**. After a dispatch that moved a watermark onto its own seq (`s_drop_all_seq == msg.seq` or `s_drop_nonworld_seq == msg.seq`), the kept list is re-filtered by the watermark. Then the **resplice**: the kept messages go back **in front of** whatever arrived meanwhile. `m_deferred` is not touched. There is no budget | runs only when `m_join_flow_pending`; `keeps_wire_order` is host-only, for a sender whose netid `discards_reports` |
| 4 | gate in `update()` | `dispatch_pending` runs only when `game_live = m_game_loaded && g_pGameLevel`. Before it in the same tick: `check_coop_boot_landing`, `replay_deferred_client_ready`, `replay_deferred_load_level`, then `game_live` is recomputed | not live → non-jf messages stay in `m_queue` |
| 5 | `dispatch_pending` | see the step list below | per frame |
| 6 | `dispatch_one` | sets `s_cur_recv_ms` and `s_cur_seq`, builds the reader past the type byte, calls `dispatch_typed`, logs "Malformed" when `!rd.good()` afterwards | `raw.empty()` → return |
| 7 | `dispatch_typed` | the pre-gates (1c), then the `ITEM_INTENT` op switch, then six domain dispatchers in a chain, then a residual switch. Unknown types log "Unhandled" | |
| 8 | domain dispatcher → handler | see Part 2 | |

`dispatch_pending` step by step (`net/xrr_net_rpc.cpp`):
1. Swap `m_queue` out (this frame's arrivals only). **Drop** the messages under the watermark. If the watermarks moved since the last filter (`s_filtered_all` / `s_filtered_nonworld`), also `remove_if` the watermark-dropped messages from `m_deferred`. Log the drops by type.
2. Coalesce **PLAYER_STATE**: newest per avatar netid, read from the payload head (`ps_head`), compared as an `s16` sequence difference. Only this frame's `msgs` are considered.
3. Thin **ALIFE_NPC_STATE_BULK** to the newest `XRR_AI_BULK_KEEP = 4` per sender connection, counted across `m_deferred` and `msgs`, oldest dropped first (`data.clear()`).
4. **Reorder:** dispatch PLAYER_STATE now, newest per avatar plus every one with `mask & AI_WEAPON_STATE`, *ahead of the older `m_deferred` backlog*. The rest are dropped. PLAYER_STATE is never deferred.
5. **Reorder:** every JOIN_PRE_COMPLETE in `msgs` is dispatched now, budget-exempt, also ahead of the backlog.
6. Budget `DISPATCH_BUDGET_MS = 4` on `GetTickCount()`, checked between messages. First the `m_deferred` backlog in order: each payload is swapped into a local before dispatch, and `size()` is re-read each iteration because a handler may reach `flush`/`purge_type`. Then this frame's `msgs`.
7. When the budget runs out inside the backlog, the rest of the backlog plus all of `msgs` are compacted into the new `m_deferred`. When it runs out inside `msgs`, the rest of `msgs` goes into `m_deferred` after the backlog was cleared. **Defer** = carried to the next frame, order kept.

`m_deferred` is touched without `m_mutex` in `dispatch_pending`, but under it in `flush`, `purge_type`, `peek_boot_message`, `take_boot_cut` and `queue_size`.

### 1b. Every "not handleable yet" mechanism

| Mechanism | Owner | Holds | Hold condition | Release / replay | Drop rule | Ordering |
|---|---|---|---|---|---|---|
| `m_deferred` | `XrrRpcDispatcher` (`net/xrr_net_rpc.h`) | budget leftovers | 4 ms budget spent | next `dispatch_pending`, ahead of new arrivals | watermark (re-filtered when it moves); AI_BULK thinning; `purge_type`; `flush` | wire order within the backlog, but this frame's PLAYER_STATE and JOIN_PRE_COMPLETE overtake it |
| `m_queue` at the menu or in a load | `XrrRpcDispatcher` | every non-jf message, plus jf messages kept by `keeps_wire_order` | `!game_live` | `dispatch_pending` once live | watermark; `flush` | resplice keeps wire order relative to later arrivals |
| Watermark: `s_drop_all_seq` / `s_drop_nonworld_seq` (statics, `net/xrr_net_rpc.cpp`) | dispatcher statics, moved by `xrr_msg_queue_drop_preceding(keep_world)` | (a filter, not a store) | set to `s_cur_seq` by `handle_load_level`: `false` on the fresh-rejoin branch, `true` on the ChangeLevel branch (`net/xrr_rpc_join.cpp`); `requeue_superseded_boot` sets it to the seq of the first queued LOAD_LEVEL − 1 | never reset; seqs are monotonic | `seq != 0 && seq <= drop_all`, or `seq <= drop_nonworld` and the type is not `is_world_family` (14 types: ITEM_SPAWN/MOVE/REMOVE/STATE, STATIC_RELEASED, WORLD_OBJECT_SPAWN/REMOVE, CONTAINER_READY, DESTROYABLE_DESTROY, EXPLOSIVE_EXPLODE, LOGIC_SECTION, WORLD_FIXTURE, VEHICLE_DAMAGE, ANOMALY_ZONES_SYNC) | seq 0 (synthesised and replayed dispatches) is never dropped |
| Boot cut (`take_boot_cut`) | dispatcher, driven by `XrrNetManager::poll_boot_message` ← `xrr_await_world_cut` (`net/xrr_net_level_change.cpp`) | (consumes) | the peer's build is awaiting WORLD_CREATE | removes every WORLD_ROWS from `m_deferred`, then `m_queue`, up to the first WORLD_CREATE, LOAD_LEVEL or SESSION_RESET, and feeds them straight to `xrr::worldrows::peer_handle` without `dispatch_one`, so no pre-gate runs | skips watermark-dropped messages | queue order; stops at the boundary |
| `peek_boot_message` | dispatcher | (read-only) | as above | returns the first WORLD_CREATE, LOAD_LEVEL or SESSION_RESET; the caller acts on it (stashes the lease and clock, or aborts as superseded) | watermark | `m_deferred` first, then `m_queue` |
| `requeue_superseded_boot` | dispatcher, called from `boot_abort_superseded` | — | a build overtaken by a newer LOAD_LEVEL | pushes the newest held LOAD_LEVEL and what followed it back to the *front* of `m_queue`, sets the drop-all watermark below the first queued LOAD_LEVEL, sets `m_join_flow_pending` | the older held entries are dropped | front-inserted in order |
| `purge_type(PEER_LEVEL_REQUEST)` | dispatcher, from `XrrNetManager::set_game_loaded(true)` | — | `xrr_host_transition().on_level_live()` is true (a transition went live) | — | every queued and deferred PEER_LEVEL_REQUEST | — |
| Deferred LOAD_LEVEL (`XrrWorldEntry::m_deferred_load_level`, `net/xrr_world_entry.h`) | `XrrWorldEntry` | raw + sender + seq | peer, `boot_in_flight()`, and the type is LOAD_LEVEL, or WORLD_CREATE/WORLD_ROWS when a LOAD_LEVEL is already held. Also an actor-state message while a LOAD_LEVEL is held | `replay_deferred_load_level` once `game_live`: only the **newest** LOAD_LEVEL and what follows it, via `dispatch_one(..., 0, seq)`. `boot_abort_superseded` hands the same slice to `requeue_superseded_boot` | the entries before the newest LOAD_LEVEL; `reset()` | arrival order |
| Held actor-state group (`m_held_actor_state`) | `XrrWorldEntry` | JOIN_INFO_PORTIONS, INFO_PORTION_DISABLE, JOIN_ACTOR_PSTOR, PEER_PSTOR (all sub-actions), JOIN_TASK_BULK, JOIN_PRE_COMPLETE (`is_actor_state_msg`) | peer, `!(is_game_loaded() && g_pGameLevel)` | `set_game_loaded(true)` → `take_held_actor_state` → `dispatch_one(LL, ..., recv_ms)` with **seq 0** | `drop_held_actor_state` from `handle_load_level` ("LOAD_LEVEL") and `boot_abort_superseded`; `reset()` | arrival order. PEER_PSTOR `SNAPSHOT_END` clears `m_await_group` |
| Deferred CLIENT_READY (`XrrHostTransition::m_deferred_client_ready`, `net/xrr_host_transition.h`) | `XrrHostTransition` | raw + sender | host, `host_broadcast_settling()` (750 ms `XRR_TRANSITION_SETTLE_MS` after a transition goes live) or `!xrr_item_mdata_ready()` | `replay_deferred_client_ready` when neither holds | `drop_conn(conn)` on disconnect; at replay, a sender with `netid_by_conn == 0` | arrival order. Replayed with seq 0 and recv 0, and **the pre-gates run again** |
| Report discard (`XrrPlayerManager::m_report_discard`) | `XrrPlayerManager` (`player/xrr_player_manager.cpp`) | (a counter) | `begin_report_discard` per peer in `xrr_level_on_host_save_load` | `client_ready_passes_discard` ends it on a CLIENT_READY for the loaded level; also `handle_client_ready` and `remove_peer` | `xrr_peer_data_for_conn` returns null and counts a drop for PEER_PROGRESS, PEER_STATS, PEER_CONDITION, PEER_VAR, PEER_DISGUISE, PEER_FACTION_CHANGE, PEER_DISGUISE_INPUT, PEER_PSTOR delta and peer m_data | `keeps_wire_order` keeps that peer's jf messages (PEER_PSTOR) out of the join pump, so they stay in order behind its CLIENT_READY |
| Boot hold / await cut (`xrr_boot_hold`, `xrr_await_world_cut`) | `XrrWorldEntry` flags `m_await_bundle` / `m_await_group` | (state) | `arm_await_bundle` in `handle_load_level` | WORLD_CREATE → `clear_await_bundle`; SNAPSHOT_END held → `clear_await_group`; the hold pulls with `pump_join_flow` (the loading pump never ticks `update()`) | `await_bundle_expired` → session reset; `boot_abort*` | — |
| Save-load WORLD_CREATE notify (`m_save_load_notify`) | `XrrHostTransition` (outbound) | a per-peer record | between the DETACH LOAD_LEVEL and the alife-load seam | `xrr_level_flush_save_load_notify` from `xrr_on_alife_load` (`mirror/xrr_mirror_registry.cpp`) | `clear_save_load_notify` | — |
| Per-handler queues (not audited one by one) | e.g. `dummies().defer_player_equipped`, mirror spawn queues, `creationrows::peer_parked` | | | | | |

### 1c. Pre-gates at the top of `dispatch_typed`, in order

1. `if (type == XrrMsgType::HELLO) return;`
2. Actor-state hold: `if (mgr && !mgr->is_host() && !(mgr->is_game_loaded() && g_pGameLevel) && is_actor_state_msg(type))`. Inside it: `if (has_deferred_load_level()) defer_load_level(sender, raw, s_cur_seq)`; otherwise `hold_actor_state(sender, raw)`, and `SNAPSHOT_END` → `clear_await_group()`.
3. Boot in flight: `if (LOAD_LEVEL || WORLD_CREATE || WORLD_ROWS)` and `!is_host() && boot_in_flight() && (type == LOAD_LEVEL || has_deferred_load_level())` → `defer_load_level(sender, raw, s_cur_seq); return;`
4. CLIENT_READY: `if (!client_ready_passes_discard(rd, sender)) return;` (it takes a copy of the reader). Then `host_broadcast_settling()` → "post-transition settle", or `is_host() && !xrr_item_mdata_ready()` → "m_data prime pending" → `defer_client_ready(sender, raw); return;`
5. ITEM_INTENT: `const u8 op = rd.r_u8();` then a switch over 14 ops to 5 handlers; an unknown op logs.
6. The chain: `xrr_dispatch_join_msg`, `_alife_msg`, `_player_sync_msg`, `_world_msg`, `_pda_msg`, `_npc_trade_msg`, then the residual switch.

`NPC_EDGE_BATCH` (`xrr_handle_npc_edge_batch`) dispatches its three inner types through a private switch. They skip `dispatch_one`, so `s_cur_seq` stays the batch's and no pre-gate runs.

### 1d. Diagrams

```mermaid
flowchart TD
  subgraph PT[GNS poll thread: XrrLink::poll_loop]
    RC[RunCallbacks] --> OCC[on_connection_changed]
    OCC -->|accept / disconnect / lost / hello conn| HO[(handoff: m_pending_* + m_handoff_mutex)]
    OCC -.->|outbound connected| HELLOS[xrr_send_hello]
  end
  subgraph MT[main thread]
    UPD[XrrNetManager::update<br/>once per dwFrame] --> SSL{service_session_lifecycle}
    HO --> SSL
    SSL -->|reset / session lost: end_session, m_rpc.flush| ABANDON[tick abandoned]
    SSL --> PULL[pull_inbound_messages]
    PUMP[pump_join_flow<br/>xrr_boot_hold] --> PULL
    AWAIT[poll_boot_message<br/>xrr_await_world_cut] --> PULL
    PULL -->|host: HELLO| HELLO[xrr_on_hello_received inline]
    PULL -->|peer: HELLO_MODS_DIFF| MD[xrr_on_mods_diff_received inline]
    PULL --> ENQ[enqueue: seq++, recv_ms, jf flag]
    ENQ --> Q[(m_queue)]
    AWAIT --> CUT[take_boot_cut: WORLD_ROWS up to boundary] --> WR[worldrows::peer_handle direct]
    AWAIT --> PEEK[peek_boot_message]
    Q --> DPJ[dispatch_pending_join<br/>if m_join_flow_pending]
    DPJ -->|watermark| DROP1[drop]
    DPJ -->|jf=1 and not keeps_wire_order| D1[dispatch_one]
    DPJ -->|other| RESPLICE[kept msgs back in FRONT of m_queue]
    UPD --> LIVE{game_live?}
    LIVE -->|yes| RDC[replay_deferred_client_ready] --> RDL[replay_deferred_load_level] --> DP[dispatch_pending]
    Q --> DP
    DEF[(m_deferred)] --> DP
    DP -->|watermark| DROP2[drop]
    DP -->|PLAYER_STATE newest/avatar + WEAPON_STATE| D1
    DP -->|AI_BULK beyond 4/sender| DROP3[drop]
    DP -->|JOIN_PRE_COMPLETE| D1
    DP -->|backlog then arrivals until 4 ms| D1
    DP -->|over budget| DEF
    D1 --> DT{dispatch_typed pre-gates}
    DT -->|HELLO| X[return]
    DT -->|peer, not loaded, actor-state type| HAS{LOAD_LEVEL held?}
    HAS -->|yes| DLL[(m_deferred_load_level)]
    HAS -->|no| HAS2[(m_held_actor_state)]
    DT -->|peer, boot in flight, LOAD_LEVEL / held-behind WORLD_CREATE, ROWS| DLL
    DT -->|CLIENT_READY discard mismatch| DROP4[drop]
    DT -->|CLIENT_READY settling / mdata| DCR[(m_deferred_client_ready)]
    DT --> II[ITEM_INTENT op switch] --> H[handler]
    DT --> CH[join → alife → player_sync → world → pda → npc_trade → residual] --> H
    HAS2 -->|set_game_loaded true, seq 0| D1
    DLL -->|newest LOAD_LEVEL + tail| RDL
    DLL -->|boot superseded| RQ[requeue_superseded_boot → front of m_queue]
    DCR --> RDC
    H -.->|LOAD_LEVEL: drop_preceding| WM[(watermarks)]
    WM -.-> DPJ & DP & CUT & PEEK
```

**(1) A fresh peer join from the main menu to live.** On a new character the path goes through SHOW_START. On a known character `OnPlayerConnected` sends LOAD_LEVEL directly.

```mermaid
sequenceDiagram
  participant PP as Peer poll thread
  participant P as Peer main (update / boot hold)
  participant H as Host main
  P->>P: join_host → XrrLink::connect_*
  PP->>H: HELLO (xrr_send_hello, XrrRpcDispatcher::send_reliable)
  H->>H: pull_inbound_messages → xrr_on_hello_received (inline): add_peer, peer_db().ensure
  H->>P: MCM_AUTHORITY (XrrMcmSync::send_snapshot, jf=1)
  H->>H: Lua OnPlayerConnected (xrr_net_server.script)
  alt no PeerDb entry
    H->>P: SHOW_START (xrr_level_send_show_start, send_rpc_to)
    P->>P: dispatch_pending_join → handle_show_start → faction UI
    P->>H: PEER_CHARACTER_SELECT (send_to_host_reliable)
    H->>H: handle_peer_character_select (payload snetid)
  end
  H->>P: LOAD_LEVEL (xrr_level_send_load_level, kind TRANSITION)
  H->>P: WORLD_ROWS BEGIN…END (xrr_world_rows_send) ; subscribe_world
  H->>P: WORLD_CREATE (lease, clock, faction, health, modes, m_data, gear)
  H->>P: actor snapshot (xrr_send_actor_snapshot: PEER_PSTOR … SNAPSHOT_END, jf)
  P->>P: join pump: handle_load_level (!was_in_game) → arm_await_bundle, boot_in_flight, try_start_game
  P->>P: xrr_await_world_cut → poll_boot_message: take_boot_cut→worldrows::peer_handle; peek WORLD_CREATE (stash lease+clock)
  P->>P: xrr_boot_hold → pump_join_flow: WORLD_CREATE → handle_world_create → clear_await_bundle
  P->>P: actor-state types → hold_actor_state; SNAPSHOT_END → clear_await_group
  P->>H: CLIENT_READY (send_client_ready)
  H->>H: client_ready_passes_discard; defer if settling / m_data prime (replay_deferred_client_ready)
  H->>H: handle_client_ready: lease, sync_join_all
  H->>P: Phase A: tasks (JOIN_TASK_BULK…), WORLD_MDATA, role markers, JOIN_PRE_COMPLETE
  H->>P: Phase B: JOIN_DIFFICULTY, TIME_SYNC, WEATHER_SYNC, EMISSION_SYNC_WITH, JOIN_STASH_SPOTS, …
  H->>P: xrr_proxy_emit_join_sync_to (ALIFE_ONLINE_BULK …), avatar spawn, OnClientReady
  H->>P: JOIN_BULK_COMPLETE (send_rpc_to)
  P->>P: Lua actor_on_first_update → set_game_loaded(true) → replay held actor state (seq 0)
  P->>P: dispatch_pending: JOIN_PRE_COMPLETE (budget-exempt) → mark_join_complete; JOIN_BULK_COMPLETE → mark_join_bulk_received
  P->>P: shroud_reconcile → shroud_release
  P->>H: PEER_LIVE (send_peer_live_if_settled)
  H->>H: PEER_LIVE case: netid_by_conn → mark_live, fire_peer_new_character, LEVEL_MUSIC to conn
```

**(2) A host level change with one peer.**

```mermaid
sequenceDiagram
  participant H as Host
  participant P as Peer
  H->>H: CALifeUpdateManager::change_level → xrr_intercept_level_change → on_host_level_change
  H->>P: TRANSITION_PENDING (xrr_join_notify_transition_pending → route_any_to_any), unless already sent
  H->>H: cars: xrr_alife_teleport_host (ALIFE_TELEPORT, jf=1) before LOAD_LEVEL
  H->>P: LOAD_LEVEL (TRANSITION); WORLD_ROWS only if same level; WORLD_CREATE + actor snapshot
  H->>H: reset_level_state, clear_ready, m_game_loaded=false, tr.begin()
  P->>P: dispatch_pending_join (jf, before the game_live gate): xrr_peer_pstor_on_level_change; handle_load_level
  alt cross-level
    P->>P: lua_change_level ok → set_game_loaded(false), boot_in_flight, drop_preceding(keep_world=true)
  else same level
    P->>P: Console "disconnect", auto-rejoin, drop_preceding(false)
  end
  P->>P: boot / hold as in (1); a LOAD_LEVEL arriving now is deferred (boot_in_flight)
  H->>H: new level live: set_game_loaded(true) → on_level_live → settle 750 ms; purge_type(PEER_LEVEL_REQUEST)
  P->>H: CLIENT_READY → deferred while settling → replay_deferred_client_ready
  H->>H: handle_client_ready (level-name check; redirect LOAD_LEVEL ≤3 if mismatch)
  H->>P: Phase A/B, JOIN_PRE_COMPLETE, online bulk, JOIN_BULK_COMPLETE
  P->>P: set_game_loaded(true): clear_boot_in_flight, replay held; replay_deferred_load_level if any
  P->>H: PEER_LIVE
```

**(3) A host save-load on the same level.**

```mermaid
sequenceDiagram
  participant H as Host
  participant P as Peer
  H->>H: load → xrr_on_host_save_load → xrr_level_on_host_save_load
  H->>P: LOAD_LEVEL kind=SAVE_LOAD_DETACH (destination only)
  H->>H: begin_report_discard(peer); queue_save_load_notify; reset_level_state; clear_ready+clear_world; set_game_loaded(true)
  P->>P: handle_load_level: is_save_load → fresh_rejoin: disconnect, auto-rejoin, boot_in_flight, drop_preceding(false), drop_held_actor_state
  P-->>H: in-flight reports (PEER_PSTOR, PEER_PROGRESS…) → xrr_peer_data_for_conn → drop_report (counted)
  H->>H: alife load seam xrr_on_alife_load → xrr_level_flush_save_load_notify
  H->>P: WORLD_ROWS cut + WORLD_CREATE (minted against the loaded world) + actor snapshot
  P->>P: menu: consume_pending_auto_rejoin → StartGame → await cut → boot hold → WORLD_CREATE
  P->>H: CLIENT_READY
  H->>H: client_ready_passes_discard: same level → end_report_discard (logs dropped count); other level → dropped; fake_start → passes
  H->>H: keeps_wire_order releases the peer's queued jf reports into normal order
  H->>P: join bulk as in (1), JOIN_BULK_COMPLETE
  P->>H: PEER_LIVE
```

---

## Part 2: what handlers decide by hand

**Method.**
- 171 of the 173 table rows reach `dispatch_typed`. HELLO and HELLO_MODS_DIFF are handled in `pull_inbound_messages`.
- `ITEM_INTENT` is counted as one type (14 ops, 5 handler functions).
- Each handler's body and its callees were scanned to depth 3 (`deep.py 3`); relays and replies to depth 2.
- "Role early" means `is_host(` within the first 15 non-blank lines of the handler or case body. It is a heuristic.

| Measure | Count | Command / basis |
|---|---|---|
| a. Begin with a role check (early `is_host`) | **70 / 171**; 79 have `is_host` somewhere in the handler body; 9 check it late: CLIENT_READY, PEER_LEVEL_REQUEST, PLAYER_EQUIPPED, PLAYER_INVENTORY, PEER_ANIM, MONEY_TRANSFER, INTERACT, MAP_MARK, ROUTE_OPENED | `audit.py` `role_early` / `direct.role` |
| b1. Resolve the sender from the connection | **26 types**, through 35 `netid_by_conn` call sites in the tree. Of those, 25 are in handler code; the rest are the manager, the pre-gates and Lua binds. 21 are direct in handler bodies, 4 are in helpers (`sender_avatar_id`, `host_can_peer_interact`, `xrr_vehicle_sender_drives`, `host_on_seat`), and `xrr_peer_data_for_conn` is 1 site with 9 callers | `encl.py '\bnetid_by_conn\s*\('`; `deep3.json` |
| b2. Read a netid from the payload | **27 types** with a named `u64 … = rd.r_u64()` (list below), plus MONEY_TRANSFER via `XrrMoneyWire` | `audit.py` `u64read` |
| b3. `sent_by` | **4 call sites in 3 handlers**: `xrr_handle_peer_npc_hit` (`net/xrr_rpc_npc_hit.cpp`), `xrr_handle_peer_npc_use` (`sync/xrr_npc_use.cpp`), `xrr_wounded_handle_msg` ×2 (RESCUE_REQUEST, RESCUE_RESULT; `sync/xrr_wounded.cpp`) | `grep -rnE "\bsent_by\s*\("` |
| c. Relay to others inside the handler | **about 31 types** (table below) | `deep2.json` relay column, checked by hand |
| d. Apply scope or flag | **13 types** reach one of the scopes below | `deep3.json` scope column |
| e. Answer the sender | **about 20 types** (table below) | `deep2.json` reply column, checked by hand |
| f. Own staleness check | **8 types** with an ordering or age check, plus 3 with a level-name check and 2 with world-gen (below) | `encl.py` for `xrr_ms_diff`, `accept_state_seq`, `stamp_ms`, `xrr_msg_queue_wait_ms`, `world_gen` |

**Payload netids, and whether the connection is also used:**
- **Payload only, no validation by connection:** PEER_CHARACTER_SELECT (`snetid`); CLIENT_READY (`snetid`; only the pre-gate uses the connection); PEER_NPC_KILLED; PEER_ACTOR_HIT (sender and target); DETECTOR_BEEP; PLAYER_STATE, PLAYER_EQUIPPED, PLAYER_GRENADE_THROW, PLAYER_DIED, PEER_ANIM, ACTOR_SHOTS and WPN_STATE_EDGE (all `sender_netid`); PEER_PUSH (target); TASK_UPDATE, FORCED_TASK; PEER_DESTROYABLE_HIT; DISGUISE_MIRROR; PEER_HELI_HIT; VEHICLE_SEAT (occupant); ITEM_INTENT/GIVE (`handle_peer_give_item` never receives `sender`); MONEY_TRANSFER; ALIFE_ONLINE_BULK (`bulk_sender`).
- **Payload checked with `sent_by`:** PEER_NPC_HIT, PEER_NPC_USE, WOUNDED_STATE (two sub-actions).
- **Payload plus the connection:** ID_LEASE_REFILL (`claimed`), PLAYER_NAME_CHANGE, SCRIPT_EVENT (`wire_sender`, target).

**c. Relays.** Primitive and reach per message.

| Message | Primitive | Reach | Rel. |
|---|---|---|---|
| PLAYER_STATE (`finish_player_state`) | `relay_player_state_to_all_except` | Connected | U |
| **PLAYER_DIED** (`handle_player_died`) | `relay_player_state_to_all_except` | Connected | **U** |
| MOUNTED_GUN_STATE | `relay_player_state_to_all_except` | Connected | U |
| VEHICLE_STATE (`relay_state`) | `relay_player_state_to_all_except` **and** `relay_raw_reliable_except` (edge) | Connected | U/R |
| PLAYER_EQUIPPED, PEER_ANIM, ACTOR_SHOTS, WPN_STATE_EDGE, PLAYER_TAG, PLAYER_CHAT (`relay_reliable_to_others`) | `relay_raw_reliable_except` | Connected | R |
| PLAYER_GRENADE_THROW | `relay_raw_reliable_except(Invalid, modified copy)` | Connected, thrower included | R |
| INTERACT (case body, `xrr_dispatch_world_msg`) | `relay_raw_reliable_except` | Connected | R |
| LOGIC_SECTION (case body) | `relay_raw_reliable_except(..., World)` | World | R |
| WOUNDED_STATE | `relay_raw_reliable_except` ×2, plus `send_rpc_to` directed | Connected / one | R |
| SCRIPT_EVENT | `route_any_to_any(..., sender_conn)`, plus `send_to_ready_peer` | Ready / one | R |
| JOIN_INFO_PORTIONS, INFO_PORTION_DISABLE (via `send_info_portion*`) | `route_any_to_any(..., include_joining=true)` | Connected | R |
| TRANSITION_PENDING, PEER_LEVEL_REQUEST (`xrr_join_notify_transition_pending`) | `route_any_to_any(originator)` | Ready | R |
| PULSE_ANOMALY, ACHIEVEMENT_EARNED, ROUTE_OPENED, ENCYCLOPEDIA_UNLOCKED | `route_any_to_any(originator)` | Ready | R |
| NPC_LOCK, NPC_UNLOCK, PHYS_IMPULSE | `send_rpc_all_except` | Ready | R |
| MAP_MARK (`send_focus`) | `send_rpc_all_except` | Ready | R |
| PLAYER_NAME_CHANGE (`send_notify`), VEHICLE_SEAT (`xrr_vehicle_seat_send`), PEER_TELEPORT_REQUEST (→ TELEPORT_ALL) | `send_rpc_all` | Ready | R |
| Directed forwards: ITEM_INTENT/GIVE, PEER_ACTOR_HIT, PEER_PUSH (`send_rpc_to(target)`); MONEY_TRANSFER (`send_rpc_to_conn(p.conn)` loop) | one peer | | R |

**d. Echo guards and "applying remote" flags.** Every one found in the tree:

| Flag / scope | Shape | File | Reached from |
|---|---|---|---|
| `InfoPortionApplyScope` / `s_applying_remote_info_portion` | bool, set and clear | `net/xrr_rpc_join.cpp` | JOIN_INFO_PORTIONS, INFO_PORTION_DISABLE |
| `AchievementApplyScope` / `s_applying_remote_achievement` | bool, set and clear | `sync/xrr_achievement_sync.cpp` | ACHIEVEMENT_EARNED |
| `RemoteApplyScope` / `tl_in_remote_apply` | **thread_local** bool, set and clear | `sync/xrr_pda_sync.cpp` | MAP_SPOT_DELTA, JOIN_MAP_SPOTS, JOIN_STASH_SPOTS, SQUAD_REGISTRY, PLAYER_TAG |
| `GoodwillApplyScope` / `s_apply_depth` (plus `s_change_depth`, `s_own_depth`) | int depth | `sync/xrr_relation_sync.cpp` | RELATION_SYNC, PEER_GOODWILL, CLIENT_READY (`xrr_restore_proxy_relations`) |
| `XrrCommunityGoodwillChangeScope`, `XrrOwnGoodwillScope` | depth (enter/leave) | `core/xrr_engine_bridge.h` | engine hooks, not handlers |
| `XrrTimeSyncApplyGuard` / `s_time_sync_apply` | bool, **save and restore** (nests) | `net/xrr_time_authority.cpp` | TIME_SYNC |
| `XrrHostDeathScope` / `s_host_death_id` | **u16 id**, save and restore | `mirror/xrr_mirror_registry.cpp` | NPC_DIED |
| `ApplyingGuard` / `s_applying` | bool, save and restore | `sync/xrr_item_se_data.cpp` (`xrr_read_item_se_data`) | item fact paths (beyond depth 3) |
| `s_peer_explosion_in_progress` | bool | `sync/xrr_destroyable_sync.cpp` (`replay_explosion`) | EXPLOSIVE_EXPLODE, JOIN_DESTROYED_OBJECTS |
| `s_verb_applying` | bool | `sync/xrr_possession.cpp` (`xrr_move_item`) | ITEM_INTENT verbs (beyond depth 3) |
| `s_in_change_hook` | bool | `sync/xrr_alife_teleport.cpp` | ALIFE_TELEPORT path |
| `s_news_suppress_depth` / `s_news_share_depth` | int depth | `net/xrr_rpc_world.cpp` | Lua news scopes |
| `s_peer_dialog_active` | bool | `net/xrr_net_manager.cpp` | Lua callback |
| Lua globals read from C++: `xrr_suppress_condlist_info_sync` (`xrr_peer_suppress_condlist_info`, `net/xrr_rpc_join.cpp`) and `xrr_in_condlist_effects` (`in_condlist_replay`, `sync/xrr_relation_sync.cpp`) | Lua bool | | outbound guards |

**e. Results and refusals sent back.**
- NPC_LOCK → NPC_LOCK_RESULT, a result byte: 1 granted, 2 refused, otherwise busy.
- PLAYER_NAME_CHANGE → `XRR_NAME_REJECT` sub-action (`send_reject`).
- MUTANT_LOOT → a MUTANT_LOOT verdict to the connection.
- VEHICLE_SEAT → occupant `SEAT_REFUSED = u64(-1)`.
- MONEY_TRANSFER → `XRR_MONEY_REFUND` kind.
- WOUNDED_STATE → `XRR_WND_RESCUE_RESULT`.
- PEER_TELEPORT_REQUEST → TELEPORT_ALL to the requester alone when sync is off (`XrrRpcDispatcher::send_reliable`).
- ITEM_INTENT ops → `xrr_restate_item_to_sender` (an item-fact correction to the connection).
- CONTAINER_OPEN → CONTAINER_READY.
- QUEST_LIST_REQUEST → QUEST_LIST_RESPONSE; RANKING_REQUEST → RANKING_RESPONSE.
- ID_LEASE_REFILL → ID_LEASE_GRANT.
- CLIENT_READY → a redirect LOAD_LEVEL, or the join bulk and JOIN_BULK_COMPLETE.
- PEER_CHARACTER_SELECT → LOAD_LEVEL and the bundle.
- PEER_LIVE → LEVEL_MUSIC.
- PEER_DISGUISE / PEER_FACTION_CHANGE → DISGUISE_MIRROR to the connection.
- PEER_PROGRESS → `forward_progress_delta`.
- DETECTOR_BEEP → `send_unreliable` back.
- PEER_LEVEL_REQUEST → a PEER_SCREEN_MSG on refusal.

That is at least seven distinct refusal encodings: the six above plus the TELEPORT_ALL fallback and the item restate.

**f. Staleness checks.**

| Message | Check | Where |
|---|---|---|
| PLAYER_STATE | u16 seq as an s16 difference | `CXrrPeerAvatar::accept_state_seq`; the dispatcher also coalesces |
| ALIFE_NPC_STATE_BULK | `timestamp_ms <= NET.back().dwTimeStamp`; `stamp_ms > newest` | `apply_net_update`, `xrr_apply_npc_state_bulk` (`mirror/xrr_mirror_apply.cpp`) |
| PHYS_STATE_BULK | `xrr_kin_push` (`gap <= 0` → drop) | `push_kinematic_snapshot` (`sync/xrr_physics_sync.cpp`) |
| VEHICLE_STATE | `xrr_kin_push`, `wire_flags_ms`, and queue age `xrr_msg_queue_wait_ms() > STALE_MS` | `take_state`, `xrr_handle_vehicle_state` |
| CORPSE_POSE | `xrr_ms_diff(host_ms, last) <= 0` | `push_pose` (`sync/xrr_corpse_sync.cpp`) |
| HELI_STATE | `xrr_ms_diff(host_ms, s_last_state_ms) <= 0` | `xrr_handle_heli_state` |
| MOUNTED_GUN_STATE | queue age `> FIRE_TIMEOUT_MS` | `xrr_handle_mounted_gun_state` |
| CLIENT_READY | level name (pre-gate and handler), `is_ready` duplicate | `client_ready_passes_discard`, `handle_client_ready` |
| LOAD_LEVEL | `same_level` via `Level().name()` (a branch choice, not a drop) | `handle_load_level` |
| WORLD_CREATE | `!boot_in_flight()` → discard | `handle_world_create` |
| ID_LEASE_GRANT, and spawns through `peer_pool_withdraw` | `s_world_gen` vs `s_pool_world_gen` | `core/xrr_id_space.cpp` |

**Per-message summary table**, for the handlers that decide at least one column. Every other dispatched type (about 95) decides none of these by hand: a pure apply.
Legend:
- **Dir:** E = early role check, L = late role check.
- **Sender:** C = from the connection, P = from the payload, S = `sent_by`.
- **Relay / Result:** the primitive used.

| Message → handler (file) | Dir | Sender | Relay | Scope | Result | Stale |
|---|---|---|---|---|---|---|
| ITEM_INTENT add/rem/mutate → `xrr_handle_inv_item_op` (net/xrr_rpc_player_sync.cpp) | E | C | – | – | restate (`send_rpc_to_conn`) | – |
| ITEM_INTENT take_ground/drop → `xrr_handle_player_item_pickup` / `_drop` (same) | E | C | – | – | restate | – |
| ITEM_INTENT container ops → `xrr_handle_container_intent` (net/xrr_rpc_npc_trade.cpp) | E | C | – | – | restate | – |
| ITEM_INTENT buy/sell → `xrr_handle_trader_intent` (same) | – | C (helper) | – | – | restate | – |
| ITEM_INTENT give → `handle_peer_give_item` (net/xrr_net_rpc.cpp) | E | P | `send_rpc_to(target)` | – | refusal = log only | – |
| LOAD_LEVEL → `handle_load_level` (net/xrr_rpc_join.cpp) | E | – | – | – | – | level name, watermark |
| PEER_CHARACTER_SELECT → `handle_peer_character_select` | E | P | – | – | LOAD_LEVEL + bundle | – |
| WORLD_CREATE → `handle_world_create` | E | – | – | – | – | `boot_in_flight` |
| CLIENT_READY → `handle_client_ready` | L | P | – | Goodwill (d3) | redirect / join bulk | level name, `is_ready` |
| PEER_LIVE → inline (`xrr_dispatch_join_msg`) | E | C | – | – | LEVEL_MUSIC | – |
| PEER_LEVEL_REQUEST → inline + `xrr_level_handle_peer_request` (net/xrr_net_level_change.cpp) | L | C | `route_any_to_any` (TRANSITION_PENDING) | – | PEER_SCREEN_MSG | – |
| TRANSITION_PENDING → inline | E | – | `route_any_to_any` | – | – | – |
| JOIN_INFO_PORTIONS / INFO_PORTION_DISABLE → `handle_join_info_portions` / `handle_info_portion_disabled` | – | – | `route_any_to_any` (incl. joining) | InfoPortionApplyScope | – | – |
| NPC_DIED → inline (net/xrr_rpc_alife.cpp) | – | – | – | XrrHostDeathScope | – | – |
| PEER_NPC_KILLED → inline | – | P | – | – | – | – |
| PEER_NPC_HIT → `xrr_handle_peer_npc_hit` (net/xrr_rpc_npc_hit.cpp) | – | S | – | – | `send_rpc_to` | – |
| PEER_ACTOR_HIT → `xrr_handle_peer_actor_hit` (same) | E | P | `send_rpc_to(victim)` | – | – | – |
| ALIFE_NPC_STATE_BULK → `xrr_apply_npc_state_bulk` (mirror/xrr_mirror_apply.cpp) | – | – | – | – | – | stamp |
| DETECTOR_BEEP → `xrr_handle_detector_beep` (sync/xrr_artifact_sync.cpp) | E | P | – | – | `send_unreliable` | – |
| PLAYER_STATE → `handle_player_state` (net/xrr_rpc_player_sync.cpp) | (in `finish_`) | P | relay U Connected | – | – | seq |
| PLAYER_EQUIPPED / PEER_ANIM → `handle_player_equipped` / `handle_peer_anim` | L | P | relay R Connected | – | – | – |
| PLAYER_GRENADE_THROW → `handle_player_grenade_throw` | E | P | relay R Connected (all) | – | – | – |
| PLAYER_DIED → `handle_player_died` | E | P | **relay U** Connected | – | – | – |
| ACTOR_SHOTS / WPN_STATE_EDGE → `handle_actor_shots` / `handle_weapon_state_edge` | E | P | relay R Connected | – | – | – |
| PLAYER_TAG / PLAYER_CHAT → `handle_player_tag` / `handle_player_chat` | E | – | relay R Connected | RemoteApplyScope (tag) | – | – |
| PLAYER_INVENTORY → `handle_player_inventory` | L | C | – | – | – | – |
| PEER_PUSH → `handle_peer_push` | E | P | `send_rpc_to(target)` | – | – | – |
| MONEY_TRANSFER → `handle_money_transfer` | L | P | `send_rpc_to_conn(target)` | – | REFUND | – |
| INTERACT → `handle_interact` + case (net/xrr_rpc_world.cpp) | L | – | relay R Connected | – | – | – |
| LOGIC_SECTION → `handle_logic_section` + case | E | – | relay R World | – | – | – |
| WORLD_USE_INTENT → `handle_use_intent` | E | C | – | – | – | – |
| SCRIPT_EVENT → `handle_script_event` | E | C+P | `route_any_to_any` | – | `send_to_ready_peer` | – |
| TIME_SYNC → `handle_time_sync` | – | – | – | XrrTimeSyncApplyGuard | – | queue age (clock) |
| PULSE_ANOMALY → `handle_pulse_anomaly` | E | – | `route_any_to_any` | – | – | – |
| MAP_SPOT_DELTA → `handle_map_spot_delta` (net/xrr_rpc_pda.cpp) | – | C | `send_rpc_all` (d2) | RemoteApplyScope | – | – |
| MAP_MARK → `xrr_map_mark_receive` (sync/xrr_map_mark_sync.cpp) | L | C | `send_rpc_all_except` | – | `send_rpc_to_conn` | – |
| SQUAD_REGISTRY, JOIN_MAP_SPOTS, JOIN_STASH_SPOTS | E/– | – | – | RemoteApplyScope | – | – |
| CONTAINER_OPEN → `handle_container_open` (net/xrr_rpc_npc_trade.cpp) | E | C | – | – | CONTAINER_READY | – |
| NPC_LOCK → `handle_npc_lock` | E | C | `send_rpc_all_except` | – | NPC_LOCK_RESULT | – |
| NPC_UNLOCK → `handle_npc_unlock` | E | – | `send_rpc_all_except` | – | – | – |
| ID_LEASE_REFILL → `xrr_handle_id_lease_refill` (core/xrr_id_space.cpp) | – | C+P | – | – | ID_LEASE_GRANT | – |
| ID_LEASE_GRANT → `xrr_handle_id_lease_grant` | – | – | – | – | – | world gen |
| EXPLOSIVE_EXPLODE, JOIN_DESTROYED_OBJECTS (sync/xrr_destroyable_sync.cpp) | – | – | – | s_peer_explosion bool | – | – |
| PEER_DESTROYABLE_HIT | – | P | – | – | – | – |
| PHYS_STATE_BULK → `xrr_handle_phys_state_bulk` | – | – | – | – | – | kin_push |
| PHYS_IMPULSE → `xrr_handle_phys_impulse` | E | – | `send_rpc_all_except` | – | – | – |
| CORPSE_POSE → `xrr_handle_corpse_pose` | – | – | – | – | – | `ms_diff` |
| PEER_NPC_USE → `xrr_handle_peer_npc_use` (sync/xrr_npc_use.cpp) | E | S | – | – | – | – |
| PEER_QUICKSAVE_REQUEST → `handle_peer_quicksave_request` (net/xrr_net_rpc.cpp) | (helper) | C | – | – | Lua-side refusal | cooldown |
| PEER_LOAD_LAST_SAVE_REQUEST | (helper) | – | – | – | – | cooldown |
| RELATION_SYNC / PEER_GOODWILL (sync/xrr_relation_sync.cpp) | –/E | –/C | – | GoodwillApplyScope | – | – |
| PEER_PROGRESS, PEER_STATS, PEER_CONDITION, PEER_VAR (sync/xrr_peer_report.cpp) | E | C (`xrr_peer_data_for_conn`) | – | – | `forward_progress_delta` (PROGRESS) | discard |
| PEER_PSTOR → `xrr_peer_pstor_handle` (sync/xrr_peer_pstor.cpp) | E | C (d1–2) | – | – | – | discard |
| PEER_DISGUISE / PEER_FACTION_CHANGE / PEER_DISGUISE_INPUT (sync/xrr_disguise_sync.cpp) | E | C | – | – | DISGUISE_MIRROR to the connection | discard |
| DISGUISE_MIRROR | E | P | – | – | – | – |
| PLAYER_NAME_CHANGE → `xrr_handle_player_name_change` (sync/xrr_rename_sync.cpp) | E | C+P | `send_rpc_all` (NOTIFY) | – | REJECT | – |
| PEER_TELEPORT_REQUEST → `handle_peer_teleport_request` + `xrr_teleport_handle_request` | E | – | `send_rpc_all` TELEPORT_ALL | – | TELEPORT_ALL direct | – |
| MUTANT_LOOT → `xrr_handle_mutant_loot` | E | C | – | – | verdict | – |
| ACHIEVEMENT_EARNED / ROUTE_OPENED / ENCYCLOPEDIA_UNLOCKED | E/L/E | – | `route_any_to_any` | AchievementApplyScope (ach.) | – | – |
| HELI_STATE → `xrr_handle_heli_state` | – | – | – | – | – | `ms_diff` |
| PEER_HELI_HIT | – | P | – | – | – | – |
| MOUNTED_GUN_STATE → `xrr_handle_mounted_gun_state` | E | C (helper) | relay U Connected | – | – | queue age |
| VEHICLE_SEAT → `xrr_handle_vehicle_seat` (sync/xrr_vehicle_sync.cpp) | E | C+P | `send_rpc_all` | – | `SEAT_REFUSED` | – |
| VEHICLE_STATE → `xrr_handle_vehicle_state` | E | C | relay U + R | – | – | kin_push, age, flags_ms |
| WOUNDED_STATE → `xrr_wounded_handle_msg` (sync/xrr_wounded.cpp) | E | P+S | relay R + directed | – | RESCUE_RESULT | – |
| TASK_UPDATE / FORCED_TASK (net/xrr_rpc_pda.cpp) | – | P | – | – | – | – |

The other 9 domain-dispatcher inline cases (`ALIFE_ONLINE_BULK`, `ALIFE_ENTITY_ONLINE`, `ALIFE_NPC_WEAPON_CHANGE`, `GRENADE_THROW`, `JOIN_ARTIFACT_PATHS`, and so on) were scanned and decide nothing in these columns, except that `ALIFE_ONLINE_BULK` reads `bulk_sender` from the payload.

---

## Part 3: outbound

Counts are call sites excluding definitions and declarations (`python -I out.py sites.json`; regex `\bNAME\s*\(` on comment-stripped source, all of `src/xrGame`). Internal calls between the manager's own primitives are included and marked.

| Primitive | Sites | Files | Of which inside `xrr_net_manager.cpp` |
|---|---|---|---|
| `send_rpc_all` | 57 | 25 | 3 (`send_up_or_fanout`, `rpc_sleep_begin`, `broadcast_game_saved`) |
| `send_rpc_all_except` | 7 | 5 | 2 (`send_rpc_all`, `route_any_to_any`) |
| `send_rpc_all_unreliable` | 11 | 7 | 0 |
| `send_rpc_all_incl_joining` | 5 | 4 | 0 |
| `send_rpc_world` | 12 | 8 | 0 |
| `send_rpc_world_to_conn` | 2 | 2 | 1 (`send_rpc_world`) |
| `send_rpc_to` | 38 | 18 | 0 |
| `send_rpc_to_conn` | 21 | 12 | 0 |
| `send_rpc_to_conn_unreliable` | 2 | 2 | 0 |
| `send_to_host_reliable` | 73 | 31 | 7 |
| `send_to_host_unreliable` | 6 | 5 | 0 |
| `send_up_or_fanout` | 19 | 9 | 1 (`flush_actor_shots`) |
| `route_any_to_any` | 13 | 7 | 0 |
| `relay_player_state_to_all_except` | 4 | 3 | 0 |
| `relay_raw_reliable_except` | 7 | 4 | 0 |

**Direct `XrrRpcDispatcher::send_reliable` / `send_unreliable` / `broadcast_*`** outside `xrr_net_rpc.cpp`. Command: `grep -rnE "XrrRpcDispatcher::(send_reliable|send_unreliable|broadcast_reliable|broadcast_unreliable)\s*\(" --include=*.cpp --include=*.h src | grep -v xrr_net_rpc.cpp`.

That gives **31 sites in 19 files**. Excluding `net/xrr_link.cpp` (2, the transport behind `send_to_host_*`) and `net/xrr_net_manager.cpp` (1, `notify_and_close_peer_links` SESSION_RESET), it is **28 sites in 17 files**:
- `net/xrr_net_handshake.cpp` (HELLO, HELLO_MODS_DIFF)
- `player/xrr_player_manager.cpp` (`sync_join_all` JOIN_PRE_COMPLETE)
- `sync/xrr_artifact_sync.cpp` (DETECTOR_BEEP, unreliable)
- `sync/xrr_destroyable_sync.cpp`
- `sync/xrr_item_join.cpp`
- `sync/xrr_join_chunk.h`
- `sync/xrr_join_sync.cpp` ×6 (JOIN_DIFFICULTY, EMISSION_SYNC_WITH, TIME_SYNC, WEATHER_SYNC ×2, PEER_PSTOR)
- `sync/xrr_lua_string_list.h`
- `sync/xrr_mcm_sync.cpp`
- `sync/xrr_peer_pstor.cpp` ×2
- `sync/xrr_route_sync.cpp`
- `sync/xrr_squad_sync.cpp`
- `sync/xrr_telekinesis_sync.cpp`
- `sync/xrr_teleport_sync.cpp`
- `sync/xrr_vehicle_sync.cpp` ×3
- `sync/xrr_world_mdata.cpp`
- `sync/xrr_world_rows.cpp` ×3

The manager also calls the dispatcher through `m_rpc.` 9 times, as the primitives' own bodies.

The header's "Routing primitives" block declares **15** functions plus `ready_conns` (`net/xrr_net_manager.h`).

**Message types sent with more than one reliability, or more than one fan-out reach, from different sites** (`multi.txt`; untyped relays attributed by hand):

| Type | Sites |
|---|---|
| PLAYER_STATE | U Ready `send_rpc_all_unreliable` (`player/xrr_player_sync.cpp` `xrr_player_sync_tick`); U host `send_to_host_unreliable` (same); R one `send_rpc_to` and R host `send_to_host_reliable` (`xrr_player_sync_send_full`); U Connected relay (`finish_player_state`) |
| VEHICLE_STATE | R and U Ready, R and U host (`sync/xrr_vehicle_sync.cpp` `send_state`); R one (`send_join_states`); relay U and R Connected (`relay_state`) |
| ARTIFACT_REVEAL | U Ready and U host (`sync/xrr_artifact_sync.cpp` `xrr_reveal_keepalive`); R `send_up_or_fanout` (`xrr_on_artifact_revealed`) |
| PLAYER_DIED | R `send_up_or_fanout` (`player/xrr_player_sync.cpp` `xrr_player_sync_on_local_death`); **U** Connected relay (`net/xrr_rpc_player_sync.cpp` `handle_player_died`) |
| WORLD_OBJECT_REMOVE | `send_rpc_world` and `send_rpc_all` in `broadcast_world_object_remove` (`sync/xrr_world_objects.cpp`) |
| PLAYER_CHAT, PLAYER_TAG | `route_any_to_any` (host: Ready; `sync/xrr_chat.cpp`, `sync/xrr_tag_sync.cpp`) vs relay Connected (`relay_reliable_to_others`) |
| PLAYER_EQUIPPED, PEER_ANIM, ACTOR_SHOTS, WPN_STATE_EDGE, INTERACT | `send_up_or_fanout` (host: Ready) vs relay Connected |
| PLAYER_GRENADE_THROW | `send_rpc_all` Ready (`sync/xrr_grenade_send.cpp`) vs relay Connected incl. thrower |
| MOUNTED_GUN_STATE | U Ready (`xrr_mounted_gun_host_tick`) vs U Connected relay |
| WOUNDED_STATE | `send_up_or_fanout` / `send_rpc_to` (`send_edge`, `send_directed`) vs relay Connected |
| JOIN_INFO_PORTIONS vs ordinary deltas | the only `include_joining=true` route |

44 types in all are sent at more than one reach class once one-peer and host sends are included (`grep -c "rel=" multi.txt`). Most of these are a join snapshot sent to one connection beside a live fan-out.

---

## Part 4: claim verification

| Claim | Verdict | Evidence |
|---|---|---|
| "about 24 handlers call `netid_by_conn(sender)`" (`xrr_network_architecture.md`) | **TRUE (approximately)** | 21 direct sites in handler bodies, plus 4 helper sites, plus `xrr_peer_data_for_conn` (1 site, 9 callers); 26 message types reach one. 35 call sites in the tree in all (`encl.py '\bnetid_by_conn\s*\('`) |
| "`sent_by` checks 4 handlers" | **Partly**: 4 checks, 3 handlers | `xrr_rpc_npc_hit.cpp` `xrr_handle_peer_npc_hit`; `xrr_npc_use.cpp` `xrr_handle_peer_npc_use`; `xrr_wounded.cpp` `xrr_wounded_handle_msg` ×2 |
| "33 sites in 17 files call `XrrRpcDispatcher::send_reliable` / `send_unreliable` / `broadcast_*` directly" | **FALSE / STALE** | 31 sites in 19 files; 28 in 17 when the link and the manager are excluded (Part 3 grep) |
| "about fourteen routing primitives" | **FALSE (off by one)** | the doc's own list names 15; the header block declares 15 plus `ready_conns` |
| "~173 rows" | **TRUE** | `grep -c '^XRR_MSG(' net/xrr_msg_table.h` = 173 (13 with `jf=1`) |
| "six refusal formats" | **STALE (undercount)** | the six are present; the TELEPORT_ALL-to-requester fallback (`xrr_teleport_handle_request`) and the ITEM_INTENT restate (`xrr_restate_item_to_sender`) are further answer-to-sender corrections |
| "six stale-packet checks, of which only `xrr_kin_push` is shared" | **TRUE in substance** | the ordering checks are PLAYER_STATE seq, NPC bulk stamp, `xrr_kin_push` (shared by PHYS and VEHICLE), corpse `ms_diff` and heli `ms_diff`: six handler sites, with `xrr_kin_push` the only shared one. Additional idioms the count omits: queue age (`xrr_msg_queue_wait_ms` in MOUNTED_GUN_STATE and VEHICLE_STATE), VEHICLE `wire_flags_ms`, `s_world_gen`, the CLIENT_READY level name, and the dispatcher's own PLAYER_STATE coalescing |
| "three echo-guard idioms (bool scopes, depth counts, a Lua global read from C++)" | **STALE (undercount)** | also present: a **thread_local** bool (`tl_in_remote_apply`), save-and-restore bools (`ApplyingGuard`, `XrrTimeSyncApplyGuard`) and a u16 id-keyed scope (`XrrHostDeathScope`). There are 2 Lua globals |
| Stage 0: `handle_player_died` relays unreliably | **STILL PRESENT** | `net/xrr_rpc_player_sync.cpp` `handle_player_died`: `mgr->relay_player_state_to_all_except(sender, raw)`, which sends `reliable=false` (`XrrNetManager::relay_player_state_to_all_except`) |
| Stage 0: PEER_NPC_KILLED falls back to `CurrentControlEntity` | **STILL PRESENT** | `net/xrr_rpc_alife.cpp` `xrr_dispatch_alife_msg` case PEER_NPC_KILLED: `if (!killer_obj) killer_obj = Level().CurrentControlEntity();`. The netid is trusted from the payload, and there is no role check |
| "creatures already ride rows (`xrr_write_creature_online_entry`, `sync/xrr_online_bulk.cpp`)" | **TRUE as to the function** | defined at `sync/xrr_online_bulk.cpp`; used by `xrr_alife_send.cpp` (online edge) and the bulk; writes the tail via `PendingMirrorSpawn::write_tail`. Whether "rows" here means world rows was not checked |
| `XrrRpcDispatcher::m_mutex` vestigial | **TRUE** | `enqueue` is called only from `pull_inbound_messages` (`net/xrr_net_manager.cpp`), which runs from `update`, `pump_join_flow` and `poll_boot_message`, all main-thread pumps; `net/xrr_net_rpc.h` says so itself. `dispatch_pending` already touches `m_deferred` unlocked |

---

## What I did not check

- Thread identity of the loading pump (`xrr_boot_hold`, `xrr_await_world_cut`): taken as the main thread from the doc and the header comment, not traced to the engine call site.
- Handlers reached deeper than depth 3, and member calls (`obj->method()`) are not followed. Scope and relay columns can therefore miss deeper users, e.g. `ApplyingGuard` and `s_verb_applying` reachers.
- The "role early" column is a heuristic (first 15 lines).
- I did not verify what `xrr_send_actor_snapshot` sends beyond PEER_PSTOR, or the exact contents of Phase A/B beyond `sync_join_all`'s visible calls.
- Exactly when CLIENT_READY is sent on a normal join: `on_local_actor_net_spawned` returns early while `m_pending_join.has()`, and the other sender of `send_client_ready` was not traced.
- Lua-originated sends (`XrrNet()`/`XrrPlayers()` binds in `net/xrr_net_script.cpp`) are counted only as their C++ call sites.
- `NPC_LOCK_RESULT`'s `send_rpc_all` (via `xrr_send_npc_unlock`) was not checked for direction.
- Nothing was run.

## Where docs disagree with code

- **`code_architecture.md` "Inbound dispatch", stage 1** omits two pre-gates:
  - the CLIENT_READY report-discard gate (`client_ready_passes_discard`), which runs before the settle deferral;
  - the actor-state hold's redirect into the deferred-LOAD_LEVEL queue when a LOAD_LEVEL is held.
- **`code_architecture.md` routing table** lists `send_rpc_world_to_conn` under World reach. It sends to one connection; only its failure rule is the World one.
- **`xrr_network_architecture.md`:** "fourteen routing primitives" while naming 15; "33 sites in 17 files" (31 / 19, or 28 / 17).
- **`xrr_declared_message_semantics.md` §1:**
  - "`sent_by` checks 4 handlers" (3 handlers, 4 checks);
  - "3 echo-guard idioms" (at least 5 shapes);
  - "6 refusal formats" (at least 8 answer-to-sender encodings);
  - §2 lists GIVE, MONEY_TRANSFER, PEER_ACTOR_HIT and PEER_NPC_KILLED as acting on a payload netid, but PEER_CHARACTER_SELECT and CLIENT_READY (`snetid`), PLAYER_*, PEER_DESTROYABLE_HIT, PEER_HELI_HIT, DETECTOR_BEEP and DISGUISE_MIRROR do too.
- **`engine/networking.md`** says handlers "never nest". Two exceptions:
  - `NPC_EDGE_BATCH` dispatches its inner types without `dispatch_one`;
  - replays (held actor state, deferred CLIENT_READY, deferred LOAD_LEVEL) run `dispatch_one` with seq 0 or recv 0, outside the watermark.

  It also does not say that this frame's PLAYER_STATE and JOIN_PRE_COMPLETE run *before* the older `m_deferred` backlog.
- **Stage 0 defects in semantics §3:** still unfixed (Part 4).
- **Stray code:** a duplicate `return true;` in `xrr_dispatch_alife_msg` after `WORLD_OBJECT_REMOVE`. Dead code, harmless.
