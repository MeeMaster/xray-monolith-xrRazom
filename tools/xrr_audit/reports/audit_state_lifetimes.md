# xrRazom module state: intended lifetimes vs today's resets

This is a read-only audit of `src/xrGame/xrRazom/` on `develop-mt` at HEAD `bee90da32`, with a clean tree. Nothing was built, edited or committed.

It sizes one proposal: each static declares its lifetime (process / session / world entry / level / level objects), and the end of that lifetime resets it to a default-constructed value. The audit classifies the real state and lists what such a reset could not express.

The scripts named below are kept outside the repository, in a folder called "the scratchpad" below; the tables they wrote are in `tools/xrr_audit/state/`.

| File | What it is |
|---|---|
| `life_class.txt` | The hand classification: one row per static (class, role, note) |
| `life_build.py` | Joins the classification with a computed reset-today column; writes `life_statics.tsv` and `life_statics.json`; computes the mismatch list |
| `life_totals.py` | Every count in item 1 |
| `life_funcs.py` | The item 2 table and its totals (rendered to `life_funcs_table.md`) |
| `life_item6.py` | The item 6 numbers (writes `life_item6.tsv`) |
| `life_statics.tsv` | **The full per-static table**, at `tools/xrr_audit/state/life_statics.tsv`. Columns: file, line, name, type bucket, class, role, reset today, reset by, partial, mismatch, note |
| `life_containers.py` | The node-based vs vector-like split in item 5 |

Run order: `py life_build.py && py life_totals.py && py life_funcs.py && py life_item6.py`.

## 0. Corrections to the previous audit's data

These correct `static_seams.tsv`, `scan.json` and `audit_lifecycle_matrix.md`.

1. **The `seams` column of `static_seams.tsv` is not usable as "reset today".** `reach.py` resolves callees by their last identifier, so generic names collide. I rebuilt the column.

   False positives:
   - `nethealth` `s_conns` and every `XrrSquadSync` static show `ALD,HLC,HSL,L1,LL,SE`. Both `clear()` functions run at SE only.
   - `s_rel_now` / `s_rel_prev` show eight seams, but only `rel_roll` writes them.

   False negatives:
   - The `pda_role`, `pda_stash` and `pda_sterrain` statics show `-`, although `detail::*_clear` runs at SE (`on_session_end`) and HSL (`on_world_reload`).
   - `s_host_leases` shows `-`, although `host_free_all_leases` runs at SE and `host_free_lease` at DISC.
   - The phys and corpse `s_tick_*` statics lack SE and L1, although `xrr_physics_sync_reset` and `xrr_corpse_sync_reset` reach the broadcasters' `reset()`.
   - Every ASP reset (wounded) is missing, because `reach.py` has no ASP seam.

   **How the column is computed now** (`life_build.py`):
   - (a) For each static, find every function in its own file whose body resets it: `=`, `.clear(`, `.swap(`, `.reset(`, `.destroy(`, `xr_delete(`.
   - (b) Intersect those functions with a hand-built map from each seam to the functions it runs, callees included. The map comes from the bodies read for this audit: the SE, L1, L2, GL, HLC, HSL, LL, ALD, DISC, ASP and SHUT entry points.
   - (c) A `MANUAL` table in the script adds 11 resets the body scan cannot see: erase-by-key at DISC, member resets through an accessor (`xrr_world_entry().reset_for_level()`), and the partial L1 erase of `s_tags`. 4 more `MANUAL` entries are empty sets that only mark self-maintained statics.
2. **Two seams are added**:
   - `RB` is the peer's rows-cut begin. `worldrows` `peer_begin` calls `xrr::worldseed::peer_drop_pending`, and `xrr_peer_build_rows` rebuilds `s_row_owned`. This is a reset at the *start* of a world entry.
   - `SE(lua)` is a reset that reaches SE only through `OnSessionEnd` → `xrr_session_cleanup` → `SetGameLoaded(false)`.
3. **Multi-declarator lines are counted once by the scanner.** Name counts are higher than row counts:
   - namespace scope: 399 rows, 403 names (`s_noop_lines, s_drop_lines`; `s_runs, s_total_us, s_max_us, s_key_max_us`);
   - function-local: 58 rows, 61 names (`s_filtered_all, s_filtered_nonworld`; `ai_total, ai_seen`; `wheels, doors`).

   Every count below is in rows unless it says names.
4. **Hidden function-local statics.** `PROF_EVENT_DYNAMIC` (`xrCore/profiler.h`) declares a function-local `static ::Optick::EventDescription*`, but only in the `ProfiledDX11` configuration. The scanner skips preprocessor lines, so these are not in the 58.
5. **One correction to matrix 3b.7.** The item-facts peer counters `s_link_*` and `s_state_*` are **logged and then zeroed at SE and L1**: `xrr_item_facts_peer_clear` calls `print_link_census` and `print_state_census`. They are not reset "only by their own once-a-second log functions".

## 1. Classification

### 1.1 Rules

Intended lifetime is judged in this order:
1. what the static holds;
2. the comment at its declaration;
3. where it is reset today.

Two facts about the engine decide the borderline cases:

- **A host's world outlives a level change, but not a save load.** `xrr_level_on_host_save_load` says: "Spots, queued creation rows, squad rows and the se_object send state outlive a transition but not a save load: they are keyed on the discarded world's ids and timeline." So host **W** means "until the next HSL or SE". An L1 reset of a host W static is an extra reset.
- **ALD fires at a host level change too, so the id *generator* does not live as long as the id *namespace*.** `CALifeUpdateManager::change_level` (`xrGame/alife_update_manager.cpp`) does `save(autoave_name)` and rewrites `m_server_command_line` to that save, so the next server start reloads it. `CALifeUpdateManager::load` then calls `xrr_on_alife_load`, and `CALifeStorageManager::load` calls `xrr_on_alife_ids_restored` (`alife_storage_manager.cpp`).
  - The xrRazom comments agree. `xrr_on_alife_ids_restored` says "The marks belong to the replaced generator, and a keep-live transition carries PeerDb across it". `consume_peerdb_keep_live` "Skips the next alife load's PeerDb sidecar reload after a transition with peers".
  - The ids survive HLC, because the reload is of the save just written, but the generator instance does not. State reset at ALD therefore follows a sixth lifetime, "one generator instance": `s_host_actor_wire_id` ("A bare reservation of the replaced generator"), the PeerDb gear marks (`xrr_forget_gear_reservations`), the host lease re-reserve, and the peer lease pool ("reservations die with the world's id generator").
  - `match()` accepts ALD as a host world end, so these statics pass as W. They also reset at HLC.
- **Session and level do not nest.**
  - `end_session` runs neither L1 nor L2.
  - On the host the level continues in solo after SE (`xrr_vehicle_sync_reset`: "A solo game may go on with these cars").
  - On a peer, SE comes either after L1 (`handle_session_reset` runs `reset_level_state` and then `request_session_reset`) or alone (`take_session_lost`), with L2 following when the peer quits to the menu.

  So state that dies with the level must be reset at both L1 and SE. That is why 14 functions appear in both `clear_level_sync_state` and `reset_session_modules`. A single declared lifetime "level" cannot say "level or session, whichever ends first".

Match rules, as coded in `life_build.py` `match()`. Before an extra is counted, seams that run in the other role are dropped: HLC and HSL are host only, LL and RB peer only.

| Class | Must be reset at | Counted as extra |
|---|---|---|
| S | SE | L1, L2, HLC, HSL, LL, RB |
| W host | SE and (HSL or ALD) | L1, HLC |
| W peer | SE and (LL, LL(GL), ALD or RB) | – |
| L | L1 (or every one of HLC, HSL and LL that its role runs) and SE | – |
| O | L2 | L1 |

### 1.2 Totals per class

Command: `py life_totals.py`.

**How roles were judged.** Roles come from three sources: declaration comments, the tick guards quoted in the prior audit (1.2, 3c), and the reset and handler bodies read here. No pass checked every writer of every static. The 23 rows marked `*` in the TSV have weaker evidence still: they are inferred from what the module does. Role matters to the mismatch list, because `match()` drops the other role's seams before it counts extras.

| Class | Rows | Names |
|---|---|---|
| P process | 124 | 125 |
| S session | 42 | 42 |
| W world entry | 47 | 50 |
| L level, phase 1 | 53 | 53 |
| O level objects, phase 2 | 18 | 18 |
| R per-peer rows | 8 | 8 |
| A actor spawn | 20 | 20 |
| F frame / TTL | 59 | 59 |
| X scope flag | 25 | 25 |
| ? undecided | 3 | 3 |
| **Total** | **399** | **403** |

