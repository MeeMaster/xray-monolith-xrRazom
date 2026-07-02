# xrRazom codebase review — raw findings (2026-07-01/02)

Multi-agent review sweep: latent bugs, DRY/SOLID, overcomplication, bug déjà vu, comment noise.
This file is the **raw collected findings**; the staged remediation plan is derived from it.
Status of collection at last save: 15 reviewer reports in. Still pending: lifecycle-gate
review, engine-audit remaining file groups (Actor*, Level*, CustomMonster, entity_alive,
alife managers, CSoundPlayer, ai_stalker, core/ bridge+buf review) + per-file synthesis,
player/ folder review, full protocol symmetry audit.

Severity legend: HIGH = likely crash/desync/vanilla-behaviour change; MED = real defect or
systemic maintenance hazard; LOW = polish/debt.

---

## A. HIGH findings

### A1. [LATENT_BUG][THREAD] GNS poll thread iterates `m_players.peers()` unlocked
`xrr_net_manager.cpp:1396-1405` — `on_connection_changed` (poll thread) iterates
`m_players.peers()` to resolve conn→netid on disconnect; `add_peer`/`remove_peer`/`reset()`
mutate the vector on the main thread. Reallocation during iteration = UB.
Fix: callback stashes only the raw `conn` handle into the mutex-guarded pending queue;
resolve conn→netid on main thread in `drain_pending_disconnects`.

### A2. [LATENT_BUG][THREAD] `m_poll_group` / `m_is_host` raced between poll-thread accept and `end_session()`
`xrr_net_manager.cpp:1382-1391` vs `:1236-1240` — poll thread reads `m_poll_group` and
`m_is_host` while main thread destroys the poll group / flips state on session end. Can pass a
destroyed handle to GNS. Fix: defer accept + poll-group assignment to main thread via pending
queue (same pattern as `m_pending_hello_conn`), or mutex both fields.

### A3. [DOWNGRADED — provably inert] `PHElement::setMass` ODE propagation
`src/xrPhysics/PHElement.cpp:192-203`. Investigated 2026-07-02: ALL four vanilla-solo callers
are pre-activation no-ops (P_build_SimpleShell, PhysicObject::AddElement/CreateBody,
CustomRocket) or immediately superseded (BreakableObject::CreateBroken — addInertia re-pushes
mass before any physics step). Siblings (setInertia, addInertia, ResetMass, ReleaseFixed)
already push to ODE unconditionally — setMass was the inconsistent outlier. No Lua exposure.
NOTABLE: xrRazom's own C++ has ZERO setMass calls — the "needed by xrRazom heavy-proxy
kinematic-wall" comment is likely vestigial from the retired mass=1e6 immovable-bandaid era.
Action: keep, but REWRITE the comment (vanilla-consistency fix, currently inert; drop the
xrRazom attribution). Optional: revert entirely since nothing exercises it.

### A4. [GUARD_VIOLATION][ENGINE] Systemic wrong-header includes in engine files (8+ files)
Hard rule: engine files may only include `xrr_engine_bridge.h`. Violations found:
- `src/xrGame/HangingLamp.cpp:16` — includes `xrRazom/net/xrr_net_manager.h`; inlines
  `XrrNetManager::get()->is_session_active() && !is_host()` at `Hit` (481-488) instead of
  `xrr_is_peer_session()` which already exists in the bridge.
- `src/xrGame/BreakableObject.cpp:5` — same include + same inline pattern (89-91).
- `src/xrGame/DestroyablePhysicsObject.cpp:17` — same include + inline check (101-102).
- `src/xrGame/ExplosiveItem.cpp:14` — same include; `Hit()` 47-72 inline session/host branch.
- `src/xrGame/PHCollisionDamageReceiver.cpp:12` — includes `xrRazom/sync/xrr_physics_sync.h`
  (no bridge header at all) for `xrr_is_peer_kinematic_prop`.
- `src/xrGame/Explosive.cpp:12` — includes `xrRazom/sync/xrr_destroyable_sync.h` which
  transitively drags `<steam/steamnetworkingtypes.h>` into a gameplay file; only needs
  `xrr_is_peer_explosion()`.
- `src/xrGame/Artefact.cpp:19`, `AdvancedDetector.cpp:6`, `EliteDetector.cpp:4`,
  `SimpleDetector.cpp:7` — all include `xrRazom/sync/xrr_artifact_sync.h`
  (xrr_artifact_register/unregister, xrr_on_artifact_revealed, xrr_reveal_keepalive,
  xrr_on_detector_beep, xrr_is_remote_reveal not declared in bridge).
- `src/xrServerEntities/object_factory_register.cpp:32` — includes
  `xrRazom/player/xrr_proxy_stalker.h` for one ADD() line (low risk; forward-decl or bridge
  registration helper would fix).
Common fix: move the needed declarations into `xrr_engine_bridge.h` (or make the send/predicate
functions self-gating so call sites need no session logic), drop the extra includes.
Repeated inline pattern `mgr->is_session_active() && !mgr->is_host()` should become
one self-gating bridge call (e.g. `xrr_send_peer_destroyable_hit` returns bool "handled").

### A5. [DEAD_CODE] `detect_contact_push` fully unreachable (~190 lines)
`xrr_physics_sync.cpp:985-1174`, decl `xrr_physics_sync.h:71` — both call sites commented out
(742, 1192). Constants PUSH_RANGE_SQ/PUSH_DEBOUNCE_MS/PUSH_MIN_SPEED, `m_push_debounce`,
`last_local_kick_ms` all dead; header comment documents behaviour that never runs.
Fix: delete (or one-line note if a Phase-2 revert is genuinely planned).

