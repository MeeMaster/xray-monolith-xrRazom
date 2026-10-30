# Ledger: docs/designs/architecture/xrr_world_connect_spawn_plan.md

Package W1, group G1. Targets: `docs/guides/world_sync_overview.md` and `world_sync_objects.md`.
Paths are relative to `src/xrGame/xrRazom/` unless they start with `src/` or `xrRazom/`. Read in full
in chunks; only what is still true and missing from the guides, and what is still open, is listed.
Creature-side stages (5, 6, model A) and the creature halves of 7b/7c/C1–C4 belong to W2/N; they are
routed in §4, not checked here line by line.

## 1. Verdict

**HISTORY** (confirmed). The plan is the build record of PR 97 (protocol 131 → 141). Every stage is
built and merged; its as-built mechanism is in the three world-sync guides. Delete after the facts
below land. It also links two deleted docs (`audits/shipped_host_save_considerations_2026-10-17.md`,
the join-barrier design): nothing to repoint, it goes.

## 2. Facts to fold (still true, checked against code)

**The cut and its transport** (`world_sync_objects.md` → The cut / The stream)

- **`BEGIN` drops the queued fixture traffic of the world it replaces**: `peer_begin`
  (`sync/xrr_world_rows.cpp`) calls `xrr::worldseed::peer_drop_pending`, which drops parked creation
  rows (`xrr::creationrows::peer_drop_pending`), pending se blobs and pending fixture mutations, and
  resets the post-load settle counter (`sync/xrr_world_seed.cpp`). **[missing]**
- **The DETACH cut's item m_data riders come from the loaded save.** The cut calls
  `xrr_capture_item_se_blob(id, /*for_cut*/ true)`; Lua `xrr_item_mdata_capture(id, for_cut)`
  (`xrRazom/gamedata/scripts/xrr_item_mdata.script`) reads the primed tables in a live session and,
  unprimed (inside the host's save load), `alife_storage_manager.get_state()`. **[missing]** (the guide
  says only "an item's declared m_data riders").
- **Send rate**: `SendRateMin` 256 KiB/s, `SendRateMax` 4 MiB/s, send buffer a 16 MiB cap, not an
  allocation (`net/xrr_net_sockets.h`, applied in `xrr_net_sockets.cpp`). Steam otherwise pins
  min = max = 256 KiB/s (~7.6 s per cut). The cut logs the live rate and both config values
  (`log_send_rate`: `cut -> peer N: … send rate … (config min, max), pending reliable …`).
  **[in-guide]** as "4 MiB/s send rate" — imprecise, see GW3; the log line **[missing]** from Logs.
