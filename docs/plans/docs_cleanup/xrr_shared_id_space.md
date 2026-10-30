# Ledger: docs/designs/ids/xrr_shared_id_space.md

Package W1 (group G3), targets `docs/guides/world_sync_objects.md` "The claim" + `docs/engine/alife-objects-ids.md`
§Ids. Lease facts belong to `docs/guides/item_sync.md` "The lease" (package I, done): named here, not re-folded.
Paths relative to `src/xrGame/xrRazom/` unless stated.

## 1. Verdict

**ABSORBED → `world_sync_objects.md` "The claim" + `engine/alife-objects-ids.md` §Ids** (confirmed). The design is
a wave-by-wave record (Waves 0–6) whose end state is built: one id space owned by the host, the peer adopts host ids
(`xrr_claim_host_id`) and mints only its own items from a host lease. Most of its mechanism text is superseded by
later work: the bounded `tfGetID` window, the virgin-frontier report, the mirror_map translation layer
(`xrr_mint_mirror`, `xrr_mirror_map_record`, `xrr_wire_id_from_local`), the adopt-fallback counter
(`s_fallbacks_this_entry`, `WORLD-BUILD DIVERGENT`), `STATIC_LIVE_SET` and the `[spawn]`-children sweep, the mint census
(`xrr_note_fresh_id_mint`), the creature sync-uid — none exists (grep). What the guides lack is small: a handful of
engine primitives, three claim details, and the why-not decisions.

## 2. Facts to fold

Engine doc (§Ids):
- **xrRazom: the requested-id spawn.** `CALifeSimulatorBase::spawn_item(..., u16 xrr_requested_id = 0xffff)`
  (`alife_simulator_base.cpp`, declared in `alife_simulator_base.h`) sets `abstract->ID =
  PerformIDgen(xrr_requested_id)`; `0xffff` is the vanilla fresh mint, any other value reserves exactly that id (the
  caller has probed it). Every peer host-id spawn uses it (`xrr_spawn_item_with_snapshot`,
  `sync/xrr_item_snapshot.cpp`; `MirrorRegistry::create_mirror_cse`, `mirror/xrr_mirror_spawn.cpp`). **[missing]**
- **xrRazom: occupancy probes.** `CID_Generator` (`id_generator.h`) gains const probes only: `bIsFree`,
  `uBlockUsedCount`, `uUsedCount`, `uUsedBlockTop`; `xrServer` exposes them as `xrr_id_is_free`,
  `xrr_id_block_size/count`, `xrr_id_used_count`, `xrr_id_used_block_top`, `xrr_id_block_used_count` (`xrServer.h`).
  The engine doc names only `xrr_id_is_free`. `xrr::idspace::log_high_water` (`core/xrr_id_space.cpp`, called from the
  two host session starts in `net/xrr_net_manager.cpp`) logs live / max_id / used, free blocks, longest free run and
  a block-fill histogram. **[missing]** (one sentence; item_sync's gap "the census samples only at session start" is
  this function).
- **Vanilla: the tail block is short.** `[0, 0xFFFE]` in 256-id blocks gives 256 blocks; the last holds 255 ids
  (`CID_Generator::tfInitialCount`). **[missing]**, optional.
- **Vanilla / measured: a mature save touches every block.** Free space stops being a tail once allocation has
  wrapped: on two long campaigns every one of the 256 blocks held a live id (~34.7k live, ~53 %), and no block was
  empty, while a fresh world holds ~21.5k. So nothing can reserve the peer a *range* of the host's space at block
  granularity. Measured with `log_high_water` (2026-07), not re-measured. **[missing]** — as the reason under the
  lease decision (see §3), not as a standalone fact.
- The exhaustion discriminator (`Not enough IDs` vs `Requesting ID has already been used!`), `HOST_ID_RESERVE` and the
  `FreeID(id, 0)` reuse order are already queued for the engine doc by package I (`closeout_I.md` (f), owner E). Do
  not restate.
