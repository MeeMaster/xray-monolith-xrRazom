# Peer m_data persistence — full sweep, per-key deltas

**Status:** Implemented on `fix/peer-hit-callback-seam` (2026-09-12), deployed to GAMMA;
G1–G6 passed across runs 1 and 2 (§7), sweep cost measured at 77 µs avg / 460 µs max. Two
log tweaks after run 2 (per-key timing always collected, boundary sweeps always log) are
static-checked and unbuilt. Uncommitted. Derived against `64d273b72` plus the uncommitted `sub_filter` / `register()`
change on the same branch (`xrRazom/gamedata/scripts/xrr_peer_mdata.script`,
`xrr_patch_experience_framework.script`), which this design assumed lands first.
**Supersedes:** §7c of `docs/designs/session/xrr_actor_pstor_ownership.md` (the key rotation). §7, §7b,
§7d, §7e stand — the manifest, the boundary fires, the world-create apply and the gear-bundle
ride are untouched.
**Classification:** general gap in xrRazom proper. One wire payload reshaped (proto bump),
one sidecar version, no new `XrrMsgType`.

## 1. The flaw, from the code

The refresh loop is `xrr_peer_mdata_tick` (`src/xrGame/xrRazom/sync/xrr_peer_pstor.cpp:984`).
Every `REPORT_PERIOD_MS` (5000, `:21`) it visits **one** manifest key (`:991-993`), re-encodes
it through `xrr_peer_mdata_live_key` (`:562-578` → `xrr_peer_mdata.script:158`), diffs the
bytes against `s_mdata_cache` (`:1015`), and only on a change concatenates the whole blob from
the caches (`assemble_mdata_blob`, `:606`) and ships it as `PEER_PSTOR` sub `0x02` (`:642`).
The host stores the blob as opaque bytes (`handle_mdata`, `:454` → `PeerPlayerData::mdata_blob`,
`player/xrr_peer_data.h:156`), writes it into the sidecar at save (`player/xrr_peer_db.cpp:461`)
and hands it back inside `WORLD_CREATE` (`net/xrr_net_send_level.cpp:174`).

So a key's staleness is `manifest_count × 5 s`, and every manifest addition widens it. §7c
chose that knowingly ("per-tick cost is O(largest single key), not O(manifest)") to keep the
per-tick cost flat as the manifest grows toward ~83 mods. That trade was wrong in both
directions: the per-tick cost it protected sums to a few hundred microseconds per 5 s even on
today's Lua path (§2), and the window it gave away is what lost the skill point.

**The evidence (GAMMA, 2026-09-12, host `D:\Anomaly`, peer `D:\Games\Anomaly GAMMA Peer`)**,
read from both logs and attributed by their `cwd` lines:

| time | machine | line |
| --- | --- | --- |
| 03:05:29.785 | peer | `tick: 'experience_framework_savedata' 90us, 4496 B` — the EF key's turn |
| 03:05:29.799 | host | `Gork: mdata stored 4496 B` |
| (after) | peer | skill point spent; the key's next turn is 16 × 5 s = 80 s away |
| 03:06:02.376 | host | `[PeerDb] Saved 4 peers to '…quicksave_18.xrr_peers'` — sidecar holds the 03:05:29 copy |
| 03:06:06.820 | peer | `save: 4504 B (level change)` — the reload's `LOAD_LEVEL` harvest, post-spend |
| 03:06:07.451 | host | `Gork: mdata stored 4504 B` — lands in memory only |
| 03:06:15.804 | host | `[PeerDb] Loaded 4 peers from '…quicksave_18.xrr_peers'` — memory copy discarded, by design |
| 03:06:18.574 | peer | `blob captured 'tick', game-age 170s` → `applied 15 keys (4496 B)` — pre-spend blob restored |

The sidecar reload discarding the in-memory blob is **correct**: a save load rolls the world
back to the save instant, and the peer's record must roll back with it (§7c, "Host crash /
quit-without-save"). The defect is solely that the sidecar held a 33 s-old copy of the key
at the save instant. The fix is freshness at the host, not sidecar timing.

## 2. Cost model — what actually costs

Three numbers are measured; the second is routinely misread as "the encode".

- **The `save_state` registry fire: 51–70 ms on GAMMA** (`docs/audits/xrr_actor_pstor_stage0_results.md`
  §5), dominated by per-NPC binder subscribers, scaling with online-NPC count. It stays off
  every periodic path. This design fires it exactly where §7 does: join prime, level change,
  session end.
