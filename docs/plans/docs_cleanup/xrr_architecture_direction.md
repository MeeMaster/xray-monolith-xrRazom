# Ledger: docs/designs/architecture/xrr_architecture_direction.md

Package C, target `docs/guides/code_architecture.md` (new). ADR stays, rewritten as a short doc of its
open steps and items only. Paths relative to `src/xrGame/xrRazom/`. `NM` = `net/xrr_net_manager.{h,cpp}`,
`RPC` = `net/xrr_net_rpc.{h,cpp}`. Sizes are `(Get-Content).Count` (blank lines included), measured on
`docs/cleanup` 2026-10-30.

## 1. Verdict

**TRIM confirmed.** Per step, from the code:

| Step / item | Built? | Evidence |
|---|---|---|
| 1 lifecycle contract (`core/xrr_subsystem.h`, `XrrSubsystem`, `XrrGuard`, `SS_EARLY`) | **not built** | no file, no symbol anywhere in `src/` |
| 1 — the problem it targets | **partly addressed another way** | `XrrNetManager::end_session` is now a re-entry guard + five named steps (`send_final_peer_reports`, `notify_and_close_peer_links`, `reset_session_flags`, `reset_session_modules`, `reset_owned_subsystems`) + an "unordered" tail; `update()` is `service_session_lifecycle` + named steps; role state moved to `XrrWorldEntry` / `XrrHostTransition`, each with `reset()` / `reset_for_level()`. No declared per-module scope exists. |
| 2a `m_host_actor_wire_id` → `player/xrr_peer_proxy.cpp` | built | file static `s_host_actor_wire_id`, `xrr_proxy_drop_host_actor_wire_id` |
| 2b rank/rep + stats + condition cluster | built, **elsewhere** | lives in `sync/xrr_peer_report.*` (`xrr_handle_peer_progress`, `xrr_send_peer_stats_restore`, `xrr_send_peer_condition_restore`, `xrr_peer_progress_poll`), not `sync/xrr_relation_sync.*` as the ADR says (C1-3) |
| 2b health throttle → `net/xrr_net_health.*` | built | `xrr::nethealth::try_consume_window`, called from `XrrNetManager::update_connection_health` |
| 2c public fields | built (answered differently, as the ADR records) | `m_player_sync` is a file static behind `xrr_player_sync_state()` (`player/xrr_player_sync.h`) |
| 2 item 8 "leave `XrrNet()` facade untouched" | **superseded** | `XrrNetType` now 24 binds; MCM moved to `XrrMcm()` (`net/xrr_net_script.cpp`) |
| 2 filing rule (new sender = domain free function) | built (rule + practice) | CLAUDE.md *Adding a message* step 2; `net/xrr_net_manager_send.cpp` no longer exists; 118 `xrr_*(XrrNetManager* …)` writers across 22 headers. Six stateless senders remain on the class (§4) |
| 3 executable test seam (C++ harness vcxproj) | **not built** | no test vcxproj in `src/engine.sln`, no `*test*.cpp`; `AiStateMask` still in `RPC` .h (the "two-line unblock" not done). What exists instead is the in-game Lua harness `test.ps1` + `tools/xrr_test/` — a different seam (needs a game launch) |
| 4 message-slot table | **built, differently** | `net/xrr_msg_table.h` (not `.inc`), `XRR_MSG(name, jf, short)` — **no VALUE column, no retired slots**: the compiler numbers rows; `xrr_msg_table_fingerprint` hashes row names in order into HELLO; host rejects a mismatch. 4a (drop contiguity), 4b (11 missing names), 4c (byte-identical values), 4d (regroup), item 15 (completeness assert in Step 3a) are all moot: names and join-flow are generated, rows are filed under domain sections. |
| "Explicitly not doing" | held | no DI / interfaces; dispatch is still switches + `if` chains; bridge still flat free functions. The "no renumbering in 4c" bullet is moot (no numbers exist). |
| Open 1 wire-symmetry audit | **still owed** | no audit artifact; its anchor `xrr_net_manager_send.cpp` is gone |
| Open 2 `m_player_sync` public | **closed** | became `xrr_player_sync_state()` |
| Open 3 orphan resets | **partly**: the intent-clear drift exemplar is fixed (`xrr_item_facts_clear` calls `xrr_intent_clear_all_inflight`, and it runs from both `clear_level_sync_state` and `reset_session_modules`); classification of the rest never done |
| Open 4 is 1c worth it | open (moot if Step 1 is retired) |
| Open 5 unreliable streams without sequence | consistent with code at grep depth: stamp guards found only for NPC bulk (`mirror/xrr_mirror_apply.cpp`, `last_tick`), phys (`sync/xrr_physics_sync.cpp`), corpse (`sync/xrr_corpse_sync.cpp`). PLAYER_STATE / VEHICLE / HELI / ARTIFACT_POS / MOUNTED_GUN handlers not re-read † |
| Open 6 peer-side world logic muted by enumeration | still true (`xrr_patch_client.script` rows; C++ gate `xrr_client_alife_create_blocked`, `mirror/xrr_mirror_registry.cpp`, called from `alife_simulator_script.cpp`) |
| Open 7 NPC bulk amortisation cap | still true (`XRR_AMORT_CAP = 20`, `ai/xrr_ai_broadcast.h`; loop in `ai/xrr_ai_broadcast.cpp`) |