The three "?" rows:
- `s_origin_scripts` and `s_origin_functions` (`net/xrr_rpc_world.cpp`) live as long as the Lua VM. `xrr_news_origins_clear` runs from `xrr_script_register`, and the VM is none of the five lifetimes.
- `s_saved_seat` (`sync/xrr_vehicle_sync.cpp`) lives from one save to the next load: "Outlives the transition's own reset: the reattach that reads it comes after".

### 1.3 Class × role

| Role | P | S | W | L | O | R | A | F | X | ? | Total |
|---|---|---|---|---|---|---|---|---|---|---|---|
| host | 18 | 8 | 15 | 13 | 4 | 5 | 0 | 25 | 3 | 0 | 91 |
| peer | 27 | 18 | 32 | 25 | 11 | 0 | 0 | 9 | 8 | 0 | 130 |
| both | 25 | 16 | 0 | 15 | 3 | 3 | 20 | 25 | 14 | 1 | 122 |
| none (role-less) | 54 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 2 | 56 |

### 1.4 Per folder

| Folder | P | S | W | L | O | R | A | F | X | ? | Total |
|---|---|---|---|---|---|---|---|---|---|---|---|
| ai | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 3 | 0 | 0 | 3 |
| core | 10 | 0 | 8 | 0 | 0 | 2 | 0 | 1 | 0 | 0 | 21 |
| mirror | 3 | 1 | 0 | 0 | 5 | 0 | 0 | 1 | 2 | 0 | 12 |
| net | 31 | 7 | 0 | 1 | 4 | 2 | 0 | 6 | 8 | 2 | 61 |
| player | 2 | 1 | 1 | 1 | 0 | 0 | 0 | 0 | 0 | 0 | 5 |
| sync | 74 | 33 | 38 | 51 | 7 | 4 | 20 | 47 | 15 | 1 | 290 |
| ui | 4 | 0 | 0 | 0 | 2 | 0 | 0 | 1 | 0 | 0 | 7 |

### 1.5 Top 30 files

79 files hold at least one static.

| File | P | S | W | L | O | R | A | F | X | ? | Total |
|---|---|---|---|---|---|---|---|---|---|---|---|
| `sync/xrr_wounded.cpp` | 1 | 5 | 0 | 0 | 0 | 0 | 11 | 5 | 0 | 0 | 22 |
| `sync/xrr_item_facts_peer.cpp` | 15 | 0 | 0 | 4 | 0 | 0 | 0 | 0 | 0 | 0 | 19 |
| `sync/xrr_possession.cpp` | 12 | 0 | 0 | 1 | 4 | 0 | 0 | 1 | 1 | 0 | 19 |
| `sync/xrr_peer_mdata.cpp` | 2 | 1 | 8 | 0 | 0 | 0 | 0 | 4 | 0 | 0 | 15 |
| `core/xrr_id_space.cpp` | 1 | 0 | 8 | 0 | 0 | 2 | 0 | 1 | 0 | 0 | 12 |
| `sync/xrr_squad_sync.cpp` | 0 | 2 | 3 | 0 | 0 | 1 | 0 | 6 | 0 | 0 | 12 |
| `sync/xrr_news_i18n.cpp` | 11 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 11 |
| `sync/xrr_wounded_view.cpp` | 2 | 0 | 0 | 0 | 0 | 0 | 9 | 0 | 0 | 0 | 11 |
| `sync/xrr_item_facts_host.cpp` | 6 | 0 | 0 | 3 | 0 | 0 | 0 | 1 | 0 | 0 | 10 |
| `sync/xrr_npc_lock.cpp` | 0 | 0 | 0 | 9 | 0 | 1 | 0 | 0 | 0 | 0 | 10 |
| `sync/xrr_vehicle_sync.cpp` | 1 | 0 | 0 | 3 | 0 | 1 | 0 | 4 | 0 | 1 | 10 |
| `mirror/xrr_mirror_registry.cpp` | 2 | 1 | 0 | 0 | 2 | 0 | 0 | 1 | 2 | 0 | 8 |
| `net/xrr_rpc_monster_ability.cpp` | 4 | 0 | 0 | 0 | 4 | 0 | 0 | 0 | 0 | 0 | 8 |
| `sync/xrr_artifact_sync.cpp` | 4 | 0 | 0 | 3 | 0 | 0 | 0 | 1 | 0 | 0 | 8 |
| `sync/xrr_map_mark_sync.cpp` | 0 | 4 | 0 | 0 | 0 | 1 | 0 | 3 | 0 | 0 | 8 |
| `core/xrr_settings.cpp` | 7 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 7 |
| `net/xrr_net_rpc.cpp` | 5 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 2 | 0 | 7 |
| `sync/xrr_peer_pstor.cpp` | 0 | 0 | 6 | 0 | 0 | 0 | 0 | 1 | 0 | 0 | 7 |
| `sync/xrr_squad_rows.cpp` | 1 | 0 | 6 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 7 |
| `sync/xrr_world_rows.cpp` | 2 | 0 | 3 | 0 | 0 | 0 | 0 | 0 | 2 | 0 | 7 |
| `net/xrr_net_manager.cpp` | 1 | 2 | 0 | 0 | 0 | 0 | 0 | 2 | 1 | 0 | 6 |
| `net/xrr_net_script.cpp` | 6 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 6 |
| `net/xrr_rpc_world.cpp` | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 2 | 2 | 2 | 6 |
| `sync/xrr_chat.cpp` | 4 | 2 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 6 |
| `sync/xrr_container_sync.cpp` | 0 | 0 | 0 | 6 | 0 | 0 | 0 | 0 | 0 | 0 | 6 |
| `sync/xrr_heli_sync.cpp` | 0 | 0 | 0 | 5 | 0 | 0 | 0 | 1 | 0 | 0 | 6 |
| `sync/xrr_trade_sync.cpp` | 0 | 0 | 0 | 5 | 0 | 0 | 0 | 1 | 0 | 0 | 6 |
| `sync/xrr_world_mdata.cpp` | 0 | 5 | 0 | 0 | 0 | 0 | 0 | 1 | 0 | 0 | 6 |
| `sync/xrr_world_seed.cpp` | 0 | 0 | 5 | 0 | 0 | 0 | 0 | 1 | 0 | 0 | 6 |
| `net/xrr_net_health.cpp` | 2 | 0 | 0 | 0 | 0 | 1 | 0 | 2 | 0 | 0 | 5 |

### 1.6 Function-local statics (58 rows, 61 names; `locals.txt`)

Roles: the 12 `net/xrr_net_script.cpp` buffers, the handshake caches and the config caches are role-less. `s_wait_since` (`xrr_peer_online_waits` returns at once unless `xrr_is_peer_session()`) is peer. `s_last_recover_ms` and `s_suppressed` (`xrr_handle_inv_item_op`, a handler of peer inventory ops) are host (inferred). The rest are both.

| Class | Rows | Members |
|---|---|---|
| P | 33 (35 names) | log budgets and throttles (`s_last_ms` ×3, `s_release_lines`, `s_dup_lines`, `s_noop_lines`/`s_inflight_lines`/`s_dest_inflight_lines`, `s_last_error_log_ms`, `s_last_press`, `s_next_tg`, `s_logged_steps`, two `ReleaseLogBudget s_budget`); the handshake caches (`xrr_rewrite_files_manifest`, `xrr_local_config_fingerprint`, `xrr_local_config_manifest`, `xrr_local_spawn_fingerprint`: 8 rows, warmed on the main thread by `xrr_handshake_log_identity` from `xrr_net_init`); config caches (`extras`, `section_traits` `s_traits`, `gw_limits`, `phase_name` `names[]`); diagnostics never reset (`dispatch_pending` `s_filtered_*`, `tally[256]`, `last_ps`, `ai_total`/`ai_seen`; `xrr_infoportion_diag_event` `s_records`; `xrr_debug_log_npc_attitude` `s_last`) |
| F | 22 (23 names) | 12 Lua return buffers in `net/xrr_net_script.cpp`; `XrrMcmSync::overlay_string` `out`; scratch (`ready_conns` `conns`, `update_markers` ×3, `diff_and_broadcast` `seen`, `host_scan` `cur`, `render` `af_cand`, `xrr_handle_vehicle_damage` `wheels, doors`); `xrr_peer_online_waits` `s_wait_since` (self-expiring at 2 × 5 s, never cleared, written on GameThread) |
| L | 1 | `xrr_host_clock()` `s_clock` (`net/xrr_host_clock.cpp`). `XrrPhysBroadcast::reset` and `XrrCorpseBroadcast::reset` both reset it; the vehicle module reads it and resets nothing |
| R | 2 | `xrr_handle_inv_item_op` `s_last_recover_ms` and `s_suppressed` (`net/xrr_rpc_player_sync.cpp`), keyed by `HSteamNetConnection`. They gate behaviour and are never reset, at DISC or SE |