- **`encode_live_key`: 4–191 µs per key** (peer log, `tick:` lines: EF 90 / 191 µs,
  `skills_levels` 14 / 18 µs, `gameplay_peace_zone` 4 µs). But that path is not "a table read
  plus a PSTOR encode". It is: `lua_getglobal` + `pcall` into `xrr_peer_mdata_live_key`
  (`xrr_peer_mdata.script:158`), which calls `encode_value` (`:91`) — a **full recursive deep
  copy of the key's table into fresh Lua tables** (for the CTime rewrite at `:92-94`) — and
  only then `pstor_write_value` walking the *copy* (`xrr_pstor_serialize.cpp:55`) into a
  freshly allocated `XrrWriter`. For the 4.5 KB EF key that is a few hundred Lua table
  allocations every visit, all garbage a moment later. How the 191 µs splits between the copy
  and the walk is **not measured** — the log has no number for a bare walk, and the pstor
  reporter's full snapshot on the same tick has no timing line either (its "no observed frame
  cost" is an absence of complaint, not a measurement). The design's claim is only that the
  copy is avoidable work and the GC garbage it makes is the part a single-threaded engine
  feels; G3 puts the number on the walk.
- **The blob: 4496 B, every send carries all keys.** The log shows the consequence: two sends
  at 03:04:09 and 03:04:14 (EF then `skills_levels`, 5 s apart) moved 9 KB reliable for two
  small changes, and the host copied 4.5 KB into `mdata_blob` each time. With EF the blob
  tripled (1.2 KB → 4.5 KB in one manifest entry); the next ten mods do the same again.

The comparator that already runs on this tick: `xrr_peer_pstor_tick` (`:768`) serialises the
**entire** capturable actor pstor every 5 s (`snapshot_capturable`, `:239`) — G2-verified, no
observed frame cost. Encoding ~4.5 KB of manifest tables every 5 s is the same class of work.
The rotation was amortising a cost that was never on the critical path.

## 3. Directions evaluated

| | per-tick CPU (unchanged state) | on change | wire per change | host change | per-key staleness |
| --- | --- | --- | --- | --- | --- |
| **A. rotation (today)** | 1 key via Lua copy, 4–191 µs | concat 4.5 KB | 4.5 KB | none | 80 s, grows with manifest |
| **B. all keys via today's Lua `live_key`** | ~0.3–0.5 ms + Lua GC garbage every 5 s | concat 4.5 KB | 4.5 KB | none | 5 s |
| **C. all keys, C++ walk of the live table, whole blob** | walk only, no Lua alloc (unmeasured; gate G3, bar 1 ms) | concat 4.5 KB | 4.5 KB | none | 5 s |
| **D. C++ walk + per-key delta (recommended)** | as C | encode the changed key only | ~key size (50–500 B; EF 4.5 KB) | map instead of blob; sidecar v14; assemble at join | 5 s |
| **E. hash while walking, no encode** | as C minus the byte writes and the memcmp | walk again to encode | as D | as D | 5 s |
| **F. dirty tracking** | ~0 | — | — | — | not achievable, §3.2 |
| **G. sweep on `HOST_GAME_SAVED`** | — | — | — | — | does not reach the file, §3.3 |

### 3.1 Why D over B and C

B fixes the window with a one-line change (visit every key) and is the fallback if D is
judged too much for the gain — but it keeps the Lua deep copy on the periodic path and makes
every change a 4.5 KB send. C removes the copy. D additionally makes wire and host cost
proportional to what changed, which is the only one of the three that stays flat as the
manifest grows: a whole-blob send per change is `O(manifest bytes)` per 5 s under any key
with continuous change (`psy_table`, EF `XP` while fighting), and the host copies and later
writes the same bytes. D also drops peer-side blob assembly entirely, and it is *not* a new
shape — it is the exact shape the pstor bucket already ships on the same message:
`PEER_PSTOR` sub `0x00` is `u16 count, [str key, u16 len, bytes]*` with `len 0` = delete
(`report`, `:365-386`; `handle_delta`, `:399`), stored host-side as `PeerPlayerData::pstor`
(`xrr_peer_data.h:153`) and written to the sidecar per key (`xrr_peer_db.cpp:453-460`). The
m_data channel becomes the second user of that shape instead of the only blob on the message.

### 3.2 Why not E (hashing) or F (dirty tracking)

Once the Lua copy is gone, the cost of a key visit **is the `lua_next` traversal** (type
dispatch, `lua_tolstring`, recursion). Hashing removes only the byte writes into a reused
buffer and a `memcmp` — a minority of that — and costs a second traversal on every change to
produce the bytes, plus a 64-bit-collision argument the exact-bytes diff never needs. The
encode-into-scratch walk *is* the fingerprint, and the payload is already in hand when it
differs. E is not worth its reasoning; measure C/D first (G3), revisit only if a sweep ever
approaches 1 ms.

F has no mechanism. LuaJIT exposes no table write hook or version counter through the C API;
`__newindex` fires only for keys absent from a table that carries a metatable, never for an
existing key's update or a nested write, and the manifest mods hold their tables by direct
reference (`haru_skills.script:255`, `experience_core.script:370-371`) — a proxy installed on
`m_data.key` would not be the table they mutate. The one write funnel the engine has is
`save_state`, which is the fire this whole channel exists to avoid. Per-mod "touch" hooks
from `xrr_patch_*` (the shape `xrr_world_mdata_touch` gives the host, `xrr_world_mdata.cpp:167`)
could shave the last 5 s for one mod at a time; they are per-mod knowledge in the mechanism and
buy nothing a 5 s sweep does not.

