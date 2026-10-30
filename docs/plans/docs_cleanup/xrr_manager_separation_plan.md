# Ledger: docs/designs/architecture/xrr_manager_separation_plan.md

Package C, target `docs/guides/code_architecture.md` (the `XrrNetManager` boundary and what moved
off it). Paths relative to `src/xrGame/xrRazom/`. `NM` = `net/xrr_net_manager.{h,cpp}`.

## 1. Verdict

**FOLD confirmed.** Every lifecycle step (1-5) and both programmes (§2b R1-R11, §2c C1-C4) have
landed, several in a different shape than drawn (§5 below). §2c C4, which the doc marks open, is
done (83af2783b moved the PDA binds to `XrrPda()`; teleport and the stats/condition blobs are on
`XrrPlayers()`). What never landed is the §3 list, which becomes the ADR remainder (§4). The
step-by-step gates, grep checks and line references are history; drop them.

## 2. Facts to fold

### What XrrNetManager still owns (positive list, from the header as it stands)
- One process-lifetime singleton, Lua `XrrNet()`; pointers into it stay valid, `end_session` clears
  what they point at (`NM` class comment; `XrrNetManager::instance` / `get` / `destroy`,
  `net/xrr_net_init.cpp`). [CLAUDE.md] for "singleton = `XrrNet()`".
- Session establishment and teardown: `start_host*`, `join_host*`, `connect`, `start_host_auto`,
  `enter_session` (arms nothing until the link is up), `end_session`.
- `end_session()` is five ordered steps: `send_final_peer_reports` → `notify_and_close_peer_links`
  → `reset_session_flags` → `reset_session_modules` → `reset_owned_subsystems`, then
  `sync_lua_session_flags(true)` and an unordered tail of module resets (`NM`
  `XrrNetManager::end_session`). Header comment: the reports and the peer notify read `m_is_host`,
  which `reset_session_flags` clears — that is why the order is fixed.
- `request_session_reset()` defers `end_session` to the next `update()`: never tear down mid
  dispatch batch (`NM`).
- `update()` is a list of named steps (`service_session_lifecycle`, `maybe_host_auto_start`,
  `check_coop_boot_landing`, `replay_deferred_client_ready`, `replay_deferred_load_level`,
  `fire_pending_join_notices`, `drain_mirror_queues`, `run_frame_polls`,
  `refresh_peer_view_caches`, `run_host_broadcasts`, `flush_host_npc_edges`, `run_peer_physics`,
  `tick_peer_world_entry`, `run_player_streams`), with `game_live` computed once and passed, never
  recomputed, because a dispatch can flip `m_game_loaded` (`NM` header comment +
  `XrrNetManager::update`). Runs once per frame (`m_last_update_frame` dedup; every
  `CActor::UpdateCL` calls it).
- The routing primitives, all in `NM` `.cpp`: `send_rpc_all`, `send_rpc_to`, `send_rpc_to_conn`,
  `send_rpc_all_incl_joining`, `send_rpc_world`, `send_rpc_world_to_conn`,
  `send_rpc_to_conn_unreliable`, `send_rpc_all_unreliable`, `send_to_host_{reliable,unreliable}`,
  `send_rpc_all_except`, `ready_conns`, `relay_player_state_to_all_except`,
  `relay_raw_reliable_except`, `send_up_or_fanout`, `route_any_to_any`.
- **`XrrReach` (`Ready` / `World` / `Connected`)** — the fan-out tier enum `ready_conns` and
  `relay_raw_reliable_except` take (`NM` header). Neither plan describes it. `World` = also peers
  holding a row-built world that are not ready yet; a failed send to such a peer closes it
  (`send_rpc_world`, `relay_raw_reliable_except`), because nothing would repair the lost delta.
  The two relays use `XrrReach::Connected` (reach joining peers) and bypass the dispatcher because
  a relayed packet was counted on its way in (`XrrLink::send_raw` comment).