### 1.7 Mismatch list: S, W, L and O statics whose current seams do not match their class

Output of `life_build.py`, filtered with `awk -F'\t' 'NR>1 && $10!="" && $5~/^[SWLO]$/' life_statics.tsv`. The script flags **23 rows**. Row 19 (`s_tags`) is added by hand: the script stops flagging it once the `MANUAL` table credits its partial L1 erase. The "Status" column comes from reading each case.

| # | Static (file) | Class / role | Reset today | Mismatch | Status |
|---|---|---|---|---|---|
| 1 | `s_pending_parts_resync` (`net/xrr_item_intent_send.cpp`) | L / both* | none | not in L1, missing SE | **Defect, certain.** Its in-tick SE clear is unreachable (prior audit 3b.1) |
| 2 | `s_window_creates` (`sync/xrr_container_intent.cpp`) | L / peer | none | not in L1, missing SE | Self-draining (`until_frame = dwFrame + 120`), but only on live frames |
| 3 | `s_pending_take_batches` (same file) | L / peer | none | not in L1, missing SE | Self-clears in its tick when the guard fails; live frames only |
| 4 | `s_disguise_mem` (`sync/xrr_disguise_sync.cpp`) | L / host | none | not in L1, missing SE | Cleared only by the host tick with no peers; holds proxy ids |
| 5 | `s_rel_sync_slots` (`sync/xrr_relation_sync.cpp`) | L / host | none | not in L1, missing SE | Idle slots are erased in the tick only ("released proxy ids must not pile up") |
| 6 | `g_peer_disguise_suspicion` (`sync/xrr_disguise_sync.cpp`) | S / peer | none | missing SE | **Defect, certain** (prior audit 3b.3) |
| 7 | `s_xrr_always_active_prev` (`net/xrr_net_manager.cpp`) | S / both | none | missing SE | Guarded: read only while `s_xrr_always_active_forced`, which SE clears |
| 8 | `s_sent` (`sync/xrr_map_mark_sync.cpp`) | S / both | none | missing SE | Guarded by `s_sent_valid` |
| 9 | `s_request_medkit` (`sync/xrr_wounded.cpp`) | S / both | none | missing SE | Guarded by `s_request_pending` |
| 10 | `s_request_deadline_ms` (same file) | S / both | none | missing SE | Guarded by `s_request_pending` |
| 11 | `s_sent_valid` (`sync/xrr_map_mark_sync.cpp`) | S / both | SE, L1 | extra L1 | Deliberate: `xrr_map_focus_on_world_entry` forces a resend on the new level |
| 12 | `s_world_entry` (`net/xrr_rpc_join.cpp`) | S / peer | SE, L1 (`reset_for_level`) | extra L1/LL | Mixed-lifetime object: session members plus 3 level members (`m_pending_world_sync`, `m_join_bulk_received`, `m_join_complete`) |
| 13 | `s_host_transition` (`net/xrr_net_level_change.cpp`) | S / host | SE, L1, DISC | extra L1/HLC/HSL | Mixed-lifetime object: `reset_for_level` clears `m_deferred_client_ready` and `m_notice_sent`; DISC drops per-conn and per-netid entries |
| 14 | `s_pool_world_gen` (`core/xrr_id_space.cpp`) | W / peer | none | missing SE, missing LL | Generation stamp, meaningful only while `s_peer_pool` is non-empty; a stale value is harmless by design |
| 15 | `s_peer_lease_stash` (same file) | W / peer | SE | missing LL | **Deliberate crossing:** "the stash belongs to the next one" |
| 16 | `s_host` (`sync/xrr_squad_sync.cpp`) | W / host | SE | missing HSL | Suspected: squad ids are keyed on the discarded world after a save load, and `XrrSquadSync` is not in `xrr_level_on_host_save_load` |
| 17 | `s_removed` (same file) | W / host | SE | missing HSL | as 16 |
| 18 | `s_tick` (same file) | W / host | SE | missing HSL | as 16 |
| 19 | `s_tags` (`sync/xrr_tag_sync.cpp`) (added by hand) | L / both | SE; L1 partial | partial L1 | Deliberate: only kind-1 (object) tags are erased at L1; point pings survive to SE |
| 20 | `s_guns` (`sync/xrr_mounted_gun_sync.cpp`) | O / both | none | missing L2 | Self-maintained: pushed and erased by the guns' own spawn and destroy hooks |
| 21 | `s_pending_avatar_drops` (`sync/xrr_possession.cpp`) | O / host* | SE | missing L2 | Self-draining with a frame deadline (`AVATAR_DROP_WAIT_FRAMES`); live frames only |
| 22 | `s_peer_grabs` (`sync/xrr_telekinesis_sync.cpp`) | O / peer | SE, L1, L2 | extra L1 | `xrr_physics_sync_reset` → `xrr_tele_reset` stops the effects at L1, while the mirrors are still alive |
| 23 | `s_head_bone_cache` (`ui/xrr_nameplates.cpp`) | O / both | SE | missing L2 | Suspected: an object-id → bone cache that survives level changes, so a recycled id reads another visual's bone |
| 24 | `s_head_bone_cache` (`ui/xrr_tag_render.cpp`) | O / both | SE, L1 | missing L2, extra L1 | Suspected: cleared at L1 (`xrr_tag_render_destroy`), and the render can refill it between L1 and L2 |

Not in the list, but borderline under these rules:

- **`s_player_sync` (L).** It is reset at SE, GL(false), HLC and HSL, never in `reset_level_state`. On a peer, LL reaches it only on the two `handle_load_level` branches that call `set_game_loaded(false)`.
- **The 12 PDA statics.** The host-side ones are W, reset at SE and HSL. The peer-side ones (`s_tracked`, `s_pending`, `s_pending_removal`, `s_parked_adds`) are S and survive LL on purpose; `invalidate_stale_stash_anchors` prunes them partially.
- **`s_last_advance` (R, `net/xrr_time_authority.cpp`).** Keyed by sender conn, cleared at SE, with no DISC prune.
- **`s_thd_overridden` (A, `sync/xrr_wounded.cpp`).** It is not reset at ASP, unlike its siblings; only the condition update writes it.

## 2. Reset and clear functions at the seams

There are 93 rows in `life_funcs.py`. That is more than the previous audit's "about 62", because the table also lists the non-reset steps that run at the seams (flushes, sends, the Lua call, the `set_game_loaded(true)` steps, the DISC body), and each needs a letter.

Totals (`py life_funcs.py`):

| | Rows |
|---|---|
| **C-only** | **48** |
| Mixed (some E, D or K) | **45** |
| carrying E | 32 |
| carrying D | 19 |
| carrying K | 18 |

A "(+log)" note marks a diagnostic `Msg` that is not counted as E. Census dump-then-zero logs are counted as E.

