# Ledger: docs/audits/xrr_manager_state_of_the_code.md

Package C, target `docs/guides/code_architecture.md` (descriptive parts) + ADR remainder (standing findings).
Paths relative to `src/xrGame/xrRazom/`. `NM` = `net/xrr_net_manager.{h,cpp}`, `RPC` = `net/xrr_net_rpc.{h,cpp}`.

## 1. Verdict

**HISTORY confirmed.** The audit is grounded at `61c786492` and its own "Landed since" box is already behind
the tree: `net/xrr_net_manager_send.cpp` (the 106-definition TU it measures) no longer exists; the link (§2 A)
became `XrrLink`; the two role-scoped state machines its §4 called for landed as `XrrWorldEntry` and
`XrrHostTransition`. Every figure in §1 is stale. Of F1–F15: **fixed** F1, F2, F3, F4, F5, F9; **partly** F6,
F7, F8, F10, F11, F12, F13, F15; **standing** F14. The standing/partly ones become one-line open items in the
ADR remainder (§4). The audit's §2 three-way description is partly guide material (rewritten below).

## 2. Facts to fold (guide, re-verified)

- **The manager today is two things, not three.** (A) the link moved out to `net/xrr_link.{h,cpp}` `XrrLink`
  (sockets, poll thread, GNS callbacks, handoff queues/atomics; `m_link` declared last for ctor/dtor thread
  order). What remains: (B) the session/world-entry lifecycle sequencer (`update`, `end_session`,
  `set_game_loaded`, `reset_level_state`, `on_level_objects_removed`, `net/xrr_net_level_change.cpp`) and (C)
  routing primitives + accessors onto owned sub-objects + a few senders. Details and numbers: ADR ledger §2.
- **Role-scoped state has owners.** Peer world entry: `XrrWorldEntry` (`net/xrr_world_entry.h`); host
  transition-in-flight: `XrrHostTransition` (`net/xrr_host_transition.h`); join target: `XrrPendingJoin`
  (`net/xrr_pending_join.h`). Each has `reset()` (session, called from `XrrNetManager::reset_session_flags` /
  `reset_session_modules`) and, for the two role objects, `reset_for_level()` (from `reset_level_state`).
  Staggered lifetimes are kept explicit: `XrrWorldEntry::join_health` is "Not in XrrPendingJoin: the connect
  consumes that before WORLD_CREATE lands"; `join_died` is "Latched: the pending join is cleared before the
  kill seam".
- **The peer world-entry machine is five adjacent steps of `update()`**: `maybe_host_auto_start`,
  `check_coop_boot_landing`, `replay_deferred_load_level`, `fire_pending_join_notices`,
  `tick_peer_world_entry` (NM). [audit "Landed since" said this; still true]
- **The Lua facade is small.** `XrrNetType` has 24 binds (11 raw member pointers, the rest `lua_*` wrappers);
  MCM's binds live on `XrrMcm()`. [accessor table: CLAUDE.md]
- **What remains uncounted in RPC-out stats**: `XrrLink::send_raw` (relays, already counted inbound — by
  design) and `xrr_player_sync_send_full`'s raw `SendMessageToConnection` (`player/xrr_player_sync.cpp`).
