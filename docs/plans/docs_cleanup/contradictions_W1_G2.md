# Contradictions: package W1, group G2 (world seeds, se mutation, emission)

Ledgers: `xrr_static_world_seed.md`, `xrr_runtime_world_seed.md`, `xrr_dyn_anomaly_seed_migration.md`,
`xrr_seed_transition_skip.md`, `xrr_se_object_mutation.md`, `xrr_peer_emission_schedule_mirror.md`,
`memory_W1_emission.md` (all in this folder). Paths relative to `src/xrGame/xrRazom/`.

| id | ledger | doc says | code does | status |
|---|---|---|---|---|
| SD1 | static seed | `JOIN_WORLD_SEED` ships `Spawn_Write(FALSE)`+`UPDATE_Write` before `LOAD_LEVEL`, stashed, applied at world-create | no such slot; the cut (`WORLD_ROWS`, `Spawn_Write(TRUE)`) precedes `WORLD_CREATE`, registered by `xrr_peer_build_rows` inside `new_game` | settled by code |
| SD2 | static seed | predicate excludes helis and sleep-deployables, requires `flCanSave` | `xrr_is_static_world_seed_se`: no heli/bed exclusion; zones exempt from `flCanSave` | settled by code |
| SD3 | static seed | `release_local_object` / `reconcile_world_objects` skip seed-owned SEs | `reconcile_world_objects` gone; `release_local_object` guards on `xrr_is_world_object_se` only; `xrr_on_world_object_offline` never sends for `xrr_rows_carry_root` | settled by code |
| SD4 | runtime seed | runtime fixtures = `0xFFFE` seed deltas from `xrr_on_world_object_online` | creation rows: `xrr_on_alife_object_added` → `xrr_creation_rows_host_tick` → `WORLD_FIXTURE` `XRR_FIXTURE_DELTA` | settled by code |
| SD5 | runtime seed | D1 binder guard = `xrr_release_in_flight` in `CGameObject::shedule_Update` | that site uses `xrr_server_entity_lost` | settled by code |
| SD6 | runtime seed | gate 9 (solo with the `shedule_Update` guard) not run | guard returns false outside a session | OPEN — ask user: solo run made since on a build with this guard? |
| SD7 | dyn anomaly | `SwitchZoneState` gates only `OnServer()`, timer reset stays | whole function returns on a peer (prevents phantom blowout replay) | settled by code |
| SD8 | dyn anomaly | solo gate 1 "by construction, not run" | gates return at `!is_host() && is_session_active()` | OPEN — ask user: solo anomaly-cluster run since the `CustomZone.cpp` edits? |
| SD9 | dyn anomaly | `ANOMALY_ZONES_SYNC` layers also ride a join walk (`XrrJoinSync::anomaly_zones`) | no join half; a joiner gets `cur_layer` from the binder's client data in its row | settled by code |
| SD10 | transition skip | gates 1–3 pass (on the seed burst); gate 4 unrun | `with_seed=same_level` now gates the cut | OPEN — ask user: cross-level round trip with a mid-session fixture tested in the cut era? |
| SD11 | se mutation | one crc gate; a burning lamp streams at 2 Hz | plus a shape-crc gate with a 10 s analog heartbeat (`XRR_SE_ANALOG_MS`) | settled by code |
| SD12 | se mutation | gates 2, 3, 4b, 5, 6 unproven | paths exist | OPEN — ask user: any exercised since 2026-08-09 (lamp-OFF idle, host key delete on a live fixture, pickup inside the wait window, all.spawn static with mod state at join, solo)? |
| SD13 | se mutation | wrap inert on the peer | wrap fires on the peer too; fixtures voiced only on the host, peer items go to parts resync | settled by code |
| SD14 | se mutation | `send_rpc_all_incl_joining`; join via blob-only seed entries | `send_rpc_world`; join via the cut's se sidecar | settled by code |
| SD15 | emission | G3 (forecast), G5 (join mid-emission), G6 unrun | mechanism present | OPEN — ask user: G3 or G5 seen since 2026-08-26? |
| SD16 | emission | in-tree comments call `TIME_SYNC` "periodic post-sleep" | no such wording left | settled by code (already fixed) |

## Guide checks (the sections these sources touch)

Verified as written: the cut sidecar and `xrr::worldseed::defer_blob` ("The peer build"); `ANOMALY_ZONES_SYNC`
World reach and the 3 s / 2 s timings (`on_emission_end_sync`, `on_arrival_sync` in
`xrr_patch_anomalies.script`; `ANOMALY_ZONES_SYNC` is in `is_world_family`); doors/logic `LOGIC_SECTION`
World (`xrr_world_send_logic_section`); beds/stashes `s_parked_adds` (`sync/xrr_pda_stash.cpp`);
helis `xrr_is_mirror_heli`, `patch_peer_heli_binder`; `JOIN_DESTROYED_OBJECTS`; `VEHICLE_DAMAGE` World;
the "When a cut is made" table; Phase A (tasks, world m_data, markers).