### A6. [LATENT_BUG] `CONTAINER_CONTENTS` unbounded single-buffer serialization
`xrr_container_sync.cpp:929-993` — loops entire `box->m_items` / `owner->inventory().m_all`
into one XrrWriter, no chunk cap; each XrrItemSnapshot carries section string + upgrades +
se_data_blob. Same class as the historical 700-item STASH_REMOVE CTD. Siblings chunk at
`XRR_BULK_CHUNK_BYTES` (physics: -40, world_objects: -256). Fix: chunk the same way.

### A7. [LATENT_BUG] join-bulk senders unbounded (no chunking) — 9 sites
`xrr_join_sync.cpp` — tasks, entities, interactables, anomaly_zones, artifact_paths,
torrid_zones, info_portions, actor_pstor (+ per-object sends) each build one XrrWriter over an
unbounded walk and send once; no `XRR_BULK_CHUNK_BYTES` flush pattern, unlike
`xrr_world_objects.cpp:517-575` (flush + count==0 terminator chunk). MED-HIGH (GNS reliable has
a larger limit than legacy NET_Packet 16KB — cap not verified — but inconsistency is real).
Fix: adopt the world_objects chunk/terminator pattern.

---

## B. MED findings

### B1. [LATENT_BUG] `XrrRpcDispatcher::flush()` clears `m_queue` but not `m_deferred`
`xrr_net_rpc.cpp:322-327` + `:794` — messages parked by the 4ms dispatch budget survive
`end_session()` and replay into the next session (stale conns, recycled ids, wrong-level
positions). `queue_size()` counts m_deferred, so omission is an oversight.
Fix: `m_deferred.clear()` in `flush()`.

### B2. [LATENT_BUG] `PEER_LEVEL_REQUEST` gvid unvalidated → OOB read on host
`xrr_net_level_change.cpp:376-377` + `xrr_rpc_join.cpp:913-921` — wire u16 gvid fed straight to
`ai().game_graph().vertex(gvid)` + M_CHANGE_LEVEL; no rd.good()/range check. Contrast
`apply_teleport_filtered` (xrr_net_manager_send.cpp:1650-1655) which checks vertex_count().
Fix: same bounds check + rd.good() bail.

### B3. [LATENT_BUG] `JOIN_ARTIFACT_PATHS` loop lacks per-iteration `rd.good()` guard
`xrr_rpc_alife.cpp:389-404` — truncated packet ⇒ up to 65535 zeroed OnArtifactPath Lua calls.
Fix: `if (!rd.good()) break;` matching file convention.

### B4. [LATENT_BUG] `PLAYER_GRENADE_LINK` records arbitrary wire id into kinematic pipeline
`xrr_rpc_player_sync.cpp:497-524` — no class/ownership validation of peer_local_id before
mirror_map record + kinematic snapshots. Fix: validate CMissile* / in-flight-grenade set.

### B5. [LATENT_BUG] `m_nickname` read from poll thread, mutated from Lua
`xrr_net_manager.cpp:183` vs `:213-216`; header comment (xrr_net_manager.h:694) claims
"cached at construction" but SetNickName reassigns on MCM RestoreSettings. Narrow UAF window at
HELLO. Fix: snapshot into fixed char[64] under existing mutex when queueing pending HELLO.

### B6. [LATENT_BUG] mirror ability/particle maps not cleaned per-mirror
`xrr_mirror_apply.cpp:19-20,443` + `xrr_net_manager.cpp:1242-1243` — file-static
`s_last_ability` / `s_shield_particle_time` keyed by client_id, only cleared on full session
teardown; registry's own per-client caches ARE erased in remove_client/move_to_dead/clear.
Recycled id can inherit stale ability edge state (misfires StopParticles on a new CBurer).
Fix: move both maps into MirrorRegistry teardown paths.

### B7. [LATENT_BUG] `DestroyablePhysicsObject::Hit` — peer-suppress guard runs AFTER vanilla side effects
`DestroyablePhysicsObject.cpp:82-116` — Lua eHit callback, AffectHit, HitScale, inherited::Hit
all run unconditionally before the peer check; only health/death is skipped. Possibly
intentional (local physics feedback) — needs user confirmation; if not, hoist the guard.

### B8. [SOLID] Join/level lifecycle governed by 5 booleans reset in 3 places with different subsets
`xrr_net_manager.h` — m_host_auto_attempted, m_host_post_transition(+m_broadcast_resume_at),
m_join_complete, m_pending_world_sync, m_join_bulk_received; reset rules split across
end_session / reset_level_state / on_host_level_change. Fix: JoinPhase/LevelPhase enum with one
transition function. (Lifecycle-gate agent report still pending — may add more.)

### B9. [DRY] any↔any fan-out block copy-pasted 8× (comments included)
`xrr_net_manager_send.cpp:671-838` — rpc_info_portion(_disabled), rpc_achievement_earned,
rpc_route_opened, rpc_encyclopedia_unlocked, rpc_pulse_anomaly, rpc_player_tag, rpc_player_chat.
Fix: `route_any_to_any(type, buf, originator)` helper (~80 lines deleted).

### B10. [DRY] `if (m_is_host) send_rpc_all else send_to_host_reliable` repeated ~10×
send file lines 49-52, 133-136, 160-163, 174-177, 202-205, 854-857, 867-870…
Fix: `send_up_or_fanout(type, buf)`.