ADR remainder = Step 1 (point at `docs/designs/architecture/xrr_step1_lifecycle_contract.md`, with the caveat
that its premise shifted — see §3), Step 3, open items 1, 3, 4, 5, 6, 7, the standing F-findings from
`xrr_manager_state_of_the_code.md` ledger §4, and the six leftover senders.

## 2. Facts to fold (guide)

### Size and shape (re-measured; ADR's 63,403 / 165 / ~190 / ~120 are stale)
- xrRazom C++: 229 files, 61,907 lines. Per folder (files / lines incl. blanks, approx): `sync/` 127 / ~27k,
  `net/` 49 / ~15k, `player/` 22 / ~5k, `mirror/` 10 / ~3.4k, `core/` 13 / ~2k, `ai/` 3 / ~1.1k, `ui/` 5 / ~0.5k.
  Lua: 115 scripts, 24,976 lines; largest `xrr_patch_quests.script` (2,033). [folder list: CLAUDE.md]
- Engine boundary: 148 engine files include `core/xrr_engine_bridge.h`; ~266 `xrr_*` declarations in it.
  One deliberate exception: `xrEngine/x_ray.cpp` includes `net/xrr_net_init.h` (`xrr_net_global_init` /
  `xrr_net_global_shutdown`, decl-only). No engine file includes `xrr_net_manager.h`. [bridge rule: CLAUDE.md]
- 88 xrRazom files include `net/xrr_net_manager.h`; 78 `.cpp` reach the singleton (`XrrNetManager::get()` /
  `instance()`), 446 call sites. `is_host()` / `m_is_host`: 460 uses in 72 files (method: regex
  `(->|\.)is_host\(\)|\bm_is_host\b`).

### `XrrNetManager` today (NM)
- Header 355 lines, 31 `m_` members; cpp 1,594 lines; 88 out-of-line `XrrNetManager::` definitions in 3 TUs
  (`net/xrr_net_manager.cpp` 82, `net/xrr_net_level_change.cpp` 4, `net/xrr_net_send_level.cpp` 2).
- Class comment: "Facade exposed to Lua as XrrNet(). Lives for the whole process, so pointers into it stay
  valid; end_session clears what they point at." [singleton: CLAUDE.md *Runtime topology*]
- What it owns by value: `XrrPlayerManager m_players`, `XrrPeerDb m_peer_db`, `XrrRpcDispatcher m_rpc`,
  `XrrAiBroadcast` / `XrrPhysBroadcast` / `XrrCorpseBroadcast`, `OnlineBulkAccumulator m_online_bulk`,
  `MirrorRegistry m_mirrors`, `XrrPlayerDummyRegistry m_dummies`, `XrrPendingJoin m_pending_join`,
  `XrrPendingRestore m_pending_restore`, and `XrrLink m_link` **declared last** so every sibling exists before
  its ctor starts the poll thread and its dtor joins the thread before any sibling dies.
