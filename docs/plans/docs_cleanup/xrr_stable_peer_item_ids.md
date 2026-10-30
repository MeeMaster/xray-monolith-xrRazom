# Ledger: docs/designs/ids/xrr_stable_peer_item_ids.md

Package I, target `docs/guides/item_sync.md` (§Identity). `PS` = `src/xrGame/xrRazom/sync/xrr_possession.cpp`;
`IDS` = `src/xrGame/xrRazom/core/xrr_id_space.cpp`; `MR` = `src/xrGame/xrRazom/mirror/xrr_mirror_registry.cpp`.

## 1. Verdict

**FOLD → `guides/item_sync.md` §Identity** (confirmed). Rev 3 is built and merged (the doc header still says
"implemented on `fix/stable-peer-item-ids` … not merged"), plus the §8 lease reduction (512). The guide's
§Identity already has the five-step list and the floor, but it lacks the serve step, the gate and the timing
of the after-load seam, the session-end rule, the synthetic first-select keys and the cross-level bolt rule.
The bolt rule (`bolts_await_report`) is newer than the design; fold it from the code. Most of the design's
§3.4 generator-order analysis and §3.8 exhaustion diagnosis is engine fact: it goes to
`engine/alife-objects-ids.md` §Ids as a short paragraph (one writer, package E or I by agreement), and
§Identity links it.

## 2. Facts to fold

### The record and the marks
- PeerDb is the only id record: `PeerPlayerData::inventory` (keyed by id, persisted) plus `reserved`, a
  `std::set<u16>` of generator marks, in memory only (`player/xrr_peer_data.h`). A mark is an inventory id
  no entity holds. **[missing]** (the guide only says "the host keeps those ids reserved").
- One shared helper does every re-take: `retake_recorded_gear_ids` (`PS`, anonymous namespace). Per entry
  ≤ 0xFFFF: already in `reserved` → counted as held; a bolt while `bolts_await_report` → skipped; taken
  (`xrr_id_is_free` false) → logged with `xrr_describe_id_occupant`, at most 8 lines, left alone; otherwise
  `PerformIDgen(id)` + insert. Keys > 0xFFFF are skipped. **[missing]**.

