# xrRazom remediation plan — 2026-07 codebase review

Derived from `docs/codebase_review_2026-07_findings.md` (finding IDs referenced as A1…L).
Ordering principle: crash/corruption first, then state-machine hardening, then behavioural
correctness, then architecture debt, then polish. Each stage is a coherent, in-game-testable
unit; stages are independent unless noted. **Nothing is committed until tested in-game per
stage** (project rule).

---

## Stage 0 — Decisions needed from the user (blocks parts of later stages)

| # | Question | Affects |
|---|---|---|
| 0.1 | ~~`PHElement::setMass`~~ **RESOLVED (investigated 2026-07-02): provably inert in solo** — all 4 vanilla callers fire pre-activation or are superseded by addInertia; siblings already propagate unconditionally (setMass was the outlier bug). xrRazom itself has ZERO setMass calls (comment is vestigial of the retired immovable-bandaid). Action: keep + rewrite comment as vanilla-consistency fix; optionally revert since nothing exercises it. | Stage 5 |
| 0.2 | ~~`DestroyablePhysicsObject::Hit` ordering~~ **RESOLVED (user, 2026-07-02): intentional** — peer collides locally, host phys sync corrects position. Action reduced to: add a comment at the guard documenting this. | Stage 5 |
| 0.3 | ~~`tasks_pump_station_defense`~~ **RESOLVED (investigated 2026-07-02): unreachable on peers** — gd_task_status_functor is HOST_ONLY-wrapped (xrr_patch_task_guards:56) AND check_task nulls status_functor on clients; dynamic smart-terrain job, never DRX-delegated. Action reduced to LOW hardening: early-return in f_stage[0] when not XrrIsHost(). | Stage 6 |
| 0.4 | `string_table.cpp` " - xrRazom" branding: confirmed accepted carve-out (no action) — just acknowledge. | none |
| 0.5 | `xrr_pda_sync.cpp:94-97` no-op stub `on_lua_spot_removed_all`: implement remove-all replication or delete both ends? | Stage 8 |

## Stage 1 — Crash & data-corruption fixes (small, surgical, highest payoff)

Protocol bump: none of these change wire format.

1. **flush() clears m_deferred** — `net/xrr_net_rpc.cpp:322` (A/K-HIGH, one-liner). Kills the
   dead-session-RPC-replay class.
2. **gvid validation** — null-check `game_graph().vertex(gvid)` result + `rd.good()` bail in
   `handle_peer_level_request` (`net/xrr_net_level_change.cpp:376`) (B2/L-MED, host crash).
3. **JOIN_ARTIFACT_PATHS loop guard** — `net/xrr_rpc_alife.cpp:389` add `rd.good()` (B3).
4. **r_str_raw pointer-wrap** — `core/xrr_buf.h:71` compare `len > size_t(end - p)` (J-MED).
5. **GNS poll-thread races** (A1, A2, B5):
   - disconnect callback stashes raw conn only; conn→netid resolved main-thread in
     `drain_pending_disconnects` (`xrr_net_manager.cpp:1396`);
   - defer accept + poll-group assignment to main thread via pending queue (same pattern as
     `m_pending_hello_conn`) (`:1382`);
   - HELLO nickname snapshot into fixed buffer under existing mutex (`:183`).
6. **PLAYER_EQUIPPED armor wipe** — `[0]`-guard armor in `capture_player_equipped`
   (`player/xrr_peer_db.cpp:113`) AND stop passing stale armor/visual from the
   only_light_change branch (`player/xrr_player_sync.cpp:1036`) — read live inside
   send_equipped like helmet/detector (I-HIGH; every torch toggle corrupts PeerDb gear).

Test: host+peer session — torch toggle then save/transition (gear intact), peer disconnect
during join, host ESC-menu while peer joins, malformed-packet resilience is code-review-only.

## Stage 2 — Lifecycle-gate hardening (K findings; mostly end_session/reset additions)

1. `end_session()` additions: clear `m_pending_faction` (+ clear after Lua apply + gate apply
   on XrrIsConnected) (K-MED, leaks faction into SOLO); clear `m_pending_auto_rejoin` (K-MED);
   re-arm stats+condition reporters (`m_peer_stats_inited`/`m_peer_condition_inited` + blobs +
   actor ptrs, mirroring :1250-1251) (K-MED); clear `m_pending_show_connecting`;
   clear `s_last_sent_condition` + `m_blocked_info_portions` (C).
2. `m_deferred_client_ready`: purge per-peer in `drain_pending_disconnects`, purge in
   `reset_level_state()`, skip replay when sender conn unresolved (K-HIGH — empty-world rejoin).
3. `reset_level_state()`: clear `m_join_complete` (or delete the dead accessor);
   reset `m_broadcast_resume_at` in `on_host_save_load`; clear `m_pending_death_drop`.