- **The rtc9 dictionary byte.** `BEGIN` carries whether `$game_config$\mp\lzo-dict.bin` exists
  (not covered by the config fingerprint); the peer fails an rtc9 cut when the two machines disagree
  (`peer_end`, "rtc9 dictionary present on one machine only"). **[in-guide]** half ("whether rtc9's
  dictionary file is present"); the refusal **[missing]**.
- **Assembler bounds**: at most 4096 chunks, raw length at most 256 MB, a duplicate chunk fails the cut
  (`XRR_ROWS_MAX_CHUNKS`, `XRR_ROWS_MAX_RAW`, `peer_chunk`). **[missing]** (one line).
- **`xrr_rows_drop_chunk` is one-shot** (it resets to −1 after skipping, `xrr_world_rows_send`). A stale
  value in `user.ltx` still costs the first cut of the next session. **[in-guide: overview Debugging]**
  partly; "one-shot" **[missing]**.

**The peer build** (`world_sync_objects.md` → The peer build)

- **Story-id duplicates come from the host's `duplicate_story_id_crash 0`**, a `user.ltx` console var
  outside the config fingerprint; the build drops the duplicate instead of asserting
  (`xrr_peer_build_rows` comment and branch). **[in-guide]** for the drop; the cause **[missing]**.
- **The clock moves forward only.** `xrr_peer_build_begin` applies `host_ms − local` when positive,
  in `u32` chunks via `CALifeTimeManager::change_game_time`, because `game_sv_Single::alife()` is still
  null inside `new_game` (so `xrr_apply_clock_delta_ms` cannot be used). The time factor stays at the
  world step. **[in-guide]** "moves the a-life clock to the host's"; forward-only and the null reason
  **[missing]**.
- **A superseded building boot aborts.** When a newer `LOAD_LEVEL` is held or queued ahead of
  `WORLD_CREATE`, a building boot aborts (`boot_abort_superseded`, `net/xrr_net_level_change.cpp`),
  requeues the newest `LOAD_LEVEL` and what followed it at the front, and the menu's join pump starts
  the newer boot. A ChangeLevel reload (no build) proceeds. **[missing]** (the guide says only that a
  `WORLD_ROWS` behind a held `LOAD_LEVEL` is deferred with it).
- **A malformed `WORLD_CREATE` head ends the session** with a reason (`xrr_await_world_cut` →
  `boot_abort_no_cut`). **[missing]** (one clause).
- **Release-build reason for "drop whole subtrees"**: see the design ledger §2.

**Creation rows** (`world_sync_objects.md` → Runtime creations)

- **No level filter.** `xrr_on_alife_object_added` records every new entity; `skip_reason` has no level
  test. Off-level creations reach every world-subscribed peer and register offline there (see the
  U row in `memory_W1_connect_spawn.md`). **[missing]** as a stated rule.
- **The row's client-flags tail is read off the live client object at write time**
  (`xrr_creation_row_flags`, `sync/xrr_item_facts_host.cpp`), and the drain runs before a fresh
  creation's client object exists. So a fresh creation's tail is almost always 0; a pin or torch set
  later travels as `ITEM_STATE` (`FIXED` / `ATTACHED`) into the same client-flags queue. **[missing]**
- **The suppression ledger excludes, it does not skip.** `xrr_world_item_route` returns false only for a
  spawn already announced elsewhere ("announced elsewhere"); otherwise it pops the dropping peer's conn
  and the entry is sent to every other peer alone (`send_single`). **[guide imprecise]** ("withheld
  sections, suppressed echoes … keeps the host's echo of a peer's own drop away from that peer" — true,
  but the row is not skipped).
- **The drain gives up its queue when no peer can take it**: no session, no peers, no level, or no
  world-reachable peer clears `s_pending` (`xrr_creation_rows_host_tick`). **[in-guide]** ("Nothing is
  sent when no peer is world-subscribed"); that the queue is *cleared*, not kept, **[missing]**.
- **Spawn into an online parent drops a child whose parent was refused.** `Process_spawn` returns null
  for a missing parent (`src/xrGame/xrServer_process_spawn.cpp`), so `spawn_entry_online` logs
  `child row … not spawned — spawn failed` and goes on. (Plan 7b-3 residual N7, safe.) **[missing]**,
  optional.

**Releases**

- **Peer `STATIC_RELEASED` also forgets squad-row state** (`xrr::squadrows::peer_forget`, in
  `xrr_handle_static_released`). **[missing]** from the forget list.
- **A host `STATIC_RELEASED` also goes for a held squad** (`xrr::squadrows::host_held`). See GW1.

**Decisions** (overview Decisions section, beside the design ledger's D1–D7)

- **D8. Debris stays off rows.** The host decides per piece whether it is saved, and only at the next
  `ClientSave`: `NotificatePart` gives a piece `SetAutoRemove` (`CPHSkeleton::SetAutoRemove` →
  `SetNotNeedSave`) only if its visual has an autoremove section. A creation row written before that
  would arrive as a saveable record; its `source_id` would hide the piece on the peer; a split copy
  would need `flSpawnCopy` stripped and a per-index split bone. Vanilla MP treats debris the same way
  (broadcast, never persisted). **[in-guide: overview Not rows + objects Outside the rows]** in short;
  the three reasons **[missing]**.
- **D9. `rtc` by default, PPMd never.** `rtc` (LZO1X-1) compresses a 6 MB cut in ~15 ms against ~500 ms
  for `rtc9`, for ~17 % more bytes. xrCore's PPMd is the 32-bit variant (`UNIT_SIZE` 12, two 8-byte
  pointers in an x64 `PPM_CONTEXT`) and faulted on the first live cut. **[in-guide: objects, The stream]**.
- **D10. The cut is checked up front, never paced.** An outbox could not help: `WORLD_CREATE` and every
  `send_rpc_to` would overtake it, and no host tick runs during a DETACH load. **[missing]** (the
  check is in the guide; the rejected alternative is not).
- **D11. The cut's codec comparison was removed** once it settled D9; left in, every session's first
  join would pay a `rtc9` compression. Drop (history), unless the writer wants it as one clause.
- **D12. `PHYS_IMPULSE` stays Ready** (`send_rpc_all`, `sync/xrr_physics_sync.cpp`): transient, it would
  replay late over the row pose. **[missing]**; belongs in the objects guide next to the reach rule.
- **D13. Identity or nothing; the snapshot carries no item list** (the user's two rules, 7b-3).
  **[in-guide: overview Rules + objects Boxes]**.
- **D14. A heli is a row because it is born `flSwitchOffline` off** (online at any range while its level
  is current). **[in-guide: objects, Classes with their own rules]**.

## 3. Open items and where each goes

| Item | Source in plan | Code confirms open? | Home |
|---|---|---|---|
| Per-entry park for an `ITEM_STATE` behind a parked creation row (class B / S6) | 7b-2 deferred, P2 | yes: `xrr_handle_item_state` refuses; no park on `ParkedEntry` | guide known gap (present: "Item state before its row lands") |
| G1: state applied to an online CSE with no client object loses client-only fields | P2, C5 | yes: `online_without_client` census only | guide known gap (present) |
| N4 host half: state held back for a queued row is never sent if the drain skips it | 7b-2, P2 | yes (no resend path in `xrr_creation_rows_host_tick`) | guide known gap (present) |
| `peer_forget` matches only an entry's root: a child released while its entry is parked still registers | 7b-2 | yes: `xrr::creationrows::peer_forget` compares `it->id` only | guide known gap **[missing]** |
| N5: the dropper's exclusion is popped even when the entry is then not written (no rows, over the cap) | 7b-2 | yes: `skip_reason` → `xrr_world_item_route` pops before `xrr_write_creation_rows` / `entry_fits` | guide known gap **[missing]** (minor) |
| The root's own flags are not queued when the peer already holds the root | 7b-2 | yes: the "already held" branch of `apply_entry` queues children only | guide known gap **[missing]** (minor) |
| The cut's deferred item se blobs may overwrite an `SE_DATA` applied in the first live frames | P2 "open, outside P2" | plausible: `xrr::worldseed::defer_blob` replays after the world goes live; not traced to a loss | guide known gap **[missing]**, †-worded |
| A ground `ITEM_SPAWN` on a claim wait is dropped | P2 | yes: `spawn_ground_copy` → `spawn_copy` with no `waits` out-param | guide known gap (present) |
| A host-actor item put into a box between the cut and ready may be lost on the joiner | P2 | not traced | guide known gap (present) |
| `ITEM_MOVE` carries no section: a move can move a stale copy of a different item at a recycled id | stage 4 "Not done" | yes: `item_move_payload` = id, dest, placement | guide known gap **[missing]** (item facts) |
| Joiners and attached props: creature rows carry no attach tail; a torch lit before a join may stay off | P2 | yes: `xrr_write_creature_rows` writes no flags byte | W2 (`world_sync_creatures.md` known gaps) |
| Heli residuals: peer helis run their own movement briefly at session end (N6); `se_heli:on_unregister` may run one `xr_logic` setup on a peer release (N7) | 7c | not checked in code (cosmetic) | objects guide known gaps, one line, †-worded |
| A heli exploded while not destroyed: the joiner's copy may loop the broken sound | stage 3 | not checked; `HELI_SPAWN` replay it described is gone (7c) | drop (superseded by 7c's rows + `HELI_STATE` dead flag) |
| Engine mints under mirrors: `CSE_ALifeMonsterBase::on_spawn` (`src/xrGame/alife_monster_base.cpp`) is ungated; `spawn_supplies` is gated only inside the build (`xrr_peer_world_build_active`, `alife_object.cpp`, `alife_trader.cpp`) | 7b-3a | yes, ungated; whether a peer path calls them at runtime not traced | W2 (creatures guide known gaps or code_issues after a log check) |
| `mirror weapon arm timeout` burst after a load stall | C4 | not checked | N / W2 |
| Unmuted first-run mods on the peer: `TB_Remove_Bugged_Stashes`, Fair Fast Travel (`fft_restrictors_spawned`), the release half of ZCP `item_removal_done` | §4 | yes: none is muted in `xrr_patch_peer_world_init.script` (grep finds none of the three) | G (`gamma/INVESTIGATION_RESULTS.md`), and a pointer in the overview D6 |
| Why `host_owns()` excludes ground items | §4 | the code says "deliberately" (`sync/xrr_entity_release.cpp` `host_owns`) without a reason; helis are now covered via `s_row_owned` | OPEN-ask-user (C1 in contradictions) |
| Other `se_*` `STATE_Read` bodies that dereference ids absent from the rows | §4 | none found by the plan; not re-swept | drop (no evidence; smart terrains tolerate it) |
| P3: task-text functor failure log with no rate limit (2,665 lines on one peer) | 7b-3 C | yes: `xrr_patch_task_guards.script` `printf("![xrRazom][quest] %s functor threw …")` is unbudgeted | code_issues row (proposed, Q's area) |
| `PLAYER_STATE: no avatar` noise while the join bulk applies | memory, 7b-1 A | yes: `resolve_dummy_object` (`net/xrr_rpc_player_sync.cpp`) logs `… no avatar for peer=…` unbudgeted | memory (player domain) or code_issues low |
| Closed by the code (drop): real GNS send rate, host hitch, building boot with no cut (aborts), DETACH cut item m_data (§2), lease windows after the frontier, `CONTAINER_SNAPSHOT` send failure (message gone), offline ground-item release (7a `STATIC_RELEASED`), X10 timer (C5 census, 0 `EXPIRED` in six sessions) | §4, stages | closed | drop |

## 4. Contradictions (plan vs code) and guide-wrong items found while checking

Guide-wrong items (GW*) are what the code contradicts in the *current guides*; the index is in
`contradictions_W1_G1.md`.

- **GW1** `world_sync_objects.md` Releases: "Squads send nothing, because the peer holds none." Code:
  `xrr_on_alife_entity_release` sends `STATIC_RELEASED` for a squad the host has sent a row for
  (`held_squad`, `xrr::squadrows::host_held`), and the peer forgets its squad row on it. The overview's
  message map says this correctly. Settled by code; replace the sentence with "a squad sends
  `STATIC_RELEASED` only if the host sent a peer its row (see the creatures guide)".
- **GW2** `world_sync_objects.md` Releases, peer forget list: lacks `xrr::squadrows::peer_forget`.
  Settled by code (incomplete, not wrong).
- **GW3** `world_sync_objects.md` The stream: "It reaches a peer in about a second at the 4 MiB/s send
  rate." Code: 4 MiB/s is `SendRateMax`; the floor is 256 KiB/s and GNS's estimator picks the rate
  (`net/xrr_net_sockets.h`). The measured transfer was 841 ms when the estimator reached the max.
  Settled by code: reword to "up to 4 MiB/s (GNS's estimator picks the rate between 256 KiB/s and
  4 MiB/s); measured ~0.8 s for 1.3 MB".
- **GW4** `world_sync_overview.md` message map, `WORLD_CREATE`: "The id lease and the host clock".
  Code (`xrr_level_send_world_create`): also the time factor, the faction, the health (0 = the death
  mark), the peer's m_data body and `mdata_at`, and the gear (money, inventory, equipment, quick slots,
  lights) when PeerDb has some. Settled by code (incomplete).
- **GW5** `world_sync_objects.md` creation-row skip table, last row, "the suppression ledger keeps the
  host's echo of a peer's own drop away from that peer": the drain does not skip such a row, it sends it
  to every peer except the dropper (`send_single` with `exclude_conn`). Only an item whose spawn was
  announced elsewhere is skipped. Settled by code; split the row.
- **GW6** `world_sync_overview.md` top paragraph points at the two designs for measurements, decisions
  and the stage record. Both are deleted by W1: repoint to the overview's new Decisions section.

Plan-vs-code (history the guide must not inherit):

- **CS5** plan §2 Transport: "Reuse `JOIN_WORLD_SEED`; do not mint a slot", "4 MB buffer", "No pacing:
  ~1.8 MB fits the 4 MB buffer". Code: own slot `WORLD_ROWS` (`net/xrr_msg_table.h`), 16 MiB buffer.
  Settled by code.
- **CS6** plan §2 Peer assembly: `take_boot_cut` "removes every `JOIN_WORLD_SEED` …". Code: it removes
  `WORLD_ROWS` only (`XrrRpcDispatcher::take_boot_cut`). Settled by code.
- **CS7** plan stage 1 as built: "A cut that would overflow (pending + packed + 256 KB > 4 MB) sends
  `BEGIN` and `END` only". Code: it closes the connection (`send_failed`, buffer 16 MiB). Settled by code.
- **CS8** plan §1/§2: `peer_prepare_world_ids(true, …)`, frontier capture. Code:
  `peer_prepare_world_ids("peer build (rows)")`; the frontier plumbing is gone. Settled by code.
- **CS9** plan 7b-3 as built: "The mirror claim and the stash anchor call the claim with
  `spawns_online = false`". Code: the stash anchor no longer claims (7c: `sync/xrr_pda_stash.cpp` has no
  `xrr_claim_host_id`). The guide already says "The peer never spawns or claims a stash object".
  Settled by code.