### B11. [DRY] XrrStrView→stack-buffer copy hand-rolled 20× in 4 rpc files, 2 styles + 2 local lambdas
xrr_rpc_join.cpp:107,580,625; xrr_rpc_pda.cpp:101,113,142,158,179,197; xrr_rpc_alife.cpp:296,402;
xrr_rpc_player_sync.cpp:381,561,611,888,893. Fix: `template<size_t N> xrr_copy_strview(char(&)[N], XrrStrView)` in xrr_buf.h.

### B12. [DRY] INTERACT / DOOR_STATE inline the relay loop the manager already provides
`xrr_rpc_world.cpp:368-399` — 3rd/4th copy of relay_reliable_to_others / send_rpc_all_except.

### B13. [OVERCOMPLICATION] world_items one-frame deferred-reject queue
`xrr_world_items.cpp:97-108,205-219` — hand-rolled wait-a-frame poll against an engine event
already hooked (`Process_event_ownership`). Architectural note, lower confidence.

### B14. [SOLID] Business logic in the luabind layer (xrr_net_script.cpp)
- 337-370 `lua_players_send_load_level`: PeerDb position-restore policy in glue layer.
- 576-616 party-item count/consume walks + distribution algorithm.
- 247-282 nearest_in_range_xz proximity search.
- 684-720 mine senders build XrrWriter payloads inline (only writers not in the send file —
  breaks the documented 4-step message convention).
- 392-413 CSV/colon parser hand-rolled in the accessor.
Fix: relocate into sync modules / send file.

### B15. [SOLID] Proxy health two-sources-of-truth
`xrr_net_script.cpp:324-335` — PLAYER_STATE apply never SetfHealth's the CProxyStalker; binding
reads NET.back().fHealth; every other GetfHealth() consumer sees pinned max health.
Fix: SetfHealth in proxy net-update apply (mirrors already do), delete the workaround.

### B16. [RESOLVED — NOT dead] `GAME_NEWS` (0x54)
Full reader `handle_game_news` in xrr_rpc_world.cpp:169-187, dispatched via
xrr_dispatch_world_msg:406; C++-only by design (calls xrr_receive_game_news directly, no Lua
binding needed). Fields symmetric. Do NOT delete.

### B17. [COMMENT] no `// xrRazom` markers at 9 artifact/detector engine call sites
Artefact.cpp:102,108,555,632; AdvancedDetector.cpp:66,101; EliteDetector.cpp:63;
SimpleDetector.cpp:58,85 (+ object_factory_register.cpp:32 include line, HangingLamp.cpp:16).

---

## C. LOW findings (selected)

- `s_last_sent_condition` static map never cleared (send file 1383-1393) — recycled-id MUTATE
  suppression + unbounded growth. Clear on end_session/reset_level_state.
- `m_blocked_info_portions` accumulates forever (xrr_net_manager.cpp:897-907). Clear/dedupe.
- `xrr_buf.h:71-76` r_str_raw truncates returned view len to u16 while advancing cursor by u32;
  w_str silently truncates >64KB. VERIFY or widen.
- `PLAYER_EQUIPPED` silently dropped when resolved object isn't CProxyStalker
  (xrr_rpc_player_sync.cpp:314-330) — add log/defer branch.
- end_session() 200ms sleep on main thread (xrr_net_manager.cpp:1224-1228) — rely on GNS linger
  or stage teardown across ticks.
- `xrr_msg_type_name` table (xrr_net_rpc.cpp:50-196) rot risk under XRR_RPC_STATS 0 — macro-list
  generation or static_assert note.
- conn handles cross Lua as double in 2 bindings vs u32 in a third (xrr_net_script.cpp:539,627
  vs faction_set) — standardize u32.
- INV_ITEM_OP writer family boilerplate ×11 (send file 891-1018) — begin_inv_mutate helper.
- anomaly_zones/artifact_paths Lua-table marshalling skeleton duplicated (send file 525-628).
- Lua-call scaffolding (getglobal/pcall/istable/pop bookkeeping) repeated ~6× in xrr_join_sync.cpp
  — one helper; pop-count bookkeeping is the error-prone part.
- Trade: two tolerance constants for "same item" match (0.01 vs 0.02) — unify
  (xrr_trade_sync.cpp:189-201 vs 549).
- Trade: detach-and-destroy sequence duplicated single-item vs bulk paths (147-184 vs 266-320).
- world_items spawn/join wire-parse near-duplicate ~80 lines (719-781 vs 852-902) — shared
  read_world_item_wire + defer_online param.
- world_objects vs world_items acknowledged cross-file duplication of link/stale-check logic —
  low priority, maybe not worth abstraction.
- container: `is_container_side` classification re-derived inline in xrr_notify_container_move
  (36-42 vs 140-173) — return classification instead of bool.
- mirror_apply: 5× "uid→client_id_by_uid→net_Find→smart_cast" scaffold (657,784,943,971,1081) —
  one resolver helper.
- mirror_apply:582 param named `ability` receives wire byte named `slot` at call site 880 —
  rename or comment.
- mirror_apply:495-523 ~30 lines of removed-case memorial comments — condense to one pointer.
- ai_broadcast:981 `if (!obj->Local()) continue;` — benign (host-side scan) but literal
  forbidden API in hot path; add justifying comment or replace.
- ai_broadcast relevance_skip computed twice per (entity,peer) (1007-1019 vs 1058-1067) —
  bounded by XRR_AMORT_CAP, perf-only note.
- remote_phys_sync:123-130 duplicated comment block back-to-back — delete one copy.
- 3× "peer-authored reporter with actor-identity guard" template in xrr_net_manager.cpp
  (832-887, 740-780) — extract before adding a fourth.
- lua_pushnumber(sender) at xrr_rpc_pda.cpp:249,344 — flagged by pattern scan; NOTE:
  HSteamNetConnection is u32, likely FALSE POSITIVE — verify before touching.