- `ready_conns` returns a main-thread scratch buffer the next call overwrites (`NM` header).
- Owned sub-objects handed out once by accessor (the composition-root shape): `mirrors()`,
  `peer_db()`, `get_player_manager()`, `ai_broadcast()`, `phys_broadcast()`,
  `corpse_broadcast()`, `online_bulk()`, `dummies()`, `pending_join()`, `pending_restore()`.
- `register_player_dummy` / `release_player_dummy` stay members: `XrrPlayerDummyRegistry` adds and
  removes only through them (`player/xrr_player_dummy_registry.h` `friend class XrrNetManager`),
  and they keep the mirror registry, map markers and wounded set in step (`NM` header).
- `lua_state()` is not cached: it returns `ai().script_engine().lua()` on every call; the header
  says never cache it, the engine rebuilds the VM per new game / load (`NM`
  `XrrNetManager::lua_state`).
- `sync_lua_session_flags` writes the Lua globals `XrrSessionActive` / `XrrHosting` /
  `XrrPeerCount` only on change, forced after the VM is rebuilt (`NM`).

### The link (`net/xrr_link.{h,cpp}`, `XrrLink`)
- [CLAUDE.md] already says only the main thread reads sockets and dispatches, the poll thread only
  runs callbacks; link that, add only the ownership below.
- Owns sockets (`XrrServer`, `XrrClient`, poll group), LAN id, the HELLO nickname snapshot, the
  background poll thread (`poll_loop`, runs `RunCallbacks()` with no level loaded), the GNS status
  callback, and every handoff queue/atomic the poll thread touches. Header comment: "Everything the
  poll thread and the GNS / Steam callbacks reach is a member here."
- Main-thread drains: `drain_accepts`, `take_disconnects`, `take_steam_join`,
  `take_client_connected`, `take_session_lost`, `drain_lost_connection` (salvages the host's
  mods-diff report from a remote-closed connection), `receive_host` / `receive_peer`.
- `XrrNetManager` has no `std::thread` / `std::atomic` / `std::mutex` member. `m_link` is declared
  last in the class so every sibling is built before the poll thread starts and the thread is
  joined before any sibling dies (`NM` header comment on `m_link`).
- `XrrLink::send_to_host` delegates to `XrrRpcDispatcher::send_reliable` / `send_unreliable`, so
  the peer→host lane records RPC out-stats (one lane; see cleanup-plan ledger P6).
- The dispatcher (`XrrRpcDispatcher m_rpc`) stays on the manager: dispatch, not transport.

### The two lifecycle state objects (not manager members)
- `XrrHostTransition` (`net/xrr_host_transition.h`): one host level transition from the injected
  change to the settled new level — in-flight latch, notice latch, settle deadline
  (`XRR_TRANSITION_SETTLE_MS`), PeerDb keep-live, deferred `CLIENT_READY`, redirect counters, the
  save-load notify queue. A file-static in `net/xrr_net_level_change.cpp` reached through
  `xrr_host_transition()`; `xrr_host_transition_reset()` runs from `reset_session_modules`.
  `abort()` (barrier refusal / last peer left) is called from `xrr_level_change_refused` and
  `on_host_level_change`.
- `XrrWorldEntry` (`net/xrr_world_entry.h`): one peer's entry into a world (pending-join seeds,
  the three boot shapes, await-bundle hold, deferred `LOAD_LEVEL`, held actor-state group, hold
  shroud, join-complete). A file-static in `net/xrr_rpc_join.cpp` reached through
  `xrr_world_entry()`; `XrrWorldEntry::reset()` also resets the host eco tier to 1.
- Manager-side wrappers that remain: `host_broadcast_settling()` (`m_is_host &&
  xrr_host_transition().settling(...)`), `is_join_complete()`, `world_sync_ready()` (asks both
  `XrrWorldEntry` and the mirror registry).

