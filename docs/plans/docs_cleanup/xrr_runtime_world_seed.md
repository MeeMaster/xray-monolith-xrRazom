# Ledger: docs/designs/world/xrr_runtime_world_seed.md

Package W1, group G2, target `docs/guides/world_sync_objects.md`. Paths are relative to
`src/xrGame/xrRazom/` unless stated otherwise.

## 1. Verdict

**SUPERSEDED → `world_sync_objects.md` (creation rows).** The runtime seed delta (`XRR_SEED_DELTA` on
`JOIN_WORLD_SEED`, `xrr_send_world_seed_delta`, the R1 routing in `xrr_on_world_object_online`,
`s_host_seeded`, `apply_seed_entries`, the D4 retry queue `s_pending_retries` / `forget_pending_retry`)
has no code. Its job — "a persistent world-parented entity the host creates reaches the peer whole, with
its se_object state" — is done by creation rows: `xrr_on_alife_object_added` records at
`register_object`, `xrr_creation_rows_host_tick` drains, `WORLD_FIXTURE` `XRR_FIXTURE_DELTA` carries rows
with a trailing se blob per row, and the peer's claim (`xrr_host_row_claim_id`) waits on an id still being
freed instead of a retry queue.

Survivors, named precisely:
- **The debris discriminator** `xrr_is_break_spawn_debris` (`CSE_PHSkeleton::source_id != u16(-1)`,
  `sync/xrr_world_seed.cpp`) — R2. Used by `filter_root` (`sync/xrr_world_rows.cpp`) and the fixture
  predicates.
- **The se blob rider** — now the cut's sidecar and the per-row blob field of a creation row; written by
  `xrr_capture_item_se_blob`, stored by `xrr_host_row_store_blob` / `xrr_read_item_se_data`.
- **The deferred Lua-readiness store** — `xrr::worldseed::defer_blob` + `flush_pending_blobs`
  (`sync/xrr_world_seed.cpp`), now only for an item's m_data rider from the build.
- **The D1 binder-tick guard** — now `xrr_server_entity_lost` (`sync/xrr_entity_release.cpp`) in
  `CGameObject::shedule_Update` (`GameObject.cpp`), not `xrr_release_in_flight`.
- **The settle gate** — `XRR_SEED_SETTLE_FRAMES` (120 frames past precache) / `peer_settled()`, which
  holds non-item creation rows.
- `XrrNetManager::send_rpc_all_incl_joining` (R1 fix) survives but no world-fixture path uses it any more
  (creation rows and `SE_MUTATE` go `send_rpc_world`).
- The D5 workbench bridge is superseded: `workshop_stashes` is a `WORLD_MDATA` manifest key
  (`xrr_world_mdata.script`), read through `xrr_use_intent.mdata_box_resolver`; the stove still bridges
  `stove_stashes` through `se_object[stove].xrr_stove_stash_id` (`xrr_patch_hf_expansion.script`). Both
  are `peer_world_actions.md`'s (package A, done) — nothing to fold here.

## 2. Facts to fold