- **Deliberately refused, keep refused** (audit's "Landed since"): merging the `send_to_host_*` pair; factoring
  the shared prefix of the LOAD_LEVEL / SHOW_START writers (couples two independent wire formats).

## 3. Decisions worth keeping

- **Split state by role, not by member-touch analysis.** Every lifecycle latch is host-only or peer-only; one
  object per role gets one `reset()`. This is what landed and why; it also fixed F2/F3/F4 as a by-product.
- **The GNS-side state is its own type with its own members** (not a nested-struct rename): the thread rule is
  held by construction, not by a comment. Landed as `XrrLink`.
- **State objects before any revival of ADR Step 1**: tabling manager fields that the role objects delete would
  be wasted work. Holds for the ADR remainder.
- **Staggered pending-join lifetimes are deliberate** (the faction must outlive the target, because the engine
  `ChangeLevel` path clears the target before the new level's `on_game_load`); folding them into one `clear()`
  would be wrong. Now carried by `XrrWorldEntry` vs `XrrPendingJoin`.
- **Don't merge `send_to_host_reliable`/`_unreliable`; don't factor LOAD_LEVEL/SHOW_START's shared prefix.**

## 4. Open items — per finding

| F | Today | Code anchor | Goes to |
|---|---|---|---|
| F1 stale cached `m_L` | **fixed** | `XrrNetManager::lua_state` resolves per call | drop |
| F2 aborted transition leaves `m_level_change_in_flight` set | **fixed**: `in_flight` armed only in `XrrHostTransition::begin` (after LOAD_LEVEL is out), cleared by `on_level_live`; `abort()` on barrier refusal (`xrr_level_change_refused`) and on the peerless path (`XrrNetManager::on_host_level_change`); peer request injected inline (`xrr_level_handle_peer_request`) | `net/xrr_net_level_change.cpp` | drop |
| F3 save-load notify queue outlives session | **fixed**: queue on `XrrHostTransition`, cleared by `reset()` (`xrr_host_transition_reset` in `reset_session_modules`); clear runs before every early return in `xrr_level_on_host_save_load`; the possession consumer is gone (`save_load_notify_pending` now has no caller — §7) | `net/xrr_host_transition.h` | drop |
| F4 pending-join members, five lifetimes | **fixed/restructured**: `XrrPendingJoin` + `XrrWorldEntry`; `XrrWorldEntry::reset` clears faction and eco tier with stated reasons | `net/xrr_world_entry.h`, `net/xrr_rpc_join.cpp` | drop |
| F5 `end_session` not idempotent | **fixed**: re-entry guard at the top of `XrrNetManager::end_session` | NM | drop |
| F6 reset seams, double resets | **partly**: still ≥7 seams (`end_session` steps + tail, `clear_level_sync_state`, `reset_level_state`, `on_level_objects_removed`, `set_game_loaded(false)`, `XrrWorldEntry`/`XrrHostTransition` `reset`/`reset_for_level`); ~13 modules reset from both `clear_level_sync_state` and `reset_session_modules`; one object reset under two names (`m_phys_broadcast.reset()` / `phys_broadcast().reset()` direct vs `xrr_physics_sync_reset`, which also resets telekinesis); `xrr_world_objects_clear` and `xrr_world_objects_reset_maps` have identical bodies (`sync/xrr_world_objects.cpp`). Fixed part: the intent-clear drift (now cascaded via `xrr_item_facts_clear` on both paths) | NM, `net/xrr_net_level_change.cpp` | ADR remainder (Step 1) |
| F7 eight notions of "in the world" | **partly**: `game_live` now computed once and passed; the notions remain (`is_join_complete`, `world_sync_ready`, `XrrWorldEntry::pending_world_sync` / `join_bulk_received` / `boot_in_flight`, `m_game_loaded`, `XrrPlayerManager::is_ready`, `has_character`); steps re-test `pending_world_sync` individually (`tick_peer_world_entry`, `run_player_streams`); `is_join_complete` still true with no session (now documented in the header) | NM | ADR remainder |
| F8 inbound deferral has several owners | **partly**: owners are now named objects, not manager latches — dispatcher (`m_queue`, `m_deferred`, join-flow resplice, boot cut), `XrrWorldEntry` (deferred LOAD_LEVEL newest-wins + actor-state hold), `XrrHostTransition` (deferred CLIENT_READY); still several replay policies for "not yet" | `RPC` `dispatch_typed`, NM `replay_deferred_*` | ADR remainder |
| F9 thread boundary held by prose | **fixed**: `XrrLink` | `net/xrr_link.h` | drop |
| F10 routing primitives | **partly**: relays now use `ready_conns(…, XrrReach)`; `send_to_host_*` go through the dispatcher; the artifact hand-rolled broadcast is gone. Left: `send_rpc_to_conn*` one-line forwards (harmless), and `xrr_player_sync_send_full` hand-rolls a host→peer reliable send (peer lookup loop + raw `SendMessageToConnection`) instead of `send_rpc_to` | `player/xrr_player_sync.cpp` | code_issues row (§7); ADR remainder one line |
| F11 facade leaks | **partly**: `mirrors()` still a public mutable sub-object; `peers()` host-only (documented in `player/xrr_player_dummy_registry.h`); `xrr_physics_sync_reset` / `xrr_corpse_sync_reset` fetch the singleton to reset manager-owned objects; `OnlineBulkAccumulator` still holds `XrrNetManager&` (`m_online_bulk{ *this }`). Fixed: the teleport `peers().empty()`-on-peer trap (`xrr_teleport_send_all` is host-gated) | NM, `sync/xrr_physics_sync.cpp`, `sync/xrr_corpse_sync.cpp`, `sync/xrr_online_bulk.h` | ADR remainder |
| F12 multi-job bodies | **partly**: `update` / `end_session` split into named steps; the Lua `OnLoadLevel` round trip is gone (no `OnLoadLevel`, no `XrrChangeLevelIssued` in tree). Still long: `handle_load_level` (~140 lines), `handle_client_ready` (~150) in `net/xrr_rpc_join.cpp`; `xrr_level_on_host_save_load` (~170) in `net/xrr_net_level_change.cpp`. `set_game_loaded(bool)` is still two procedures under one name | as named | ADR remainder |
| F13 comments the code contradicts | **mostly fixed** (each re-checked: `end_session` "Idempotent" now true; class comment now "Lives for the whole process…"; `on_host_level_change` comment rewritten; mint failure test now `== 0 \|\| == u16(-1)`; `enqueue` poll-thread comment gone). Residue: `XrrRpcDispatcher::m_mutex` still guards a queue only the main thread touches (`pull_inbound_messages` is the sole `enqueue` caller) — not proven no worker reads `queue_size`; and `XrrWorldEntry::reset` "Deliberately kept: m_coop_boot_latch" sits under a line that clears it conditionally (§6) | `RPC` .h, `net/xrr_rpc_join.cpp` | §6; ADR remainder one line for the mutex |
| F14 order requirements held by adjacency | **standing** (by nature): comment-plus-position, e.g. `flush_edges` before `flush_npc_shots` (`XrrNetManager::flush_host_npc_edges`), close reason before the session-lost store (`XrrLink`), `end_session` step order. The step split names some orders but asserts none | NM, `net/xrr_link.h` | ADR remainder |
| F15 two owners of identity facts | **partly**: `XrrPlayerDummyRegistry` keeps `m_host_ids`/`m_client_ids`/`m_netid_to_host`/`m_netid_to_client` for one number ("kept apart because the host reads one side, the peer the other"); add/remove now private, friend `XrrNetManager` only. Mirror entries carry `owner_netid` for avatars. "Who is connected" still `peers()` (host) vs `XrrLink::is_peer_connected` (peer), joined in `has_active_peers` | `player/xrr_player_dummy_registry.h`, `mirror/xrr_mirror_registry.h` | ADR remainder (low) |

Proposed one-liners for the ADR remainder (standing/partly):
- F6: reset seams have no stated rule; double resets and two-name resets remain (`clear_level_sync_state` vs
  `reset_session_modules`; `xrr_physics_sync_reset` vs direct `phys_broadcast().reset()`).
- F7: several "peer is in the world" predicates; a new `game_live` gate must also test
  `xrr_world_entry().pending_world_sync()` or it runs behind the load screen.
- F8: "message not handleable yet" has three owners (dispatcher, `XrrWorldEntry`, `XrrHostTransition`) and
  three replay rules.
- F10: `xrr_player_sync_send_full` bypasses `send_rpc_to` (stats blind spot).
- F11: `mirrors()` is a public mutable sub-object; physics/corpse resets go through the singleton for objects
  the manager owns; `OnlineBulkAccumulator` holds the manager.
- F12: `handle_load_level`, `handle_client_ready`, `xrr_level_on_host_save_load` remain multi-job.
- F13: `XrrRpcDispatcher::m_mutex` may be vestigial.
- F14: ordering constraints are comment-plus-position, none asserted.
- F15: dummy identity is four containers for one number.

## 5. Contradictions

In `contradictions_C_1.md` (C1-10 … C1-13).

## 6. Code comments

- `net/xrr_rpc_join.cpp` `XrrWorldEntry::reset`: "Deliberately kept: m_coop_boot_latch …" — the function
  clears `m_coop_boot_latch` when an auto-rejoin was queued (with its own comment a few lines up). The header
  (`net/xrr_world_entry.h`, "Survives reset() once booted") states it correctly. Proposed: "Kept once booted:
  m_coop_boot_latch (it reports a mid-boot end_session), m_host_auto_attempted …".
- `net/xrr_net_rpc.h` `XrrRpcDispatcher`: `m_mutex` / "Guarded by m_mutex" on `m_join_flow_pending` and
  `m_next_seq` — every `enqueue` runs on the main thread. Either the lock is vestigial or a worker reads
  `queue_size`; not settled (no comment edit proposed until it is).

## 7. Suspected code defects

| Issue | Where | Status | Found by |
|---|---|---|---|
| `xrr_player_sync_send_full` hand-rolls the host→peer reliable send (peer loop + raw `SendMessageToConnection`) instead of `send_rpc_to`: no RPC-out stats, no failure log | `player/xrr_player_sync.cpp` `xrr_player_sync_send_full` | read in code; low (a handful of sends per join) | C |
| `XrrHostTransition::save_load_notify_pending` has no caller | `net/xrr_host_transition.h`, `net/xrr_net_level_change.cpp` | grep-confirmed; trivial | C |
| `xrr_world_objects_clear` and `xrr_world_objects_reset_maps` are one body under two names | `sync/xrr_world_objects.cpp` | read; untidy | C |

## 8. Questions for the user

- None the code cannot settle beyond the ADR ledger's. (The `m_mutex` question is settleable by a worker-thread
  audit of `queue_size` callers — `docs/engine/threads-timing.md` lists worker hooks.)