### 3.3 Why G is not in this design

The peer receives `HOST_GAME_SAVED` (`xrr_net_rpc.cpp:519`) after the sidecar is on disk
(`xrr_on_alife_save`, `xrr_mirror_registry.cpp:436-444`, from `alife_storage_manager.cpp:112`).
A sweep triggered by it can only freshen the host's **memory** copy, which the next 5 s tick
freshens anyway, and which the save-then-reload flow discards (§1) and the quit-without-save
flow never writes. It closes nothing under a 5 s sweep. Closing the residual ≤ 5 s + RTT
window at the save instant would need the host to **rewrite the sidecar** when a peer delta
lands shortly after a save — the point fix §7c dropped as "not worth its machinery". It stays
dropped: 5 s staleness is the accepted bound (brief), and the machinery is a second sidecar
write path with its own ordering against the transition's keep-live one-shot
(`consume_peerdb_keep_live`, `xrr_host_transition.h:80`, consumed at
`xrr_net_level_change.cpp:859`).

## 4. Design

### 4.1 Peer: one C++ sweep per tick

State: `s_mdata_keys` (manifest, read once at arm as today, `:671`), `s_mdata_subs`
(key → sub-key list, from `sub_filter`), `s_mdata_cache` (key → bytes the host holds, as
today), and one **persistent scratch `XrrWriter`** whose `buf.clear()` keeps capacity — after
the first sweep the steady state allocates nothing.

Per `REPORT_PERIOD_MS` tick (`xrr_peer_mdata_tick`, same call site `xrr_net_manager.cpp:828`):

1. `alife_storage_manager.get_state()` once (a `lua_getglobal` + `lua_getfield` + `pcall`;
   the table identity is `m_data` at `alife_storage_manager.script:19`, replaced only by a
   load — cheap enough per tick, so no cached reference to go stale).
2. For every manifest key: `lua_rawget` the value, encode it **directly off the live table**
   into the scratch writer (§4.2), compare to the cache entry. Absent value with a cache
   entry → delete. Changed → append `key, len, bytes` to the delta writer, update the cache.
3. If anything changed, send the delta (chunked at `XRR_BULK_CHUNK_BYTES − 256` exactly as
   `send_delta_chunk`, `:325`, with the sub byte parameterised). Log one terse line per send,
   pstor-reporter style: `sweep: 2 keys (312 B)`.

**Timing is emitted independently of sends** — the unchanged-state cost is the number the
whole argument turns on and an idle peer sends nothing. The sweep accumulates per-sweep µs
and logs once a minute: `sweep: 12 runs, max 84us, avg 41us (slowest key '…' 30us)`. The
first minute's line is unconditional (one per session, so the number exists even when nobody
set the flag); later ones need `dump_timing`. A send line names what went out
(`sweep(tick): 2 keys, 0 deleted (3813 B): skills_levels experience_framework_savedata`,
deletes with a `-`), so a key that re-sends every tick is identifiable from the log alone —
but since `skills_levels` moves on every step, a tick's plain updates log only under
`dump_sends`; boundary sweeps and deletes always log. The host mirrors that: its
`stored N keys` line fires only on a delete or a change in how many keys it holds, and the
over-cap error is once per key until it shrinks.

Cost bound: one traversal of every manifest key's live table every 5 s, zero Lua allocation,
zero C++ allocation after warm-up. The absolute number is unmeasured (§2); the bar is 1 ms
per sweep (G3). The knob if a measurement ever disagrees is per-frame spreading (visit
`ceil(n / frames_per_period)` keys per frame with a cursor) — a ten-line change to the loop,
not a design change, and not built until a number asks for it.

**Caps are enforced peer-side, identically to the host's.** The cache means "what the host
holds", so an entry the host would drop must never be committed as sent. Before an entry is
appended: key ≤ `KEY_MAX`, value ≤ the per-key cap (checked *before* the `u16` cast — `report`,
`:369`, casts unchecked today and gets away with it only because its 4096 cap fits), and the
running bucket total (cache bytes − old entry + new entry) ≤ `TOTAL_MAX`, entry count ≤
`COUNT_MAX`. An over-cap key is refused loudly and keeps its previous cache bytes (the host
keeps its last good copy), exactly the pstor reporter's rule (`snapshot_capturable`, `:288-315`).
The host's own checks then reject only corruption, never a well-formed peer.

### 4.2 The encoder: C++, CTime-aware, sub-filter-aware

A sibling of `pstor_write_value` in `xrr_pstor_serialize.cpp`, `pstor_write_mdata_value`,
differing in one case: a **userdata that is a `CTime`** is written as the tagged table
`{ __xrr_ctime = { Y = …, M = …, D = …, h = …, m = …, s = …, ms = … } }` — seven
`PSTOR_STRING`-keyed numbers, the exact shape `utils_data.CTime_to_table` returns
(`utils_data.script:288-292`) and `CTime_from_table` reads back (`:294`). Note the userdata
skip in today's codec sits in the **parent table loop** (`xrr_pstor_serialize.cpp:99-100`), not
in the value `switch`, so the variant touches both the loop condition and a `LUA_TUSERDATA`
case. Any other userdata is skipped as today.