| Function | File | Seams | Class | Evidence |
|---|---|---|---|---|
| `xrr_peer_pstor_flush` | `sync/xrr_peer_pstor.cpp` | SE,LL | E | report(): Lua pstor diff + PEER_PSTOR send; reads m_is_host (must precede reset_session_flags) |
| `xrr_peer_mdata_send(final)` | `sync/xrr_peer_mdata.cpp` | SE,LL | E | Lua xrr_peer_mdata_prime + sweep/send |
| `xrr_peer_reports_final_flush` | `sync/xrr_peer_report.cpp` | SE | ED | Lua collectors + sends; caller gates on !m_is_host, g_pGameLevel->bReady, Actor() |
| `xrr_proxy_drop_host_actor_wire_id` | `player/xrr_peer_proxy.cpp` | SE,ALD | C | zeroes s_host_actor_wire_id (+log) |
| `xrr_dump_possession_telemetry` | `sync/xrr_possession.cpp` | SE | E | logs the counters, then zeroes them (dump-then-zero) |
| `SESSION_RESET broadcast + ClearRichPresence` | `net/xrr_net_manager.cpp` | SE | ED | send to m_players.peers() (reads m_is_host, players before reset_owned_subsystems) |
| `Lua OnSessionEnd -> xrr_session_cleanup` | `xrr_core.script / xrr_net_client.script` | SE | ED | "Before the teardown, while alife and level objects are still valid"; nests set_game_loaded(false) and ~20 xrr_register_cleanup closures |
| `XrrMcmSync::reset` | `sync/xrr_mcm_sync.cpp` | SE | CK | clears maps; called on a peer only (host map is its own config) |
| `xrr_time_authority_reset` | `net/xrr_time_authority.cpp` | SE | C | 4 assignments |
| `XrrLink::close_session` | `net/xrr_link.cpp` | SE | E | CloseConnection / listen socket / DestroyPollGroup |
| `xrr_clear_monster_ability_state` | `mirror/xrr_mirror_apply.cpp` | SE,L2 | C | 2 clears + s_bulk_tl = {} |
| `xrr_restore_always_active` | `net/xrr_net_manager.cpp` | SE | E | psDeviceFlags2.set(rsAlwaysActive, prev): restores a console var |
| `XrrPendingJoin::clear` | `net/xrr_pending_join.h` | SE,GL | C | field zeroing |
| `XrrNetManager::shroud_release` | `net/xrr_net_manager.cpp` | SE | E | master volume, g_bDisableAllInput=false, AF_GODMODE_RT |
| `XrrWorldEntry::reset (xrr_world_entry_reset)` | `net/xrr_rpc_join.cpp` | SE | K | keeps m_coop_boot_latch (cleared only if m_pending_auto_rejoin), m_host_auto_attempted, m_shroud_on; leaves m_pending_clock_tf / m_pending_clock_recv_ms |
| `m_pending_join_notices.clear / XrrPendingRestore::clear` | `net/xrr_net_manager.cpp, player/xrr_pending_restore.cpp` | SE,L1 | C | field zeroing |
| `xrr_clear_synced_containers` | `sync/xrr_container_sync.cpp` | SE,L1 | C | 5 clears + 1 assign |
| `xrr_clear_pending_npc_lock` | `sync/xrr_npc_lock.cpp` | SE,L1 | C | 3 assigns |
| `xrr_item_facts_clear(reason)` | `sync/xrr_item_facts.cpp` | SE,L1 | E | host_clear + peer_clear + intent_clear_all_inflight; the census logs (reset_creation_diag, print_link_census, print_state_census) dump then zero |
| `xrr_item_mdata_hold_reset` | `sync/xrr_item_se_data.cpp` | SE,L1 | C | 1 assign |
| `xrr_world_objects_clear` | `sync/xrr_world_objects.cpp` | SE,L1 | C | 1 clear |
| `xrr_artifact_sync_clear` | `sync/xrr_artifact_sync.cpp` | SE,L1 | E | clears + xrr_artifact_release_sound (ref_sound::destroy) |
| `xrr_npc_lock_clear` | `sync/xrr_npc_lock.cpp` | SE,L1 | C | 4 clears + 6 assigns |
| `XrrNpcInfoSync::reset` | `sync/xrr_npc_info_sync.cpp` | SE | C | 2 clears |
| `xrr_trade_sync_clear` | `sync/xrr_trade_sync.cpp` | SE,L1 | C | 4 assigns + 1 clear |
| `xrr_destroyed_clear` | `sync/xrr_destroyable_sync.cpp` | SE,L1 | C | 2 clears |
| `xrr::idspace::host_free_all_leases` | `core/xrr_id_space.cpp` | SE | ED | host_free_lease: srv->FreeID into the engine generator; needs xrr_server() alive |
| `xrr_drop_all_gear_reservations` | `sync/xrr_possession.cpp` | SE | ED | Level().Server->FreeID; iterates mgr->peer_db() (kept across SE by design) |
| `xrr_possession_clear_pending` | `sync/xrr_possession.cpp` | SE | C | 4 clears |
| `xrr::idspace::peer_clear_lease_pool` | `core/xrr_id_space.cpp` | SE,GL(peer),LL(GL) | ED | FreeID into xrr_server() only when s_pool_world_gen == s_world_gen; logs; already run once by the nested GL(false) |
| `xrr::idspace::peer_drop_stashed_lease` | `core/xrr_id_space.cpp` | SE | C | 1 clear (+log) |
| `xrr::idspace::peer_reset_world_ids_latch` | `core/xrr_id_space.cpp` | SE,LL | C | 2 assigns |
| `xrr::worldseed::peer_drop_pending` | `sync/xrr_world_seed.cpp` | SE,RB,boot abort | C | clears + creationrows::peer_drop_pending (+logs) |
| `xrr_world_seed_clear` | `sync/xrr_world_seed.cpp` | SE,HSL | C | creation_rows_clear + squadrows::clear (3 sets under s_lock) + 2 clears |
| `xrr::worldrows::peer_reset(why)` | `sync/xrr_world_rows.cpp` | SE,LL,boot abort | C | s_peer = PeerRows{} + 1 clear (+log) |
| `xrr_world_rows_clear` | `sync/xrr_world_rows.cpp` | SE | C | s_cut = Cut{} + 2 clears |
| `xrr_physics_sync_reset` | `sync/xrr_physics_sync.cpp` | SE,L1 | ED | phys_broadcast().reset() (resets the shared XrrHostClock) + xrr_tele_reset -> peer_stop_effects StopParticles on live objects |
| `xrr_corpse_sync_reset` | `sync/xrr_corpse_sync.cpp` | SE,L1 | CD | corpse_broadcast().reset(), which resets the XrrHostClock the phys and vehicle modules also read |
| `xrr_heli_sync_reset` | `sync/xrr_heli_sync.cpp` | SE,L1 | C | 3 clears + 3 assigns |
| `xrr_mounted_gun_sync_reset` | `sync/xrr_mounted_gun_sync.cpp` | SE,L1 | ED | car->Action(eWpnActivate,0), cease_fire on each entry: needs the CCar objects alive (before L2) |
| `xrr_vehicle_sync_reset` | `sync/xrr_vehicle_sync.cpp` | SE,L1 | EDK | release(car) on kinematic cars via Level().Objects; keeps spawned rows re-defaulted ("A solo game may go on with these cars") |
| `XrrPdaSync::on_session_end` | `sync/xrr_pda_sync.cpp` | SE | C | role_clear + stash_clear + sterrain_clear (+log); map spots are not removed |
| `XrrSquadSync::clear` | `sync/xrr_squad_sync.cpp` | SE | ED | hide_spot (RemoveMapLocation), release_beacon (xrr_release_entity on alife); needs g_pGameLevel, ai().alife |
| `xrr_nameplates_reset` | `ui/xrr_nameplates.cpp` | SE | C | 1 clear |
| `xrr_tags_clear` | `sync/xrr_tag_sync.cpp` | SE | E | remove_map_spot per tag, publish_arrows (sticky_pointers::publish), xrr_tag_render_destroy (xr_delete UI icons) |
| `xrr_chat_clear` | `sync/xrr_chat.cpp` | SE | C | 1 clear + 1 assign |
| `xrr_player_roster_reset` | `player/xrr_player_roster.cpp` | SE | C | 1 clear |
| `xrr_map_focus_reset` | `sync/xrr_map_mark_sync.cpp` | SE | E | RemovePointLocation per shown owner; sticky_pointers::publish |
| `xrr_peer_pstor_reset` | `sync/xrr_peer_pstor.cpp` | SE | C | assigns/clears + xrr_peer_mdata_reset (disarm + s_cache.clear) |
| `xrr_world_mdata_reset` | `sync/xrr_world_mdata.cpp` | SE | C | 6 assigns/clears |
| `xrr_host_transition_reset` | `net/xrr_net_level_change.cpp` | SE | C | XrrHostTransition::reset: 5 assigns + 3 clears |
| `xrr_wounded_session_reset` | `sync/xrr_wounded.cpp` | SE | ED | end_hold (detach prop, view stop), exit_wounded (cam_Set, SetWeaponHideState, Lua notify). Its send_edge needs is_session_active() = m_is_host \|\| m_link.is_peer_connected(); m_is_host is already false, and is_peer_connected() after close_session is inferred false, so the send is skipped (inferred) |
| `xrr_wounded_render_destroy` | `ui/xrr_wounded_render.cpp` | SE | E | xr_delete(ui_shader) |
| `XrrPlayerManager::reset` | `player/xrr_player_manager.cpp` | SE | C | 5 clears; must run after reset_session_modules ("several of those read the maps cleared here") |
| `XrrPlayerDummyRegistry::clear` | `player/xrr_player_dummy_registry.cpp` | SE,L2 | C | 6 clears |
| `XrrLink::clear_handoff` | `net/xrr_link.cpp` | SE | C | clears under m_handoff_mutex + atomic stores; writes m_pending_close_reason outside the lock |
| `OnlineBulkAccumulator::reset` | `sync/xrr_online_bulk.cpp` | SE,L1 | C | 4 assigns |
| `XrrRpcDispatcher::flush` | `net/xrr_net_rpc.cpp` | SE | C | 2 clears + 1 assign under m_mutex |
| `xrr::nethealth::clear` | `net/xrr_net_health.cpp` | SE | C | 1 clear + 2 assigns |
| `xrr_peer_report_session_reset` | `sync/xrr_peer_report.cpp` | SE | C | s_pr = {} + 1 clear |
| `xrr_item_sent_caps_clear` | `net/xrr_item_intent_send.cpp` | SE | C | 2 clears |
| `xrr_teleport_sync_reset` | `sync/xrr_teleport_sync.cpp` | SE | C | s_dedup = {} |
| `xrr_player_sync_reset` | `player/xrr_player_sync.cpp` | SE,GL,HLC,HSL | C | s_player_sync = {} (+log) |
| `MirrorRegistry::begin_level_teardown` | `mirror/xrr_mirror_registry.cpp` | L1,L2 | CK | 7 clears; leaves the peer-world flag and m_last_flags/torches/goodwill for L2 ("No NPC release") |
| `XrrPlayerDummyRegistry::drop_deferred_equipped` | `player/xrr_player_dummy_registry.h` | L1 | C | 1 clear |
| `xrr_tags_on_level_change` | `sync/xrr_tag_sync.cpp` | L1 | EK | erase_tag (remove_map_spot) for kind-1 tags only; others kept; xrr_tag_render_destroy |
| `xrr_map_focus_on_world_entry` | `sync/xrr_map_mark_sync.cpp` | L1 | CK | s_sent_valid=false always; s_focus.clear() on a peer only |
| `XrrWorldEntry::reset_for_level` | `net/xrr_world_entry.h` | L1 | CK | 3 assigns; "Leaves the LOAD_LEVEL backlog and actor-state hold alone" |
| `XrrHostTransition::reset_for_level` | `net/xrr_net_level_change.cpp` | L1 | CK | 1 clear + 1 assign; the rest of the object is kept |
| `MirrorRegistry::clear` | `mirror/xrr_mirror_registry.cpp` | L2 | C | begin_level_teardown again + clears + xrr_clear_monster_ability_state |
| `xrr_peer_world_end` | `mirror/xrr_mirror_registry.cpp` | L2 | C | 1 assign + 1 clear |
| `sync_lua_session_flags(true)` | `net/xrr_net_manager.cpp` | L2,GL,SE | ED | pushes Lua globals; "Forced: a save load's proxies re-register at the old count" |
| `XrrZoneStateSync::reset` | `sync/xrr_zone_state_sync.cpp` | L2 | C | 1 clear |
| `xrr_possession_drop_level_pending` | `sync/xrr_possession.cpp` | L2 | C | 3 clears |
| `xrr_cleanup_monster_ability_effects` | `net/xrr_rpc_monster_ability.cpp` | L2 | ED | cleanup_psy_hit/vampire: stop sounds, then `if (!Actor()) return;` before HUD().SetRenderable, RemoveCamEffector, u_EventSend. Whether Actor() is already null at L2 was not checked; "Drop, never Destroy" particles; xrr_tele_cleanup_peer_effects |
| `XrrAiBroadcast::reset` | `ai/xrr_ai_broadcast.cpp` | GL,HLC,HSL,SE(lua) | C | member + 3 static clears; no direct SE call |
| `XrrPhysBroadcast::reset / XrrCorpseBroadcast::reset (direct)` | `sync/xrr_physics_sync.cpp, sync/xrr_corpse_sync.cpp` | GL,HLC,HSL | CD | same as the *_sync_reset wrappers minus xrr_tele_reset; each resets the shared XrrHostClock |
| `set_game_loaded(true) steps` | `net/xrr_net_manager.cpp` | GL(true) | EK | m_live_sent=false (start-of-lifetime reset), peer_apply_stashed_lease, clear_boot_in_flight, held actor-state replay through dispatch_one, purge_type(PEER_LEVEL_REQUEST) |
| `xrr_clear_host_menu_block` | `net/xrr_net_manager.cpp` | CGamePersistent::game_loaded | C | 1 assign; runs from the engine, not from any xrRazom seam |
| `XrrPdaSync::on_world_reload` | `sync/xrr_pda_sync.cpp` | HSL | C | same three clears as on_session_end (+log) |
| `XrrHostTransition::clear_settle_deadline / clear_save_load_notify` | `net/xrr_host_transition.h` | HSL | C | 1 assign / 1 clear |
| `XrrWorldEntry::drop_held_actor_state` | `net/xrr_rpc_join.cpp` | LL | C | 1 clear (+log) |
| `XrrPdaSync::invalidate_stale_stash_anchors` | `sync/xrr_pda_stash.cpp` | LL | DK | prunes only entries whose anchor is gone from ai().alife(): partial |
| `XrrSquadSync::invalidate_local_anchors` | `sync/xrr_squad_sync.cpp` | LL | K | blanks spot/anchor/beacon per entry, keeps the entries |
| `xrr_msg_queue_drop_preceding` | `net/xrr_net_rpc.cpp` | LL | K | moves a monotonic watermark; never resets it |
| `xrr_peer_pstor_on_level_change` | `sync/xrr_peer_pstor.cpp` | LL | EK | flushes (Lua + send), then mdata on_level_change (send + disarm, which keeps s_cache), then clears |
| `xrr_peer_world_begin` | `mirror/xrr_mirror_registry.cpp` | ALD(peer) | K | sets s_peer_world = true (start-of-lifetime) + squadrows::clear |
| `xrr::idspace::host_reserve_lease_records_after_load` | `core/xrr_id_space.cpp` | ALD(host) | ED | re-reserves lease ids in the rebuilt generator |
| `xrr_forget_gear_reservations` | `sync/xrr_possession.cpp` | ALD | K | clears PeerDb rows' reserved marks only: "id records kept for continuity" |
| `XrrPeerDb::clear / load` | `player/xrr_peer_db.cpp` | ALD | EK | world-load seam only; skipped once after a keep-live transition (consume_peerdb_keep_live); reads the sidecar |
| `drain_pending_disconnects body` | `net/xrr_net_manager.cpp` | DISC | EDK | per-peer erases (host_free_lease FreeID, npc_lock_release_all, vehicle unseat, proxy release + send, focus send, force-unlock sends, Lua OnPlayerDisconnected) with 3 ordering comments; PeerDb row kept (mark_disconnected) |
| `xrr_wounded_on_local_actor_spawn` | `sync/xrr_wounded.cpp` | ASP | EK | forget_hold (view forget: stop hands/sound), sets s_entry_check_pending = TRUE (non-default), Lua notify when it was wounded |
| `xrr_net_global_shutdown` | `net/xrr_net_init.cpp` | SHUT | ED | releases 4 groups of file-static ref_sound before destroySound(), then XrrNetManager::destroy |