- Comment-noise inventory: 1 commented-out dead block
  (tasks_pump_station_defense.script:111-120); 22 fix-memorial comments (list in agent report,
  files: ai_broadcast 174/643/872, engine_bridge.h:305, mirror_apply 127/250,
  mirror_registry.h:46, mirror_spawn 335, mirror_weapon 276, npc_inventory 127,
  net_handshake 25/63, net_rpc.h 380, net_script 175, rpc_player_sync 201, player_lean 43,
  player_sync 276, proxy_anim.h 49, artifact_sync 26, heli_sync 417); 2 narration comments
  (player_sync 650 `// Send`, tasks_pump_station_defense 342); 0 stale references.
- Trade/physics/container fix-narration comment blocks (borderline useful) — trim to invariants:
  trade 140-146/274-285, physics 372-402/448-470, container 88-99, world_items 98-101.

---

## D. Verified-clean areas (do not re-review)

- Déjà-vu pattern scan: IsGameTypeSingle, Local()/Remote() (one benign host-side use),
  alife->release, GetEntity loops, setfenv, XrrIsConnected misuse, STogether names,
  pFontArial14, CGameFont::Out format strings, _G re-exports, TODO/FIXME markers — ALL CLEAN
  in xrRazom scope.
- DLL→Lua→DLL loop audit: CLEAN (0 loops; xrr_do_pending_join is the sanctioned exception).
- u64 luabind hygiene in xrr_net_script.cpp: fully compliant (verified every crossing).
- Health/death ordering in mirror_apply: g_Alive() guard correct (karlik-fix pattern).
- ai_broadcast registry cleanup: all 3 teardown paths + defensive prune verified; no leak.
- mirror_weapon/mirror_torch: vanilla-aligned (slot switch, no destroy); fallback spawn paths
  properly gated last-resort.
- world_objects: null-checks, channel-ownership guard, chunked join sender — exemplary.
- Helicopter.cpp/Helicopter2.cpp/helicopter.h, PHDestroyable.cpp, PhysicsShellHolder.cpp
  (minor perf note: PHHit does smart_casts before cheap session check), eatable_item.cpp,
  Torch.cpp: guarded-OK.
- enum↔dispatch cross-check in reviewed files: complete; QUEST_FETCH_UPDATE retirement clean;
  AI_PLANNER_STATE/PLAYER_SHOTS bits deliberately reserved.

## F. Lua layer review (44 scripts, all read fully)

### HIGH → DOWNGRADED TO LOW (investigated 2026-07-02)
- **[LATENT_BUG→LOW] tasks_pump_station_defense.script:222-241,330,343-349** — peer nil-index
  via `M.guards[spawn_and_set(...)] = true` is UNREACHABLE in practice: two independent layers
  block peer execution — (1) xrr_patch_task_guards.script:51-56,63-79 HOST_ONLY-wraps
  `task_status_functor.gd_task_status_functor` (returns nil on peer before the body runs);
  (2) xrr_patch_quests.script:578-584 check_task nulls self.status_functor on XrrIsClient.
  Also a dynamic smart-terrain job (tm_marsh.ltx:374-392, storyline=false) — never enters the
  drx_sl_* delegation path, so a peer can never own it. Fragile-by-coincidence though:
  hardening = early-return from f_stage[0] when not XrrIsHost() (belt-and-suspenders).
  The "unsynced stage machine" concern is likewise moot for the same reason.

### MED
- **[LATENT_BUG] xrr_patch_disguise.script:475-481** — `disguise_update`→`host_eval`→`eval_proxy`
  chain on actor_on_update with no pcall; deref chains best_enemy/character_community. Same
  failure class as the shipped gate-strand bug. Wrap in pcall.
- **[LATENT_BUG] xrr_patch_quest_story_effects.script:225-247** — wrapped xr_effects call
  `orig(actor,npc,p)` without pcall; a throw aborts the restrictor's condlist eval, possibly
  divergently host vs peer. Wrap.
- **[LATENT_BUG] xrr_patch_activatables.script:37-218** — `apply()` monkey-patches +
  RegisterScriptCallback with NO double-apply guard (only file in this area without one).
  Add `_applied` one-shot guard.
- **[LATENT_BUG] xrr_patch_quest_drx.script:346-368** — `_G.xrr_cf_task_owner[tid]` cleared only
  on success path; abandon/fail/disconnect leak; no session reset. Reset table in apply()/cleanup.
- **[DEJA_VU] xrr_net_server.script:151-156,188-189** — OnEntityDespawnRequest/OnPeerStashDeploy
  gate on XrrIsHost() instead of XrrIsHosted() (host-side peer-request handlers). Align.
- **[DOC DRIFT] `_G.GameManager = XrrNet()` does NOT exist anywhere in the script tree** —
  CLAUDE.md/MEMORY claim it's cached in xrr_core.script; grep = zero matches. Check for
  lua_getglobal("GameManager") consumers, then fix docs or re-add cache.
- **[LATENT_BUG] xrr_patch_weather.script:106** — psi-storm join-bulk collector guards on module
  existence, not PSI_CLASS resolution (unlike lines 47-53). Align guard.

### LOW (selected)
- xrr_patch_client.script:9-11 dead RETURN_TRUE helper; phantom cache lacks cleanup hook.
- xrr_patch_anomalies.script:153-168,370-393 pending-retry loops without TTL/cap; 185-230 full
  1..65534 sim:object scan per level load; 4× duplicated retry-arm two-liners.
- xrr_ui_peer_faction.script:20-25 vs ui_main_menu.script:25-30 — xrr_mcm_player_name()
  duplicated verbatim, comments already drifted.