4. **Host New Game teardown hook** (K-HIGH): engine-side session teardown on world teardown
   (CLevel::net_Stop or IGame_Persistent game-end, session-gated, suppressed for host-directed
   transition/save-load) + minimum `xrr_end_session_safe()` in `ui_main_menu:StartGame`.
5. **LOAD_LEVEL Lua ack** (K-MED, largest item): arm `m_host_directed_level_change` /
   `m_pending_world_sync` only after confirmed ChangeLevel issuance (Lua ack global or C++
   issues ChangeLevel); rollback + loud log on OnLoadLevel failure; also clear
   `m_host_directed_level_change` in end_session.
6. Menu polish: don't `ClearPendingError()` when raising the connecting dialog
   (`ui_main_menu.script:241`) so fingerprint-reject reasons surface; fix
   `m_pending_client_connected` consume-when-L-null.

Test: rejoin after mid-join disconnect; host quick-load with peer; host New Game with peer
connected; join-reject shows the real reason; co-op → solo new game keeps faction "actor".

## Stage 3 — Sync correctness (id-spaces, ordering, multi-peer)

1. **mirror_map resolve order** — map-first, identity-fallback in `xrr_resolve_host_id`
   (`sync/xrr_mirror_map.cpp:89`) matching artifact_sync (G-MED; feeds phys/destroy/telekinesis).
2. **Offline stash removal** — replace 3× `xrr_force_destroy_object` with `xrr_release_entity`
   (`sync/xrr_pda_stash.cpp:208,230,328`) (G-MED, ghost boxes).
3. **Destroyed-ids pruning** — prune `s_destroyed_ids` on CSE release (or restrict to
   level-static ids) (`sync/xrr_destroyable_sync.cpp`) (G-MED, join destroys recycled object).
4. **DETECTOR_BEEP sender identity** — carry sender netid (or dispatch sender) + optional host
   fan-out (`sync/xrr_artifact_sync.cpp:323`) (G-MED). Wire change → protocol version bump.
5. **Mirror ability maps into registry** — move `s_last_ability`/`s_shield_particle_time` into
   MirrorRegistry teardown (`mirror/xrr_mirror_apply.cpp:19`) (B6).
6. **Attacker fallback** — drop hit instead of `Level().CurrentEntity()` misattribution
   (`sync/xrr_heli_sync.cpp:390`, `xrr_destroyable_sync.cpp:128`).
7. **PLAYER_GRENADE_LINK validation** (B4); **PLAYER_EQUIPPED non-proxy log branch**;
   **HEALTH_THRESH** fix or delete branch (I-MED); **pending_restore quickslots** apply-before-
   bail + include in has_pending() (I-MED); **death edge via Actor()** not CurrentViewEntity
   (I-MED); relation_sync u8 offset → size_t.

Test: two-peer session (beep attribution, disguise), stash deploy/clean at distance,
long-session join after many destructions, grenade + save/load, sleep/cutscene no false death.

## Stage 4 — Bulk-send chunking (16KB-class prevention)

1. `CONTAINER_CONTENTS` chunking (`sync/xrr_container_sync.cpp:929`) (A6).
2. `xrr_join_sync.cpp` 9 unbounded builders → `XRR_BULK_CHUNK_BYTES` flush + terminator
   pattern from world_objects (A7).
3. `JOIN_STASH_SPOTS` chunking (`sync/xrr_pda_stash.cpp:390`).
Wire-shape changes → coordinate one protocol version bump with Stage 3.4.

Test: join into late-game save (700-item stash, hundreds of tasks/spots/zones).

## Stage 5 — Engine guard discipline (A4 + J; behaviour-neutral by construction)

1. **Bridge declarations**: artifact/detector sextet, `xrr_is_peer_kinematic_prop`,
   `xrr_is_peer_explosion`, `xrr_net_unpause_for_multiplayer`; forward-decl or bridge
   registration for `object_factory_register.cpp`.
2. **Self-gating hit-forward**: `xrr_send_peer_destroyable_hit` returns bool "handled";
   replace the inline `is_session_active() && !is_host()` at HangingLamp/BreakableObject/
   DestroyablePhysicsObject/ExplosiveItem Hit sites (0.2 decision applies to Destroyable).
3. **De-include sweep**: `xrr_tick(lua_State*)` bridge fn (Actor.cpp pump); migrate the ~30
   files off `xrr_net_manager.h`/sync headers group by group (actor/level/alife, script_game_*,
   stalker_animation, monsters, UI). Move `xrr_override_actor_level` body out of
   Level_start.cpp; UIGameSP trade flow → one bridge call.
4. **Solo side effects**: add session-active gates to the 4 `is_host()`-only senders
   (script anim ×2, prop attach, monster control edge) killing solo uid-map growth (J-MED);
   move `compute_sound_point` behind the session check (sound_player.cpp:248).
5. **Verify the 10 unread files** (monster_enemy_*, poltergeist*, psy_dog, pseudo_gigant,
   UITalkWnd, UIActorMenuTrade/DeadBodySearch) call-site guards while de-including them.
