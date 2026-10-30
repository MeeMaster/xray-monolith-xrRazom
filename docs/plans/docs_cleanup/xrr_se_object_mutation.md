# Ledger: docs/designs/world/xrr_se_object_mutation.md

Package W1, group G2, target `docs/guides/world_sync_objects.md` (new subsection, e.g. "Fixture se data:
`SE_MUTATE`", next to "Runtime creations"). `WS` = `sync/xrr_world_seed.cpp`, `SD` =
`sync/xrr_item_se_data.cpp`. Paths are relative to `src/xrGame/xrRazom/` unless stated otherwise.

## 1. Verdict

**FOLD → `world_sync_objects.md`** (confirmed). The runtime voice is built and live; the guide has only
the message-map row ("`SE_MUTATE`: a fixture's `se_object` changes") and `item_sync.md` "The runtime voice
of se data" stops at "a world fixture on the host goes to the fixture channel". The design's join half
(blob-only seed entries, `spawn_len == 0`) is **superseded**: the cut's se sidecar carries
`se_object[id]` for every written row, all.spawn statics included. The wire moved from
`JOIN_WORLD_SEED` sentinel `0xFFFD` to `WORLD_FIXTURE` sentinel `XRR_SEED_SE_MUTATE = 0xFFFD`.

## 2. Facts to fold

**The seam** (shared with items; `item_sync.md` already describes steps 1–2):
`xrr_patch_se_store.script` wraps `_G.se_save_var` at `on_game_start`, numeric ids only, on both roles
(`XrrIsHosted() or XrrIsConnected()`), → `XrrWorld():MarkSeObjectDirty(id)` →
`xrr_mark_se_object_dirty` (`WS`): dropped while `xrr_se_apply_in_progress()` and outside a session; an
item → `xrr_enqueue_parts_resync`; **a world fixture on the host → `s_se_dirty`**. A peer's write to a
fixture is not voiced: it stays local until the host's next mutation replaces it. **[in-guide:
item_sync.md]** for the seam; the fixture branch and the peer-write rule **[missing]** in
`world_sync_objects.md`.

**Which ids** — `xrr_is_world_fixture_se` (`WS`): parentless, not the actor (id 0), not an avatar
(`xrr_is_player_dummy`), not an item, creature, squad or break debris (`owned_by_another_channel`).
all.spawn statics are in scope (a mod can hang se state on them); helis and beds are not excluded.
**[missing]**.

**Host flush** (`flush_se_mutations`, anon namespace in `WS`, called from `xrr::worldseed::tick`, which
`XrrNetManager::update` runs every frame):
- Clears the dirty set outright if not host, no session, no active peers (a later peer's cut carries the
  current blob), or no a-life.
- At most once per `XRR_SE_FLUSH_MS` = 500 ms (one global clock: 2 messages/s per id at most).
- Per dirty id: skip a released id ("the release voice already spoke") or a non-fixture; skip an id whose
  creation row is still queued (`xrr_creation_rows_pending`: the row captures the blob when written);
  capture `xrr_capture_item_se_blob(id)`; skip if its crc32 equals the last *sent* crc.
- **Analog heartbeat**: if the blob's *shape* crc (`xrr_se_blob_shape_crc`, `SD`: keys and value types,
  not number magnitudes) equals the last sent one and less than `XRR_SE_ANALOG_MS` = 10 s passed, the id is
  re-armed, not sent. A mod's running scalar (a burning lamp's fuel) ships at most every 10 s; a key,
  string or bool change ships on the next flush. **[missing]**; not in the design (SD11).
- Batches `{u16 id, str section, se blob field}`, flushing before an entry would pass
  `XRR_BULK_CHUNK_BYTES - 256`. Each batch: `u16 0xFFFD, u16 n, entries`, sent `send_rpc_world`
  (**World** reach: a peer between its cut and `CLIENT_READY` gets it).
- **crcs commit only after a successful send**; on failure the ids go back to `s_se_dirty` (the channel
  is edge-triggered, and a write-once mod never writes again). Logs `[sestore] mutate -> peers: N ids
  (B bytes)` / `! mutate send failed: N ids re-armed`.
- `xrr_world_seed_forget(id)` drops dirty and last-sent state on every destroy path
  (`xrr_on_alife_entity_release`, `xrr_on_world_object_destroy`), so a recycled id's first mutation is not
  suppressed by a stale crc. `xrr_world_seed_clear()` (session end, host save load) clears all.
**[missing]**.

**Peer** (`xrr::worldseed::peer_handle_fixture`, `WS`; `WORLD_FIXTURE` dispatch in `net/xrr_net_rpc.cpp`):
- Every field is read before any reject, or the rest of the batch desyncs; a short batch logs
  `! mutate batch TRUNCATED: r/n entries read, d dropped`.
- **Never applied on arrival**: every entry goes to `s_pending_mutations`, newest blob per id wins. The
  tick drain is the single apply site, so a newer batch cannot overtake an older one still queued
  (dispatch runs before `worldseed::tick` in the same update, so latency is zero frames).
- `drain_pending_mutations`, gated on a level and `xrr_se_data_ready()`: applies when the id holds an
  entity of the same section, via `xrr_apply_se_blob_replace` (`SD`) — **replace, not merge**:
  `clear_se_object_for_id` drops the data keys but keeps the table and its `name` (mod binders index the
  table unguarded), then `xrr_read_item_se_data`. Logs `[sestore] mutate applied: id=… sec=…`.
- Otherwise it waits; past `XRR_SEED_RETRY_FRAMES` = 3000 frames from its first miss it is dropped
  (`! mutation gave up: id=… never arrived`).