- xrr_patch_weather.script:330-344 vs 512-528 — host/peer dream_callback near-duplicates.
- ui_main_menu.script:337-352 — gm:Connect(input) without pcall (stuck connecting box on throw).
- xrr_patch_meet.script:427-428 — squad used unguarded (sibling 358-360 checks); 71-109
  alive_proxies() rebuilt by 4 call sites per-NPC per-tick.
- xrr_callbacks.script:64-65 — "TEMP DISABLED" dead call, no owner/criterion.
- Comment noise: xrr_net_server.script:180-181, xrr_patch_common.script:241-248,
  ui_main_menu.script:475, tasks_pump_station_defense 110-120/140/408.

### Verified clean (Lua)
No XrrIsConnected∧XrrIsHost anywhere; no pFontArial14; no STogether names; no setfenv; netids
string-passed end-to-end. NOTE: multiple sub-agents false-flagged apply() "re-wrap on level
transition" — traced to ground truth: on_game_start fires once per Lua VM; ChangeLevel does NOT
restart the VM; only new_game/reconnect does. Do not re-flag.

## G. Sync gap set (relation/alife_send/heli/artifact/telekinesis/tag/pda_*/pstor/mirror_map/destroyable/route/achievement/encyclopedia…)

### MED
- **[LATENT_BUG] xrr_mirror_map.cpp:89-97** — `xrr_resolve_host_id` tries identity net_Find
  FIRST, map second; host/peer id pools overlap → collision resolves to wrong local object
  (feeds PHYS_STATE_BULK, DESTROYABLE_DESTROY, EXPLOSIVE_EXPLODE, telekinesis). artifact_sync
  resolve_artifact_id does the safe map-first order. Fix: flip to map-first.
- **[LATENT_BUG] xrr_pda_stash.cpp:208,230,328** — stash-box removal uses
  xrr_force_destroy_object which no-ops for OFFLINE entities; deployed stash boxes are spawned
  offline → removal while recipient is far leaks box CSE → ghost box onlines later.
  Fix: use xrr_release_entity (exists for exactly this split).
- **[LATENT_BUG] xrr_destroyable_sync.cpp:17,63,188-199** — s_destroyed_ids accumulates raw u16
  ids forever, replayed to every late joiner; released ids get re-minted → joiner force-destroys
  an innocent recycled object. Fix: prune on CSE release or restrict to level-static ids.
- **[DEAD_CODE] xrr_physics_sync PHASE-1 residue** (dup of A5, confirmed independently) — plus
  FLAG_SETTLED parsed-discarded (:1248) and stale comment :1204-1208 claiming the kick path is
  live. Execute "Phase 2" deletion.
- **[LATENT_BUG] xrr_artifact_sync.cpp:323,331-354** — DETECTOR_BEEP handler ignores sender;
  resolves FIRST online proxy → wrong beep position with 2+ peers; no host fan-out (peers never
  hear each other). Fix: sender netid in payload or pass dispatch sender; relay on host.

### LOW (selected)
- xrr_heli_sync.cpp:390-391 + xrr_destroyable_sync.cpp:128-129 — attacker fallback to
  Level().CurrentEntity() misattributes peer hit to HOST actor on proxy miss; should drop.
  (Also copy-pasted hit-forward writer pair — DRY.)
- xrr_relation_sync.cpp:46 — buffer offset stored in u8 (works only because pos==0 today);
  sibling block uses size_t. Fix type.
- xrr_relation_sync.cpp — 6× conn→PeerPlayerData lookup chain duplicated (237,299,331,389,425,486);
  add peer_data_for_conn helper.
- achievement/encyclopedia/route sync — 3 clones of "Lua string-array bulk" scaffold
  (emit/apply/fan-out), inconsistent truncation limits (63/127/255). Shared helper pair ≈-120 ln.
- xrr_pda_stash.cpp:390-429 — JOIN_STASH_SPOTS only unchunked LARGE join bulk (tens of KB
  possible). Chunk like physics.
- xrr_pda_sync.cpp:94-97 — on_lua_spot_removed_all is a no-op stub (guard guarding nothing);
  map_remove_object_spot_all currently NOT replicated. Implement or delete.
- xrr_mirror_map.h:14-15 — asymmetric miss sentinels (0xFFFF vs 0) leak into callers with
  divergent checks; add named constants.
- Comment archaeology: physics_sync 385-398/461-470 ("immovable-bandaid era"), alife_send
  106-108 ("the M7 cleanup").

### Positive (sync gap set)
telekinesis_sync = model post-pivot module; entity_release correct; pstor depth-caps recursion;
both physics chunked emitters correct; QUEST_FETCH_UPDATE left no dead code.

## H. Weapon/missile/shooting engine family — guarded-OK (12 files)

All include only the bridge header; firer_is_mirror branches verified byte-for-byte equivalent
when inactive (git -S). Only LOW comment nits: Weapon.cpp:1176 uncommented call site;
ShootingObject.cpp:440-445 comment lacks `// xrRazom` prefix; note `xrr_send_grenade_throw`
(xrr_grenade_send.cpp) gates only on `!mgr`, not session-active — bridge-internal inconsistency.

## I. player/ subsystem (all files read fully)

### HIGH
- **[LATENT_BUG] xrr_player_sync.cpp:1036 + xrr_peer_db.cpp:113-115 — light-change
  PLAYER_EQUIPPED wipes worn outfit in host PeerDb.** only_light_change branch sends
  equipped("", "", weapon, slot); capture_player_equipped guards visual with `[0]` but armor
  with bare `if (armor)` → empty string passes → patch_inv_place marks worn outfit rucked +
  pd->armor_section blanked; persists to .xrr_peers sidecar; next restore delivers outfit
  unequipped. Every torch toggle / fire-mode / GL-mode / addon change triggers it.
  Fix: `[0]`-guard armor, or read armor/visual live inside send_equipped like helmet/detector.

