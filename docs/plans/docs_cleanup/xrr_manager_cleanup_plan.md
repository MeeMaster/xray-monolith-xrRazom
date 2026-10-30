# Ledger: docs/designs/architecture/xrr_manager_cleanup_plan.md

Package C, target `docs/guides/code_architecture.md` (what moved off `XrrNetManager`, and why the
class looks the way it does). Paths relative to `src/xrGame/xrRazom/`. `NM` =
`net/xrr_net_manager.{h,cpp}`.

## 1. Verdict

**FOLD confirmed.** P1-P8 all verify in the tree. §1-§2 measurement tables, line numbers, call-site
lists and the commit/gate narrative are history (drop). What survives: the "member in name only"
test, the §5 rule (extract units, never reorder access blocks), the §6 refusals that still apply,
the P4b news-scope hazards (present in code as comments), and three never-provoked refusal gates
(user questions). The doc does not know that the news guard has since grown a second scope
(`XrrNewsBroadcastShare`, 24a9ec4d5).

## 2. Facts to fold

- **P1 — peer-proxy coordination is free functions** in `player/xrr_peer_proxy.{h,cpp}`:
  `xrr_proxy_emit_join_sync_to`, `xrr_proxy_spawn`, `xrr_proxy_release`,
  `xrr_proxy_drop_host_actor_wire_id`, `xrr_proxy_host_avatar_host_id`,
  `xrr_proxy_snapshot_all_relations`. `host_actor_wire_id` is a file-static beside its cache
  `s_host_actor_wire_id`. `xrr_proxy_drop_host_actor_wire_id` lives in the proxy header, not the
  engine bridge: no engine file calls it.
- **P2 — no host-transition pass-throughs on the class.** Callers use `xrr_host_transition()`
  directly (`net/xrr_host_transition.h`). The one wrapper with content left is
  `XrrNetManager::host_broadcast_settling()` (`m_is_host && …settling(now)`).
- **P3 — the Lua bind table is `xrr_script_register(lua_State*)`** (`net/xrr_net_script.cpp`,
  declared in `core/xrr_engine_bridge.h`): one `module(L)[…]` for the seven facades
  (`XrrNetType`, `XrrPlayersType`, `XrrMirrorsType`, `XrrAlifeType`, `XrrWorldType`, `XrrPdaType`,
  `XrrMcmType`). Not a class member: nothing calls it through a class. [CLAUDE.md] lists the
  facades.
- **P4 — reflexive-broadcast guards ("don't echo what you are applying from the wire")**, three
  scopes, each a file-static in the module that owns the message:
  - `InfoPortionApplyScope` / `s_applying_remote_info_portion`, read by
    `xrr_applying_remote_info_portion()` (`net/xrr_rpc_join.{h,cpp}`);
  - `AchievementApplyScope` / `s_applying_remote_achievement`, read by
    `XrrAchievementSync::applying_remote()` (`sync/xrr_achievement_sync.{h,cpp}`);
  - Lua reads both through `XrrPda():IsApplyingRemoteInfo()` / `IsApplyingRemoteAchievement()`.
  - News: `XrrNewsBroadcastSuppress` and `XrrNewsBroadcastShare` (`net/xrr_rpc_world.{h,cpp}`),
    depth counts `s_news_suppress_depth` / `s_news_share_depth`; Lua enters them only through the
    globals `xrr_without_news_broadcast(fn, …)` / `xrr_with_news_broadcast(fn, …)`
    (`lua_news_scope<Scope>`, `register_news_scope`, `net/xrr_net_script.cpp`). Host news stays on
    the host unless raised under a share scope or from a declared shared origin
    (`xrr_share_news_from` → `xrr_news_share_script` / `xrr_news_share_function`); suppress wins.
    The policy itself belongs to the news guide; package C needs only the mechanism shape.
- **P5 — level-transition writers and seams are free functions** in
  `net/xrr_net_level_change.{h,cpp}` and `net/xrr_net_send_level.cpp`:
  `xrr_level_send_load_level`, `xrr_level_send_world_create`, `xrr_level_send_show_start`,
  `xrr_level_on_host_save_load`, `xrr_level_flush_save_load_notify`, `xrr_level_on_alife_load`,
  `xrr_level_send_peer_request`, `xrr_level_handle_peer_request`, `xrr_level_any_peer_in_flight`.
  Members left in that TU: `on_host_level_change`, `reset_level_state`,
  `on_level_objects_removed`, `clear_level_sync_state` (and `send_client_ready`,
  `on_local_actor_net_spawned` in `xrr_net_send_level.cpp`).
