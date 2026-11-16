# Adversarial review: `xrr_network_architecture.md` + `xrr_declared_message_semantics.md`

Read-only review against `develop-mt` at `bee90da32`. Paths below are under `src/xrGame/xrRazom/` unless they start with `docs/`, `xrRazom/` or `src/xrGame/`. "Arch" is `docs/designs/architecture/xrr_network_architecture.md`. "Sem" is `xrr_declared_message_semantics.md`. Counts were run with Git Bash `grep` from `src/xrGame/xrRazom` (or from `xrRazom/gamedata/scripts` for Lua), and the command is given beside each count.

---

## 1. Staleness: the "today" claims checked against the code

### 1.1 Envelope rules

| Rule | Claim about today | Verdict | Evidence |
|---|---|---|---|
| E1 | A row records only `jf`; 173 rows; `XRR_MSG(name, jf, short)` | TRUE | `grep -c "^XRR_MSG(" net/xrr_msg_table.h` → 173 |
| E1 | About 14 routing primitives | TRUE (15) | `net/xrr_net_manager.h`, block lines 130–216. Call sites, including declarations: `send_to_host_reliable` 75, `send_rpc_all` 59, `send_rpc_to` 40, `send_rpc_to_conn` 23, `send_up_or_fanout` 21, `route_any_to_any` 15, `send_rpc_world` 14, `send_rpc_all_unreliable` 13, `send_rpc_all_except` 9, `relay_raw_reliable_except` 9, `send_to_host_unreliable` 8, `send_rpc_all_incl_joining` 7, `relay_player_state_to_all_except` 6, `send_rpc_world_to_conn` 4, `send_rpc_to_conn_unreliable` 4. Total ≈ 307 (`grep -rnE "\bNAME\s*\(" --include=*.cpp --include=*.h . \| wc -l` per name). Arch writes `send_rpc_to_unreliable`; no such function exists, and the real name is `send_rpc_to_conn_unreliable` |
| E1 | 33 sites in 17 files call `XrrRpcDispatcher::send_*` / `broadcast_*` directly | PARTLY (about 30 calls in 17 files) | `grep -rnE "XrrRpcDispatcher::(send_reliable\|send_unreliable\|broadcast_)" --include=*.cpp .` → 35 lines in 18 files. 4 of the 5 in `net/xrr_net_rpc.cpp` are definitions. `sync/xrr_join_sync.cpp` has 6 and `sync/xrr_world_rows.cpp` 3 |
| E1 | Relay code is hand-written in each handler | TRUE | `handle_player_died`, `finish_player_state`, `handle_player_equipped`, `handle_player_grenade_throw` (`net/xrr_rpc_player_sync.cpp`); `sync/xrr_vehicle_sync.cpp` (edge vs state relay); `sync/xrr_wounded.cpp` (×2); `sync/xrr_mounted_gun_sync.cpp`; `net/xrr_rpc_world.cpp` (×2) |
| E2 | `sent_by` is called by 4 handlers | TRUE | `grep -rn "sent_by(" .`: `net/xrr_rpc_npc_hit.cpp` (PEER_NPC_HIT), `sync/xrr_npc_use.cpp` (PEER_NPC_USE), `sync/xrr_wounded.cpp` (RESCUE_REQUEST, RESCUE_RESULT) |
| E2 | About 24 handlers call `netid_by_conn` | PARTLY | 37 call sites in 17 files (`grep -rn "netid_by_conn(" --include=*.cpp . \| grep -v "XrrPlayerManager::netid_by_conn"`); some are not handlers (`core/xrr_id_space.cpp`, `net/xrr_net_script.cpp` ×3, `net/xrr_net_manager.cpp` ×4). Not traced: 34 sites read a sender-like `u64` from the payload (`grep -rnE "u64\s+\w*(netid\|sender\|owner\|rescuer\|giver\|from)\w*\s*=\s*rd\.r_u64\(\)"`), e.g. `handle_player_state`, `handle_player_died` and `PEER_NPC_KILLED` (`net/xrr_rpc_alife.cpp`), none checked. That is the size of the "inventory" Sem §4.2 asks for |
| E3 | No `RESULT`; 6 refusal formats; the use-intent poll is 0.5 s / 12 s | TRUE | No `RESULT` row. `xrr_use_intent.script` `request`: `timeout_ms or 12000`, `poll_s or 0.5` |
| E4 | Pollers move their baseline whatever the send returns; `xrr_world_mdata_tick` already returns on success | TRUE (spot-checked) | `sync/xrr_world_mdata.cpp` `s_cache`. `send_rpc_all` / `send_rpc_to` / `send_to_host_*` return `void` (`net/xrr_net_manager.h`) |
| E5 | Watermark `xrr_msg_queue_drop_preceding` and `is_world_family` (14 types) | TRUE | `net/xrr_net_rpc.cpp` `is_world_family`, `is_dropped_by_watermark`. Callers: `net/xrr_rpc_join.cpp` `handle_load_level` (×2) |
| E5 | `requeue_superseded_boot` and `purge_type` "are not staleness checks, and stay" | **FALSE as a basis for "stays"** | `XrrRpcDispatcher::requeue_superseded_boot` **writes the watermark** (`s_drop_all_seq = max(..., m.seq - 1)`) and calls `is_dropped_by_watermark`. `peek_boot_message` and `take_boot_cut` also filter on it. Deleting the watermark (H.1) therefore rewrites the boot cut that Arch says is unchanged |
| E5 | Report discard: `begin_report_discard`, `client_ready_passes_discard` | TRUE | `player/xrr_player_manager.cpp`; `net/xrr_net_rpc.cpp` `client_ready_passes_discard`, `keeps_wire_order`. This is already a host-side per-peer timeline drop |
| E5 | `s_world_gen` never goes on the wire | TRUE | Only in `core/xrr_id_space.cpp` |
| E5 | Section crc is the existing convention (`ZONE_STATE` …) | TRUE | `sync/xrr_zone_state_sync.cpp` `section_crc` |
| E6 | Relays forward the raw packet; lag is not carried | TRUE | `XrrNetManager::relay_raw_reliable_except` / `relay_player_state_to_all_except` via `XrrLink::send_raw` |