### Writers filed beside readers (§2b)
- Domain writers are free functions `xrr_<domain>_*(XrrNetManager* mgr, …)` in the module that
  parses the message, e.g. `net/xrr_rpc_world.h`, `net/xrr_rpc_pda.h`, `net/xrr_rpc_join.h`,
  `net/xrr_rpc_player_sync.h`, `sync/xrr_alife_send.h`, `sync/xrr_relation_sync.h`,
  `sync/xrr_mutant_loot_sync.h`, `sync/xrr_rename_sync.cpp` (file statics). [CLAUDE.md] for the
  rule; the guide adds only the reason (writer beside reader = one file for the netproto review).
- `net/xrr_net_manager_send.cpp` no longer exists; the item-intent domain is
  `net/xrr_item_intent_send.{h,cpp}` (`xrr_item_intent_pickup` / `_give` / `_gift_section`).
- Some writers are engine-bridge entry points, so they carry bridge names and no domain header:
  `xrr_relay_npc_hit_to_peer` (`core/xrr_engine_bridge.h`, defined in `net/xrr_rpc_npc_hit.cpp`),
  `xrr_send_grenade_throw` / `xrr_send_player_grenade_throw` (`sync/xrr_grenade_send.cpp`),
  `xrr_on_npc_sound_play` (`sync/xrr_sound_send.cpp`).
- Senders still on the class: `flush_actor_shots` (reads `m_pending_actor_shots`),
  `check_peer_save_load_cooldown` (`m_peer_save_load_cooldown_ms`), `send_peer_live_if_settled` and
  `send_peer_goodwill` (`m_live_sent`) — private-state reasons, stated in the header. Also
  `send_client_ready`, `rpc_sleep_request` / `rpc_sleep_begin`, `send_peer_quicksave_request`,
  `send_peer_load_last_save_request`, `broadcast_game_saved`, which need no private state: each
  has a public route (`send_client_ready` names `m_link.is_peer_connected()`, public as
  `is_connected_to_host()`; the rest use only `is_host()`, `get_my_snetid()` and the routing
  primitives) (§4).

### Lua facades (§2c)
- `XrrNet()` binds are now session / join / config only, plus a few strays (§4). MCM went to
  `XrrMcm()` (2104d2f41); achievement / route / encyclopedia / info-portion block / the two
  apply-guards to `XrrPda()` (83af2783b); teleport and stats/condition blobs to `XrrPlayers()`
  (`net/xrr_net_script.cpp` `xrr_script_register`). [CLAUDE.md] accessor table already lists all
  seven facades.

## 3. Decisions worth keeping

- **No sender class, no grown send interface, no `INetManager`, no DI, no interfaces over owned
  sub-objects.** One implementation each; `XrrLink` is a concrete class with one instance. (Still
  true: grep finds no interface.)
- **The criterion for where a writer goes is the TU that parses its message**, not the caller's
  location or a state-owning module — every writer has exactly one reader TU.
- **A sender stays a member only if it touches manager-private state; adding a public accessor
  to dodge that does not count.** [CLAUDE.md] states the rule; keep the guide's one-line reason.
- **Owned objects are handed out once (`mgr->pending_join().x()`), never re-exported member by
  member** (§2c: `pending_join_x/_y/_z` was the tell). Confirm membership by reading bodies, not by
  counting: `register_player_dummy` looked like a forward and was not.
- **`XrrNet()` is split by domain, not renamed**: a default bucket refills; only owners hold.
- **Routing-primitive refusals:** do not collapse `send_rpc_all` into
  `send_rpc_all_except(Invalid)` (the common case would spell out the invalid handle at every call
  site); do not merge the `send_to_host_*` pair into one bool parameter.
- **The relays bypass the `is_ready` filter on purpose** (`XrrReach::Connected`): a mid-join peer
  still needs a relayed packet. Giving them the filter is a behaviour question, not a dedup.
- **`end_session` is idempotent by a derived predicate, not a latch**: `!is_session_active() &&
  !m_link.has_parked_lost_conn()` returns early; a repeat call would otherwise run peer-only
  branches with `m_is_host` already false (MCM wipe) and fire `OnSessionEnd` twice
  (`NM` `end_session` comment). The parked lost-conn term keeps the mods-diff salvage running.
