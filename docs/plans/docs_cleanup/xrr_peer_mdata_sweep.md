# Ledger: docs/designs/peer-authority/xrr_peer_mdata_sweep.md

Package S, target `docs/guides/session_lifecycle.md`, section "Actor pstor and m_data". `PM` =
`src/xrGame/xrRazom/sync/xrr_peer_mdata.cpp`; `PP` = `sync/xrr_peer_pstor.cpp`; `PS` =
`sync/xrr_pstor_serialize.cpp`; own C++ paths relative to `src/xrGame/xrRazom/`; `MS` =
`xrRazom/gamedata/scripts/xrr_peer_mdata.script`.

## 1. Verdict

**FOLD → `guides/session_lifecycle.md` "Actor pstor and m_data"** (confirmed). Fully built and
committed (18f59d3b1 "A peer's m_data reaches the host every 5 s as per-key deltas", then 9950d62d1,
1305a68ce, 70d770e9e). The doc's status ("Uncommitted", "two log tweaks unbuilt", proto 100→101,
sidecar v14) is stale; §8 "As built" is accurate and supersedes §4 where they differ. The guide
holds only three sentences on the channel; the sweep, the delta wire, the caps, the seed and the
contract classes are all missing. Nothing unbuilt remains in this doc except the out-of-scope items
of §6 (owned elsewhere, see §4 below).

## 2. Facts to fold

### What travels and who owns it
- `MS manifest` lists the top-level m_data keys that are the peer's (15 static keys today); a key not
  listed is lost at every fresh boot. Mods add keys at `on_game_start` with
  `xrr_peer_mdata.register(key, subs)` (`MS register`); callers: `xrr_patch_experience_framework`,
  `xrr_patch_haru_quick_action_wheel`, `xrr_patch_remember_outfit_belt`,
  `xrr_patch_wearable_devices`. **[in-guide: Actor pstor and m_data]** for the manifest itself;
  **[missing]** for `register()` and the fact that the manifest grows at runtime.
- `sub_filter` (key → travelling sub-keys): a filtered key travels as a table of only those subs,
  and the apply merges them into the live table instead of replacing it, so the locally rebuilt rest
  survives (EF: `nls_storage` stays local, `xrr_patch_experience_framework.script` header). C++:
  `PM encode_sub_filtered`; Lua: `MS xrr_peer_mdata_apply`. **[missing]**
- The engine reads manifest and sub_filter in one call when the channel arms
  (`PM read_manifest` → `MS xrr_peer_mdata_manifest`), so the two cannot drift within a session.
  **[missing]**

### Peer → host: the sweep
- Every 5 s (`REPORT_PERIOD_MS`, `PM`) `xrr_peer_mdata_tick` runs `sweep`: one
  `alife_storage_manager.get_state()` (`xrr_mdata_push_state`), then every manifest key is encoded
  straight off the live table into a reused scratch writer (`encode_live_key` →
  `pstor_write_mdata_value`, `PS`) and byte-compared with `s_cache` ("what the host holds"). Only
  changed keys and deletes go out. No `save_state` fire on the tick. Call site
  `XrrNetManager::run_frame_polls` (`net/xrr_net_manager.cpp`, beside `xrr_peer_pstor_tick`). **[missing]**
  (guide mentions only the pstor 5 s report)
