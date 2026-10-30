# Ledger: docs/designs/world/xrr_static_world_seed.md

Package W1, group G2, target `docs/guides/world_sync_objects.md` (+ `world_sync_overview.md` decisions).
Paths are relative to `src/xrGame/xrRazom/` unless stated otherwise.

## 1. Verdict

**SUPERSEDED → `world_sync_objects.md` (the cut) + `world_sync_overview.md` decisions.** The seed
channel is gone: `JOIN_WORLD_SEED` has no row in `net/xrr_msg_table.h`; `xrr_send_world_seed`,
`xrr::worldseed::peer_stash`, the apply seams, the `0xFFFF` reset marker, the census, `apply seam: stash
empty`, the dyn-anomaly id exclusion and `xrr_collect_dyn_anomaly_ids` have no code. The world cut
(`sync/xrr_world_rows.cpp`) carries every parentless non-creature at every world build, and creation rows
(`sync/xrr_creation_rows.cpp`) carry runtime creations; the seed's whole purpose (fixtures in the peer's
own registry, offline, at host ids, before scripts run) is what the cut does for *all* statics.

Parts that survive, named precisely:
- **`xrr_is_static_world_seed_se`** (`sync/xrr_world_seed.cpp`): parentless, `m_tSpawnID == -1`,
  `flCanSave` read directly (zones exempt), not an item / creature / squad / break debris. Two live
  callers: the `STATIC_RELEASED` branch of `xrr_on_alife_entity_release` (`sync/xrr_alife_send.cpp`) and
  `host_owns` (`sync/xrr_entity_release.cpp`).
- **`xrr_is_break_spawn_debris`** (`sync/xrr_world_seed.cpp`): used by the cut's `filter_root`.
- **The client create gate**: `xrr_client_alife_create_blocked` (`mirror/xrr_mirror_registry.cpp`),
  armed by `XrrNet():SetClientCreateGate(true)` in `xrr_patch_client.script`, called from
  `alife_simulator_script.cpp`. Now with a per-frame counted summary (3 named, then
  `... N further alife() creates blocked that frame`) and open inside `peer_chain_window()`.
- The file `sync/xrr_world_seed.cpp` itself, which now owns `WORLD_FIXTURE` dispatch, `SE_MUTATE`,
  `defer_blob` and the peer settle counter (see the `xrr_se_object_mutation.md` ledger).

## 2. Facts to fold

