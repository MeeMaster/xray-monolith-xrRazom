# Review C: `docs/guides/code_architecture.md`

Independent phase-4 review, read against the code on `docs/cleanup`. Paths relative to
`src/xrGame/xrRazom/` unless stated. `NM` = `net/xrr_net_manager.{h,cpp}`, `RPC` = `net/xrr_net_rpc.{h,cpp}`.

## Errors

**E1. `update()`: "Every per-frame module ticker is called from one of these steps"** (§XrrNetManager / `update()`).
`NM` `XrrNetManager::update` calls several things inline, outside any named step: `sync_lua_session_flags()`
and `shroud_reconcile()` before the `game_live` block; inside it `m_pending_restore.tick(...)`,
`send_peer_live_if_settled()`, `xrr_vehicle_tick(this)` and `xrr_mounted_gun_replay_tick()`; after the steps
`XrrPdaSync::update()` / `XrrSquadSync::update()`, the stats sample and the unpause-on-first-peer. So the
vehicle and mounted-gun tickers do not run from a step, and the step list given is not the whole body. Also,
only the six post-block steps take `game_live`; the ones inside the block run under it and take no flag.
Corrected text: "The body is mostly named steps, declared 'in tick order' in the header:
`service_session_lifecycle` (returns false to abandon the tick), the join-flow pull, `shroud_reconcile`,
`maybe_host_auto_start`; then, inside `if (game_live)`, `check_coop_boot_landing`,
`replay_deferred_client_ready`, `replay_deferred_load_level`, `fire_pending_join_notices`, the pending-restore
tick and `send_peer_live_if_settled`, `dispatch_pending`, `drain_mirror_queues`, the vehicle and mounted-gun
replay ticks, `run_frame_polls`; after the block the steps that take `game_live` as a parameter
(`refresh_peer_view_caches`, `run_host_broadcasts`, `flush_host_npc_edges`, `run_peer_physics`,
`tick_peer_world_entry`, `run_player_streams`), then the PDA and squad updates and
`update_connection_health`." and "Most per-frame module tickers run from a step (the container and intent
tickers all from `run_frame_polls`); the vehicle, mounted-gun replay, PDA and squad ticks are still called
inline in `update()`."

**E2. "created in `net/xrr_net_init.cpp`"** (§XrrNetManager, first paragraph).
`NM` `XrrNetManager::instance` creates the object lazily (`if (!s_instance) s_instance = new XrrNetManager()`);
`net/xrr_net_init.cpp` only destroys it (`xrr_net_global_shutdown` → `XrrNetManager::destroy`) and runs
`XrrLink::init_gns`. Corrected text: "One instance for the whole process (`XrrNetManager::instance`, which
creates it on first call, `get`, `destroy`; `xrr_net_global_shutdown` in `net/xrr_net_init.cpp` destroys it)."

**E3. Senders kept for a private-state reason, "each stated in its declaration comment"** (§Writers beside
readers). In `NM` header only `send_peer_live_if_settled` carries such a comment ("it writes m_live_sent,
which has no public setter"). `flush_actor_shots` and `check_peer_save_load_cooldown` are declared bare.
Corrected text: "Senders that stay on the class for a private-state reason: `flush_actor_shots` (the shot
accumulator), `check_peer_save_load_cooldown` (writes the cooldown), `send_peer_live_if_settled` (writes
`m_live_sent`; the only one whose declaration comment says so)." (Or add the two comments in code; not a
guide matter.)

**E4. `dispatch_one` "sets the current sender and sequence … and logs a truncated payload"** (§Inbound
dispatch). `RPC` `XrrRpcDispatcher::dispatch_one` sets `s_cur_recv_ms` and `s_cur_seq` (receive time and
sequence; the sender is a parameter passed through), and logs "Malformed message … (truncated payload)" only
when the reader ran past the end (`!rd.good()`). Corrected text: "It sets the current receive time and
sequence, builds the reader past the type byte, calls `dispatch_typed`, and logs the message as malformed if
the handler read past its end."

