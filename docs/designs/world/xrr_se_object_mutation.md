# Runtime `se_object` mutation voice (D3)

Design doc. Status: **IMPLEMENTED, PARTIALLY GATED — testing stopped after run 2
by decision, not by completion.** Gates 1 and 4a pass (§10, §11); gates 2, 3, 4b,
5 and 6 are unproven and stay open. Lands on `feat/runtime-world-seed` with the
rest of the seed lineage. Proto bumped 75 → 76.

Carried forward as accepted-unverified risk:

- **Gate 3 / the empty-blob branch** — the one path the post-run-1 fix exists for
  has never executed. Unreachable through Hideout Furniture (`cleanup_data` has
  no callers; `delete_data`'s caller targets the excluded item id), so the first
  mod in the class that empties a live fixture's table is the real test.
- **Gate 2** — the crc gate is proven on unchanged writes, but never over a long
  idle stretch. A burning lamp legitimately streams at the 2 Hz cap.
- **Gate 5** — the blob-only join path has only ever emitted zero entries.
- **Gate 4b** — the queued-mutation purge on release has never had a queue to purge.
- **Gate 6** — solo behaviour was never re-checked after the wrap went in.

Two deviations from the design as written below:

- §2's `xrr_hosting` cached boolean is not used; the wrap calls the codebase's
  own `XrrIsHosted()` predicate inline. Two luabind hops per `se_save_var`,
  against one more piece of session state to keep correct.
- §6's peer side does **not** apply on arrival when it could. Every received
  mutation goes on the queue and the tick drain is the single apply site —
  dispatch precedes `worldseed::tick` in `XrrNetManager::update`, so the latency
  is zero frames, and one apply site is what stops a newly-arrived batch from
  overtaking an older generation the queue still holds for the same id.

Parent work: `docs/designs/world/xrr_runtime_world_seed.md` (§8a D3 is where this gap was
recorded). Investigation that grounds the exemplar: `docs/gamma/mods/hideout_furniture.md`
§2 I3, §5.

Canonical values read at source 2026-08-09: `XRR_PROTOCOL_VERSION` **75**
(`net/xrr_net_handshake.cpp:14`); last `XrrMsgType` slot `JOIN_WORLD_SEED = 0xB1`, existing
sentinels on it `0xFFFF` (burst reset) / `0xFFFE` (runtime delta). Re-read before coding.

---

## 1. The gap

xrRazom replicates `alife_storage_manager.get_state().se_object[id]` for world entities
**exactly once — at entity creation**: the seed entry's trailing blob field
(`f94be47df`). After that the store is silent. Exemplar: the host toggles a placed lamp —
`ui_furniture_light` → `hf_obj_manager.update_data(id, {is_on=…})` → `se_save_var` — and
the peer's `bind_light_furniture` keeps rendering the stale `is_on` forever.

Nothing about this is furniture-specific. Any mod that mutates `se_save_var` state on a
world entity after creating it is in the class.

Two sub-gaps, one seam:

- **Runtime**: a host-side `se_save_var` write has no voice at all.
- **Join**: the seed's blob rider only covers **seed-carried** entities (runtime-mint
  fixtures). An all.spawn static the host hung `se_save_var` state on (e.g. Hideout
  Furniture's `is_world_obj` conversions of map-native lamps) joins with an empty
  `se_object[id]` on the peer — same lossy runtime/join split the parent plan exists to
  kill, one layer down.

## 2. The trigger — answering the open question

**There is no engine-visible hook.** `se_save_var` (`_g.script:2647`) is a plain Lua
global writing a plain Lua table; the storage manager only touches the engine at
save/load. So the trigger must be a Lua-side seam, and the only honest candidates are:

| Candidate | Verdict |
| --- | --- |
| **Wrap `_G.se_save_var`** | ✅ chosen — see survey below |
| Metatable (`__newindex`) on `se_object` / its sub-tables | ❌ `__newindex` fires only on *new* keys; `se_object[id][k] = v` on an existing table is invisible. Making every sub-table a proxy table changes what `pairs`/`next` return to every mod and to the save serializer — behaviourally invasive, exactly what we never do |
| Periodic C++ scan-diff of the whole `se_object` table | ❌ no dirty signal means hashing every entry every interval; cost scales with world size, not with mutation rate |
| Save-seam capture (`save_state` callback) | ❌ fires on host save only — a toggle would replicate minutes late or never |

**Bypass survey** (what a wrap can miss, checked against the live GAMMA install
2026-08-09): no mod localizes `se_save_var` at load time (`local se_save_var =` — zero
hits across `D:\GAMMA\mods`), so a `_G` wrap catches every caller no matter which
`_g.script` override defined the function. Direct `m_data.se_object[…]` writes exist in
6 mods but are all **cleanup** (nil-ing the entry on unregister — replicated naturally by
the entity release) or **reads**; `parts_match_item` nils an item sub-key (item domain,
out of scope §4). Every genuine state mutation in the install goes through
`se_save_var`. The exemplar's whole surface (`update_data` / `set_data` / `delete_data`)
terminates in it.

**Residual hole, accepted**: a future mod mutating a fetched sub-table in place
(`se_load_var(id,…,k).x = 1` with no write-back) is invisible to any non-polling design.
Escape hatch: `XrrWorld():MarkSeObjectDirty(id)` is Lua-callable, so a one-line per-mod
patch closes any such straggler without touching the wire.

### The wrap

New `xrr_patch_se_store.script` (per-domain patch naming), installed at load like every
other `xrr_patch_*`:

```lua
local orig = se_save_var
function _G.se_save_var(id, name, varname, val)
    orig(id, name, varname, val)
    if xrr_hosting then XrrWorld():MarkSeObjectDirty(id) end
end
```

`xrr_hosting` is a script-local boolean maintained by the session start/end callbacks —
solo overhead is one boolean test, no C++ call. Direction discipline: mod-Lua → our wrap
→ one C++ set-insert. Nothing here is a DLL→Lua→DLL loop (the chain does not originate
in C++), and the flush side (§3) is C++-only.

Peer side the wrap stays inert (`xrr_hosting` false): peers never send. A peer-local
`se_save_var` write (peer clicks the lamp switch) stays local until the next host
mutation clobbers it — same interim asymmetry as placement, resolved by the same future
peer→host intent channel (§7).

## 3. Host side — dirty set, coalesced flush

`MarkSeObjectDirty(id)` inserts into a host-side `xr_set<u16> s_se_dirty` (in
`xrr_world_seed.cpp` — the store rider lives with the channel that owns it). A flush
pass runs from the existing `xrr::worldseed::tick()` site (already on every machine's
tick via `xrr_world_items.cpp:400`), host-gated, at most once per
`XRR_SE_FLUSH_MS = 500`:

For each dirty id:

1. Resolve `alife_object(id)`. Missing → drop silently (the entity died; the release
   voice already told the peer, and vanilla nils the store on unregister on both sides).
2. Eligibility (§4). Ineligible → drop.
3. `xrr_capture_item_se_blob(id)` — the existing class-agnostic capture, unchanged.
4. **Change gate**: crc32 of the blob against `s_se_last_sent[id]`. Equal → drop. This
   is what makes a mod that re-writes identical state every update cost zero wire.
   The map entry is erased from the same seams that call `xrr_world_seed_forget`
   (entity destroy) so a recycled id can never false-negative against a dead entity's
   hash.
5. Append `{id, section, blob}` to this flush's batch.

Non-empty batch → one `XRR_SEED_SE_MUTATE` message (§5) to all peers, including
mid-join ones (same `send_rpc_all_incl_joining` the creation delta uses, same reasoning:
the join whitelist + peer stash make early arrival safe, §6).

Worst case per id: 2 messages/s, each a handful of bytes — bounded by the flush
interval, not by the mod's write rate.

Creation race, benign: `create_object` marks the id dirty (its `set_data` runs before
the entity onlines), so the flush may emit a mutation before the creation delta's
`s_host_seeded` insert. Ordering saves it — same slot, same reliable stream (§5) — and
even a mutation that lands peer-side before the entity exists just parks in the pending
queue (§6) until the creation applies.

## 4. Scope — which ids get a voice

**Eligible: world-parented (`ID_Parent == 0xffff`), non-creature, non-item entities** —
the seed's class exclusions (item / creature / heli / group / sleep-bag / debris)
**without** its runtime-mint + `flCanSave` requirement. Factored as
`xrr_is_se_mutation_eligible(se)` sharing the exclusion helpers with
`xrr_is_static_world_seed_se` rather than duplicating them. That admits both seed
fixtures and all.spawn statics — every id both machines hold by construction under the
shared id space.

Deliberately excluded, and why:

- **Items** — item `se_object` state already travels with `XrrItemSnapshot`'s blob field
  at every ownership seam; a second writer for the same keys is the two-sources-of-truth
  smell. A ground-lying item's mid-lie mutation is the only loss, and no observed mod
  does it.
- **Creatures** — mirror-NPC state is its own domain with its own channels; blindly
  replacing `se_object[npc_id]` would fight whatever per-NPC state peers' own binders
  maintain. Extend later if a real mod in the class shows up, behind the same eligibility
  function.
- **Actor (id 0) / player avatars** — per-machine by definition; replicating the host's
  would be the exact smell the actor-pstor audit exists to catch. The parent check
  doesn't exclude these (an actor is world-parented), so the eligibility function tests
  `id != 0 && !xrr_is_player_dummy(id)` explicitly.

## 5. Wire — reuse `JOIN_WORLD_SEED` 0xB1, third sentinel

```cpp
static constexpr u16 XRR_SEED_SE_MUTATE = 0xFFFD;  // new
```

Payload after the marker: `u16 count`, then `count × { u16 id, sz section,
se-blob field }` — the blob field via the existing `xrr_write_se_blob_field`
(`u8 has [u16 len bytes]?`; `has=0` means "the host's table is now empty — clear
yours"). The section string is the fingerprint the deferred-queue rule demands
(`engine_deferred_id_keyed_queues`): a queued mutation must never land on whatever
entity inherits a recycled number.

Why this slot and not the alternatives:

- The slot's own enum comment already names its cargo: *"the Lua-side per-object state
  (se_save_var keys) the engine packets cannot see"* — same domain, and the
  sentinel-in-the-count pattern is established there (`0xFFFF`/`0xFFFE`). This is the
  CLAUDE.md reuse criterion verbatim.
- **Ordering for free**: creation delta (`0xFFFE`) and mutation (`0xFFFD`) share one
  reliable ordered stream, so a mutation can never overtake the creation it mutates.
- `ITEM_STATE` (0xA7) rejected: it is the per-**item** mutation message — its receiver
  resolves inventory items and its `InvFieldMask` codec has nothing for opaque blobs. A
  lamp is not an item; bolting world fixtures onto it stretches its domain instead of
  reusing one.
- Minting `0xB2` rejected: identical wire shape and domain to what 0xB1 already carries.

Enum comment on `JOIN_WORLD_SEED` gets the new sentinel documented (the comment is part
of the wire change, per the four-point convention). **Proto bump 75 → 76** — an old peer
would read `0xFFFD` as a 65533-entry count and misparse the stream, so it must be
rejected at handshake.

### Join-side completeness — blob-only seed entries

The same sentinel-free machinery closes the join half of §1: the host's seed walk
(`xrr_send_world_seed`) additionally emits, for every **eligible non-seed-carried**
entity whose captured blob is non-empty (all.spawn statics with mod state), a
**blob-only entry**: `{ u16 id, u16 spawn_len = 0, u16 update_len = 0, blob field }`.
`spawn_len == 0` is unambiguous — a real entry always carries an `M_SPAWN` packet — and
today's reader already treats it as invalid, so old-format producers never emitted it.
`apply_seed_entries` gains one branch: `spawn_len == 0` → don't create anything; if the
local id holds a live entity, store the blob against it (deferred through the existing
`s_pending_blobs` Lua-readiness queue); if not, count it `bad` and log — a blob-only
entry targets an all.spawn entity the peer's own world build must produce.

This keeps one entry grammar, one apply loop, one blob queue — no second bulk message,
and rejoin now delivers the same state runtime delivers. (~dozens of entries in
practice: only entities that actually hold `se_save_var` state.)

**Known cost, accepted as implemented**: the walk asks `xrr_capture_item_se_blob`
per eligible non-seed entity to find out whether it holds anything, so the join
pays one `get_state` pcall for every world-parented static in the registry —
thousands, once, behind the load screen. The cheap fix if it ever shows up in a
join profile is to enumerate `se_object`'s own keys once and capture only those
ids; that is an index query, not a second codec, so it stays compatible with the
reuse rule.

## 6. Peer side — replace semantics, pending queue

**Apply is replace, not merge.** `xrr_read_item_se_data` re-stores keys via
`se_save_var` — additive. Correct for creation (the table is virgin) but wrong for
mutation: `delete_data` (key removed host-side) must remove the key peer-side, or the
peer diverges by exactly the keys that die. So the mutation apply nils
`se_object[id]` first, then runs the existing reader — a small
`xrr_clear_se_object(id)` composed with `xrr_read_item_se_data`, **not a fork of it**.
The creation/seed paths keep their current additive call unchanged (virgin table:
identical result).

In `peer_stash_chunk`, the `0xFFFD` branch mirrors the `0xFFFE` one:

- **World up + entity present + section matches** → replace-apply now (Lua is up
  mid-session; if `xrr_se_data_ready()` says otherwise, queue).
- **Entity missing or section mismatch** (creation delta still in flight, or the fixture
  is parked in `s_pending_retries` behind the ghost sweep) → queue
  `{id, section, blob, first_frame}`; drained from `xrr::worldseed::tick()` once the id
  holds a matching entity, same `XRR_SEED_RETRY_FRAMES` deadline, loud give-up.
- **No world yet** (mid-join arrival — 0xB1 is on the `is_join_flow_msg` whitelist, so
  this branch is reachable at menu time) → same queue; everything drains post-load.

Queue hygiene inherits the parent plan's R3 lesson wholesale: `STATIC_RELEASED` and the
`WORLD_OBJECT_REMOVE`/destroy seams purge queued mutations for every id they carry
(fold into `forget_pending_retry` or a sibling), **before** any presence test — a
released fixture's parked mutation must never land on the id's next tenant. The section
fingerprint is the belt to that suspender.

Newest-wins within the queue: a second mutation for an id already queued replaces the
queued blob (never append — applying two generations in order is wasted work and a
window for interleaving with the drain).

## 7. Out of scope, stated

- **Peer→host mutation intent** (peer toggles the lamp for everyone). Same seam family
  as placement intent, explicitly deferred by the parent plan's open decision 4; this
  channel is its prerequisite, not its vehicle.
- **Creatures / items** — §4.
- **D5** (workbench's two-entity identity) — different defect class (entity linkage, not
  store state); own investigation.
- Renaming `xrr_capture_item_se_blob` / `xrr_read_item_se_data` to drop the misleading
  `_item_` — cosmetic commit, separate, if at all.

## 8. Implementation order

Each step independently testable, own commit; `.\check-cpp.ps1` + `luajit` parse-check
after every edit; no build/deploy unprompted.

1. **Replace primitive**: `xrr_clear_se_object(id)` + the replace-apply wrapper in
   `xrr_item_se_data.cpp`. No caller yet — inert.
2. **Runtime voice**: wrap script + `MarkSeObjectDirty` (facade + dirty set) + host
   flush + `0xFFFD` writer/reader + pending queue + purge seams + proto 76.
   → Gates 1–4.
3. **Join blob-only entries**: seed-walk extension + `spawn_len == 0` apply branch.
   → Gate 5.

## 9. Test gates

Two GAMMA machines, Gate 0 of the parent plan (peer not running the host's copied save)
applies to every gate here. Archive logs outside `appdata\`.

| # | Gate | Pass condition |
| --- | --- | --- |
| 1 | Lamp toggle propagates | host toggles placed lamp on/off → peer's lamp follows within ~1 s, both directions, repeatedly; peer log shows mutate applies, `is_on` matches |
| 2 | Change gate holds | idle session with placed furniture: zero `SE_MUTATE` traffic while nothing is toggled (the re-write-same-state class costs nothing) |
| 3 | Key deletion | host `delete_data` path (furniture state cleared without release): peer's `se_load_var` goes nil — replace semantics, not merge |
| 4 | Mutation vs retry window | rejoin (fixture parked in `s_pending_retries` ~8 s), host toggles the lamp inside the window → queued mutation lands after the fixture does, final state correct; pickup inside the window → mutation purged, no phantom apply |
| 5 | all.spawn static at join | host hangs mod state on a map-native entity (hf `is_world_obj` lamp), peer rejoins → state present without any runtime toggle — the blob-only entry path |
| 6 | Solo unchanged | wrap installed, no session: one boolean test per `se_save_var`, no traffic, vanilla behaviour byte-identical |

## 10. Run 1 — GAMMA pair, 02:58–03:07

Build deployed with `-SkipFlatten` (peer keeps its own appdata/save). Host
`D:\Anomaly`, peer `D:\Games\Anomaly GAMMA Peer`.

**Gate 1 PASS.** Placed lamp id 6124 `placeable_light_altar`, toggled both ways,
peer follows. 835 host sends / 835 peer receives — zero loss. Mechanism confirmed
at source, not just by log: `bind_light_furniture.script:102` re-reads `is_on`
from the store every tick, which is what the replace-apply drives.

**Queue path confirmed as a by-product.** 806 applies against 835 receives: the
difference is newest-wins supersession, including a 23-event burst at 03:00:13
while the peer had no world, folded into one apply at 03:00:15.223 immediately
after `deferred blobs flushed`. No give-ups, no section mismatches, no
session-end drops.

**Gate 2 — the gate as written does not fit this mod; re-run needed.** The crc
gate demonstrably holds: two gaps (4.0 s at 02:59:44, 2.9 s at 02:59:58) where
the binder called `save_data()` every tick with an unchanged `condition` and zero
bytes left the host. But a *burning* lamp is not idle — `:185` decrements
`self.fuel` per tick and `:225` writes it — so the blob genuinely changes and the
channel streams at its 2 Hz design cap for as long as the lamp burns (835 sends
over 7m10s ≈ 1.94/s, 77 B each). Re-run gate 2 with the lamp OFF.

The streamed value is inert during the session: the peer's binder reads
`condition` once at init (`:87`), then tracks its own `self.fuel` and overwrites
the store every tick (`:195`), so the host's value is clobbered next frame and
the peer depletes at the same rate regardless. It only decides the value at the
next load.

**Gate 5 not exercised.** Both joins reported `0 blob-only` — this world holds no
all.spawn static carrying mod state (hf's `is_world_obj` conversion unused). The
path ran and correctly emitted nothing; the positive case is unproven.

Gates 3, 4, 6 unrun.

### Defect found by source review after the run (fixed, unbuilt)

Replace semantics nil'd `se_object[id]` wholesale. Vanilla's own delete
(`se_save_var(id,…,nil)`, which is `hf_obj_manager.delete_data`) leaves the table
**alive** with its `name` key and removes only the data key — and the capture
strips `name`, so "host dropped its last data key" reached the peer as a count-0
blob and erased the entry entirely. Mod binders index that table unguarded
(`bind_light_furniture.script:102`, `bind_hf_base.script:10`), so a host
`delete_data` on a live fixture would have crashed the peer on a state the host
never has. `clear_se_object_for_id` now drops data keys only, stopping at the
same line the capture does. Not reachable through this mod (`cleanup_data` has no
callers, and `delete_data`'s one caller targets the *item* id, which eligibility
excludes) — gate 3 is what would have found it.

## 11. Run 2 — GAMMA pair, 03:21–03:23 (fix built in)

Lamp id 2799. 54 host sends / 54 peer receives / 35 applies — zero loss, 19
newest-wins supersessions. Clean exits both sides, no new error families.

**Gate 4 first half PASS, textbook.** Timeline:

| time | where | event |
| --- | --- | --- |
| 03:22:36.798 | host | first mutation — 396 ms BEFORE the lamp onlines |
| 03:22:37.194 | host | `[LSS] Spawning object [placeable_light_altar2799]` |
| 03:22:37.203 | host | creation delta for 2799 |
| 03:22:42.954 | peer | delta arrives, id 2799 locally wears `zone_burning_fuzz` → queued for retry; the mutation backlog queues behind it |
| 03:22:45.346 | peer | ghost sweep frees the id → `retry applied: id=2799 … blobs=1` → `deferred blobs flushed` → **`mutate applied: id=2799` in the same tick** |

That last line is `tick()`'s stated ordering (retries → blobs → mutations)
verified in the wild. The 19 supersessions are exactly the ~8.5 s pre-fixture
window at ~2/s collapsing to one apply.

The early first send is §3's predicted benign creation race, observed:
`placeable_furniture.script:146` runs `set_data(obj.id, {})` at CSE creation, so
the id is dirty before it onlines. Ordering on the shared reliable stream plus
the pending queue absorbed it exactly as designed.

**Gate 4 second half NOT exercised.** The pickup (`STATIC_RELEASED id=2799`,
03:23:08.390) came 23 s after the fixture landed, with an empty queue — the last
mutation had applied 337 ms earlier — so `forget_pending_mutation` correctly
logged nothing. The purge path is still untested; it needs a pickup *inside* the
retry window.

**Gate 2 still not demonstrated.** Only three silent gaps (1.5 s, 1.5 s, 3.0 s);
the 84 s before 03:22:36 had no lamp placed at all, so it proves nothing. Needs a
stretch of 30 s+ with the lamp placed and OFF.

The `name`-preserving clear ran 35 times in its common path with no regression.
Its empty-blob branch is still gate 3.

## 12. Post-run review fixes (unbuilt, untested)

Three findings from review after run 2. All fixed; **none are in the deployed
binaries.**

**1 — crc committed before the send outcome (major).** `flush_se_mutations` wrote
`s_se_last_crc[id]` while building the batch, then fired one unchunked reliable
message. A failed reliable send is a drop, not a retry (`xrr_net_rpc.cpp:408-411`),
so a dropped batch left the crc claiming "peers have this" — permanently invisible
until the next genuine change, which a write-once mod never makes. Reachable
without any exotic mod: the first flush of a session has no crc baseline, so every
dirty id ships at once.

Fixed on both axes. The batch now chunks at `XRR_BULK_CHUNK_BYTES` with
JoinBulkChunker's flush-before-write rule (the chunker itself can't be reused —
it targets one connection, this is a broadcast). And crc entries are staged and
committed only after the send reports success; on failure the batch's ids go back
on `s_se_dirty` for the next flush.

That needed a result from the outbound stack, which was `void` throughout.
`XrrRpcDispatcher::send_reliable`, `broadcast_reliable` (false if ANY recipient
failed) and `XrrNetManager::send_rpc_all_incl_joining` now return `bool`. No call
site changed — all 41 are statement-context, none takes the address, none is
virtual — so every other channel is byte-identical and any future edge-triggered
sender gets the same ability.

One correction to the finding as filed: the 1100-byte cap is not a reliable-path
requirement. It exists because GNS silently drops **unreliable** packets over
~1200 bytes (`xrr_ai_broadcast.h:5-8`); reliable messages fragment and reassemble,
and JoinBulkChunker's own comment allows a single oversized entry to ship whole.
The chunking is convention-matching insurance against buffer pressure, not a
correctness fix — the crc ordering is the correctness fix.

**2 — non-numeric id breaks the caller (minor).** The wrap forwarded `id` straight
into a luabind `u32`. Vanilla `se_save_var` accepts any table-key type, so a mod
passing a non-number would have gone from working to a "no matching overload"
Lua error on a hosting machine. Guarded with `type(id) == "number"` — a
non-numeric key is never an alife id, so nothing replicable is lost.

**3 — silent truncated batch (minor).** A corrupt batch `break`s the entry loop;
only the info-level `mutate rx` line was emitted, unlike the neighbouring paths
that count and report `bad`. Now logs a `!` line naming entries read, expected and
dropped.