6. `// xrRazom` marker pass on the ~12 unmarked engine call sites.
7. PHElement::setMass per 0.1 decision.

Test: solo smoke (baseline behaviour unchanged — this stage's whole point), full co-op smoke.
Build-time proof: grep = engine files include only xrr_engine_bridge.h afterwards.

## Stage 6 — Lua fixes

1. `tasks_pump_station_defense` defensive host-gate in f_stage[0] (downgraded to LOW per 0.3 —
   crash path proven unreachable; hardening only).
2. pcall wraps: `disguise_update`→host_eval chain; `orig()` in quest_story_effects wrappers.
3. `xrr_patch_activatables.apply()` one-shot guard.
4. `_G.xrr_cf_task_owner` session reset; weather PSI_CLASS guard alignment;
   `XrrIsHosted()` in the 2 net_server request handlers.
5. Low set: meet squad nil-guard, ui `gm:Connect` pcall, anomalies retry TTL + retry-arm helper,
   phantom cache cleanup hook, mcm_player_name dedupe, dream_callback dedupe.

Test: peer accepts pump-station task (or verified never offered); disguise session with a
deliberately broken companion mod (no gate strand); activatables after quick-load.

## Stage 7 — DRY consolidation (C++, behaviour-preserving refactors)

1. Send helpers: `route_any_to_any` (8 sites), `send_up_or_fanout` (~10 sites),
   `begin_inv_mutate` (11 sites) in xrr_net_manager_send.cpp (~200 lines removed).
2. `xrr_copy_strview<N>` in xrr_buf.h → replace 20 hand-rolled copies + 2 local lambdas.
3. `XrrItemSnapshot::from_item` reuse in send_inventory_snapshot; extract
   `write_player_state()` shared by tick + send_full (fixes the velocity-source divergence).
4. `xrr_resolve_mirror_obj` helper (5 sites in mirror_apply); `peer_data_for_conn` (6 sites in
   relation_sync); Lua string-list bulk emit/apply pair (achievement/route/encyclopedia,
   ~120 lines, unifies truncation limits); join_sync Lua-call scaffold helper (pop-count
   bookkeeping); world_items wire-read helper; trade tolerance constant + detach unification;
   container classification return; INTERACT/DOOR_STATE relay via manager.

Test: co-op smoke + protocol regression (netproto-reviewer agent pass over touched messages).

## Stage 8 — Dead code & comment noise

1. Delete `detect_contact_push` + constants + `m_push_debounce`/`last_local_kick_ms` +
   FLAG_SETTLED discard + stale "Phase 2" comments (~200 lines, A5).
2. Delete: peer_proxy filter param + wrapper, pending_restore manual M_SPAWN header lines,
   find_free_spawn_pos lvid, Lua RETURN_TRUE, pump-station commented block,
   stalker_animation_torso debug block; pda_sync stub per 0.5.
3. Comment pass: 22 fix-memorial comments → delete or compress to invariants; mirror_apply
   removed-case block → one pointer; duplicated remote_phys comment; narration comments;
   stale header comments (player_sync.h "50 Hz"/"30s heartbeat", proxy_stalker plan-file ref).
4. Doc fixes: CLAUDE.md — remove Level_Bullet_Manager from key call sites, fix
   `_G.GameManager` claim (doesn't exist; decide re-add vs doc fix), HELI_STATE bit2 comment,
   xrr_msg_type_name rot note.

## Stage 9 — Structural improvements (optional, discuss before starting)

1. `JoinPhase`/`LevelPhase` enum replacing the five lifecycle booleans (B8/K) — do AFTER
   Stage 2 so semantics are settled.
2. Proxy health single source of truth: SetfHealth in PLAYER_STATE apply; delete
   NET.back() workaround (B15). Relocate xrr_net_script.cpp business logic (party items,
   load_level policy, mine writers, nearest-search) into sync modules / send file (B14);
   standardize conn as u32 across bindings; move snapshot/restore_proxy_relations to
   relation_sync.
3. Strap-gesture puppet: blend end-callback instead of wall-clock; single "puppet allowed?"
   predicate (I-MED).
4. end_session 200ms sleep → GNS linger / staged teardown.
5. world_items deferred-reject → ownership-event alignment (B13, lower confidence).

---

### Suggested execution waves
- **Wave 1 = Stages 1+2** (crash/corruption + lifecycle) — one build, one test session.
- **Wave 2 = Stages 3+4** (sync correctness + chunking) — shares one protocol bump.
- **Wave 3 = Stage 5** (engine hygiene) — big diff, zero behaviour change, easy review.
- **Wave 4 = Stage 6** (Lua) — script-only deploy (`build.ps1 -SkipBuild`).
- **Wave 5 = Stages 7+8** (DRY + dead code) — mechanical, after the dust settles.
- **Stage 9** — individually, on demand.
