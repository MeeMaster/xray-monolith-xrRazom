# Ledger: docs/audits/shipped_host_save_considerations_2026-10-17.md

Package S, proposed target `docs/guides/session_lifecycle.md` decisions ("why the peer doesn't load
the host save").

## 1. Verdict

**MOVE → one decision paragraph, then delete.** The audit is investigation notes dated five days before
connect-spawn (PR 97, `WORLD_ROWS`) shipped. Its "directions worth thinking about" were largely what got
built: the host ships save-format rows (`Spawn_Write` + `UPDATE_Write`) of only what the peer keeps,
filtered on the host (`sync/xrr_world_rows.cpp`), and the player half comes from PeerDb. What survives is
the *why-not* of loading the host's `.scop`/`.scoc` whole.

**Home — needs the governing session's call:** the same decision is already recorded as decision 2 of
`docs/designs/architecture/xrr_world_connect_spawn.md` ("Filtered on the host, so nothing arrives to be
discarded. This is the difference from shipping the save"), which package W1 is folding (ABSORBED) into
`guides/world_sync_overview.md`. The decision should land in exactly one guide. Recommendation: put it
in `world_sync_overview.md`'s decisions (it is about how the world arrives) and give
`session_lifecycle.md` "Saves" a one-line pointer ("A peer never loads the host's save; why: …").
Tell W1 so it is not dropped or written twice.

## 2. Facts to fold

Only the decision's supporting facts; each re-checked.
- The host's alife save is `.scop` + `.scoc`; the `.scop` passes through a `CMemoryWriter`
  (`src/xrGame/alife_storage_manager.cpp`, `CALifeStorageManager::save`). **[missing]** (only as
  supporting detail).
- The engine resolves the Lua storage loader by name, `alife_storage_manager.CALifeStorageManager_load`
  (`alife_storage_manager.cpp`, `script_engine().functor(...)`). **[missing]**; supporting detail for
  "per-player Lua would arrive opt-out".
- A save load is file-based: the spawn registry asserts the file exists (`R_ASSERT(FS.exist(game_name))`,
  `src/xrGame/alife_spawn_registry.cpp`, `CALifeSpawnRegistry::load`). So a shipped save would have to be
  written to disk before `StartGame`. **[missing]**.
- Avatars never enter a save (`flCanSave = FALSE` at spawn, `player/xrr_peer_proxy.cpp`; and
  `CSE_ALifeCreatureActor::can_save()` honours it). **[in-guide: Saves]**.
- Leased and gear ids are generator reservations, not saved objects. **[in-guide: Ids in a session]**.
- A host save runs synchronously and calls every mod's save hooks (the audit measured `save_state` at
  51–70 ms on GAMMA). Measurement, not checkable statically; keep only as "a save per join would hitch
  the host", if at all.
- The audit's "4–7 MB on GAMMA (4.15 MB `.scop` + 2.65 MB `.scoc`)" vs the cut's measured 1.47–1.76 MB
  LZO (connect-spawn design): measurements, not re-checkable; fine to quote once as the size argument.

## 3. Decisions worth keeping

- **A peer does not load the host's save; it receives the host's registry as filtered save rows.** A
  shipped save would carry, and then need stripped on arrival: the host's actor at id 0 and its
  inventory, the host's id-0 registry rows, the host's actor pstor and every per-player m_data, and
  every squad and creature, whose offline a-life must not run on a peer. Filtering on the host means
  nothing arrives to be discarded.
- **Opt-in over opt-out for per-player Lua data.** Today manifests list what crosses (the pstor
  allowlist, the m_data manifest). A shipped `.scoc` would invert that into "filter everything that
  arrived", the riskier default with ~577 mods.
- **World state and player state are split:** the world comes from the host, the player from PeerDb,
  whatever the transport. (The guide states the PeerDb half; the "split" as a principle is new.)
- Not pursued, recorded as an open idea only: shipping the file the host just loaded at a DETACH
  (no cut, no hitch) to measure transfer/load cost. Not a gap; drop unless the user wants it kept in
  memory.

## 4. Open items / known gaps

| Item | Code confirms open? | In-game status claimed | Home |
|---|---|---|---|
| "Ship only what the peer keeps" / "a generic diff from the save machinery" | built: the cut (`WORLD_ROWS`, `sync/xrr_world_rows.cpp`); creatures still ride the online edge, not rows | — | none (built) |
| `xrr_mirror_spawn_cse_blob.md` (mirrors from host CSE blobs) | still `proposed` | — | stays a design (not this package) |
| DETACH ships the loaded save as an experiment | never built | — | drop (or memory, user's call) |

## 5. Contradictions (prefix CS)

- **CS8 transfer limits.** Audit: "No chunking exists … 4 MB send buffer". Code:
  `XRR_NET_SEND_BUFFER_BYTES = 16 * 1024 * 1024` (`net/xrr_net_sockets.h`), and the cut is sent in
  chunks (`WORLD_ROWS` BEGIN / row chunks / END, `sync/xrr_world_rows.cpp`, `log_send_rate`). Audit stale;
  code right. Do not carry the old numbers.
- **CS9 claim location.** Audit: `claim_host_id` at `xrr_mirror_spawn.cpp:381-407`. Code:
  `xrr_claim_host_id` lives in `sync/xrr_mirror_map.cpp` (called from `mirror/xrr_mirror_spawn.cpp` and
  `sync/xrr_host_row.cpp`). Stale anchor only.
- **CS10 reconcilers.** Audit lists the static live set, sweeps, the static id table, the world seed at
  join, frontier capture and the snapshots as today's layer. Those are retired by connect-spawn
  (W1's ledgers own the details); `STATIC_RELEASED` is still a slot in `net/xrr_msg_table.h` — whether
  it is still sent is W1's question, not checked here.

## 6. In-game test status

None claimed (investigation notes).

## 7. Drop list

- The whole "why it looks attractive" list of reconcilers a save would retire (retired anyway).
- The cost table (actor strip seam `Level_start.cpp`, offline squad freeze, mirror adopt-in-place,
  consistency cut, transfer, hitch) beyond the two decisions above; its anchors carry line numbers and
  several numbers are stale (CS8, CS9).
- The "directions" section (built, or a proposed design elsewhere).
- Status line and the origin story (the static-id shift bug).

## 8. Code findings

None.

## 9. Stale claims in other docs

- `docs/designs/architecture/xrr_world_connect_spawn.md` links this audit in its header; W1 must drop
  or repoint that link when it folds the design (phase 3 check).
- `docs/designs/architecture/xrr_world_connect_spawn_plan.md` also links it (HISTORY doc, goes anyway).