### 1.2 Stage 0 (Sem §3, Arch track A)

| Defect | Verdict | Evidence |
|---|---|---|
| `handle_player_died` relays unreliably | **TRUE, still unfixed** | `net/xrr_rpc_player_sync.cpp` `handle_player_died` ends `mgr->relay_player_state_to_all_except(sender, raw)` |
| `PEER_NPC_KILLED` falls back to `CurrentControlEntity` | **TRUE, still unfixed** | `net/xrr_rpc_alife.cpp` `PEER_NPC_KILLED` case: `if (!killer_obj) killer_obj = Level().CurrentControlEntity();` |
| Doc says `xrr_player_sync_send_full` bypasses the stats | **TRUE, doc still wrong** | `docs/guides/code_architecture.md` Known gaps still says "hand-rolls … raw `SendMessageToConnection`". The code uses `send_rpc_to` / `send_to_host_reliable` (`player/xrr_player_sync.cpp`) |
| Doc says a pickup's `ITEM_MOVE` does not wait for a pending creation row | **TRUE, doc still wrong** | `docs/guides/world_sync_objects.md` Known gaps still lists it. `sync/xrr_item_facts_peer.cpp` `apply_item_move` returns `InFlight` on `xrr::creationrows::peer_parked` |

All four are cheap, no-wire fixes, and none has landed. Track A is still entirely owed.

### 1.3 Authority rules

| Rule | Claim | Verdict | Evidence |
|---|---|---|---|
| A1 | The `xrr_gated_*` thunks; parented `spawn_item` passes `id_parent == 0`; `kill_entity` / `set_switch_*` are ungated | TRUE | `src/xrGame/alife_simulator_script.cpp`: `xrr_gated_spawn_item2/3` and `xrr_gated_spawn_ammo` test `id_parent != 0 &&`. `.def("kill_entity", &CALifeSimulator::kill_entity / kill_entity0 / kill_entity1)` and `.def("set_switch_online"/"set_switch_offline", &CALifeSimulator::…)` are raw. Not mentioned by the design: the ungated escape aliases `xrr_create_direct` (4 overloads) and `xrr_release_direct` |
| A1 | Community goodwill: a post-write hook only, no pre-write refusal | TRUE | `src/xrGame/relation_registry.cpp`: `xrr_on_community_goodwill_written` after the write (×2); `XrrCommunityGoodwillChangeScope`, which the design does not list |
| A1 | `SetGoodwill` has no hook | PARTLY | It has a log-only `xrr_debug_goodwill_write` (`relation_registry.cpp` `SetGoodwill`) and `xrr_proxy_goodwill_fallback` on the read side. No refusal: TRUE |
| A1 | NPC info gate only for `npcx_`; only `is_npcx` names replicate | TRUE | `sync/xrr_npc_info_sync.cpp` `xrr_npc_info_write_blocked`, `is_npcx` |
| A1 | No `save_var` wrapper; only `_G.se_save_var` is wrapped | TRUE | `xrr_patch_se_store.script`, the only hit for `se_save_var\s*=`; no `save_var =` anywhere |
| A1 | `host_owns` membership | TRUE | `sync/xrr_entity_release.cpp` `host_owns`. The comment "Host-dropped ground items are deliberately not covered" is the parentless hole Arch §7 names |
| A3 | `s_client_create_gate` is armed from `xrr_patch_client.apply()`; three tests | TRUE | `mirror/xrr_mirror_registry.cpp` `xrr_client_alife_create_blocked` (armed, `xrr_is_peer_session`, `peer_chain_window`). `xrr_patch_client.script` `apply()`: `XrrNet():SetClientCreateGate(true)` |
| A4 | About 70 replacements; 85 patch files, 50 in `mod_patches/` | TRUE / slightly drifted | 68 top-level `module.fn =` replacements plus 8 `unregister_cb` calls in `apply()` (lines 62–840). `ls xrr_patch_*.script \| wc -l` → 35 and `ls mod_patches/xrr_patch_*.script \| wc -l` → 51, so 86 in all. **Sem F2's "about 120 rows" and "about 100 patch files" are stale and contradict Arch** |
| A4 | `_G.alife_create` "only re-states an engine gate" | **FALSE** | `xrr_patch_client.script` `apply()`: `_G.alife_create` forwards the `ph_sleepbag` deploy (`SendPeerStashDeploy`) and returns a stub id because "item_tent's sleepbag branch derefs se_obj.id inline". `bar_arena_teleport` re-wraps it to capture the loadout. Deleting it once the engine gate refuses with `nil` would crash `item_tent` |
| A5 | Three Lua entries; `requester_avatar` is called per verb | TRUE, but the inventory is incomplete | `_G.OnWorldUseIntent = dispatch` (`xrr_use_intent.script`); `OnPeerQuicksaveRequest` (`xrr_net_server.script`). `requester_avatar(` has 6 hits, 5 of them in `mod_patches` (mags_redux, pba ×2, wpo) and `xrr_patch_companions`. **Not named: an acting-player Lua global already exists**, `_G.xrr_quest_accept_conn`, set around story handlers in `xrr_patch_quests.script` `OnQuestAccept` and read in `xrr_patch_common.script` (arena), `xrr_patch_companions`, `xrr_patch_wounded`, `xrr_patch_quest_drx` and `xrr_patch_individually_recruitable_companions` (8 refs in 6 files). `XrrPlayerIdentityCall` is already used per verb in 10 mod-patch sites |
| A6 | Six hand-rolled apply shapes | TRUE (6) | `InfoPortionApplyScope` (`net/xrr_rpc_join.cpp`), `AchievementApplyScope`, `GoodwillApplyScope` (`sync/xrr_relation_sync.cpp`), `s_applying` (`sync/xrr_item_se_data.cpp`), `s_applying` (`sync/xrr_npc_info_sync.cpp`), `tl_in_remote_apply` / `RemoteApplyScope` (`sync/xrr_pda_sync.cpp`). Not mentioned: `XrrCommunityGoodwillChangeScope`, `XrrHostDeathScope`, and the relation sync's `s_change_depth` / `s_own_depth` / `s_apply_depth` |
| A6 | `tl_in_remote_apply` is a main-thread static | PARTLY | It is declared `thread_local`, the only `thread_local` in the tree (`grep -rn thread_local`). Folding it into a plain static on the MT engine line needs its two readers checked as main-thread-only; Arch asserts this without evidence |
| A6 | Class 3 fan-out is "two hand-rolled re-shares" | **FALSE for goodwill** | `sync/xrr_relation_sync.cpp` `xrr_handle_peer_goodwill` writes the shared delta to the host actor. The fan-out is `share_with_peers`, run from the **write hook** `xrr_on_community_goodwill_written` on *every* host-actor shared write, host-originated ones included. It writes each avatar (`apply_to_peer`) or the PeerDb row, and peers receive `RELATION_SYNC`, not a relayed message. There is no relay to declare and nothing in the handler to delete. For infos it is TRUE: `handle_info_portion_payload` re-sends per name through `send_info_portion` with the originator |