How the walk recognises and reads a CTime — no luabind: at arm, C++ obtains the CTime metatable
once (`game.CTime()` → `lua_getmetatable`, held as a registry ref — the same
`getmetatable(game.CTime())` cache `is_ctime` uses, `xrr_peer_mdata.script:81-89`); in the
walk a userdata is a `lua_getmetatable` + `lua_rawequal` (one compare); on a match, one `pcall`
of `utils_data.CTime_to_table` yields the seven-field table, encoded under the tag. A luabind
`object_cast` was considered and rejected: there is no precedent for it in `xrRazom/`, it takes a
registry ref per userdata and a class-registry lookup per cast, and the nothrow form is
mandatory. The `pcall` is not a DLL→Lua→DLL loop — Lua does the component split. The case is
rare (§7b: GAMMA mods flatten their CTime themselves; EF `experience_tasks.script:349` does),
so it costs nothing measurable and is gated by G10 so the branch is not shipped untested.

Depth: the tag table and its inner table consume the same two recursion levels the Lua path
spends on them (`encode_value`, `:92-94`, then `pstor_write_value` on the copy), so a value
near the depth floor serialises the same way. Byte-equality with a pre-v14 blob is **not** a
requirement — where the bytes differ for equal content the first sweep after the migration
emits one small delta for that key, once.

This is the CTime rewrite `encode_value` does in Lua, moved to the walk, so the Lua deep copy
has no remaining purpose on the peer path: `xrr_peer_mdata_live_key`, `collect` and `stamp`
are deleted. `decode_value` (`:108`) and the apply's decode are unchanged — the tagged-table
shape on the wire is what they read today.

Sub-filtered keys (EF): the sweep writes a `PSTOR_TABLE` holding only the listed sub-keys,
read by `lua_rawget` on the live value. Values encode at `MDATA_VALUE_DEPTH` (7) as today,
sub-values one less. **None of the subs present is not a delete** — a key's encode is
three-way (`KeyEncode`): `nil` in `m_data` → delete, at least one sub present → encode,
anything else → skipped, the cache entry untouched and nothing reported. The mod owning the
key simply has not filled its half yet, and since the cache is seeded from the host's own blob
(§4.5), reporting absence there would erase the host's stored copy of the key.

Field order: the encoder writes in `lua_next` order, as today. A mod that rebuilds a table with
equal content may emit one spurious delta for that key; under per-key sends that is ~100 B,
harmless, and it is exactly the case §7c's G10 showed does not happen in steady state. Sorting
keys at encode is the escape hatch if a log ever shows it hot — not built.

### 4.3 Wire: `PEER_PSTOR` sub `0x02` becomes a delta

```
u8  sub = 0x02 (XRR_PSTOR_MDATA)
u16 count
count × [ str key | u16 len | len bytes ]      len 0 = delete
```

Same entry shape as sub `0x00`, so the host reader is `handle_delta` generalised over its
target map and **all** of its caps and its log tag (`:399-448` →
`xrr_pstor_store_delta_entries(rd, map, caps, who, tag)`, `caps` = key / value / count / total,
`who` the peer's nickname for the log line), called for
both subs. Its drops (`:429`, `:440`) become corruption-only, because the peer enforces the same
caps before committing an entry to its cache (§4.1) — without that mirror a host-side drop
would leave the peer's cache claiming the host holds bytes it refused. **This changes an existing message's payload → `XRR_PROTOCOL_VERSION` 100 → 101**
(`xrr_net_handshake.cpp:19`); a stale peer rejects at HELLO instead of feeding a blob into a
delta reader. No new `XrrMsgType`, no new sub-action: the restore direction keeps riding
`WORLD_CREATE` byte-for-byte (§4.4).

Caps (`xrr_peer_pstor.h:16-19`): key ≤ 64 as now; **per-key value cap for this map is
32 KB** (the pstor bucket's 4096 would reject today's 4.5 KB EF key; `u16 len` bounds it below
64 KB; 32 KB leaves the whole 64 KB bucket cap meaningful across ≥ 2 keys); bucket total
64 KB as now; entry count 256 as now.

Rejected alternative, for the record: prefixing m_data keys into the *pstor* bucket
(`"m:" + key`) to get zero wire and host change. The two maps restore at different points
(pstor in Phase A after the actor exists, `xrr_peer_pstor_send_restore`, `:892`; m_data at
world-create ahead of the gear, §7e) and under different caps — a prefix convention would leak
into both host paths. Two maps, one reader.

### 4.4 Host: a map, sidecar v14, assembly at join

- `PeerPlayerData::mdata_blob` → `std::map<xr_string, xr_vector<u8>> mdata` plus
  `u64 mdata_at` = host game time (`ALife::_TIME_ID`) of the most recent store. Store cost per
  delta: map insert per changed key; nothing is deserialised, the host still never reads the
  values. `mdata_at` is written only when the time source is non-zero:
  `xrr_game_time_now_ms()` returns 0 with no alife up (`xrr_net_send_level.cpp:116-124`), which
  is exactly when a departing peer's level-change delta can land, and 0 must keep meaning
  "age unknown" rather than overwrite a real stamp.
- **Sidecar v14** (`XRR_PEERS_VERSION` 13 → 14, `xrr_peer_db.cpp:271`): the map written exactly
  as the pstor bucket is, then `mdata_at`, ahead of v13's `last_seen` tail. **This is the first
  version that replaces a tail field instead of appending one** — v12's `u32 len + blob` becomes
  `u16 count + entries + u64`, so the load is an explicit `version >= 14 ? map : blob` branch,
  not the strict-prefix read the file's header promises for v9–v13; that comment
  is updated with the change. **v12/v13 files load**: the blob is split into the map
  (`split_mdata_blob`, `:584`, which stays in `sync/` because it needs the codec's
  `skip_pstor_value` — `player/xrr_peer_db.cpp` calls it, it does not absorb it) with its
  `__xrr_meta` entry dropped and `mdata_at = 0`. The old blob was written under no per-key cap,
  so the migrated map is trimmed to the v14 loader's caps (`trim_migrated_mdata`, one log line
  per dropped key): a record the next load would refuse takes the whole sidecar with it.
  `XRR_PEERS_VERSION_MIN` stays 9.