### The seams (order matters)
- **Disconnect** (`XrrNetManager` disconnect loop, `net/xrr_net_manager.cpp`): `xrr_proxy_release` (avatar
  destroy, children's ids freed inline) → `mark_disconnected` (stamps `last_seen`, zeroes `proxy_host_id`)
  → `host_free_lease` → `xrr_reserve_gear_ids_at_disconnect` → `remove_peer`. The re-take runs after the
  lease free so a PeerDb key drawn from the pool is kept, and before `remove_peer` so the nick still
  resolves. No floor at this seam. **[in-guide: Identity step 1]** for the seam; order and reasons
  **[missing]**.
- **A-life load** (`xrr_on_alife_ids_restored`, `MR`), called from `CALifeStorageManager::load` right after
  the saved ids are re-taken in the rebuilt generator and before `registry().load` / `on_register`, and
  from `CALifeUpdateManager::new_game` (bridge comment in `core/xrr_engine_bridge.h`). Order:
  `xrr_level_on_alife_load` (PeerDb reload from the sidecar, or keep-live on a level transition, then the
  netid rebind) → `xrr_forget_gear_reservations` (unconditional) → `xrr_reserve_gear_ids_after_load` →
  wire sentinels + `host_reserve_lease_records_after_load` (host in session only). Gear before lease: a
  lost lease id is cheap, a lost gear id re-keys an item (code comment). **[guide-wrong: Identity step 2
  names the seam only as "every a-life load (`xrr_reserve_gear_ids_after_load`)"; the timing and order are
  missing]**.
- **The gate is world history, not session state:** `!xrr_is_peer_session() &&
  peer_db().has_any_character()` (`MR`). The load that starts a hosting session runs before the session
  exists, so a session gate would reserve nothing at quit → relaunch → load → host. A single-player world
  has no sidecar characters and never reaches it. **[missing]**.
- Order inside the after-load re-take: characters only (`has_character`), connected first, then by
  `last_seen` newest first (`xrr_reserve_gear_ids_after_load`, `PS`). The floor check runs before each
  peer and latches: once free < floor, every remaining peer is skipped with a `skipped at floor` line.
  **[in-guide: Identity steps 2–3]**; the latch **[missing]**.
- `last_seen` is host game time, stamped at disconnect (`XrrPeerDb::mark_disconnected`, a 0 clock keeps
  the old stamp) and for every connected peer at `xrr_on_alife_save` (`MR`); never at join, so a connected
  peer can carry 0 (hence connected-first). Sidecar v13 (`XrrPeerDb::save` / load, `player/xrr_peer_db.cpp`);
  an older record reads 0 and sorts oldest. **[missing]**.
- **CLIENT_READY:** `xrr_reserve_recorded_gear_ids` before `host_grant_lease` (`net/xrr_rpc_join.cpp`).
  On every path the other seams cover it re-reserves nothing; it stays as a second chance. **[in-guide:
  Identity step 4]**.
- **World-create serve** (`xrr_serve_peer_gear_ids`, `PS`, called from the level send,
  `net/xrr_net_send_level.cpp`, before the inline lease mint): clears `bolts_await_report`; re-takes first
  (so a fresh mint cannot take a later entry's free id); keeps each entry whose id is in `reserved` or
  that this peer's live avatar holds with the same section (`xrr_avatar_holds_item`, needed for a
  same-level host transition, whose bundle goes out while the avatar still holds everything); re-keys the
  rest onto `host_mint_possession_id` with `gear serve: recorded id … re-keyed to …` (8 lines max); then
  frees orphan marks. The bundle entry carries the new id, so the peer learns it; only host-side script
  state holding the old id goes stale. Log `gear serve: N served (M newly marked), K minted`. Returns 0 →
  no bundle. **[missing]** — the guide's numbered list has no serve step.
- **Materialise** (`xrr_materialize_avatar_inventory`, `PS`), per entry: a bolt while
  `bolts_await_report` → kept, not spawned; id in `reserved` → erase + `FreeID(want, 0)`, then the
  requested-id spawn; id in this peer's lease → `consume_leased_id_for_spawn`; id taken by the loaded world
  → `NOT materialised`, kept in PeerDb, no fresh mint (the peer would never learn a new key). Spawned items
  get `flCanSave` off, `xrr_defer_item_props`, and a world-item suppression for the owner. **[in-guide:
  Identity step 5]** for the taken case; the lease and bolt arms **[missing]**.
- **Session end** (`xrr_drop_all_gear_reservations`, called from the session-end path in
  `net/xrr_net_manager.cpp`) frees only marks no PeerDb entry names (`free_orphan_gear_marks`); the named
  marks outlive the session so solo play between two hosting sessions of one world cannot mint them. Safe
  only because forget runs at every load. **[missing]**.

### Cross-level bolts (newer than the design)
- On a cross-level transition the host sets `bolts_await_report` (`xrr_net_level_change.cpp`, the
  transition's PeerDb update, `!same_level`): the peer re-mints its bolts from its own save under new ids,
  so the recorded bolt ids name nothing. While set, the re-take and the materialise skip bolts; the next
  inventory report clears it (`XrrPeerDb` store, `player/xrr_peer_db.cpp`) and
  `xrr_promote_reported_lease_bolts` (`PS`, from the inventory handler in `net/xrr_rpc_player_sync.cpp`)
  promotes them. **[guide-wrong: §Identity says "what happens to bolts is in alife-objects-ids.md#ids"; that
  doc's bolt text is in §Saving and does not mention this flag]**.

### First-ever character select
- `PEER_CHARACTER_SELECT`'s synthetic starting bundle is keyed from `0x10000` (`synth_id`,
  `net/xrr_rpc_join.cpp`), above every u16, so every reader takes the `> 0xFFFF` path and the serve mints
  every entry; the wire never sees a key above 0xFFFF. **[missing]**.

### Peer side
- The peer adopts each served id at world create (`XrrPendingRestore::inject_at_world_create`,
  `player/xrr_pending_restore.cpp`); a failed adopt is counted in `Gear injected … (N id fallback(s), …)`
  and logged `gear restore: id=… taken locally — minting identity-less`. That is the only remaining
  caller that mints without the host's id; any nonzero count in a gate is a finding. **[missing]** (goes
  to §Logs).

### Budget and exhaustion (engine-doc candidate)
- `HOST_ID_RESERVE` = 1024 (`IDS`, anonymous namespace): lease and possession mints stop 1024 short of
  the generator's end so vanilla mints keep a reserve (`host_free_id_count`, `host_mint_possession_id`).
  **[missing]**.
- Exhaustion is `R_ASSERT2(m_available_count, "Not enough IDs")` in `CID_Generator::tfGetID`
  (`id_generator.h`); `m_available_count` counts non-empty blocks, so it fires only when every id is taken.
  Its twin `Requesting ID has already been used!` (`tfGetFromBlock`) is a collision — a reservation bug, not
  a full world. **[missing]** → `engine/alife-objects-ids.md` §Ids.
- `FreeID(id, 0)` puts a block at time 0, i.e. at the front of reuse; an engine release
  (`Device.TimerAsync()`) puts it at the back. The lease free and orphan-mark free use 0 (`host_free_lease`,
  `free_orphan_gear_marks`) — harmless for ids nothing references. **[missing]** → engine doc (the doc's
  "freed ids come back slowly" paragraph covers only the engine side).

### Census
- `log_high_water` (`IDS`) at host session start (steam / lan, `net/xrr_net_manager.cpp`): four lines, the
  last `offline gear reservations=N floor=F free=M | entries: nick:n …` (offline = has character and not
  connected, counted from `reserved`). **[in-guide: Logs]**.

## 3. Decisions worth keeping

- **A departed peer's gear is a bare generator mark** — vanilla's own "exists, not online" shape
  (`CALifeSwitchManager::remove_online` re-reserves the id at once). Rejected: keeping peer gear as saveable
  offline entities (reverses the `flCanSave=FALSE` sidecar model; avatar children would dangle in a save
  whose avatar is not saved).
- **Rejected: renumber and announce** (rev 1: `old → new` callback with every consumer rewriting its id).
  Every mod that stores an id would need it, including ones nobody has read. Also rejected: a persistent
  translation map, migrating pre-v13 sidecars (they self-heal after one loud re-key).
- **Gate the after-load re-take on world history**, not on the session flag (see §2).
- **`reserved` is a set**: a duplicate would free one id twice, and `vfFreeID` is unchecked in release.
- **Floor = (max players + 1) × `LEASE_INITIAL`**, not per sidecar character: only connected peers hold a
  lease. An earlier version counted characters and skipped the rotating players first.
- **Runtime eviction is declined by the user on measured numbers; do not reopen on a hunch.** Re-read the
  freshest census first. If ever built: free marks only (never PeerDb records), skip connected peers and
  bundles in flight, free with `Device.TimerAsync()`, never 0. A per-peer reservation cap was rejected
  (no defensible rule for which items keep their ids).
- **Lease 512** (§8): measured draws per world entry 6–40, one 542-id spree survived two refills.

## 4. Open items

| Item | Code confirms open? | In-game status claimed | Home |
|---|---|---|---|
| G3 (leave holding Monolith Plans' documents, solo mint, rejoin), G8 (stop hosting, solo, host again), G9 (floor) | — | never run | memory open item / ask user |
| G5 at three and four peers | — | two peers passed | memory |
| Budget line at `xrr_on_alife_save` (census only samples at session start) | yes: `log_high_water` has only the two session-start callers | proposed, awaiting user | guide known gaps (short) or memory |
| Host runs vanilla `safe_release_manager`; NTA `nta_stash_task_completed` releases by stored id | yes (`xrr_patch_client.apply()` peer-only) | declined, deferred | already **[in-guide: Known gaps]**; add the two fix constraints (bare `{id=…}` table fingerprints `"?"`; refusal gated on `XrrIsConnected()`) |
| The peer never mints at all (vanilla MP shape, retires the lease) | direction only | — | guide Decisions, one line |
| Residuals §10.4: pre-v13 sidecar re-take order arbitrary; up to 8 "already owned" lines per load for an offline legacy peer; an inventory snapshot after the materialise leaves bolts at old ids; a dry-pool local mint on an offline peer's mark is refused at ADD | yes, no code addresses them | seen in runs | guide known gaps (one bullet each, short) |

## 5. Contradictions

- **ID1 status.** Doc: "implemented on `fix/stable-peer-item-ids` … not merged", "`GEAR_FLOOR_LEASE` repeats
  `LEASE_INITIAL` until §8 exports it". Code: on `develop-mt`; `LEASE_INITIAL` exported from
  `core/xrr_id_space.h`, no `GEAR_FLOOR_LEASE`. Settled by code; doc stale.
- **ID2 seam and order.** Doc §3.2/§5: `xrr_on_alife_load`, fired from `CALifeUpdateManager::load`, order
  forget → PeerDb reload → gear → lease. Code: `xrr_on_alife_ids_restored` from
  `CALifeStorageManager::load` (after the saved-id restore, before `on_register`) and `new_game`; order
  PeerDb reload → forget → gear → lease. Settled by code (forget after the reload is equivalent: a reloaded
  PeerDb has no marks; it matters only for keep-live).
- **ID3 cross-level bolts.** Doc §10.2: bolts re-minted after a transition are handled by the materialise's
  lease arm and by the disconnect order. Code adds `bolts_await_report` (skip in re-take and materialise;
  promote from the inventory report). Settled by code; the lease arm also still exists.
- **ID4 function names.** Doc: `xrr_mint_peer_gear_ids`, `xrr_reserve_gear_ids_at_alife_load`,
  `PeerPossession::inventory`. Code: `xrr_serve_peer_gear_ids`, `xrr_reserve_gear_ids_after_load`; the
  `s_possession` id record is gone. Settled by code.

## 6. In-game test status

- README row: `implemented` (no †).
- Doc: G1, G2, G3b, G4, G5 (two peers), G6, G7, L1, L2 passed (§10.3 tables); G3, G8, G9 never run; L3 run
  with one peer, not four.
- Memory: `project-peer-item-fact-authority.md` cites this doc's §7 for the stable-ids work (see
  `memory_I_items.md`); no memory note records G3/G8/G9.
- Questions for the user: have G3 (leave with a quest item, host mints solo, rejoin, turn in), G8 (stop
  hosting, solo, host again on one world) or G9 (floor skip) ever been run? If not, they stay a memory
  open item; the guide section needs no `†` (the main paths are verified).

## 7. Drop list

- Status header, rev history (§9), every line-number anchor, the "stale text to retire" list (§3.3; all of
  it is gone from the tree: grep for "carry no meaning", "overwrites unread", "frontier" in `xrRazom/` finds
  nothing).
- §1 problem statement (the renumbering it describes no longer exists) and §2 (the ghost-sweep ordering
  argument; keep only if the guide wants one sentence on why a host-free id is free on the peer).
- §3.8 sidecar size tables, recovery-lever table (keep the one-line diagnosis in the engine doc), §8 lease
  sizing table, §10 run evidence.
- §3.9 dependents table (a G3 checklist, not a mechanism).

## 8. Code findings

(a) Wrong code comments:
- `CWeaponRG6::RefillMagazineForMirror` comment (`src/xrGame/WeaponRG6.cpp`): cites `R_ASSERT2 "Not enough
  IDs" at id_generator.h:100` (it is in `tfGetID`, not at that line) and says several synchronous
  `SpawnRocket` calls "exhaust the peer mini-server's ID block pool". That assert fires only when no block
  has a free id, so a few spawns cannot trip it. Out of this package (mirror weapons); the line ref should go
  at least. Medium confidence on the mechanism being wrong.
- `LEASE_INITIAL` comment (`core/xrr_id_space.h`): "The initial grant alone must cover a join drain" — the
  mechanism (refill rides the drain's FIFO) is still true; no change needed.

(b) Suspected defects: none found.

## 9. Stale claims in other docs

- `docs/engine/alife-objects-ids.md` §Ids: correct about `xrr_on_alife_ids_restored`; lacks the gate, the
  `Not enough IDs` / `already been used` discriminator, `HOST_ID_RESERVE` and the `FreeID(…, 0)` reuse order
  (package E or I, whoever owns the file in phase 2).
- `docs/guides/item_sync.md` §Identity links this design and `alife-objects-ids.md#ids` for bolts (see §2).
