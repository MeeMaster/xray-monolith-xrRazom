# Ledger: docs/audits/gamma_session_triage_2026-10-04.md

Package G. Verdict **HISTORY** (confirmed). Every finding is either fixed and already described in a
subject doc, superseded by the id/rows rework, or moot. Three small open remainders move out (§3).
Run narrative, log counts and timestamps are dropped. Lua paths under `xrRazom/gamedata/scripts/`, C++
under `src/xrGame/xrRazom/`.

## 1. Findings

| # | Finding | State | Commit | Anchor today | Already in a subject doc? |
|---|---|---|---|---|---|
| pre | Host CTD: save load under the game-over screen opened the main menu mid-load | fixed | 845f4789e | `net/xrr_net_level_change.cpp` `xrr_level_on_host_save_load` → `xrr_arm_host_menu_block` | yes, `session_lifecycle.md` ("host menu stays shut during the load") |
| 1 | `xrr_host_on_peer_item_drop` not exported to `_G` | fixed | 9b9c833cd | `xrr_net_server.script` export block; caller `net/xrr_rpc_player_sync.cpp` `raise_peer_item_drop` | yes, `item_sync.md` (`xrr_on_peer_item_drop` → `xrr_patch_release_item_manager`) |
| 2 | Peer role predicates flip to host when the session drops under a live level → `tasks_recover_mutant_data` nil index | fixed in Lua | 8daec32c3 | `xrr_core.script` `XrrIsHost` (`XrrPeerWorldOrphaned` and `level.present()`); set in `xrr_net_client.script` `OnSessionLost` | yes, `engine/networking.md` ("with no session, `XrrIsHost()` is true … one exception") |
| 2b | Not covered: C++ `xrr_is_peer_session()` keys on the live link, so engine-side peer gates go solo for the last frames | **open, narrowed** | — | `mirror/xrr_mirror_registry.cpp` `xrr_is_peer_session` (session active && !host). Since 0eb3281ed creature gates use `xrr_peer_world()`, which holds until level objects are removed; 11 engine `.cpp` files still call `xrr_is_peer_session()` | no → `engine/networking.md`, one sentence beside the orphan paragraph |
| 2c | (not in the doc) `hold_npc_sweep` gates on `XrrIsConnected()`, not the orphan-aware `XrrIsClient()`, so the peer's kill sweep runs again in the orphaned frames | open, low | — | `xrr_patch_weather.script` `hold_npc_sweep` | → `code_issues_to_revalidate.md` |
| 3 | Join Phase-B item moves dropped before the host avatar's mirror existed | fixed | c4f221a88 | `sync/xrr_item_facts_peer.cpp` `retarget_parked_spawn`, `forget_parked_move`, `drop_parked_spawn`, `PARENTED_WAIT_FRAMES` (3600) | yes, `world_sync_objects.md` (parked spawns, retarget, remove) |
| 4a | Emission `tb_tiny_cube` se-mutations sent for fixtures the peer never had (noise) | superseded | 465245c24 then the rows rework (`s_host_seeded` removed in 1238a7dce/ea90597cf/976f8fa55) | `sync/xrr_world_seed.cpp` `flush_se_mutations` (no seeded-set filter any more; peers hold everything the rows carry) | n/a |
| 4b | Cube ids collided with peer copies of host debris that outlived a transition; repair = release the squatter | superseded | 465245c24 → shared claim | `sync/xrr_mirror_map.cpp` `xrr_claim_host_id` (calls `xrr_release_squatter`, `sync/xrr_entity_release.cpp`); used by item facts, world objects, mirrors, host rows. Debris copies carry `flNotSave` (`world_sync_objects.md` `WORLD_OBJECT_SPAWN`), so they no longer survive a peer level-change save | yes, `world_sync_objects.md` (id claim; `WORLD_OBJECT_SPAWN`) |
| 4c | "Not covered": `try_link_existing_world_object` mismatch mints identity-less; ground-item `LinkOutcome::Blocked` | moot | — | `sync/xrr_world_objects.cpp`: a mismatch now falls through to `spawn_world_object` → `xrr_claim_host_id`; `sync/xrr_item_facts_peer.cpp` `link_existing_copy` returns `NoEntity` on a section mismatch ("the spawn's claim evicts the local copy"); `Blocked` is now only a refused re-parent | n/a |
| 4d | Peer spawned its own cubes at emission | fixed | 4e40508cb | `xrr_patch_peer_world_init.script` `NOPS` rows `tb_coordinate_based_safe_zones.add_tiny_cubes_to_world` / `remove_tiny_cubes_from_world` | partly: SUPPORT_STATUS `125- New Safe Zones` row does not mention it → add one clause |
| 4e | "Host still releases runtime objects silently across a transition" (ghost props on the peer) | moot for debris (peer copies are `flNotSave`); unverified otherwise, no log since | — | — | drop |
| 5 | Death settlement erased the freshly loaded PeerDb after a host save load | fixed (doc still says "should not run") | c8dc6d3f7 | `sync/xrr_possession.cpp` `xrr_tick_possession` (server-entity test), `xrr_possession_drop_settles` | yes, `item_sync.md` "Death settlement" |
| 6a | Peer surge / psi-storm kill sweep looked up `group_id` 65535 | fixed | 60aab5efc | `xrr_patch_weather.script` `hold_npc_sweep` (applied in `apply_peer`) | yes, `world_sync_overview.md` |
| 6b | Missing task giver written as raw 65535 → `sim_offline_combat` lookups | fixed | 3365d9309 | `xrr_net_client.script` `giver_or_nil` (used in `OnPlayerTask`, `OnJoinTask`, `apply_remote_task`; `OnTaskSyncWith` is gone) | code comment only; fine |
| 7a | Join-time `mirror weapon arm timeout` | known, no change; same line in the 10-13 run | — | `mirror/xrr_mirror_weapon.cpp` `drain_pending_slot_activations` | see 10-13 ledger F6 |
| 7b | Harmonica id 32262 collision | moot (claim path) | — | `xrr_claim_host_id` | drop |
| 7c | 75 `pending item props EXPIRED` | known X10 | — | `sync/xrr_container_sync.cpp` `xrr_defer_item_props` | yes, `mt/upstream/known_defects.md` X10 |
| 7d | `lease id … already taken AT ALIFE LOAD` on host loads | open, cosmetic; now capped at 8 lines and names the occupant | — | `core/xrr_id_space.cpp` (lease restore loop) | see 10-13 ledger F8 |
| 8 | Four GAMMA script load errors on every VM boot | moot: not co-op (missing providers / a mod syntax error) | — | — | drop |
| Healthy | world entries, load times, double `set_game_loaded`, rescue | run history | — | — | drop |