### MED
- **[LATENT_BUG] xrr_player_sync.cpp:46,310-311** — HEALTH_THRESH=1.0f on normalized 0..1 health
  → AI_HEALTH delta unreachable; health only rides ~480ms heartbeat. Fix threshold (~0.01) or
  delete branch with comment.
- **[LATENT_BUG] xrr_pending_restore.cpp:57-74** — quickslots-only restore never applies and
  never clears (try_restore bails on empty inventory first); m_has_quickslots also missing from
  has_pending(). Move quickslot apply before the early-return.
- **[LATENT_BUG] xrr_player_sync.cpp:469-489** — death edge keyed off CurrentViewEntity cast;
  a script SetViewEntity (cutscene) → spurious reliable PLAYER_DIED, no revive counterpart.
  Use Actor() for liveness.
- **[DRY] xrr_player_sync.cpp:1098-1141** — send_inventory_snapshot duplicates
  XrrItemSnapshot::from_item field-for-field (incl. GL magazine packing subtlety). Use from_item.
- **[DRY] xrr_player_sync.cpp:588-648 vs 713-732** — send_full re-implements the tick wire
  serializer and already diverges (GetCharacterVelocity vs GetMovementSpeed semantics on same
  wire field). Extract write_player_state().
- **[OVERCOMPLICATION] xrr_proxy_stalker.cpp:366-475** — strap-gesture puppet: wall-clock timer
  (700ms approximation), per-tick SetState re-assert, wedge guard duplicated 4×
  (255/357/394/453). Drive off blend end-callback or centralize one "puppet allowed?" predicate.

### LOW (selected)
- push contact_ms never decays for vanished proxy + push_targets never pruned (379-398).
- catch-up burst double-counts dt into AFK/push timers (460-466).
- send_full missing g_pGameLevel guard the tick has (687).
- proxy_anim m_legs_blend/m_torso_blend dangle into blend pool after completion (77-81,482-506)
  — wrong-animation class, null in callback.
- derive_player_flags mixes Actor() with actor param (238) — called with non-tick actor from
  emit_join_sync_to.
- peer_db load() no truncation guards inside per-peer parse (426-531) — garbage on corrupt file.
- DEAD: inventory filter path unreachable (peer_proxy 86-90,140,426); manual M_SPAWN header
  discarded by Spawn_Write (pending_restore 116-118); find_free_spawn_pos lvid unused (160).
- resolve_proxy_weapon mutates last_inhand_slot from a derivation path (148-152,270).
- send_equipped mixes caller-supplied + internally-read fields; actor fetched 3× (849-913) —
  direct enabler of the HIGH.
- section-prefix sniffing "stalker_xrr_proxy" beside registry predicate ×2 (peer_proxy 262,423)
  — two sources of truth.
- snapshot/restore_proxy_relations live in proxy-lifecycle TU, belong in relation_sync (439-525).
- Stale comments: player_sync.h:59 ("50 Hz" — actually 60ms/17Hz), h:167 ("30s heartbeat" —
  implementation is recovery-only); memorials h:88-90, cpp:276-278, proxy_stalker 115-117
  (references nonexistent plan file).

### Positive (player/)
No Local()/Remote(); release paths correct (xrr_release_entity + collect-then-destroy);
o_get_by_iterator everywhere; OnItemDrop clears all four best-item caches; PeerDb clean
persistence-only design.

## J. Engine-edit audit, remaining groups + core/ (≈55 files read; 10 unverified)