- **Debris is identified by `source_id`** (`xrr_is_break_spawn_debris`): set by
  `CPHDestroyable::GenSpawnReplace` and split copies, cleared by a save load. **[in-guide: The cut "Roots
  that are filtered out"]** names debris; the discriminator and why (the host decides per piece only at its
  next save, so a piece not yet saved matches either way — the function's comment) **[missing]**, one line.
- **Binder tick after a peer-side release.** `CGameObject::shedule_Update` skips
  `CScriptBinder::shedule_Update` while `xrr_server_entity_lost(this)`: the server entity is gone or holds
  another section. Vanilla `alife_storage_manager.server_entity_on_unregister` nils `se_object[id]` at
  unregister, a frame before the CObject is destroyed, and a binder that indexes its mdata unguarded
  (`bind_light_furniture`) would crash in that frame. **[missing]**. Belongs in `world_sync_objects.md`
  "Releases" (peer side) or `engine/actor-avatar-npc.md`; one paragraph. Check `engine/` first.
- **Non-item creation rows wait for the world to settle** (`peer_settled`, 120 frames past precache):
  **[in-guide: Runtime creations → Peer]** ("A light whose client object is born before the settle stays
  dark all session").
- **Item m_data riders from the build are deferred** (`defer_blob`, flushed once `xrr_se_data_ready()`;
  log `[worldseed] deferred blobs flushed: N stored, M orphaned`). **[in-guide: Inside new_game "The
  sidecar"]**; the log line **[missing]** from "Log lines that prove it".

## 3. Decisions worth keeping

- **No nil-guard band-aid in a mod binder** for a missing se table: fix the carrier. Generalizes to
  "a mod binder crash on missing mdata is a delivery bug" — `world_sync_objects.md` Decisions, one line
  (the parts ledger records the same rule for items: no peer-side fallback mint).
- **`WORLD_OBJECT_SPAWN` never carries CSE state** — debris only; anything persistent rides rows. Already
  the guide's "Outside the rows" rule. Keep the why: a second full-CSE channel is two sources of truth.
- **`se_object[id]` is the general carrier for per-entity mod state**; a mod that keeps a link in its own
  private m_data table gets either a `WORLD_MDATA` manifest key or a thin per-mod bridge, never a new
  wire slot. Belongs in `modding_guide.md` (package M) or `peer_world_actions.md`; flag to the writer,
  don't fold here unless neither has it.

## 4. Open items

| Item | Code confirms open? | Home |
|---|---|---|
| Gate 9 solo run for the `shedule_Update` edit | the edit is now `xrr_server_entity_lost`, gated on `xrr_session_active()` | ask user (SD6) |
| R1 (placement during a peer's join) / R3 (pickup inside the retry window) re-tests | moot: no retry queue; creation rows go World to a peer from its cut on | drop |
| §9 decision 0: `build_gamma.ps1` copies host `appdata\` (saves) onto the peer on every flatten | not checked here (tooling) | other: tooling note, not W1; drop unless the user wants it kept |
| D3 lamp toggle | closed by `SE_MUTATE` (see `xrr_se_object_mutation.md` ledger) | drop |
| Peer→host placement intent (S4) | built: `hf:place` / `hf:pickup` verbs | drop (`peer_world_actions.md`) |

## 5. Contradictions

- **SD4** Doc §4: runtime fixtures reach the peer as `JOIN_WORLD_SEED` `0xFFFE` deltas sent from
  `xrr_on_world_object_online`. Code: creation rows recorded at `register_object` and sent from
  `xrr_creation_rows_host_tick` as `WORLD_FIXTURE` `XRR_FIXTURE_DELTA`; `xrr_on_world_object_online` now
  only announces the complement of `xrr_rows_carry_root`. Settled by code.
- **SD5** Doc §8a D1: the binder-tick fix is `xrr_release_in_flight` in `CGameObject::shedule_Update`.
  Code: that site calls `xrr_server_entity_lost`; `xrr_release_in_flight` remains only in
  `xrr_release_squatter` and `xrr_item_facts_host.cpp`. Settled by code.
- **SD6** Doc batch status: gate 9 (solo unchanged with the `shedule_Update` edit) not run. Code: the gate
  returns false at `!xrr_session_active()`. OPEN — ask the user: has a solo run since been made on a build
  with this guard (it is on every object's tick)?

## 6. In-game test status

Runs 1–3 verified lamp placement, crate, removal, debris, rejoin retries — all on the retired channel.
Only SD6 carries over.

## 7. Drop list

Status header, canonical-value notes, the §1 channel comparison table (historical), §7 order, §8 gate
tables and run logs, D2/D4 mechanisms, §8d review, §9 open decisions 1–4, §10 rejected list (except as
kept in §3).

## 8. Code findings

(a) Wrong code comments:
- `sync/xrr_item_se_data.h`, above `xrr_se_data_ready`: was "A seed applied at world-create can land
  before se_object exists; it polls this." Proposed: "Polled by everything that stores remote se data
  outside a live world: the build's deferred riders, queued SE_MUTATEs, the mint on look."

(b) Suspected defects: none.

## 9. Stale claims in other docs

- `docs/gamma/mods/hideout_furniture.md` line 6: "Fix design lives in
  `docs/designs/world/xrr_runtime_world_seed.md`" → repoint to `guides/peer_world_actions.md#hideout-furniture`
  (and `world_sync_objects.md` for the creation rows).
- The doc's §D5 already links `guides/item_sync.md#stash-reads-the-world-m_data-mirror` — the new location;
  no repoint needed, it goes with the delete.