### 1.4 Convergence rules

| Rule | Claim | Verdict | Evidence |
|---|---|---|---|
| C1 | Flags tail only in `xrr_write_creation_rows` | TRUE | `sync/xrr_world_rows.cpp` `xrr_write_creation_rows` writes `w.w_u8(xrr_creation_row_flags(id))`; `write_subtree` and `xrr_write_creature_rows` do not |
| C1 / §5 / D | "Creatures already come online from their rows" | TRUE, so the tracker's stale-row note is **already absorbed** | `sync/xrr_online_bulk.cpp` `xrr_write_creature_online_entry` (`XRR_ONLINE_ROWS` + `write_tail`); `mirror/xrr_mirror_spawn.cpp` `apply_creature_rows`. The current Arch §6 D has three steps and no D.4. **Residue:** the `XRR_ONLINE_RECORD` path (`OnlineBulkAccumulator::add_entity`) and `MirrorRegistry::create_mirror_cse` (spawn by section, hand-copied visual / name / community) still serve avatars, crows and phantoms (`xrr_creature_rides_rows` excludes them). Tracker S3 (`docs/plans/code_issues_to_revalidate.md`) still defers to a "mirror-spawn CSE blob design" that no longer exists, and Arch C1 still cites "the CSE-blob design's divergence table" |
| C2 | `OnJoinTask` is add-only; stash `apply_add` and role `apply_add_local` are add-only; map marks / `kClearAll` replace | TRUE | `xrr_net_client.script` `OnJoinTask`; `sync/xrr_pda_stash.cpp` `apply_add`; `sync/xrr_pda_role.cpp` `apply_add_local`; `sync/xrr_map_mark_sync.cpp` `apply_snapshot`; `sync/xrr_npc_info_sync.cpp` `kClearAll` |
| C1 / C4 | One `xrr_snapshot_emit(peer)` "is what the join calls" | **Inconsistent with the join's phases** | `player/xrr_player_manager.cpp` `sync_join_all`: tasks and role markers are Phase A (before `JOIN_PRE_COMPLETE`); stash spots, map marks, achievements, routes and encyclopedia are Phase B. `xrr_send_actor_snapshot` (info portions, actor pstor, pstor restore) rides `WORLD_CREATE` (`net/xrr_net_send_level.cpp`). One list cannot be "what the join calls" without moving domains across the phase boundary that exists for ordering reasons, which the comments state |
| C3 | Five engine reasons a row waits | TRUE | `sync/xrr_creation_rows.cpp` (`PARK_MS` 10000, `PARK_FRAMES` 120); `mirror/xrr_mirror_spawn.cpp` `claim_host_id` → `XrrIdClaim::Wait` |
| C3 | The client-flags / zone / stash / role queues are "facts for a record in transit" | **FALSE for 3 of 4** | `s_client_flags` requires the record (`xrr_queue_client_flags`: `fact_entity(id)` or return). Its comment: "Client-only state a copy takes once its client object exists … An offline copy waits as long as it lives". Zone `s_pending` waits for `net_Find` (the online zone). Role `s_pending` waits for `Level().Objects.net_Find` (`sync/xrr_pda_role.cpp`), **not** `alife_object`. Only stash (`objects().object(id, true)`) waits for the record. The pin (`Fix()`) and bone attach have **no CSE field**, so the "record field" route is §8 Q4 plus a format extension |
| C3 | `m_weapons` is a change-only latch | TRUE (not re-traced) | `mirror/xrr_mirror_weapon.cpp` |
| C4 | The caches `s_cache`, `m_peer_sent`, `s_art_sent`, `last_sent_*` | TRUE | `sync/xrr_world_mdata.cpp`; `ai/xrr_ai_broadcast.*`; `sync/xrr_artifact_sync.cpp`; `last_sent_` in `sync/xrr_physics_sync.cpp` (20), `sync/xrr_peer_report.cpp` (19), `sync/xrr_vehicle_sync.cpp` (8) |
| C4 | `sync_join_all` is guarded by `m_ready_peers` and ends Phase A with `JOIN_PRE_COMPLETE` | TRUE | `XrrPlayerManager::sync_join_all` |