- **Level teardown is two phases** (`NM` header + `net/xrr_net_level_change.cpp`):
  `reset_level_state()` (phase 1; mirrors `begin_level_teardown`, peer-world flag kept) and
  `on_level_objects_removed()` (phase 2, end of `CLevel::remove_objects`, after every `CObject`
  died; clears mirrors and dummies, ends the peer world). Clearing earlier un-gates live mirrors.
  Likely already in `docs/engine/` or the session guide — the writer should link, not restate.
- **P6 — one peer→host lane.** `send_up_or_fanout` and `route_any_to_any` both reach the host
  through `send_to_host_reliable` → `XrrLink::send_to_host` → `XrrRpcDispatcher::send_*`, so every
  peer→host message is counted by `g_xrr_rpc_stats` (`NM`, `net/xrr_link.cpp`).
- **P7 — `XrrWorldEntry`** (see separation-plan ledger): peer world-entry state, file-static in
  `net/xrr_rpc_join.cpp`.
- **P8 — the dead binds `RequestNameChange`, `IsJoinComplete`, `ReleasePeerProxy` are gone**
  (grep: no hits in C++ or scripts).
- **The class has no public mutable data member.** Its access blocks are now six (public /
  private / public / private / public / private), not ten.

## 3. Decisions worth keeping

- **The test for "member in name only":** a member can leave iff every field it names is reachable
  through a public accessor. Before moving a body, intersect its *unqualified calls* with the
  class's member names: the field-touch scan does not see bare member calls, and a bare call that
  still compiles because a same-named free function is visible silently runs a different function.
- **Extract units; never reorder access blocks to tidy them.** A small public island next to a
  private field is evidence of an unextracted unit; the blocks collapse when the unit leaves. Units
  still visible in the current header: the three broadcast sub-objects + the actor-shot counter
  (`phys_broadcast` / `corpse_broadcast` / `ai_broadcast`, `note_actor_shot`, `flush_actor_shots`,
  `m_pending_actor_shots`); the scheduler peer-view cache (`PeerView`, `sched_peer_views`,
  `refresh_sched_peer_views`, `m_sched_peer_views`; read only by `mirror/xrr_mirror_registry.cpp`);
  and `set_pending_join_steam64` leaking from `m_link`.
- **News guard is a depth count, not a bool,** unlike the two apply guards: it wraps arbitrary
  re-entrant Lua, so a bool's inner scope would re-enable broadcast under a live outer one.
- **`lua_error` stays outside the scope block.** x64 LuaJIT (`LJ_UNWIND_EXT`) with `/EH-`: a Lua
  error is a foreign SEH exception and MSVC runs no destructor, so raising inside would pin news
  off for the process. Comment present and true in `lua_news_scope` (`net/xrr_net_script.cpp`).
- **No `CScriptEngine::lua_pcall_failed` as the scope's message handler:** it `Debug.fatal`s under
  `/EH-`, turning errors an outer `pcall` catches into crashes; a print-only traceback handler
  (`news_scope_traceback`) is used instead.
- **`on_host_level_change` stays a member** (raw `m_game_loaded = false`); do not add a narrow
  setter that becomes a third spelling of `set_game_loaded(false)`. Splitting `set_game_loaded`
  (hinge between world entry, host transition and broadcasts) was refused as standalone work.
- **`m_peer_save_load_cooldown_ms`, `m_show_marks`, `m_last_update_frame` are deliberately not
  reset by `end_session`**: a 3 s window, a drawn-state mirror seeded from `xrr_setting` in the ctor
  (`set_draw_player_marks` acts on the edge), a per-frame dedup key.

## 4. Open items

| Item | Code confirms open? | Home |
|---|---|---|
| The unextracted units in §3 (broadcast sub-objects + shots; peer-view cache) | yes | ADR remainder |
| ADR Step 1 lifecycle table still after P7; nothing landed | yes | ADR remainder |
| †Three refusal gates never provoked: P2 redirect bound (three consecutive level-mismatch `CLIENT_READY`s), P5 readiness-barrier refusal, P4b throw path | code present | user question; guide known gaps if still unrun |

## 5. Contradictions

See `contradictions_C_2.md` C2-11 … C2-13.

## 6. Code comments

- `NM` header class comment now reads "Lives for the whole process" — the P8 fix holds.
- No wrong comment found in the code this source names. Both P4b hazard comments verified.

## 7. Suspected code defects

None.

## 8. Questions for the user

1. † Have any of the three refusal arms been provoked since 2026-09-04 (peer redirected three
   times; host transition started while a peer was still loading; a suppressed news path forced
   to error)? If not, do they go into the guide as "untested" known gaps?