- Moved off the class into their own types:
  - `net/xrr_link.{h,cpp}` `XrrLink` — GNS sockets (`XrrServer`, `XrrClient`), the poll thread (`poll_loop`),
    GNS callbacks, the mutex-guarded handoff queues and atomics; main thread drains via `drain_accepts`,
    `take_disconnects`, `take_session_lost`, `take_client_connected`, `take_steam_join`. "Everything the poll
    thread and the GNS / Steam callbacks reach is a member here."
  - `net/xrr_world_entry.h` `XrrWorldEntry` (+ `xrr_world_entry()`, `xrr_world_entry_reset()`, defined in
    `net/xrr_rpc_join.cpp`) — the peer's entry into a world: join health/faction/eco tier, boot latches
    (`boot_in_flight`, coop boot latch, auto-rejoin), await bundle, deferred LOAD_LEVEL, actor-state hold,
    `pending_world_sync`, shroud state, `join_complete`. `reset()` (session) / `reset_for_level()`.
  - `net/xrr_host_transition.h` `XrrHostTransition` (+ `xrr_host_transition()`, defined in
    `net/xrr_net_level_change.cpp`) — one host transition: `begin()` once LOAD_LEVEL is out, `on_level_live`
    arms the settle deadline (`XRR_TRANSITION_SETTLE_MS` 750), `abort()` for a change that never began,
    deferred CLIENT_READY, redirect counts, save-load notify queue. `reset()` / `reset_for_level()`.
  - `net/xrr_pending_join.h` `XrrPendingJoin` — the LOAD_LEVEL target (level, lvid, gvid, pos, yaw).
- `update()` = frame-dedup (first `CActor::UpdateCL` per frame) → `sync_lua_session_flags` →
  `service_session_lifecycle` (false = abandon tick) → pull + `dispatch_pending_join` → `shroud_reconcile` →
  `maybe_host_auto_start` → under `game_live` (`m_game_loaded && g_pGameLevel`, computed once and passed):
  `check_coop_boot_landing`, `replay_deferred_client_ready`, `replay_deferred_load_level`,
  `fire_pending_join_notices`, `dispatch_pending`, `drain_mirror_queues`, `run_frame_polls` → then
  `refresh_peer_view_caches`, `run_host_broadcasts`, `flush_host_npc_edges`, `run_peer_physics`,
  `tick_peer_world_entry`, `run_player_streams` (each takes `game_live` and owns its own role/peer guard) →
  PDA/squad updates, `update_connection_health`. Header: "game_live is passed, never recomputed: a dispatch
  can flip m_game_loaded".