- Already in the engine doc and correct: one id space owned by the server, `PerformIDgen` requested path, slow reuse
  by block stamp, `vfFreeID` unchecked, reservation per generator instance, online↔offline keeps the id, lease draw in
  `PerformIDgen`, wire sentinels. **[in-guide: Ids]**

`world_sync_objects.md` "The claim":
- **A squatter already being released counts as freed.** `xrr_release_squatter` (`sync/xrr_entity_release.cpp`)
  returns true at once for `xrr_release_in_flight(id)`. **[missing]**
- **`xrr_client_slots_clear` waits on more than the old object:** it is false while `net_Find(id)` resolves, while
  `Level().PostponedSpawn(id)` holds the id, or while any child of the CSE still has a live client object
  (`sync/xrr_entity_release.cpp`). **[missing]** (guide step 4 says only "an old client object").
- **`xrr_adopt_host_id` destroys the orphan client object** (`xrr_destroy_client_object`) before returning the id,
  because an online release frees the id but only queues the old object's `GE_DESTROY` and a left-over exportable
  object would be read as the adopted class (`sync/xrr_mirror_map.cpp`). **[in-guide: The claim]** (step 3) — the
  why is missing, one clause.
- **The squad row is a claim caller.** `xrr::squadrows` `create` (`sync/xrr_squad_rows.cpp`) calls
  `xrr_host_row_claim_id(a, s)` (not `spawns_online`) before linking members; a claim that waits parks the row
  (`park`), any other refusal discards it with `squad row id=… not registered`. **[guide wrong: The claim caller
  table]** — the table omits it. (Squads are W2's guide; the claim table is W1's.)
- **The mirror record retry** is `MIRROR_CLAIM_RETRY_MS` = 5000 (`mirror/xrr_mirror_spawn.cpp`, `keep_retrying`), logs
  `mirror claim waiting` / `mirror claim gave up`. **[in-guide: The claim]** (caller table, "retried for 5 s").
- **`xrr_resolve_host_id`** survives as a bare `Level().Objects.net_Find` (`sync/xrr_mirror_map.cpp`), with three
  callers (`sync/xrr_destroyable_sync.cpp`, `sync/xrr_physics_sync.cpp`, `sync/xrr_telekinesis_sync.cpp`).
  **[missing]**, one line at most (or inline it later — not a doc matter).