### 1.5 The §4.3 queue inventory

Every named queue exists (one grep per name). Row problems:

| Row | Verdict | Evidence |
|---|---|---|
| Section heading "each waits for a record that is in transit" | **FALSE for 7 of 14 rows by the table's own "Waits for" column** | "the item's online" (`s_client_flags`), "the zone's spawn", "the client object" (`s_pending_fixups`, `s_pending_explosions`), "the holder's online" (`s_pending_props`), the role mirror (`net_Find`), and the world-object `s_pending_fixups`. These wait for the **view**, not the record, so the row park cannot hold them |
| `s_pending` (role spots): "the mirror's record" | FALSE | `sync/xrr_pda_role.cpp` tests `Level().Objects.net_Find` |
| `m_pending_shots` under `XrrNetManager` | FALSE owner | `ai/xrr_ai_broadcast.{h,cpp}` |
| `m_deferred_equipped` under "player sync" | FALSE owner | `player/xrr_player_dummy_registry.*` |
| NPC lock pending claim, `sync/xrr_npc_lock*.cpp` | PARTLY | The file is `sync/xrr_npc_lock.cpp`: `s_pending_lock_npc_id`, `s_pending_lock_purpose` |
| **Missing from "every queue"** | Inventory incomplete | `s_pending` in `sync/xrr_heli_sync.cpp` (the heli event latch, which is exactly Sem §2's heli dead-bit-vs-lifecycle seam), `s_pending_blobs` (`sync/xrr_world_seed.cpp`), the TTL maps `s_suppressed_items` (`sync/xrr_container_intent.cpp`, `sync/xrr_send_to_peer.cpp`), `s_synced_containers`, `s_gear_inflight` (`sync/xrr_possession.cpp`), the PLAYER_EQUIPPED defer (`dummies().defer_player_equipped`), and `XrrPendingRestore`. All are listed in `docs/known-debt.md` "Deferred queues", so the two documents disagree |
| Stage references "stage 11 / 12 / 14 / 16" | STALE | §6 now uses tracks A–H with no numbered stages; §4.3 and §8 Q4/Q5/Q8 still cite stage numbers |
| Counts | Inconsistent | Arch "about 30", Sem F3 "about 25", known-debt "about twenty" |

---

## 2. Internal consistency

| # | Contradiction | Where |
|---|---|---|
| I1 | **ITEM_INTENT is both an upward fact and an intent.** §3.1: "A player-owned write is made locally and replicated **up** as a fact (`PLAYER_STATE`, `ITEM_INTENT` add / remove / mutate …)". A2 lists `ITEM_INTENT` among the intents answered with `RESULT` and says "the item ops lose their optimistic local apply". `docs/guides/item_sync.md` Decisions that stand: "`ADD`/`REMOVE`/`MUTATE` are a peer's report on its own inventory". A2 amends a standing decision without naming it | Arch §3.1 vs A2; item_sync.md |
| I2 | **Per-peer frame epoch vs "one packet serves the fan-out" and `RAW_*` "forwards the bytes unchanged".** `XrrRpcDispatcher::broadcast_reliable` builds one packet for every peer ("SendMessageToConnection copies synchronously, so one packet serves the fan-out"). E1's `RAW_*` relays forward bytes unchanged. A host-stamped per-peer epoch makes every broadcast and every relay per-recipient: a re-stamp per conn, and under `PACKED` a recompression per conn, since the epoch sits inside the compressed region (Arch §2) | E5 amended; Sem §4.1; `net/xrr_net_rpc.cpp` |
| I3 | **H.1 deletes "the pending table's `LOAD_LEVEL` clear"**, but the pending table is built by E, and the graph has no E↔H edge. Order E→H builds a clear and then deletes it. Order H→E deletes nothing, and E must then be built epoch-aware from the start, which the E gate does not say | §6 H.1, E |
| I4 | **The A6 "HANDLER relay deletes two re-shares" contradicts the HANDLER definition.** In Sem §4.1, `HANDLER` means the handler rewrites and relays, so the dispatcher automates only `RAW_*`. Declaring a row `HANDLER` deletes no code by definition. For goodwill there is no relay at all (§1.3 A6) | Arch A6, C.3; Sem §4.1 |
| I5 | **A5 makes `db.actor` ambient inside three entries; A6 rejects ambient flags for the same reason.** Arch says every other callback a handler fires "runs unswapped", but `call_with_player_identity` (`xrr_patch_common.script`) swaps the globals `db.actor` / `AC_ID` for the whole call, so any news or money callback fired synchronously inside `OnWorldUseIntent` sees the avatar. Nothing in the mechanism unswaps them | A5 vs A6 / §7 "ambient host-apply flag" |
| I6 | **E1 amendment vs B.1/G ordering.** E1 criticises Sem for keeping `rel` checked under `DEBUG` beside the primitive ("two sources of truth"). Yet B.1 lands the `rel` column and only G makes sends read it, so between B and G the tree has exactly that state | §2 E1; §6 B.1, G |
| I7 | **`send_down(type, payload, reach)` has no exclude.** `send_rpc_all_except` (9 refs), `route_any_to_any` (originator excluded) and the relays all exclude a connection. Either a fourth parameter (refusal: "Don't collapse `send_rpc_all` into `send_rpc_all_except(Invalid)`") or `_except` survives. `BOTH` rows ("a `BOTH` row passes it") keep reliability at the call site, which is a second spelling | E1 amended; code_architecture.md "Routing refusals" |
| I8 | **Sem's amendment list is incomplete.** Arch also voids Sem §4.3's rollback rule (A2) and §4.3's `LOAD_LEVEL` invalidation (H.1), and replaces §4.2's dispatcher-run `sent_by` with the context. Sem's header lists only §4.1, §4.5, §5 and §6 | Sem header |
| I9 | Sem F2 "about 120 rows / about 100 patch files" vs Arch A4 "about 70 / 85" | §1.3 |
| I10 | "Count: … 16 fold into the row's park" rests on the inventory whose heading is wrong for 7 rows (§1.5) | §4.3 |

Rules that depend on an open question (§8), and the track each one can stall:

| Open question | Blocks |
|---|---|
| Q1 togglers | The info domain stays out of the digest (C4), and C4's "closes the toggler churn" is void until Q1 is answered |
| Q2 non-`npcx_` NPC infos | C.4's NPC-info setter gate ("with the replicated set widened") |
| Q3 task terminal verdict | **F.1's first domain (tasks)**. The track's opening commit is gated on an open question |
| Q4 record fields / `client_data` safety | D.3 entirely, and the C3 fold of the online-waiting queues (§1.5) |
| Q5 report discard | Part of H.1's deletions |
| Q8 Sem §7 audit findings | "Precede stage 1", which no longer exists as a stage |

Track dependencies in §6:

| Edge | Verdict |
|---|---|
| F → C | Weak. F needs only the drift injector, which C.2 carries by choice, not by need. F's digest scope uses existing classifiers (`xrr_task_is_local`, `is_local`, pstor essentials), none of which C adds |
| F → E | Valid only for the task domain (a locally-given accepted task would be reconciled away). Stash and role reconcile do not need E |
| F → H.1 | Not needed. The digest is reliable, and on the peer the existing watermark already drops pre-`LOAD_LEVEL` messages |
| F → D.2 | Weak. Only the stash and role reconcile sets interact with the parks |
| C → B | Only C.3 needs B (the `HANDLER` concept). C.1 (arming) and C.2 (script gates) have no B dependency and could run first |
| E → B | Weak. `RESULT` is a new row, and handlers already have `sender`. Its real dependency is on H (I3) |
| G → H | None, correctly |
| D first, "depends on nothing" | TRUE, but the justification fails (§4) |

---

## 3. Root cause or band-aid, per rule

| Rule | Removes the mechanism, or adds one beside it? | Aligns with vanilla? |
|---|---|---|
| E1 `dir`/`relay` | Removes the per-handler direction tests and the `RAW` relays (root) | Vanilla xrServer/xrClient split by role, so yes |
| E1 `rel` from the row | Removes a choice at roughly 300 call sites, but leaves `BOTH` and per-object choices (vehicle edge vs state) at the call site | Neutral |
| E2 sender once | Root for the 4 `sent_by` calls and the ~24 resolutions. Leaves the 34 payload-claimed netids in place by choice (Sem §4.2) | Vanilla takes the sender from the client id, so yes |
| E3 `RESULT` + pending table | Replaces 6 refusal formats, a poll and a TTL. Adds a standing table on the peer | Vanilla MP is pessimistic and has no table: the server event *is* the answer. A pending table is more than vanilla |
| E4 delivery | Root (edge from the hook) | Yes |
| E5 epoch | **Second mechanism beside a working one for host→peer.** The local seq watermark already gives "older than `LOAD_LEVEL`" on one ordered stream. The real gaps are peer→host (stale `PEER_LIVE` †), which Sem's two-field echo covered without touching any payload. The frame field buys uniformity at the cost of I2 and the boot-cut rewrite (§1.1) | Vanilla has no epoch; it reconnects |
| E6 relay frame | Root for lag and origin | n/a |
| A1 gates by kind | Root for the engine-visible kinds; correct placement at the luabind thunk | Partly. Vanilla MP clients have no a-life at all |
| A2 pessimistic | Root for refusal seams. **Item ops:** not a root fix but a policy change against item_sync's standing decision (I1) | Yes, vanilla MP is pessimistic |
| A3 arming | Root (one small fix) | n/a |
| A4 denylist | Not a mechanism change; review only. The deletion premise is partly false (`_G.alife_create`, §1.3) | n/a |
| A5 acting player | Root for the C++ credit sites. In Lua it adds a third identity path beside `_G.xrr_quest_accept_conn` and the per-verb `XrrPlayerIdentityCall` (10 sites), and deletes neither | Neutral |
| A6 context | Root (one writer) | n/a |
| A6 `XrrApplyScope<Kind>` | Cosmetic: six shapes become one template, same placement, same count of scopes. It removes no state and closes no gap the design lists ("Closes: … become one shape") | n/a |
| C1 one writer | Root (flags tail) | Yes ("a row is a save row") |
| C2 reconcile | Root for add-only receivers | Vanilla's full snapshot is a load, so yes |
| C3 record + row park | Root for the in-transit class only. For online-waiting facts it needs CSE fields that do not exist (pin, attach), so either a format extension or the queues stay | Yes in principle (`net_Spawn` from the CSE) |
| C4 digest | **Adds a standing detector beside the event sync** for gaps the doc says were not seen (§4). It is a band-aid over "events can be lost", where the root fixes are E4 (reliable edges) plus C2 at the join | Vanilla has no digest |

---

## 4. Cost ledger, per track

What the doc itself says was seen in play (Arch §6): *"the one divergence observed is a mirror's position and animation stalling after a load, which is track D … The silent refusals E answers and the stale snapshots F repairs have not been seen in play."* A2 adds: *"The current round trips are judged fine in play, item ops included."* That second claim cannot be about pessimistic item latency, because the item ops that A2 makes pessimistic (drop, ADD/REMOVE/MUTATE) are optimistic today. The guides record no "mirror position/animation stall after a load". The nearest entry is "A `mirror weapon arm timeout` burst after a load stall is unexplained" (`docs/guides/world_sync_creatures.md` Known gaps), and C3 explicitly **keeps** `m_weapons`. So the observed gap that orders D first does not map to any D step's gate.

| Track | Deletes (verified where possible) | Adds | Net | Always-on? | Justified by an observed gap? |
|---|---|---|---|---|---|
| A | 1 fallback line, 1 relay call swapped; 2 doc lines | 0 | Less | No | Defects found by reading (†) |
| B.1 | Per-handler `RAW` relay calls (~15 sites: `relay_raw_reliable_except` 9 refs, `relay_player_state_to_all_except` 6 refs, minus definitions); direction tests in handlers (≈28 `!mgr->is_host()` inside `XrrReader` handlers, rough awk over the handler bodies) | 4 columns × 176 rows; dir gate; `RAW` path; receive-side reliable flag in `XrrRawMessage`; fingerprint change | Roughly neutral in lines, fewer decisions | Gate per message | No (audit-driven) |
| B.2 | ~24 `netid_by_conn` resolutions, 4 `sent_by` calls, `requester_avatar` calls (6) | `XrrDispatchContext` (RAII), `xrr_acting_player()`, 3 Lua identity entries | Less | Context per dispatch | No (dialog / DRX credit gaps are † in the guides) |
| C.1 | `SetClientCreateGate` bind + 2 Lua lines, 1 test | 0 | Less | No | No |
| C.2 | Lua rows that "only re-state" a gate: fewer than claimed (§1.3); realistically the `death_manager` / `treasure_manager` spawners only if their nil returns are safe | 3 thunk families (`kill_entity` ×3, `set_switch_*` ×2), `save_var` wrapper, `se_save_var` refusal, budgeted logs, a DEBUG injector | **More** | Gates on every call (cheap) | No |
| C.3 | 6 hand shapes → 1 template; "two re-shares" (info only, ~10 lines; goodwill none) | Template | ≈ neutral | No | No |
| C.4 | 0 | 3 setter pre-write refusals (`SetCommunityGoodwill`, `ChangeCommunityGoodwill`, `SetGoodwill` + `ForceSetGoodwill`); possibly a wider NPC-info set | More | Yes, on every goodwill write | No (the guide gap "peer Lua can still write its own community matrix") |
| D.1 | — | flags tail on cut and creature children; bump | Slightly more | No | Torch / `fix()` gaps (guide, not stated as seen) |
| D.2 | `s_client_flags`?, zone `s_pending`, `s_parked_adds`, role `s_pending` (only stash truly folds, §1.5) | Fact attachment on `ParkedEntry` | Less only for in-transit kinds | No | Role-icon stall loss, already fixed in part by the deadlines doc |
| D.3 | `m_script_anims`, `m_actor_goodwill`, `m_npc_torches`; ~10 item-facts queues (contingent on Q4) | Record fields (format extensions, bump), online-entry fields (bump) | Less if Q4 resolves | No | Partly: the closest observed gap is kept |
| E | 6 refusal formats; use-intent poll; possession in-flight TTL; Sem rollback list (moot) | `RESULT` row; `u16` token on request rows; peer pending table with per-type timeouts; deferred host replies carry tokens; bump | ≈ neutral, more state | **Yes: pending table** | **No** ("have not been seen in play") |
| F.1 | Add-only receivers become reconciles; join vs delta writers merged per domain | Removal halves for tasks / stash / role; terminal-verdict channel (Q3) | ≈ neutral | No | **No** |
| F.2 | 0 | `WORLD_DIGEST`, `RESYNC`, a periodic host walk of every snapshot domain incl. a `lua_next` walk of `task_manager` and `db.storage` every N s, a peer walk, sub-digest logging, news-suppressed rebuild path, `xrr_snapshot_emit` | **More** | **Yes: periodic digest** | **No** |
| G | Unreliable delta bits for transitions; poller baselines | Reliable edges; stamp checks; `bool` returns on ~300 send sites; bump per stream | ≈ neutral | No | Partly (NPC reload missed, short BEGIN lost: guide gaps) |
| H.1 | Watermark, `is_world_family`, report discard (Q5); pending-table clear (I3) | `u16` on **every** message both ways, two per-peer counters, a per-row column, per-recipient stamping (I2), boot-cut rewrite (§1.1); bump | **More** | **Yes: frame epoch** | **No** (stale `PEER_LIVE` is † in `docs/guides/session_lifecycle.md`) |
| H.2 | — | Section crc on 7 fact types; bump | More | No | No (recycle seams are guide gaps) |
| H.3 | Grenade id patch, vehicle stamp rebase | Relay frame (origin + age), bump | ≈ neutral | Per relay | No (3p lag) |

Standing complexity with no observed gap behind it: the digest (F.2), the pending table (E) and the frame epoch (H.1). The design's own priority line puts E and F last for that reason, yet H.1 is a prerequisite of F and sits before it.

---

## 5. Risk

| Track | Breaks that host + 1 peer would miss | Wire |
|---|---|---|
| A | The `PLAYER_DIED` reliable relay is visible only with 3 players | none |
| B.1 | An `ANY` row actually handled on one side only (Sem §7 Q1); a `RAW` relay now unconditional (`PLAYER_DIED` relays without an avatar, the intended change) reaching a peer mid-join | fingerprint |
| B.2 | Context nesting through `replay_deferred_*`, `dispatch_pending_join` and the held actor-state replay; 3p attribution; Lua identity leaking into callbacks (I5); mod patches that already call `XrrPlayerIdentityCall` (10 sites) nesting under the entry swap | none |
| C | A mod's Lua that tolerated a silent peer write now gets `nil` and errors (the `item_tent` class, §1.3). Shows only with that mod loaded | none |
| C.4 | Goodwill cascades fired inside a host apply on a peer; `XrrCommunityGoodwillChangeScope` interplay | none |
| D | Slow join (a row parked across many frames with facts attached); recycled ids while GE_DESTROY is pending; a level change mid-park | bump |
| E | Level change mid-request; 3p concurrent requests; **every pessimistic item op adds an RTT on a relayed/slow link**; vanilla UI paths (drop, eat) that expect a synchronous local result | bump |
| F | A mod's Lua task tables in the digest walk producing permanent mismatch → rebuild loops; save/load mid-rebuild; Lua garbage on the host (the walk must create none) | 2 rows |
| G | Per-stream; a missed edge hook | bump per stream |
| H.1 | 3p broadcasts and relays (I2); a peer held on the faction screen; redirects; the boot cut (§1.1); `PACKED` interaction | bump |
| H.2 / H.3 | Recycled ids (scripted only); 3p lag | bump |

Behaviour-neutral refactors (allowed as "moves"): B.2's C++ half, C.3, parts of G's `bool` returns. Everything else changes wire or Lua surface and must not be labelled a move.

---

## 6. Coverage of the maintainers' complaint

| Complaint (verified count, command) | Designs | Section |
|---|---|---|
| `XrrNetManager::get()` sites: **449** (`grep -rn "XrrNetManager::get()" --include=*.cpp --include=*.h . \| wc -l`) | **Not at all** | Neither doc mentions it. known-debt's fix ("create the manager at boot") is not adopted |
| `!mgr` tests: 365 not followed by `->` (`grep -rnoP "!mgr(?!->)\b"`); 76 bare `if (!mgr)` | **Not at all** | — |
| Role / session preambles: `!mgr \|\| !mgr->is_host()` 97; full three-part preamble 15; `!mgr->is_host()` 189; `!mgr->is_session_active()` 136; `is_host()` 438; `is_session_active()` 168 | **Partly**: the dir gate (B.1) removes only the direction subset inside handlers (≈28). Ticks, hooks and seams keep theirs | E1 |
| `g_pGameLevel` tests: **267** (`grep -rnw g_pGameLevel`); `!mgr \|\| !g_pGameLevel` 22 | **Not at all** (the epoch is not a "world exists" predicate) | — |
| 14 bools in `XrrWorldEntry` (`grep -nE "^\s+bool\s+m_\w+" net/xrr_world_entry.h`) | **Not at all**, explicitly untouched | §4.3 "Stays as the dispatcher's own holds": "the deferred `LOAD_LEVEL`, the actor-state hold — `XrrWorldEntry` — unchanged" |
| File / namespace statics: **394** mutable `s_*` in 77 files, 64 of them `bool` (regex in the transcript; the "~200" in the complaint is low) | **Partly**: C3 deletes maybe 5–10 queues; the apply-scope template keeps the same flag count; H.1 deletes 2 watermark statics | C3, A6, E5 |
| `_G.xrr_*` scope flags: 11 boolean (`grep -rhoE "_G\.xrr_[a-z_]+\s*=\s*(true\|false\|nil\|[0-9]+)" \| sort -u`) | **Not at all.** A6 "Does not close: `_G.xrr_applying_remote_task` and `_G.xrr_applying_logic_section`". A5 adds an entry beside `_G.xrr_quest_accept_conn` without retiring it | A5, A6 |
| Six "peer in the world" predicates (40 call sites: `grep -rn "is_join_complete()\|world_sync_ready()\|pending_world_sync()\|join_bulk_received()\|boot_in_flight()\|has_character(\|is_ready("`) | **Not at all** | — |
| ~20 hand-clocked deferral queues | **Partly**: C3 folds the in-transit ones (honestly about 4–8, §1.5); everything else is "unchanged" | §4.3 |
| Hand-kept tick and reset lists: `run_frame_polls` 35 calls, `reset_session_modules` 37 (awk over each body) | **Not at all**, and F adds a new hand-kept list (`xrr_snapshot_emit`) | C4 "is one list" |
| Over-guarding from the reset seams / three replay owners | **Not at all** ("a known gap of their own … untouched here") | C3 "What stays" |

Net: the designs target correctness gaps (F1–F3). The maintainability complaint (guards, latches, flags, predicates, lists) is almost entirely out of scope, and in three places (the digest, the pending table, the epoch) the design adds always-on state.

---

## 7. Missing alternatives (listed, not recommended)

| Pattern | Where it applies | Standing decision it must respect or amend |
|---|---|---|
| **Manager lifetime = process lifetime** (construct at boot, never null) | Makes 449 `get()` sites and 365 `!mgr` tests go; known-debt already names it | "The singleton stays" (compatible); no amendment needed |
| **Role-split dispatch / handler sets** (host handlers vs peer handlers chosen once by role) | Removes in-handler `is_host()` branches more completely than a `dir` column; `ANY` rows split into two cases | "Dispatch switches stay" (compatible if two switches); "no layered architecture" |
| **One explicit world-entry state machine** (enum, not 14 bools), with the holds keyed on it | `XrrWorldEntry`, the six predicates, the three replay owners | code_architecture.md Known gaps: "only if it proves to help". It would need that bar met |
| **Session object with scoped lifetime** (session state owned by an object created at session start, destroyed at end) | Replaces hand-kept `reset_session_modules` / `clear_level_sync_state`; makes A3's arming natural | "`update()` / `end_session()` are a cross-cut" would need amending; "no registration map" excludes auto-registered resets |
| **Vanilla-MP-style pessimistic client without a pending table** (the host's fact *is* the answer; only refusals get a message) | E3 / A2 with no per-type timeouts or tokens | Sem §4.3; item_sync.md "Takes are routed, not predicted" already follows it |
| **Peer→host epoch only** (Sem's original echo, or a byte on `UP` rows) | The `PEER_LIVE` / report-discard gaps without per-recipient stamping | Arch's own §2 amendment would be reverted |
| **Snapshot-on-transition instead of a periodic digest** (re-send the snapshot domains at every level change / save load, already partly done for tasks, Arch §8 Q6) | C4's repair without an always-on detector | None |
| **Lua write tracing / taint in debug builds** (a peer-side hook that logs any host-owned-kind write with a traceback) | A1/A4 completeness, instead of gates for every kind | "No band-aids"; would be debug-only |
| **Convention: owned-object handout through the dispatch context** (context carries `mgr`, the sender and the avatar into every handler) | Removes handler-body `get()` and null preambles | "Hand out owned objects" (compatible) |
| **Per-type ordered channels on GNS lanes** | Rejected in §7 for now | xrr_gns_lane_separation.md trigger |

---

## 8. Ten most important findings

1. **The C3 fold rests on a misclassification.** At least 3 of the 4 named parks, and 7 of the 14 §4.3 "fold" rows, wait for the online **view**, not the in-transit record: `s_client_flags` requires `fact_entity`, role `s_pending` tests `net_Find`, zone `s_pending` tests `net_Find`. Their pin/attach state has no CSE field (`sync/xrr_item_facts_peer.cpp` comment on `PendingClientFlags`).
2. **§3.1 and A2 contradict each other on `ITEM_INTENT`** (upward fact vs answered intent). A2 silently overturns item_sync.md's standing decision "ADD/REMOVE/MUTATE are a peer's report on its own inventory", on the strength of "round trips judged fine", which cannot have been measured for ops that are optimistic today.
3. **The per-peer frame epoch breaks one-packet fan-out and unchanged-bytes relays** (`XrrRpcDispatcher::broadcast_reliable` comment; Sem §4.1 `RAW_*`), and multiplies `PACKED` compression per recipient. None of this is costed.
4. **H.1's "watermark deleted, boot cut unchanged" is false.** `requeue_superseded_boot` writes `s_drop_all_seq`; `peek_boot_message` and `take_boot_cut` filter on `is_dropped_by_watermark` (`net/xrr_net_rpc.cpp`).
5. **A6's claim to delete "two hand-rolled re-shares" is false for goodwill.** The fan-out is `share_with_peers` in the write hook, which also serves host-originated writes and works through avatar writes plus `RELATION_SYNC`, not a relay. A `HANDLER` row by definition deletes no handler code (`sync/xrr_relation_sync.cpp`).
6. **The three always-on mechanisms (digest, pending table, frame epoch) are justified by no observed gap.** In the doc's own words: "The silent refusals E answers and the stale snapshots F repairs have not been seen in play". The stale `PEER_LIVE` is † (`docs/guides/session_lifecycle.md`).
7. **The observed gap used to order D first maps to no D gate.** The nearest guide entry (weapon-arm timeout after a load stall) is explicitly kept by C3 ("`m_weapons` stays").
8. **The maintainers' complaint is out of scope.** 449 `get()`, 365 `!mgr`, 267 `g_pGameLevel`, 14 world-entry bools, 394 mutable statics, 11 `_G.xrr_*` flags, 6 in-world predicates and the 35/37-entry tick/reset lists are all untouched or explicitly "unchanged" (§4.3, A6 "Does not close"), and F adds a new hand-kept list.
9. **Stage 0 has not landed**: the unreliable `PLAYER_DIED` relay, the `CurrentControlEntity` fallback and the two wrong doc lines are all still in the tree. These are the cheapest correct changes in either doc.
10. **The A4 deletion premise and A5's identity inventory are both incomplete.** `_G.alife_create` does more than restate the gate (sleepbag stub, arena capture), and A5 ignores the existing `_G.xrr_quest_accept_conn` acting-player global (6 files) and 10 per-verb `XrrPlayerIdentityCall` sites. Its "callbacks run unswapped" claim contradicts the global swap in `call_with_player_identity`.

Also worth fixing in the docs: the stale "stage 11/12/14/16" references; Sem's out-of-date row and file counts; the queues missing from §4.3 (heli `s_pending`, `s_pending_blobs`, the TTL maps, `s_gear_inflight`); the F→C/H edges that are weaker than drawn; and F.1's first commit being blocked on open Q3. Tracker S3 and Arch C1 still cite a "CSE blob" design that no longer exists, while `create_mirror_cse` still serves avatars, crows and phantoms.

---

## What I did not check

- Nothing was built or run in-game; every behavioural claim is from reading the code.
- `m_weapons` / `compute_delta_mask` change-only semantics, `m_pending_setups`, `s_pending_parts_resync`, `s_pending_trade_npc`, the NPC lock pending claim, and the world-object `s_pending_fixups` were located but not traced.
- `xrr_packed_reliable.md` and `xrr_gns_lane_separation.md` were read only at heading level. `xrr_deferred_queue_deadlines.md` only its opening sections.
- `handle_client_ready`'s redirect, `on_host_save_load`'s faction-screen hold, and `replay_deferred_load_level` were taken from the docs, not re-read.
- The Sem §2 refusal-format table (6 formats) and the "one fact on two paths" heli claim were not re-traced message by message.
- The handler-guard counts (≈28 host-only negations, ≈107 null tests inside `XrrReader` handlers) come from a rough awk over function bodies (`handler_guards.awk`, kept outside the repository), not a parser. The static count is a regex and may include a few function-local statics.
- Whether the two `tl_in_remote_apply` readers can run off the main thread on the MT line.
- Whether the Lua-side gates (`save_var` wrapper) are reachable past local captures in GAMMA mods (Arch §8 Q7 states this as accepted).