### MED
- **[GUARD_VIOLATION] ~30 engine files include non-bridge xrRazom headers** (beyond the 8 in A4).
  net_manager.h: Actor.cpp:34, Actor_Network.cpp:13, Level_start.cpp:16, GamePersistent.cpp:21,
  MainMenu.cpp:28, alife_storage_manager.cpp:25, alife_update_manager.cpp:25,
  script_game_object2/3.cpp, stalker_animation_script.cpp:16, monster_enemy_memory.cpp:16,
  psy_dog.cpp:20, script_engine_export.cpp:13. Sync/other internals: UIGameSP.cpp:25-27
  (net+trade+container), level_script.cpp:14 (pda_sync), script_game_object_inventory_owner.cpp
  (4 headers), stalker_animation_manager.h:15 (xrr_device_torso.h — embeds XrrDeviceTorso member
  in every stalker's anim manager), controller_psy_hit.cpp:16-20 (5 headers incl player_manager),
  burer.cpp:18-21, pseudo_gigant.cpp:23-25, poltergeist_ability/flame_thrower
  (rpc_monster_ability.h), bloodsucker_vampire_execute_inline.h:8 (xrr_ai_flags.h),
  UITalkWnd/UIActorMenuTrade/UIActorMenuDeadBodySearch, xrEngine/device.cpp:21 + x_ray.cpp:11-12
  (xrr_steam.h/xrr_net_init.h — xrEngine reaching into xrGame tree).
  Fix: promote used entry points to bridge free functions; drop includes.
- **[LATENT_BUG] solo uid-registry growth from is_host()-only senders.**
  script_game_object2.cpp:161, script_game_object3.cpp:469, stalker_animation_script.cpp:77/94
  (send_npc_script_anim), xrr_alife_send.cpp:179-193 (xrr_on_npc_prop_attach ← campfire props),
  xrr_mirror_apply.cpp:1045-1054 (send_monster_control_edge): guard on is_host() only —
  true in SOLO — so xrr_uid_for_host_id INSERTS into never-recycled s_host_to_uid maps for every
  scripted anim/prop/jump in single player before send_rpc_all drops the payload.
  Fix: add is_session_active()/has_active_peers() to the four senders.
- **[GUARD_VIOLATION] Level_start.cpp:158-194** — 35-line xrr_override_actor_level() (alife
  surgery: graph.reinitialize_level, actor reposition, graph.add) inlined in engine file.
  Guarded correctly but misplaced → move body to xrr_net_level_change.cpp, one bridge call.
- **[OVERCOMPLICATION] UIGameSP.cpp:176-193,249,283** — inline peer detection + mirror id
  resolve ×3 duplicating xrr_is_peer_session(); whole first-trade stock-request flow should be
  one bridge call (also removes 3 sync includes). Same pattern in controller_psy_hit.cpp:80-101
  (inline peer scan; bridge already has xrr_find_nearest_proxy).
- **[LATENT_BUG] core/xrr_buf.h:71-76** — r_str_raw(u32 len): `p + len > end` pointer arithmetic
  can wrap on Win32 with wire-controlled len up to 4GB → OOB read. r_str/r_raw same pattern but
  u16 (unreachable). Fix: `len > size_t(end - p)`.

### LOW
- string_table.cpp:90-108 — unconditional " - xrRazom" branding: deliberate documented carve-out
  from byte-for-byte rule (accepted; record as such).
- MainMenu.cpp:71 / xrr_net_manager.cpp:56 — xrr_net_unpause_for_multiplayer consumed via ad-hoc
  local extern instead of bridge declaration. One-line fix.
- sound_player.cpp:248-249 — compute_sound_point bone math runs for EVERY NPC sound in solo
  before the (properly guarded) bridge call discards it. Move behind session check.
- Actor.cpp:1130-1133 — dispatch pump via direct manager call (reason Actor.cpp needs the
  net_manager include); a bridge `xrr_tick(lua_State*)` restores bridge-only include.
- xrr_pda_sync.cpp:94-97 + level_script.cpp:441 — dead stub seam (dup of G note).
- stalker_animation_torso.cpp:418-435 — 18-line commented-out debug trace; actor_communication
  :184 ungated Msg; control_animation_base_update:282 debug-grade throttled Msg.
- CLAUDE.md lists Level_Bullet_Manager.cpp as key call site — file now has ZERO xrRazom code
  (stale doc; fix CLAUDE.md).
- Also fix stale doc: _G.GameManager cache (see F) — CLAUDE.md claims it exists; it doesn't.

### Engine files verdict summary
guarded-OK (verified): ActorInput, actor_communication, GameObject, Level, Level_network_messages,
Level_Bullet_Manager (no code), Inventory, InventoryBox, InventoryOwner, inventory_item,
inventory_owner_info, inventory_upgrade_manager, console_commands, HUDManager, object_handler,
xrServer_process_event_*, script_game_object, map_location, relation_registry_actions,
xr_level_controller, CustomMonster*, entity_alive, EntityCondition.h, enemy_manager,
sound_player, ai_trader, ai_stalker*, stalker_animation_manager.cpp/_impl/_update,
stalker_animation_torso, ai_crow, alife_dynamic_object, alife_group*, alife_human_abstract,
alife_simulator*, alife_switch_manager, base_monster*, bloodsucker*, control_* (jump/rotation/
threaten/manager/melee), control_animation_base*.
UNVERIFIED (includes confirmed, call sites unread): monster_enemy_manager, monster_enemy_memory,
poltergeist*, psy_dog, pseudo_gigant, UITalkWnd, UIActorMenuTrade, UIActorMenuDeadBodySearch.
core/ verified: bridge header contract-clean; xrr_lua_call.h correct; xrr_buf.h one wrap gap.

## K. Lifecycle-gate review (full gate inventory traced)

### HIGH
- **[LIFECYCLE] xrr_net_rpc.cpp:322 — flush() misses m_deferred** (confirms B1 with full
  scenario): budget-overflow messages parked in m_deferred survive end_session; next session's
  first dispatch replays dead-session ALIFE/INV/container ops against fresh state. The
  disconnect-during-join window is when m_deferred is fullest. Fix: clear m_deferred in flush().
- **[LIFECYCLE] xrr_net_manager.cpp:627 — deferred CLIENT_READY replays after sender
  disconnected.** m_deferred_client_ready purged only in end_session — not in
  drain_pending_disconnects / reset_level_state. Replay re-inserts the departed netid into
  m_ready_peers (sync_join_all pushes then find_conn=Invalid returns true); peer's RECONNECT
  then hits "already ready" → join bulk + proxy spawn + JOIN_PRE_COMPLETE all silently skipped
  → empty world, or infinite load (xrr_should_hold_load has no timeout).
  Fix: purge per-peer on disconnect + in reset_level_state + skip replay if sender unresolved.
- **[LIFECYCLE] ui_main_menu.script:409 — host New Game with live session: NO teardown path.**
  end_session reachable only from menu buttons/faction abort/SESSION_RESET/connection loss;
  no engine hook on net_Stop/game end. StartGame() runs disconnect+start server WITHOUT
  xrr_end_session_safe → listen socket stays open, peers keep streaming, m_is_host/m_game_loaded
  stale, all registries carry old-world ids into the fresh campaign.
  Fix: engine-side teardown hook (CLevel::net_Stop or IGame_Persistent game-end, session-gated,
  suppressed for host-directed transition/save-load); minimum = xrr_end_session_safe() in
  StartGame + new-game confirm.

### MED
- **[LIFECYCLE] xrr_rpc_join.cpp:251 — LOAD_LEVEL arms 3 gates on unverified Lua completion.**
  m_host_directed_level_change + m_pending_join set BEFORE OnLoadLevel pcall (result ignored);
  m_pending_world_sync set after, unconditionally. A swallowed Lua throw (shadow-release loop
  is a plausible site) strands all three: next genuine level-changer transitions the peer ALONE;
  CLIENT_READY suppressed; PLAYER_STATE suppressed → proxy frozen. Same class as past incidents
  (a)/(b). Fix: Lua success ack before arming, or C++ issues ChangeLevel itself; rollback+log on
  failure. NOTE: m_host_directed_level_change is also NOT cleared in end_session.
- **[LIFECYCLE] xrr_net_manager.cpp:1250 — end_session re-arms progress reporter but NOT
  stats/condition reporters.** m_peer_stats_inited/m_peer_condition_inited + blobs + actor ptrs
  survive; allocator reusing the actor address on rejoin defeats the pointer guard → zeroed
  blobs ship before host RESTORE seeds baseline → host persists zeroed stats over PeerDb.
  Fix: mirror the 1250-1251 reset for both reporter trios.
- **[LIFECYCLE] xrr_net_manager.h:403 — m_pending_faction NEVER cleared (clear_pending_faction
  has 0 callers).** Survives end_session + Lua VM restarts; on_game_load applies
  PendingJoinFaction() gated only on XrrNet() existing → a later SOLO new game gets force-set to
  the co-op faction. Direct violation of the baseline constraint.
  Fix: clear in end_session + clear after successful apply + gate Lua apply on XrrIsConnected().
- **[LIFECYCLE] xrr_rpc_join.cpp:359 — m_pending_auto_rejoin survives end_session.** Host quits
  while peer's same-level-reload rejoin latch armed → menu Update consumes it → StartGame boots
  an unwanted vanilla new game. Mirror image of the fixed re-host incident. Fix: clear in
  end_session.

### LOW
- m_join_complete not reset in reset_level_state; is_join_complete() has zero callers — loaded
  trap for the first future consumer. Clear it there or delete accessor.
- ui_main_menu.script:241 — ConsumeShowConnecting calls ClearPendingError() before the
  loss-fallback reads PendingError() → fingerprint-reject reason replaced by generic text.
  m_pending_show_connecting also not cleared in end_session.
- update():535 consumes m_pending_client_connected even when L==nullptr — latent lost OnConnected.
- on_host_save_load doesn't reset m_broadcast_resume_at (stale settle deadline, edge).
- m_pending_death_drop not cleared in reset_level_state — pending entry crossing a transition
  may finalize against a recycled local id (unverified edge).

### Gate inventory verdicts (traced set/clear for ~28 gates)
OK: m_is_host/m_is_lan, m_pending_restore, m_host_auto_attempted (documented latch),
m_host_post_transition pair (save-load edge above), m_pending_session_lost/_reset,
m_pending_join_steam64, m_pending_hello_conn, m_pending_disconnects/m_had_peers,
m_peer_progress trio, m_pending_error, RAII remote-apply scopes, Lua _G.GameLoaded/JoinTarget*,
mm.xrr_connecting (minus reason-eating). Handshake abort paths clean (reject before register).
Teardown ordering otherwise sound (OnSessionEnd before frees; SESSION_RESET deferred;
session-lost drained at update top; stale close events ignored).
RISK: m_game_loaded (New Game hole), m_join_complete, m_host_directed_level_change,
m_pending_join, m_pending_faction, m_pending_auto_rejoin, m_pending_world_sync (Lua-ack gap),
m_deferred_client_ready, m_ready_peers (replay poisoning), m_deferred (flush gap),
stats/condition reporter trios.
Not verified: XrrPdaSync::on_session_end internals, SHOW_START handler, faction-screen flow,
xrr_patch_* Lua globals, death-drop across transitions.

## L. Protocol symmetry audit — COMPLETE (all ~150 messages, all domain dispatchers)

Verdict: wire protocol is clean. Field-by-field verification across all 8 domain handler files
+ the direct dispatch switch found only:
- [MED] PEER_LEVEL_REQUEST gvid — confirms B2; specifically `game_graph().vertex(gvid)` result
  never null-checked before `gv->level_id()` (xrr_net_level_change.cpp:376-377) — host crash
  from any peer's malformed packet.
- [LOW] JOIN_ARTIFACT_PATHS missing per-iteration rd.good() — confirms B3.
- [LOW][DOC] xrr_net_rpc.h:250-257 HELI_STATE comment omits bit2 (flaming) — wire itself correct.
- GAME_NEWS settled: fully wired, C++-only by design (see B16 correction).
No other asymmetries; no u64→lua_Number violations anywhere; shared writer functions
(write_item_fields, XrrItemSnapshot::write/read, write_task_shadow_meta) structurally prevent
drift for the item/task families.

## E. Review status — COMPLETE (2026-07-02)

All lanes delivered: net layer, sync (full), player/, mirror/, ai+physics, Lua (44 scripts),
engine guard audit (~70 files verified + 10 include-confirmed-but-callsites-unread:
monster_enemy_manager/memory, poltergeist*, psy_dog, pseudo_gigant, UITalkWnd,
UIActorMenuTrade, UIActorMenuDeadBodySearch), lifecycle gates (~28 traced), protocol symmetry
(complete), déjà-vu scan, DLL-loop audit, comment inventory. Remediation plan:
docs/codebase_review_2026-07_plan.md.