- **CS10** plan C5 / P2 tests and memory: "the pending item props timer has not fired since creation
  rows landed" (guide known gaps) vs the §6 I-row's "X10's 116 expiries". Record: C5's census is 0
  `EXPIRED` in the six sessions from 7b-2 on (55/32/6 before); the 116 predate creation rows (X10 memory,
  2026-10-01). Not a contradiction in time; whether any `EXPIRED` was logged after 2026-10-22 is a log
  question → OPEN-ask-user (the I-row asked the same).

## 5. In-game test status claimed by the plan

- Tested in-game: stages 1–4, 5 (model B), 6 narrow fix, 7a, 7b-1, 7b-2, 7b-3, 7c, P2 (session A), the
  pre-PR cleanups (session A). Merged as PR 97 (memory: 46beba366).
- Never run per the plan's own lists: a same-level ChangeLevel with a peer, a second peer joining
  mid-session (stage 1–3 "not yet run"), NPC pickup in the join window, an online peer heli under a host
  teleport (guide has it). Ask the user in the package batch whether any of these has since been seen.

## 6. Drop list

Status block, protocol numbers per stage, every session narrative and log path, the review file names
(`side-session-notes/…`), measurement tables, every "Checked against the code" sub-plan, the retirement
map (§5), stage tests, line-number anchors.