**[guide wrong / incomplete]:**
- **GW1** `world_sync_objects.md` "Anomaly zones": "Live zone phases keep their join bulk (`ZONE_STATE`)".
  `ZONE_STATE` is the whole runtime authority (peer generation gated in `CustomZone.cpp`, host sends every
  transition, Ready reach, peer pending cache), not only a join bulk. Rewrite from the dyn-anomaly ledger §2.
- **GW2** `world_sync_overview.md` message map lacks `ZONE_STATE`, `ANOMALY_ZONES_SYNC`, `EMISSION` /
  `EMISSION_SYNC_WITH` (add with the new "World-wide state" section), and the `WORLD_FIXTURE` row's
  `SE_MUTATE` has no target section in `world_sync_objects.md` (add the fixture se-data subsection).
- **GW3** `world_sync_overview.md` Phase B list: actual order is difficulty, time, weather, emission,
  stash spots, squads, map marks, roster, map focus, interactables, zone states, torrid zones, player
  items, vehicles, artefact paths, destroyed objects, telekinesis, achievements, routes, encyclopedia
  (`XrrPlayerManager::sync_join_all`). The guide's list skips difficulty and stash spots mid-list;
  either say "e.g." or give the real order. Minor.
- **GW4** `world_sync_overview.md` "The host decides what is the host's": "a world-seed fixture" —
  there is no seed any more; name the predicate (`xrr_is_static_world_seed_se`: a parentless runtime
  fixture). Wording.
- **GW5** `world_sync_objects.md` known gap "An se blob over 64 KB breaks the whole cut": the same
  `u16` length (`xrr_write_se_blob_field`) is in every creation row and every `SE_MUTATE` entry, so the
  gap is wider than the cut. Extend the line.
- No "World-wide state" section exists in `world_sync_overview.md`; the emission ledger's §2 is its
  first content (W1 writer creates it).

## Proposed code_issues rows

| Issue | Where | Status | Found by |
|---|---|---|---|
| CI-W1-1: `ANOMALY_ZONES_SYNC` carries `{id, layer}` with no section fingerprint; the peer's `zl_pending` holds an entry 120 s keyed by id, so a recycled id that is another layered anomaly field would take the old layer (low likelihood: needs `layers_count > 1`) | `xrRazom/gamedata/scripts/xrr_patch_anomalies.script` `on_anomaly_zone_layer` / `try_zone_layer`; writer `xrr_world_send_anomaly_zones_sync` (`net/xrr_rpc_world.cpp`) | suspected, low confidence | W1 |

## Wrong code comments (listed, not edited)

| File | Site | Was | Proposed |
|---|---|---|---|
| `src/xrGame/CustomZone.cpp` | `CCustomZone::net_Spawn`, above the `PlayIdleParticles` guard | "the world seed carries the host's save-time client data" | "the world cut carries the host's save-time client data" |
| `sync/xrr_alife_send.cpp` | `xrr_on_object_net_spawn`, above `XrrZoneStateSync::apply_pending` | "the join bulk races the seed's world-create apply" | "Zone state can arrive before its object: a creation row or the peer's own switch-online may not have spawned it yet." |
| `net/xrr_net_level_change.cpp` | `xrr_level_on_host_save_load`, above `xrr_world_seed_clear()` | "Spots and the seeded-id set outlive a transition…" | "Spots, queued creation rows and the se_object send state outlive a transition but not a save load: they are keyed on the discarded world's ids and timeline." |
| `sync/xrr_item_se_data.h` | above `xrr_se_data_ready` | "A seed applied at world-create can land before se_object exists; it polls this." | "Polled by everything that stores remote se data outside a live world: the build's deferred riders, queued SE_MUTATEs, the mint on look." |
| `sync/xrr_world_objects.cpp` | `xrr_on_world_object_destroy` | "the seed must forget this id on every destroy path, or a recycled id inherits the suppression" | "the se_object send state must forget this id on every destroy path, or a recycled id's first mutation is suppressed by a stale crc" |
| `net/xrr_net_level_change.h` | `with_seed` parameter (name + header line) | "with_seed only on a fresh world build" | rename to `with_cut` (code change — propose only) |

## Inbound links to repoint at close-out

`docs/designs/world/xrr_dao_coop_support.md`, `docs/designs/world/xrr_living_fire_fixes.md`,
`docs/gamma/mods/hideout_furniture.md`, `docs/gamma/SUPPORT_STATUS.md`, `docs/archive/xrr_dyn_anomaly_ownership.md`,
`docs/README.md`. No memory note cites any of the six sources by name.