- `end_session()` (header: "Idempotent") = guard `!is_session_active() && !m_link.has_parked_lost_conn()` →
  salvage lost-conn diagnostics → five steps in teardown order (reports/notify read `m_is_host`, which
  `reset_session_flags` clears) → `sync_lua_session_flags(true)` → unordered tail ("Unordered per-module
  resets; ones with an ordering constraint live in the steps above").
- Level teardown is two-phase: `reset_level_state` (phase 1: `m_mirrors.begin_level_teardown`,
  `clear_level_sync_state`, world-entry/transition `reset_for_level`) and `on_level_objects_removed` (phase 2,
  after every CObject is destroyed: `m_mirrors.clear`, `m_dummies.clear`, `xrr_peer_world_end`). Header: "The
  peer-world flag stays set until the CObjects die, or un-gated vanilla UpdateCL crashes."
- `lua_state()` resolves the live VM each call ("Never cache it: the engine re-creates the VM on every new game
  and load").

### Routing primitives (NM)
- `ready_conns(exclude, XrrReach)`; `XrrReach { Ready, World, Connected }` — Ready = `is_ready`, World adds
  `is_world_reachable` peers, Connected = all listed. Returns a main-thread scratch buffer.
- `send_rpc_all` = `send_rpc_all_except(Invalid)` (Ready only: "a joining peer must not get deltas ahead of its
  bulk snapshot"); `send_rpc_all_incl_joining` (Connected); `send_rpc_world` / `send_rpc_world_to_conn` close a
  not-ready world-subscribed peer whose send failed ("its row-built world has nothing that would repair the
  lost delta"); `send_up_or_fanout`; `route_any_to_any`; relays `relay_player_state_to_all_except` /
  `relay_raw_reliable_except` forward already-framed packets via `XrrLink::send_raw` (not counted again).
- `send_to_host_*` → `XrrLink::send_to_host` → static `XrrRpcDispatcher::send_reliable` /
  `send_unreliable`, so peer→host traffic is in the RPC-out stats. The dispatcher's send functions are
  **static**: a writer may send without the manager (e.g. `xrr_send_hello`, `net/xrr_net_handshake.cpp`).

### Domain-module writers [rule: CLAUDE.md *Adding a message* step 2]
- 118 free writers of the form `xrr_<domain>_<verb>(XrrNetManager* mgr, …)`; largest groups: `net/xrr_rpc_world.h`
  17, `net/xrr_rpc_pda.h` 14, `net/xrr_net_level_change.h` 9, `player/xrr_player_sync.h`,
  `sync/xrr_disguise_sync.h`, `sync/xrr_peer_report.h` 8 each. Reader and writer of a domain sit together
  (e.g. `sync/xrr_relation_sync.cpp` has `xrr_handle_peer_goodwill`; `sync/xrr_teleport_sync.cpp` the
  TELEPORT pair).
- What stays on the manager by the rule (writes private state): `flush_actor_shots` (`m_pending_actor_shots`),
  `send_peer_live_if_settled` (writes `m_live_sent`), `check_peer_save_load_cooldown`
  (`m_peer_save_load_cooldown_ms`), the routing primitives.

### Dispatch (RPC)
- `XrrRpcDispatcher::dispatch_one` is a wrapper: sets the current recv/seq, builds the reader, calls
  `dispatch_typed`, logs a truncated payload. `dispatch_typed` runs pre-gates (HELLO skipped; peer actor-state
  hold via `is_actor_state_msg`; LOAD_LEVEL / WORLD_CREATE / WORLD_ROWS deferred while `boot_in_flight`; host
  CLIENT_READY deferred while settling or before the m_data prime; ITEM_INTENT op switch) → six chained
  per-domain dispatchers returning bool (`xrr_dispatch_join_msg`, `_alife_msg`, `_player_sync_msg`,
  `_world_msg`, `_pda_msg`, `_npc_trade_msg`, in `net/xrr_rpc_*.cpp`) → a residual switch. Sub-batches
  (`NPC_EDGE_BATCH`) dispatch inner types through their own switch. [CLAUDE.md says "dispatch_one switch case":
  C1-5]
- ITEM_INTENT readers: container ops → `xrr_handle_container_intent` (`net/xrr_rpc_npc_trade.cpp`), buy/sell →
  `xrr_handle_trader_intent` (same), ADD/REMOVE/MUTATE → `xrr_handle_inv_item_op`, ground take/drop →
  `xrr_handle_player_item_pickup` / `_drop` (`net/xrr_rpc_player_sync.cpp`), GIVE → `handle_peer_give_item`
  (`RPC`).

### Message table [mostly CLAUDE.md *Message protocol*]
- [CLAUDE.md] one row per slot in `net/xrr_msg_table.h`; enum, RPC-stats names, join-flow set generated; rows
  carry no wire value; order hashed into HELLO; HELLO pinned to row 0 by `static_assert`.
- Not in CLAUDE.md: row shape `XRR_MSG(name, jf, short_name)`; 174 rows; four expansion sites (enum in `RPC` .h;
  `k_all_shorts`, `xrr_msg_table_hash`, `xrr_msg_type_name`, join-flow table in `RPC` .cpp); `static_assert`s:
  row count ≥ 100 (catches an empty expansion), short names unique, HELLO == 0; the hash is FNV-1a over row
  **names** only (not jf, not short names). HELLO carries it after the config fingerprint
  (`xrr_send_hello`); a mismatch is rejected with `ui_xrr_version_mismatch` ("to the player a slot-table skew
  is a version skew") in `xrr_on_hello_received`. No include guard: each site defines/undefines `XRR_MSG`;
  an `__INTELLISENSE__` stub keeps the standalone parse quiet.
- RPC stats are `by_type[256]` indexed by the raw type byte.

### Container sync split
- `sync/xrr_container_sync.*` — open/answer side: CONTAINER_READY (`xrr_send_container_ready`,
  `xrr_receive_container_ready`), deferred box / trader replies (`xrr_schedule_deferred_box_send`,
  `xrr_schedule_trader_ready`, `xrr_npc_inventory_converged`), refresh scheduling, pending item props, peer
  synced-container tracking, open-partner refresh. "Items never ride it: rows and item facts carry them."
- `sync/xrr_container_intent.*` — ITEM_INTENT container ops: suppression marks, `xrr_held_item_by_id` /
  `XrrItemResolve`, per-frame TAKE batching (`xrr_tick_intent_takes`), host apply (`xrr_apply_container_take`
  / `_put`), detach-addon / mutate / unload / disassemble send + host halves.
- `net/xrr_item_intent_send.*` — ITEM_INTENT send half for the actor's own items (pickup, give,
  gift_section, condition-cap clear).

## 3. Decisions worth keeping

- **No layered / Android-style architecture** (Option B rejected): one implementation per interface, virtual
  dispatch on per-tick paths (NPC bulk per NPC per frame), fights a C-with-classes engine xrRazom must align
  with. What ports is the machinery: lifecycle-scoped ownership, explicit dependency edges, an executable
  seam. Drop the "ui/ is 672 lines" support figure or restate as ~500 (5 files).
- **The bridge is the boundary**: one flat C-style header of free functions; never object-orient it.
- **Keep the dispatch switches** on the jump-table argument only; the protocol is *not* in one place (pre-gates,
  six domain dispatchers, residual switch). Replacing them with a registration map buys indirection on the
  inbound path.
- **Free functions grouped per domain; `sync/` split by domain.** Senders are domain free functions; a method
  on the manager needs a private-state reason (stated in its declaration comment).
- **Stateless senders: a filing rule, not a relocation.** Growth was in stateless senders; only a filing rule
  stops it (now CLAUDE.md step 2). Drop the "64 → 121, +13–16/month" figures (history).
- **No new module for orphan fields; a module for a complete domain is fine** (logic, serializer, wire pair,
  state travel together) — worked example `sync/xrr_teleport_sync.*`.
- **Message table: X-macro, fixed arity** (no `/Zc:preprocessor`, so no variadics). Built with no value column
  — the compiler numbers rows and HELLO's fingerprint makes reordering safe; only payload changes need
  `XRR_PROTOCOL_VERSION`. (Supersedes the ADR's "keep numbers stable as policy".)
- **Step 3 recipe, if ever built**: compile the tested `.cpp` into the harness (never link `xrRazom.lib`: a
  green harness could test stale code); link prebuilt `xrCore.lib` with `/LTCG`; assert on return values, never
  `VERIFY`. Keep in the ADR remainder, not the guide (nothing built).
- **Step 1 design notes still valid for a revival**: a missed reset leaks silently while a missed tick fails
  loudly, so session scope first; both level phases are required (phase-1 mirror clear crashes); `update()`
  cannot be a flat loop (each step has its own guard); a wrong `order` compiles and fails on one disconnect
  path; registry behind a function-local static. ADR remainder only.

## 4. Open items

| Item | Where it goes |
|---|---|
| Step 1 lifecycle contract: not built; premise shifted (role objects + named steps landed; the audit's §4 ordered those first). Decide retire vs keep; if kept, point at `xrr_step1_lifecycle_contract.md` and re-ground it against `reset_session_modules` / `clear_level_sync_state` | ADR remainder; user question |
| Step 3 C++ test seam: not built; `tools/xrr_test` is an in-game Lua harness, not this seam | ADR remainder; user question |
| Wire-symmetry audit owed (writer ↔ reader across `net/xrr_rpc_*.cpp` + `RPC` + domain writers; `AiStateMask` bit × width table). Old anchor `xrr_net_manager_send.cpp` is gone | ADR remainder (could run via the `netproto-reviewer` agent) |
| Six stateless senders still on the manager: `rpc_sleep_request`, `rpc_sleep_begin`, `send_peer_quicksave_request`, `send_peer_load_last_save_request`, `broadcast_game_saved`, `send_client_ready`, plus `send_peer_goodwill` (§6) — all read only public state | ADR remainder (Step 2 residue) |
| Save/load bridge entry points (`xrr_broadcast_game_saved`, `xrr_send_peer_quicksave_request`, `xrr_send_peer_load_last_save_request`, `xrr_on_host_save_load`) defined in `mirror/xrr_mirror_registry.cpp`, not their domain | ADR remainder (placement), also noted by package S |
| Open 3 orphan-reset classification | ADR remainder (folds into Step 1) |
| Open 5 unreliable streams without a stamp guard † | ADR remainder; guide Known gaps one line |
| Open 6 peer world-logic muting by enumeration | ADR remainder; guide Known gaps one line |
| Open 7 `XRR_AMORT_CAP` stretches intervals | ADR remainder (watched) |
| `xrr_msg_table_fingerprint` hashes names only: a `jf` flip between builds passes HELLO | ADR remainder (low; see §7) |

## 5. Contradictions

See `contradictions_C_1.md` C1-1 … C1-9 (ADR rows) for the table.

## 6. Code comments

- **`net/xrr_net_manager.h`, above `send_peer_goodwill`**: "On the manager: reads m_live_sent." Not a reason:
  `peer_live_sent()` is public, and its definition (`net/xrr_net_manager.cpp`) reads only `m_is_host`,
  `is_session_active()`, `m_game_loaded`, `g_pGameLevel`, `m_live_sent` — every one has a public accessor
  (`is_host`, `is_session_active`, `is_game_loaded`, `peer_live_sent`) — and sends through public
  `send_to_host_reliable`. Its only caller is `sync/xrr_relation_sync.cpp` (the goodwill hook), which already
  holds the PEER_GOODWILL reader `xrr_handle_peer_goodwill`. **Verdict (b): move it to
  `sync/xrr_relation_sync.cpp` as a domain writer** (e.g. `xrr_relation_send_peer_goodwill(XrrNetManager*,
  …)`, keeping the `m_game_loaded` window comment) and delete the method + comment. Code change — listed, not
  done.
- `net/xrr_net_manager.h`, above `send_peer_live_if_settled`: "On the manager: reads m_pending_restore and owns
  m_live_sent." The real reason is the write to `m_live_sent` (no public setter); `pending_restore()` is
  public. Proposed: "On the manager: it writes m_live_sent, which has no public setter."
- `net/xrr_msg_table.h` header: "their order is hashed into HELLO" — true, but the hash is over names only, so
  "adding or moving one is free" also holds for a `jf` change that the handshake does not see. Not wrong;
  optional precision.

## 7. Suspected code defects

| Issue | Where | Status | Found by |
|---|---|---|---|
| The message-table fingerprint covers row names and order only, not the `jf` column: two builds that differ only in a row's join-flow flag pass HELLO and drain that message on different sides of the first-update gate | `net/xrr_net_rpc.cpp` `xrr_msg_table_hash` | read in code; impact needs a `jf`-only change between peer builds. Low | C |
| `XrrHostTransition::save_load_notify_pending` has no caller (its consumer in possession was removed); dead method | `net/xrr_host_transition.h`, `net/xrr_net_level_change.cpp` | grep-confirmed. Trivial | C |

## 8. Questions for the user

1. Step 1 (lifecycle contract): retire it, now that `XrrWorldEntry` / `XrrHostTransition` and the named
   `end_session` / `update` steps landed, or keep it as a proposed design?
2. Step 3 (C++ test exe): still wanted, or does `tools/xrr_test` (in-game Lua) supersede it? The ADR's
   "proven feasible" probe left no artifact in the tree.
3. The six leftover stateless senders + `send_peer_goodwill`: file them now (a code change) or record them as
   Step 2 residue in the ADR?
4. The wire-symmetry audit: run it during this cleanup (`netproto-reviewer`) or keep it owed?
5. † Open item 5 (PLAYER_STATE / VEHICLE / HELI / ARTIFACT_POS / MOUNTED_GUN accept reordered packets): ever
   seen in play (rubber-banding after packet reorder)?