**E5. Pre-gate: "`LOAD_LEVEL` / `WORLD_CREATE` / `WORLD_ROWS` wait while a boot is in flight"** (§Inbound
dispatch, stage 1). `RPC` `dispatch_typed`: on a peer with `boot_in_flight()`, `LOAD_LEVEL` is always deferred;
`WORLD_CREATE` and `WORLD_ROWS` are deferred only when a `LOAD_LEVEL` is already held
(`has_deferred_load_level()`); otherwise `WORLD_CREATE` runs inline (the boot hold waits for it). Corrected
text: "On a peer with a boot in flight, `LOAD_LEVEL` is held; `WORLD_CREATE` and `WORLD_ROWS` are held only
behind an already-held `LOAD_LEVEL`, and otherwise run inline because the boot waits for them."

**E6. "The one conversion is explicit, in `xrr_tick_deferred_box_send`"** (§Item and container modules, "Two
kind vocabularies"). Nothing converts between `XrrSnapKind` and `XrrIntentContKind`. `xrr_tick_deferred_box_send`
(`sync/xrr_container_sync.cpp`) re-types a raw `u8` (0 / 1, stored by the `CONTAINER_OPEN` handler in
`net/xrr_rpc_npc_trade.cpp` after comparing against `XrrSnapKind`) back into `XrrSnapKind`
(`kind == 1 ? Corpse : Box`); `XrrIntentContKind` is not involved. The ledger's wording was carried over.
Also the guide never says where `XrrSnapKind` lives: `sync/xrr_container_sync.h`. Corrected text:
"`XrrSnapKind` (`Box`, `Corpse`, `Npc`, `sync/xrr_container_sync.h`) is the open / ready kind byte;
`XrrIntentContKind` (… in `net/xrr_net_rpc.h`) is the intent's. Value 2 means a different thing in each, and
no code converts one into the other; the deferred box send stores a plain 0 / 1 and re-types it as
`XrrSnapKind` in `xrr_tick_deferred_box_send`."

**E7. "Writer and reader of one message sit in one file"** (§Writers beside readers, first bullet). Overstated
against the tree: the `ENTITY_RELEASED` / `NPC_DIED` / `JOIN_ARTIFACT_PATHS` writers are in
`sync/xrr_alife_send.cpp`, their reader is `net/xrr_rpc_alife.cpp`; the `LOAD_LEVEL` / `WORLD_CREATE` /
`SHOW_START` writers are in `net/xrr_net_send_level.cpp`, the readers in `net/xrr_rpc_join.cpp`; the
container-intent and `CONTAINER_OPEN` readers (`xrr_handle_container_intent`, the open handler) are in
`net/xrr_rpc_npc_trade.cpp`, the writers in `sync/xrr_container_intent.cpp` / `sync/xrr_container_sync.cpp`.
The pairing holds per domain module, not per file. Corrected text: "**The destination is the domain module that
parses the message**, so a protocol review finds writer and reader together (`netproto-reviewer` checks the
pair). Usually that is one file (…examples…); some domains split the send half into a sibling TU
(`sync/xrr_alife_send.*` beside `net/xrr_rpc_alife.cpp`, `net/xrr_net_send_level.cpp` beside
`net/xrr_rpc_join.cpp`)." In the item table, the `sync/xrr_container_intent` row should also say its inbound
switch, `xrr_handle_container_intent`, is in `net/xrr_rpc_npc_trade.cpp`; and in §Inbound dispatch stage 1 the
`(net/xrr_rpc_npc_trade.cpp)` parenthesis should cover both `xrr_handle_container_intent` and
`xrr_handle_trader_intent`.

**E8. Routing table, `send_up_or_fanout`, `route_any_to_any`: "host fans out (excluding an originator)"**.
`NM` `XrrNetManager::send_up_or_fanout` takes no originator and calls `send_rpc_all` (Ready, everyone);
only `route_any_to_any` excludes `originator`, and with `include_joining` it reaches `Connected`. Corrected
text: "`send_up_or_fanout`: host `send_rpc_all`, peer sends up. `route_any_to_any`: host fans out excluding the
originator (Ready, or Connected with `include_joining`), peer sends up. Both reach the host through
`send_to_host_reliable`, so there is one peer → host lane."

## Losses

**L1. "`XrrNet()` is split by domain, not renamed"** (separation-plan ledger §3: a default bucket refills; only
owners hold). Not in the guide. Proposed, in §Decisions that stand after "Hand out owned objects":
"**Lua facades split by domain owner, never renamed.** `XrrNet()` keeps session, connection and config;
anything else goes to the facade of the module that owns it (`XrrMcm()`, `XrrPda()`, `XrrPlayers()`). A
renamed catch-all would refill the way `XrrNet()` did."

**L2. Why the three un-reset fields are not reset** (cleanup-plan ledger §3). The guide says
"deliberately not reset" with no reason. Proposed, same sentence in §`end_session()`: "…are deliberately not
reset: a 3 s anti-spam window, the drawn-marks state that `set_draw_player_marks` acts on as an edge, and the
per-frame dedup key."

**L3. Private members reached through named forwards** (step-2 ledger §2, `XrrLink` bullet). `m_rpc` and
`m_link` are reached from outside only through `poll_boot_message`, `requeue_superseded_boot`,
`close_peer_conn`, each commented with "(… is private)". Optional; proposed one line in §XrrNetManager after
"What it owns": "`m_rpc` and `m_link` stay private; the few outside needs go through named forwards
(`poll_boot_message`, `requeue_superseded_boot`, `close_peer_conn`), each commented with the reason."

**L4. `is_join_complete` is true with no session** (state-of-the-code F7 residue, in the `NM` header comment
"Always true solo and on the host"). Minor; add "(true solo and on the host)" after `is_join_complete` in the
Known-gaps predicate list, since it is exactly the kind of trap that bullet warns about.

No other ledger §3 decision or §4 open item is missing: the retired Step 1, the dropped refusal-gate
questions (user confirmed), the test-seam line, the no-dual-model-flag decision and the world-entry phase line
are all handled as decided.

## Nits

**N1.** `s_pending_props` sits under **Dead code**; it is live code that is never cleared (a leak), not dead.
Move it to "Lifecycle untidiness". Its apply is guarded by two drops, not one: a missing CSE and a section
mismatch (`xrr_tick_pending_item_props`).

**N2.** The `ITEM_INTENT` op switch is listed under "Pre-gates"; it is routing, not a gate. Make it its own
item between stage 1 and stage 2.

**N3.** Routing table: `relay_player_state_to_all_except` takes no reach and is always `Connected`;
`relay_raw_reliable_except` defaults to `Connected` but takes a reach, and with `World` it closes a not-ready
peer whose send failed, like `send_rpc_world`. "Connected by default" fits only the second.

**N4.** "Two rules hold inside `lua_news_scope`, both commented there": only the `lua_error` rule is commented
in `lua_news_scope`. The traceback handler has its own comment, and nothing in `net/xrr_net_script.cpp`
mentions `CScriptEngine::lua_pcall_failed`. Also, `lua_pcall_failed` fatals under `#if !XRAY_EXCEPTIONS`
(`xrServerEntities/script_engine.cpp`), which is the `/EH-` build; say "in builds without
`XRAY_EXCEPTIONS`" or keep `/EH-` but drop "both commented there".

**N5.** The first example under "Writers beside readers" is the goodwill hook, whose writer is still
`XrrNetManager::send_peer_goodwill` (a Known gap). Lead with teleport or mutant loot instead.

**N6.** Save/load bridge list in Known gaps omits `xrr_on_alife_save`, which is also defined in
`mirror/xrr_mirror_registry.cpp` (`core/xrr_engine_bridge.h` declares it).

**N7.** `XrrRpcDispatcher::m_mutex` gap: "whether a worker reads `queue_size` is not checked" can be
sharpened: the only `queue_size()` caller is the log line in `XrrNetManager::set_game_loaded` (main thread),
and `enqueue` is called only from `pull_inbound_messages`. Separately, the comment above
`xrr_make_join_flow_table` in `RPC` .cpp still says "enqueue() may call it off the main thread". That is a
stale code comment, a code_issues item, not a guide one.

**N8.** Level teardown omits some work: `reset_level_state` also drops the dummies' deferred equipped state and
clears `m_pending_restore`; `on_level_objects_removed` also resets zone state, possession settles and
monster-ability effects, and forces the Lua flags. Fine to omit, but say "among other things".

**N9.** Chronology and provenance wording: "whose binds now cover", "The move renamed
`xrr_force_destroy_object(u16)`…", "This replaced keeping slot numbers stable as a policy, and with it the
retired-slot placeholders", "The hold redesign removed the motivation", "The user has seen stale state of this
kind in play". Suggested replacements: "whose binds cover"; "`xrr_destroy_client_object` is not named
`xrr_force_destroy_object` for that reason: the bridge already declares
`xrr_force_destroy_object(CObject*, const Fvector&)`"; drop the "This replaced…" sentence; "One explicit state
is a possible future improvement, to be made only if it proves to help"; "Stale state of this kind has been
seen in play."

**N10.** Counts that will rot: "Six per-domain dispatchers" (three times), "at least seven" reset seams,
"About a dozen modules", "Seven more stay". The dispatcher count is the one most likely to change. Name the
dispatchers once and refer to "the per-domain dispatchers" elsewhere. "Seven more" can become "The rest" since
the list follows.

**N11.** CLAUDE.md overlap: the decision "The message table has no value column…" restates CLAUDE.md "Message
protocol" (no wire value, reordering free, payload change needs the bump). Cut it to the one fact CLAUDE.md
lacks: it replaced a stable-numbers policy, or drop it and rely on §The message table. The other
CLAUDE.md references are one-sentence recaps plus a link, which is fine.

**N12.** The `XrrWorldEntry` vs `XrrPendingJoin` faction rationale ("the engine's `ChangeLevel` path clears the
target before the new level's `on_game_load` reads the faction") has no code comment in `net/xrr_world_entry.h`.
Only `join_health` and `join_died` carry their staggered-lifetime reasons there. Fine as guide text; note that
it is unanchored.

## Code edits (four files): comment-only and true

- `xrEngine/xr_object_list.cpp` `CObjectList::net_Unregister`: comment shortened; the guard is unchanged
  and the text is accurate.
- `xrGame/Missile.cpp` `CMissile::peer_activate_throw`: the caller is now named `MirrorRegistry::drain_pending_grenades`.
  This is true (`mirror/xrr_mirror_spawn.cpp`).
- `NM` header: `send_peer_live_if_settled`'s reason is now "writes m_live_sent, which has no public setter".
  This is true, since only the getter `peer_live_sent()` exists. The stale "reads m_live_sent" line above
  `send_peer_goodwill` was removed, and that matches the guide listing it as a Known gap.
- `net/xrr_rpc_join.cpp` `XrrWorldEntry::reset`: "Deliberately kept" became "Kept once booted". This is true,
  because `m_coop_boot_latch` is cleared a few lines up when an auto-rejoin was queued.

No code line changed in any of the four.

## Confirmed

Read and found right:
- The engine boundary: `x_ray.cpp` is the only non-bridge include (`xrr_net_init.h`, declaration-only), and no
  header includes `xrr_net_manager.h`.
- The owned-by-value list, `m_link` declared last with the reason in its comment, and the dummy registry
  `friend`.
- No thread, atomic or mutex member on the class.
- `lua_state()` resolves the VM on every call.
- `sync_lua_session_flags` writes only on change, and is forced from `enter_session`, `end_session`,
  `set_game_loaded(true)` and `on_level_objects_removed`.
- `game_live` is computed once.
- `end_session`: the guard is `!is_session_active() && !has_parked_lost_conn()`, then the lost-connection
  salvage, then the five steps in the stated order with the stated reason, then `sync_lua_session_flags(true)`,
  then the unordered tail. `request_session_reset` runs the teardown from `service_session_lifecycle`. The
  three fields are indeed not reset.
- The two teardown phases and their engine call site (`Level_network.cpp` `CLevel::remove_objects`). The raw
  `m_game_loaded = false` is in `on_host_level_change`.
- Every row of "What moved off the manager":
  - `XrrLink` and its drains.
  - `XrrHostTransition`: a file static, `XRR_TRANSITION_SETTLE_MS`, `abort()` from `xrr_level_change_refused`
    and the peerless path. `host_broadcast_settling` is the one wrapper.
  - `XrrWorldEntry` (a file static in `xrr_rpc_join.cpp`) and `XrrPendingJoin`'s fields.
  - The `xrr_peer_report` functions, `xrr::nethealth`, and `xrr_player_sync_state()` (a file static returning
    a mutable reference).
  - Teleport (`XrrTeleportWire`, `xrr_teleport_sync_reset` in `end_session`).
  - The proxy free functions and the `s_host_actor_wire_id` static.
  - The level writers.
  - `xrr_script_register` with a single `module(L)`.
- `XrrReach` semantics in `ready_conns`, the scratch buffer, and which primitives count in RPC stats:
  - `send_to_host` goes through the static dispatcher sends and is counted.
  - `send_raw` relays are not counted.
  - `xrr_player_sync_send_full` hand-rolls a `SendMessageToConnection` and is not counted.
- `XrrRpcDispatcher::send_*` are static, and `xrr_send_hello` uses them.
- The bridge-named writers and their files.
- The six chained dispatchers, the residual switch, and the `NPC_EDGE_BATCH` inner switch.
- `ITEM_INTENT` op routing is correct apart from the file attribution (E7).
- The message table:
  - `XRR_MSG(name, jf, s)`, with no include guard and the `__INTELLISENSE__` stub.
  - Four expansion sites as named.
  - `static_assert`s: at least 100 rows, unique short names, `HELLO == 0`.
  - The hash is FNV-1a over `#name` only. It is sent after the config fingerprint, and a mismatch is rejected
    with `ui_xrr_version_mismatch`.
  - `by_type[256]`.
  - `/Zc:preprocessor` is absent from the project files.
- The reflexive guards: the names, files, the depth counters `s_news_*_depth`, the Lua entry points, and the
  `lua_error` placement.
- The item and container file map matches the post-snapshot-channel tree:
  - `CONTAINER_OPEN` → `CONTAINER_READY` with money, and config only for an NPC.
  - The `xrr_item_facts_clear` cascade.
  - `host_session()`.
  - The `xrr_force_destroy_object` Lua bind goes through the gated wrapper.
  - The 2 s TTLs: `SUPPRESS_TTL_MS`, and 2000 in the intent map.
  - `xrr_tick_intent_takes` returns early.
  - `xrr_container_kind` is commented as answering Corpse for a dead avatar.
  - The forward declaration in `xrr_item_facts.h`.
- Known gaps:
  - The seven senders, and that `send_peer_goodwill`'s inputs all have public accessors, with
    `xrr_relation_sync.cpp` as its only caller.
  - The save/load bridge functions in `xrr_mirror_registry.cpp`.
  - The `XrrNet` strays: exactly the six listed.
  - The `OnlineBulkAccumulator{ *this }` back-reference.
  - `PeerView` is read only by the mirror registry.
  - `xrr_world_objects_clear` and `xrr_world_objects_reset_maps` have identical bodies.
  - `xrr_physics_sync_reset` also resets telekinesis.
  - The modules reset by both paths (13).
  - The four dummy containers.
  - `save_load_notify_pending` has no caller.
  - `s_pending_props` is cleared by neither clear, with a 120 s deadline.
  - Stream ordering:
    - The bulk, physics and corpse streams have ordering guards.
    - `HELI_STATE` uses receive-time stamps.
    - `VEHICLE_STATE` has a queue-age drop only.
    - Nothing ordering-related was found for `PLAYER_STATE`, `ARTIFACT_POS` or `MOUNTED_GUN_STATE`.
  - `XRR_AMORT_CAP`.
  - `xrr_client_alife_create_blocked`.
  - There is no `XrrSendChannel` or `INetManager`, and the settings and console have no legacy toggle.
- Links:
  - Every relative link resolves: `../../CLAUDE.md`, `../engine/threads-timing.md`, `../engine/networking.md`,
    `quest_task_sync.md`, `item_sync.md`, `world_sync_objects.md`.
  - Every `#anchor` matches a `##` heading.
  - The CLAUDE.md section names cited exist.
  - `netproto-reviewer` exists in `.claude/agents/`.
- There are no line numbers and no commit references in the guide.
- Nothing from `xrr_live_session_385427c39` appears in it.