- **`WORLD_CREATE`** (`xrr_net_send_level.cpp:170-178`): `u32 len + blob`, then a `u64` store
  time (`mdata_at`, 0 = unknown). The host assembles the blob from the map by concatenation —
  `PSTOR_TABLE, u16 n, [PSTOR_STRING key, value bytes]*` — which is `assemble_mdata_blob`
  (`:606`) moved host-side. **The store time travels beside the block, never as a key inside
  it**: the blob is the peer's own `m_data`, and a host-authored entry among its keys had to be
  hand-written in raw PSTOR bytes, filtered back out at every split, and read by Lua. **An empty
  map assembles to `len 0`**, not to a three-byte empty table: `xrr_peer_mdata_apply`'s
  `blob.empty()` branch is the first-session path and must keep firing. The peer's Lua
  `xrr_peer_mdata_apply` keeps its decode and overlay as-is and knows nothing of the time; C++
  logs the age (`xrr_game_time_now_ms()` − `at`) on the apply line. Assembly is per join, not
  per tick, so its cost is irrelevant.

Time base: `mdata_at` is host game time, and the peer's clock is synced to the host's (applied
earlier in the same `WORLD_CREATE`), so the age computed peer-side is meaningful.

### 4.5 Boundaries and arming — unchanged discipline, one function

- **Session end** (`send_final_peer_reports`, `xrr_net_manager.cpp:1509`) and **level change**
  (`xrr_peer_pstor_on_level_change`, `:783`, from `xrr_rpc_join.cpp:1440`): fire the prime
  (`xrr_peer_mdata_prime`, the registry fire, 51–70 ms, once) and then **run the same sweep**.
  The sweep against the cache emits exactly the keys the fire changed — copy-class keys get
  their boundary refresh here (§5), alias-class keys are usually already current. The separate
  `collect` + full-blob path and the post-harvest cache split (`:974-981`) are deleted: one
  encoder, one sender, one cache.
- **Level change** then disarms and clears the cache as today (`:793-799`); the rejoin's
  `WORLD_CREATE` blob applies, the world-ready `xrr_peer_mdata_fire_if_ready` (`:1062`) primes
  and arms.