The D dependencies the table names, each with the step that must run first:

- `send_final_peer_reports` and `notify_and_close_peer_links` must precede `reset_session_flags`, which clears `m_is_host`.
- `reset_session_modules` must precede `reset_owned_subsystems`, which clears `m_players`, `m_dummies` and `m_rpc` ("several of those read the maps cleared here"). **I did not find which ones.** A grep of the 37 dumped first-level bodies (`life_b1.txt`, `life_b4.txt`) for `get_player_manager`, `dummies()`, `peer_nickname`, `peers()`, `get_my_snetid`, `online_bulk` and `m_rpc` finds no hit. The reader, if any, is deeper in a callee.
- `host_free_all_leases`, `peer_clear_lease_pool`, `xrr_drop_all_gear_reservations` and `host_reserve_lease_records_after_load` need the engine server and generator alive (`xrr_server()`, `Level().Server`). `peer_clear_lease_pool` also compares `s_pool_world_gen` with `s_world_gen`.
- These need level CObjects alive, so before L2: `xrr_mounted_gun_sync_reset`, `xrr_vehicle_sync_reset`, `XrrSquadSync::clear` and `xrr_physics_sync_reset` (`peer_stop_effects`).
- `xrr_cleanup_monster_ability_effects` runs *at* L2 and guards its actor undo on `Actor()`. Whether the actor is already gone there was not checked.
- `xrr_wounded_session_reset` runs after `close_session` and after `m_is_host = false`, so `send_edge` is skipped. This is inferred: `is_peer_connected()` after `close_session` was not read.
- `XrrPhysBroadcast::reset` and `XrrCorpseBroadcast::reset` both reset the shared `XrrHostClock`, which a third module (vehicle) reads.
- `xrr_drop_all_gear_reservations` and `xrr_forget_gear_reservations` read PeerDb, which survives SE deliberately.
- DISC: `drain_pending_disconnects` carries three ordering comments (prior audit 3e).