- **`STATIC_RELEASED` voice for runtime fixtures.** `xrr_on_alife_entity_release`
  (`sync/xrr_alife_send.cpp`) broadcasts `STATIC_RELEASED` for a non-creature when it has a spawn id,
  OR `xrr_is_static_world_seed_se(se)`, OR it is an offline parentless non-squad root, OR it is a squad the
  host sent (`xrr::squadrows::host_held`). **[in-guide: Releases]** (row 1 of the table says "anything
  with a spawn id; a script-created world fixture"); the predicate's name and the four-way condition
  **[missing]** — one line naming `xrr_is_static_world_seed_se` as the "script-created world fixture" test.
- **Predicate shape now.** No heli or sleep-deployable exclusion any more (both ride rows); anomaly zones
  pass even with `flCanSave` off (mods spawn them unsaved). **[missing]** (only matters for the release
  table and `host_owns`; one clause).
- **`host_owns` on the peer** counts a parentless object host-owned if `xrr_is_static_world_seed_se`,
  `xrr_world_rows_peer_owns`, a host creature, a host squad or an avatar. **[in-guide: overview "The host
  decides what is the host's"]** — the guide's list says "a world-seed fixture"; keep, but name the
  predicate.
- **Client create gate.** A peer's Lua `alife():create` family returns nil (`alife_simulator_script.cpp`
  → `xrr_client_alife_create_blocked`), except actor-parented creates and inside the peer chain window;
  logs 3 per frame then a count. **[missing]** in both world guides (the cut explains why mod seeders on a
  peer find their objects already present). Check first whether `peer_world_actions.md` or
  `item_sync.md` already states it; if so, link only.
- Seeder scripts still run on the peer and find the host's objects already registered (story ids, boxes),
  so `treasure_manager`'s registry scan and `lc_*` `get_story_se_item` match the host. **[missing]**, one
  sentence under the cut ("what a mod seeder sees on a peer"); mechanism is the cut, not the seed.

## 3. Decisions worth keeping

- **Host-authoritative, never parallel simulation.** Peer mints would diverge in ids, in random rolls
  (`math.random` per smart terrain in GAMMA's radiation areas) and in post-create CSE writes
  (`utils_stpk.set_anom_zone_data`). Already the model in `world_sync_overview.md`; add the three reasons
  as one line if the Decisions section lacks them.
- **Whole registry, not level-scoped** (§4.7): mods do global registry scans and story-id lookups across
  levels (`treasure_manager` caches, `lc_*` cross-level tables); a partial registry is a new divergence
  class. Still the cut's rule — overview Decisions.
- **`flCanSave` is read directly, never through `can_save()`**: PHSkeleton classes override `can_save()`
  with `need_save()`, which tests `flNotSave`. Still the code's comment in `xrr_is_static_world_seed_se`.
  Fold as one line where the predicate is named.
- **Skip, never mint identity-less, on a taken id.** Now the claim rule ("identity or nothing",
  overview) — already in the guide.

## 4. Open items

| Item | Code confirms open? | Home |
|---|---|---|
| §7 gate 4 (host debug release of a seeded fixture, online and offline) and gate 8 (solo) | the seed path is gone; the release path is the general `STATIC_RELEASED` | drop |
| "Radiation-zone parity not located in-game" | moot: zones ride the cut like any static | drop |
| Run 3 "join-replay `STATIC_RELEASED: 0/17` for dyn zones the peer never had" | the dyn exclusion is gone; zones ride rows | drop |
| `RELIABLE SEND FAILED ENT_RELEASE res=8` at connection boundaries ("monitor") | not re-checked | drop (log noise; no package home) |

## 5. Contradictions

- **SD1** Doc: `JOIN_WORLD_SEED` ships `Spawn_Write(FALSE)` + `UPDATE_Write` ahead of `LOAD_LEVEL`,
  stashed and applied at world-create. Code: no such message; the cut (`WORLD_ROWS`) ships
  `Spawn_Write(TRUE)` rows ahead of `WORLD_CREATE` and `xrr_peer_build_rows` registers them inside
  `new_game`. Settled by code.
- **SD2** Doc §4.1: predicate excludes helis and sleep-deployables and requires `flCanSave`. Code: neither
  exclusion; zones exempt from `flCanSave`. Settled by code.
- **SD3** Doc §4.5: `release_local_object` and `reconcile_world_objects` skip seed-owned SEs. Code:
  `reconcile_world_objects` is gone; `release_local_object` (`sync/xrr_world_objects.cpp`) guards only on
  `xrr_is_world_object_se`, and the host never sends `WORLD_OBJECT_REMOVE` for a row-carried object
  (`xrr_on_world_object_offline` returns on `xrr_rows_carry_root`). Settled by code.

## 6. In-game test status

Run 3 passed (user-verified stashes, props, a Darkscape car). All of it describes the retired channel; the
cut has its own test record. No question for the user.

## 7. Drop list

Everything else: the run log, the GNS 512 KB buffer story (now the cut's 16 MiB check, already in the
guide), §5 "what this fixes", §6 volume, gate list, the `AUTH_F_SPAWN_SAFE` discussion.

## 8. Code findings

(a) Wrong code comments: none in the predicate itself.

(b) Suspected defects: none.

## 9. Stale claims in other docs

- `docs/designs/world/xrr_living_fire_fixes.md` cites `xrr_static_world_seed.md:135-136` (the `flCanSave`
  convention for peer-side mints). Its owning package must repoint or drop the cite.