- **Arm / seed — from the delivered blob, not from a re-encode.** Today `seed_mdata_rotation`
  (`:671`) re-encodes every key after the prime and sends nothing. Under a per-key map that
  rule has a hole: the host's map is only ever mutated per key, so a key that went absent
  **while the channel was disarmed** (nil'd by a mod across a level change — §7c's
  `disguise_state` finding) would never receive its `len 0`, stay in the host map, and be
  re-applied at every later join. The whole-blob path deleted it by omission; the map needs
  the delete stated. So the cache is seeded with the **host's truth**: `xrr_peer_mdata_apply`
  splits the applied `WORLD_CREATE` blob into `s_mdata_cache` (the peer-side `split_mdata_blob`
  it already runs after a harvest, `:974-981`, moved to the apply — before `XrrPendingRestore`
  clears the bytes, `xrr_pending_restore.cpp:141`), and the first sweep after the world-ready
  arm diffs live state against it. That sweep emits: `len 0` for every host-held key now
  absent, and one delta for any key whose bytes differ — including equal-content keys the
  decode re-ordered and keys a mod's `load_state` normalised. A cache key that is no longer on
  the manifest (a manifest shrink, or a mod uninstalled) is deleted the same way — the sweep
  walks the union of manifest and cache keys, so the host map converges on the manifest instead
  of carrying orphans forever. That is a bounded one-time join cost (≤ the blob's size, once)
  in exchange for a cache that always means "what the host holds". A failed apply seeds nothing
  and never arms, as today.
- `s_mdata_applied` / `s_mdata_armed` latches, the not-armed error line at the final boundary
  (`:943-955`), and the never-arm-on-failed-apply rule are all kept as-is.

### 4.6 Lua surface after

`xrr_peer_mdata.script` keeps: `manifest`, `sub_filter`, `register()`, `dump_timing`
(`dump_keys` goes with `collect`, its only reader), `encode_value` / `decode_value` and their `_G.xrr_mdata_encode` / `_decode`
exports (`:221-222` — still used by `xrr_item_mdata.script:117,171` and
`xrr_world_mdata.script:46,55`; only the *peer* path stops calling the encoder),
`xrr_peer_mdata_prime`, `xrr_peer_mdata_apply`, the `xrr_item_mdata_ensure_tables` hook.
`xrr_peer_mdata_manifest()` also returns `sub_filter` (second return value, read at arm).
Deleted: `xrr_peer_mdata_collect`, `xrr_peer_mdata_live_key`, `xrr_peer_mdata_stamp`.

No DLL → Lua → DLL loop is introduced: the sweep calls `get_state()` (Lua returns a table) and
nothing else; `prime` fires the registry and returns.

### 4.7 File-level shape

The m_data half of `xrr_peer_pstor.cpp` (`:40-66`, `:450-473`, `:557-762`, `:938-1068`, ~450
lines) is being rewritten anyway; it moves to `sync/xrr_peer_mdata.cpp` / `.h` with the
entry points it already has (`send`, `tick`, `apply`, `fire_if_ready`, `handle` for sub
`0x02`) plus the host half (store, sidecar split, join assembly). `xrr_peer_pstor.cpp` keeps
the pstor bucket and exposes `store_delta_entries` and `send_delta_chunk` for both. The
`WORLD_CREATE` writer (`xrr_net_send_level.cpp`) calls the assembly. **The file split lands as
its own pure-move commit, first**, so a regression in the wire, sidecar or seed change is
never confused with a move. Expected net size after both: fewer lines than today (no assembly
on the peer, no split-after-harvest, no Lua encoder).

## 5. Contract — what this can and cannot make exact

Between boundaries the sweep reads **live tables**. Its exactness for a key is decided by how
the owning mod writes `m_data`:

- **Alias class — exact to within 5 s.** The mod stores its live table in `m_data` and mutates
  it in place: `haru_skills.script:255` (`m_data.skills_levels = skills_levels`), EF
  `experience_core.script:370-371` (`XP`, `skills_savedata`). The evidence case (a skill point
  spent into `skills_savedata`) is this class: the point would have shipped on the next tick.
  **Two of the brief's copy-class examples are alias class by source**: EF
  `experience_tasks.script:347-348` assigns the module locals `curr_tasks` / `prev_tasks`
  (`:23-24`, never re-pointed except by `load_state` at `:354-355`, which points them *at* the
  `m_data` table), and `experience_potions.script:141` assigns the module local `buff` (`:19`,
  likewise only re-pointed by `load_state` at `:146`). After the join prime both hold the live
  object, and the sweep sees every in-place write. The alias is established by the first
  `save_state` fire — before it the key is `nil` — which is exactly what the prime is for.
  `grok_doom_weapons_inspect` is the same class with a twist: `save_state` aliases (`:58`) but
  `load_state` re-points the module local (`:66`, `:74`), orphaning `m_data`'s copy — §7c called
  it copy-class for that reason. Under the current order (apply fires `load_state`, then the
  world-ready prime fires `save_state`, §7e) the prime re-aliases it, so it too is live from arm
  onward.
- **Copy class — exact at boundaries only.** The mod builds the value inside `save_state`:
  EF `experience_traits.script:233-236` (`traits_savedata` rebuilt from `db_traits` on every
  fire), and EF `experience_tasks.script:349` (`tasks_manager.last_ctime`, a fresh
  `CTime_to_table` on every fire — so the EF key is mixed: its task lists are live, that one
  sub-value is boundary-fresh). These are refreshed by the prime at join, level change and
  session end — never on the tick, because the only way to refresh them is the registry fire
  (§2). A peer crash loses their changes since the last boundary. **No live-read scheme can do
  better for this class**; the per-mod remedy, when one is worth it, is an `xrr_patch_*` that
  aliases the live source (`m_data.k.sub = <the mod's live table>`) at `on_game_start` — the
  mod-support layer, not the mechanism.
- **Sub-filtered keys** merge at apply (`sub_filter` diff, `apply`): the peer's locally rebuilt
  half (EF `nls_storage`) is never shipped and never overwritten.
- **Deletes are real, in both windows — with one gap.** A key that goes absent while armed (a
  mod nils it in `save_state`; §7c's `disguise_state` finding) ships as `len 0` on the next
  sweep. A key that went absent while disarmed is caught by the first sweep after arm, because
  the cache is seeded from the host's own key set (§4.5). The gap is a **cross-level
  transition**: `WORLD_CREATE` carries no blob there (the peer's own autosave carries its
  m_data across), so the cache seeds empty, the first sweep re-sends every live key, and a
  key that went absent *across the transition* stays in the host map until the next
  non-transition rejoin seeds from the blob and deletes it. Bounded to that one window and
  to a key a mod nils; accepted rather than sending the map on transitions, which §7e
  deliberately does not do.
- **Staleness bound at the host: 5 s + RTT** for alias keys, per key, independent of manifest
  size. At a save the sidecar is at most that stale (§3.3). Across a level change or clean
  quit: exact, via the boundary sweep. Crash: ≤ 5 s for alias keys, since-last-boundary for
  copy keys.

## 6. Out of scope, named

- **`WORLD_MDATA` has the same rotation flaw on the host** (`xrr_world_mdata.cpp:151-165`:
  one key per 5 s, `xrr_world_mdata_touch` as the per-mod bypass). The C++ encoder of §4.2 is
  its natural second user and the same sweep would close its window; it is host→peer world
  state on its own message and gets its own change after this one is verified. Tracked with
  the item-rider poll's Lua cost in
  [#68](https://github.com/Riabkov/xray-monolith-xrRazom/issues/68).
- **Sidecar rewrite after a post-save delta** (§3.3) — stays dropped.
- **Per-frame spreading of the sweep** (§4.1) — only if G3 asks for it.
- **Manifest v3 growth** — this design removes the per-key-window reason to hold the manifest
  small; the `sub_filter` review discipline (§7d, §7a id-bearing values) is what still gates
  each addition.

## 7. Verification gates (host + one peer, GAMMA; archive logs before each relaunch)

| gate | run | pass |
| --- | --- | --- |
| G1 replay of §1 | peer earns XP, spends a point, waits > 5 s; host quicksaves, then reloads that save | peer restored with the point spent; the apply line's `stored N s of game time ago` ≤ ~10 s |
| G2 idle silence | peer stands still 3 min after a change | zero `sweep:` sends; a change then ships within one tick |
| G3 sweep cost | `run_string xrr_peer_mdata.dump_timing = true`, 10 min play incl. idle | the once-a-minute timing line (§4.1) shows max / avg per-sweep µs while **no** sends occur; bar 1 ms, slowest key named |
| G4 per-key wire | one `skills_levels` change | one send, < 300 B (not 4.5 KB); host `stored 1 keys` |
| G5 blob → map round trip | host loads a pre-change save with a `.xrr_peers` v12/v13; saves; loads *that* save | `migrating to 14` line, peer restored with every key (any over-cap key named by a `migration dropped` line), apply line reports no age; the v14 file loads and restores the same keys, with an age |
| G6 boundaries | level transition; clean quit | boundary sweep lines on the peer, host stores, rejoin restores post-boundary state |
| G7 sub-filter merge | EF key restored | `nls_storage` intact on the peer after apply (not replaced) |
| G8 delete, armed | `run_string` a manifest key to `nil` mid-session | next sweep: host `1 deleted`; next join does not re-apply it |
| G8b delete, disarmed | `run_string` a manifest key to `nil` inside a level transition (after `LOAD_LEVEL`, before world-ready) | first sweep after arm: host `1 deleted`; a later join does not re-apply it |
| G9 stale build | one machine on proto 100 | HELLO rejected with the version reason, no mis-parse |
| G10 CTime round trip | `run_string` plants `game.get_game_time()` into a manifest key's table | host stores; after rejoin the value is a `CTime` userdata equal to the planted one (`diffSec` 0) |

Both runs below predate the rebase onto develop, which had already taken sidecar v13 for
`last_seen`; this change ships as v14. The quoted log lines say 13 — same layout, renumbered.

**Run 1 — 2026-09-12 04:46–04:50, GAMMA host `D:\Anomaly` + peer, both exes 04:43:09.**
Join, XP earned and a perk taken, two host quicksaves, reload of the second, rejoin. Zero
errors on either machine.

- **G1 PASS** (user-confirmed in play): XP and the perk survived the reload. Host log:
  quicksave_20 sidecar written 04:49:50.268, last peer store 04:49:41.283 — 9 s stale at
  the save, inside the bound; peer restored `15 keys (4480 B)` with `newest stored
  game-age 54s`.
- **G4 PASS**: sends are 650 B and 3163 B per changed key (host `stored 1 keys` / `2 keys`
  1:1 with each peer send), never the 4.5 KB blob.
- **G5 PASS**: `quicksave_18.xrr_peers` (v12) loaded with `migrating to 13`, restored
  `15 keys (4364 B)` with no age line; quicksave_19/20 written as v13 (file header
  `0x0d`), quicksave_20 reloaded and restored with an age.
- **G6 half**: the same-level reload's level-change boundary ran silently (no `save
  skipped`, no send — nothing had changed since the last tick). Cross-level transition and
  clean quit not exercised.
- **G2 not run as specified** (the player was active throughout). One 650 B key re-sent on
  most ticks with two silent gaps (10 s, 15 s) — consistent with a key that changes while
  the player moves, not with an order-unstable encode, but the send line did not name it.
  Key names were added to the line after this run; the next run settles it.
- **G3 not run** — the timing flag was not set. The first-minute line is now unconditional.
- G7, G8, G8b, G9, G10 unrun.
- The first sweep after arm sent one 3163 B key (the EF key re-encoded after `load_state` +
  prime) — the bounded one-time join cost §4.5 predicts.

**Run 2 — 2026-09-12 05:17–05:21, same machines, both exes 05:09:18.** Host loaded
quicksave_19 (v13), peer joined, play, cross-level transition Bar → Jupiter (host autosave),
host quicksave, peer clean quit. Zero errors on either machine.

- **G3 PASS**: `sweep: 13 runs, max 460us, avg 77us` — the first-minute line, no flag set.
  Sixteen keys per sweep at an average of 77 µs, max 460 µs (the first sweep, which also
  compares against the seed and sends), against a 1 ms bar. The slowest-key field was
  empty because per-key timing was flag-gated; it is collected unconditionally after this run.
- **G2 PASS**: eight of the thirteen sweeps in that minute sent nothing, and the 62 s from
  the last tick send to the transition had no send at all.
- **The 650 B key is `skills_levels`** (the send line now names keys): it moves whenever the
  player does, since haru_skills accrues fractional skill XP on movement. Real change, and
  the freshest data the channel exists for; 130 B/s while walking, silent standing still.
- **G6 PASS for both boundaries**, with one log gap: the transition boundary and the
  session-end boundary each ran (armed, no `save skipped`) but neither logged, because a
  sweep that changed nothing was silent. Boundary sweeps now log unconditionally so the two
  cases are told apart. The autosave sidecar at the transition and the quicksave after it
  were both exact (nothing had changed since the last store).
- **Cross-level transition seeds an empty cache — a residual, documented in §5.**
  `WORLD_CREATE` carries `0 B` on a transition by design (the caller passes no peer record;
  the peer's own autosave carries its m_data across, `docs/designs/world/xrr_seed_transition_skip.md`),
  so `sweep armed: 16 manifest keys, 0 host-held` and the first sweep re-sent all 15 live
  keys (4076 B, two chunks, host `stored 3` + `stored 12`, `15 held`). Correct and
  self-healing; the cost is one ~4 KB send per transition.
- G7, G8, G8b, G9, G10 still unrun.

## 8. As built (2026-09-12) — where the code differs from §4

- **`XRR_PEER_MDATA_BLOB_MAX`** bounds the `WORLD_CREATE` m_data block instead of the bucket
  total: the bucket cap bounds the *sum of values*, and the assembled blob adds per-entry
  framing (tag, length, key) on top, so a legitimately full bucket would have tripped the
  reader and skipped the whole gear bundle (`xrr_rpc_join.cpp`, the block's length check).
- **`pstor_skip_value`** is promoted into the codec (`xrr_pstor_serialize.cpp`) — the split
  moved out of `xrr_peer_pstor.cpp` and both files need it.
- **A CTime is recognised by its luabind class**, `is_class_object` + `crep()->name() ==
  "CTime"`, not by its metatable: luabind gives every C++-bound instance the same shared
  metatable, so a metatable compare would pass any engine userdata. Nothing is armed, so
  nothing is held across the per-game-start VM rebuild.
- **A sweep with an empty manifest is refused, loudly.** Without that the orphan pass would
  read every host-held key as one to delete on the first boundary after a failed manifest
  read.
- The once-a-minute timing line carries per-sweep max/avg plus the slowest single key.
- The file split (`sync/xrr_peer_mdata.cpp` / `.h`) landed in the same working tree as the
  design change, uncommitted, because nothing is committed before in-game verification; the
  §4.7 intent (a pure-move commit first) is a commit-time choice, not a code one.

## 9. Risks

- **Proto bump** reaches published testers only with a release; per `feedback-proto-bump-and-test-scale`,
  the bump is stated in the changelog and both machines must be rebuilt for every gate above.
- **Large single keys make the chunker decorative.** `XRR_BULK_CHUNK_BYTES` is 1100
  (`xrr_ai_broadcast.h:9`), the pstor delta's per-key cap is 4096, the proposed m_data per-key
  cap is 32 KB — a single EF-sized entry already exceeds a chunk ~4×, a cap-sized one ~29×.
  The mechanism is the same as the pstor delta's (append the entry, then flush if over), and
  GNS reliable messages carry up to 512 KB, so it is safe; it is just not chunking those keys.
  Named so nobody later "fixes" the chunker into splitting an entry.
- **Order-dependent bytes after a boundary** (§4.2) — bounded to one small delta per key per
  boundary; canonical ordering is the named escape hatch.
- **The first sweep after arm sends** (§4.5) — a deliberate, bounded join cost that replaces
  today's silent seed; if a log shows it consistently re-sending every key for equal content,
  canonical ordering is the same escape hatch.