## 3. Statics that deliberately cross the seam next to them

Found with `Grep -i "(outlive|survive|not cleared|\bkept\b|keeps |never reset|process-wide|process-lifetime|lives with|lives for|\bleaves\b|left to|not reset|holds until|deliberately)"` over `src/xrGame/xrRazom/**/*.{cpp,h}` (200 hits), filtered by reading. Members are included; the scan does not count them.

| # | State (file) | Crosses | What says so |
|---|---|---|---|
| 1 | `XrrWorldEntry::m_coop_boot_latch` (`net/xrr_world_entry.h`) | SE (`reset()`) | "Survives reset() once booted: a session dying mid-boot is what it catches". `reset()` clears it only `if (m_pending_auto_rejoin)` |
| 2 | `XrrWorldEntry::m_host_auto_attempted` | SE | "Re-armed only on a fresh net_Spawn, not reset(): a mid-game disconnect must not re-host" |
| 3 | `XrrWorldEntry::m_shroud_on` | SE (`reset()` keeps it) | `reset()` comment "Kept once booted: … m_shroud_on". `shroud_release` clears it just before, in `reset_session_flags` |
| 4 | `XrrWorldEntry::m_deferred_load_level`, `m_held_actor_state` | L1 | "Cleared in reset(), not reset_for_level(), which runs inside the boot it outlives"; `reset_for_level` "Leaves the LOAD_LEVEL backlog and actor-state hold alone" |
| 5 | `XrrWorldEntry::m_boot_in_flight` | LL, L1 | "spans all three boot shapes"; cleared at GL(true) |
| 6 | `s_peer_world` (`mirror/xrr_mirror_registry.cpp`) | L1 → L2 | `reset_level_state`: "The peer-world flag holds until on_level_objects_removed(): cleared early, it would un-gate live mirrors that nothing drives". Set at ALD |
| 7 | `MirrorRegistry` `m_last_flags`, `m_npc_torches`, `m_actor_goodwill`, `m_script_anims`; every mirror and avatar | SE and L1 → L2 | `reset_session_flags`: "Mirrors and avatars are left to on_level_objects_removed: releasing them here empties m_mirrors a frame before GE_DESTROY lands, un-gating live CObjects (CTD)" |
| 8 | `XrrNetManager::m_live_sent` (`net/xrr_net_manager.cpp`) | reset at the *start* of a lifetime | "m_live_sent re-arms only at the next set_game_loaded(true)" |
| 9 | `s_saved_seat` (`sync/xrr_vehicle_sync.cpp`) | L1 / HSL | "Outlives the transition's own reset: the reattach that reads it comes after" |
| 10 | `m_peer_db` (PeerDb) | SE | `reset_owned_subsystems`: "Not m_peer_db: it lives with the world, and a solo autosave after co-op must still write its sidecar". `XrrPeerDb::clear` is "world-load seam only"; `m_peerdb_keep_live` skips one ALD reload after a transition with peers |
| 11 | `s_drop_all_seq`, `s_drop_nonworld_seq` (`net/xrr_net_rpc.cpp`) | every seam | "Never reset: sequences are monotonic, so a stale watermark only matches messages already gone" |
| 12 | `s_host_menu_block` (`net/xrr_net_manager.cpp`) | HSL, VM reset | 30 s deadline; cleared by `CGamePersistent::game_loaded` "the new Lua VM is live, so a menu opened from here on is safe" |
| 13 | `s_peer_lease_stash` (`core/xrr_id_space.cpp`) | GL(false), LL | "Not cleared by peer_clear_lease_pool: that runs at the unload of the world being left, and the stash belongs to the next one" |
| 14 | peer mdata `s_cache` (`sync/xrr_peer_mdata.cpp`) | LL | `disarm`: "Keeps s_cache: after a level change's flush it is the host's live record, which a cross-level move does not resend" |
| 15 | creation rows `s_pending`, squad rows, world seed `s_se_*`, PDA host spots | HLC (kept), HSL (cleared) | `xrr_level_on_host_save_load`: "outlive a transition but not a save load" |
| 16 | chat `s_lines` (`sync/xrr_chat.cpp`) | L1 | `xrr_chat.h`: "end_session only: unlike tags, chat survives level transitions" |
| 17 | `s_tags` point pings (`sync/xrr_tag_sync.cpp`) | L1 | `xrr_tags_on_level_change` erases kind-1 only |
| 18 | `s_cars` spawned rows (`sync/xrr_vehicle_sync.cpp`) | SE, L1 | "A solo game may go on with these cars: none stays pinned or keeps a replayed engine" |
| 19 | `s_sent_serial` (`sync/xrr_level_music_sync.cpp`) | L1 | "Process-wide like the engine's serial, so a level change needs no reset" |
| 20 | `s_player_sync` (`player/xrr_player_sync.cpp`) | (declared process) | "Lives for the process: the session boundary is xrr_player_sync_reset()" |
| 21 | `XrrNetManager::m_pending_error` | SE, VM restart | "Survives disconnect and the Lua VM restart; the main menu consumes it" |
| 22 | user-scoped state (`g_lan_id`, nickname) | SE | `end_session` header: "Idempotent. Keeps user-scoped state (LAN id, nickname)" |
| 23 | `PeerInfo::ever_ready` (`player/xrr_player_manager.h`) | transitions, save loads | "Once per connection, unlike the ready set: survives transitions and save loads" |
| 24 | world-subscribed set (same header) | `clear_ready` | "Survives clear_ready: a cross-level transition keeps the peer's world" |
| 25 | dummy-registry UI metadata (`player/xrr_player_dummy_registry.h`) | avatar offline | "keyed by netid so it survives the avatar going offline" |
| 26 | `XrrHostTransition` `m_post_transition`, `m_in_flight`, `m_resume_at`, `m_peerdb_keep_live`, redirects, save-load notify | L1 (`reset_for_level` skips them) | they span HLC (`begin`) to GL(true) (`on_level_live`) |
| 27 | `XrrZoneStateSync` `s_pending` | L1 → L2 | "Here, not in clear_level_sync_state, so quit-to-menu and save-load clear it too" |
| 28 | `s_client_create_gate` (`mirror/xrr_mirror_registry.cpp`) | VM restart | "A VM restart doesn't reset this static, so the gate also checks for a live peer session" |
| 29 | time-authority statics | VM | `xrr_engine_bridge.h`: "DLL statics outlive the script VM, so call this at session teardown" |
| 30 | `s_task_ini`, `s_ready`, `s_sections_crc` (`sync/xrr_pstor_essentials.cpp`) | all | "never reset (the task ltx cannot change in-process)" |
| 31 | `s_registered` (`sync/xrr_pda_sync.cpp`) | all | "Process-lifetime: every boot's scripts register the same types again" |
| 32 | `s_world_gen` / `s_pool_world_gen` (`core/xrr_id_space.cpp`) | world swaps | generation stamps; on a mismatch the pool's ids are "forgotten, not freed" |

## 4. Threads

The `GameThread` hook list comes from `docs/engine/threads-timing.md` ("xrRazom: these hooks run off the main thread"). The network-thread list comes from `docs/engine/networking.md` "Network threads". Rows marked "read" were confirmed in the hook bodies; the rest rely on the doc table.

