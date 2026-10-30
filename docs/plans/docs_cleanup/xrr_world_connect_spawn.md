# Ledger: docs/designs/architecture/xrr_world_connect_spawn.md

Package W1, group G1, target `docs/guides/world_sync_overview.md` (the model, decisions) with
`world_sync_objects.md` for the cut details. Paths are relative to `src/xrGame/xrRazom/` unless they
start with `src/`, `gamedata/` or `xrRazom/`. `V:` = the unpacked vanilla scripts
(`D:\Playground\anomaly_unpacked\scripts\scripts\`).

## 1. Verdict

**ABSORBED → `guides/world_sync_overview.md`** (confirmed). Every step of the direction is built
(PR 97): the complete substitute (step 1), creatures at the online edge (step 2, model B), runtime
creations as one row message (step 3, creation rows). The guides already describe the mechanism. What
the overview lacks is the *why*: the doc's "Direction so far" decisions and its verified vanilla facts.
Those go into a new **Decisions** section of the overview. Everything else in the doc is either history
(the measurement tables, the "Join-time syncs this retires" list, the open questions, all of which the
plan resolved) or a claim the doc itself marks *Corrected*.

"Decision 2" in the task brief is the doc's "Direction so far" item 2 (*Filtered on the host, so nothing
arrives to be discarded. This is the difference from shipping the save*), together with the header's
"weighs the brute-force alternative of loading the host's save on the peer". It is kept in long form
(§3 D2).

## 2. Facts to fold

Each with its code anchor. All checked against the tree on `docs/cleanup`.

- **Vanilla MP's connect spawn.** `xrServer::SendConnectionData` (`src/xrGame/xrServer_CL_connect.cpp`)
  walks every entity through `xrServer::Perform_connect_spawn`, which recurses into the parent first
  and writes `Spawn_Write` + `UPDATE_Write`. **[in-guide: overview, The model]** in prose; the two
  function anchors **[missing]**.
- **The save row format** is the same: `CALifeObjectRegistry::save` (`src/xrGame/alife_object_registry.cpp`),
  `u16 len + Spawn_Write(TRUE)`, `u16 len + UPDATE_Write`, children after their parent. **[in-guide:
  overview, Rules ("A row is a save row"); objects, The stream]**.
- **What differs in an aged static is `client_data`.** It is written at save time from each online
  object's `net_Save` (`CLevel::ClientSave` → `xrServer::Process_save` → `CSE->load`), survives a level
  unload, and is cleared by `CSE_ALifeDynamicObject::clear_client_data` (`src/xrGame/alife_dynamic_object.cpp`),
  called from `switch_offline`, `on_failed_switch_online` and `on_register` (the last for an object whose
  root is not on the actor's level). **[in-guide: objects, The refresh + Inside new_game]** in part; the
  "client_data is how vanilla restores a level's object logic on return" framing **[missing]** (one
  sentence in the Decisions section, D4).
- **`keep_saved_data_anyway()` is true only for** `CSE_ALifeAnomalousZone` (`src/xrGame/alife_anomalous_zone.cpp`,
  campfires included) and the companion `se_projector` / `se_stmgun` (`gamedata/scripts/se_projector.script`,
  `se_stmgun.script`, repo-root companion gamedata); the base `CSE_ALifeObject::keep_saved_data_anyway`
  (`src/xrGame/alife_object.cpp`) returns false. **[missing]** (the objects guide names the rule, not the
  classes). Better home: `docs/engine/alife-objects-ids.md` (package E), with the guide pointing there.
- **Smart-terrain job state rides in the row.** `se_smart_terrain:STATE_Write` / `STATE_Read`
  (`V:smart_terrain.script`) have their `USE_MARSHAL` early return commented out, so `npc_info`,
  `arriving_npc` and the respawn bookkeeping are in the packet. **[missing]**. Vanilla fact → engine doc
  (E, `vanilla-game-logic.md` or `alife-objects-ids.md`); the overview's Decisions cite it in one line.
- **Statics have no persisted pstor in Anomaly.** `CALifeStorageManager_before_save`
  (`V:alife_storage_manager.script`) copies `db.storage[id].pstor` into `m_data.game_object[id].pstor_all`
  only when that entry exists, and only actors, stalkers, monsters and traders create one. So the host's
  own load brings a static up with an empty pstor, and `client_data` alone is vanilla-load parity. No
  pstor sidecar exists in the cut (`sync/xrr_world_rows.cpp` `build_cut`: rows + se sidecar only).
  **[missing]**. Vanilla half → engine doc (E); the "why no pstor sidecar" half → overview Decisions (D5).
- **The peer world-init mutes stay under rows.** `xrRazom/gamedata/scripts/xrr_patch_peer_world_init.script`
  exists and is still loaded. **[missing]** from both world-sync guides (only `gamma/SUPPORT_STATUS.md` and
  `gamma/mods/new_storylines.md` name it). Decision D6.
- **Release-build trap behind "drop whole subtrees".** `CALifeSimulatorBase::register_object`'s parent
  lookup and `CSE_ALifeDynamicObject::on_register`'s parent walk (`src/xrGame/alife_dynamic_object.cpp`,
  `VERIFY(object)`) are guarded only by `VERIFY`, a no-op in Release, so an orphan child is a null
  dereference. The build drops a row whose parent was dropped (`xrr_peer_build_rows`, "parent dropped").
  **[in-guide: objects, Inside new_game]** for the rule; the reason **[missing]** (one clause).

## 3. Decisions worth keeping

These form the overview's new **Decisions** section. Each names the code that embodies it.

- **D1. Complete substitute, not overlay and not recreate.** The peer builds no static from all.spawn;
  `xrr_peer_build_begin` (`sync/xrr_alife_send.cpp`) keeps only creature spawn points. An overlay (patch
  an all.spawn build) would send ~0.36 MB less for an aged world but keeps the build-alignment machinery
  (the static id table's reserve, the spawn-list rewrite, the children suppression) whose premise, "both
  builds come out the same", failed (the static id bug). Recreate adds churn.
- **D2. A peer does not load the host's save; it gets the host's registry, filtered on the host, so
  nothing arrives to be discarded.** Long form for the overview (the short form stays in
  `session_lifecycle.md` "Decisions that stand", and the overview points at it):
  - What a shipped save would carry and the peer would have to strip: the host's actor and its inventory,
    the `.scoc` (per-player Lua), the a-life registry chunk (info portions, relations, tasks, stats, which
    keep their own channels), every squad and every creature (which the peer holds only while the host
    has them online), and every player's m_data.
  - Per-player Lua data would then arrive opt-out, instead of through the allowlist and the manifest
    (`session_lifecycle.md`).
  - The cut leaves these out at the source: `filter_root` (`sync/xrr_world_rows.cpp`) drops id 0, every
    creature, every squad and break debris; the stream has no `.scoc`, no registry chunk, no m_data
    beyond each row's se sidecar.
  - The buffer load itself (`CALifeStorageManager::load(buffer)`) cannot be used either (D3).
- **D3. The seam is `new_game` plus rows, not the buffer load.** `CALifeStorageManager::load(buffer)`
  fails four ways: no actor in the stream, while every `on_register` dereferences `graph().level()`; an
  actor added mid-load is skipped by the `on_register` loop and its registry entry cleared; the spawn
  file must exist on disk and the registry chunk is mandatory; `xrr_on_alife_ids_restored(…, true)` would
  read a stale `<name>.xrr_peers`. `objects().load` clears the registry and would drop the actor
  (already in objects guide, Inside new_game; keep there).
- **D4. No host-side strip of off-level `client_data`.** The engine already drops it on the peer at
  `on_register`, by the same `keep_saved_data_anyway()` rule the host's own load applies; a host strip
  would save 13–20 KB zlib and add a second rule. (Objects guide states the behaviour; the decision
  and the size are **[missing]**.)
- **D5. No per-object pstor sidecar.** Statics have no persisted pstor in Anomaly (§2), so `client_data`
  without pstor is exactly what the host's own load produces. A sidecar would only track the host's
  *live* pstor. Not built; rejected as a refinement with no observed need.
- **D6. The peer world-init mutes stay.** A row-built peer still has fresh m_data, its own actor and no
  `.scoc`, so first-run mods still see a new game. Their results arrive as host rows, so un-muting them
  would duplicate content (`xrr_patch_peer_world_init.script`; the "one row per mod" rule is the
  `feedback-peer-mutes-share-one-patch` memory).
- **D7. Creatures follow the vanilla client rule** (hold an object only while the server has it online),
  not a per-level burst. **[in-guide: overview, The model]** — already there; keep.

## 4. Open items and where each goes

| Item (doc §"Open questions and risks") | Code confirms open? | Home |
|---|---|---|
| The consistency cut moves to `WORLD_CREATE`; joiner world-subscribed from then | closed: `xrr_level_send_world_create` (`net/xrr_net_send_level.cpp`) cuts, then `subscribe_world` | drop |
| Transfer: >512 KB message cap, buffer overflow silent | closed: 64 KB chunks, 16 MiB buffer cap checked up front, `send_failed` closes (`xrr_world_rows_send`) | drop (in guide) |
| The actor row | closed: actor from all.spawn inside `new_game` | drop (in guide) |
| Lua on load accepts host state (smart-terrain stubs) | closed for smart terrains (`init_npc_after_load` → `clear_job` nil-safe); other `se_*` bodies → plan ledger | plan ledger |
| Per-object pstor must ride with `client_data` | closed by D5 | Decision D5 |
| Breakable state in the entity; `se_projector`/`se_stmgun` keep `client_data` | closed (plan): a broken breakable is released; both scripts keep it | drop |
| Per-level share of differing statics; real join size | closed: the cut logs its per-level row and byte counts (`build_cut`) | drop |

Nothing from this doc goes to memory or code_issues.

## 5. Contradictions

- **CS1 status header.** Doc header: "Status: proposed · 2026-10-17. This is a direction, not a plan".
  Banner above it: "Implemented (PR 97)". Code: built. Settled by code; the header is history.
- **CS2 step-one scope "items, containers, world objects and anomalies … about 0.35 MB".** The doc
  itself corrects it; the cut also carries every static (`build_cut` writes every parentless root that
  `filter_root` keeps). Settled by code.
- **CS3 "`STATIC_RELEASED` goes" in step one.** Code: `STATIC_RELEASED` is the live voice for every
  offline parentless non-creature release, spawn-id objects, seed fixtures and held squads
  (`xrr_on_alife_entity_release`, `sync/xrr_alife_send.cpp`); only its join journal went. Settled by code.
- **CS4 "One spawn message … collapses `ALIFE_ENTITY_ONLINE`'s record, the `ITEM_SPAWN` variants".**
  Code: `ITEM_SPAWN` and `WORLD_OBJECT_SPAWN` remain for what rows never carry (player inventories,
  unsaved items, the NPC bolt, debris); `ALIFE_ENTITY_ONLINE` kind 0 remains for crows, phantoms and
  avatars. Settled by code; the guides already say so.

## 6. Drop list

Status header and banner, the "Measured: the naive channel" tables (the guide's "The stream" carries the
measured cut size), the line-number anchors throughout, "Join-time syncs this retires" (the plan's §5
retirement map, also history), "Open questions and risks", "Steps".

## 7. Code findings

(a) Wrong code comments: none in this doc's scope.

(b) Suspected defects: none.

## 8. Links to repoint (phase 3)

- `world_sync_overview.md` top paragraph links this doc and the plan for "measurements and design
  decisions" and "the stage-by-stage record". Both are deleted: replace with "Decisions" (in-page) and
  drop the plan sentence.