Also from that night's commits but not in the doc: hide tasks made local (22329bb58) and local tasks run
their own functors on the peer (43655a5c8) — both already in `quest_task_sync.md` "Local tasks".

## 2. Facts to fold

Nothing new for the guides beyond:
- `engine/networking.md` (orphan paragraph): **ADD** "C++ peer gates keyed on `xrr_is_peer_session()`
  (`mirror/xrr_mirror_registry.cpp`) go solo in those frames; creature-class gates use `xrr_peer_world()`,
  which holds until the level objects are removed."
- `gamma/SUPPORT_STATUS.md` `125- New Safe Zones` row: **ADD** "On a peer the cube spawner and remover are
  muted (`xrr_patch_peer_world_init`); the peer's safe-zone icons find the host's cubes by section."
  `265- NPCs Die in Emissions for Real` is now disabled (`-265-…`, modlist line 567), so the doc's
  "drops the squad check" risk no longer applies to the profile.

## 3. Open items and where they go

| Item | Home |
|---|---|
| 2b C++ `xrr_is_peer_session()` not orphan-aware | `engine/networking.md` known-gap sentence (above) |
| 2c `hold_npc_sweep` keyed on `XrrIsConnected()` | `code_issues_to_revalidate.md` (row below) |
| 7d lease warning on rollback loads | covered by the 10-13 ledger F8 row |

## 4. Contradictions (also in `contradictions_G_2.md`)

- **T04-1** Doc F5: "The settlement pass should not run once a host save load has started" (open). Code:
  fixed differently by c8dc6d3f7 (server-entity test + drop at teardown). Doc stale.
- **T04-2** Doc F4 fix: "`flush_se_mutations` skips saveable seed fixtures that are not in `s_host_seeded`".
  Code: `s_host_seeded` no longer exists; the rows rework made the filter unnecessary.
- **T04-3** Doc F4 "Not covered" two sites. Code: both route through the shared claim now (§1 4c).
- **T04-4** Doc F6b: four sites incl. `OnTaskSyncWith`. Code: `OnTaskSyncWith` / `TASK_SYNC_WITH` removed
  (65ed38870, per the Q ledger); three sites remain.

## 5. Suspected code defects (→ `code_issues_to_revalidate.md`)

| Issue | Where | Status | Found by |
|---|---|---|---|
| The peer's emission kill-sweep hold tests `XrrIsConnected()`, which is false in the orphaned frames after a host drop, so the peer's own sweep can run on mirrors then (the role latch covers `XrrIsHost` / `XrrIsClient` only) | `xrr_patch_weather.script` `hold_npc_sweep` | read only; low (a few frames, only during an emission) | G |

## 6. Wrong code comments

None found at the sites checked.
