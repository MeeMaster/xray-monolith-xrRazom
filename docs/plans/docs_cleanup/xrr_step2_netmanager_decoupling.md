# Ledger: docs/designs/architecture/xrr_step2_netmanager_decoupling.md

Package C, target `docs/guides/code_architecture.md` (new). Paths relative to `src/xrGame/xrRazom/`.
`NM` = `net/xrr_net_manager.{h,cpp}`. Checked against the tree on `docs/cleanup`, 2026-10-30.
Context read: `docs/designs/architecture/xrr_manager_separation_plan.md` (§2b re-filed the senders
this doc refused to move; §2c and steps 1-5 went further) and ADR-001.

## 1. Verdict

**FOLD → `guides/code_architecture.md`, then delete.** Everything in §3 landed (C0 `347c35fc8`,
C1 `e393e0ec7`/`f6f201d88`, C7 `3530f986c`), and the tree then went well past it: the separation plan's
steps 1-5 (PR #49: `XrrHostTransition`, `XrrLink`; `XrrWorldEntry` `602e3aed8`), §2b sender re-filing
(PR #51 `7643e1e63`) and §2c re-export removal + XrrMcm/XrrPda facades (`83af2783b`). So the doc's
*verdicts* on K1/K2/K4/K5/guards/§4.4 are mostly **reversed by the code**; only the negative results that
still bind (§4.1, §4.2, §4.3, the singleton, "no INetManager") are worth folding as decisions. Every §7
finding is closed. The §9 K5/Step 1 gap is the one live remainder (ADR-001 Step 1, already there).
The regrowth baseline it asked to re-measure: sender-shaped out-of-line `XrrNetManager::` defs by its
regex (`rpc_|send_|relay_|broadcast_`) = **23 today** (121 at `f2aec5090`); of those 14 are routing
primitives / `send_final_peer_reports`, 8 are domain senders (see §4).

## 2. Facts to fold

### What `XrrNetManager` is now
- One process-lifetime singleton, Lua `XrrNet()`; `get()` / `instance()` (`NM` `XrrNetManager::get`,
  `instance`). **[CLAUDE.md]** (Runtime topology). ~442 `XrrNetManager::get()` sites, all under
  `xrRazom/`; `xrr_net_manager.h` is included by 88 files, **all `.cpp`, no header**. No engine file
  outside `xrRazom/` reaches the class in code (only comments in `MainMenu.cpp`, `Missile.cpp`); the engine
  sees only `core/xrr_engine_bridge.h` **[CLAUDE.md]** (Engine injection pattern).
- It is a **composition root + session sequencer**, not a feature owner. Owned members (`NM` private
  section): `m_players` (`XrrPlayerManager`), `m_peer_db`, `m_rpc` (`XrrRpcDispatcher`), `m_ai_broadcast`,
  `m_phys_broadcast`, `m_corpse_broadcast`, `m_online_bulk` (`OnlineBulkAccumulator{*this}`), `m_mirrors`
  (`MirrorRegistry`), `m_dummies` (`XrrPlayerDummyRegistry`), `m_pending_join` (`XrrPendingJoin`),
  `m_pending_restore` (`XrrPendingRestore`), `m_link` (`XrrLink`). Each is handed out whole by one accessor
  (`mirrors()`, `peer_db()`, `get_player_manager()`, `dummies()`, `pending_join()`, `pending_restore()`,
  `online_bulk()`, `ai_broadcast()`, `phys_broadcast()`, `corpse_broadcast()`) — no per-method
  re-export forwards.
- Its own state is a handful of session flags: `m_is_host`, `m_game_loaded`, `m_live_sent`,
  `m_host_directed_level_change`, `m_peer_chain_window`, `m_peer_save_load_cooldown_ms`, actor-shot
  accumulator (`m_pending_actor_shots`, `note_actor_shot`, `flush_actor_shots`), `m_sched_peer_views`
  (`PeerView`, `refresh_sched_peer_views`), `m_show_marks`, `m_pending_join_notices`, `m_pending_error`,
  `m_lua_flags` (`sync_lua_session_flags`).
- Its biggest external job is answering "who am I": `is_host()` (~415 call instances) and
  `is_session_active()` (~157) dominate all calls on it.
- **Routing primitives are the public contract** (`NM`, block "Routing primitives"): `send_rpc_all`,
  `send_rpc_to`, `send_rpc_to_conn`, `send_rpc_all_incl_joining`, `send_rpc_world`,
  `send_rpc_world_to_conn`, `send_rpc_to_conn_unreliable`, `send_rpc_all_unreliable`,
  `send_to_host_{reliable,unreliable}`, `relay_player_state_to_all_except`, `send_rpc_all_except`,
  `relay_raw_reliable_except`, `send_up_or_fanout`, `route_any_to_any`, plus `ready_conns`. Reach is a
  typed enum `XrrReach { Ready, World, Connected }` (`NM`): `Ready` = peers past CLIENT_READY, `World` adds
  world-subscribed not-ready peers (row-built world), `Connected` adds every joining peer. `ready_conns`
  returns a **main-thread static scratch buffer** overwritten by the next call (stated in its declaration
  comment). `send_to_host_*` now go through `XrrLink::send_to_host` (dispatcher, stats-counted); the two
  `relay_*` bypass the dispatcher (already-framed packet, counted on the way in).
- `route_any_to_any(type, payload, originator, include_joining)` = host fans out (excluding the
  originator), peer sends up; external callers in `net/xrr_rpc_join.cpp` (info portions,
  `TRANSITION_PENDING`) and `net/xrr_rpc_world.cpp` (`SCRIPT_EVENT`).

### What moved off it, and where (all checked)
- **Senders → domain modules** (filing rule) **[CLAUDE.md]** (Message protocol → Adding a message, step
  2). Shape: `void xrr_<domain>_<verb>(XrrNetManager* mgr, …)` in the module that owns/reads the message,
  e.g. `sync/xrr_alife_send.h` (`xrr_alife_send_entity_released`, `xrr_alife_send_npc_weapon_change`,
  `xrr_alife_send_artifact_paths`), `sync/xrr_teleport_sync.h`, `net/xrr_rpc_join.h`
  (`xrr_join_send_character_select`), `net/xrr_item_intent_send.h` (`xrr_item_intent_pickup`,
  `xrr_item_intent_give`, `xrr_item_intent_gift_section`). Passing `XrrNetManager* mgr` as first parameter
  is the established idiom (~141 `XrrNetManager* mgr` params in headers). The criterion §2b used, and the
  one the code reflects: **the writer lives beside the TU that parses the message** (per-domain readers
  `net/xrr_rpc_world.cpp`, `xrr_rpc_pda.cpp`, `xrr_rpc_alife.cpp`, `xrr_rpc_player_sync.cpp`,
  `xrr_rpc_join.cpp`, `xrr_rpc_npc_trade.cpp`, `xrr_rpc_npc_hit.cpp`, `sync/xrr_relation_sync.cpp`, …;
  each exposes `bool xrr_dispatch_<domain>_msg(...)` — e.g. `xrr_dispatch_world_msg`,
  `xrr_dispatch_join_msg` — "false = the message is not ours").
- **The old send TU is gone**: `net/xrr_net_manager_send.cpp` no longer exists; what remained (the
  ITEM_INTENT domain) is `net/xrr_item_intent_send.{h,cpp}`, free functions + file statics.
- **`XrrSendChannel` deleted**; `OnlineBulkAccumulator` (`sync/xrr_online_bulk.h`) takes
  `XrrNetManager&` (ctor `explicit OnlineBulkAccumulator(XrrNetManager& mgr)`); `NM` has no base class and
  no virtuals.
- **Teleport is its own module** `sync/xrr_teleport_sync.{h,cpp}`: `XrrTeleportWire` (write/read pair
  side by side), `xrr_teleport_send_all` (host), `xrr_teleport_send_request` (peer → host),
  `xrr_teleport_handle_request`, `xrr_teleport_apply_filtered`, file-static `TeleportDedup s_dedup`, and
  `xrr_teleport_sync_reset()` called from `XrrNetManager::end_session`. The worked example of "a complete
  domain gets a file". Lua binds moved to `XrrPlayers()` (`SendTeleportAll`, `SendTeleportRequest`,
  `net/xrr_net_script.cpp`).
- **Peer report** (rank/rep, stats blob, condition blob, peer vars) → `sync/xrr_peer_report.{h,cpp}`
  (`xrr_peer_progress_poll`, `xrr_handle_peer_progress`, `xrr_peer_stats_set`, …,
  `xrr_peer_report_session_reset`). **Not** `relation_sync` as ADR-001 says (§5).
- **Connection health** → `net/xrr_net_health.{h,cpp}`, `namespace xrr::nethealth` (`clear()` at
  `end_session`); the manager keeps only `update_connection_health`.
- **Player sync state** → file static behind `xrr_player_sync_state()` (`player/xrr_player_sync.h`,
  `XrrPlayerSyncState`), reset by `xrr_player_sync_reset`.
- **Item-condition cache** left the class (`xrr_item_condition_cap_clear` at `end_session`).
- **The GNS link** → `class XrrLink` (`net/xrr_link.{h,cpp}`): sockets (`XrrServer`/`XrrClient` via
  `xrr_net_sockets.h`), poll thread (`poll_loop`, `m_poll_thread`), the handoff mutex
  `m_handoff_mutex` + atomics (`m_pending_client_connected`, `m_pending_session_lost`,
  `m_pending_lost_conn`, `m_pending_join_steam64`, `m_pending_hello_conn`), `m_nickname_hello` snapshot,
  `send_to_host`, `close_session`, `drain_lost_connection`. Header comment: "Everything the poll thread and
  the GNS / Steam callbacks reach is a member here." `NM` has no `std::thread/atomic/mutex` member.
  `m_link` is **declared last** in `NM` so its ctor (which starts the poll thread) runs after every sibling
  and its dtor joins before any sibling dies (declaration comment). `XrrRpcDispatcher` stays on the
  manager (dispatch, not transport); private `m_rpc`/`m_link` are reached only via named forwards
  (`poll_boot_message`, `requeue_superseded_boot`, `close_peer_conn`), each commented with the reason.
- **Host transition** → `struct XrrHostTransition` (`net/xrr_host_transition.h`, defined in
  `net/xrr_net_level_change.cpp`), a **TU static** reached through `xrr_host_transition()`, *not* a manager
  member: `begin`, `on_level_live`, `abort`, `in_flight`, `settling`, `defer_client_ready` /
  `take_deferred_client_ready`, `drop_conn`, redirect counters, save-load notify queue
  (`XrrPendingSaveLoadNotify`), `consume_peerdb_keep_live`, `reset_for_level`, `reset`
  (`xrr_host_transition_reset` from `end_session`'s `reset_session_modules`). Settle constant
  `XRR_TRANSITION_SETTLE_MS = 750`.
- **Peer world entry** → `struct XrrWorldEntry` (`net/xrr_world_entry.h`), via `xrr_world_entry()`: join
  health/died/relocated, pending faction, host eco tier, boot latches (`clear_boot_latches`),
  `arm_show_connecting`, `reset_for_level`, `xrr_world_entry_reset`.
- **The two reflexive guards** left: `xrr_applying_remote_info_portion()` (`net/xrr_rpc_join.h`) and
  `XrrAchievementSync::applying_remote()` (`sync/xrr_achievement_sync.h`) — each owned by the module whose
  handler sets it.
- **Lua facades split by domain** **[CLAUDE.md]** (the accessor table): MCM → `XrrMcm()`, actor PDA
  (achievement/route/encyclopedia senders, `IsApplyingRemote*`, `BlockInfoPortion`) → `XrrPda()`, teleport →
  `XrrPlayers()`. The manager's 17-ish raw member-pointer binds now cover session/connection only
  (`IsHost`, `Connect`, `SetGameLoaded`, `Update`→`tick`, `EndSession`, `Set/Pending/ClearPendingError`,
  `Set/PeerChainWindow`, `GetNickName`).

### Lifecycle shape
- `update()` is a sequence of named steps, declared "in tick order" in `NM`:
  `service_session_lifecycle`, `maybe_host_auto_start`, `check_coop_boot_landing`,
  `replay_deferred_client_ready`, `replay_deferred_load_level`, `fire_pending_join_notices`,
  `drain_mirror_queues`, `run_frame_polls`, `refresh_peer_view_caches`, `run_host_broadcasts`,
  `flush_host_npc_edges`, `run_peer_physics`, `tick_peer_world_entry`, `run_player_streams`; `game_live` is
  computed once and passed, never recomputed (a dispatch can flip `m_game_loaded`).
- `end_session()` is **re-entrant**: returns early unless a session is active or `XrrLink` has a parked
  lost connection (`has_parked_lost_conn`); then in order `send_final_peer_reports`,
  `notify_and_close_peer_links` (SESSION_RESET, `OnSessionEnd`, peer-only `XrrMcmSync::reset`,
  `m_link.close_session`), `reset_session_flags`, `reset_session_modules` (~35 named module resets, must
  run before the maps clear), `reset_owned_subsystems`, then a block of unordered module resets. Header
  comment: "end_session()'s steps, in teardown order".
- `lua_state()` is **never cached**: resolves `ai().script_engine().lua()` per call (`NM`
  `XrrNetManager::lua_state`; declaration comment "Never cache it: the engine re-creates the VM on every
  new game and load").
- Level teardown is two-phase (`reset_level_state`, then `on_level_objects_removed` after every CObject
  dies) **[CLAUDE.md-adjacent: `docs/engine/threads-timing.md` / ADR "four scopes"]**.

### Container-sync split (no source here; checked for the guide)
- `sync/xrr_container_sync.{h,cpp}` keeps the snapshot channel, the reconcile with the deferred-props
  queue, the UI refresh (`xrr_schedule_container_refresh`), the deferred snapshot sends.
- `sync/xrr_container_intent.{h,cpp}` holds ITEM_INTENT's container ops: peer routing seams, the
  frame-coalesced TAKE batch, PUT notify, the in-transfer suppression map; host resolve/apply. Wire kind is
  the typed `enum XrrIntentContKind : u8`; the resolver is public as `xrr_held_item_by_id`. The send half of
  ITEM_INTENT for owned items is `net/xrr_item_intent_send.*`. Split was a pure move (`83f170b83`,
  PR #80, issue #76: the container TU had become "the home of every container-adjacent concern").

## 3. Decisions worth keeping

- **No `INetManager`, no sender class, no grown send interface** (§4.3; ADR-001 "Explicitly not doing").
  All senders share one state set (the routing state), so a "weather sender" and a "quest sender" are
  indistinguishable by state; they separate by *module*, a filing question. Evidence of the cost:
  `XrrSendChannel` got zero uptake in 3.6 months and only 16 of 112 senders fit its four virtuals.
- **No interface with one implementation.** `XrrSendChannel` was deleted rather than grown; `XrrLink` is a
  concrete class with one instance.
- **Split by state ownership / domain, never by architectural layer** (handoff anti-patterns; §2 "Fact 1").
  Measure success by "can the cluster's state and logic be named, does the split make a defect class
  impossible" — not line or method count.
- **A complete domain gets its own file; orphan fields do not** (ADR-001 Step 2 clause, teleport as the
  worked example). New module = logic + serializer + wire pair + state travelling together.
- **`update()` / `end_session()` are a cross-cut, not a responsibility** (§4.1): they touch most state by
  construction; extracting them means extracting everything. The code's answer was to name their steps,
  not move them.
- **Join and level change are one cluster** (§4.2): a transition is implemented as a re-join; the latches
  are written by both. (The code kept this: `XrrHostTransition` + `XrrWorldEntry` are split by *role*
  — host vs peer — not join vs transition.)
- **A disconnect is inherently cross-cluster** (§4.2: `drain_pending_disconnects` touches link, players,
  peer db, broadcasters, proxy release). Still on the manager.
- **The singleton stays**; passing `XrrNetManager*` is a filing/explicitness choice, not decoupling (§3.5).
- **Migration commits are behaviour-neutral moves**: no wire change, no Lua-visible change, "no fixes
  riding along — a migration that is also a fix is neither" (handoff Constraints); review by diff under a
  stated transform (prefix dropped / `mgr->` inserted). Fixes (teleport reset, `end_session` guard, `m_L`)
  landed as their own commits.
- **Gate state-moving commits with a second world entry** (§6): a migration slip in reset code is silent
  until re-entry.
- **Sender relocation: the code reflects §2b's re-open, not §4.4's kill.** §4.4's grounds were a no-build
  static review gate and a state-owning destination criterion; §2b used the reader TU as destination and a
  build + in-game gate per domain commit. Keep for the guide only as: "the destination is the TU that
  parses the message."
- **Private-state touches by a moved sender take an equivalent public route, stated in the commit**
  (`rpc_entity_offline` kept its per-peer loop through `send_rpc_to_conn`, ungated; `rpc_peer_npc_killed`
  waited until `send_to_host_reliable` and `m_rpc` were the same code). Lesson: a "neutral" substitution
  can change gating (`send_rpc_all` adds the `is_ready` filter).

### Candidate: no dual-model session flag

Recommend folding it. The source is `docs/designs/ids/xrr_track_b_possession.md` §8 (now deleted; text at
`c61513f02`). Its parent, `xrr_shared_id_space.md` §8 risk 4, proposed running the possession rewrite "with
both models coexisting behind a session flag during test". Track B turned that down: "both-models-behind-a-flag
doubles every seam in the mod's most-patched flows". Concretely, the possession migration replaced four verb
channels (world item, container, trade, PeerDb) that destroyed an item and minted a new one with a single
parent transfer of the one host-id entity (`xrr_transfer_item`). Behind a flag, each of those seams would
carry two implementations and a branch: peer drop, pickup, container take/put, trade buy/sell, death loot,
PeerDb restore and avatar materialise, and the `flCanSave` toggles. Their messages would also need both
readers on the wire. The flag would become state that host and peer must agree on per session, so one more
thing could desync. A bug could then hide in the interaction between the models, which neither model alone
would show. The complexity risk 4 warned about would have been caused by the safety net itself. The plan
instead used one branch with a gated commit per stage. Each stage removed its dead machinery in the commit
that replaced it, the game stayed fully playable after every stage, and the rollback unit was a `git revert`.
Git shows the plan held: `c9cfc224d` (Stage 0) through `503fe5706` (Stage 4), with "WORLD_ITEM_LINK_LOCAL
retired" in `e4c9eb336`, and wave 6's "the relays retire" (`22e05e896`) and "the strip retires"
(`ca235ce1c`). No xrRazom legacy or `use_new` toggle exists in `console_commands.cpp` or
`core/xrr_settings.h`. Other refactors followed the same rule as pure moves: `XrrSendChannel` deletion, the
container split, the R1–R11 sender re-filing. Wording for the guide: "Migrations are hard cut-overs on a
branch, one gated stage per commit, each deleting what it replaces. They are never two models behind a
runtime flag."

## 4. Open items

| Item | Code confirms open? | Home |
|---|---|---|
| K5 defect class: per-module resets are still hand-listed in `end_session` (`reset_session_modules`, ~35 calls; plus `reset_level_state`); ADR-001 Step 1 (declared lifecycle table, `core/xrr_subsystem.h`) not built | yes (no `xrr_subsystem.h`) | ADR remainder (already Step 1) |
| Filing-rule residue: 8 domain senders still on the class. `send_peer_live_if_settled` / `send_peer_goodwill` (read `m_live_sent`) and `flush_actor_shots` (actor-shot accumulator) are justified. **`rpc_sleep_request`, `rpc_sleep_begin`, `send_peer_quicksave_request`, `send_peer_load_last_save_request`, `broadcast_game_saved`, `send_client_ready`** touch no manager-private state (only `is_host()`, `get_my_snetid()`, `send_*`, `m_link.is_peer_connected()` = `is_connected_to_host()`), and their declarations carry no "On the manager: reads …" comment | yes | guide Known gaps + §8 question |
| Related placement: save/load bridge functions (`xrr_broadcast_game_saved`, `xrr_send_peer_load_last_save_request`, `xrr_on_alife_save`) live in `mirror/xrr_mirror_registry.cpp`, not a save/session module (package S handoff) | yes (per S ledger) | same question |
| `XrrNet()` still holds a few non-session binds: `ResyncDifficulty`, `PackI18nText`/`UnpackI18nText`, `SetClientCreateGate`, `PendingJoinFaction`, `HostEcoTier`. §2c C4's named ten are gone, so the separation plan's "C4 open" is stale | yes | guide Known gaps (one line); ADR remainder note |
| Regrowth re-measure: 23 sender-shaped defs by the doc's regex (baseline 64 / 121). The rule held | — | guide (one sentence) |
| `XrrPlayerSyncState` write surface relocated not narrowed (ADR-001 Step 2 item 7) | yes (`xrr_player_sync_state()` returns a mutable ref) | ADR remainder (already there) |
| `peers()` is host-only (F11 trap): the teleport guard in `xrr_teleport_send_all` is host-gated, so correct there | n/a | drop |
| §9 "148 lua adapters audited member-wise not method-wise" | moot after §2b/§2c | drop |
| Memory `project-architecture-adr.md` ("Step 2 implemented; Step 1 proposed; Step 3 proven, not built; wire-symmetry audit owed") | consistent with code: no `core/xrr_subsystem.h`, ADR Step 3a/3b unchecked. `project-step1-lifecycle-design.md` also consistent. No memory cites the datapack, the handoff or `385427c39` | no change |

## 5. Contradictions (ids C3-n, also in `contradictions_C_3.md`)

- **C3-1** §4.4 "sender relocation killed" + §3.5 "K2 stays" vs code: re-filed (PR #51); 8 domain
  senders remain. Code right.
- **C3-2** §3.5 "K4 not even grouped into a nested struct" vs code: `class XrrLink` owns all of it. Code
  right (later plan).
- **C3-3** §3.5/§9 "K5 cannot split, has no destination" vs code: `XrrHostTransition` +
  `XrrWorldEntry`, split by role. Code right (the defect class itself is still open, §4).
- **C3-4** §3.5 "two reflexive guards stay on the manager, no owner" vs code:
  `xrr_applying_remote_info_portion()`, `XrrAchievementSync::applying_remote()`.
- **C3-5** §3.5 owned sub-objects list (`m_client`, `m_server`, `m_npc_inv_queue`) vs code: client/server in
  `XrrLink`; `XrrNpcInventoryQueue` gone; `m_dummies`/`m_pending_*`/`m_link` present.
- **C3-6** §7.1 teleport dedup never reset vs code: `xrr_teleport_sync_reset()` in `end_session`.
- **C3-7** §7.2 `m_pending_save_load_notify` touched by no lifecycle root vs code:
  `XrrHostTransition::m_save_load_notify`, cleared in `reset()` and by `clear_save_load_notify`.
- **C3-8** §7.3/§9 `m_L` never reset vs code: no cache at all; `lua_state()` resolves per call.
- **C3-9** §7.4 `route_any_to_any` zero external callers vs code: 6 external call sites
  (`xrr_rpc_join.cpp`, `xrr_rpc_world.cpp`); `ready_conns` is now public with the scratch-buffer warning in
  its comment.
- **C3-10** §7.5 mutex comment 130 lines from `m_nickname_hello` vs code: both in `XrrLink`, adjacent.
- **C3-11** §7.6 eleven senders "in name only" vs code: free functions in `sync/xrr_alife_send.h` etc.
- **C3-12** §3.2 rule text "never `xrr_send_*` / `xrr_relay_*` / `xrr_on_*`" vs CLAUDE.md now: domain-first
  preferred, `xrr_send_<domain>_*` "equally established", only bridge-name collisions forbidden. CLAUDE.md
  is the live rule.
- **C3-13** §1 premises (71 TUs include the header, 401 `get()`, 85 `mgr` params, 198 defs, 1,244-line
  header) — drift: 88 / ~442 / ~141 / ~86 defs / 355-line header. Not for the guide except as "small".
- **C3-14** (ADR-001, not this doc) Step 2 "peer progress/stats/condition → `sync/xrr_relation_sync.*`" vs
  code: `sync/xrr_peer_report.*`. ADR Step 2 item 8 "leave `XrrNet()` untouched" vs XrrMcm/XrrPda split.
  ADR Open item 1 names `xrr_net_manager_send.cpp` (gone). ADR Open item 2 (`m_player_sync` public?)
  answered: left the class.
- **C3-15** (separation plan, not this doc) step 4 says `XrrHostTransition` is "owned by `XrrNetManager` as
  one member" vs code: TU static behind `xrr_host_transition()`. §2c "C4 open" vs code: done.
- **C3-16** `docs/designs/architecture/xrr_gns_lane_separation.md` still discusses `XrrSendChannel` (it
  says "was nominated", i.e. already updated) — fine; `docs/README.md` row describes this doc correctly as
  implemented. No action beyond the deletion's link sweep.

## 6. Code comments

- `Missile.cpp`, comment above `CMissile::peer_activate_throw`: "Called from
  XrrNetManager::drain_pending_grenades" — true caller is `MirrorRegistry::drain_pending_grenades`
  (`mirror/xrr_mirror_spawn.cpp`). Same in `Missile.h` (`peer_activate_throw` declaration comment says
  "called from drain_pending_grenades", fine).
- `NM` `end_session` declaration comment "Idempotent." — now true (re-entrancy guard). OK.

## 7. Suspected code defects

None new from this source. (All §7 findings closed in code.)

## 8. Questions for the user

1. The five sleep/save senders + `send_client_ready` stay on `XrrNetManager` though they read no private
   state. Is "the reader is inline in the main dispatch switch" an intended exception to CLAUDE.md's filing
   rule (then the rule should say so), or are they owed a move (with the save/load bridge functions out of
   `mirror/xrr_mirror_registry.cpp`)?
2. Fold "no dual-model session flag" as a guide decision? (Recommended yes; paragraph above.)