- **Lifecycle state lives in value objects with one `reset()`**, file-static in their owning TU,
  so a session reset is one call per object instead of hand resets on the manager.

## 4. Open items

| Item | Code confirms open? | Home |
|---|---|---|
| ADR-001 Step 1 lifecycle table: `end_session` still hand-lists every module reset (`reset_session_modules` + tail) | yes | ADR remainder |
| Peer world-entry **redesign** (explicit phases idle / rejoin queued / booting / holding / live): the state moved to `XrrWorldEntry` (602e3aed8) and the Lua round trip is gone (adb8802d5: C++ owns the `LOAD_LEVEL` branch, Lua keeps `xrr_change_level` and the shadow sweep), but phases are still independent bools; `handle_load_level` (`net/xrr_rpc_join.cpp`) remains one large function | yes | ADR remainder |
| C++ executable test seam (ADR Step 3) never landed. `tools/xrr_test` is the Lua in-game harness, a different thing | yes | ADR remainder |
| Six senders on the class need no private state (a public route exists for each), against the filing rule: `send_client_ready` (`net/xrr_net_send_level.cpp`), `rpc_sleep_request` / `rpc_sleep_begin`, `send_peer_quicksave_request`, `send_peer_load_last_save_request`, `broadcast_game_saved` (`NM`). `on_local_actor_net_spawned` is a seam, not a sender | yes | ADR remainder |
| `XrrNet()` strays that are not session/connection/config: `PackI18nText` / `UnpackI18nText`, `ResyncDifficulty`, `SetClientCreateGate` (`net/xrr_net_script.cpp`) | yes | ADR remainder |
| `OnlineBulkAccumulator` holds `XrrNetManager& m_mgr` back-reference (`sync/xrr_online_bulk.h`) | yes, no defect | ADR remainder (rider) |
| `XrrPlayerManager::peers()` is populated host-side only and its declaration says nothing (F11); `has_active_peers()` is the both-roles gate. Teleport guard is host-gated first, so no bug | comment gap only | guide (one line under routing) |
| `on_host_level_change` writes `m_game_loaded = false` raw (comment: the host never calls `set_game_loaded(false)` for its own transition); `set_game_loaded` still does five jobs | yes, by decision | guide known shape; ADR remainder if `set_game_loaded` is split |
| Step 5 "header include list shrinks by four": `NM` header still includes `xrr_transport.h` and transitively `<atomic>/<mutex>/<thread>` via `xrr_link.h`; `notify_and_close_peer_links` calls `SteamFriends()` (rich presence, session side) | partly | drop (cosmetic) |

## 5. Contradictions

See `contradictions_C_2.md` C2-1 … C2-10.

## 6. Code comments

- `NM` header, `end_session`: "Idempotent." — now true (guard). OK.
- `NM` header, `send_peer_live_if_settled`: "reads m_pending_restore and owns m_live_sent" —
  `m_pending_restore` has a public accessor; only `m_live_sent` justifies membership. Half-stale,
  minor.
- No other wrong comment found in the code this source names.

## 7. Suspected code defects

None new.

## 8. Questions for the user

1. Should the six private-state-free senders (§4) leave the class, or is the rule satisfied by
   their being peer/host session plumbing? (Intent, not settled by code.)
2. Is the peer world-entry phase redesign still wanted, now that the Lua round trip is gone and
   the state is in `XrrWorldEntry`, or does it close as "state move was enough"?
3. † Step 4 F2 / F3 gates (aborted injected transition re-enables travel; stale save-load notify
   cleared on re-host) and Step 5's connectivity matrix: the doc records no run of these specific
   gates; the cleanup plan §8 reports P2/P5 sessions passing but the F2 refusal arm ("transition
   blocked — waiting for") is listed there as never exercised. Has it been seen?