- Three-way key encode (`KeyEncode`, `PM`): `nil` in m_data → delete (`len 0`); a sub-filtered key
  with none of its subs present → **skipped**, cache untouched, nothing sent (a mod that has not
  filled its half yet must not erase the host's copy); otherwise encoded. **[missing]**
- Keys in the cache that the manifest no longer names are deleted on the next sweep, so the host map
  converges on the manifest (`PM sweep`, orphan loop). A sweep with an empty manifest is refused
  with an error line, since the orphan pass would otherwise delete every host-held key. **[missing]**
- Caps mirrored before the commit (`PM sweep`): value ≤ `XRR_PEER_MDATA_VALUE_MAX` (32 KB,
  `sync/xrr_peer_mdata.h`), bucket total ≤ `XRR_PEER_PSTOR_TOTAL_MAX` (64 KB), entries ≤
  `XRR_PEER_PSTOR_COUNT_MAX` (256), key ≤ `XRR_PEER_PSTOR_KEY_MAX` (64, applied at manifest read).
  An over-cap key is logged once (`s_over_cap`) and keeps its old cache bytes, so the host keeps its
  last good copy. **[missing]**
- Wire: `PEER_PSTOR` sub `XRR_PSTOR_MDATA` (0x02), `u16 count, [str key, u16 len, bytes]*`, `len 0`
  = delete; the same entry shape as sub 0x00. Chunked by `xrr_pstor_send_delta_chunk` (`PP`) at
  `XRR_BULK_CHUNK_BYTES − 256`, but an entry is never split, so a large key travels as one big
  reliable message (`PM emit_entry`). **[missing]**
- Logging: a tick send logs only under `xrr_peer_mdata.dump_sends`; boundary sweeps and deletes
  always log (`sweep(<reason>): N keys, M deleted (B): <names>`); a per-minute timing line
  (`sweep: N runs, max, avg, slowest key`) is unconditional once per session, then only under
  `dump_timing` (`PM xrr_peer_mdata_tick`). **[missing]** (log-lines table)

### The CTime encoder
- `pstor_write_mdata_value` (`PS`) is `pstor_write_value` plus one case: a userdata whose luabind
  class name is `CTime` (`value_is_ctime`, `is_class_object` + `crep()->name()`) is written as
  `{ __xrr_ctime = utils_data.CTime_to_table(ct) }` (`write_ctime_tag`, one Lua `pcall` for the
  component split). Any other userdata is skipped. Lua decodes the tag with `CTime_from_table`
  (`MS decode_value`). Not by metatable: luabind shares one instance metatable across bound
  classes. **[missing]**
- All m_data channels encode engine-side now; Lua keeps only the decoder
  (`_G.xrr_mdata_decode`, used by `xrr_item_mdata.script`, `xrr_world_mdata.script`). **[missing]**
- Depth: values encode at `MDATA_VALUE_DEPTH` 7, sub-values at 6 (`PM`); the Lua decode uses
  `MAX_DEPTH` 8 for the whole key (the assembled blob adds the enclosing table). **[missing]**
  (one line is enough)

### Host: store, sidecar, join
- `xrr_peer_mdata_handle` (`PM`, from `xrr_peer_pstor_handle` sub 0x02 on the host) stores via
  `xrr_pstor_store_delta_entries` (`PP`, the reader both PEER_PSTOR buckets share, caps passed as
  `XrrPstorCaps`) into `PeerPlayerData::mdata` (`std::map`, `player/xrr_peer_data.h`). The host
  never reads the values. Logs only on a delete or a change in held-key count. "PeerDb keeps them
  per key" is **[in-guide: Actor pstor and m_data]**; the store path is **[missing]**.
- `mdata_at`: host game time of the newest store, written only when `xrr_game_time_now_ms()` is
  non-zero (a departing peer's level-change delta can land with no alife up) (`PM
  xrr_peer_mdata_handle`). **[missing]**
- Sidecar: the map is written per key, then `mdata_at` (`XrrPeerDb::save`,
  `player/xrr_peer_db.cpp`). A pre-v14 file's single blob is split into the map on load
  (`xrr_peer_mdata_split_blob`, dropping the legacy `__xrr_meta` stamp key) and trimmed to the
  caps (`trim_migrated_mdata`). An over-cap entry in a v14+ file makes the loader stop reading the
  file (`XrrPeerDb::load`, "skipping rest"). Current `XRR_PEERS_VERSION` is 19; do not cite a
  number in the guide. **[missing]**
- `WORLD_CREATE` (`xrr_level_send_world_create`, `net/xrr_net_send_level.cpp`): `u32 len` + blob
  assembled from the map (`xrr_peer_mdata_assemble`: `PSTOR_TABLE, u16 n, [PSTOR_STRING key,
  value bytes]*`) + `u64 mdata_at`; an empty map assembles to `len 0`; always present, even with no
  record. Cross-level transitions pass `pd = nullptr` (`on_host_level_change`,
  `net/xrr_net_level_change.cpp`), so they carry 0 B. **[in-guide: One ordered stream]** (the blob
  in `WORLD_CREATE`) and **[in-guide: Who starts a transition]** ("no m_data" on cross-level);
  **[missing]** the time stamp and the empty-map rule.
- Peer reader (`handle_world_create`, `net/xrr_rpc_join.cpp`): a length over
  `XRR_PEER_MDATA_BLOB_MAX` (value cap + per-entry framing, `sync/xrr_peer_mdata.h`) marks the
  reader bad and skips the whole gear bundle behind it. **[missing]**

### Peer: apply, seed, arm, boundaries
- Apply at world-create, ahead of the gear: `XrrPendingRestore::apply_mdata`
  (`player/xrr_pending_restore.cpp`, from `inject_at_world_create`) → `xrr_peer_mdata_apply`
  (`PM`) → Lua `xrr_peer_mdata_apply` (`MS`), which overlays manifest keys, ensures item-rider
  tables (`xrr_item_mdata_ensure_tables`) and fires `load_state`. No `save_state` before it (no
  actor yet). Logs the age (`stored N s of game time ago`) when `mdata_at` is set.
  **[in-guide: One ordered stream]** ("gear and m_data land at world creation").
- The cache is seeded from the delivered blob (`xrr_peer_mdata_split_blob` in
  `xrr_peer_mdata_apply`), not from a re-encode: the first sweep after arming then sends `len 0`
  for every host-held key that went nil while the channel was down, and one delta for any key whose
  bytes differ. A failed apply never arms. An empty blob still latches `s_applied` (a first-time
  peer). **[missing]**
- Arm at world-ready: `xrr_peer_mdata_fire_if_ready` (`PM`, from
  `XrrNetManager::tick_peer_world_entry` once `game_live && !pending_world_sync`) fires the
  `save_state` prime (`MS xrr_peer_mdata_prime`) then arms (`sweep armed: N manifest keys, M
  host-held`). **[missing]**
- Boundaries fire the prime, then sweep: level change (`xrr_peer_mdata_on_level_change`, from
  `xrr_peer_pstor_on_level_change` on every `LOAD_LEVEL` dispatch, `xrr_dispatch_join_msg`,
  `net/xrr_rpc_join.cpp`), then disarm and clear the cache; session end
  (`XrrNetManager::send_final_peer_reports`, `final` = the error prefix on a skipped boundary).
  **[in-guide: Actor pstor and m_data]** ("save_state / load_state fire around them at session
  boundaries") — keep, add the sweep-after-prime.
- Cross-level transition seeds an empty cache (0 B blob), so the first sweep re-sends every live
  key (~4 KB once); a key a mod nils across the transition stays in the host map until the next
  non-transition rejoin deletes it. **[missing]** (as a known gap, accepted)

### The contract: which keys are exact
- Alias class (the mod stores its live table in m_data and mutates it): exact to 5 s + RTT. GAMMA
  examples checked in the MO2 tree: `haru_skills.script:255` (`m_data.skills_levels =
  skills_levels`); EF `experience_tasks.script` `save_state` assigns the module locals
  `curr_tasks` / `prev_tasks`. The alias is established by the first `save_state` fire, which is
  what the world-ready prime is for. **[missing]**
- Copy class (the value is built inside `save_state`): fresh only at boundaries; a peer crash
  loses changes since the last one. Checked: EF `experience_traits.script`
  `ExperienceTraitsManager:save_state` rebuilds `traits_savedata`; EF `tasks_manager.last_ctime`
  is a fresh `CTime_to_table` each fire; `item_radio.script` `save_state` copies the scalar
  `_freq` into `RF_freq`; `gameplay_disguise.script` `save_state` copies `is_disguised` into
  `disguise_state`. The per-mod remedy is an `xrr_patch_*` that aliases the live source, not the
  mechanism. **[missing]**
- Staleness at the host: 5 s + RTT for alias keys; exact across a level change or clean quit; at
  a save the sidecar is at most that stale. **[missing]**

### Already in the guide
- Manifest rule, "never list a key another channel replicates live" **[in-guide]** but see
  contradiction MB6 on its reason.
- `tb_relations` deliberately not in the manifest **[in-guide: Trap]**.
- `pstor_write_value` / `pstor_read_value` reuse **[in-guide]**.

## 3. Decisions worth keeping

None of these is in the guide yet.
- **Sweep every key every 5 s, not one key per tick.** The one-key rotation made staleness
  `manifest × 5 s` (80 s with 16 keys) and lost a spent skill point at a save; the sweep's measured
  cost is 77 µs avg / 460 µs max for 16 keys (run 2). The knob if a sweep ever nears 1 ms is
  per-frame spreading with a cursor, not built.
- **Per-key deltas, the pstor bucket's shape.** Rejected: whole-blob sends (O(manifest bytes) per
  change) and prefixing m_data keys into the pstor bucket (`"m:" + key`): the two maps restore at
  different points under different caps. Two maps, one reader.
- **No dirty tracking, no hashing.** LuaJIT gives no write hook (`__newindex` fires only for absent
  keys), mods hold their tables by direct reference, and the only write funnel is `save_state`.
  The encode-into-scratch walk is already the fingerprint.
- **`save_state` stays off the periodic path.** The registry fire costs 51–70 ms on GAMMA (scales
  with online NPCs). It runs only at world-ready, level change and session end.
- **No sweep on `HOST_GAME_SAVED`, no sidecar rewrite after a post-save delta.** The sidecar is on
  disk before the peer hears of the save; 5 s staleness at the save instant is the accepted bound.
- **The cache seeds from the host's blob, never from a re-encode.** Only that lets the first sweep
  delete a key nil'd while disarmed.
- **The store time travels beside the block, never as a key inside it**, and an empty map is
  `len 0`, not an empty table (the first-session branch keys on it).
- **CTime by luabind class name, not metatable** (shared metatable across bound classes).
- **The peer enforces the host's caps before committing to its cache**; host drops are then
  corruption only.
- **Do not "fix" the chunker into splitting an entry**; GNS reliable carries up to 512 KB.
- **Copy-class keys are a per-mod patch, not a mechanism change.**

## 4. Open items / known gaps

| Item | Code confirms open? | In-game status claimed | Home |
|---|---|---|---|
| Copy-class keys lose changes since the last boundary on a peer crash (`traits_savedata`, `last_ctime`, `RF_freq`, `disguise_state`) | yes: tick never fires `save_state` (`PM xrr_peer_mdata_tick`) | — | guide known gaps |
| Cross-level transition: empty seed, a key nil'd across it lingers in the host map until the next fresh rejoin | yes (`pd = nullptr` on cross-level, `on_host_level_change`) | observed in run 2 (empty seed, full re-send) | guide known gaps (accepted) |
| Order-dependent bytes: a mod rebuilding a table with equal content emits one spurious delta | yes (`lua_next` order, `PS write_table`) | not observed | drop, or a one-line decision |
| `WORLD_MDATA` still rotates one key per 5 s on the host (`xrr_world_mdata_tick`, `sync/xrr_world_mdata.cpp`) | yes | — | not this guide: issue #68 / the world-sync package |
| CTime branch (G10) never run | — | unrun | guide † on the CTime fact |
| Delete gates G8 / G8b, sub-filter merge G7, stale-build G9 | — | unrun | guide test list / ask |

## 5. Contradictions

- **MB1.** Doc §4.6: Lua keeps `encode_value` and `_G.xrr_mdata_encode` for item/world m_data.
  Code: no Lua encoder exists; `MS` exports only `_G.xrr_mdata_decode` ("all of them encode
  engine-side", 70d770e9e). Doc stale, code intended.
- **MB2.** Doc status: uncommitted, proto 100 → 101, sidecar v14, "two log tweaks unbuilt". Code:
  committed (18f59d3b1…), `XRR_PEERS_VERSION` = 19 with the v14 split kept in the loader, both log
  tweaks present (`PM sweep` per-key timing, boundary log). History; drop.
- **MB3.** Doc §4.2: CTime recognised by metatable compare. Code: by luabind class name (`PS
  value_is_ctime`). The doc's own §8 records the correction.
- **MB4.** Doc §4.1: one persistent scratch writer. Code: two (`s_scratch`, `s_delta`). Trivial.
- **MB5.** (number unused; the `consume_peerdb_keep_live` citation is a drop item, §7.)
- **MB6.** (ambiguous: not counted as guide-wrong) Guide ("Never list a key that another channel replicates live: the blob applies last and
  would overwrite it") and `MS` header comment ("this blob applies last and would beat it"). Code:
  the blob applies **first**, at world-create (`XrrPendingRestore::apply_mdata` from
  `inject_at_world_create`), ahead of the actor-state replay and Phase B; the `PEER_CONDITION`
  restore, the case that motivated the rule, is sent from the avatar spawn
  (`player/xrr_peer_proxy.cpp`, `xrr_send_peer_condition_restore`) on a `jf=0` row, so it applies
  after game-live, later than the blob. The rule (one value, one channel) still stands, but its
  stated reason is wrong now; which value survives depends on whether the mod's `load_state`
  re-points its live table and whether the later channel reaches that table. Cannot tell
  generally from the tree; the guide should state the rule as "two channels for one value" without
  "applies last". (The memory note's version of the same claim is MB15.)
- **MB7.** Guide "A key absent from the manifest stays empty on the peer every session." Code: a
  cross-level ChangeLevel reloads the peer's own autosave, which carries all m_data, manifest or not
  (`handle_load_level` ChangeLevel branch, `net/xrr_rpc_join.cpp`; `pd = nullptr` so no blob). So a
  non-manifest key is lost at every fresh boot (join, same-level rebuild, save load), not every
  session. **[guide-wrong: Actor pstor and m_data]**, minor.

## 6. In-game test status (verbatim-ish)

- Status line: "Implemented … deployed to GAMMA; G1–G6 passed across runs 1 and 2 (§7), sweep cost
  measured at 77 µs avg / 460 µs max."
- Run 1 (2026-09-12 04:46): "G1 PASS (user-confirmed in play)"; "G4 PASS"; "G5 PASS" (v12 →
  migration); "G6 half" (same-level boundary only); "G2 not run as specified"; "G3 not run";
  "G7, G8, G8b, G9, G10 unrun".
- Run 2 (2026-09-12 05:17): "G3 PASS"; "G2 PASS"; "G6 PASS for both boundaries, with one log gap";
  "G7, G8, G8b, G9, G10 still unrun".
- §4.2: the CTime branch "is gated by G10 so the branch is not shipped untested" — G10 is unrun, so
  the CTime branch shipped untested.
- Both runs predate the rebase (quoted lines say sidecar 13; shipped as 14), and the later commits
  1305a68ce (CTime by class, store time beside the block) and 9950d62d1 (log shape) post-date the
  runs. **Ask:** was the as-committed build run since? Have G7/G8/G8b/G10 ever been run?

## 7. Drop list

- Status block, "Supersedes §7c" line, classification line.
- §1 the flaw and the GAMMA evidence table (keep one sentence of why in Decisions).
- §2 cost model numbers beyond the two in Decisions; §3 directions table A–G (keep the rejections
  in Decisions).
- §4 line-number citations throughout (all stale), the proto-bump paragraph, the sidecar-v14 /
  "first version that replaces a tail field" paragraph (the loader comment already says it), §4.7
  file-split plan.
- §6 out-of-scope list (WORLD_MDATA goes to its package; the others are decisions above).
- §3.3's `consume_peerdb_keep_live` / `xrr_host_transition.h:80` citation (not re-checked; not
  guide material).
- §7 gates as a plan, runs 1–2 narrative; §8 as a section (its facts are folded above); §9 risks
  (the chunker one is a decision; the proto one is history).

## 8. Code findings

(a) Wrong code comments
- `MS`, comment on `local MAX_DEPTH = 8`: "the engine side passes the same 8". Code: the engine
  passes 7 for values (`MDATA_VALUE_DEPTH`, `PM`), whose own comment says "one below
  xrr_peer_mdata.script's MAX_DEPTH". The Lua comment is wrong.
- `net/xrr_net_rpc.h`, `XrrPeerPstorSub::XRR_PSTOR_MDATA`: "the restore direction rides the
  LOAD_LEVEL gear bundle". Code: it rides `WORLD_CREATE` (`xrr_level_send_world_create`).
- `net/xrr_net_manager.cpp`, `XrrNetManager::send_final_peer_reports`: "The only boundary that runs
  the registry fire". Code: `xrr_peer_mdata_on_level_change` → `xrr_peer_mdata_send` fires the prime
  too, and so does the world-ready `xrr_peer_mdata_fire_if_ready`.
- `net/xrr_net_send_level.cpp` `xrr_level_send_world_create` ("Sent even when empty: its delivery
  arms the harvest") and `net/xrr_rpc_join.cpp` `handle_world_create` ("its delivery arms the
  harvest"): the harvest (`collect`) is gone; the delivery latches the sweep's arm
  (`s_applied`). Stale term.
- `MS`, comment above `manifest`: "Never list a key another channel replicates live — this blob
  applies last and would beat it." The blob applies first, at world-create (MB6); the rule stands,
  the reason is wrong.

(b) Suspected defects
- **Disguise has two channels.** `disguise_state` is in `MS manifest` (copy class), and
  `xrr_patch_disguise.script` restores the disguise from the host's
  `PeerPlayerData::disguise_faction` (`sync/xrr_disguise_sync.cpp`). When the host's record says
  "not disguised", `apply_pending_restore` does not touch `is_disguised`, so a stale `true` from the
  m_data blob survives the join. Medium-low confidence (did not trace `gameplay_disguise.set_comm`
  or what `is_disguised` drives once community is the true one). Same smell the memory note's
  sleep/drink fix removed.
- Sidecar loader: an over-cap m_data entry in a v14+ file returns from `XrrPeerDb::load`, dropping
  every later peer record in the file. Known and mitigated by the peer-side cap mirror and the
  migration trim; recording only, low.

## 9. Stale claims in other docs

- `docs/designs/session/xrr_actor_pstor_ownership.md`: `mdata_blob`, `MDATA_RESTORE` (0x03),
  `live_key`, "rotation armed" — all gone; its §7c is superseded by this design (it is a source in
  this package or the next; flag for its owner).
- `docs/designs/peer-authority/xrr_peer_nearby_stash_reads.md:153`: `xrr_world_mdata_live_key(key)`
  — no such function in the tree (world m_data encodes engine-side).
- `docs/engine/networking.md` "Gates around a transition": "The world cut and the gear bundle ride
  `LOAD_LEVEL` only for a same-level change". Code: they follow `LOAD_LEVEL` as `WORLD_ROWS` +
  `WORLD_CREATE` (`xrr_level_send_world_create`); `LOAD_LEVEL` is the destination only. Wording.