- Order in `tick`: creation rows apply first, then deferred blobs, then mutations — a fixture landing this
  tick gets its queued mutation the same tick.
- `STATIC_RELEASED` calls `forget_pending_mutation(id)` for every id, before the presence test;
  `peer_drop_pending` (abandoned world) drops all.
**[missing]**.

**Join**: no separate bulk. The cut's se sidecar (`build_cut`, `xrr_capture_item_se_blob(id, for_cut)`)
covers every written row that has `se_object` data, all.spawn statics included, and the peer's build
writes those keys before `new_game`'s `on_register` loop. **[in-guide: The stream / Inside new_game]**;
add one line in the new subsection that the join half is the sidecar.

## 3. Decisions worth keeping

- **Wrap `_G.se_save_var`; nothing else is a hook.** The store is a plain Lua table the engine touches only
  at save/load. Rejected: a `__newindex` metatable (fires only on new keys; proxy tables change what
  `pairs` returns to every mod and the save serializer), a periodic scan-diff (cost scales with world size),
  a save-seam capture (minutes late). Bypass survey (GAMMA, 2026-08-09): no mod localizes `se_save_var`;
  direct `se_object[…]` writes are cleanup or reads.
- **Accepted hole**: a mod mutating a fetched sub-table in place with no write-back is invisible;
  `XrrWorld():MarkSeObjectDirty(id)` is Lua-callable as the one-line per-mod escape hatch.
- **Items and creatures are not fixtures.** Items ride item facts (`ITEM_STATE` `SE_DATA`); a second writer
  for the same keys is two sources of truth. Creatures have their own channels. Actor and avatars are
  per-machine.
- **Its own sentinel on `WORLD_FIXTURE`, not `ITEM_STATE`**: same reliable stream as the creation rows, so
  a mutation never overtakes the creation it mutates; `ITEM_STATE`'s receiver resolves inventory items and
  its mask codec has no opaque blob for a non-item.
- **Change gate on the last *sent* value**, so a mod rewriting identical state every update costs no wire.

## 4. Open items

| Item | Code confirms open? | In-game status | Home |
|---|---|---|---|
| Gate 2 — no traffic over a 30 s+ idle stretch with a placed lamp OFF | the crc gate is code-true; the 10 s analog heartbeat now also bounds a burning lamp | not demonstrated | ask user (SD12) |
| Gate 3 — host key deletion on a live fixture reaches the peer (the empty-blob branch of replace) | path exists (`clear_se_object_for_id` then an empty read) | never executed; no GAMMA mod empties a live fixture's table | guide `†` on the replace sentence, or known gap |
| Gate 4b — a queued mutation purged by a release inside the wait window | code path exists (`forget_pending_mutation`) | never had a queue to purge | guide `†`, or known gap |
| Gate 5 — all.spawn static with mod state at join | now the cut sidecar, not blob-only entries | positive case never seen | ask user (SD12) |
| Gate 6 — solo unchanged with the wrap | wrap gates on `XrrIsHosted() or XrrIsConnected()`; solo calls the original only | not run | ask user (SD12) |
| Peer fixture writes stay local until the next host mutation | yes | — | guide known gap (one line) |

## 5. Contradictions

- **SD11** Doc §3: one crc gate; a burning lamp streams at the 2 Hz cap. Code: a second, shape-crc gate
  with a 10 s analog heartbeat (`XRR_SE_ANALOG_MS`) re-arms numeric-only drift. Settled by code.
- **SD13** Doc §2: the wrap is inert on the peer ("peers never send"). Code: it fires on a peer too
  (`XrrIsConnected()`); `xrr_mark_se_object_dirty` routes a peer item to the parts resync and ignores a
  peer fixture (`is_host()` test). Settled by code.
- **SD14** Doc §3/§5: sent with `send_rpc_all_incl_joining`; join completeness by blob-only seed entries.
  Code: `send_rpc_world`; join completeness by the cut sidecar; no `spawn_len == 0` branch exists. Settled
  by code.
- **SD12** Header: gates 2, 3, 4b, 5, 6 unproven. OPEN — ask the user: has any of these been exercised
  since 2026-08-09 (lamp OFF idle, a host key delete on a live fixture, a pickup inside the wait window, an
  all.spawn static with mod state at join, a solo run)? Unanswered ones become `†` / known gaps.

## 6. In-game test status

Gate 1 (lamp toggle propagates) and gate 4a (mutation queued behind a late fixture lands after it) passed on
GAMMA, runs 1–2 (2026-08-09). The three post-run-2 review fixes (send-outcome crc commit, numeric-id guard,
truncation log) are in the code; whether they have run in a build since is part of SD12.

## 7. Drop list

Status header, canonical values, §1 history, §2 the wrap sketch (as built differs), §5 `JOIN_WORLD_SEED`
reuse reasoning and blob-only entries, §6 `peer_stash_chunk` branches, §8 order, §9 gates, §10–§12 runs and
review prose (the fixes are in §2 above as mechanism).

## 8. Code findings

(a) Wrong code comments:
- `sync/xrr_world_objects.cpp`, `xrr_on_world_object_destroy`: was "the seed must forget this id on every
  destroy path, or a recycled id inherits the suppression." Proposed: "the se_object send state must forget
  this id on every destroy path, or a recycled id's first mutation is suppressed by a stale crc."

(b) Suspected defects: none.

## 9. Stale claims in other docs

- `docs/guides/item_sync.md` "The runtime voice of se data" step 2 says "the fixture channel": once the new
  subsection exists, link it (`world_sync_objects.md#…`).
- `docs/gamma/mods/hideout_furniture.md` / `SUPPORT_STATUS.md` may link this doc (grep at close-out).