| State | Thread(s) besides main | Lock | Class |
|---|---|---|---|
| `XrrLink` `m_pending_disconnects`, `m_pending_accepts`, the HELLO nickname buffer (`net/xrr_link.cpp`) | poll thread (`poll_loop` → `RunCallbacks` → `on_connection_changed`) | `m_handoff_mutex` | S (`clear_handoff`) |
| `XrrLink` atomics `m_pending_client_connected`, `m_pending_session_lost`, `m_pending_lost_conn`, `m_pending_join_steam64`, `m_pending_hello_conn`, `m_is_lan`, `m_poll_running` | poll thread; transport pump (Steam callbacks) | `std::atomic` | S |
| `XrrLink::m_pending_close_reason[128]` | poll thread writes it before the `m_pending_session_lost` store | none: ordered by the atomic. **`clear_handoff` writes `[0] = 0` on main with no lock** (read) | S |
| `XrrRpcDispatcher` `m_queue`, `m_deferred`, `m_join_flow_pending` | none today ("Both queue ends currently run on the main thread; the mutex is kept for a poll-thread producer") | `m_mutex` | S (`flush`) |
| `XrrSockets::m_connection` (`net/xrr_net_sockets.h`) | poll thread | `std::atomic` | S |
| `g_pump`, `g_pump_running` (`net/xrr_transport.cpp`) | transport pump | atomic; joined before SteamAPI shutdown | P |
| `s_overlay_join` (`net/xrr_link.cpp`) | Steam callback (pump) reads `m_link` | none: "Register/Unregister are the only ordering" | P |
| local `s_last_avail` (`s_on_sdr_status_changed`, `net/xrr_link.cpp`) | GNS/Steam callback thread | none | P |
| handshake function-local caches (`xrr_local_config_fingerprint`, manifests, spawn fingerprint) and `XrrPstorEssentials` statics | poll thread (`xrr_send_hello`) | none: warmed on main at net init (`xrr_handshake_log_identity`, from `xrr_net_init`); the pstor comment says "Not thread-safe: warmed on the main thread at net init" (read) | P |
| `s_rpc_out_stats` (`net/xrr_net_rpc.cpp`) | poll thread (HELLO send), GameThread (sends from a-life hooks) | **none**; written only when `g_xrr_rpc_stats` is on (read) | P |
| `s_journal`, `s_journal_head` (`sync/xrr_news_i18n.cpp`) | any thread calling `CStringTable::translate` → `xrr_note_translation` (`string_table.cpp`), including GameThread Lua | `s_journal_lock` (xrCriticalSection) | P |
| `s_name_map`, `s_name_gen` (same file) | as above | `s_name_lock`. `s_name_gen` is read **unlocked** in `decompile()` ("Read without the lock: decompile() is main-thread only") | P |
| squad rows `s_dirty`, `s_sent_online`, `s_held` (`sync/xrr_squad_rows.cpp`) | GameThread (`xrr_on_alife_squad_changed`, a-life switching) | `s_lock` (`std::mutex`); `xrr::squadrows::clear` takes it (read) | W host |
| squad rows `s_wanted`, `s_owner`, `s_parked` | none (peer, main) | none; cleared outside the lock | W peer |
| creation rows `s_pending` (`sync/xrr_creation_rows.cpp`) | GameThread (`xrr_on_alife_object_added`; `xrr_creation_rows_forget` from `xrr_on_alife_entity_release`) | none: "the main thread and the game thread, which never overlap" | W host |
| item-facts `s_pending_creations` (`sync/xrr_item_facts_host.cpp`) | GameThread / sender's thread (`xrr_on_item_created_in_parent`, `Process_spawn`) (read) | none | L host |
| item-fact state written by local-server event hooks (`xrr_on_world_item_destroy` / `_taken` / `_reject`) | sender's thread | none (doc) | L host |
| `s_task_shadows` (`mirror/xrr_mirror_registry.cpp`) | GameThread (`xrr_task_shadow_forget` from the release hook) (read) | none | O peer |
| `s_peer_world` | GameThread reads it (`xrr_peer_world_live` from `shedule_Update`) | none | O peer |
| id space `s_peer_pool`, `s_peer_pool_granted_total`, `s_peer_refill_in_flight`, `s_peer_refill_asked_frame`, `s_peer_starved_mints` (`core/xrr_id_space.cpp`) | GameThread (`xrr_lease_draw`) (read) | none | W peer |
| local `s_wait_since` (`xrr_peer_online_waits`, `sync/xrr_entity_release.cpp`) | GameThread (a-life switch gate) | none | F |
| `s_host_grabs` (`sync/xrr_telekinesis_sync.cpp`) | GameThread (monster ability and telekinesis sends) | none | L host |
| `XrrAiBroadcast` `queue_edge` buffers and the `phys_broadcast` marks (members) | GameThread | none; drained on main | reset by GL / HLC / HSL |
| `s_cars` (`sync/xrr_vehicle_sync.cpp`) | GameThread physics (`xrr_vehicle_is_kinematic` from `CCar::PhDataUpdate`), read | none | L |
| `ready_conns` local vector (`net/xrr_net_manager.cpp`) | GameThread senders | none: "safe only because the two never send at the same time" | F |
| peer views (manager members) | GameThread (`shedule_Scale`), `CalculateBonesThread` (`xrr_peer_anchors`) | none | F (rebuilt every frame) |
| `s_show_names` (`ui/xrr_nameplates.cpp`) | the render reads it | `std::atomic<bool>` | P |
| `tl_in_remote_apply` (`sync/xrr_pda_sync.cpp`) | any | `thread_local` | X |

Implication for a main-thread reset at a seam. The doc says correctness against GameThread is temporal, not locked ("safe on a worker only while main-thread code that touches the same state stays inside `FrameMove`"). So every unlocked GameThread-written static above is safe to reset only if the seam runs inside `FrameMove`, outside the worker window.

- SE, L1, GL, LL and DISC run from `XrrNetManager::update`, which is called from `CActor::UpdateCL` or `CMainMenu::OnFrame`. Both are on the main thread.
- Whether L2 (`CLevel::remove_objects`), ALD (`xrr_on_alife_load`), HLC (`on_host_level_change`) and HSL run while `GameThread` can still be inside the a-life tick was not established.

## 5. Static initialisation and destruction

### 5.1 Statics whose constructor or destructor uses engine globals

Command: the `type_bucket` column of `life_statics.tsv`, from `life_build.py` `bucket()`, plus reading.

| Kind | Statics | Order fact |
|---|---|---|
| `ref_sound` (destructor calls `::Sound`) | `s_tube_start`, `s_tube_pull`, `s_tube_hit_left`, `s_tube_hit_right` (`net/xrr_rpc_monster_ability.cpp`); `s_beep_snd` (`sync/xrr_artifact_sync.cpp`); `s_snd` (`sync/xrr_chat.cpp`); `s_snd` (`sync/xrr_wounded_view.cpp`) | `xrr_net_global_shutdown`: "The main path runs this before destroySound(): a file-static ref_sound still loaded at exit calls the by-then null ::Sound from its atexit destructor" |
| `shared_str` | `s_seen_task` (`sync/xrr_map_mark_sync.cpp`); `s_reverse_lang` and `s_journal[JOURNAL_SIZE]` (2 `shared_str` per entry) (`sync/xrr_news_i18n.cpp`); containers of `shared_str`: `s_peer_infos` (`sync/xrr_npc_info_sync.cpp`), `s_row_owned` (`sync/xrr_world_rows.cpp`), `s_window_creates` (`sync/xrr_container_intent.cpp`), the local `s_records` (`net/xrr_rpc_join.cpp`) | the engine already handles late release: `xrMemory::_destroy` sets `g_pStringContainer = nullptr` with "The actual str_container will be destroyed only when no shared_str instances hold it" (`xrCore/xrMemory.cpp`) |
| `xr_*` and `std::` containers, `xr_string` | 144 statics in the "container" bucket (`py life_containers.py`): **75 node-based** (`xr_map`, `xr_set`, `xr_hash_map`, `std::map`, `std::set`, `std::unordered_*`, `XrrPstorByteMap` = `std::map<xr_string, xr_vector<u8>>`) and **69 vector or string-like** | `xalloc::allocate` → `xr_alloc` → `Memory.mem_alloc` (`xrCore/_stl_extensions.h`, `xrMemory.h`). In this build `xrMemory_subst_msvc.cpp` defines `PURE_ALLOC`, so `mem_alloc` is `_aligned_malloc` + memset and `mem_free` is `_aligned_free`: no dependency on `Memory._initialize` / `_destroy`. Node-based MSVC containers allocate a sentinel in their default constructor (MSVC STL behaviour, not re-read here), so those 75 allocate during static initialisation and free at CRT teardown, both through the CRT heap. No xrRazom code addresses either order |
| Steam callback object | `s_overlay_join` (`STEAM_CALLBACK_MANUAL`, `net/xrr_link.cpp`) | "Must run before SteamAPI_Shutdown(); the static's own destructor would run after it, at CRT teardown" (`disarm`) |
| `xrCriticalSection` | `s_journal_lock`, `s_name_lock` | engine type; constructed and destroyed with the static |
| `std::thread` | `g_pump` is heap-held | "a joinable global std::thread would std::terminate in its static dtor on any exit that skips shutdown()" |
| `std::mutex`, `std::atomic`, `thread_local` | `s_lock`, `g_pump_running`, `s_show_names`, `tl_in_remote_apply` | standard-library types, no engine dependency |
| UI resources held by raw pointer | `s_icon_neutral`, `s_icon_hostile` (`ui/xrr_tag_render.cpp`); `s_shader` (`ui/xrr_wounded_render.cpp`) | trivial destructor; freed explicitly at SE / L1 (`xr_delete`). If still set at exit, they leak and are never destroyed |

### 5.2 Linkage