- **A different registered entity at a host id is a missed release.** The host releases an id before re-minting it on
  the same ordered stream, so a peer that meets another entity at a mirror's id tears it down and logs `mirror stale
  teardown` (`MirrorRegistry` claim path, `mirror/xrr_mirror_spawn.cpp`). **[missing]** — fits the overview's
  "One ordered stream" list as one more reliance.

`item_sync.md` "The lease" (package I's guide; listed so the writer can decide, not folded by W1 without the
governing session):
- **Reserve at grant.** `peer_apply_lease_grant` (`core/xrr_id_space.cpp`) reserves every granted id in the local
  generator on receipt, probing first; a taken one is dropped with `lease grant: id N already taken locally —
  dropped`. A draw (`xrr_lease_draw`) pops an already-reserved id without touching the generator. **[missing in
  item_sync]**
- **The first lease rides the `WORLD_CREATE` head** (`xrr_read_world_create_head`, `net/xrr_net_send_level.cpp`);
  `ID_LEASE_GRANT` carries refills and the `CLIENT_READY` fallback only (`net/xrr_msg_table.h` row comment). It is
  stashed (`peer_stash_lease` / `peer_stash_queued_lease`) and applied by `peer_prepare_world_ids` before the world's
  first fresh mint; the await step's copy refuses a second stash. **[in-guide: item_sync The lease]** for the inline
  mint; the stash/no-double-stash **[missing]**, optional.
- **Refill:** one in flight; wanted = `LEASE_INITIAL` − pool size; the host clamps to its free capacity
  (`host_refill_lease`), and `xrr_handle_id_lease_refill` trusts the sending connection, not the payload netid.
  **[missing in item_sync]** (the "refill at half" is in).
- A drained-pool mint before the first grant is silent: `xrr_lease_draw` logs `lease pool DRY` only once
  `s_peer_pool_granted_total` is non-zero. **[missing]**, known-gap material if anywhere.

## 3. Decisions worth keeping

For `world_sync_objects.md` (a short Decisions block beside "The claim"); the lease ones point at `item_sync.md`:
- **Identity or nothing, no translation map.** The early model minted fresh peer ids and recorded host↔local pairs
  (`xrr_mirror_map`); every per-domain send then needed a translation, and a fallback mint at a taken id became a
  permanent mapped object. Adoption makes the wire id the local id; the map and its fallback are deleted. (item_sync
  "No renumber-and-announce, no persistent translation map" covers the item half; this is the general rule.)
- **No partition of the id space; the host mints individual ids instead (the lease).** A fixed boundary died because a
  mature save has wrapped the whole range; a negotiated band died because no block is empty (§2 measured fact). The
  host's own generator hands out individual free ids, each reserved on both sides by construction. → `item_sync.md`
  Decisions, beside "Lease 512".
- **Never re-key a live peer item** (free its host id, re-register under another): it touches the server entity map,
  the a-life registry and the `CObject` id of an online object. Transfer, don't destroy (item_sync "Possession is a
  parent transfer"). **[in-guide: item_sync]**, no action.
- **Creatures adopt host ids too; recycling is guarded by invariant, not a second key.** The sync-uid (a second
  identity key per mirror) was deleted with creature adoption. The host is the only minter and releases before it
  re-mints, adoption is verified at spawn, and a different entity at a mirror's id is torn down and logged. → W2's
  `world_sync_creatures.md` if it lacks it (not checked by G3).
- **Death-drop as a move, not destroy-then-adopt.** Releasing the stale occupant inside the ground spawn would have
  zeroed the fallback count without the move verb; rejected as one more guard on a hand-rolled ownership change.
  Today's claim releases squatters, but every caller first runs its own same-section link, so the claim never meets
  the copy it would create. **[in-guide: The claim]** ("The claim has no present outcome").

## 4. Open items

| Item | Code confirms open? | Home |
|---|---|---|
| Multi-peer lease capacity "a three-player question" (§8.1, at 2048 ids) | moot: the lease is 512 (`LEASE_INITIAL`), item_sync Decisions records the measured draw (6–40 per entry) | drop |
| Released-statics re-mint dependency (§3.3.3) | closed: `STATIC_RELEASED` + rows; the session-scoped join replay is gone with rows (grep `released_statics`: none) | drop |
| Stale unreliable packets hitting a successor at a recycled id (§3.5) | general rule already in engine doc "Deferred and id-keyed queues" (fingerprint) | drop |
| `randF` 1-in-32768 `[spawn]` skip (§8.3) | still vanilla on the host; the peer no longer builds from all.spawn | engine doc has the fact; decision in `xrr_static_id_table.md` ledger |
| Silent local mint before the first lease | yes (`xrr_lease_draw`) | item_sync known gaps (Ids), optional |

## 5. Contradictions

- **SI1 lease size.** Doc §7/§8.1: shipped at 2048, refill at 25 % (later 50 %). Code: `LEASE_INITIAL = 512`,
  `REFILL_AT = LEASE_INITIAL / 2` (`core/xrr_id_space.h/.cpp`). Settled by code; item_sync already says 512.
- **SI2 lease carrier.** Doc header / §3.3.4 / §7: the lease rides `LOAD_LEVEL` (earlier `CLIENT_READY`). Code: the
  `WORLD_CREATE` head (`xrr_level_send_world_create` → `host_mint_lease_inline`); `ID_LEASE_GRANT` only for refills
  and the `CLIENT_READY` fallback. Settled by code. Two code texts still say LOAD_LEVEL (see code comments below).
- **SI3 virgin frontier.** Doc §3.3.4: `CLIENT_READY` carries `u16 virgin_frontier_block`, host mints above it with a
  bounded `tfGetID(0xffff, lo, hi)`. Code: no frontier field (grep `frontier` in `net/`: none) and no bounded
  overload in `id_generator.h`; the host mints with plain `PerformIDgen(u16(-1))` (`host_mint_into_lease`). Settled
  by code: the peer's world is the host's rows, so any host-free id is peer-free.
- **SI4 statics identity.** Doc §2 / §8.3: statics match because both build all.spawn; three guards
  (`all.spawn` fingerprint, `STATIC_LIVE_SET` + sweep, `WORLD-BUILD DIVERGENT`). Code: the peer builds no statics from
  all.spawn (`xrr_peer_build_begin` keeps only creature spawn points); `STATIC_LIVE_SET` and the alarm are gone; the
  spawn fingerprint survives in HELLO (`xrr_local_spawn_fingerprint`, `net/xrr_net_handshake.cpp`, already in
  `session_lifecycle.md`). Settled by code.
- **SI5 mint-site table (§6).** Doc: adoption-routed sites in `xrr_world_items.cpp`, `xrr_heli_sync.cpp`, mirror
  weapon / npc inventory / torch mint locally. Code: `xrr_world_items.cpp` is gone (item facts,
  `sync/xrr_item_facts_peer.cpp` `spawn_copy`), helis ride rows, mirror weapons are never minted
  (`MirrorRegistry::spawn_weapon_entity` refuses), the torch mint is gone (`mirror/xrr_mirror_torch.cpp` spawns
  nothing). Settled by code; current census in `peer_local_minting_audit_2026-09-13.md` ledger.
- **SI6 host QuickLoad lease.** Doc §3.3.4: drop all lease records at `xrr_on_alife_load`. Code: re-taken in the
  rebuilt generator (`host_reserve_lease_records_after_load` from `xrr_on_alife_ids_restored`). Settled by code; the
  doc's own header says so, and item_sync describes it.
- **SI7 creature identity.** Doc §5/§9: NPC mirrors keep the sync-uid, out of scope. Code: creatures adopt host ids
  through `xrr_claim_host_id` (`MirrorRegistry` claim, `xrr_host_row_claim_id`); no uid maps
  (`m_host_to_client` etc.: none). Settled by code (Wave 5, W2's source).

## Code comments (list only, not edited)

| File | Site | Was | Proposed now |
|---|---|---|---|
| `core/xrr_id_space.h` | `host_mint_lease_inline` | "Returned for LOAD_LEVEL to carry instead of sent" | "Returned for WORLD_CREATE's head to carry instead of sent" |
| `core/xrr_id_space.h` | `LEASE_INITIAL` | "The initial grant alone must cover a join drain: a refill requested during it rides the same reliable FIFO and lands only after the drain." | "The first grant must cover a world entry's own mints: a refill asked for meanwhile rides the reliable lane behind the join bulk." (the drain's mirror mints no longer draw the pool) |
| `net/xrr_rpc_join.cpp` | `handle_client_ready`, before `host_grant_lease` | "Before the join drain, so its mints draw the pool. A re-grant would free the ids the peer holds." | "A peer whose WORLD_CREATE carried no lease gets one here; a re-grant would free the ids it holds." |
| `net/xrr_rpc_join.cpp` | same, log text | "already holds its LOAD_LEVEL lease — CLIENT_READY grant skipped" | "already holds its WORLD_CREATE lease — …" (item_sync quotes the old text: change both or neither) |
| `xrServer.h` | above `u16 xrr_lease_draw();` | "xrRazom (shared ID space, Wave 1): …" | drop "Wave 1" (dev-process label) |

## Stale links

- `docs/guides/world_sync_overview.md` "Rules every path follows" and `docs/engine/alife-objects-ids.md` §Ids link this
  design; repoint to `item_sync.md#the-lease` (the lease) / `world_sync_objects.md#the-claim`.
- `docs/README.md` row 82. The design itself links deleted I designs (track B, wave 6); goes with the delete.