## 7. Code findings

(a) Wrong code comments:

| File | Site | Was | Proposed |
|---|---|---|---|
| `src/xrGame/alife_simulator_base.cpp` | above `xrr_on_alife_entity_release(abstract)` in `CALifeSimulatorBase::release` | "xrRazom: creature-release seam (Stage C). True teardown of a mirrored NPC / monster / crow — broadcasts ENTITY_RELEASED so peers GE_DESTROY the mirror. Filters to creatures internally; no-op on peer / solo / for items." | "xrRazom: the release voice. The host sends ENTITY_RELEASED for a creature and STATIC_RELEASED for a parentless or spawn-id non-creature or a held squad; both roles forget per-id state." (It is not creature-only, not a no-op on a peer, and "Stage C" is a dev-process label.) |
| `sync/xrr_world_seed.cpp` | above `xrr_is_break_spawn_debris` | "… carry a source_id until a save load clears it. The host decides only at that save whether a piece is kept …" | "… carry a source_id until the next save clears it (`CSE_PHSkeleton::load`, run by `ClientSave`). The host decides only at that save whether a piece is kept …" (The clear is the save's `net_Save` → `load`, not a save load.) |

(b) Suspected defects: see the proposed rows in `memory_W1_connect_spawn.md` §4 (the split-copy ghost,
the despawn request, the task-text log flood).