- `src/xrGame/xrRazom/xrRazom.vcxproj` builds a **`StaticLibrary`** in all 5 configurations (`ConfigurationType`, lines 32–62).
- `src/xrGame/xrGame.vcxproj` is also a `StaticLibrary` and references xrRazom by `ProjectReference` with `ReferenceOutputAssembly=false`.
- `src/xrEngine/xrEngine.vcxproj` is the `Application` that references xrGame.
- No project or props file in `src/` uses `/WHOLEARCHIVE`, `LinkLibraryDependencies` or `UseLibraryDependencyInputs`. The only `LinkLibraryDependencies` hits are `false` entries in `3rd party/luabind/luabind.vcxproj`. Command: `grep -rn "WHOLEARCHIVE|LinkLibraryDependencies|UseLibraryDependencyInputs" --include=*.vcxproj --include=*.props src`.

So the default static-library rule applies: the linker pulls an object file out of `xrRazom.lib` only when something references one of its symbols. A translation unit whose only content is a self-registering static would be dropped.

### 5.3 Self-registering statics: existing patterns

| Where | What | Is it a self-registering static? |
|---|---|---|
| xrRazom (`src/xrGame/xrRazom/**`) | `grep -rnE "push_back\(this\)\|insert\(this\)\|\.add\(this\)"` → **0 hits** | none exists |
| Console commands: `CMD1`…`CMD4` (`xrEngine/xr_ioc_cmd.h`) | `{ static cls x##cls(p1); Console->AddCommand(&x##cls);}`. A function-local static, registered by an explicit call inside `CCC_RegisterCommands()` (`xrGame/console_commands.cpp`, which also registers the `xrr_*` cvars) | no: an explicit list |
| Script exports: `DECLARE_SCRIPT_REGISTER_FUNCTION` (`xrServerEntities/script_export_space.h`) | `static void script_register(lua_State*)`, called from the hand-kept `export_classes` (`xrServerEntities/script_engine_export.cpp`), which ends in `xrr_script_register(L)` | no: an explicit list |
| Device callback registries: `IGame_Persistent::IGame_Persistent` (`RDEVICE.seqFrame.Add(this, REG_PRIORITY_HIGH + 1)`, `seqAppStart`, …), `IGame_Level` (`seqRender`/`seqFrame.Add(this)`), `CCustomHUD` (`seqResolutionChanged.Add(this)`), `imgui_base.cpp` | a constructor adds `this` to a global, priority-ordered `CRegistrator` | constructor self-registration, but on heap or engine-owned objects, not namespace-scope statics. I did not check whether any such class has a namespace-scope instance |
| `level_changer.cpp` (`g_lchangers.push_back(this)`), `CarDoors.cpp` | adds `this` in `net_Spawn` / setup | game objects, not statics |
| Optick `PROF_EVENT_DYNAMIC` (`xrCore/profiler.h`) | function-local `static EventDescription*` created on first use | lazy function-local, not a registrar |

## 6. Summary in numbers

Commands: `py life_totals.py`, `py life_item6.py`, `py life_funcs.py`.

**The population a declared lifetime would manage: S + W + L + O = 160 rows (163 names).** S is 42, W 47 (50 names), L 53, O 18. The F (59), R (8), A (20), X (25) and "?" (3) rows are outside the five lifetimes.

How those 160 are reset today. Each static's reset functions come from `life_statics.tsv`, and each function's letters from the item 2 table.

| | S | W | L | O | Total |
|---|---|---|---|---|---|
| Reset only by C-only functions | 22 | 23 | 31 | 10 | **86** |
| Reset by a function carrying E, D or K | 15 | 23 | 17 | 7 | **62** |
| No seam reset at all | 5 | 1 | 5 | 1 | **12** |

The 62 break down as: E only 19, K only 14, D+E 15, E+K 8, D+E+K 6.

**Reset steps that would have to remain explicit, ordered steps: 45 of the 93 seam steps.** These are the rows of section 2 carrying E, D or K:

- **E (32 rows):** sends, Lua calls, engine calls (FreeID, map spots, particles, sounds, camera, input, console var), resource frees, census dump-then-zero logs.
- **D (19 rows):** the orderings listed in section 2.
- **K (18 rows):**
  - partial clears: `s_cars`, kind-1 tags, the `reset_for_level` subsets, the `invalidate_*_anchors` pair, `disarm` keeping `s_cache`;
  - role-conditional clears: MCM peer only, `s_focus` peer only, `peer_clear_lease_pool` only `if (was && !m_is_host)`;
  - the conditional keep of `m_coop_boot_latch`;
  - start-of-lifetime sets: `m_live_sent` at GL(true), `s_peer_world = true` at ALD;
  - a non-default reset value: `s_entry_check_pending = true` at ASP;
  - the monotonic watermarks.

**Constraints that also apply to the C-only resets** (among the 48 steps and the 86 statics):

- **Locked clears.** `xrr::squadrows::clear` takes `s_lock`, `XrrRpcDispatcher::flush` takes `m_mutex`, and `XrrLink::clear_handoff` takes `m_handoff_mutex` (and writes `m_pending_close_reason` outside it).
- **C-only statics written off the main thread with no lock:**
  - creation rows `s_pending` (W host);
  - `s_task_shadows` (O peer);
  - the id-space peer lease statics `s_peer_refill_in_flight` and `s_peer_refill_asked_frame` (`xrr_lease_draw`). Their resetter, `peer_clear_lease_pool`, carries E and D, so they are not in the 86.

  The squad-row sets `s_dirty`, `s_sent_online` and `s_held` are also written on GameThread, under `s_lock`. A reset of any of these is safe only inside `FrameMove`, or with the lock taken.
- **Seams that nest or do not nest:**
  - GL(false) runs *inside* SE, through Lua;
  - SE does not include L1 or L2, which is why 14 functions sit in both lists;
  - L2 runs from the engine (`CLevel::remove_objects`), outside any xrRazom step list;
  - ALD runs at both HSL and HLC (section 1.1).
- **Lifetimes outside the five:**
  - actor spawn (20 A);
  - per-peer rows (8 R plus 2 function-locals);
  - TTLs (59 F);
  - the Lua VM (`s_origin_*`);
  - save-to-load (`s_saved_seat`);
  - one id-generator instance (ALD at HLC and HSL: `s_host_actor_wire_id`, PeerDb gear marks, the lease re-reserves, the peer lease pool);
  - role-split (`s_map` is session state on a peer and process state on the host).
- **Mixed-lifetime objects:** `s_world_entry`, `s_host_transition` and `MirrorRegistry` hold members of two or three lifetimes in one object, reset by two functions (`reset` / `reset_for_level`, `begin_level_teardown` / `clear`).

## What I did not check

- **No runtime evidence.** Nothing was built or run. Classes are judged from code and comments. Each "suspected" in 1.7 is a static reading.
- **Lua.** The ~20 `xrr_register_cleanup` closures run at SE through `OnSessionEnd` were not traced. Only `SetClientCreateGate(false)` (→ `s_client_create_gate`) is in the reset map.
- **Members of state classes are classified at class level only** (`MirrorRegistry`, `XrrPlayerManager`, the broadcasters, `XrrRpcDispatcher`, `XrrLink`, `XrrPeerDb`, `XrrNetManager` members). The 399 count is namespace-scope statics. The member crossings in section 3 came from comments, not from a member-by-member audit.
- **Roles.** No pass checked every writer. Roles come from declaration comments, the prior audit's tick guards and the bodies read here; 23 (`*`) are inferred from the module alone. A wrong role changes which seams `match()` drops.
- **Which of the 37 module resets read `m_players`, `m_dummies` or `m_rpc`** (the `reset_owned_subsystems` comment). First-level bodies show none; callees were not followed.
- **Whether `Actor()` is null at L2, and `is_peer_connected()` after `close_session`.** Both are used as inferences in section 2.
- **MSVC STL internals** (node containers allocating in their default constructor) were not re-read; the MSVC headers are outside the repo.
- **Reset-today coverage.** It catches only reset-shaped writes in the static's own file, plus the 11 manual rows. A reset done through an `erase` loop elsewhere, a helper in another file, or a lambda would be missed.
- **`handle_load_level`.** I did not check which of its branches skip `set_game_loaded(false)`. This decides whether `s_player_sync` is reset on every LL.
- **Threads.** I did not establish whether L2, ALD, HLC and HSL run while `GameThread` can be inside the a-life tick. The GameThread hook list relies on the doc table; only the rows marked "read" were confirmed in code. `mt_schedulerRT 1` was not considered.
- **Static-init.** I did not check whether any engine class that self-registers in its constructor has a namespace-scope instance. I did not grep luabind or Optick sources for registrars beyond `profiler.h`.
- **The `xrr_net_global_shutdown` vs `destroySound` order** on every exit path (beyond its own comment).
