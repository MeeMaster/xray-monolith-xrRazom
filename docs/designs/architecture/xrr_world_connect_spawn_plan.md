# World by connect spawn: staged plan

> **Implemented** (PR 97, protocol 141). This is the build record. For how the system works now,
> read [world_sync_overview.md](../../guides/world_sync_overview.md) and its two companions.

**Status:** in-progress · stage 1 built, tested in-game and committed on `feat/world-connect-spawn`
(protocol 131). Stage 2 built (protocol 132), tested in-game on the join, DETACH and transition
paths, and committed. Stage 3 built (protocol 133), reviewed and tested in-game; one accepted gap
moves to stage 4. Stage 4 built (protocol 134), reviewed and tested in-game (session D). Its join halves
are retired on in-game evidence (protocol 135, tested; the far-item uses fix is not yet exercised).
Stage 5 was replanned as model B (creatures the vanilla-MP way), built and reviewed (protocol 136),
then tested in-game (sessions A–C) and committed. Stages 6–7 not planned in full. An adversarial review checked the plan against the code,
and its findings are folded in. This is the implementation plan for the direction in
[xrr_world_connect_spawn.md](xrr_world_connect_spawn.md). It builds on
[xrr_static_id_table.md](../ids/xrr_static_id_table.md) (implemented, protocol 130) and
[shipped_host_save_considerations_2026-10-17.md](../../audits/shipped_host_save_considerations_2026-10-17.md).

Paths are relative to `src/xrGame/` unless stated; `xr/` = `src/xrGame/xrRazom/`, Lua =
`xrRazom/gamedata/scripts/`, `V:` = the unpacked vanilla scripts.

## 1. What the investigation changed

Read against the code and measured on five GAMMA saves, the direction holds, with these
corrections. Each one is folded into the direction doc as well.

1. **The channel is about 3× larger than the doc said, and the engine has no zlib.**
   - Step one is the whole map minus the actor, creatures and squads. It measures 1.15–1.34 MB
     zlib-6 on an aged world and 0.86 MB fresh. Zlib was only the measuring tool.
   - xrCore has no zlib, but it does have stronger codecs than the save's fast LZO:
     - **LZO1X-1** (`rtc_compress`): what saves use. Step one is **1.47–1.76 MB aged and 1.07 MB
       fresh** with it. This is the pessimistic bound.
     - **LZO1X-999** (`rtc9_compress`, `xrCore/rt_compressor.h:12-13`): vanilla's own network
       codec (`xrNetServer/NET_Compressor.cpp:23`).
     - **PPMd** (`ppmd_compress`, `xrCore/ppmd_compressor.h:14-26`): vanilla MP's update
       compressor (`xrServer_updates_compressor.cpp:210`).

     LZO1X-999 and PPMd should land at or below the zlib figures. They could not be measured from
     Python; stage 1 measures them.
   - The doc's ~0.35 MB counted non-creature dynamics only. A complete substitute also carries
     every static: 0.82–1.0 MB zlib, and that part barely grows with age. What does grow with age
     is the player's stash contents (0.02 → 2.5 MB raw).
   - It still fits. No row is over 2 KB, the per-connection send buffer is 4 MB
     (`xr/net/xrr_net_sockets.cpp:7`), and the cap is 512 KB per message.
2. **Do not filter off-level `client_data` on the host.**
   - On the peer, the engine already drops it at `on_register` for objects off the current level
     (`alife_dynamic_object.cpp:39-40`), but only when `keep_saved_data_anyway()` is false
     (`:318-326`).
   - That predicate is true only for anomalous zones (`alife_anomalous_zone.cpp:136`, campfires
     included) and the companion `se_projector` / `se_stmgun` (`gamedata/scripts/se_projector.script:64`,
     `se_stmgun.script:64`). Every other class loses its off-level `client_data` on the host's own
     save load too. *(Corrected in the stage-4 check; the earlier list was wrong.)*
   - The engine already scopes it the way the host's load does, so a host-side strip saves only
     13–20 KB zlib and is not worth a second rule.
3. **Smart-terrain job state is in the packet.** The marshal early-return in `STATE_Write` /
   `STATE_Read` is commented out (`V:smart_terrain.script:924-1010`), so `npc_info` and
   `arriving_npc` (host NPC ids) and the respawn bookkeeping ride in the row. A peer tolerates
   ids it does not have: `init_npc_after_load` → `clear_job` is nil-safe.
4. **Statics have no persisted pstor in Anomaly.**
   - `CALifeStorageManager_before_save` copies pstor only into an existing
     `m_data.game_object[id]` (`V:alife_storage_manager.script:174-185`). Only the actor,
     stalkers, monsters and traders create that entry (a GAMMA grep agrees).
   - So the host's own load already brings a static up in its saved section with an empty pstor.
     `client_data` without pstor is vanilla-load parity; it only differs from the host's *live*
     pstor.
   - The pstor sidecar (stage 4) is a refinement, not a precondition.
5. **The peer world-init mutes do not retire.**
   - A row-built peer still has fresh m_data, its own actor and no `.scoc`, so first-run mods
     still see a new game (the mutes: Lua `xrr_patch_peer_world_init.script`).
   - Their results now arrive as host rows, so un-muting them would duplicate content.
6. **The seam is `new_game` plus rows, not `CALifeStorageManager::load(buffer)`.** The buffer load
   fails in four places:
   - it has no actor, and every `on_register` dereferences `graph().level()`
     (`alife_dynamic_object.cpp:39`, `alife_graph_registry.cpp:56-71`);
   - an actor added from the `:167` hook is skipped by the `on_register` loop (its begin iterator
     was captured at `:155`), and `registry().load` then clears what `create()` wrote;
   - `spawns().load` asserts that the file exists (`alife_spawn_registry.cpp:56`), and the
     registry chunk is mandatory;
   - `xrr_on_alife_ids_restored(…, true)` would load a stale `<name>.xrr_peers` and treat the
     world as the same lineage (`xr/core/xrr_id_space.cpp:707-714`).
   Section 2 gives the seam that works.

## 2. The channel, common to every stage

### The row stream

One byte stream per cut, compressed whole. `BEGIN` carries a codec byte, so the choice is not a
wire change. Stage 1 settled it: **`rtc` is the default.** It compresses a 6 MB cut in ~14 ms
against `rtc9`'s ~490 ms of host frame, for ~17% more bytes (about 0.85 s more at 256 KB/s, spent on
the peer's loading screen). PPMd is out (stage 1, *As built*).

1. **Objects.** The exact `objects().save` format: `u32 count`, then per row `u16 len +
   Spawn_Write(TRUE)` and `u16 len + UPDATE_Write`, parent first
   (`alife_object_registry.cpp:28-58`).
2. **se_object sidecar.** `u16 count`, then `{u16 id, se blob}` for every row with an
   `m_data.se_object[id]`. It reuses `xrr_capture_item_se_blob` / `xrr_write_se_blob_field`
   (`xr/sync/xrr_item_se_data.cpp`), as the world seed does today (`xr/sync/xrr_world_seed.cpp:97-99`).
3. **pstor sidecar** (stage 4 onward).

The host writer is the save walk (`alife_object_registry.cpp:61-84`), with one widening.
- **The save walk:** roots that `can_save() && !redundant() && ID_Parent == 0xffff`, then
  children recursively, skipping `!can_save()`.
- **The widening:** also non-saved roots of in-scope classes, with their subtrees. Mods spawn
  zones non-saved, and the world seed ships them on purpose (`xr/sync/xrr_world_seed.cpp:43-47`).
  Dynamic anomaly fields are the main case. Their `flCanSave = false` rides in the row, so the
  peer's autosave still matches the host's save.
- Stage 1 logs every host-live object the writer skipped, by section, so nothing else is missed
  silently.
- With two or more peers cut in one frame (a DETACH serializes once per peer,
  `xr/net/xrr_net_level_change.cpp:809-832`), the compressed stream is cached and reused.

**Filter: drop whole subtrees.** A dropped root drops every descendant. An orphan child is a
null-dereference CTD twice over: at `register_object`'s parent lookup
(`alife_simulator_base2.cpp:38-52`) and at `on_register`'s parent walk
(`alife_dynamic_object.cpp:32-37`). Both are guarded only by `VERIFY`/`THROW2`, which are no-ops
in Release. An item kept under the omitted host actor would silently attach to the peer's actor.

Roots dropped in stages 1–4:
- id 0;
- every `cast_creature_abstract()`, avatars included;
- every `CSE_ALifeOnlineOfflineGroup`;
- whatever another channel still hand-builds: host-only runtime helis (`HELI_SPAWN`),
  sleep-deployables (stash channel), break debris (`WORLD_OBJECT_SPAWN`). These are the
  `owned_by_another_channel` classes (`xr/sync/xrr_world_seed.cpp:26-35`), minus items, which now
  ride in the rows.

Stage 7 folds the last three in.

### Cut points

The rows are cut where the host sends `WORLD_CREATE`, in the same call, so nothing interleaves on
the main thread.

| Boot | Rows? | Host cut site |
|---|---|---|
| Initial join, second peer mid-session | yes | `xrr_level_send_world_create` from `PEER_CHARACTER_SELECT` (`xr/net/xrr_rpc_join.cpp:815`), live host frame |
| Save-load DETACH | yes | `xrr_on_alife_load` → `xrr_level_flush_save_load_notify` (`xr/mirror/xrr_mirror_registry.cpp:496-514`). The registry is the save just loaded. |
| Host same-level ChangeLevel | yes | `on_host_level_change` at `alife_update_manager.cpp:195`, as today, before the host's own save and reload. That is safe: the host reloads the registry it just saved. |
| Host cross-level transition, `CLIENT_READY` redirect, peer-own changer | no | the peer reloads its own autosave (`xr/net/xrr_net_level_change.cpp:557-561`) |

The same-level cut stays where it is. Moving it to the alife-load seam is not a change of call
site:
- `xrr_level_flush_save_load_notify` drains only entries that a DETACH armed (`:804-833`);
- the move needs a per-peer notify, a lone `LOAD_LEVEL` and the `SESSION_RESET` fallback;
- it re-mints the gear ids and the lease.

The two worlds differ only in `client_data`, which the host's `ClientSave` at `:226` refreshes
after the cut. Stages 1–3 strip `client_data`. Stage 4's refresh pass does the same thing
`ClientSave` does.

### Transport

- **Message.** Reuse `JOIN_WORLD_SEED`; do not mint a slot. It is already join-flow, its handler
  is pure C++ and needs no world, and it multiplexes on a leading-u16 sentinel
  (`xr/sync/xrr_world_seed.cpp:72-77`). Add two sub-actions:
  - `ROWS_CHUNK`: `u16 index` + opaque bytes;
  - `ROWS_END`: `u16 chunk_count`, `u32 raw_len`, `u32 crc32(raw)`.
  `BEGIN` (0xFFFF) still resets the stash. Once the seed's own entries are gone (stage 3), rename
  the row, e.g. `WORLD_ROWS`; renames are free.
- **Chunks** are 64 KB reliable messages, about 25 for an aged world, sent in one burst.
  `JoinBulkChunker`'s 1100 B unreliable-packet size is wrong for this.
  - No pacing: ~1.8 MB fits the 4 MB per-connection buffer.
  - An outbox could not help a DETACH anyway, since no host tick runs during the host's load
    (`XrrNetManager::update` runs from `CActor::UpdateCL`).
  - **Overflow is a silent drop today** (`xr/net/xrr_net_rpc.cpp:340-354`, and `JoinBulkChunker`
    ignores the result). The row sender must check every send.
  - **On a failure, close the connection** with a reason (`CloseConnection`). A `SESSION_RESET`
    on a full buffer would fail too.
- **Order on the reliable stream:** `BEGIN`, chunks, `END`, `WORLD_CREATE`. Seeing `WORLD_CREATE`
  therefore implies every row arrived; count and crc are the integrity check.
- **Send rate.** `SendRateMin/Max` are never set. Log the real per-connection value once in stage 1
  before deciding anything: 1.8 MB takes ~7 s at 256 KB/s and ~2 s at 1 MB/s.
- **nethealth** flags a joiner as `NO RESPONSE` once its backlog stays above 2 KB for 3 s
  (`xr/net/xrr_net_health.cpp:29-30, 131-151`). It needs a bulk-in-flight exemption.

### Peer assembly, in the await step

This is the existing read-only step before `net_start1` (`Level_start.cpp:96`,
`xr/net/xrr_net_level_change.cpp:305-349`).
- **Consumption.** `XrrRpcDispatcher::take_boot_cut` removes every `JOIN_WORLD_SEED` ahead of the
  first `WORLD_CREATE`, `LOAD_LEVEL` or `SESSION_RESET` from `m_deferred` and `m_queue`, under
  `m_mutex` and respecting the drop watermark, and feeds them to the seed / row handler (stage 1,
  *As built*). The menu-time `dispatch_pending_join` handler feeds the same assembler, and
  whichever pump sees a chunk first takes it. No Lua runs.
- **Run condition.** Unchanged (`awaiting_world_create()`), as stage 1 built it: the cut precedes
  `WORLD_CREATE` on one ordered stream, and a widened condition would outlive the 120 s ceiling
  (stage 1, *As built*).
- **Complete** means: `END` seen, every index present, the `BEGIN` codec's decompress yields `raw_len`, and the
  crc matches. A crc failure aborts through the existing abort path.
- **`WORLD_CREATE` with incomplete rows aborts at once, from stage 2.** This happens when one
  chunk send failed but later ones succeeded. Waiting out the 120 s `XRR_AWAIT_BUNDLE_MS`
  (`xr/net/xrr_rpc_join.cpp:77`) gains nothing. In stage 1 it is only logged, and the boot builds
  from the table as today.
- **A held `LOAD_LEVEL` keeps its rows.** `dispatch_typed` defers `LOAD_LEVEL` and `WORLD_CREATE`
  behind a held boot (`xr/net/xrr_net_rpc.cpp:714-723`). Row sub-actions are jf=1, so without a
  deferral they would dispatch into the *current* boot's assembler, and their `BEGIN` resets it.
  They must be deferred with the held `LOAD_LEVEL`.
- **"Rows expected"** is armed in `handle_load_level` for building boots (`!was_in_game`, or
  `fresh_rejoin`; `xr/net/xrr_rpc_join.cpp:592-635`), never on the ChangeLevel branch.
- **The queue has no cap** (unbounded deque and vector), so even an unconsumed 2 MB would not be
  lost. Consuming the chunks is so nothing downstream has to ignore them.

### Peer apply: `new_game` with host rows (stage 2 onward)

`CALifeUpdateManager::new_game` (`alife_update_manager.cpp:277-309`) stays as it is: fresh
generator, `PerformIDgen(0)`, `time_manager().init`, the `can_register_objects(false)` window,
then the `on_register` loop over everything in id order. Inside `spawn_new_objects`
(`alife_surge_manager.cpp:67-76`):

1. **`xrr_peer_build_begin`** (`xr/sync/xrr_alife_send.cpp:685`) keeps only creature spawns, which
   means the actor; its loop at `:698-703` already selects them. It keeps
   `peer_prepare_world_ids(true, …)` (frontier capture → generation bump → lease) and applies the
   host clock from the `WORLD_CREATE` head.
2. **`spawn_new_spawns`** creates the actor through vanilla `create()`. That gives id 0
   (`alife_simulator_base.cpp:218`), the PDA on a lease id, and the relocation through
   `graph().update` → `xrr_relocate_join_actor` (`alife_graph_registry.cpp:56-69`). The level
   registry now exists, which every later `on_register` needs.
3. **New `xrr_peer_build_rows()`** registers the rows with the engine's own load pieces:
   - Per row:
     1. `CALifeObjectRegistry::get_object(IReader&)` (public static, `alife_object_registry.h:31-32`);
     2. probe `xrr_id_is_free(id) && !objects().object(id, true)` **before** `objects().add`.
        `add` on a taken id only `THROW2`s, which is a Release no-op, and keeps the old entry
        (`alife_object_registry_inline.h:11-21`). The row would leak, or register as a phantom
        entity outside `objects()`.
   - Then, in id order: `PerformIDgen(id)` → `register_object(obj, false)`. That is the middle of
     `CALifeStorageManager::load` (`alife_storage_manager.cpp:146-164`).
   - **Drop on failure, whole subtree.** A row whose section cannot be created (`get_object`
     returns null) or whose id is taken is deleted. Its subtree goes with it (parent-first order
     makes that one pass), and it is logged loudly. The config fingerprint should make both
     unreachable.
   - **`objects().load` itself cannot be used.** It clears `m_objects` (`alife_object_registry.cpp:141`)
     and would drop the actor.
   - **Install the se_object sidecar into `m_data.se_object`** here, before new_game's
     `on_register` loop. `on_register` and `server_entity_on_register` now run for every host
     runtime row, and `smart_terrain.script:127` creates an empty entry if none exists. Merge
     rather than replace. The VM is up, and this C++ → Lua write is not a loop.
     - **Unverified 1.** Today's readers `xrr_read_item_se_data` / `xrr_apply_se_blob_replace`
       gate on `xrr_se_data_ready()`, which needs `Level().CurrentEntity()`. No current entity
       exists inside the build. The install needs a writer that skips that gate; name it when
       building the stage.
     - **Unverified 2.** `xrr_peer_mdata_apply` runs later, at the world-create seam, and writes
       manifest keys into the live `m_data`. It replaces each key without a sub-filter
       (Lua `xrr_peer_mdata.script:114-145`). If `se_object` is such a key, it would wipe the
       early install before `SLS_Default`. Check the manifest.
   - Rows arrive offline: `m_bOnline` is not serialized, as in a save load
     (`xrServer_Objects_ALife.cpp:366`).
4. **`xrr_peer_build_end`**, then new_game's `on_register` loop. It runs actor first, as a save
   load does, so `se_smart_terrain:on_register`'s `alife():actor()` holds.

**Ids.** Rows never contain id 0. Lease ids are disjoint from host live ids, because they are
minted from the host's generator.

**Frontier.** It is captured in `build_begin` before the rows, so it holds id 0 only, and
`uUsedBlockTop` reports block 1. That is harmless: the lease windows sit above it. Capturing
after the rows would count host dynamics and narrow the lease windows. Under rows the frontier is
moot, because the peer's generator holds every host id. Stage 3 deletes the plumbing rather than
reasoning about it.

`xrr_on_alife_ids_restored(name, false)` / `xrr_on_alife_load(name, false)` keep today's peer
semantics.

**Lua.** The VM is rebuilt and `start_game_callback` has run before `load` (`alife_simulator.cpp:37,
77, 79`). So `STATE_Read`, `on_before_register` and `on_register` all run on the new VM, after the
peer patches are installed. The await step runs no Lua.

**Clock.** Rows carry host-timeline `CTime` fields (smart terrain `last_respawn_update` and
others), while today the peer's clock moves to the host's only at the world step
(`xr/net/xrr_net_level_change.cpp:375-396`, forward-only).
- **Stage 2** moves the `u64` game time into the `WORLD_CREATE` head, which the await step already
  reads. `build_begin` sets it with `time_manager().change_game_time` directly, before any row
  registers.
- **Not through `xrr_apply_clock_delta_ms`.** That helper reaches `game_sv_Single::alife()`
  (`xr/net/xrr_time_authority.cpp:93-117`), which is still NULL inside `new_game`: `load()` runs
  in the `CALifeSimulator` constructor, and the pointer is assigned only after it returns
  (`game_sv_single.cpp:32`). It would be a null-dereference CTD.
- **The environment time and the time factor stay at the world step.** Its delta then comes out
  to ~0; log it.

## 3. Stages

Each stage is shippable alone, testable in-game alone, and leaves solo and the host's own world
byte-identical: every engine edit is a bridge call that is a no-op unless a peer build holds rows.
Protocol numbers are written as offsets from today's 130. Read `XRR_PROTOCOL_VERSION` at the
source when a stage lands.

### Stage 1: ship the rows, change nothing

**Goal.** Prove the cut, the transport and the assembly on real joins, and measure the host hitch,
before anything depends on them.

- **Host.**
  - At each cut, write the filtered stream (objects + se_object sidecar), compress it, and send
    `BEGIN` / chunks / `END` ahead of `WORLD_CREATE`.
  - Log the time to serialize, the time to compress, rows, raw, compressed, per-level row counts,
    the objects the writer skipped (by section), and the connection's send rate.
  - **Codec comparison.** On the first cut of a session, also compress the same stream with all
    three codecs (`rtc`, `rtc9`, PPMd) and log size and milliseconds for each. The peer logs
    decompress milliseconds for the codec it received. That settles the default with real rows on
    both machines.
  - Add the nethealth exemption.
- **Peer.** The await step assembles and crc-checks the rows, and the peer logs what it received.
  The build is unchanged: it still comes from the static id table.
  - "Change nothing" is about behaviour, not timing. The await step now also waits for `END`, so
    the loading screen lasts as long as the transfer, even though this stage's build does not
    use the rows.
  - No census of rows against the world. Stage 2's oracle counters answer the same question on
    the world that matters.
- **Engine.** None.
- **Wire.** Two `JOIN_WORLD_SEED` sub-actions: protocol +1.
- **Retires.** Nothing.
- **Risks.**
  - The host frame at a live join: ~30–40k `Spawn_Write`s with Lua `STATE_Write` for script
    classes, about the `objects().save` part of a save, plus compressing 6–10 MB. Python zlib-6
    over the same bytes takes 32–90 ms. PPMd is slower than LZO on both ends, which is the trade
    the codec comparison weighs against bytes on the wire. Measure it. If serialization itself is
    too slow, nothing cheaper exists: that is vanilla's cost.
  - Silent send-buffer overflow if two peers join in the same frame. Each connection has its own
    4 MB buffer, so this should not happen; the stage logs it if it does.
- **Tests.**

| Run | Expect |
|---|---|
| Fresh GAMMA new game, peer joins | ≤ ~1.07 MB (the LZO1X-1 bound) in ~17 chunks; crc ok; the skipped-object log lists creatures, squads and the actor only |
| Host loads an aged save (`sutasu - quicksave_8`), peer joins | ≤ ~1.47 MB; serialize + compress time logged; non-saved dynamic anomalies are in the rows |
| First cut of a session | Codec comparison logged on the host (size + ms for `rtc`, `rtc9`, PPMd), decompress ms logged on the peer |
| Mid-session host save load (DETACH) | Rows cut at alife load and assembled on the loading screen |
| Host same-level ChangeLevel | Rows cut and assembled; the peer builds as today |
| `WORLD_CREATE` with one chunk missing (forced) | Logged at once. The boot goes on, because stage 1 still builds from the table; stage 2 turns this into an abort. |
| Second peer joins | Own cut and burst; no send failure; the first peer is unaffected |
| `LOAD_LEVEL` + `WORLD_CREATE` + chunks in one pull | The step still waits for `END` |
| HUD during a long transfer | No `NO RESPONSE` for the joiner |
| Solo, host with no peers | No row code runs |

**As built.** Code: `xr/sync/xrr_world_rows.{h,cpp}`; logs anchor on `[xrRazom][rows]`. Where it
differs from the text above:
- **One `BEGIN` per cut.** The seed's `BEGIN` carries the codec byte and a byte saying whether
  rtc9's dictionary (`$game_config$\mp\lzo-dict.bin`, not covered by the config fingerprint) is
  present; the peer refuses an rtc9 cut when the two disagree. Order: `BEGIN`, seed entries,
  `ROWS_CHUNK`s, `ROWS_END`, then the gear serve, lease and `WORLD_CREATE`.
- **`ROWS_END`** is `u16 chunks, u32 packed_len, u32 crc(packed), u32 raw_len, u32 crc(raw)`. The
  packed crc is checked before decompressing: `rtc_decompress` and `rtc9_decompress` call the
  unchecked `lzo1x_decompress`.
- **The await step's run condition is unchanged.** `BEGIN`, chunks and `END` precede `WORLD_CREATE`
  on one reliable stream and all dispatch in order, so `WORLD_CREATE` seen implies the cut was
  seen. The widened `|| rows_expected && !rows_complete()` could also wait forever: once
  `WORLD_CREATE` clears `m_await_bundle`, `settle_await` stops the 120 s ceiling. "Rows expected"
  only feeds the `WORLD_CREATE without a complete cut` line in `handle_world_create`.
- **`take_boot_cut` takes every `JOIN_WORLD_SEED`** ahead of the first `WORLD_CREATE`,
  `LOAD_LEVEL` or `SESSION_RESET`, not only the row sub-actions: `BEGIN` resets both stashes, so it
  must keep its place relative to the seed entries and to any `DELTA` queued before it.
  `dispatch_typed` defers the cut (`BEGIN`, seed entries, rows) behind a held `LOAD_LEVEL`;
  `DELTA` and `SE_MUTATE` stay runtime there.
- **A failed send** closes the connection with `ui_xrr_session_lost_during_load` and queues it for
  the ordinary disconnect path (`XrrLink::close_peer`): a local close raises no status callback.
- **nethealth:** a backlog that shrinks between two samples restarts the stall timer, so any bulk
  being acked is exempt and a wedged one is still caught.
- **No PPMd.** xrCore's PPMd is the 32-bit var.H: `UNIT_SIZE` is 12, sized for 4-byte pointers,
  while an x64 `PPM_CONTEXT` holds two 8-byte ones, so the sub-allocator's units overlap. Both the
  whole-buffer and the chunked `_mt` calls faulted on the first live cut. The fault surfaced as a
  Lua error in `SendLoadLevel`, which re-ran the join. Vanilla never notices: only MP uses it. The
  codec set is `rtc` and `rtc9`.
- **Measured on GAMMA** (`sutasu` Jupiter save): 27,875 rows + 7,515 se blobs, 6.0 MB raw;
  serialize 65 ms, `rtc9` 1.28 MB in ~530 ms, `rtc` 1.50 MB in 15 ms, both decompress in 5 ms. GNS
  sends at a fixed 262,144 B/s (config min = max), and the peer took 7.9 s from `BEGIN` to `END`.
- **In-game, 2026-10-18** (logs: `D:\Playground\xrr-logs\2026-10-18-stage1`): first join, DETACH
  and rejoin each cut ~1.28 MB `rtc9` in 20 chunks. The peer assembled each with crc ok in about
  7.6 s and decompressed in 4–8 ms. No `STALL(backlog)`. The seed applied 3091/3091 with 0 bad each
  time. Nothing skipped beyond the filtered roots. Missing chunk (`xrr_rows_drop_chunk 5`, logs
  `…-stage1-dropchunk`): the peer logged `chunks missing: 19 of 20` and the boot went on from the
  table. The host's cut frame stuttered 654 ms, about 490 ms of it `rtc9` compression (`rtc`:
  14 ms). Not yet run: a fresh game, a same-level ChangeLevel, a second peer.
- **Dev console vars:** `xrr_rows_codec` (0 rtc, 1 rtc9; default 0) and
  `xrr_rows_drop_chunk` (one-shot skipped chunk index, for the missing-chunk row). Both persist in
  `user.ltx`.
- **The codec comparison was removed** once it had settled the default (§2). Left in, it would have
  cost the host a `rtc9` compression after every session's first join.
- **Engine fix:** `rtc9_compress` / `rtc9_decompress` (`xrCore/rt_compressor9.cpp`) held the LZO
  out-length in a `u32`, while `lzo_uint` is 64-bit on x64. Every call wrote 8 bytes into 4, and the
  dictionary decoder read a garbage output limit. They now use `lzo_uint`, as `rtc_*` already did.
- **Cut reuse is explicit.** `XrrWorldRowsBatch` scopes the DETACH flush loop and the same-level
  ChangeLevel loop; inside it the second peer reuses the first cut. Outside it every cut is
  rebuilt, since nothing else proves the registry did not change between two cuts.
- **A cut that would overflow the send buffer** (pending + packed + 256 KB > 4 MB) sends `BEGIN`
  and `END` only, and the peer logs it as incomplete. Stage 1 does not use the rows, so a join is
  not closed over them. Stage 2 must replace this with pacing or an abort.
- **`xrr_level_send_load_level` / `xrr_level_send_world_create` return `false`** after a closing
  send, so their callers skip the success log and the join notice.

### Stage 2: the peer world comes from the rows (non-creature, no `client_data`)

**Goal.** The substitute itself. The peer no longer builds statics from all.spawn.

- **Host.**
  - Clear `client_data` in the written row: copy, clear, `Spawn_Write`, restore. The host CSE is
    never left changed.
  - Fill `s_host_seeded` from every cut (`xr/sync/xrr_world_seed.cpp:127`; it is global, so filling
    it at each cut also covers a second joiner).
  - **Call `refresh_car_se` at the cut, inside the row writer.** It moves out of the seed walk,
    which stage 3 deletes; otherwise rows carry each car's saved pose until stage 4.
  - **World-subscribed gate.** A per-peer set beside `m_ready_peers`, set in the same call that
    cuts the rows (`xrr_level_send_world_create`). It is cleared only where rows will be re-cut:
    the same-level rebuild, DETACH and disconnect. It is **not** cleared on a cross-level
    transition, where the peer keeps its world.
    - Give `ready_conns(…)` a third mode and add a `send_rpc_world(…)` primitive.
    - Route these through it: `ITEM_SPAWN` (creation only, see below), `ITEM_MOVE` / `REMOVE` /
      `STATE`, `STATIC_RELEASED`, `WORLD_OBJECT_SPAWN` / `REMOVE`, broadcast `CONTAINER_SNAPSHOT`,
      `DESTROYABLE_DESTROY`, `EXPLOSIVE_EXPLODE`, `PHYS_IMPULSE`, `LOGIC_SECTION`.
      `ENTITY_RELEASED` waits for stage 5: its non-creature branch returns early
      (`xr/sync/xrr_alife_send.cpp:833-837`).
    - **An item coming online stays ready-gated.** `xrr_on_world_item_online`
      (`xr/sync/xrr_item_facts_host.cpp:433-446`) re-announces an item that already exists.
      - It is gated only on `g_pGameLevel`, so every host load bursts thousands of these: each
        DETACH, and same- and cross-level transitions too.
      - Peers' subscription survives a cross-level transition, so routing the edge through the
        world gate would push that burst into every peer's 4 MB buffer, where overflow is a silent
        drop.
      - Kept ready-gated, it behaves exactly as today. Only an actual creation (the
        `s_pending_creations` path) goes through the world gate.
      - Stage 7 removes the existence announcement from the online edge entirely.
      - Host-originated `LOGIC_SECTION` is ready-only today, while peer-originated relays include
        joiners (`xr/net/xrr_rpc_world.cpp:308, 1045`).
      - The container sync's not-ready skip (`xr/sync/xrr_container_sync.cpp:1202`) reads the same
        predicate.
    - Unchanged, still ready-gated: `PHYS_STATE_BULK` and the AI bulk (periodic, latest-wins; held
      ~60 Hz × the build they would only bloat the queue), the creature / NPC / heli / squad
      families, and PDA / map.
  - The peer holds every non-join-flow message until its world is live and then applies it in
    order (`xr/net/xrr_net_manager.cpp:530-542`), so subscribed deltas land on the row-built world.
    The item handlers are idempotent against an existing same-section copy
    (`xr/sync/xrr_item_facts_peer.cpp:352-366, 414-424`).
  - **`WORLD_CREATE` head:** the static table goes, the lease stays, and the clock joins it.
  - `STATIC_LIVE_SET` is deleted. Its row was jf=1 and had the special world gate in
    `is_join_flow_msg` (`xr/net/xrr_net_rpc.cpp:873-881`).
- **Peer.**
  - The build runs per section 2.
  - **Host-owned marker.** `host_owns()` (`xr/sync/xrr_entity_release.cpp:93-104`) counts a
    parentless entity as host-owned only for seed fixtures, mirrors and avatars. All.spawn
    statics are excluded, and so, deliberately, are host-dropped ground items and helicopters.
    - Row-built **non-item, non-heli** parentless entities become host-owned through a peer row-id
      set. It is filled only by the build, cleared at session end and at each rebuild, and kept
      across a cross-level reload.
    - It feeds `host_owns()`, `xrr_peer_release_blocked*` and Lua `xrr_is_host_owned`.
    - Ground items and helis keep today's rule, so a peer can still release its own dropped
      items. Before widening it, find out why that exclusion exists.
  - **The await step's two "newer `LOAD_LEVEL` → vanilla build" branches** (`:312-316, 336-340`)
    become aborts, since no all.spawn build is left to fall back on.
    - The abort must put the deferred `LOAD_LEVEL` (and its deferred row sub-actions, see §2)
      back into the inbound queue, so the menu-time join pump starts the next boot.
    - `replay_deferred_load_level` runs only while the game is live
      (`xr/net/xrr_net_manager.cpp:530-536`), so without the requeue the peer would wait at the
      main menu.
    - The host already refuses a second save load while a peer is in flight (`:533-547`), so this
      stays a defensive path.
- **Engine seams.**
  - `alife_surge_manager.cpp:72-74` gains `xrr_peer_build_rows()` between `spawn_new_spawns` and
    `xrr_peer_build_end`.
  - `create(…, xrr_requested_id)` (`alife_simulator_base.cpp:199-225`, `.h:115-125`) and
    `xrr_static_build_id` are deleted. The `spawn_item` requested-id parameter stays, since every
    runtime adopt uses it.
  - The `spawn_supplies` guards (`alife_object.cpp:25`, `alife_trader.cpp:20`) **stay**. They now
    matter only for the actor, whose own `[spawn]` they keep suppressed exactly as today.
- **Wire.** `WORLD_CREATE` head reshaped, `STATIC_LIVE_SET` row deleted: protocol +1.
- **Retires** (full call-site list in §5):
  - the static id table's build half: the spawn-list rewrite, the reservations, and
    `xrr_static_build_id`;
  - `STATIC_LIVE_SET`;
  - `xrr_apply_static_live_set`'s release, sweep and verify (`xr/sync/xrr_alife_send.cpp:509-627`).
  - **The sweep must go now.** It releases children of live statics, and under rows those children
    are the host's box contents.
  - **The `STATIC_RELEASED` journal and its join replay must go now too.**
    - The journal is never pruned when an id is reminted (`xr/sync/xrr_alife_send.cpp:388-423`),
      and the handler checks only the section (`:781-812`).
    - Under rows, a same-section successor the host minted at a released id is itself a row, and
      the replay would release it.
    - The runtime broadcast stays.
- **Stays, as the oracle.** Every other join reconciler keeps running unchanged: the world seed's
  join walk, container and trader snapshots, `JOIN_WORLD_ITEMS`, `JOIN_EXPLOSIVES_AUTH`,
  `JOIN_PHYS_OBJECTS`, `JOIN_DESTROYED_OBJECTS`, and the vehicle and heli joins.
  - The destroyed-object journal prunes only on `net_Spawn` (`xr/sync/xrr_alife_send.cpp:235`), so
    an offline remint is not pruned. That is a pre-existing exposure, but now watch for it.
  - They are idempotent on a correct world, and their existing counters are the oracle: seed
    `present` = all with `taken` / `bad` = 0, reconcile released / spawned = 0,
    `to_release.size()` = 0, and the claim census and `WORLD-BUILD DIVERGENT` alarm silent.
  - No dry-run flags are written.
  - `JOIN_PHYS_OBJECTS` in particular stays, because a row carries the CSE pose, not the live shell
    pose (saved bones refresh only through `net_Save`, `xrServerEntities/xrServer_Objects.cpp:248-268`).
    This stage adds no new binder-save calls; that is stage 4.
- **Risks.**
  - **Story ids on runtime non-creature rows** now reach the peer's story registry. A duplicate is
    a CTD, not a refusal: `story_objects().add` hits `R_ASSERT4` while `duplicate_story_id_crash`
    is TRUE, its default (`alife_story_registry.cpp:19-36`).
    - At the build the registry is fresh apart from the actor, so rows cannot collide with each
      other.
    - A later peer-local claim of the same story id would collide. That is a task shadow, which is
      an NPC (stage 5), or a mod.
    - Log the row story ids the build registered.
  - **Every retirement moves its runtime delta onto the world gate in the same stage.** A join half
    covers the cut → `CLIENT_READY` window today. Once it is gone, only a world-subscribed delta
    can. Stages 3 and 4 list each move.
- **Tests.**

| Run | Expect |
|---|---|
| Tester `save 1` (static-id field case), peer joins | Sidorovich lock granted; every oracle counter 0 |
| Fresh new game, peer joins | Peer registry = host's non-creature registry by id and section; oracle 0 |
| Aged save, peer joins | Off-level items exist on the peer (open a far stash after a transition); oracle 0 |
| Host picks up a ground item between `WORLD_CREATE` and `CLIENT_READY` | The joiner sees it gone (subscribed `ITEM_MOVE`), no ghost |
| Host opens a never-opened box after the join | Lazy loot arrives through `CONTAINER_OPEN` |
| DETACH | Build from rows after the host's load; no online-edge `ITEM_SPAWN` reaches the joiner; no duplicate items |
| Host cross-level transition with a peer | No `ITEM_SPAWN` online burst to the peer; no `RELIABLE SEND FAILED` |
| Host creates an item between `WORLD_CREATE` and `CLIENT_READY` | It reaches the joiner (creation goes through the world gate) |
| Peer cross-level, then back | Row-built objects persist through the peer's autosave; row-id set intact |
| Peer script tries to release a row-built static | Host-authority gate refuses (host-owned marker) |
| Superseding `LOAD_LEVEL` during the await | Boot aborts; the requeued `LOAD_LEVEL` boots from the menu pump with its own rows; no wait at the menu; no all.spawn build |
| Peer drops an item, then a peer script releases it | Allowed (ground items keep today's ownership rule) |
| Rows crc failure (forced) | Boot aborts to the menu with a reason |
| Solo, host | Byte-identical |

#### Stage 2, checked against the code (2026-10-18)

Five read-only investigations checked this stage against the tree after stage 1 landed. The
corrections and the work order below supersede the stage-2 text above where they differ.

**Corrections to the text above.**
- **The build is two passes, never vanilla's load loop.** Pass 1, in stream order:
  1. `get_object(IReader&)`, which reads our framing exactly (`alife_object_registry.cpp:87-128`).
  2. Keep a row only if it is parentless or its parent is in the `kept` set. Never use
     `objects().object(parent)` for this: a row dropped because its id was taken leaves the occupant
     at that id.
  3. Probe the id, `PerformIDgen`, `objects().add`. The non-const `objects()` is protected
     (`alife_simulator_base.h:68`), so the add goes through a const_cast, as
     `xr/mirror/xrr_mirror_spawn.cpp:214` already does.

  Pass 2: sort `kept` by id and `register_object(obj,false)` each. Iterating `objects()` the way
  `CALifeStorageManager::load` does would re-register the actor, and its story id would hit
  `R_ASSERT4`.
- **An unknown section is dropped without knowing its id:** `get_object` returns null before
  `Spawn_Read`. The `kept` rule drops its subtree anyway.
- **`spawn_supplies` guards:** `s_build_active` is set only from the static table today
  (`xr/sync/xrr_alife_send.cpp:689,748`). It must be armed from "rows ok", or the actor's `[spawn]`
  rolls.
- **Clock:** `change_game_time` takes a `u32` (`alife_time_manager_inline.h:37-40`), so the add is
  chunked. The build reads a non-consuming peek of the pending clock, because the world step still
  consumes it for tf and its forward-only delta. That delta comes out slightly negative and is
  kept, not ~0.
- **se sidecar:**
  - Neither "Unverified" item holds. `xrr_read_item_se_data` needs only `g_pGameLevel`, which
    exists during the load; the `xrr_se_data_ready` gate belongs to the seed's callers.
  - `se_object` is not a peer m_data manifest key.
  - Apply the se_object keys right after pass 2. Defer the reserved `"m_data"` rider pair to the
    existing `s_pending_blobs` flush, so mod `apply` hooks (Mags Redux) don't run inside the
    a-life constructor.
- **DETACH item m_data:** the host's load has already decoded `m_data`, and every declared mod
  aliases its table as `m.key or {}`. So at a DETACH cut, `xrr_item_mdata_capture` reads
  `get_state()[key][id]` while unprimed.
- **Three "vanilla build" fallbacks become aborts, not two** (malformed head too). An abort must
  do all of the following:
  - clear `boot_in_flight`, which `boot_abort` leaves set today;
  - requeue the newest deferred `LOAD_LEVEL` with its held cut at the front of `m_queue`, with
    `m_join_flow_pending` set;
  - move the drop watermark to just before it;
  - drop the held actor state.
- **"Rows expected but none" has one real trigger:** a host cross-level `LOAD_LEVEL` goes to every
  peer, including one still at faction select. That peer boots from the menu with no cut. Fix it
  on the host, in its own commit: skip character-less peers there. Character select sends them a
  full `LOAD_LEVEL` later.
- **World gate:** `m_world_peers` (netid) beside `m_ready_peers`, and `XrrReach {Ready, World,
  Connected}` in place of `include_joining`.
  - Subscribe only after the chunks were really sent.
  - Clear in `remove_peer`, `reset` and the save-load loop. Not at the transition `clear_ready`,
    which runs after the same-level re-cut.
- **Gate routing, beyond the plan's list:**
  - `ITEM_SPAWN` for a reject, and for host-created ground items, also goes World. The rows drop
    creature and actor subtrees, so those items are new to the joiner.
  - `CONTAINER_SNAPSHOT` goes World for boxes only; corpse and NPC snapshots stay Ready.
- **Two receivers damage row-built objects:**
  - `release_local_object` (`xr/sync/xrr_world_objects.cpp:176`) releases a row-built physics
    prop on the host's offline edge. Exempt row ids.
  - `reconcile_cse_items` clears `flCanSave` on the children an offline box keeps
    (`xr/sync/xrr_container_sync.cpp:425-445`), which drops row-built box contents from the peer's
    save.
    - It does this for the reason in 13c83d1a3: a saved peer copy came back squatting the ids the
      host's next snapshot adopted.
    - Under rows a kept child sits at the host's own id, so that reason no longer holds. Stop
      clearing the flag on kept children; items the snapshot itself spawns stay unsaveable.
    - Stage 2 survives either way, because the Phase-B container snapshot re-sends the contents.
      Stage 3 deletes that snapshot, and then it would be data loss.
  - The same file drops the whole set for an online box whose object does not exist yet
    (`:491-497`). Stage 2 leaves that alone: the `CONTAINER_OPEN` backstop re-seeds the box.
- **Host-owned row-id set:** a static `xr_set` in the rows module, not in `PeerRows`, since
  `peer_reset` runs on every `LOAD_LEVEL`.
  - Fill it in pass 2 with parentless non-items.
  - Clear it per build and at session end.
  - Prune it in `xrr_on_alife_entity_release`, before that function's host-only return.
  - One new line in `host_owns()`. Every consumer already goes through it.
- **Cross-level drop window:** stage 2 deletes both things that repaired a world delta dropped by
  the ChangeLevel watermark: the table release/verify and the Phase-B live set. See Decisions.
- **Transport:**
  - The Steam runtime pins the send rate at 262,144 B/s (min = max), against the header's "no
    limit". A cut takes ~7.6 s.
  - `SendBufferSize` is a cap, not an allocation. Raise it to 16 MiB.
  - With the rows mandatory, the stage-1 BEGIN+END overflow fallback becomes an abort through
    `send_failed`.
  - An outbox cannot work: `WORLD_CREATE` and every `send_rpc_to` would overtake it.
- **Stage 3 addition:** `s_pending_blobs` must survive the seed-stash deletion; it becomes the
  deferred `"m_data"` rider path for the build.

**Verify before coding.** If either fails, the matching test row cannot pass:
- `xrr_menu.INSTANCE` exists on the first menu tick after an await abort. If not, the requeued
  `LOAD_LEVEL` no-ops in `try_start_game` and the peer waits at the main menu.
- `XrrIsHosted()` is true inside the host's own save load. If not, `in_session()` is false and the
  DETACH m_data capture still returns nil.
- **Story ids:** `duplicate_story_id_crash` is a `user.ltx` console var outside the config
  fingerprint, so a host running it at 0 can ship duplicates. The build probes the story registry
  and drops a duplicate row loudly instead of asserting.

**Work order.** Three commits, each testable alone:

1. **`fix(net)`: the send rate and buffer.**
   - Buffer 16 MiB.
   - `SendRateMin` 256 KiB and `SendRateMax` 4 MiB on all four socket paths, read back and logged.
   - The peer's `rx complete … transfer N ms` over the known packed size is the meter. If it does
     not move from ~7.6 s, the estimator is not lifting the rate; then raise Min (see Decisions).
   - Nothing else changes.
2. **`fix(transition)`: skip character-less peers in the host's cross-level `LOAD_LEVEL`.**
3. **`feat(join)`: stage 2.** Protocol 132. In implementation order:
   1. Host head and cut:
      - `WORLD_CREATE` head: lease, `u64` clock, tf; table gone.
      - The cut clears `client_data` (copy, clear, write, restore) and refreshes every online car.
      - It captures DETACH item m_data from the loaded save.
      - Overflow aborts.
   2. Gate:
      - storage and `send_rpc_world`;
      - the routing above;
      - the watermark exemption for world-gated families.
   3. Peer:
      - keep the raw stream;
      - `build_begin` on rows ok, with the clock;
      - `xrr_peer_build_rows` (two passes, story guard, se keys, row-id set);
      - the await abort and requeue.
   4. Receivers: the row-id exemptions in `host_owns`, `release_local_object` and container
      reconcile.
   5. Deletions:
      - the static table's build half and `create(…, requested_id)`;
      - `STATIC_LIVE_SET` with `m_world_gated_pending`;
      - the `STATIC_RELEASED` journal and its join replay, in the same change that routes the
        broadcast World.

   About +700 / −450 lines. It stays one commit: the live-set sweep releases children of live
   statics, which under rows are the host's box contents, so the deletions cannot trail the build
   switch.

**Decisions** (recommendations; open until the user answers):
- **Send rate:** measure first, as in commit 1. If the estimator doesn't lift it, set
  `SendRateMin = SendRateMax = 1 MiB/s`, which is ~8 Mbit/s of host upload per joiner.
- **`PHYS_IMPULSE` stays Ready**, against the text above. It is transient and would replay late
  over the row pose.
- **The cross-level watermark exemption** for world-gated families moves from stage 3 into
  stage 2, so the window has a repair.
- **Kept box children stay saveable** on a row-built peer, as above.

**Added test rows.**

| Run | Expect |
|---|---|
| Host walks away from a physics prop and back, peer present | Peer's prop is the row object at the same id, not a respawn; survives the peer's autosave |
| Host leaves a box's level, peer saves | Row-built box contents are in the peer's save |
| Host cross-level while a peer sits at faction select | No `LOAD_LEVEL` to that peer; it joins later through character select |
| DETACH with Mags Redux items in boxes | Peer's items carry the host's m_data (mags state) |
| Host drops an item, or kills an NPC that drops one, between `WORLD_CREATE` and `CLIENT_READY` | The item reaches the joiner |
| Host world delta dropped by a host cross-level transition, then the transition | Present on the peer after the reload |
| Lamps and projectors on the join level | Lit on the peer. The seed's online hold covered only seed-created lamps |
| An NPC picks up a ground item between `WORLD_CREATE` and `CLIENT_READY` | No duplicate: the ground row goes once the NPC's inventory arrives. The move itself finds no NPC mirror and expires after 120 frames |
| Superseding `LOAD_LEVEL` during the await | The peer reaches the next boot from the menu. This also checks that `xrr_menu.INSTANCE` exists right after the abort |
| DETACH with item m_data | The DETACH cut's se-blob count is in the thousands, not ~300 |

**As built (stage 2).** It follows the work order above, with these additions from its reviews:
- **The drop watermark is two watermarks**, drop-all and drop-non-world. A single "keep world"
  flag re-classified older watermarks. The budget backlog is re-filtered whenever a watermark
  moves, not only when its front drops.
- **The superseded-boot abort applies only to building boots.** A ChangeLevel reload proceeds as
  before, and its newer `LOAD_LEVEL` replays from the live world.
- **A malformed `WORLD_CREATE` head ends the session with a reason.** It is not requeued.
- **The offline `WORLD_OBJECT_REMOVE` also goes World**, symmetric with its spawn.
- **The World `LOGIC_SECTION` relay closes a not-ready peer on a failed send**, as
  `send_rpc_world` does.
- **Known gap:** a box `CONTAINER_SNAPSHOT` send to a subscribed peer only logs a failure.

**In-game, 2026-10-18** (GAMMA, logs `D:\Playground\xrr-logs\2026-10-18-stage2`):
- **Tester `save 1` (Escape):** the Sidorovich lock is granted.
  - The peer build registered 23,645 of 23,645 rows with no drops.
  - The seed found its fixtures already built (`present=2973`).
  - The transfer took 841 ms: the GNS send rate rose to 4 MiB/s, the new max.
- **Every box snapshot matched the rows:** `kept=N spawned=0 released=0 adopt_fail=0` on all 22 boxes, the largest holding 1,724 items. No `WORLD-BUILD DIVERGENT` and no `ADOPT-OVER-RELEASED`.
- **DETACH to a Jupiter save:** 27,875 of 27,875 rows. The cut carried 384 se blobs, 352 of them item m_data riders that the stage-1 DETACH cut lacked.
- **Host cross-level transition (Jupiter → Military):** the peer reloaded its own world.
- **Missing chunk:** a stale `xrr_rows_drop_chunk` in the host's `user.ltx` left the first cut short. The peer aborted with `the host's world cut is incomplete`, and its rejoin built normally. That covers the forced-incomplete-cut row.
- **Not yet run:** a fresh game, a same-level ChangeLevel, a second peer, the physics-prop and lamp rows, the superseding `LOAD_LEVEL` and the NPC-pickup window.

### Stage 3: delete what stage 2 proved redundant

**Goal.** Remove the reconcilers whose stage-2 counters read zero across the test matrix. This
stage is deletion plus one prerequisite fix.

- **Prerequisite: close the cross-level drop seam.**
  - On a cross-level `LOAD_LEVEL`, `xrr_msg_queue_drop_preceding` (`xr/net/xrr_rpc_join.cpp:646`)
    and the batch drop (`xr/net/xrr_net_rpc.cpp:912-917`) discard undispatched world deltas that
    preceded it.
  - Today the Phase B snapshots repair that; after this stage nothing would.
  - **Fix: exempt the world-subscribed families from the drop watermark** on the ChangeLevel
    branch. They stay queued and apply after the reload, to the same persisted world. The
    ready-gated families keep being dropped.
  - Applying them *before* the change instead would mean re-entrant, unbudgeted non-jf dispatch
    from inside the jf pass. `handle_load_level` runs inside `dispatch_pending_join`, and
    `lua_change_level` is called synchronously (`xr/net/xrr_net_rpc.cpp:883-943`,
    `xr/net/xrr_rpc_join.cpp:638`).
- **Prerequisite: move the runtime deltas onto the world gate** for every join half this stage
  retires:
  - `HELI_LIFECYCLE` (with the heli join replay);
  - `VEHICLE_DAMAGE` edges (with `send_join_states`).
- **Deleted (join halves only):**
  - the world seed's `BEGIN` / entries / blob-only walk, stash, retries and lamp hold
    (`xr/sync/xrr_world_seed.cpp` ~500 of 892 lines). `DELTA` and `SE_MUTATE` stay.
  - `XrrJoinSync::containers`. The `CONTAINER_OPEN` solicited fill and every runtime snapshot stay.
  - `JOIN_WORLD_ITEMS`, with its `link_existing_copy` join mode. `xrr_send_join_player_items`
    stays: avatars are hand-built.
  - `JOIN_EXPLOSIVES_AUTH`, plus the explosive carve-out in `xrr_item_rides_world_channel`.
  - the heli join replay; the vehicle join's `send_join_states` (if stage 2 showed car pose and
    damage match — the damage-edge broadcast and `send_join_seat` stay).
  - the `WORLD-BUILD DIVERGENT` alarm, the claim census and the ADOPT-OVER-RELEASED diagnostics
    (`xr/sync/xrr_mirror_map.cpp`).
    - `xrr_adopt_host_id` stays, for runtime spawns.
    - `xrr_release_squatter` stays for good. `ITEM_SPAWN` into a parent uses it
      (`xr/sync/xrr_item_facts_peer.cpp:417`), and a starved lease (pool dry → local mint) can
      still land on a host creature or squad id, which rows never reserve.
  - the mint census and the static census (`xr/core/xrr_id_space.cpp:121-210`).
  - the frontier plumbing: the `CLIENT_READY` u16, `host_static_frontier_block` and the possession
    mint hint. Under rows the peer's generator holds every host id, so the peer's frontier says
    nothing the host does not already know.
    - The commit states what lease windows key on instead. Read the lease mint first: whether it
      already ignores a block-1 frontier and uses `host_static_frontier_block`, or the host's own
      generator, is unverified.
    - The lease itself stays.
- **Not deleted, with the reason:**
  - **`XrrJoinSync::traders`.** The rows carry `m_trader` / `m_lesnik` contents but not the trader
    profile cfg (`xrr_apply_trader_profile`, `xr/sync/xrr_trade_sync.cpp:153-161`). Narrow it to
    the profile only, or keep it whole.
  - **`JOIN_PHYS_OBJECTS`, `JOIN_DESTROYED_OBJECTS`, `ANOMALY_ZONES_SYNC` join, `JOIN_INTERACTABLES`.**
    These depend on `client_data` (stage 4).
- **Row deletes.** Do not widen `STATIC_RELEASED` into a general row-delete. `ITEM_REMOVE` and
  `WORLD_OBJECT_REMOVE` already cover runtime objects. Stage 7 settles on one row-delete together
  with the one row-spawn.
- **Wire.** Deleted rows need no bump (the table fingerprint covers them). Dropping the
  `CLIENT_READY` frontier field does: protocol +1.
- **Tests.**
  - The whole stage-2 matrix again, now without the oracles.
  - Plus: a host world delta in flight across a host cross-level transition (drop an item, then
    transition at once) is present on the peer after the reload.
  - Plus: a heli killed, or a car damaged, between `WORLD_CREATE` and `CLIENT_READY` is
    dead / damaged on the joiner.

#### Stage 3, checked against the code (2026-10-18)

Four read-only investigations checked this stage against the tree at 4948b6f19, and against the
stage-2 in-game logs (`D:\Playground\xrr-logs\2026-10-18-stage2`). Where this block and the text
above differ, this block wins.

**Corrections to the text above.**
- **The cross-level drop prerequisite is already built.** Stage 2 split the drop watermark, and a
  ChangeLevel keeps the world families. What remains is the in-game test.
- **The heli join replay is not redundant.** Rows never carry a heli (`filter_root`), so the
  replay is the joiner's only `HELI_SPAWN` for a heli online at the cut. It stays until helis ride
  the rows (stage 7). Its real gap: it sends existence and pose but no death, so a heli that died
  before the cut comes up alive. Fix: the replay also sends `HELI_LIFECYCLE` DEATH for a dead heli.
  The heli family stays Ready-gated and outside `is_world_family`: the peer's copies are unsaved and
  reset on every transition.
- **The vehicle join is half redundant.** The row carries pose, hull, wheel and door health and
  door state (`CCar::net_Save` → `SaveNetState`). It does not carry the engine/lights edge, which
  has no CSE field, and the pose is only cut-time. `send_join_states` stays; `VEHICLE_DAMAGE` edges
  move to `send_rpc_world`.
- **Item `client_data` must ride the rows.** Stage 2 strips `client_data` from every row, but an
  item's block holds its remaining uses, fire mode and GL mode, and the CSE has no other field for
  them. Today the Phase-B `JOIN_WORLD_ITEMS` and box snapshots silently re-apply that state.
  - The strip exists for level logic, and items have none. Off the peer's level, `on_register`
    drops an item's `client_data`, exactly as the host's own load does.
  - So the cut keeps `client_data` for `CSE_ALifeItem` rows and strips it only for the rest, until
    stage 4.
  - **That fixes DETACH cuts only.** `client_data` is written by `ClientSave`, and an online
    item's CSE carries the last save's value: an item created since then carries none. At a live
    join the live state still comes from `JOIN_WORLD_ITEMS`, which reads the live item, so it stays
    until stage 4's online refresh. Condition and ammo ride `UPDATE_Write` and are always fresh.
- **The world seed's join half is ~290 lines, not ~500.** Three of its parts are not plain deletes:
  - **The retry queue** also serves runtime DELTAs whose id is held by an online squatter; it
    becomes the one pending-DELTA queue.
  - **`s_host_seeded`** must be filled from the row writer (`build_cut` roots that pass
    `xrr_is_static_world_seed_se` with `flCanSave`). Otherwise the SE_MUTATE skip drops every
    mutation for row-held fixtures.
  - **DELTA** must leave the join flow. Once `BEGIN` no longer wipes a pre-cut DELTA, a jf=1 DELTA
    would apply after the build, and could resurrect a fixture whose `STATIC_RELEASED` it overtook.
- **The lamp hold goes.** Row-built lamps come online through vanilla's load path. A DELTA fixture
  that lands inside the boot window still waits, in the pending-DELTA queue, until the world has
  settled for 120 frames. In live play `s_postload_frames` is long past 120, so nothing is delayed.
- **`s_host_seeded` and batch reuse:** the set is global, and the batch's first cut fills it.
  A reused cut needs no second fill.
- **`JOIN_EXPLOSIVES_AUTH` goes; the explosive carve-out stays.** The auth released nothing in all
  three stage-2 joins (224/226/226 set, 0 released): the peer has no all.spawn explosives any more.
  Dropping the carve-out would add an `ITEM_REMOVE(DESTROY)` to every explosion, on top of
  `EXPLOSIVE_EXPLODE`. Kept, a placed explosive released without exploding after the cut stays a
  gap, as it already is after `CLIENT_READY`.
- **Traders stay whole.** The profile has no carrier without the stock: a zero-item Npc snapshot
  would release it. The trade-open solicit path that would make it redundant was never exercised.
- **Box join snapshots only.** `XrrJoinSync::containers` already sends kind Box only; NPC and
  corpse inventories come from `send_join_inventories` and stay until stage 5.
- **Frontier:** the CLIENT_READY frontier never set the lease window. The peer reported block 1;
  the host used its static watermark (block 75) every time. Under rows the lease keys on the host's
  own generator. The grant-apply probe, the adopt probe and `xrr_release_squatter` guard the
  remaining collisions with a peer's pre-grant mints. `PerformIDgen` asserts on exhaustion, so the
  lease's capacity clamp is the only guard there and stays.

**Verify before coding.** Each decides the scope of a deletion:
- **The item channel's deferred-online machinery** (`xr/sync/xrr_item_facts_peer.cpp:181-215`)
  must serve only the `join_bulk` mode. If runtime `ITEM_SPAWN` onlines use it, it stays. It stays
  anyway while `JOIN_WORLD_ITEMS` does.
- **`link_existing_copy` has runtime callers.** Any deletion is the `join_bulk` arm only.
- **The host's heli explode must always destroy the object.** Otherwise a lingering exploded heli
  in `s_helis` is replayed as a live copy.

**Evidence from the stage-2 logs.**
- Seed: `applied=0 present=all taken=0 bad=0`; no retry, blob-only or hold lines.
- Box joins: every reconcile `spawned=0 released=0 adopt_fail=0`.
- `JOIN_WORLD_ITEMS`: 129/129, 150 and 166/166 linked, `no_entity=0`.
- Explosives: 0 released in all three joins.
- No `WORLD-BUILD DIVERGENT`, `ADOPT-OVER-RELEASED`, claim-census, DRY-pool or starved-mint line.
- The presence oracles cannot certify item *state*, because the re-applies are silent. That is the
  item `client_data` correction above.

**Work order.** One commit, protocol 133:
1. **Rows:**
   - The cut keeps item `client_data`.
   - `BEGIN` moves into `xrr_world_rows_send`, sent after the overflow check and checked like the
     chunks.
   - `build_cut` fills `s_host_seeded`.
   - `xrr_refresh_car_se` moves into the rows module.
2. **Message rows:**
   - `JOIN_WORLD_SEED` becomes `WORLD_ROWS` (jf=1: `BEGIN`, `ROWS_CHUNK`, `ROWS_END`).
   - A new `WORLD_FIXTURE` (jf=0) carries DELTA and SE_MUTATE, sent through `send_rpc_world` and
     added to `is_world_family`. jf=0 holds it until the world is live, in order with
     `STATIC_RELEASED` and the item facts. It is not a per-mod slot, but the two halves of one row
     whose lifetimes split.
   - `take_boot_cut` and the deferral test become `type == WORLD_ROWS`.
3. **World seed:**
   - Delete the join walk, the peer stash, `peer_apply_stashed_seed` and its two seams, the
     blob-only branch and the lamp hold.
   - The retry queue becomes a pending-DELTA queue, settle-gated.
   - Keep `s_pending_blobs`, SE_MUTATE and the se dirty flush.
4. **Join snapshots:**
   - Delete `XrrJoinSync::containers` and `JOIN_EXPLOSIVES_AUTH`.
   - `JOIN_WORLD_ITEMS` stays until stage 4.
5. **Heli and vehicle:**
   - The heli replay sends death.
   - `VEHICLE_DAMAGE` edges go World.
6. **Diagnostics and ids:**
   - Delete the WORLD-BUILD DIVERGENT alarm, the claim census, the ADOPT-OVER-RELEASED probe, and
     the mint and static censuses (with their engine calls in `create()` and
     `xrServer_process_spawn.cpp`).
   - Delete the frontier: the `CLIENT_READY` u16, `host_static_frontier_block`, the possession hint
     and `peer_capture_frontier`. The lease and the possession mint use `PerformIDgen` with a
     capacity clamp.
   - Optional: drop the xrRazom-only `xrr_idgen_bounded` and the bounded `tfGetID` from the engine.

About −900 / +150 lines.

**Decisions** (recommendations; open until the user answers):
- **Item `client_data` rides the rows**, for DETACH-cut fidelity. `JOIN_WORLD_ITEMS` waits for
  stage 4's refresh either way.
- **Split `JOIN_WORLD_SEED` into `WORLD_ROWS` + `WORLD_FIXTURE`.** This mints one slot. The
  alternative keeps one jf=1 row and needs a world-ready stash for DELTA forever.
- **Keep the explosive carve-out** and delete only the auth.
- **The lease drops its window.** Host lease ids can then land in low blocks, where a peer's few
  pre-grant mints sit. That means a few more squatter evictions, which the existing probes already
  handle.
- **Remove the engine's bounded id generator**, an xrRazom addition with no caller left.
- **Heli: send death with the replay** (option A). Moving the heli family to World would not fix
  a heli that died before the cut.

**Tests.**

| Run | Expect |
|---|---|
| The stage-2 matrix again, including its unrun rows (superseding `LOAD_LEVEL`, NPC pickup, physics prop, lamps, fresh game, same-level ChangeLevel, second peer) | Same results, without the deleted oracles |
| A half-used multi-use item (vodka, cigarettes) in a box, host save load (DETACH) | Same uses on the peer before the box is opened |
| Host drops an item, then transitions at once | The item is on the peer after the reload |
| Host creates a fixture (a deployable lamp, a mod stash) between `WORLD_CREATE` and `CLIENT_READY` | It reaches the joiner; a lamp is lit |
| A fixture created while a peer reloads cross-level | It reaches the peer after the reload |
| A fixture released and its id reminted | No resurrection on the peer |
| A heli killed before a peer joins | Dead on the joiner |
| A heli killed between `WORLD_CREATE` and `CLIENT_READY` | Dead on the joiner |
| A car parked damaged away from its save pose, engine running, peer joins | Pose, damage and engine state match |
| Trader opened right after a join | Profile and stock correct |
| A hand-placed explosive exploded after a join | One explosion on the peer, no duplicate destroy |
| Long session with transitions | No `DRY` pool; squatter evictions rare and logged |
| A half-used item put in a box after the last host save, peer joins live | Uses wrong until the box is opened (accepted gap, below) |
| A dead heli whose visual has no `destroyed` section, peer joins | Dead hull on the joiner, as on the host |

#### Stage 3, as built (tested in-game, sessions A–C)

Protocol 133. Everything in the work order landed, including the optional engine removal. Each
deviation below came out of the netproto and adversarial reviews.
- **Verify-before-coding results.**
  - The deferred-online machinery serves only `join_bulk`, so it stays as long as `JOIN_WORLD_ITEMS`
    does.
  - `link_existing_copy` has runtime callers and is untouched.
  - **A heli explode does not always destroy the object.** `CPHDestroyable::Destroy` runs only when
    the visual has a `destroyed` section.
    - The replay skips a hull that is `Destroyed()`. A dead hull that is not destroyed goes out as
      `HELI_SPAWN` + `HELI_LIFECYCLE` DEATH, because the host still shows that hull.
    - Residual: the joiner's copy loops the broken sound, which the host stopped at the explosion.
- **The box-content premise is narrower than stated.** `JOIN_WORLD_ITEMS` covers ground items only.
  - At a live join, a box child's `client_data` state (uses, fire/GL mode) is the last save's
    value, or none for an item created since. It is corrected only when the box is opened (the
    solicited snapshot).
  - Box snapshots also ran after every post-ChangeLevel `CLIENT_READY`, and that was the only
    re-sync for box contents moved in live play. The peer marks any item it moves into a holder
    other than its own actor as unsaved (`xr/sync/xrr_possession.cpp:603`), so its autosave drops
    it.
    - **Seen in session A:** a vodka the host put into a Cordon box was missing from the peer's box
      after every return to Cordon (`ItemMove … no local copy … divergence`) until the box was
      opened.
    - Ground items survive because `JOIN_WORLD_ITEMS` re-sends them.
  - Accepted, by the user's decision: stage 4 fixes it at the root (peer-saved host items, below)
    rather than by restoring the snapshot.
- **`WORLD_ROWS` `BEGIN` drops the fixture queues** (`peer_drop_pending`, which also resets the
  settle counter). Queued deltas and mutations belong to the world the cut replaces. Left in place,
  they could release a row-built object or resurrect a fixture from the discarded timeline.
- **A squatter that the peer must keep drops the delta** (own item, mirror, dummy), as the old retry
  queue did. Otherwise it would be asked again every frame until the deadline.
- **`VEHICLE_DAMAGE` joins `is_world_family`.** Every `send_rpc_world` message must be in that list,
  or a ChangeLevel drops what is already queued.
- **The lease and the possession mint keep 1024 ids in reserve.** Vanilla mints `R_ASSERT` on an
  exhausted generator, and without the window nothing else kept co-op mints off the last ids.

Log lines that prove it:
- `[rows] rx BEGIN: codec=rtc`, then the stage-2 build lines.
- No `[worldseed] seed rx` / `peer_apply_stashed_seed` line, and no `JOIN_EXPLOSIVES_AUTH` line.
- At runtime, `[worldseed] delta applied: id=… sec=…`.
- `[idspace] lease: minted inline 512 ids [lo..hi]`, with no frontier block in the log line.

**In-game, session A (2026-10-18, GAMMA, logs in `D:\Playground\xrr-logs\2026-10-18-stage3-A`).**
- **Join:** 23,646 of 23,646 rows, 0 conflicts, checksum ok. The cut ran `rtc9` because the host's
  `user.ltx` still has `xrr_rows_codec 1`.
- **Lamp placed during the join:** reached the peer and was lit. It applied about 15 s after the
  load, which is the 120-frame settle at GAMMA's post-load frame times.
- **Lamp placed during a transition:** not testable, because the peer reloads almost as fast as the
  host.
- **Host-dropped item:** persisted across four Cordon↔Garbage transitions.
- **Leases:** 512/512 on every load, 0 starved mints, the reserve never reached.
- **Box item moved in live play:** lost on transition (above).
- **Benign:** a broken crate's saved debris re-sends as DELTA after the host reloads its level, and
  lands on the peer's identical copy.

**In-game, session B (2026-10-18, GAMMA, logs in `D:\Playground\xrr-logs\2026-10-18-stage3-B`).**
The host ran ten joins, all cut with `rtc`.
- **Heli:** the host killed it while the peer's level load was under way. It did not come back on
  the peer: no later join spawned heli 28480, because the replay skips a `Destroyed()` hull. The
  `HELI_LIFECYCLE` DEATH replay, for a dead hull that is not destroyed, was not exercised.
- **Car:**
  - Spawned and never saved, then a peer joined: in place.
  - Damaged and moved while the peer loaded: at the host's pose. Damage was not checked
    separately.
- **Hand-placed explosive after a join:** no issues.
- **Trader** (army warehouse medic, opened right after the join): profile and stock correct.
- **Warnings:**
  - The only xrRazom ones are reliable sends failing within milliseconds of a peer disconnecting,
    as in stage 2.
  - The host's 290 Lua tracebacks are GAMMA mod noise (`CANTED AIM TRACE`, FDDA callbacks).

**In-game, session C (2026-10-18, GAMMA, logs in `D:\Playground\xrr-logs\2026-10-18-stage3-C`).**
- **Fresh game:** the host created a new game, and the peer joined it: 23,298 of 23,298 rows, 0
  conflicts.
  - Five more joins followed on Cordon, Garbage and the Bar, every build complete.
  - Six transitions; every lease 512/512 with 0 starved mints; no id collision or abandoned delta.
- **Physics prop:** a crate pushed on the host stayed where it was left across peer transitions.
- **Fixed lights on the join level:** correct.
- **Warnings:** disconnect-time send failures as before, and one known X10 `pending item props
  EXPIRED` (a rope).
- **Superseding `LOAD_LEVEL` is unreachable from the host.** The join guard holds both transitions
  and save loads while a peer loads (`transition blocked — waiting for '<peer>' to finish
  loading`). The abort path stays as a defence.
- **Not verified:**
  - NPC pickup during a join: GAMMA NPCs would not loot in the window.
  - A same-level ChangeLevel.
  - A second peer.
  - The DETACH box-uses row: opening the box re-syncs it, so it can't be observed. Stage 4 covers
    that state.

### Stage 4: `client_data` and per-object Lua state

**Goal.** The peer restores level object logic the way vanilla does on a load, instead of
re-deriving it.

- **Host.**
  - Stop clearing `client_data`. Do not filter it either: the engine scopes it at `on_register`
    by vanilla's own predicate.
  - Refresh online objects before the cut. This is the `refresh_car_se` pattern
    (`xr/sync/xrr_world_seed.cpp:107-122`: `go->net_Save(pkt); se->load(pkt)`), generalized to
    every online in-scope row with `net_SaveRelevant()`, actor excluded.
    - **Refresh into the written row only.** Swap the CSE's `client_data` and saved bones out,
      `load`, `Spawn_Write`, then restore, as stage 2 does for clearing. A join then never changes
      the host's own entities.
    - Cars are the exception: `refresh_car_se` already writes the host CSE today.
    - `CLevel::ClientSave` cannot be scoped (`Level_network.cpp:249-298`).
    - One refresh brings `client_data` (binder logic position) and `CSE_PHSkeleton` saved bones
      up to date together.
    - DETACH needs no refresh: the registry is the save just loaded.
  - **pstor sidecar.** `{u16 id, pstor, pstor_ctime}` for online in-scope rows with non-empty
    `client_data`, read live from `db.storage[id].pstor`.
    - It needs a shared helper lifted from `write_npc_pstor_blob`
      (`xr/net/xrr_rpc_npc_trade.cpp:306-337`), without the dialog-lock strip and with `CTime`
      support (`xr/sync/xrr_pstor_serialize.h`).
    - Offline statics have no source and ship nothing; that is vanilla parity. Restrictors keep
      storage while offline (`V:bind_restrictor.script:80`).
- **Peer.** Install the pstor sidecar as `m_data.game_object[id] = {pstor_all, pstor_ctime}`
  before `SLS_Default`; the world-create seam is fine.
  - The vanilla consumer `on_pstor_load_all` (`V:alife_storage_manager.script:30-44`) moves it
    into `db.storage` inside binder load.
  - Never pre-install into `db.storage`: the binder `__init` wipes it
    (`V:bind_physic_object.script:32`).
- **Peer-saved host items** (from stage 3's session A).
  - The peer marks every item it moves into a holder other than its own actor as unsaved
    (`xr/sync/xrr_possession.cpp:603`), whether that holder is a box, the ground or an NPC. It
    relies on a re-sync at every entry.
  - Under the rows, the peer's world is the host's registry, and the world-gated item facts reach
    it even across a transition. So the vanilla rule fits: an item in a box or on the ground is
    saved. Only the avatar holder stays unsaved, because its gear is per-machine.
  - Check before changing it:
    - what each re-sync that the unsaved mark depends on would do with a saved copy: the box
      solicit, `JOIN_WORLD_ITEMS`, and NPC and corpse inventories (stage 5);
    - whether a fact the peer missed while disconnected can leave a saved stale copy. A rejoin
      re-cuts, so it should not.
  - **Retires:** the transition gap for box contents. It also retires `JOIN_WORLD_ITEMS`' role as
    the ground-item re-sync, once the online refresh covers its `client_data` half.
- **Engine.** None.
- **Wire.** The pstor sidecar: protocol +1.
- **Prerequisite: move the runtime deltas onto the world gate** for every join half this stage
  retires:
  - host-originated `INTERACT` (`xr/net/xrr_rpc_world.cpp:239`, `send_up_or_fanout`);
  - `ZONE_STATE` and `ANOMALY_ZONES_SYNC`;
  - `ARTIFACT_REVEAL` (`xr/sync/xrr_artifact_sync.cpp:229`).
  - For `PHYS_STATE_BULK`, first check whether the settled keep-alive
    (`xr/sync/xrr_physics_sync.cpp:706-748`) re-sends a prop that came to rest inside the window.
    If it does not, give a settled frame a world-gated reliable send.
- **Retires:**
  - `JOIN_PHYS_OBJECTS`, once the refresh carries shell poses;
  - `JOIN_DESTROYED_OBJECTS`' join half:
    - broken breakables and destroyed hulls are released and absent from the rows
      (`BreakableObject.cpp:246-254`, `PHDestroyable.cpp:217`);
    - lamp broken state rides `client_data` (`HangingLamp.cpp:226`);
    - exploded explosive props: confirm they are released;
  - `JOIN_INTERACTABLES`' door and restrictor entries (campfires stay; their state is
    `m_data.campfire_states`);
  - the join-time "nil" wait in `xrr_patch_restrictor_logic`;
  - the `loaded=false` hacks in `xrr_patch_client.script:118-134` (the reason they exist is that
    no `client_data` was shipped);
  - `ANOMALY_ZONES_SYNC`' join half, if the zone binder's `cur_layer` rides `client_data`. Check it
    first; the runtime post-emission rebroadcast stays.
- **Gains, for free:**
  - level-changer `enabled` / invite (no sync exists today);
  - smart-cover loopholes;
  - zone disabled state;
  - heli client state on all.spawn helis.
- **Stays.**
  - `LOGIC_SECTION` live deltas;
  - `xrr_patch_logic_heal`, which now also heals the host's bad saved logic on the peer;
  - the world-init mutes.
- **Risks.**
  - **A Lua error in any binder `:save` at the cut deletes that object's binder on the host.**
    `CScriptBinder::save` wraps the call in `catch(...) { clear(); }` (`script_binder.cpp:219-232`).
    - A real save carries the same risk. The difference is that the cut runs it at a new time,
      against the live world.
    - `refresh_car_se` already does this for cars at every join, which is precedent but not proof.
    - Log every refresh failure by section.
  - **Host frame cost:** one Lua binder save per online relevant object (hundreds on GAMMA). Not
    measured; time it in this stage.
  - **The three static schemes that write pstor** (`V:heli_move.script:138`, `ph_car.script:348`,
    `sr_psy_antenna.script:414`) are the discriminating test for the sidecar. If it proves
    unnecessary, drop it rather than keep it on principle.
- **Tests.**

| Run | Expect |
|---|---|
| Host opens a scripted door, peer joins | Peer's door starts in the host's section with no `JOIN_INTERACTABLES` entry |
| Host disables a zone or breaks a lamp, peer joins | Same state on the peer, with no destroyed/zone join message |
| Disabled level changer on the host | Disabled on the peer |
| Host pushes a physics prop, peer joins | The prop is at the host's pose, from the row |
| Heli on its scripted path (`heli_move` pstor) | Peer's heli logic continues, not restarted |
| Peer leaves for a level, returns | keep=true rows restore the host's logic on re-entry |
| Lua error injected in one binder save | That binder logged as failed; host world otherwise intact |
| Host puts an item into a box, peer transitions away and back | The item is in the peer's box before it is opened, with no `ItemMove … divergence` |

#### Stage 4, checked against the code (2026-10-18)

Four read-only investigations checked this stage against the tree at 1238a7dce and the stage-3
logs. Where this block and the text above differ, this block wins.

**Corrections to the text above.**
- **An online object carries no live `client_data` at all.**
  - Connect spawn clears it (`xrServer_CL_connect.cpp:51-52`), and `RestoreNetState` clears a
    PHSkeleton's saved bones (`PHSkeleton.cpp:264-288`).
  - An online non-zone row is therefore empty, or holds the last host save's snapshot.
  - So the refresh is the stage. Dropping the strip alone gains nothing, and props would ship
    their spawn pose.
- **Swapping `client_data` and the saved bones is not enough.** `se->load` also writes other
  fields, and Lua se classes cannot override `load`:
  - on a PHSkeleton: `_flags` (including `flNotSave` and `flSpawnCopy`) and `source_id`
    (`xrServer_Objects.cpp:263-268`);
  - on a projector or stationary gun: the pose (`xrServer_Objects_ALife.cpp:1710-1715`,
    `:2266-2271`);
  - on a car: the pose, doors, wheels and health (`:1928-1953`).
- **A binder-save error crashes the host in Release; it does not wipe the binder.**
  - Release builds without exceptions (`xrCore/xrCore.h:44-45`), and a Lua error goes through
    `lua_pcall_failed` → `Debug.fatal` (`script_engine.cpp:273-294`).
  - That is the exposure every save already has, and `refresh_car_se` carries it at every join
    today.
- **The pstor sidecar is dropped.**
  - `client_data` never carries pstor: `xr_logic.pstor_save_all` returns early under marshal.
  - Vanilla never persists a static's pstor (§1 item 4, confirmed across the 816 GAMMA mods). Even
    on the host it survives neither an offline cycle nor a load, because binder `reinit` /
    `__init` empty it.
  - Four non-creature schemes write pstor: `heli_move`, `ph_car`, `sr_psy_antenna` and
    `ph_sound`. For all four, an empty pstor on the peer is load parity.
  - For `sr_psy_antenna` the sidecar would be harmful. `inside` describes the host's actor, so
    the peer would run `zone_leave()` and push its psy globals below baseline.
- **Gains:** drop "heli client state on all.spawn helis" and the `heli_move` test. `filter_root`
  drops every heli, and the peer's heli is a mirror whose logic does not run.
- **The `loaded=false` hacks** (`xrr_patch_client.script:118-134`) exist because the old flow loaded
  the level twice (commit c812e1c0a), not for lack of `client_data`.
  - `xrr_patch_logic_heal` now heals that "nil" case.
  - Under stage 4 the hacks would throw away the host's logic, so they go on every boot,
    including those without a cut.
- **The prerequisite list loses two entries:**
  - `ZONE_STATE`: `CCustomZone::load` restores only Disabled / Idle, so live phases keep their
    join bulk (consistent with §5).
  - `ARTIFACT_REVEAL`: its visibility is not persisted.
- **Boots without a cut.** `sync_join_all` runs on every `CLIENT_READY`, and 11 of the 26 in
  stage 3's logs were `cut=0`: transitions, redirects and the peer's own level changer.
  - Each still applied 77–213 phys entries and 12–166 items.
  - On those boots the join halves are the only reconcile, which shapes decision 1.
- **Vehicles** (settles a §4 open item): wheel, door and hull health ride `CCar::net_Save`, so after
  a cut the `VEHICLE_STATE` pose and the damage replay are redundant. The engine and lights edge
  still needs `send_join_states`. Nothing is retired here.

**Mechanism: the refresh, in `write_subtree`, online rows only.**
1. **Gate.** The row is `se->m_bOnline`, and `net_Find(id)` is live, not `getDestroy()`, and
   `net_SaveRelevant()`. DETACH rows are all offline, so a DETACH cut skips the refresh on its own.
2. **Snapshot** `client_data`, `o_Position` and `o_Angle`.
   - On a `CSE_PHSkeleton`, also `_flags`, `saved_bones` and `source_id`.
   - On a car, also `door_states`, `wheel_states` and `health`.
3. **Load.** `net_Save` into a packet, then `se->load`. Check `r_tell == w_tell`, as
   `Process_save` does. On a mismatch, restore and write the old row.
4. **Write.** `Spawn_Write`, then restore. The host's CSE ends unchanged.
5. **No strip any more.** `refresh_car_se` folds in and is deleted.

Rejected:
- a scratch CSE: it runs Lua se `__init` / `STATE_Read` per object, which is unaudited;
- calling `ClientSave`: it can't be scoped, and it runs every NPC binder save.

**Peer-saved host items.** What decides is whether the copy carries the host's id. Every re-sync
matches by id and section, so a saved host-id copy is linked or kept, never duplicated. Session A
showed it: flask 22959 came from the rows, was saved, and survived every transition; vodka 22967
went through the verb, was unsaved, and was lost.
- `xr/sync/xrr_possession.cpp:603` becomes TRUE.
  - The verb handles host ids only (`:325`).
  - The unsaved holders (mirrors, avatars, stash anchors) exclude their whole subtree anyway.
- Three sites become FALSE only when the adopt failed (`se->ID` ≠ the host id):
  `xrr_item_facts_peer.cpp:234` (`spawn_copy`), and `xrr_container_sync.cpp:472` and `:727`.
- The peer's own ground drop (`xrr_item_intent_send.cpp:255-260`): its FALSE goes (decision 3).
- Comments that go stale:
  - `xrr_possession.h:16` and `xrr_possession.cpp:601-602`;
  - `xrr_item_facts_peer.cpp:220-221`;
  - `xrr_container_sync.cpp:470` and `:724-725`;
  - `xrr_item_intent_send.cpp:255-256` and `:300`.
- **Unchanged:** grenade copies, avatar gear, mirror roots, materialized stash boxes (their flag is
  `peer_owned_anchor`'s marker) and host-side thrown missiles.
- **Residuals:**
  - `xrr_item_facts_clear("level transition")` drops parked facts at teardown. A divergence from
    that now persists until the box is opened, the next fact about that id, or a rejoin, instead
    of healing at the next transition. It is already logged.
  - A drop the host refuses leaves a ghost until the next rejoin.

**Peer Lua.**
- Delete the `loaded=false` hacks.
- Keep the restrictor "nil" wait. It runs on any init that is not a load, which a cut-less boot
  into an unvisited level still has.

**Wire.** No new message, but protocol 134. The row bytes keep their format, but a peer still
carrying the hacks would silently discard every row's logic, and the config fingerprint does not
cover scripts.

**Work order.** One commit:
1. The host refresh, with no strip; `refresh_car_se` is deleted.
2. The `loaded=false` hacks removed.
3. Peer-saved host items: the four sites and their comments.
4. Protocol 134.
5. One log line per cut: rows refreshed, failures by section, the largest row, and the refresh's
   milliseconds.
6. **The join halves report corrections.** Each kept join half compares before it applies, and
   logs one summary per join (`matched=N corrected=M`) plus one line per corrected id, capped.
   - A correction after a cut means the row was wrong. In-game the join half hides that, so the
     log is the only place it shows.
   - It is also the evidence the follow-up stage deletes on: a join half that never corrects
     after a cut can go.
   - Covered: `JOIN_INTERACTABLES` (section), `JOIN_PHYS_OBJECTS` (pose beyond a threshold),
     `JOIN_DESTROYED_OBJECTS` (object still intact) and `JOIN_WORLD_ITEMS` (linked copy whose state
     differed).

**Decisions** (recommendations; open until the user answers):
1. **Retire no join half in stage 4** (agreed, on the condition that they cannot hide a defect:
   work order item 6).
   - The join halves are idempotent against the rows:
     - `JOIN_INTERACTABLES` skips a section that already matches
       (`xrr_patch_logic_section.script:43`);
     - `JOIN_PHYS_OBJECTS` re-sets the same pose, which wakes the shell, and it settles in place.
   - Retiring them now needs either a per-peer "booted from rows" flag, which deletes no code, or
     proof that cut-less boots don't need them.
   - A follow-up stage deletes them on log evidence. Its prerequisites:
     - a reliable settle frame for generic items, sent to subscribed but not-ready peers;
     - a world-gated `ANOMALY_ZONES_SYNC`;
     - optionally, a world-gated `INTERACT` (buttons).
   - Retirement candidates for it:
     - `JOIN_PHYS_OBJECTS`;
     - `JOIN_DESTROYED_OBJECTS`' breakable, destroyable and explosive half. Lamps keep theirs: a
       dead lamp re-lights from its save. Cars keep `b_exploded`.
     - `JOIN_INTERACTABLES`' door and restrictor entries;
     - `ANOMALY_ZONES_SYNC`' join half, which collected 0 zones in all 26 joins;
     - `JOIN_ARTIFACT_PATHS`;
     - `JOIN_WORLD_ITEMS`.
2. **Refresh items too** (agreed). It closes stage 3's box-uses gap at joins, and it is what lets
   `JOIN_WORLD_ITEMS` retire later. Fall back to non-items only if the measured hitch is bad.
3. **Save the peer's own ground drops** (agreed).
4. **No crash guard around binder saves.** The exposure is the same as a save, and the
   callback-swap idea leaves the Lua stack state after an error unverified.
5. **Same-level cut: nothing separate.** The refresh lives in `write_subtree`, so every cut gets
   it. A same-level ChangeLevel is not reachable in normal play (only a debug teleport, and not
   reliably), so it has no test row.

**Tests** (replace the table above).

| Run | Expect |
|---|---|
| Host opens a scripted door, peer joins | Door in the host's section from the row; `JOIN_INTERACTABLES` finds it matching |
| Host pushes a physics prop, peer joins | Prop at the host's pose before `JOIN_PHYS_OBJECTS` lands |
| Half-used item in a box, peer joins live | Same uses before the box is opened |
| Host puts an item into a box, peer transitions away and back | In the box before it is opened; no `ItemMove … divergence` |
| Peer drops an item, transitions away and back | Still on the ground, once |
| Peer away, host changes a door, peer returns (no cut) | Door in the host's section |
| Host disables a zone or breaks a lamp, peer joins | Same state on the peer |
| Disabled level changer on the host, peer joins | Disabled on the peer |
| Refresh cost and largest row | Logged per cut on GAMMA; the row well under `NET_Packet`'s 16 KB |
| Every join, after a cut | Join halves log `corrected=0`, except dead lamps (below). A correction names an id to look at: either the row was wrong, or the host changed it between the cut and the apply |

#### Stage 4, as built (tested in-game, session D)

Protocol 134. The whole work order landed. These deviations came out of the netproto and
adversarial reviews:
- **Item pose.**
  - Single-player `net_Export` ships no item pose, so a live ground item's CSE still holds its
    drop point.
  - The refresh now sets a parentless item's row pose from the live object.
  - `JOIN_WORLD_ITEMS` sends the live pose as well. Before, it pulled every kicked or rolled
    ground item back to where it was dropped, at every join.
- **Saveability is decided after the refresh, as vanilla's save walk does.** An object whose
  refreshed flags fail `can_save()` gets no row, and its subtree goes with it. Such an object is
  destroyed or exploded and waiting on its debris (`flNotSave`). Logged as "not saveable once
  refreshed".
- **Correction logging:**
  - `JOIN_WORLD_ITEMS` compares only live copies; offline ones are counted as `offline`.
    `blocked` entries are counted too.
  - A section mismatch now releases the local squatter. A saved local copy can outlive the id it
    was minted at.
  - `JOIN_INTERACTABLES` counts `failed` (the switch threw) and `skipped` (refused, or not ours to
    replicate).
  - `JOIN_DESTROYED_OBJECTS` judges a lamp by health (new `CHangingLamp::IsAlive`, a public
    accessor), and counts `unhandled` (a recycled id now holds another class).
- **Expected corrections:** a dead lamp. Its row carries only the on/off state, and its health
  comes from spawn data, so it re-lights on the peer and `JOIN_DESTROYED_OBJECTS` kills it again.
  This is vanilla save/load behaviour; the lamp half of that message stays.
- **Not done:**
  - **No 16 KB guard.** Any object that overflows `NET_Packet` already crashes every vanilla
    save, and a size check after `net_Save` comes too late. The largest row is logged per cut.
  - **`ITEM_MOVE` carries no section.** The move verb can still move a stale copy of a different
    item at a recycled id. That needs a payload change, deferred.

Log lines that prove it:
- Host: `[rows]   refresh: N live objects in X ms, 0 load/save mismatches; largest row B (section)`.
- Peer: `[join-check] JOIN_INTERACTABLES / JOIN_PHYS_OBJECTS / JOIN_WORLD_ITEMS /
  JOIN_DESTROYED_OBJECTS: matched=… corrected=… cut=1`, once per join.
- No `ItemMove … no local copy … divergence` after a box transition.

**In-game, session D (2026-10-18, GAMMA, logs in `D:\Playground\xrr-logs\2026-10-18-stage4-D`).**
The host ran three joins with a cut and four transitions.
- **Seen by the user:** an opened door stayed open for the joiner; a dropped weapon kept its pose;
  a pushed crate stayed where the host left it; the peer's own drop survived a round trip; a box's
  water showed the right uses before opening; a destroyed bulb stayed destroyed.
- **Refresh:** 567, 1,046 and 1,048 live objects, 1–3 ms per cut, 0 load/save mismatches; largest
  row 1,706 B (a `space_restrictor`).
- **Join halves after a cut:**
  - `JOIN_PHYS_OBJECTS`: corrected 0 of 168, 0 of 160, and 1 of 206 (0.03 m, just under the
    rotation threshold).
  - `JOIN_WORLD_ITEMS`: corrected 1 of 13 (an `af_soul` that moved 5 m inside its zone), then 0
    (126 copies still offline at the check), then 1 of 128 (an `af_dummy_battery` whose charge
    rose in the window).
  - `JOIN_DESTROYED_OBJECTS`: the expected dead lamp, twice.
  - `JOIN_INTERACTABLES`: blind. All 23 entries were pending, because door binders bind after the
    join bulk. **Fixed:** those entries now report as `JOIN_INTERACTABLES late: …` when they land.
    Script only, not yet deployed.
- **Box contents across transitions:** a flask that came with the rows stayed in its box through two
  transitions (`kept=1 spawned=0` on reopening). The stage-3 case itself, an item the host moves
  into a box in live play, was not exercised.
- **Transitions (`cut=0`):** 8–20 item corrections and 9–14 phys corrections per arrival. That is
  the expected reconcile on this path. Two patterns to note for the follow-up stage:
  - The host's own ground eatables lose their remaining uses when they switch offline on the host:
    vanilla clears an offline object's `client_data` (`alife_switch_manager.cpp:201`). The peer's
    copies kept theirs, and `JOIN_WORLD_ITEMS` then wrote the host's reset value onto them.
  - Seven `wpn_mk47_sup` sat about 10 m from the host's pose at every Cordon arrival.

**Join halves retired (user decision, after an observe-only session).** Protocol 135.
- **How it was decided:** for one session these join halves only logged, with no apply, so any
  drift could be walked to and checked in-game with the debug command `xrr_goto <id>`. Logs:
  `D:\Playground\xrr-logs\2026-10-19-observe-E`.
- **Doors and restrictors:** `matched=23 drifted=0` on every join and transition.
- **Physics:** the drift was only small items still settling, or items under the map on both
  machines. The debug-spawned rifles fell through on the host too.
- **Ground items:**
  - The host's own artefact condition snapshot was the wrong side.
  - **Real finding:** eatables far from the joining peer showed full uses. A failed switch-online
    clears `client_data` (`CSE_ALifeDynamicObject::on_failed_switch_online`), and the peer runs
    its first switch pass right after the build.
- **Deleted:**
  - `JOIN_PHYS_OBJECTS`;
  - `JOIN_WORLD_ITEMS`' ground half, with the deferred-online queue it alone used. The avatars'
    items stay.
  - `JOIN_INTERACTABLES`' door and restrictor entries. Campfires stay.
  - `ANOMALY_ZONES_SYNC`' join half.
- **Fix in its place, peer-only:** a ground item the build made on the actor's level keeps the
  host's `client_data` through failed switch-onlines, until a boot or a peer-side move.
- **Zone layers:**
  - The host re-rolls layers on arrival after an emission (`force_spawn_artefacts`), and a first
    visit rolls them on each machine.
  - So `ANOMALY_ZONES_SYNC` is now world-gated (`send_rpc_world`, in `is_world_family`), and the
    host sends it 2 s after every arrival. A peer mid-transition holds it until its world is live.
- **Stays:** `JOIN_DESTROYED_OBJECTS`. A dead lamp re-lights from its save, and a car keeps
  `b_exploded`.
- **Restrictors on a cut-less arrival:** they take the host's init-time `LOGIC_SECTION`, which the
  world subscription delivers once the world is live.
- **In-game** (logs in `D:\Playground\xrr-logs\2026-10-19-retire-F` and `…-F2`):
  - The join built every row, and nothing went wrong without the syncs.
  - Great Swamp zone layers stayed aligned. The post-emission broadcast moved
    `mar_smart_terrain_11_3` from layer_2 to layer_1 on the peer. The arrival broadcast after
    returning moved `mar_smart_terrain_2c_01` from layer_1 to layer_2, which is the re-roll the
    deleted join half used to cover. The user confirmed both visually.
- **Known gap seen:** a ground item the host releases while offline sends no fact, so the peer's
  saved copy outlives it until the id is reused. The squatter release then resolves it
  (`ItemSpawn(parent) … id collision, releasing`).

### Stage 5: creatures per level (direction step 2a)

**Goal.** NPCs and monsters on the peer's level come from host rows. Mirrors become adoption, and
`switch_online` is the engine's own.

- **One apply path.** Creature rows do **not** ride the build rows. Whatever the boot, a
  `LOAD_LEVEL` comes with a per-level creature burst, registered into the live alife at the world
  step (the world seed's `register_object(dyn, true)` path, `xr/sync/xrr_world_seed.cpp:458-490`).
  - A cross-level reload carries no build rows, so this path is needed anyway, and one path is
    simpler than two.
  - The cut is at the same sites as section 2, plus the cross-level transition site.
    - On a cross-level transition, `WORLD_CREATE` goes out *before* the host's own transition
      (`xr/net/xrr_net_level_change.cpp:552`), so the burst is cut there.
    - It carries the destination level's creatures as offline host CSEs, which are valid rows.
    - A cut at the host's later alife load would arrive after the peer's world step.
- **Host.** Write creature rows for the peer's level with their inventories.
  - Blank `client_data` on them. Under marshal, stalker logic is not in it anyway
    (`V:xr_motivator.script:543-549`), and vanilla's own connect spawn clears it
    (`xrServer_CL_connect.cpp:51`).
  - Blank `ini_string`, or stub `register_npc` on the peer. `ini_string` drives `register_npc` →
    job selection for host NPCs on the peer.
  - Squads are left out: their members arrive squadless, as mirrors are today.
- **Peer.** **Adopt** every registered creature row (`MirrorRegistry::adopt_row`).
  - `add`, or `move_to_dead` when health ≤ 0;
  - `m_never_onlined`;
  - `can_switch_online(false)`;
  - `flCanSave = FALSE`, so the peer's autosave never holds host NPCs.
  - `ENTITY_ONLINE` → `reonline_mirror` (`xr/mirror/xrr_mirror_spawn.cpp:532-579`) brings them online.
    Its 4-per-tick cap stays, because `add_online` brings whole inventories.
  - A health-0 row spawns dead through `CEntity::net_Spawn` (`entity.cpp:225`), with no `Die()`
    and no Lua death callback. That is less Lua than today's corpse-on-join `Die()`.
- **Engine seams (mandatory before any creature row exists on a peer).**
  - **Brain freeze.** `CALifeMonsterBrain::update` (`xrServerEntities/alife_monster_brain.cpp:156`)
    returns on a peer session; `CALifeHumanBrain` derives from it.
    - Squadless members are scheduled one by one.
    - `m_smart_terrain_id` is in the row (`xrServer_Objects_ALife_Monsters.cpp:1352`), so an
      unfrozen `process_task` dereferences a null `task()` (`xrServer_Objects_ALife.h:403`; the
      `THROW3` is a Release no-op).
  - **Release freeze.** `redundant()` → `release` (`alife_switch_manager.cpp:232-250`,
    `alife_monster_abstract.cpp:243-272`) must not release a host row on a peer; the host's
    `ENTITY_RELEASED` owns that. Gate it on `xrr_is_mirror_or_corpse(id)`.
  - No new bridge predicate is needed. `xrServerEntities` already includes the bridge
    (`xrServerEntities/xrServer_Objects_ALife_Monsters.cpp:14`), so the brain gate in
    `alife_monster_brain.cpp` can include it the same way.
- **Wire.**
  - A creature-burst sub-action on the row message.
  - `ALIFE_ONLINE_BULK` / `ALIFE_ENTITY_ONLINE` keep their record for avatars and runtime spawns.
    For an adopted NPC, `claim_host_id`'s `Present` arm (`:353-422`) already treats the id as held.
  - Protocol +1.
- **Retires:**
  - NPC join inventories (`send_join_inventories`, `xr/player/xrr_peer_proxy.cpp:285-316`) and
    `XrrNpcInventoryQueue`;
  - the corpse-on-join `Die()` (`xr/mirror/xrr_mirror_spawn.cpp:699-711`);
  - `hold_first_onlines`.
- **Prerequisite: `ENTITY_RELEASED` onto the world gate.** It covers the creature releases in the
  cut → `CLIENT_READY` window.
- **Stays until stage 7:**
  - `create_mirror_cse` and the spawn fields of the record, for runtime creature spawns;
  - avatars on the create path always (`owner_netid` is not in a row).
- **Risks.**
  - **Story ids on creature rows** can collide with the peer's task shadows
    (`xrr_create_shadow_npc`). That is a CTD: `story_objects().add` hits `R_ASSERT4` while
    `duplicate_story_id_crash` is TRUE (`alife_story_registry.cpp:19-36`).
    - Before registering a creature row, probe the story registry and release a conflicting
      shadow first.
    - Same-level shadows retire; off-level ones stay.
  - **Smart terrains run job logic against creature rows.** `se_stalker:on_register` →
    `smart:register_npc`, and `on_unregister` → `unregister_npc`, so the peer's smart terrains
    act on host NPCs; only `try_respawn` and `update` are stubbed. Blanking `ini_string` may not
    be enough, because `m_smart_terrain_id` is in the row. Investigate before this stage starts.
  - **A creature that host offline A-Life moves off the level** stays frozen on the peer until
    `ENTITY_RELEASED`. Its story-id lookups resolve to the stale row.
  - **Dead-row `net_Spawn` with GAMMA binders.** Unverified.
  - **Specific-character uniqueness** (`m_specific_characters`, the world registry container) now
    matters, because rows carry host specific characters.
- **Tests.**
  - Join with stalkers, monsters and corpses on the level: no hand-built NPC, inventories
    present at online, corpses dead with no death callback on the peer.
  - Cross-level transition: the new level's creature burst arrives and old-level creatures are not
    in the peer's autosave.
  - Peer standing near an NPC offline on the host: no brain update and no release.
  - A runtime NPC spawned after the join still mirrors through the create path.

#### Stage 5, model B: creatures the vanilla-MP way (2026-10-19)

**Status:** proposed, not approved. This block supersedes the stage-5 text above and the model-A
block below. The user chose model B after the model-A check. Four read-only investigations grounded
it against 49c6562cd (`side-session-notes/…/stage5-check/modelB/`: `F_offline_changes.md`,
`G_destroy_window.md`, `H_host_wire.md`, `I_peer_create_refresh.md`). An adversarial review
(`J_adversarial_review.md`) followed, and its findings are folded in.

**Why model A was set aside.**
- It shipped every creature of the level offline in the cut, so the peer would hold hundreds of
  frozen records it might never show.
- That took a third cut section, cut-site changes, a world-step apply, three world-gate moves and an
  exception to stage 3's family rule.
- A vanilla MP client holds no a-life: an object exists there only while the server has it online.
  Model B copies that.

**The model.** Host authority stays: the peer follows the host's edges, as a vanilla client follows
the server.

| Host event | Peer |
|---|---|
| Online (`CALifeSwitchManager::add_online`, `alife_switch_manager.cpp:48-73`) | No record: create one from the host's rows (the creature, then its inventory, parent first). Record kept from an earlier online: refresh it in place from the rows. Then the engine's own `switch_online`, through today's drain |
| Offline (`remove_online`, `:75-107`) | The engine's own `switch_offline`, as `xrr_offline_mirror` does today. The record and every id are kept; the record is pinned and frozen |
| Release | The only delete, unchanged |
| `CLIENT_READY` | The bulk carries rows for every creature the host's a-life has online |

The world cut is unchanged and carries no creature.

**Findings that shape it.**
1. **Ids are freed only by a release.** `remove_online` re-reserves the root's id and every child's
   (`alife_switch_manager.cpp:96-99`, `alife_trader_abstract.cpp:268-269`). An offline/online flicker
   therefore never re-creates anything at an id still in use.
2. **The destroy window** (G).
   - **What happens:** after an offline in frame N, the old client objects stay in `map_NETID`
     through N+1 and leave at the top of N+2 (`src/xrEngine/xr_object_list.cpp:268-345`). A spawn at
     the same id inside that window is refused by `CGameObject::net_Spawn` (`GameObject.cpp:314-322`).
     The creature is then online on the server with no client object, and the crash candidates
     follow from that.
   - **Today's guard:** `xrr_release_in_flight` has the right two-frame width, but it covers only
     root ids that xrRazom itself released: no offlines, no children, no engine releases.
   - **The exact check:** `Level().Objects.net_Find(x) == nullptr` for the root and every child id.
     `net_Unregister` runs only from `Destroy`, so live, doomed and queued are one condition. It is
     vanilla's debug-only check in `try_switch_online` (`alife_switch_manager.cpp:186-197`), turned
     into a wait.
3. **What changes on the host while a creature is offline** (F).
   - The offline brain's object handler is stubs, and the offline combat and interaction managers
     are dead code.
   - Common:
     - offline combat (`sim_offline_combat`, `full` by default, GAMMA included) changes rank and the
       Lua kill stats, and releases its victims;
     - squads move their members;
     - smarts reassign `m_smart_terrain_id`.
   - Rare:
     - `se_obj:kill()` makes an offline corpse with no release: surge `make_dead`, `kill_squad`;
     - an item added into a creature already seen online: `give_item` by story id, task setup.
       Restock and NPC trade run only online.
   - No offline writer exists for visual, money, community or name.
   - So the refresh reads the whole row onto the record and reconciles the inventory by id.
4. **The seam is the a-life `add_online`, not the client `net_Spawn`** (H).
   - The subtree is complete right after `object->add_online` (`:71`): children come online after
     the parent in the same call, and squad members take the same path.
   - With mtALife the hook runs on the a-life thread. So do the existing offline hook (`:94`), which
     already sends from it, and the `Spawn_Write` inside `Process_spawn` (Lua `STATE_Write` included).
     That thread never overlaps `FrameMove`, where dispatch and every xrRazom tick run
     (`src/xrEngine/device.cpp:418, 508, 559`).
   - `add_online` also runs on the main thread, for squad `register_member`. The call order still
     holds on the wire.
   - Nothing in xrRazom's send path queues or budgets, so sending from the a-life thread is safe. The
     one limit is GNS's 16 MiB send buffer: a send that overflows it is dropped and logged.
5. **An online creature's host CSE is live in single player.** It comes through `ClientSend` →
   `Process_update`. Children need no refresh at the edge: no client object exists yet, and the last
   offline cleared their `client_data`. In the bulk they are live, so they get the stage-4 item
   refresh.
6. **The yaw trap.** Export writes `o_torso.yaw = body yaw`, but spawn reads `-o_torso.yaw`
   (`CustomMonster.cpp:427-428, 822`). A row taken from a live object would spawn mirrored, so the
   tail carries an explicit yaw.
7. **Peer registration needs no lock.** Dispatch runs inside `FrameMove`, and the a-life thread
   starts after it (I §1.1). `register_mirror` and `apply_delta` already rely on this.
8. **Refresh in place is safe** (I §2.2).
   - The mechanism: `Spawn_Read` + `UPDATE_Read` on the registered CSE. `children` is not
     serialized.
   - Fixups:
     - `m_tGraphID` restored, then moved with `teleport_object`;
     - the story id restored;
     - the pins re-applied.
   - Release-and-register is rejected: it clears relations and map spots, fires the Lua unregister
     hooks and frees ids.
9. **Today's offline reconcile matches by id and section correctly, but drops item state.**
   - It loses remaining uses, fire mode and GL mode by converting to snapshots
     (`xr/sync/xrr_container_sync.cpp:417-526`).
   - It refuses corpses, and it requires a trader. Monsters do carry inventory too
     (`alife_monster_base.cpp:33-37`).
   - For rows: read kept children in place, register new children from their row CSEs, and release
     the surplus through `xrr_release_entity`, whose in-flight mark `GameObject.cpp:1127` relies on.
     It stays for snapshots: `xr/sync/xrr_trade_sync.cpp:203` calls it for every non-stock Npc
     snapshot.
10. **Two online paths bypass the drain today, so they skip any check and the 4-per-tick cap.**
    - **Corpses:** the drain's corpse arm only sets `can_switch_online(true)`
      (`xr/mirror/xrr_mirror_spawn.cpp:271-279`). The peer's own a-life then onlines the corpse on
      its thread in the same frame. `try_switch_online` lets mirrors and corpses through, and a dead
      creature's `can_switch_offline` is false (`alife_dynamic_object.cpp:134-185`).
      - Hazard: an alive mirror goes offline, a dead row arrives the next tick, and the corpse
        onlines over the old object still waiting to be destroyed.
      - With rows, corpses bring full inventories. A join next to many bodies would online them all
        in one pass, the heap case the cap exists for.
    - **NPC mirrors:** they are never pinned `can_switch_offline(false)`. Only avatars are
      (`:319-321`). So the peer's a-life can offline one by distance and later re-online it with no
      row and no check.
    - The fix: corpses go through `reonline_mirror` (check, then budget), and every mirror is pinned
      `can_switch_offline(false)` right after the drain onlines it, as avatars are.
11. **The exact check can wait forever.** A GE_DESTROY to an object that still has a parent is
    ignored (`GameObject.cpp:240-251`), so its id stays taken. At a join, `has_pending_spawns` would
    then hold the load screen. The wait keeps the existing 5 s `MIRROR_CLAIM_RETRY_MS` escape,
    logged loudly.
12. **The edge record's yaw is not seeded yet.** It is filled before `CustomMonster.cpp:822` sets
    `m_body.current.yaw`, and `create_mirror_cse` applies it unseeded today (`:425-430`). The tail
    takes it from the server entity, `-se->o_torso.yaw`.
13. **Creation facts give up after 120 frames** while the host's own client spawn is slow
    (`xr/sync/xrr_item_facts_host.cpp:617-642`). Once the online-edge seed is retired, a GAMMA
    loadout item added to a fresh squad member would be lost that way. Drop a creation only while
    its parent is offline in a-life.

Carried over from the model-A check, still true:
- **Brain freeze.** It stops drift, not a crash; it keys on `xrr_is_peer_session()`. That predicate
  turns false on a disconnect, so the `m_smart_terrain_id = 0xffff` write and the peer
  `register_npc` stub back it up.
- **`redundant()` freeze.**
- **Keep `ini_string`.**
- **The binder vertex snap needs a patch.** It also hits today's re-onlines.
- **Psy-dog phantoms stay on the record path.**
- **Story-id clash:** clear the id, don't drop the row.
- **Non-own squatters are released.**
- **A row from another level is dropped.**
- **Identity:** a corpse record plus an alive row counts as Stale.

**Wire.** No new slot.
- `ALIFE_ENTITY_ONLINE` and `ALIFE_ONLINE_BULK` entries gain a leading kind byte:
  - 0: today's record (avatars, the host actor, psy-dog phantoms, crows);
  - 1: rows plus tail.
- A row entry is `WORLD_FIXTURE` DELTA's entry shape, through one shared writer. That message itself
  is world-gated and does not fit.
- The bulk flushes on a byte budget (128 KB), not on 30 entries. There is no compression; a GAMMA
  stalker is 5–30 KB.
- Protocol 136.
- Every creature message stays Ready-gated, since the peer holds no creature data before Ready. None
  goes World or into `is_world_family`.

```
OnlineEntry:   u8 kind
  kind 0:      PendingMirrorSpawn, field order unchanged
  kind 1:      u16 n_rows, n_rows × RowEntry (root first, then its subtree parent-first), Tail
RowEntry:      u16 id, u16 len + Spawn_Write(TRUE), u16 len + M_UPDATE UPDATE_Write, se field
               (root: client_data stripped, se field empty; children: item se blob)
Tail:          f32 yaw, u8 weap_slot, str weap_sec, u8 body_state, u8 mental_state,
               u8 movement_type, u8 flags, u8 invulnerable, u8 npc_flags, str script_anim,
               u8 script_anim_flags
```

**Host.**
- **New bridge `xrr_on_alife_npc_online(se)`,** after `object->add_online` at
  `alife_switch_manager.cpp:71`.
  - Gate: host, session, and at least one Ready peer.
  - Roots: parentless creatures, not `CSE_ALifeCreatureActor`, not a phantom
    (`m_spec_object_id != 0xffff`), not a crow.
  - It writes the subtree by `write_subtree`'s rule (skip `!can_save()` children and an actor-class
    child; strip the root's `client_data`; no refresh), plus the tail defaults: yaw `-o_torso.yaw`
    and `npc_flags`.
  - It sends through `send_rpc_all`.
- **The client `net_Spawn` seam** keeps `add_alive_npc` and goodwill. Its creature record goes;
  phantoms and crows keep theirs.
- **The `ENTITY_OFFLINE` hook** tests the CSE class instead of `net_Find` + `CCustomMonster`, which
  closes the antifreeze hole.
- **The `CLIENT_READY` bulk** takes its creatures from the a-life's online objects, not
  `Level().Objects`. Children get the stage-4 refresh, through a helper exported from the rows
  module. The tail comes from the live object when there is one.
- **The online-edge Npc seed** (`xrr_schedule_npc_snapshot`, `xr/sync/xrr_alife_send.cpp:370`) goes
  observe-only (decision 2).
- **`send_join_inventories`** and `has_any_inventory_item` are deleted.

**Peer.**
1. **At dispatch, in stream order** (later item facts must land after the row):
   1. Parse with `get_object`.
   2. Drop a row from another level.
   3. Probe everything before registering anything:
      - the root through `claim_host_id`; Present → refresh;
      - every child id;
      - every story id.
   4. Create, or refresh:
      - **Create:** adopt the root (`flCanSave=FALSE`, `can_switch_online(false)`,
        `m_smart_terrain_id=0xffff`; the mirror set, or the corpse set for a dead row) **before**
        `PerformIDgen` + `register_object(…, true)`, root first. Then the se blobs.
      - **Refresh:**
        - check identity: same section and same story id, and a corpse record never takes an alive
          row. Anything else is Stale;
        - read in place, then fix up and re-pin;
        - reconcile the children (in place / register / release);
        - `move_to_dead` if the row is dead.
   5. Queue the tail with the section, position and vertices of the parsed row, since
      `reonline_mirror` and `holds_entity` read them. On a Retry, the queued entry keeps the row
      bytes.
2. **Drain.**
   - Before every online, the exact check `xrr_client_slots_clear(id)` must pass. It requires no
     client object for the root or any child, and no postponed antifreeze spawn for the root. It
     replaces `xrr_release_in_flight` at `xr/mirror/xrr_mirror_spawn.cpp:252, 273`.
   - The wait keeps the 5 s escape, logged loudly.
   - Corpses come online through `reonline_mirror` too, which gives them the check and the 4-per-tick
     budget.
   - After `switch_online`, every mirror is pinned `can_switch_offline(false)`: only the host's edge
     takes it offline.
   - `reonline_mirror` applies the tail yaw.
3. **Lua, in `xrr_patch_client`:**
   - `se_smart_terrain:register_npc` becomes a no-op on the peer;
   - `xr_motivator`'s and `bind_monster`'s `net_spawn` clear a mirror's
     `db.offline_objects[id].level_vertex_id`, `.active_section` and `db.spawned_vertex_by_id[id]`
     first.
4. **Engine gates:** `CALifeMonsterBrain::update` and `CSE_ALifeMonsterAbstract::redundant()` return
   on `xrr_is_peer_session()`.

**Retires:**
- `send_join_inventories` with its helper;
- `hold_first_onlines` and `m_never_onlined`;
- for creatures: the record's spawn half and `create_mirror_cse`. Both stay for avatars, phantoms and
  crows.
- after the observe session: the online-edge seed, its settle broadcast and `xrr_npc_snapshot_pending`.

`xrr_reconcile_offline_npc` stays: non-stock Npc snapshots still use it.

**Stays:**
- trader stock on request, corrective trade, corpse and box snapshots, the static-trader seed and
  goodwill;
- avatar records;
- `XrrNpcInventoryQueue` (stock, weapon arm);
- the live-state layer (AI bulk, weapon, torch, lean, corpse pose);
- MirrorRegistry, until its own step.

**Work order.** Three commits, each testable alone:
1. **`fix(mirror)`: today's mirrors**, unchanged in shape:
   - the exact destroy check in the drain, with its escape;
   - corpses through `reonline_mirror`;
   - the `can_switch_offline(false)` pin after an online;
   - the binder vertex-snap patch;
   - the yaw in `reonline_mirror`, taken from the server entity.
2. **`fix(items)`: creation facts drop only while the parent is offline in a-life.** It must land
   before the online-edge seed is retired.
3. **`feat(join)`: stage 5**, protocol 136:
   - engine gates;
   - host hook, rows and bulk;
   - peer create, refresh and reconcile;
   - `register_npc` stub;
   - deletions;
   - logs:
     - host: per edge, rows and bytes; per bulk, creatures, rows and bytes;
     - peer: per entry, created / refreshed / dropped by reason, children kept / registered /
       released, story ids cleared, squatters released, check waits.

**Later steps it enables** (not stage 5):
- **MirrorRegistry removal.** Membership becomes derived: a peer session, a creature, not the actor,
  an avatar or a task shadow. The per-id caches move into the live-state layer.
- **The remaining `xrr_release_in_flight` users** move to the exact check, plus an engine-level
  `try_switch_online` gate for the peer's own onlines (items).
- **The mirror weapon becomes a vanilla slot switch**: rows carry the real items, which retires
  `weap_sec`.
- **Stage 6 shrinks** to map spots and `SQUAD_REGISTRY`. Stage 7 keeps items, world objects and
  helis.
- **The `CLIENT_READY` → Lua → `EmitJoinSyncTo` round trip.**

**Decisions** (recommendations; open until the user answers):
1. **The online hook writes and sends from the a-life thread**, as the offline hook does, so both
   edges keep a-life order on the wire. Queueing to the main thread instead would have to queue the
   offline edge too, or the order flips.
2. **The online-edge Npc seed goes observe-only for one test session** (log corrections, apply
   nothing), and is deleted on that evidence. That is how stage 4's join halves retired.
3. **Crows stay on the record kind.**
4. **No dedupe for an item creation fact that the row already carried.** The peer links the
   duplicate idempotently (`xr/sync/xrr_item_facts_peer.cpp:370-380`).
5. **The exact check covers the creature online sites only in stage 5.** Its wider use is a follow-up.
6. **Keep the host's `ini_string`** (carried from model A). Story NPCs keep their `[story_object]`
   id on the peer. The cost: an all.spawn story NPC's mirror runs its real `[logic]`, and its
   `[death]` effects run on the peer as well as on the host. Item spawns are already NOP'd there;
   info portions are idempotent. A test row checks it.

**Verify before coding: results.**
- **`spawn_ini()` is never held across frames.** Vanilla uses are locals; GAMMA peer uses are the
  client object's own ini. Mods outside the flattened set are not checked.
- **`xrr_reconcile_offline_npc` stays** (finding 9).
- **The send path from the a-life thread is safe** (finding 4).

**Known residuals:**
- **The `CLIENT_READY` → Lua `OnClientReady` → `EmitJoinSyncTo` round trip is now the only source
  of creatures at a join.** A Lua error there is fatal in Release, so it is not silent. Moving the
  emit into C++ remains a follow-up.
- **One reliable lane carries everything.** On a slow link a large bulk delays later messages
  behind it. Not measured.

**Tests.**

| Run | Expect |
|---|---|
| Join on a level with stalkers, monsters and corpses | Bulk logs creatures / rows / bytes; peer logs created N, 0 dropped; inventories present at online, corpses dead with no death callback |
| Host offline then online within 1–2 frames (flicker at the bubble edge) | The peer logs a wait on the exact check; no double object, no CTD |
| An NPC goes offline, then comes back dead (killed offline) right away | The corpse waits on the check, then comes online through the drain |
| A join next to many corpses | Corpses come online 4 per tick, with their inventories |
| The peer walks away from a mirror the host keeps online | The mirror stays online on the peer (offline pin) |
| A story NPC with a `[death]` scheme, killed by the host | Only the host's effects land; nothing harmful duplicates on the peer |
| A fresh GAMMA squad member whose loadout grows after it comes online | The added items reach the peer (creation facts wait for the client spawn) |
| An NPC re-onlined many times | Keeps map spots, relations and `m_data`; reconcile `kept=N registered=0 released=0` |
| An NPC that moved while offline | Comes online at the host's position, not the peer's bookmark |
| An NPC whose rank changed in offline combat | Shows the new rank after re-online |
| An NPC killed while offline on the host (surge) | Comes online as a corpse, with no peer death callback |
| `give_item` into an NPC the peer has seen | The item is in its inventory after re-online |
| A half-used item in an NPC's inventory | Same uses on the peer |
| Companions after a cross-level transition | Arrive as rows with their inventories |
| A runtime NPC spawn | Arrives through the online edge as rows |
| Observe session: online-edge seed | Every `seed check` reads `missing=0 extra=0` |
| Avatars, crows, psy-dog phantoms | As today |
| Solo, host with no peers | Byte-identical; the hook returns before writing anything |

#### Stage 5, as built (model B, tested in-game)

Protocol 136. Committed on `feat/world-connect-spawn` as `fix(items)` (the creation wait) and
`feat(join)` (stage 5, with the mirror fixes: the two share files hunk by hunk).
The diff was checked with `check-cpp` and the Lua parse, then reviewed twice: netproto (`git diff`
symmetry, kind byte on every sender) and an adversarial opus pass
(`side-session-notes/…/stage5-check/modelB/K_diff_review.md`). Built and deployed with
`build_gamma.ps1 -SkipFlatten`.

**Deviations from the block above, all from the reviews:**
- **The slot check also waits on a spawn antifreeze still holds** (`Level().PostponedSpawn(id)`).
  Otherwise the stale postponed packet spawns after ours.
- **Past the 5 s deadline the online goes ahead, logged, instead of dropping the entry.** Dropping
  would lose an avatar for the session, and the old two-frame check could never drop.
- **The online-edge seed is observe-only only for mirrors the rows built.** A mirror the peer had to
  hand-build (its row failed to register) still takes the seed, or it would stay empty. The check
  logs `[rows] seed check npc=… matched=N missing=M extra=K` with the first ids.
- **Identity is the section plus the story id**, never the name: mods rename NPCs. A record
  registered without a clashing story id still matches its rows.
- **`NPC_DIED` for a queued, offline mirror also moves the queued entry**, so the online that
  follows does not teleport the corpse back to where it was alive.
- **Size guard:** an entry over 480 KB is logged and not sent, on the edge and in the bulk. The bulk
  flushes before an entry would push a message past that.
- **`CSE_ALifeCreaturePhantom` stays off the rows**, as it had no mirror before.

**Not done, accepted:**
- **A row whose id is still releasing is not kept for a retry.** The NPC mirrors through the
  create path, and the seed fills its inventory.
- **The edge row is written inside the a-life `add_online`.** A script that changes a fresh squad
  member's name or rank in the same call is missed. The old record went out frames later. Watch for
  it in the seed check.
- **Children of items are released and re-registered on every refresh.** That is rare and harmless.

**Log lines that prove it.**
- Host:
  - `[xrRazom][rows] creature online: id=… sec=…, N B`, one per a-life online;
  - `EmitJoinSync: N entities → peer … (M creatures as rows, B B)` at `CLIENT_READY`.
- Peer:
  - `[xrRazom][rows] creature created: id=… alive|dead, N children (K dropped)`, on first sight;
  - `[xrRazom][rows] creature refreshed: id=… children kept=… registered=… released=… dropped=…`,
    on a re-online;
  - `[xrRazom][rows] seed check npc=…: matched=… missing=0 extra=0`;
  - `[xrRazom][Client] mirror online waiting: …`, the destroy window caught. A later
    `stopped waiting` means the deadline hit.
- No `MirrorSpawn failed`, no `not registered`, no `unreadable`.

**How to test edges you cannot see.** The A-Life bubble is the union of both players' bubbles, and
`al_switch_distance` is compiled out of release builds. So an NPC goes offline only when **both**
players are far from it. Walk together well away from a populated spot, for example several hundred
metres from the Cordon rookie village, then come back. Faster: both players use `xrr_goto <id>` (it
stands the actor 2 m from an object) to jump to a far object, wait a few seconds, and jump back to an
NPC. The proof is the peer's `creature refreshed` lines, not what you see. A flicker at the bubble edge cannot be provoked on purpose; any
`mirror online waiting` line in a long session is that window handled.

**In-game, session A (2026-10-19, GAMMA Jupiter, logs `D:\Playground\xrr-logs\2026-10-19-stage5-A`).**
The run covered a join, teleports back and forth to force edges, a cross-level transition and a save
load (DETACH).
- **Every row the host sent arrived.**
  - The host sent 308 creatures in three `CLIENT_READY` bulks (125, 49 and 134; up to 549 KB in
    chunks of at most 192 KB) plus 175 online edges.
  - The peer logged 406 `creature created` and 77 `creature refreshed`: 483, the same total.
  - None was dropped, unreadable, waiting or over the cap.
  - Every refresh read `registered=0 released=0`, including the trader Ashot's 841 items.
- **The seed check found a defect.**
  - Most mismatches were the NPC's bolt, which a row never carries (fixed in the check).
  - Ammo arrived a millisecond after its check, which is ordering, not a loss.
  - Two stalker traders' restock (105 and 846 new items) and some night torches never arrived.
  - The cause: the host suppresses a creation fact while a seed is pending for its NPC
    (`apply_pending_creation`, census `carried_by_snapshot=1049`). With the seed observe-only, those
    items reached no peer.
  - **Fixed:** a creature that rides rows always gets its creation facts. Not yet built.
- **Seen, not a regression:**
  - `PLAYER_STATE: no avatar` while the join bulk applies: 299 lines, against about 105 per run in
    stage 4. The bulk is heavier now.
  - The usual host lease-reserve conflicts at alife load.

**In-game, session B (2026-10-19, GAMMA Jupiter, logs `D:\Playground\xrr-logs\2026-10-19-stage5-B`).**
Built with session A's fixes. The run covered a join, teleports, and a sleep that moved game time
4,020 s.
- **The seed check passed: 317 of 317 read `missing=0 extra=0`.** The traders' restock and the
  torches now arrive as creation facts.
- **Rows:**
  - The host sent 128 creatures in the bulk and 417 online edges: 545 rows.
  - The peer created 198 and refreshed 340, every refresh `registered=0 released=0`.
  - Nothing waited on the destroy check. No row was unreadable, failed to register or went over
    the cap.
- **7 rows were dropped "on another level". A defect, now fixed.**
  - Sim squad members (`sim_default_csky_2`, `_renegade_4`, `_military_1`) came online on the host
    while their game vertex was still on another level.
  - The squad moves its members' vertex while they are offline, and `synchronize_location` keeps a
    stale vertex as long as the position stays inside its level node.
  - One NPC missed three of its five onlines on the peer this way.
  - **Fix:** the row writer gives a root with a foreign vertex the one the cross table derives from
    its level node, swapping it on the host entity only around the write. Not yet built.
- **Seen, not stage 5:** 57 × `pending item props EXPIRED`, all after the sleep and the teleports,
  almost all on ground artefacts and items. The host brought them online far from the peer, so the
  peer's copies never came online. This is the open X10 issue, newly exercised by a sleep.
- **`PLAYER_STATE: no avatar`**, 280 lines during the join, as in session A.

**In-game, session C (2026-10-19, GAMMA Jupiter, logs `D:\Playground\xrr-logs\2026-10-19-stage5-C`).**
Built with session B's vertex fix. The run covered a join, teleports and two sleeps (+4,379 s and
+4,020 s).
- **Rows:** the host sent 129 creatures in the bulk and 245 online edges: 374 rows. The peer created
  173 and refreshed 201, every refresh `registered=0 released=0`.
- **Nothing dropped "on another level"** through both sleeps.
- **Seed check:** 190 of 190 clean. Across sessions B and C, 507 checks in all found nothing the rows
  or the creation facts did not carry. That is the evidence decision 2 asked for, so the seed can
  go.
- **Clean:** nothing waited on the destroy check, nothing went unregistered, no FATAL.
- **Known noise:** `PLAYER_STATE: no avatar` (245, during the join), and 16 × X10 `pending item
  props EXPIRED`.

**The online-edge seed is deleted** (its own change, after sessions B and C).
- **What goes:** the host no longer schedules an inventory snapshot when a stalker comes online.
  The peer's seed check and the host's dedupe exemption go with it.
- **What stays:** static traders keep their online seed, and trader stock still comes on request.
- **Cost:** a mirror whose row could not be registered (the create path) has no seed to fill it.
  Its next online refills it from the rows. None occurred in three sessions.
- **In-game, session D** (logs `D:\Playground\xrr-logs\2026-10-19-stage5-D`). The run covered a
  join, teleports, two transitions and a return.
  - **Rows:** the host sent 422 creatures in three bulks plus 253 online edges, 675 rows. The peer
    created 481 and refreshed 194, every refresh `registered=0 released=0`.
  - **No seed** was sent, and the creation census reads `carried_by_snapshot=0`.
  - **Nothing failed:** no waits, no drops, no FATAL.
  - **The user saw nothing abnormal.**

#### Stage 5, model A: checked against the code and set aside (2026-10-19)

Superseded by model B above. It is kept for the findings model B carries over.

Four read-only investigations checked this stage against the tree at 49c6562cd (notes:
`side-session-notes/…/stage5-check/A_host_cut_wire.md`, `B_peer_adoption.md`, `C_gates_lua.md`,
`D_retirements.md`). An adversarial review (`E_adversarial_review.md`) then checked this block
against the code, and its findings are folded in.

**Corrections to the text above.**
- **The apply path it names is gone.** Stage 3 deleted the seed's join walk. What remains,
  `apply_delta` (`xr/sync/xrr_world_seed.cpp:236-321`), handles one row and calls `add_online` on
  what it registers. That is the shape to copy (probe, `PerformIDgen`, `register_object(…, true)`),
  minus the `add_online`.
- **The world step** is `CLevel::xrr_net_start_world` (`Level_start.cpp:153-168`):
  `xrr_inject_peer_gear` (clock, ids, gear; `xr/net/xrr_net_level_change.cpp:412-444`), then
  `SLS_Default`, the first switch pass. Creature rows register in their own bridge call between the
  two (`Level_start.cpp:160-162`). They cannot ride the end of `xrr_inject_peer_gear`, which returns
  early without pending restore data (`:441-443`), and a skipped apply would leave every NPC on the
  level an empty mirror. The call runs as a loading event before the frame, so the mtALife thread is
  not running (`xrEngine/device.cpp:374-383, 508`). On every boot type that is:
  - before the first switch pass;
  - before `CLIENT_READY`;
  - before any `ALIFE_ONLINE_BULK` or `ALIFE_ENTITY_ONLINE` can dispatch (both jf=0, held until the
    world is live).
- **The cross-level cut site misses every companion.**
  - `on_host_level_change` sends at `xr/net/xrr_net_level_change.cpp:592`, from
    `alife_update_manager.cpp:195`.
  - Companion squads are teleported later, in `ClientSave` at `:226`: `actor_on_save` →
    `on_level_changing` → `axr_companions.TeleportSquad`.
  - The plan's reason against a later cut is false. Every `LOAD_LEVEL` arms the bundle wait
    (`xr/net/xrr_rpc_join.cpp:570`), and the await step waits for `WORLD_CREATE`. It passes at once
    today only because `WORLD_CREATE` rides right behind `LOAD_LEVEL`.
  - The cut can move after the host's autosave (the DETACH shape), but stage 5 does not need it:
    the world-routed inventory seed (below) gives companions today's create-path mirrors with
    their inventories. See decision 1.
- **Two more cut sites:**
  - the returning peer (`xrr_net_server.script:41` → `xr/net/xrr_net_script.cpp:654`), which
    already cuts;
  - the `CLIENT_READY` redirect (`xr/net/xrr_rpc_join.cpp:1003`), which needs a creatures-only cut.
- **The stage-4 refresh must skip creature roots.** `CEntityAlive::net_SaveRelevant` is always TRUE
  (`entity_alive.cpp:620-623`). Without the skip, the cut would run Lua `motivator_binder:save` for
  every online NPC, which is what stage 4 rejected `ClientSave` for, and buys nothing under marshal.
  - The items inside an online NPC keep the refresh.
  - A row corpse therefore carries no ragdoll pose; `CORPSE_POSE` stays the pose channel.
- **`m_group_id` is not serialized** (constructor `xrServerEntities/xrServer_Objects_ALife_Monsters.cpp:1220`,
  never in STATE or UPDATE), and every dereference checks for `0xffff`. Members arrive squadless
  with nothing to blank.
- **`ini_string` is the wrong target.**
  - Squad NPCs carry `[logic] active = nil`, so `register_npc` fires from `on_register` only for
    all.spawn creatures with custom logic.
  - Blanking it would drop `[story_object]`, the host story id that task targets resolve through.
  - The real driver is `m_smart_terrain_id`, which is in the row. Peer `register_npc` re-sets it
    (`smart_terrain.script:373`) and does not check `disabled`. On release, `unregister_npc` runs
    `xr_logic.initialize_obj` on the mirror.
  - Keep `ini_string`, clear `m_smart_terrain_id` at adopt, and stub `se_smart_terrain:register_npc`
    on the peer.
- **The brain freeze guards against drift, not a crash.**
  - Squadless rows stay scheduled (vanilla takes members off the schedule only in
    `register_member`), so `CALifeMonsterBrain::update` → `process_task` runs for every row with a
    smart id (`xrServerEntities/alife_monster_brain.cpp:110-116, 156-178`).
  - The engine's `task()` returns null, but the repo-root companion gamedata overrides it
    (`gamedata/scripts/aaaa_script_fixes_mp.script:742-744`), and every smart is a row. So the row
    paths offline toward its smart: drift on the peer, with no null dereference.
  - The gate runs on the mtALife worker thread, and `xrr_is_peer_session()` turns false when the
    peer disconnects while the world still ticks. In that window only `m_smart_terrain_id == 0xffff`
    keeps the brain idle, so the adopt-time clear and the peer `register_npc` stub are not optional.
- **The release freeze is not crash-critical**, contrary to the plan text.
  - `stay_after_death_time_interval` is 65,535 hours (`creatures/monsters.ltx:30`; no GAMMA
    override), so `redundant()` stays false for game-years.
  - It stays in the stage as a cheap, non-negotiable guard: a peer-side `release` bypasses host
    authority, and a mod or MCM could shorten the interval.
- **Task shadows are not a story-id CTD.**
  - Shadows are section-spawned, so they never hold an engine `m_story_id`.
  - Their Lua `story_objects` claim is already dropped (`xrr_net_client.script:457-459`).
  - Same-level shadows retire by themselves once a target resolves to the adopted row
    (`release_superseded_shadow`, the post-join sweep).
  - The only engine collision is row against row, from a host running `duplicate_story_id_crash 0`.
    Reuse the build's probe (`xr/sync/xrr_world_rows.cpp:848-854`).
- **Specific characters are benign.** A row's profile comes from STATE, and `specific_character()`
  returns before the registry (`xrServer_Objects_ALife_Monsters.cpp:333-336`). Nothing is re-rolled
  and nothing asserts.
- **`move_to_dead` needs a mirror already** (`xr/mirror/xrr_mirror_registry.cpp:200-203`). A dead row
  goes straight into the corpse set.
- **Adoption must precede `register_object`.** On a live a-life, `on_register` runs inside the call:
  C++, Lua, and both register callbacks. Until the id is in the mirror set, `host_owns` is false for
  it, so a mod sweep could release it. Membership is a plain set insert and needs no registered CSE.
- **Traders are only stalker-class.** `CSE_ALifeTrader` (Sidorovich, the Forester) is not a creature
  and has ridden the stage-2 rows since stage 2.
- **Crows and psy-dog phantoms are creatures too.** Crows fit adoption. Phantoms pass `can_save()`
  (`m_flags.one()`, nothing clears it) and carry the host dog's id in `m_spec_object_id`
  (`xrServer_Objects_ALife_Monsters.cpp:1997-2004`). A phantom row would bind to the dog mirror
  (`ai/monsters/pseudodog/psy_dog.cpp:217-225, 360-380`), which today's mirrors never do. The
  creature pass excludes them (`m_spec_object_id != 0xffff`); they live seconds and keep the create
  path.
- **The binders override the online teleport.** STATE carries the host's vertex bookmark into
  `db.offline_objects[id]` (`V:se_stalker.script:41-69`, `V:se_monster.script:35-52`). At mirror
  net_spawn, `xr_motivator.script:163-173` and GAMMA's `bind_monster.script:336-346` move the NPC to
  that vertex after `reonline_mirror`'s teleport, and `active_section` reaches
  `xr_logic.determine_section_to_activate`. On GAMMA the peer's load lasts long enough for that to be
  metres off. Today's re-onlines already have this (`net_destroy` writes the bookmark); rows extend
  it to first onlines.
- **Keeping `ini_string` changes logic for all.spawn story NPCs.** Today's mirrors carry the section
  default; rows carry the host's custom data. `xr_logic.initialize_obj` then sets up the NPC's real
  `[logic]`, and a mirror's death runs its binder death callback, so story `[death]` effects run on
  the peer too. Item spawns are already NOP'd there (`xrr_patch_client.script:304-305`).
- **Retirement is about 50 lines, not ~1,300.**
  - Two things go:
    - `send_join_inventories` (`xr/player/xrr_peer_proxy.cpp:282-315`, its call at `:373`, and
      `has_any_inventory_item` at `:84-90`);
    - `hold_first_onlines` (`xr/mirror/xrr_mirror_spawn.cpp:240-251`).
  - **`XrrNpcInventoryQueue` stays.** It carries the runtime online-edge seed, trader stock and the
    weapon-arm query.
  - **The corpse `Die()` in the setup drain stays.** Create-path corpses, `queued_spawn_died` and
    `mark_pending_setup_dead` all use it, and row corpses never reach it.
  - **`ALIFE_ONLINE_BULK` stays.** It is the only "online now" carrier for the cut → `CLIENT_READY`
    window. For a row NPC only its online half is read; its section is the identity check.
  - The ~1,300 counted stage-6 and stage-7 work and code that never retires.
- **A world-gate move the plan omits.** The Npc `CONTAINER_SNAPSHOT` broadcast is Ready-only
  (`xr/sync/xrr_container_sync.cpp:1202-1208`). It must reach world-subscribed peers before
  `send_join_inventories` goes. The Corpse kind gains nothing: a snapshot for a pinned offline corpse
  returns at "not found" (`:534-542`), and loot moves already go World as `ITEM_MOVE`.
  - Otherwise an NPC that came online after the cut has no row and gets an empty create-path
    mirror.
  - Such NPCs include sim arrivals, runtime spawns and companions when the cut predates their
    teleport.
- **`NPC_DIED` is Ready-only**, so a death between the cut and `CLIENT_READY` reaches the joiner
  only as the bulk's `alive=0`. That goes through the setup `Die()`, with the victim as its own
  killer, and only lazily for a creature offline at `CLIENT_READY`.
- **The record's yaw is never applied on a re-online.** `reonline_mirror` ignores it; only
  `create_mirror_cse` writes it. An adopted row would first come online facing its cut-time angle.
- **Present is a section-only identity test** (`holds_entity`, `xr/mirror/xrr_mirror_spawn.cpp:334-349`).
  A host release with no level loaded is never sent (`xr/sync/xrr_alife_send.cpp:512`). If the host
  then remints that id to a same-section NPC, the record would online the stale row with the wrong
  name and profile.
- **A dropped creature row stays empty at a join.** Its online-edge seed went out before the peer
  subscribed, and nothing re-sends it. Two drop reasons are avoidable:
  - a story duplicate, which the host itself can hold;
  - an id taken by a stale peer-saved host item (the stage-4 known gap), on a cross-level boot.
- **Stale anchors:**

  | Plan cite | Now |
  |---|---|
  | `reonline_mirror` `:532-579` | `xr/mirror/xrr_mirror_spawn.cpp:523-570` |
  | corpse-on-join `Die()` `:699-711` | `:689-703` |
  | `claim_host_id` Present `:353-422` | `:352-413`, Present `:367-370` |
  | non-creature release return `xr/sync/xrr_alife_send.cpp:833-837` | `:517-522` |
  | cross-level `WORLD_CREATE` `:552` | `xr/net/xrr_net_level_change.cpp:592` |

**Mechanism.**
1. **The stream** gets two sections:
   `[world rows][world se][creature rows][creature se]`.
   - Cross-level and redirect cuts send empty world sections (`u32 0` each).
   - The creature section opens with its level id. The apply skips it, loudly, when it is not the
     level being loaded: a redirected peer "handled as-is" on another level
     (`xr/net/xrr_rpc_join.cpp:1010-1013`), or a refused `lua_change_level`.
   - One `BEGIN`/`END`, one compression and one overflow check.
   - `take_boot_cut`, the held-`LOAD_LEVEL` deferral, `peer_reset` and `XrrWorldRowsBatch` keep
     their semantics. Every batch goes to one level; the reuse test adds the cut's mode and level.
   - A busy level is ~2,400 rows, 0.46–0.61 MB raw, ~60–100 KB `rtc`.
2. **Host creature pass**, for level `L` passed in by the caller (never from the actor's CSE):
   - **Roots:** `cast_creature_abstract()`, not `CSE_ALifeCreatureActor` (the host actor and every
     avatar), not a psy-dog phantom, `can_save()`, `!redundant()`, and `level_of(se) == L`.
   - **Root write:** no refresh, `client_data` stripped (copy, clear, write, restore).
   - **Children:** they keep the item refresh. Skip an actor-class child.
   - **se sidecar:** the children's blobs only. A root's `m_data.se_object` is not shipped (decision 4).
3. **Peer assembler.** `walk_stream` also finds the creature offset. `peer_end` keeps the creature
   part in `PeerRows` for the world step; the build swaps out only the world part.
   - `peer_begin` drops the fixture queues only when a build is expected. On a cross-level boot
     those queues belong to the world the peer keeps.
   - A broken cut on a non-building boot is only logged. The boot then has no creature rows, and
     every NPC mirrors through today's create path.
4. **Peer apply, at the world step** (its own bridge call). One pass in stream order (parent first):
   1. `get_object`.
   2. Probes, each with a fixed outcome:
      - parent kept, else drop;
      - story id free, else register with `m_story_id` cleared (the host can hold duplicates);
      - id free with no occupant, else release a non-own squatter (`xrr_release_squatter`, as
        `claim_host_id` does) and register. Only the peer's own actor or items drop the row.
   3. For a creature root, `adopt_row`.
   4. `PerformIDgen`, then `register_object(obj, true)`.

   The children's se blobs follow, and their item m_data riders go to the deferred flush as in the
   build. A row that still drops is logged with its occupant. It costs an empty inventory until the
   NPC comes online on the host again, because its online-edge seed predates the subscription.
5. **`MirrorRegistry::adopt_row(se)`**, before `register_object`:
   - on the root: `flCanSave=FALSE` (children follow), `can_switch_online(false)` for alive and
     dead rows alike (a corpse comes online only on a host record), and `m_smart_terrain_id = 0xffff`;
   - membership: alive → `add(id)` (+ `m_never_onlined`), dead → the corpse set.

   The record path then finds the row Present and changes nothing: `enqueue_spawn` → `holds_entity`
   → `reonline_mirror` (teleport, `switch_online`, setup). For a non-avatar, `holds_entity` also
   compares the record's `char_name` with the row's, so a reminted same-section NPC reads as Stale.
6. **Engine gates** (bridge, `xrr_is_peer_session()`: a pointer, a bool and a handle compare, with no
   set lookup on the worker thread):
   - `CALifeMonsterBrain::update` returns on a peer session (`xrServerEntities/alife_monster_brain.cpp:156`,
     bridge include inside its `XRGAME_EXPORTS` block). That covers humans and monsters, and freezes
     task shadows, which are pinned and inert anyway.
   - `CSE_ALifeMonsterAbstract::redundant()` returns false on a peer session
     (`alife_monster_abstract.cpp:243`, new bridge include). The peer's save walk is unaffected,
     since every peer creature is unsaved; the host never takes the branch.
7. **Lua, peer only, in `xrr_patch_client`:**
   - `se_smart_terrain:register_npc` is a no-op. Mirrors and shadows are host-owned and need no job.
   - `xr_motivator`'s and `bind_monster`'s `net_spawn` clear the mirror's
     `db.offline_objects[id].level_vertex_id`, `.active_section` and `db.spawned_vertex_by_id[id]`
     before the original runs. That also fixes today's re-onlines.

**Verify before coding: results.**
- **The binders override the teleport: yes.** See the correction above; fixed in mechanism 7.
- **A late `WORLD_CREATE` on the ChangeLevel branch: tolerated.** `boot_in_flight` and the bundle
  wait are armed (`xr/net/xrr_rpc_join.cpp:570, 640`), the clock is forward-only, and the 120 s
  ceiling covers both saves. Only decision 1 needs this.
- **`TeleportSquad` moves a companion's `m_tGraphID` to the destination: yes**
  (`alife_update_manager.cpp:442-472`).
- **Psy-dog phantoms fail `can_save()`: no.** They are excluded by `m_spec_object_id`.

**Work order.** One commit, protocol 136:
1. Engine gates: the brain freeze and `redundant()`.
2. Host:
   - the creature pass and the stream sections, with the level stamp;
   - the `build_cut` mode and level, and the batch reuse test;
   - the redirect cut (creatures only).
3. Peer:
   - the assembler split and the gated fixture drop;
   - the world-step apply, as its own bridge call in `CLevel::xrr_net_start_world`;
   - `adopt_row`;
   - `reonline_mirror` applies the record's yaw;
   - `holds_entity` compares `char_name`, with a loud log on any Stale verdict for an adopted row.
4. Lua: mechanism 7.
5. Gates:
   - `ENTITY_RELEASED` and `NPC_DIED` through `send_rpc_world` (decision 3). `send_npc_died`'s
     per-peer self-killer loop tests `is_world_reachable` and sends with `send_rpc_world_to_conn`.
   - The Npc-kind `CONTAINER_SNAPSHOT` broadcast through `is_world_reachable`.
6. Deletions: `send_join_inventories` with its helper, and `hold_first_onlines`. Reword the comments
   they make stale.
7. Logs:
   - host, per cut: creature roots (alive / dead) and creature rows and bytes;
   - peer, per apply: adopted alive / dead, story ids cleared, squatters released, dropped by
     reason, and milliseconds.

**Known residuals** (not stage-5 work):
- **Creature-child m_data leaks into the peer's `.scoc`.** The peer's ChangeLevel save runs before
  teardown, and `before_save` does not prune (`V:alife_storage_manager.script:160-215`). This
  already happens for mirror items; rows widen it.
- **A frozen row is still scheduled.** Its Lua `se_*:update` runs before the C++ gate, for hundreds
  of rows on a busy level. Today's offline mirrors already do this. Measure it; the escape hatch is
  keeping adopted rows off the schedule.
- **Out of scope:**
  - `safespawn` pins online enemy mirrors (a world-init mute candidate);
  - the PDA ranking counts offline host rows;
  - a row NPC's ammo and condition stay at cut-time until a solicited snapshot.

**Decisions** (recommendations; open until the user answers):
1. **Keep the cross-level cut at `:592`.** Companions then mirror through the create path with the
   world-gated seed, as today. This changed after the review.
   - Moving the cut after the host's autosave would let companions ride the burst, but it adds a
     `LOAD_LEVEL` kind, a notify field that both flush sites must honour (the DETACH flush sends a
     full cut plus gear, and would duplicate the peer's gear), and a host-gated flush in a hook that
     also runs on peers and on every save.
   - It belongs to stage 6, where companions are squads anyway.
2. **Keep `ini_string`; clear `m_smart_terrain_id`; stub `register_npc` on the peer**, in place of
   "blank `ini_string`". Behaviour change: an all.spawn story NPC's mirror runs its real `[logic]`,
   and its `[death]` effects run on the peer too.
3. **`ENTITY_RELEASED` and `NPC_DIED` go World but stay out of `is_world_family`.** This is an
   explicit exception to stage 3's rule.
   - Creature rows are unsaved and per level.
   - The watermark drops only messages ahead of a `LOAD_LEVEL`, which the next burst already
     reflects.
   - Both messages carry only an id, so a survivor could tear down a creature the host reminted at
     that id.
4. **A creature root's `se_object` blob is not shipped**, which is parity with today's mirrors. Its
   `companion` var would run `axr_companions` logic on the peer mirror, and that belongs with the
   co-op companions design. Inventory blobs ship.
5. **Both freezes key on `xrr_is_peer_session()`**, not on the mirror set. The set lookup from the
   mtALife worker is a data race, and every creature a peer holds is host-owned anyway. The
   predicate flips on a disconnect, which is why the `m_smart_terrain_id` clear backs it.

**Tests.**

| Run | Expect |
|---|---|
| Join with stalkers, monsters and corpses on the level | `[rows] peer creatures: adopted N alive / M dead, 0 dropped`. No hand-built `MirrorSpawn` for row NPCs: the bulk's records find them Present. Inventories are present at online; corpses dead with no death callback in the peer log |
| A trader-class stalker, opened right after the join | Stock correct; the online-edge seed reconciles `kept=N spawned=0` |
| Host cross-level transition with companions | Companions mirror through the create path, with their inventories (world-gated seed) |
| A row NPC that moved while the peer loaded | First comes online at the host's position, not its cut-time vertex |
| A story NPC with a `[death]` scheme, killed by the host | Only the host's effects land; nothing duplicates on the peer |
| A psy dog's phantoms at join | No phantom row; phantoms mirror as today |
| Old-level creatures after a transition | Not in the peer's autosave |
| Peer standing near an NPC that is offline on the host | No brain update (no movement), no release |
| An NPC killed between the cut and `CLIENT_READY` | Dead on the joiner, with the host's killer (`NPC_DIED` world-gated) |
| An NPC released between the cut and `CLIENT_READY` | Gone on the joiner |
| An NPC that came online on the host after the cut (sim arrival) | Create-path mirror with its inventory (world-gated seed) |
| A story NPC on the join level (e.g. Sidorovich's level's story stalkers) | Lua `get_story_object` resolves to the row at the host id; no `[shadow] created` for a same-level task target |
| A runtime NPC spawned after the join | Mirrors through the create path, as today |
| DETACH | Creature rows from the loaded save; nothing hand-built |
| A row NPC first onlines | Faces the host's yaw, not its cut-time facing |
| Solo, host | Byte-identical; no creature section |

### Stage 6: squads from rows (direction step 2b)

- **What a squad row needs.**
  - It ships as a unit with **all** its member rows. `register_member` does
    `objects().object(id)` with no `no_assert` (`alife_online_offline_group.cpp:100-133`).
  - The live-register path calls `groups().on_after_game_load` per squad; the load does that only
    in its outer overload (`alife_storage_manager.cpp:238`).
- **Switching becomes squad-granular.**
  - `ENTITY_ONLINE` switches the squad.
  - The gate at `alife_online_offline_group.cpp:211` exempts adopted squads pinned by
    `can_switch_online`.
  - The host gains a squad release edge: none exists today (`xr/sync/xrr_alife_send.cpp:833`).
- **Retires** same-level squad beacons, `JOIN_SQUAD_REGISTRY` for the peer's level, and same-level
  task shadows.
- **Stays.** `SQUAD_REGISTRY` stays for off-level squads.
- **Open.** Whether the vanilla spot code can draw from row squads while the peer mutes
  `sim_squad_scripted` (`xrr_patch_client.script:425-475`). Investigate before planning this stage
  in detail.
- No test rows yet: this stage is sketch-level by intent.

#### Stage 6, checked against the code (2026-10-19)

**Superseded** by [xrr_squad_rows.md](../world/xrr_squad_rows.md): squads now ride host rows (scope A),
folding in this block's engine findings. The decision below not to build squad rows no longer
holds; the narrow fix stays in place for map spots and `SQUAD_REGISTRY`.

**Status:** decided 2026-10-19: **narrow fix** (decision 1). Full squad rows are not
planned: without every NPC and squad as real records on the peer, they buy little. They do not
depend on the MirrorRegistry removal, in either direction. This block supersedes the sketch above.
Three read-only
investigations checked it against 1534a7871 (`side-session-notes/…/stage6-check/`:
`A_squad_inventory.md`, `B_squad_engine.md`, `C_squad_lua.md`). An adversarial review
(`D_adversarial_review.md`) followed. It changed the recommendation in decision 1, and its findings
are folded in below.

**What the stage can and cannot buy.**
- **The gain: a real squad object on the peer for every squad the host has online.**
  - `get_object_squad(npc)` and `se.group_id` then work on mirrors, as on the host.
  - **One feature is broken by their absence today:** handing in a simulation task to a squad
    member. The peer compares the mirror's `group_id` (always 65535) with the task's squad giver
    (`xrr_patch_quests.script:1061-1068`).
  - The `drx_sl` giver key, the PDA leader badge and the guarded mod dialogs degrade silently in the
    same way.
- **It retires almost nothing:**
  - **Squads the host never had online:** `register_member` dereferences every member id
    (`alife_online_offline_group.cpp:103-149`), and under model B their members have no record on
    the peer. Their map spots, beacons, `SQUAD_REGISTRY` and task shadows all stay.
  - **Map spots of online squads:** vanilla `show()` runs only from `refresh()` inside `update()`.
    The peer stubs `update()` for offline squads, and an online squad is ticked by its commander's
    binder (`xr_motivator.script:476-479`), which never ticks on a mirror. The squad's own record
    position would also be frozen. `XrrSquadSync` already anchors these spots on the commander's
    mirror, so the C++ render stays.
  - **Task targets of online squads:** these already resolve to the commander's mirror
    (`xrr_net_client.script:334`).
- **So stage 6 is a correctness stage, not a retirement stage.** See decision 1 for whether it is
  worth it now.

**Corrections to the sketch.**
- **"`ENTITY_ONLINE` switches the squad" is wrong.** A squad never goes through `add_online`; its
  `switch_online` onlines each member (`:285-300`), so the stage-5 hook already fires once per
  member. The peer squad must never switch.
- **"The `:211` gate exempts adopted squads" is wrong.** The block stays, and a row squad must not
  enter the mirror set, which would exempt it.
- **"`groups().on_after_game_load` per squad" cannot run on the peer.** It calls `register_member`,
  and that switches:
  - a member offline in an online squad is onlined directly (`:116`);
  - a member online in an offline squad onlines the whole squad (`:130`).

  Either bypasses the drain, the destroy check and the per-tick cap.
- **"A squad row ships with all its member rows" is unnecessary.** The member list is in the
  squad's own STATE (`SE:xrServer_Objects_ALife_Monsters.cpp:2264-2292`), and stream order already
  delivers the members first.
- **The squad release edge** is still missing, now at `xr/sync/xrr_alife_send.cpp:551-556`.

**Findings that shape it.**
1. **A squad CSE with a null member pointer crashes when destroyed.** `STATE_Read` inserts every
   member with a null pointer, and the destructor unregisters each without a null check (`:2246-2253`).
   This covers a parsed-then-dropped row, and a release before the members bind.
   `associative_vector::insert` overwrites, so an in-place read of a bound squad nulls every listed
   member again.
2. **A member's release unregisters it from its squad by itself.**
   `unregister_object` → `on_unregister` → `unregister_member` (`alife_simulator_base2.cpp:60`,
   `alife_monster_abstract.cpp:44-51`). So no pointer dangles. (Investigation C's R1 is wrong on
   this.)
3. **Dead mirrors stay members on the peer.** `NPC_DIED` calls `Die()` directly
   (`xr/net/xrr_rpc_alife.cpp:228-237`), and no `GE_DIE` reaches `on_death` → `remove_npc`. The
   host's membership edge must refresh the squad.
4. **Real squads switch on Lua that today is dead code on the peer:**
   - `_G.alife_release` sends a squad member to `squad:remove_npc(id, true)` before its host-owned
     check (`xrr_core.script:163-172`). A mod sweep refused today would unregister members locally
     and run the squad's `death_condlist`.
   - Conditions false on the peer today turn true: `squad_exist`, `get_story_squad`. That can run
     host logic such as `teleport_squad_lvid`, `utils_slht` and `txr_paid_companions`.
   - `set_squad_position` / `set_squad_relation` would move or re-relate host creatures locally.
   - `SIMBOARD.squads` fills, so its mod loops (`game_setup`, `squads_filler`) reach the
     `remove_squad` / `add_squad_member` stubs, which already catch them.
5. **The squad's Lua STATE** carries `smart_id`, `current_target_id`, the respawn point and the
   scripted target. It ends in `assign_squad_to_smart`, which the peer stubs, so the host's
   `smart_id` survives.

**Mechanism** (investigation B's design).
- **Host, online edge.**
  - In `xrr_on_alife_npc_online`, after a member's own entry: if its squad is online and every
    member is online, send a squad entry.
  - **Membership seam:** a new bridge `xrr_on_alife_squad_members_changed(squad_id)` at both exits
    of `register_member` (before `:140`, after `:148`) and at the end of `unregister_member`. It
    re-sends the entry while the squad is online and still in `groups()`. That covers joins,
    companion recruits, deaths and releases.
  - **The `CLIENT_READY` bulk** gets a second pass, after the creatures, for every online squad.
- **Wire.** A new kind value `XRR_ONLINE_SQUAD = 2` on `ALIFE_ENTITY_ONLINE` / `ALIFE_ONLINE_BULK`:
  one row entry, no tail. It is applied at dispatch and never queued. **Protocol 137.**
- **Release.** `STATIC_RELEASED` gains squads: one host condition in `xrr_on_alife_entity_release`.
  The peer handler releases by id and section, unchanged.
- **Peer, create:**
  1. claim the id through a helper lifted out of `register_row`;
  2. read the row;
  3. `register_object`;
  4. a new peer-only `CSE_ALifeOnlineOfflineGroup::xrr_bind_members()`: set each listed member's
     pointer and `m_group_id` if a registered, alive creature holds the id, and erase the rest. No
     switching and no registry calls;
  5. pins: `flCanSave = FALSE`, `flUsedAI_Locations = FALSE`, both switch flags false, the vertex
     restored from the row, the story id under stage 5's clash rule;
  6. host ownership through `s_row_owned`, so the peer's own Lua release is refused.
- **Peer, refresh:** read in place, restore the story id, bind, re-pin. A member the row no longer
  lists is unbound. A dead creature row unbinds itself.
- **The squad stays out of the graph and level registries** (only `register_member` puts it there).
  So switching, `redundant()` auto-release and the switch pass never reach it.
- **Engine gates, through the bridge:**
  - the bind;
  - `unregister_member` skips its registry re-adds on a peer;
  - `CSE_ALifeOnlineOfflineGroup::update` returns on a peer (the brain dereferences a nil task);
  - the destructor skips null entries;
  - optionally, `redundant()` false on a peer.
- **Lua, peer only** (`xrr_patch_client`):
  - `_G.alife_release` checks host ownership before its squad branches;
  - `sim_squad_scripted` `remove_npc`, `set_squad_position` and `set_squad_relation` become no-ops
    on a peer. Membership changes only on the host's word, with no `death_condlist`;
  - drop the redundant `sim_available` stub.
- **Unchanged:** `XrrSquadSync` (spots, beacons, `SQUAD_REGISTRY`), task shadows and the companion
  roster.

**What the review adds, if the full mechanism is built** (`D_adversarial_review.md`):
- **Must-fix 1: the membership seam must not send synchronously.** A host same-level QuickLoad
  deletes the a-life while the level, the session and the Ready peers are still live. Its
  `on_unregister` pass then calls `unregister_member` on every member and sends every online squad
  to every peer. The same seam fires N times inside Lua loops. The seam only marks a squad dirty; the
  main-thread net tick flushes it; an a-life load clears the set.
- **Must-fix 2: the bind must keep `m_group_id` and `m_members` in step.** A record the bind erases
  that still holds `m_group_id` later reaches `unregister_member`, which dereferences `end()`
  (`alife_online_offline_group.cpp:156-159`). Erasing resets `m_group_id`, dead rows unbind through
  `unregister_member`, and the bind takes only mirrors and corpses.
- **Must-fix 3: the `_G.alife_release` reorder would forward squad releases to the host.** The
  host's `OnEntityDespawnRequest` refuses only creatures and avatars, then runs `remove_squad`
  (`xrr_net_server.script:157-164`). The peer refuses host-owned squads and creatures outright, and
  the host refuses squads too.
- **Should-fix:**
  - **One mandatory peer gate at the top of `switch_object` for squads.** `force_change_position`
    or `teleport_object` can put a squad into the level registry, and then `redundant()` releases it.
  - **`register_member` returns on a peer**, and a Lua wrap refuses `unregister_member` on
    host-owned squads (Useful Idiots' squad split, `smr_pop`).
  - **The squad check must not sit behind the hook's over-cap early return.**
  - **A member whose row failed or came late stays squadless.** Either keep a pending-bind table, or
    accept it as a residual.
  - **`xr_effects.kill_squad` / `heal_squad` / `make_actor_visible_to_squad`** go on the peer
    suppress list.
  - **Two residuals** go into this block: offline membership changes are never sent, and the
    squad's Lua fields go stale while it is online.
- **Verify-before-coding, answered:**
  - nothing reaches the squad's C++ `update()` on the peer: `squads_filler` and
    `create_squad_member` go through the Lua stub;
  - no stale squad-id spot appears;
  - the companion roster is unaffected apart from the `register_member` binding.

**Decisions** (recommendations; open until the user answers):
1. **Build real squads now, or narrow the stage? Recommended: narrow it now, build later.** This
   changed after the review.
   - **Against building now:**
     - It retires nothing, and adds a second representation of the same online squads next to
       `XrrSquadSync`.
     - Today a missing squad fails safely: a nil, a no-op. A real squad turns that into the peer
       mutating host-owned state or running host effects twice. That needs the five gates above on
       top of the mechanism.
     - One feature is confirmed broken.
     - CLAUDE.md's *simplicity first* and the rule "no band-aids for non-critical gaps; fix the
       critical part, defer the rest, documented" both point the same way.
   - **The narrow fix:**
     - The `SQUAD_REGISTRY` UPSERT also carries the squad's member ids. That is a payload change
       (protocol 137), with no new slot and no engine seam: the host's 2 s scan already diffs every
       squad.
     - The peer gains one lookup, `XrrSquadSync` member → host squad id, exposed to Lua.
     - `peer_get_first_finished_task` (`xrr_patch_quests.script:1061-1068`) and the `drx_sl` giver
       key compare through it.
   - **The user chose the narrow fix.** Full squads would be revisited only once a squad consumer
     fails in a way the lookup cannot answer. They would then need the review's findings on top of
     this block.
   - **The `drx_sl` giver key:** `dialogs.drx_sl_dont_has_npc_task` hides the job-offer dialogs
     (`dialogs.xml:625-637`) while `drx_sl_task_giver_<squad id>` is above 0.
     - That actor pstor variable does reach the peer (`drx_sl_*` is essential,
       `xrr_pstor_essentials.cpp:83`).
     - But the peer keys it by the NPC's own id, so it always offers another job.
2. **Squads the host never had online stay hand-rolled** (beacons, `SQUAD_REGISTRY`, shadows). Under
   model B their members do not exist on the peer, so they cannot be rows.
3. **The squad entry rides after its last member,** with no member rows of its own.
4. **The release reuses `STATIC_RELEASED`.** Its meaning widens to "a host non-creature released,
   by id and section".
5. **The `death_condlist` never runs on the peer.** The host's runs, and its effects replicate.

**Verify before coding.**
- `xr_motivator`'s `self.squad:update()` for an online squad: it would reach the C++ update on a
  mirror commander if the binder ever ticked. The binder tick is cut at `GameObject.cpp:1126`;
  confirm nothing else calls `squad:update()` on the peer.
- `CMapLocation` spots that mods anchor on a squad id (Milspec, warfare `show()`): with a real squad
  object at a frozen position, check whether a spot now appears at that stale position. Today the
  object does not exist, so no spot is drawn.
- The companion roster (`xrr_patch_companions`) with `get_object_squad` now non-nil on a companion
  mirror: the `tasks_guide` patches become redundant; nothing should break.

**Tests.**

| Run | Expect |
|---|---|
| Join near a stalker squad | Peer log: one `squad created … N members bound` per online squad; the members' `group_id` matches the host |
| Hand in a simulation task to a squad member on the peer | It completes, as on the host |
| A squad member dies on the host | Peer: the squad is refreshed without it; no `death_condlist` effect on the peer |
| A squad goes offline and online again | Refreshed in place, its members re-bound |
| A squad is released on the host (last member released) | `STATIC_RELEASED` releases it on the peer |
| A companion recruited, then dismissed | Membership follows the host; companion orders still work |
| A mod release sweep on the peer over squad members | Refused, as today; no local `remove_npc` |
| An off-level or never-online squad | As today: beacon and spot from `SQUAD_REGISTRY` |
| Solo, host with no peers | Byte-identical |

The table above is for the full mechanism, which was not built.

#### Stage 6, narrow fix: as built and tested (2026-10-20, sessions A–D)

- **Host** (`xr/sync/xrr_squad_sync.cpp`):
  - `classify_squad` hashes each squad's member ids (crc32, in sorted `squad_members()` order).
    A hash change counts as an identity change, so it sends an UPSERT and bumps `upsert_tick`, and
    the catch-up re-sends it.
  - `HostSquad` keeps the list: `read_members` runs only on a new squad or a hash change, so a pass
    allocates nothing per squad.
  - MOVE is written straight from `HostSquad`.
- **Wire:** an UPSERT ends with `u8 n` + n × `u16` member srv ids, capped at 255. That covers
  `SQUAD_REGISTRY`, `JOIN_SQUAD_REGISTRY` and the catch-up. **Protocol 137.**
- **Peer:** a `s_member_to_squad` index is kept up in `apply_upsert` / `apply_remove` / `clear`.
  Unlinking checks that the entry still points at the same squad, so a member moving between
  squads is safe in any order.
- **Lua accessors:** `XrrAlife():SquadOfMember(id)` (65535 = untracked) and
  `XrrAlife():IsTrackedSquad(id)`.
- **What the in-game tests showed:** squad givers are rarer than investigations A and D assumed.
  Details are in `G_squad_giver_cases.md` and the logs in `xrr-logs/2026-10-19-stage6-{A,B}`.
  - The normal job dialog gives with the **NPC's** id (`dialogs.npc_give_task`,
    `dialogs.script:680`, wired at `dialog_manager.script:290`). That holds on the host, and on the
    relay for a peer.
  - Only the three DRX dialogs give with a squad id.
  - 24 of the 25 honchos and mechanics are in squads, but only Lukash, Tukarev and the KBO squads
    have more than one member.
- **Lua consumers, all peer-only:**
  - `peer_get_first_finished_task` keeps vanilla's squad-mate match through
    `SquadOfMember(npc)`. No current give path reaches it.
  - `dialogs.drx_sl_dont_has_npc_task` (`xrr_patch_quest_drx.script` 0c):
    - For a squad member, it looks for an open task whose giver is the squad. Only DRX gives name a
      squad, so this equals the host's `drx_sl_task_giver_<squad>` counter, read live; the counter
      itself reaches the peer only in join and level-change pstor snapshots
      (`xrr_join_sync.cpp:107`).
    - A squadless NPC takes vanilla's own path. The first version also counted NPC-given jobs, so
      the peer could not take a second normal job from the same stalker while the host could.
      That was fixed before the first commit.
  - `xr_conditions.task_giver_alive` counts a squad the registry still tracks as alive. Before
    this, a squad-given simulation task's `{!task_giver_alive} fail` (`tm_dynamic.ltx` and the
    per-level `tm_*.ltx`) latched `last_check_task` on the peer, and its functors ran every frame.
- **Two task fixes folded in, both found while testing this stage:**
  - **Peer markers follow the host** (`xrr_patch_task_guards.script`). A host task with no target
    used to fall back to its giver on the peer, which marked a fetch job's giver at once while the
    host showed nothing. The host sends its own `current_target` with every update, so "none" now
    means none on the peer too. The no-flicker fallback stays, but only while a sent target fails to
    resolve.
  - **A giver change is broadcast** (`xrr_patch_quests.script` `check_task`). When a sim-task giver
    dies, `axr_task_manager` hands the task to his squad commander outside `check_task`. Before this,
    the peer kept the dead giver until the next stage or target change, and its hand-in to the new
    giver failed.
- **Reviews:**
  - netproto (`E_netproto_narrow.md`): symmetric, nits only.
  - adversarial (`F_adversarial_narrow.md`):
    - M1, the stale counter: fixed by deriving from `task_info`;
    - S1, `task_giver_alive`: fixed;
    - S2, the MOVE copy: fixed;
    - nits: fixed, except the two residuals below.
- **Residuals:**
  - Squads `classify_squad` skips are never indexed: monster and zombied squads, and communities
    outside `FACTION_NAMES` (trader, army_npc, …). The only reach found is
    `degtyarev_taskforce_squad` in the Operation Afterglow storyline.
  - Members past 255 are dropped.

**Tests (narrow fix).** Online/offline edges are hard to see in-game; use the logs and
`xrr_goto`.

| Run | Expect |
|---|---|
| The host takes a fetch job | No marker on either machine until the items are found, then the giver on both |
| The peer takes a job from a stalker, then asks him for another | A second job is offered, as on the host |
| A job's giver is killed (stalker in a squad of 2 or more) before the hand-in | Host log: `check_task CHANGED … giver <dead>-><commander>`. The peer hands in to the commander |
| Ask one of Lukash's bodyguards for a job while Lukash's DRX task is open (peer) | No job offered, as on the host |
| Solo, and host with no peers | Unchanged: every edited Lua path is behind `XrrIsHost()` / `XrrIsHosted()` |

**Sessions A–C (2026-10-19/20, GAMMA):**
- A and B: normal jobs, peer-taken and host-taken, hand in on the peer. Both record the NPC as
  giver, which showed that the squad lookup is not on that path.
- C: Lukash's DRX task `drx_sl_mil_smart_terrain_7_7_freedom_leader_stalker_task_3`, giver 20408 =
  his squad; his own normal job has giver 20409. A squad member offers no job on the peer, the same
  as on the host. Before stage 6 the peer read the NPC-id key, so it offered one.
- D (logs in `xrr-logs/2026-10-20-stage6-D`):
  - Markers: no marker on either machine before the items are found. Confirmed by the user.
  - A second job from the same stalker is offered on the peer, as on the host.
  - Giver death: the host logs `check_task CHANGED id=simulation_task_23 … giver 10852->10167`. The
    peer receives `giver=10167` 12 ms later, and hands in to 10167.
  - The only script error, `a_faction_prices.script:16` (`faction_stocks` nil at game start, on
    both machines), is already in the stage-5 logs, so it predates this stage.

### Stage 7: runtime spawns as one row message (direction step 3)

`XRR_SEED_DELTA` is already exactly `Spawn_Write` + `UPDATE_Write` + se blob
(`xr/sync/xrr_world_seed.cpp:81-102, 254-279`). That is the template.

- **One creation message.** Every host entity *creation* (not online edge) sends its row through
  `send_rpc_world`. It replaces:
  - the creation case of `ITEM_SPAWN`;
  - `WORLD_OBJECT_SPAWN`;
  - `HELI_SPAWN`;
  - the spawn fields of `ALIFE_ENTITY_ONLINE`;
  - the stash-anchor materialization in `resolve_or_spawn_stash_anchor` (`xr/sync/xrr_pda_stash.cpp:~88-130`).
- **Fields a row does not carry** ride as a small tail:
  - the live shell pose;
  - the debris visual and split source / bone;
  - item `attached`, `fixed`, `remaining_uses` and the GL magazine;
  - the actor-relative parent encoding.
- **The online edge stops announcing existence.** That also fixes stage 2's DETACH burst.
- **Retires** the spawn halves of those messages and `create_mirror_cse` for NPCs. Avatars stay.
- **Wire:** protocol +1. Design this message in full, out loud, before minting it (CLAUDE.md,
  *Protocol changes for mod compat must generalize*).
- No test rows yet: this stage is sketch-level by intent.

#### Stage 7, checked against the code (2026-10-20)

**Status:** approved 2026-10-20 with decisions 1–4 as recommended; 7a is being built. This block
supersedes the sketch above. Three read-only investigations checked it against de1dfead6 (`side-session-notes/…/stage7-check/`:
`A_spawn_inventory.md`, `B_host_creation_seam.md`, `C_peer_apply.md`). An adversarial review
(`D_adversarial_review.md`) followed, and its fixes are folded in below. Each one made the plan
smaller.

**What the sketch got wrong.**
- **Today's messages fire at the host's *online* edge, not at creation.** `WORLD_OBJECT_SPAWN`, the
  free-standing `ITEM_SPAWN` and the seed delta all fire from the host's client `net_Spawn`
  (`GameObject.cpp:474` → `xr/sync/xrr_alife_send.cpp:346-349`); `HELI_SPAWN` from
  `CHelicopter::net_Spawn`. The only true creation message is `ITEM_SPAWN` case B, an item created
  into a holder.
- **Most of that traffic re-announces objects the peer already has.** Since stage 2 the peer holds
  the whole non-creature registry from the cut, and its own a-life onlines those objects by its own
  actor's distance.
  - Logs: `WORLD_OBJECT_SPAWN` sends 181 / 497 per host load.
  - `ITEM_SPAWN` bursts of 581 / 822 / 1170 follow teleports and joins.
  - The peer's free-standing link census: 288 calls, 288 linked, 0 created.
- **So what the peer really lacks is narrow:**
  - objects **created** after its cut;
  - **releases** of offline non-creatures. An offline release of a runtime item, bed or debris
    sends nothing today (`xrr_alife_send.cpp:551-556`), so the peer keeps a stale record.
- **The row already carries most of the sketch's "tail":** debris visual, `source_id` and
  `flSpawnCopy`, the GL magazine, scope, upgrades, heli animation and sound. A refreshed row's
  `client_data` also holds remaining uses, fire mode and GL mode. The real extras are `split_bone`,
  `attached`, and the live pose of moving debris.
- **Creatures are done.** Stage 5 already moved them to rows. Kind-0 records remain only for
  avatars, the host actor, crows and psy-dog phantoms, plus a fallback that ran 0 times.

**The model** (vanilla MP: the server's registry, mirrored).
- Non-creatures: the peer holds the host's registry.
  - The cut seeds it (stage 2).
  - **A creation row** adds to it, at creation, on any level.
  - **A release** removes it, online or offline.
  - The peer's own a-life brings these objects online and offline, as it already does for
    everything from the cut.
- Creatures stay model B (stage 5).
- An item created into a creature rides that creature's online rows. It is sent at creation only
  while the creature is online in a-life.
- Items in the host actor or an avatar keep today's path: `ITEM_SPAWN` with the actor-relative
  parent encoding, and the join player items.

**Mechanism.**
1. **Host, record point.** A bridge call in `CALifeSimulatorBase::register_object` when
   `add_object == true` (`alife_simulator_base2.cpp:23-28`).
   - It catches every new a-life entity exactly once: `spawn_item`, all three `create` overloads
     (including `Process_spawn`'s `OnCreate`) and spawn-id creates. Today's hooks miss the last.
   - Loads and the legacy group re-register pass `add_object = false`, so they never trip it.
   - **It records only `{id, section}`.** Every mint site finishes the entity after this point:
     `spawn_supplies` and `on_spawn`, `create_ammo`, Lua edits, `ID_Parent` blanked around
     `register_object`, and `Process_spawn`'s child link after `OnCreate`.
   - It runs on both the main thread and the game thread. The two never overlap, the same
     assumption as stage 5's online hook.
2. **Host, drain.** It runs on the main thread, in the host tick, before the tick's other
   broadcasters (the physics broadcast does not check pending creations today).
   - **One "what peers hold" rule, shared with the cut.** The drain applies exactly the cut's
     class filter: helis and debris until 7c, beds, unsaved objects. It also honours the
     suppression ledger, which keeps the host's echo of a peer's own drop or throw away from that
     peer.
   - It also skips:
     - an id released since it was recorded (keyed by id + section, because ids recycle);
     - creatures and squads;
     - items whose root is an offline creature;
     - items held by the host actor or an avatar.
   - It writes each remaining root with its subtree through `write_row_entry`, plus a small tail:
     `split_bone`, `attached`, `fixed`.
     - An online object is refreshed first (`refresh_for_row`, as the cut does), so state set after
       the mint (condition, ammo, a freeze) rides the row instead of an earlier fact the peer would
       drop.
   - It sends in byte-budgeted batches, like the online bulk (128 KB), and drains a bounded number
     of roots per tick. A trader restock or a box fill is hundreds of rows in one host frame.
   - **World boundaries:**
     - the cut site runs the drain first, so a joiner never receives one object twice;
     - a host cross-level transition does not clear the queue.
   - The online-edge writer erases the ids it wrote, so a creature created and onlined in one Lua
     call isn't sent twice.
3. **Wire** (decision 1). The creation entry is the stage-5 online entry without the creature tail:
   rows parent-first plus a tail.
4. **Host, release: one voice, roots only.** `STATIC_RELEASED` widens from "spawn-id and seed
   objects" (`xrr_alife_send.cpp:553`) to a non-creature release that no other message already
   reports. The peer handler already releases by id + section.
   - **Only the root of a release cascade is voiced;** the peer's own release takes its children
     with it.
     - Voicing every child would flood: one trader restock (Ashot, stage5-D) destroyed 1,678
       items in two short windows, about 2,900 extra messages.
     - A log budget keeps one burst from writing thousands of lines.
   - **An item that `ITEM_REMOVE` already reports keeps that voice.** That path also does the
     mirror bookkeeping (`forget_weapon_item`), which a second voice would skip.
   - `HELI_REMOVE` fires when a heli merely goes offline (`net_Destroy`). It becomes release-only
     in **7c**, together with helis on rows: done in 7a, it would leave a frozen heli on the peer.
   - Any peer queue holding unapplied rows drops its entry on every remove message.
5. **Peer apply.** A small row-apply in `sync/`, not in MirrorRegistry. It reuses stage 5's
   `register_row` probe (squatter, lease pool, `xrr_adopt_host_id`, story-id clash), lifted into a
   shared helper.

   It has two branches only:

   | Row | Peer |
   |---|---|
   | Parentless, or parent registered but offline, any level | Register the record; the peer's a-life onlines it with its parent or by distance. An off-level row is never onlined |
   | Parent online on the peer, or a split copy | Vanilla's path, as today's `ITEM_SPAWN` does: one packet spawn when `xrr_client_slots_clear` passes, outside precache (`xrr_split_at` first for a split copy). Otherwise park the row **unregistered** and retry |

   - **Never register under an online parent and online later.** In between, the parent lists a
     child the client doesn't know. If the parent goes offline or is destroyed then, a Release-live
     assert crashes (`xrServer_sls_clear.cpp:29-32`). Stage 5 refreshes only offline records for
     this reason (`xrr_mirror_spawn.cpp:752`).
   - **Parent absent:** drop the row and its subtree (model B loses nothing). For the host-actor and
     avatar sentinels, keep today's wait.
   - **Same id and section already present: a no-op with a log line, never a refresh.** That copy
     may be the peer's own newer prediction. A stale copy is prevented by the release voice
     (step 4), not by overwriting.
   - **Records keep the host's `flCanSave`.** Runtime copies are forced unsaveable today only
     because every host online edge re-announces them.
6. **Peer, the destroy-window gate** (stage 5's seam 2). The peer's a-life switch waits on
   `xrr_client_slots_clear`, gated to a peer session.
   - It sits in the switch manager, **after** the distance test. A refused online there must not
     reach the failed-pass path that clears `client_data` (`alife_switch_manager.cpp:201-202`).
   - It has stage 5's 5 s escape with a log line, so one object can never wait forever silently.
   - Today's explicit onlines (ground items, world objects, helis, seed deltas) don't pass through
     the switch, so the gate does not fix them. It is preparation for 7b, where the peer's own
     a-life onlines every runtime record.
7. **Retire:**
   - the online-edge announcements: `WORLD_OBJECT_SPAWN` (except debris before stage 7c),
     free-standing `ITEM_SPAWN` online, `HELI_SPAWN`. **Each goes together with its offline
     twin:** `ITEM_REMOVE` with cause OFFLINE, and the offline `WORLD_OBJECT_REMOVE`. Otherwise the
     peer still removes on the host's offline edge what it no longer gets back on the online one;
   - the seed delta with `s_host_seeded`, and `s_parentless_creations`.
     - `SE_MUTATE` reads `s_host_seeded` (`xrr_world_seed.cpp:470-474`), so it needs another
       "already sent" test first.
     - The seed's 120-frame lamp settle goes too: rerun stage 2's lamp test before deleting it;
   - the creation-facts 1800-frame wait (every logged "parent never came online" drop was an offline
     sim NPC's loadout, which the online rows cover);
   - `ITEM_SPAWN` case B for holders that are not actors.
   - **Stays:**
     - `ITEM_SPAWN` for actor- and avatar-held items, and the reject→ground move;
     - the join player items;
     - `ITEM_STATE` (condition and uses are set frames after creation);
     - `fixed`, physics state, and the destroy / explode edges.
   - **Peer-side stash anchors:** `apply_add` waits for the entity instead of materializing it, as
     long as the creation row arrives (`OnPeerStashDeploy` sends the spot before it). Beds need
     their own check: the link accepts only inventory boxes.

**Sub-stages** (decision 2). Each is testable alone.
- **7a, safety first:** the release voice (step 4, without `HELI_REMOVE`) and the peer online gate
  (step 6).
  - The release voice closes today's stale-record hole on its own.
  - The gate is preparation for 7b.
  - 7a must land before 7b: a peer release frees the id at once, and 7b's creation rows reuse ids.
- **7b, creation rows:** steps 1–3 and 5, plus the item and world-object retirements in step 7.
- **7c, the rest:** helis to rows (drop the cut's heli filter, `xrr_world_rows.cpp:125`), debris in
  the cut (it has no join path today), and the stash-anchor wait. It also takes 7b-3's P1: a
  peer's debris or unsaved physics prop copy must not outlive its level (`flNotSave`, as the host's
  debris gets, not `flCanSave`).

**Decisions** (recommendations; open until the user answers):
1. **Wire: reuse, don't mint.**
   - `WORLD_FIXTURE`'s `XRR_SEED_DELTA` sub-action (`xrr_world_seed.cpp:69`) already carries a
     row, on the world channel, and its only producer retires in 7b.
   - Recommended: turn that sub-action into the creation entry, rows plus tail, batched (protocol
     +1), and replace its apply.
   - The alternative, a new kind on `ALIFE_ONLINE_BULK`, puts creations under an "online" name.
2. **Split into 7a / 7b / 7c.** Recommended, for testing one risk at a time.
3. **What the register seam never sees keeps `ITEM_SPAWN`.**
   - **The NPC bolt:** a non-a-life `Process_spawn` that peers receive today, and
     `InventoryOwner.cpp:391` relies on it.
   - **Items created into an online monster,** or any parent that isn't a trader or a box: they
     never reach `register_object`.
   - Recommended: keep today's `ITEM_SPAWN` creation path for exactly this class, named as such.
4. **The online re-announcements also correct things on the peer today:** re-parent, re-pose, and
   the own-save reconcile (2 re-parents in stage5-D). Once records are saveable, any correction
   that's missed becomes permanent until the next re-cut. That removing them loses nothing is
   **plausible, not proven**.
   - Recommended: for one test session, 7b keeps the retired path but only logs where it would
     have changed the peer's parent or pose. Include a test where the host acts while the peer is
     far away. Delete the path after that.
   - This is the same move as stage 5's observe-only seed.

**Side findings** (not stage 7; listed so they aren't lost):
- The online-edge `ITEM_SPAWN` snapshots an item before its own spawn code runs
  (`inventory_item_object.cpp:98-99`). With empty `client_data`, the peer receives default
  condition, ammo and addons (`xrr_item_facts_peer.cpp:280-291`). 7b retires the path, so retest
  then.
- `alife_switch_manager.cpp:201-202` clears `client_data` after every failed online pass, bypassing
  `xrr_peer_keeps_row_client_data` after the first pass. Related to X10.

**Verify before coding.**
- The split bone's lifetime against a tick-later drain. If it is consumed first, capture it at
  `Process_spawn`.
- The call order inside `XrrNetManager::update` (`xrr_net_manager.cpp:~770`): the drain must run
  before the item-facts writers and the physics broadcast.
- That the peer's `STATIC_RELEASED` handler destroys an online copy safely, through
  `xrr_release_entity` and the destroy window.
- That `fixed` fires for a freeze issued before the shell exists.

**Tests** (plain; edges are hard to see, so use logs and `xrr_goto`).

| Sub-stage | Run | Expect |
|---|---|---|
| 7a | The host drops an item far from the peer and a mod deletes it offline (or `alife():release` from the console) | The peer's record is gone: `STATIC_RELEASED` in the peer log, no stale item after a transition |
| 7a | Fast teleports back and forth across a camp with loot (`xrr_goto`) | No "Object with ID already exists", no crash, no duplicate items; any `online gate escape` line is logged |
| 7b | The peer drops an item, then picks it up again | The peer's own copy is kept; the host's echo is a logged no-op |
| 7b | The host gives an item to an NPC who leaves the bubble at once | No crash (the online-parent branch) |
| 7b | Lamps and switchable props after a host load | Lit as on the host (the retired lamp settle) |
| 7b | The host kills an NPC far away; its loot drops, or a mod spawns a stash on another level | The peer has the items after travelling there; peer log `creation rows … N` |
| 7b | The host drops / splits ammo, breaks a crate | The peer sees the new objects at once, with the right condition and ammo |
| 7b | Join, then walk around for 10 min | No `WORLD_OBJECT_SPAWN` / free-standing `ITEM_SPAWN` bursts after teleports; the observe log shows no "would have changed" lines |
| 7c | A heli appears, flies off-level, comes back | One heli on the peer, never released by going offline |
| 7c | Break a box, then a peer joins | The debris is there for the joiner |
| all | Solo, and host with no peers | Unchanged |

#### Stage 7a, as built (2026-10-20, tested in-game, session A)

**Session A** (`xrr-logs/2026-10-20-stage7a-A`):
- The host dropped a can (`chili`, id 24844) and teleported away until it was offline, then ran
  `run_string alife():release(…)`; this needs `-dbg`.
  - The host logged `STATIC_RELEASED: id=24844`, and the peer applied it 10 ms later.
  - Back and forth across transitions: no stale or duplicate item on the peer.
- Unplanned coverage: the host's offline artefact releases (7 `af_*` across two bursts) reached
  the peer and were applied, so they no longer go stale there. One offline bolt was voiced; the peer
  didn't hold it, and that was a silent no-op.
- Teleports back and forth: 0 `online gate escape`, 0 duplicate-id spawns, 0 FATAL.
- All 9 script errors per machine are the three GAMMA game-start errors already in earlier logs
  (`a_faction_prices`, `mags_patches`, `zz_ui_inventory_better_stats_bars`), once per game start.
  The `[xrRazom]` warnings are the known `PLAYER_STATE: no avatar` and X10 noise.

The review of the diff (`E_review_7a.md`) shrank both halves.
- **Release voice** (`xr/sync/xrr_alife_send.cpp`, `xrr_on_alife_entity_release`):
  - **Voiced:** a non-creature, non-squad root, with no parent, released while offline, gets
    `STATIC_RELEASED` like the spawn-id and seed objects already did.
  - **Not voiced, because it already has a voice:**
    - a child of an offline release cascade rides its root's release;
    - an item in an offline box, trader or creature is reported by `ITEM_REMOVE DESTROY` from
      `xrr_on_host_alife_item_release` (`alife_simulator_base.cpp:294`), which has no online check;
    - an online release is reported by its client destroy.
  - **Squads are excluded:** peers don't hold them (the cut filters them).
  - The cascade-tracking and creature-walk helpers from the first draft were deleted.
  - Host and peer logs are budgeted at 16 lines a second.
  - No wire change, so the protocol stays at 137.
  - Trader restocks are online releases, so they never reach this branch.
- **Peer online gate** (`alife_dynamic_object.cpp` `CSE_ALifeDynamicObject::try_switch_online` →
  `xrr_peer_online_waits`, `xr/sync/xrr_entity_release.cpp`):
  - It is checked only where an object is about to go online: after the distance test, and on the
    `!can_switch_offline()` branch that onlines at any range. So far records, mirrors (pinned
    `can_switch_online(false)`) and creatures (`xrr_peer_blocks_online`) never pay for
    `xrr_client_slots_clear`.
  - The 5 s escape logs `online gate escape`.
  - A wait entry older than 10 s restarts the clock, so a recycled id can't inherit an old one.

#### Stage 7b-1, as built (2026-10-20, tested in-game, sessions A and B)

7b is split in two, applying decision 4 one step stricter.
- **7b-1** adds creation rows and keeps every old path running and applying.
- **7b-2** retires those paths once a session shows no gaps, and moves `attached` / `fixed` /
  `split_bone` into the row.

This is safer than log-only: if the old paths are right, removing them changes nothing; if they are
not, the logs show it. Protocol 138.

- **Host:**
  - **Record point:** `xrr_on_alife_object_added` at `register_object(add_object=true)`
    (`alife_simulator_base2.cpp`). It runs only on the host, with peers present.
  - **Drain:** `xrr_creation_rows_host_tick` (`xr/sync/xrr_creation_rows.cpp`). It runs in
    `run_frame_polls` before the item-facts tick, and at the cut site before the cut is built.
    - **Skips:**
      - creatures and squads; the creature online edge also forgets its own subtree;
      - items whose root is an offline creature;
      - player-held items;
      - the cut's root filter (`xrr_world_rows_skips_root`) and redundant roots;
      - an unsaved top or root;
      - withheld items, and the suppression ledger (peeked by `xrr_world_item_route`).
    - **Writes:** each top with its subtree, re-saved like the cut (`xrr_write_creation_rows`).
    - **Sends:** 128 roots per tick, 128 KB batches, a 480 KB cap per entry, nothing when no peer
      is world-reachable.
  - **Seed delta:** its online-edge send goes through `xrr_creation_rows_send_now`, without a
    re-save, because it runs inside `net_Spawn`. It defers to the drain while the id is still
    queued.
  - **Silent removes and moves:** the item-facts suppressions that assumed "peers never heard of a
    queued creation" stay silent only while `xrr_creation_rows_pending`.
- **Wire:** `WORLD_FIXTURE` DELTA (`XRR_FIXTURE_DELTA`) = `u16 n_entries` × (`u16 n_rows` + rows).
  The old seed-delta apply, with its forced online, is deleted.
- **Peer:** `xrr::creationrows`. Entries are parked in arrival order, and waits are counted only
  while the world is ready, past the 120-frame settle.
  - **Already held (same id and section):** never overwritten.
    - A fixture's se blob still lands.
    - Missing children are registered under an offline held root.
    - A parent mismatch is logged.
  - **Parent absent:** dropped, or waits while the parent's entry is still parked.
  - **Online parent:** one packet spawn (`Process_spawn`), once every row id passes
    `xrr_client_slots_clear`.
  - **Otherwise:** the stage-5 claim, now `xr/sync/xrr_host_row.cpp` and shared with the creature
    rows, then register.
- **Observe:** the old `ITEM_SPAWN` creation arms call `peer_note_gap`.
  - Bolts are ignored.
  - A gap is printed only if no row for that id lands within 2 s, and the copy is still a registry
    entity.
  - The line also counts rows that landed after their old path.
- **Reviews:** `F_netproto_7b1.md` (symmetric) and `G_review_7b1.md`. Fixed: M1 (silenced removes
  and moves), M2 (gap false positives), S1 (re-save inside `net_Spawn`), S2 (held root's children,
  parent check), S3 (slot check per row, child logs), S4 (drain at the cut, edge forget), S5 (no
  world-reachable peer), the entry cap, and the seed mark when nothing is sent.

**Session A** (`xrr-logs/2026-10-20-stage7b1-A`; 4 joins, items dropped while the peer loaded):
- The peer created 692 objects from rows, and 30 rows were "already held". No FATAL, duplicate
  id, gate escape or failed spawn.
- **Found, older than 7b:** the host's avatar spawns on the peer about 6 s after the peer's world
  is ready (the `PLAYER_STATE: no avatar` lines). The join's player items wait for it. A ground
  `ITEM_SPAWN` for an item the host dropped in that window landed first, and the waiting inventory
  spawn later pulled it back into the host avatar.
  - Seen: the energy drink missing from the ground, and conserva 29690 left on the host's ground
    but held by the host avatar on the peer.
  - Fixed: a ground `ITEM_SPAWN` drops the waiting parented spawn for its id
    (`drop_parked_spawn`), as `ITEM_MOVE` and `ITEM_REMOVE` already did.
- **17 gap lines, all false positives, fixed in the log:**
  - 15 were those join-window drops, which are moves, not creations.
  - 2 (a detector and a torch) were rows held by the peer's 120-frame settle that landed after the
    2 s grace.
  - Now the grace runs only while the world is ready and no row for the id is parked, and a ground
    fact that supersedes a waiting inventory spawn logs no gap.
- **Host:** 7 `RELIABLE SEND FAILED`, all at the peer's two disconnect moments (03:53:52,
  03:54:54). Harmless.

**Session B** (`xrr-logs/2026-10-20-stage7b1-B`; drops during the peer's load, an enemy squad
spawned during the load; the previous run covered weapons spawned far away):
- Every item the host dropped while the peer loaded was on the peer's ground and pickable: the
  join-order fix holds.
- The peer created 98 objects from rows, and 6 rows were "already held". No FATAL, duplicate id,
  gate escape, dropped child or parent mismatch.
- **3 gap lines, none a missed creation, and no co-op bug:** `helm_ppm88` 30679,
  `cs_novice_outfit` 30678 and `detector_geiger` 65235.
  - Session B loaded `quicksave_15`, written at 03:52:37. That is before session A's host drop
    (03:55) and peer pickup (03:55:46-52), so in that save the three were in the host's inventory.
  - The host dropped them again between the cut (04:07:18) and `CLIENT_READY` (04:07:38).
    `JoinPlayerItems` went from 311 items (session A) to 308.
  - The cut filters the actor's subtree, and the join's player items no longer listed them. So only
    the ground `ITEM_SPAWN` told the peer, correctly: the peer picked them up at 04:08:31. Nothing
    was lost or duplicated.
  - The gap line is a false positive for "dropped between the cut and `CLIENT_READY`". It goes away
    with the observe log in 7b-2, since that ground fact is a move and stays.
- 2 `ItemMove … no local copy`: an NPC bolt moved into its corpse. It is the never-registered class
  `ITEM_SPAWN` keeps (decision 3); pre-existing.
- **Verdict:** creation rows covered every new object in two sessions. 7b-2 can retire the old
  paths.

**Tests (7b-1).** Every row passes only if the peer log has **no** `[creation] gap:` lines.

| Run | Expect |
|---|---|
| Host drops items, splits ammo, kills an NPC (loot drop), buys or sells with a trader | Peer: `[creation] created` / `created online` lines; the objects look right on the peer |
| Host creates something far away or on another level (a stash via a mod or task, a dropped item, then leave), peer travels there | Present on the peer after the transition |
| Peer drops an item and picks it up again | `already held — kept`; the peer's copy unchanged |
| Peer joins while the host has just created things | No crash; any duplicates are `already held` lines |
| Lamps and switchable props after a host load, and a runtime box or lamp near both players | Lit and present as on the host (the retired seed settle) |
| Host log | `[creation] sent N roots …; skipped: …` once a second during activity |
| Solo, and host with no peers | Unchanged |

#### Stage 7b-2, as built (2026-10-20, tested in-game, session A)

The implementation map is `side-session-notes/…/stage7-check/H_7b2_map.md`: every site with its
file:line, risks R1–R15 and tests T1–T17. Protocol 139.

- **One rule for who still announces an object.** `xrr_rows_carry_root` (`xr/sync/xrr_world_rows.cpp`)
  is the cut's root test. The old online-edge senders fire only for its complement.
  - `xrr_on_world_item_online`: unsaved and redundant ground items, World reach.
    `s_parentless_creations` is gone.
  - `xrr_on_world_object_online` / `_offline`: debris, unsaved props, `flCanSave`-clear lamps.
  - The `ITEM_REMOVE` OFFLINE send and its reason are gone.
  - The peer's `release_local_object` no longer skips row-owned objects, so the online destroy of a
    row-held prop now reaches the peer (R13).
- **Case B** (`xrr_on_item_created_in_parent`) keeps only player holders, items the registry
  never holds (the NPC bolt, an item spawned into a monster) and registered unsaved items (a
  scripted `alife():create(bolt, …, npc)`), which rows skip.
  - Deleted: the 1800-frame online wait, the offline-box arm and the trader-snapshot dedupe.
  - `item_state_target` also refuses an id whose row is still queued.
  - `xrr_has_pending_creations` / `xrr_creations_pending_for_parent` count both queues; trader
    convergence and the box-open poll depend on them.
- **Ledger:** the drain now pops the sender exclusion (`xrr_world_item_route`), as the retired
  online-edge `ITEM_SPAWN` did.
- **Seed:** `xrr_send_world_seed_delta`, `s_host_seeded` and `xrr_world_seed_note_cut` are deleted.
  `SE_MUTATE` skips only an id whose creation row is still queued.
- **Drain:** runs first in `run_frame_polls`.
- **Tail:** one `u8` per row after the rows: `XRR_ROW_FIXED` (a pin on a ground item),
  `XRR_ROW_ATTACHED` (a stalker's bone-attached prop).
  - On the peer they go to one client-flags queue (`xrr_queue_client_flags`). It replaces the
    600-frame pin queue, is section-fingerprinted, and its deadline counts online frames only.
  - An `ITEM_STATE` attach for a copy with no client object queues there too.
- **R1:** the 120-frame settle now gates only non-item rows (`Apply::Settle`, the wait clock does not
  run), so item rows land at once. An `ITEM_MOVE` for an id whose row is still parked waits
  (`xrr::creationrows::peer_parked`).
- **Removed:** the observe gap log (`peer_note_gap`).

**Review fixes applied before the build** (`stage7-check/J_review_7b2.md`; no must-fix was found):
- S1: a pin for an offline ground copy writes the pose into its CSE, so it onlines where the host
  pinned it, not at the drop point.
- S2 + S3: a parked entry keeps every row id, not only the root's. A MOVE for any of them keeps
  waiting while the entry is parked, bounded by `PARK_MS`.
- S4: the case-B unsaved class above.
- S5: `FIXED` is cleared by an unpinned placement and by a MOVE into a parent, so a later drop falls.
- S7: a child entry behind a settling parent settles too; its wait clock does not run.
- N1–N3: a row replaces the queued flags rather than merging. An attach STATE always updates the
  queue. `FIXED` is written only for inventory items.
- N7: removed the dead `xrr_npc_snapshot_pending`. N9: stale comments fixed.

**Deferred (known residuals):**
- S6: an `ITEM_STATE` (pin or attach) for an id whose row is still parked is refused and lost.
  - The window is a claim wait, a slot wait, or a parent entry still parked.
  - The fix is per-id STATE parking, replayed when the entry lands.
- `peer_forget` matches only an entry's root. A child released while its entry is parked still
  registers.
- N4: a STATE or container arrival refused while the row is pending is not resent if the drain then
  skips that row.
- N5: the dropper's exclusion is popped even when the entry is not written.
- N6: a queued attach counts as "refused" in the state census.
- N8: the MOVE expiry log names the wrong cause.
- N11: the settle path rebuilds the root every frame.
- N12: `xrr_rows_carry_root` assumes a non-null argument.
- N13: non-PH redundant seed fixtures are no longer announced (effectively empty).
- The root's own flag is not queued when the peer already holds the root.
- N10: the tail byte is almost always 0 for a fresh creation, because the drain runs before the
  client object exists. A passing pin or torch test exercises the `ITEM_STATE` path, not the row
  byte.

**Tests (7b-2)**, from the map's T1–T17, plain. Every run: no `ITEM_SPAWN` / `W_OBJ_SPW` bursts
after teleports or host loads, and no `ItemMove … no local copy` except the known NPC bolt.

| Run | Expect |
|---|---|
| Host drops and splits ammo, kills an NPC (loot falls), buys and sells | Peer `[creation] created` lines; everything looks right; the NPC bolt still goes into the corpse |
| The peer drops an item, and within 2 s the host picks it up | It disappears from the peer's ground; no ghost copy |
| Night: a stalker lights his head torch, or `xrr_goto` a fresh squad | The torch is on his head on the peer |
| The host freezes a dropped item (a mod pin), near the peer and far, then the peer walks up | Pinned in place in both cases |
| The peer opens trade right after a restock; the peer opens a never-opened loot box | Stock and loot correct; no duplicates |
| Host load: lamps and switchable props; a runtime lamp toggled right after creation | Lit or switched as on the host |
| The host kicks a ground item while the peer is far, then the peer comes back | Same position |
| Break a crate | Debris appears as before (helis and debris stay on the old path until 7c) |
| Join with a full inventory | Player items present |
| Solo, and host with no peers | Unchanged |

**Session A** (logs in `xrr-logs/2026-10-21-stage7b2-A`). No visible issues in play. The host log has
no xrRazom warnings, and 1007 rows were created online with nothing dropped. No item move was lost
or refused.
- **Defect, new in 7b-2:** a trader restock was spawned twice on the peer.
  - Ashot's 70 restock rows landed online at 23:44:32.704. The trade snapshot, 840 items, applied
    one frame later.
  - The rows' items had server entries but no client objects yet, so the reconcile matched them as
    missing. It spawned 70 identity-less copies (`adopt_fail=70`).
  - 7b-1 never hit this, because the old dedupe kept restock items out of the snapshot's path.
  - **Fixed in 7b-3, not here:** 7b-3 deletes the snapshot's item list and reconcile, and the peer
    no longer creates a host object under its own id. 7b-2 is committed with the defect.
- **Not new:** 113 `ItemState … sec=<none> … refused` lines. They come in two bursts, at join and
  right after a level change, before the cut lands. 7b-1-A had 145.

#### Stage 7b-3, checked against the code (2026-10-21, plan, not built)

**Status:** approved 2026-10-21 with all three decisions as recommended; being built. One stage,
built and tested as one, by the user's decision. Protocol 140. An adversarial review (`side-session-notes/…/M_review_7b3_plan.md`,
3 must-fix, 10 should-fix) is folded in below. It made the peer side smaller: no convergence wait,
no peer-side treasure count.

**The user's two rules.**
1. **Identity or nothing.** The peer never creates a host-originated object under an id of its own.
   It claims the host's id, or it refuses.
2. **The trader and container snapshots carry no item list.** Rows and item facts already carry
   every item; the snapshot only duplicated them, and in 7b-2 session A it did harm.

**Checked against the code** (b56099118). The audits `stage7-check/K_snapshot_duties.md` and
`stage7-check/L_mint_paths.md` were re-verified line by line, and the logs of all 12 sessions since
stage 5 were counted. What changed against K and L:
- **Only one mint ever happened.** Across 12 sessions, the one identity-less mint on the peer was
  the trade reconcile (Ashot, 70 lines, 7b-2 session A). Every other mint path logged 0. Gear
  restore logged `0 id fallback(s)` in every file. Before 7b-2, all 31 `reconcile_set` lines had
  `adopt_fail=0`.
- **All 70 were the right item already present.** Each occupant had the same section, under the
  same trader, at the host's id: a creation row's spawn whose client object was one frame away.
- **Evicting an id is synchronous on the peer.** `CLevel::Send` takes the local-server
  `OnMessageSync` path, which runs `entity_Destroy` → `vfFreeID` inline. So after a squatter is
  released, the *server* id is free in the same frame. What still waits is the old *client*
  object, queued for destroy; creation rows already guard that with `xrr_client_slots_clear`.
- **Snapshots and rows share one ordered stream.** Both go through `XrrRpcDispatcher::send_reliable`
  on the connection's default GNS lane; no lane is configured anywhere. So a reply sent after a
  restock's rows cannot overtake them. Their *spawns* still land a frame or more later.
- **Parts minted on look are already voiced for boxes and corpses.** `item_parts` writes through
  `se_save_var`, which `xrr_patch_se_store` turns into `MarkSeObjectDirty` → `SE_DATA` for
  container-held items. Only a **trader's** stock misses it, because live-NPC-held items are not in
  the parts-resync predicate (`xr/net/xrr_item_intent_send.cpp:595-599`).
- **`s_pending_props` is not snapshot-only.** Container put, trade sell, drops, gifts, restore and
  item facts all defer through it. It stays; only the reconcile's reading of it goes.
- **Per-shot wear uses the same condition hook** (`inventory_item.cpp:157`, `discrete=false`). A
  widened condition voice must stay discrete-only.
- **The S4 buy corrective was missing from K's list.** `xrr_host_process_buy`
  (`xr/sync/xrr_trade_sync.cpp:336-339`) sends a corrective snapshot to the buyer.
- **The corpse corrective S6 is redundant, traced end to end.** The scope swap is
  `alife_clone_weapon` → `alife_release` (`_g.script:2257-2289`). That release fires
  `xrr_on_alife_actor_item_release` with the corpse still the parent
  (`alife_simulator_script.cpp:308`). From there `xrr_on_host_alife_item_release`, the holder class
  Corpse and `state_held_item_removal` send `ITEM_REMOVE`. The new weapon is a creation row. The
  "KNOWN DEFECT" comment predates that path.
- **The loot panel never waits for the reply.** `StartCarBody` sends the request and opens the
  window at once (`UIGameSP.cpp:239-262`). Only the trade window waits.
- **`xrr_retire_phantom_intent` covers one case only.** It retires a peer copy when the id exists
  with the same section (`xr/sync/xrr_possession.cpp:791-805`); for an absent id it sends nothing.
- **S8 and S9 have never run in a logged session since stage 5,** so their removal rests on the
  class hierarchy, not on a log. A `CSE_ALifeTrader` is not a creature, so the cut and creation rows
  carry a static trader and its stock. A trade with a static trader (Sidorovich, `m_trader`) after
  a join is the new test.

##### 7b-3a: one claim, then refuse

**One claim function,** id-level, because every mint site holds an id and a section before it holds
an entity. `xrr_host_row_claim_id` becomes a thin wrapper over it that adds the story-id check.

`XrrIdClaim xrr_claim_host_id(u16 id, pcstr section, pcstr site, bool spawns_online)`, in this
order:
1. **Refused:** the id holds this peer's own actor or its items, a mirror or corpse, or an avatar.
   This is `xrr_release_squatter`'s refusal, unchanged. The site logs it once.
2. **Clear the id:** release a squatter (`xrr_release_squatter`), or withdraw a lease-pool id
   (`peer_pool_withdraw`).
3. **Adopt** (`xrr_adopt_host_id`), which also destroys an orphan client object at the id. If the id
   is still not free (mid-destroy): **Wait**.
4. **Only then the slot test:** `spawns_online` and the old client object still queued
   (`!xrr_client_slots_clear`): **Wait**. Tested before the adopt, an orphan would keep the Wait
   true for good.
   - Creation rows test every row id's slot before the claim today, and wait for the whole entry
     (`xr/sync/xrr_creation_rows.cpp:474-480`).
   - That stays whole-entry. In the online-parent branch, the root **and every child** are claimed
     before the first `spawn_online`, and any Wait returns `Apply::Wait` for the entry.
   - A claim takes no id (only `PerformIDgen` / `Process_spawn` do), so claim-all-then-spawn-all is
     safe within a frame.
   - Moving the test into the per-child claim alone would turn a whole-entry wait into a dropped
     child (`:504-512`).
5. **Claimed.**

An id still in flight returns Wait without evicting whatever re-took it; the next try evicts. That
is intended: a re-taken id means the host recycled it, and the host's newest fact wins.

**The claim has no "present" outcome.** Every site keeps the same-section link it already runs
before adopting (ground `link_existing_copy`, parented `fact_entity` + move, the gift's early-out,
the stash's link). So the claim only ever meets an absent or different-section occupant. The
parented path's own section-mismatch eviction (`xr/sync/xrr_item_facts_peer.cpp:382-383`) goes;
the claim does it.

**Callers that already claim by hand:**
- **The mirror claim** (`xr/mirror/xrr_mirror_spawn.cpp:409-443`) calls the function with
  `spawns_online = false`, and keeps its stale-registered teardown and its own `slots_ready` wait.
  That wait onlines an avatar anyway after `MIRROR_CLAIM_RETRY_MS`, because a `GE_DESTROY` to a
  parented object is ignored. Folded into the claim's Wait, it would drop the avatar instead.
- **The stash anchor** (`xr/sync/xrr_pda_stash.cpp:111-131`) does **not** evict today; it only
  refuses. Converting it *adds* eviction and withdrawal at a stash id. That is rule 1, but it is a
  behaviour change, so it has its own test. `spawns_online = false` (it spawns offline). Its
  `flCanSave FALSE` stays: `peer_owned_anchor` uses it as its marker.
- **Creation rows** go through the wrapper (`spawns_online` for the online-parent branch).

**Sites.** #3 and #4 (the reconcile) are deleted by 7b-3b, not converted.

| Site | Claim | On Wait | On Refused |
|---|---|---|---|
| `spawn_copy`, parented ITEM_SPAWN (`xr/sync/xrr_item_facts_peer.cpp:201`, via `spawn_item_into_parent`) | `spawns_online` when the holder is live | return false: the existing `s_pending_parented` park re-asks, 3600 frames | consumed, logged |
| `spawn_copy`, ground ITEM_SPAWN and retarget | `spawns_online` | refused, logged | refused, logged |
| `xrr_handle_heli_spawn` (`xr/sync/xrr_heli_sync.cpp:381`) | `spawns_online`. Its early-out (`:367-370`) returns on *any* occupant, so it gets a section check: only a same-section copy counts as present, anything else goes to the claim | refused, logged | refused, logged |
| `spawn_world_object` (`xr/sync/xrr_world_objects.cpp:211`) | `spawns_online`, **before** the split: `xrr_split_at` mutates the source (`:199-209`) | refused, logged | refused, logged |
| grenade (`xr/mirror/xrr_mirror_spawn.cpp:1049`) | `spawns_online` | no visual, like the bolt branch today | no visual |
| gift with a host id (`xr/sync/xrr_send_to_peer.cpp:69`) | `spawns_online` | parked in `s_pending_parented` under `XRR_PARENT_OWN_ACTOR` | logged; nothing spawned |

**The grey cases, decided.**
- **Ground items, helis, world objects: refusing is enough.** After 7b-2 these paths carry only
  what rows don't: unsaved and redundant ground items, debris, unsaved props and helis. The host
  re-announces each of them at its next online edge (`xrr_on_world_item_online`). Helis and debris
  move to rows in 7c.
  - The cost: a refusal on Wait turns a one-frame wait into a loss until that edge, which may not
    come while the host stays nearby.
  - That is still better than today's outcome, a second entity at a fresh id. It has never fired in
    12 sessions. A retry queue for it is the over-build CLAUDE.md warns about.
- **Grenade: no visual.** The damage is the host's. Nothing persists, so nothing is stranded.
  `flCanSave FALSE` stays on the adopted grenade: the engine reads it as "thrown, not lootable"
  (`is_thrown_grenade_detonating`).
- **Gift: claim, then park.** The host has already moved the item into the recipient's avatar, so
  dropping the gift would strand it.
  - The existing early-out stays: a copy that `ITEM_MOVE` already re-parented into our actor is a
    refresh.
  - A parked gift still returns true, so `notify_gift_received` runs
    (`xr/net/xrr_net_rpc.cpp:688-692`). The send-to-peer transfer mark is set when the park lands.
  - A section-only spawn (`item_id = -1`: the `xrr_spawn_actor_item` binding and the host's quiet
    gift-section) is peer-originated and keeps its fresh id.
  - The host-recipient branch that calls the gift spawn (`xr/net/xrr_net_rpc.cpp:665`) is
    unreachable (`!moved` returns earlier) and is deleted. Through the claim it would refuse on the
    host.
- **Gear restore: out of scope.** `inject_at_world_create` restores the peer's **own** gear from its
  PeerDb record, the boundary of the rule. Synthetic ids at or above `0x10000`
  (`PEER_CHARACTER_SELECT`) take a fresh id by design. It runs once, with the actor offline, so it
  cannot wait. Unchanged.
- **Shadow NPC** (`xrr_create_shadow_npc`): a local marker anchor for an off-level task target,
  pinned offline, never a copy of a host object. **Open question for the user;** recommended out of
  scope.
- **Engine mints under mirrors:** `spawn_supplies` (`device_pda`) under an avatar mirror and
  `CSE_ALifeMonsterBase::on_spawn`. Both are ungated, but neither is seen in a log. Not this stage;
  a follow-up that starts with a log check.

**Deleted with the mints:**
- `spawn_copy`'s `flCanSave` FALSE branch and its comment;
- the gift's "identity not shared" log;
- `xrr_adopt_host_id`'s "minting identity-less" wording. It moves to gear restore, the one caller
  that still mints (`xr/player/xrr_pending_restore.cpp:154`); everywhere else the claim logs its
  own refusal.

**Kept:**
- the unconditional `flCanSave` FALSE on helis and world objects (7c revisits it);
- the `flCanSave` TRUE flip on the peer's own pickup (`xr/net/xrr_item_intent_send.cpp:293-297`),
  which also serves adopted bolts and avatar-held items;
- the flCanSave cache repair (`xr/sync/xrr_alife_send.cpp:251-256`);
- the lease pool.

##### 7b-3b: the snapshot becomes a "ready" reply

**What the reply still has to do** (K, verified):
- carry the trader's profile cfg;
- open the trade window on the first trade;
- carry trader and corpse money;
- carry the treasure bit;
- let the peer refresh an open panel.

**What stays on the host:** `CONTAINER_OPEN` and everything it triggers. That is the restock check,
the box listeners with the peer's avatar, treasure pre-spawn, corpse loot and money-to-item, the
box poll and the `xrr_npc_inventory_converged` wait. Their products are creations, releases and
moves, which rows and facts carry ahead of the reply on the same ordered stream (for Box and
Corpse, once the readiness fix below is in).

**Wire:** `CONTAINER_SNAPSHOT` becomes `CONTAINER_READY` (same row, renamed): `u8 kind`,
`u8 flags (TREASURE | NONEMPTY)`, `u32 id`, then `u32 money` for Corpse and Npc, then
`str cfg` for Npc. There is no chunking. The payload changes, so the protocol goes to 140.
- `NONEMPTY` is today's `total > 0`, decided by the host at send time (box `m_items`, or the
  offline box's children). A peer-side count would also count the peer's own predicted put, and a
  later take of it would clean the map spot of a treasure that never materialised.

**Host readiness.** The Box and Corpse sends also wait for `!xrr_has_pending_creations(id)`. Today
only the Npc wait counts the creation queues. A box fill of more than 128 roots spans several drain
ticks, and case-B spawns run after the box send in the same frame.

**Peer: the reply is applied at once; no convergence wait.**
- **Box:** if `SOLICITED && NONEMPTY`, latch the 5 s synced TTL. If `TREASURE && NONEMPTY`, fire
  the treasure callback. Then refresh.
- **Corpse:** `set_money`, the TTL, refresh.
- **Npc:**
  - apply the profile and `set_money`;
  - latch the 5 s trader TTL (`s_synced_traders`) unconditionally, or every trade re-solicits;
  - if this reply answers the pending request, open the trade window next frame.
- **Why there is no wait:**
  - The loot panel never waited for the reply.
  - For trade, vanilla opens the window at once, and `on_container_ui_refresh` already refreshes
    trade mode. Items whose client object lands after the open are filled in by the arrival-timed
    refresh (gap fix 1).
  - So `s_pending_trade_spawns` and the trade-open spawn wait go, and no peer-side parked-entry
    count is needed.
- **A trader not found** (no client object when the reply lands) drops the profile. Neither the
  latch nor the open happens, and the next trade re-solicits. Today the open is lost on that path
  too.

**Gap fixes, landed first.**
1. **Refresh when an item arrives, not when its row lands.**
   - At row apply the client object is still a queued spawn, behind the prefetch thread when
     `spawn_antifreeze` is on.
   - So the peer's `xrr_on_object_net_spawn` schedules `xrr_schedule_container_refresh(parent)`
     for an inventory item whose parent (read from the CSE's `ID_Parent`; `H_Parent()` is often
     still null at `net_Spawn`) is the **container or trader this peer last opened**.
     That is one id, set by the open and trade paths and cleared on a level change. A refresh for
     a panel already closed is a no-op in `on_container_ui_refresh`. Every other spawn costs one
     compare.
   - This covers rows, facts, generated loot and late mod injections (GAMMA's 0.1 s
     `trader_autoinject`) that land after the panel opened.
2. **One host predicate for discrete item-state writes:** `host_voices_item(id)` = own (actor-owned
   or host free-standing) ∪ box/corpse-held ∪ companion-held ∪ NPC-held.
   - **NPC-held** means the item sits in the **ruck** of a live `CInventoryOwner` that is neither
     this machine's actor nor an avatar.
     - Slotted items stay with the mirror-weapon stream, as the deleted reconcile left them
       (`xrr_container_sync.cpp:636-641`). Two voices for an equipped weapon's state is the
       two-sources smell.
     - `xrr_companion_held_item` stays as its own term, unchanged, because it also covers a
       companion's slotted items.
     - **Checked:** `ALIFE_NPC_STATE_BULK` carries only the weapon's state machine
       (`AI_WEAPON_STATE`), not its ammo or condition. Neither is needed while the NPC lives, since
       the mirror's weapon is cosmetic on the peer. At death, death_manager's condition and ammo
       writes run with the corpse as holder, which is voiced.
   - **It is used by every host discrete seam,** so no field is healed only by a snapshot any more:
     - condition (`xrr_on_item_condition_set`), **only when `discrete`**: per-shot wear
       (`inventory_item.cpp:157`) stays filtered;
     - the parts-resync `SE_DATA` predicate (`xr/net/xrr_item_intent_send.cpp:595-599`);
     - addon change, attach and detach (`:457-501`);
     - remaining uses (`:526-545`);
     - the new ammo hook below.
   - **A new bridge hook `xrr_on_item_ammo_set`** sends `ITEM_STATE AMMO_ELAPSED | AMMO_TYPE`,
     modelled on `xrr_on_weapon_magazine_unloaded` (`xr/sync/xrr_item_facts_host.cpp:676-700`).
     - **Holder filter:** the unload hook's filter (ground world-channel and box/corpse) plus
       NPC-held. It does **not** take "own": the host actor's weapon state rides the player channel,
       and GAMMA's reload scripts call `SetAmmoElapsed` on it once per round.
     - It is called from both script entries: `CScriptGameObject::SetAmmoElapsed`
       (`script_game_object.cpp:814-828`, used by death_manager and Mags Redux), and the
       `cast_Weapon():SetAmmoElapsed` export (`WeaponAK74.cpp:55`, used by GAMMA reload scripts),
       wrapped in a free function.
     - It is not called from `CWeapon::SetAmmoElapsed` itself, which reloads call constantly.
     - Host only: it returns at once when there is no host session, so vanilla is unchanged.
   - **Traffic:** `bind_item`'s first update re-sets the condition of every degradable item an NPC
     holds, at every host online edge. That is about one `ITEM_STATE` per such item per online wave,
     bounded by the 0.01 delta cap. The test run counts it.
3. **Parts on look stay at reply time.** The mint needs a live client object and a settled
   condition (`xr/sync/xrr_item_se_data.cpp:324-352`), and the prep's fresh items have neither when
   `CONTAINER_OPEN` arrives.
   - So `xrr_mint_parts_on_look` keeps running in the reply sender, over the holder's live children
     (box `m_items`, corpse `m_all`, trader `m_ruck`). Only the item writer goes.
   - The mint voices itself as `SE_DATA` through (2). For trader stock that is new.
   - It lands about 100 ms after the reply (the parts-resync delay), and refresh-on-fact shows it.
4. **Correctives become facts: one helper, `xrr_restate_item_to_sender(conn, id, wire_section)`.**
   - **What it sends, for an id the peer named that the host does not hold there:**
     - no entity, or a different section at that id: `ITEM_REMOVE RETIRE` to that sender. An
       `ITEM_MOVE` carries no section and would re-parent the peer's wrong-section copy;
     - the same section under another parent: an `ITEM_MOVE` to that sender, built by the encoder
       factored out of `broadcast_item_move` (`xr/sync/xrr_item_facts_host.cpp:288-337`): the
       sender's own avatar as `DEST_SELF`, parent 0 as `XRR_PARENT_HOST_ACTOR`, a placement for the
       ground.
   - **Who calls it:**
     - the six divergence sites: take, put phantom, detach, unload and disassemble with no match
       (S5), and the unresolvable buy (S4);
     - the three existing callers of `xrr_retire_phantom_intent`: drop, put and sell. Today they
       retire a copy whose item exists elsewhere. A move converges better, because the peer's copy
       *is* its only copy of that id. Two rules for "the sender's copy is wrong" is the smell
       CLAUDE.md names, so they move to the helper and `xrr_retire_phantom_intent` goes.
   - **What stays silent:**
     - **Contended stays silent,** as today: the mover's broadcast `ITEM_MOVE` already reaches the
       sender.
     - The Lua-failure arms (detach `:553`, disassemble `:820`) only log: the host changed nothing,
       and the peer predicted nothing.
   - **Residual:** a different-section collision gets a REMOVE. The host's real entity at that id
     then stays missing on the peer until it is announced again. It cannot be provoked in play; a
     log census covers it.
   - **S6 (corpse section swap): delete** the corpse broadcast, the post-swap
     `xrr_broadcast_item_state` (a no-op on a destroyed id; a plain detach is voiced by
     `xrr_on_weapon_addon_detached`) and the "KNOWN DEFECT" comment. The held-release `ITEM_REMOVE`
     covers the swap (traced above).
   - **S7 (Mags Redux):** each host verb (`host_eject`, `host_unload`, …) marks the weapon and
     magazine ids it touched with `MarkSeObjectDirty`. The weapon's ammo goes out through the ammo
     hook and the existing unload hook. Created or released magazines go through rows and
     `ITEM_REMOVE`. The `BroadcastContainerContents` binding goes.
     - **Checked:** Mags Redux keeps magazine state in `magazine_binder.mags_storage`, which
       `xrr_patch_mags_redux.script:310` declares into the item m_data manifest. So `SE_DATA` carries
       it.

**Deleted after the gap fixes:**
- **The reconcile:**
  - the reconcile functions: `xrr_reconcile_set`, `reconcile_cse_items`, `reconcile_box_cse`,
    `xrr_reconcile_offline_npc`, `collect_peer_item_ids`;
  - the Corpse arm's `death_dropped` write, which has no effect on the peer (K);
  - the chunk reassembly (`s_snapshot_chunks`, and its clear in `xrr_clear_synced_containers`);
  - `XRR_SNAP_FINAL` and the snapshot's item writer.
- **The trade-side leftovers:**
  - `xrr_apply_npc_snapshot`, `s_last_reconcile_*`, and `s_last_stock_reconcile` with its 3 s
    cooldown;
  - `s_pending_trade_spawns` and the trade-open spawn wait;
  - the CORRECTIVE and STOCK flags;
  - the already-dead static `cse_child_of` (`xr/sync/xrr_trade_sync.cpp:144`).
- **S8,** the join trader step: `XrrJoinSync::traders` and its call in
  `xr/player/xrr_player_manager.cpp:127`. Deleting it also removes the TTL latch that skipped the
  first trade's restock check.
- **S9,** the static-trader online seed (`xr/sync/xrr_alife_send.cpp:350-354`). With it go the
  non-requester half of `xrr_tick_deferred_npc_snapshots` and `npc_full_list`, including its
  defaults in `xrr_container_sync.h`.
- **`XrrNpcInventoryQueue`:**
  - `xr/mirror/xrr_npc_inventory*`, `m_npc_inv_queue`, and its drain and clears;
  - the `drop_npc_inventory` calls in mirror teardown, NPC offline and NPC death;
  - `npc_inventory_pending`, and only its term in the weapon arm's `snapshot_coming`
    (`xr/mirror/xrr_mirror_weapon.cpp:331-333`). The gear-pending and held terms stay: they stop a
    duplicate avatar weapon. An avatar never received Npc snapshots, so the term was always false
    for it.
  - `rearm` stays: item facts call it.
- **The broadcast correctives:** `xrr_broadcast_container_snapshot`, the deferred corpse broadcast,
  the `BroadcastContainerContents` binding, and `xrr_retire_phantom_intent` (replaced by the
  restate helper).
- **Dead code beside it:** the unreachable host-recipient gift branch (`xr/net/xrr_net_rpc.cpp:665`).
- **Text that describes the old message:** the msg-table row comment ("chunked … FINAL
  reconciles") and its `CONT_SNAP` log name; `xrr_gns_lane_separation.md:60` and
  `xrr_container_sync_split.md:57, 198`.
- **Kept on the Lua side:** `xrr_get_trader_cfg`, `xrr_apply_trader_profile`,
  `xrr_prepare_trader_stock`, `xrr_ensure_corpse_loot`, `on_container_ui_refresh`. All are still
  used.

**Kept:**
- `CONTAINER_OPEN` and its host-side prep and waits;
- the peer's 5 s synced TTL, which still debounces the double open (`StartCarBody` plus the Lua
  `physic_object_on_use` seam);
- `s_pending_props` and its tick;
- the trade lock.

**Not in this stage** (filed):
- Peer trades never change the host trader's money. The host does not apply the price in
  `xrr_host_process_buy` / `_sell`. The ready reply's money keeps hiding it, as the snapshot did.
- The S6 residual from 7b-2: per-id `ITEM_STATE` parking.

**Decisions for the user** (recommendation first):
1. **Shadow NPC** (`xrr_create_shadow_npc`): out of scope. It is a local marker anchor, not a copy.
2. **The trade window opens at once** and fills by refresh, with no peer convergence wait. The
   alternative keeps a ≤2 s wait for the trade open only.
3. **Drop, put and sell phantoms move to the restate helper** (a move instead of a retire). This
   changes three paths that work today. The alternative leaves them on
   `xrr_retire_phantom_intent` and accepts two rules.

**Build order inside the stage:**
1. the gap fixes (1–4);
2. the claim function and the site conversions;
3. the deletions and the protocol change;
4. check-cpp, then one build and one test session.

Each part can be its own commit after the test, in that order.

**Tests (7b-3).** Every run: the peer log has no `reconcile_set` and no `adopt_fail`, and
`minting identity-less` only from `gear restore`. Every `[claim]` refusal or wait line must be explained.

| Run | Expect |
|---|---|
| **Trade** | |
| The peer opens trade right after a restock (Ashot, or a GAMMA trader whose restock timer has run out) | The stock count equals the host's; no duplicates; the window opens and fills without a reopen |
| The same with many new item models and `spawn_antifreeze` on | Late items appear in the open window (arrival-timed refresh) |
| The peer trades twice inside 5 s, and buys and sells in between | No duplicates. The second open sends no request (trader latch) |
| **Never run before:** a peer joins a Cordon save and trades with Sidorovich | Prices and buy/sell lists match the host's (the profile cfg arrived); the first trade window opens |
| A trader with GAMMA Artefacts Reinvention: buy an artefact | Condition and price equal the host's. Read it a second after the window opens: state facts trail the reply |
| A weapon in trader stock and in a corpse: inspect its parts, a second after opening | Part conditions equal the host's (parts on look) |
| A level change or disconnect while a trade request is pending | No stale open on the next level; no crash |
| **Loot** | |
| The peer opens a never-opened loot box and a fresh corpse | The contents appear in the open panel without reopening |
| The peer opens a box that generates more than 128 items | All present; the reply waited for the rows drain |
| A corpse dropped by death_manager: check its weapon's ammo count | Equal to the host's (ammo hook) |
| A treasure stash from a PDA marker: the peer opens and takes from it | The stash map spot is cleaned (treasure bit) |
| A treasure box empty on the host: the peer opens it, puts its own item in, reopens, takes it | The map spot is **not** cleaned (`NONEMPTY` is the host's) |
| Detach a scope from a weapon in a corpse (menu_scope section swap) while the other machine views it | Old weapon gone, new one present, on both. Evidence: the **peer's** `ItemRemove … destroyed inside` line (the host logs nothing for it) |
| **Correctives** | |
| The host and the peer take the same item from one box at once | Contended: as today, the mover's `ITEM_MOVE` converges the loser; nothing else is sent |
| The host and the peer buy the same trader item at once | Contended as above. The restate helper's NoEntity and collision arms cannot be provoked in play; census their log line |
| If it can be provoked: the peer drops an item the host has just moved elsewhere (drop phantom) | The peer's copy moves to where the host has it, instead of being retired |
| **Claim** | |
| The host gives an item to the peer, and the peer gives one to the host | Received at the host's id; the gift notification shows; no "identity not shared" |
| The host deploys a stash, tent or sleeping bag; the peer sees it on its PDA and opens it | Present and openable (the stash anchor now evicts) |
| A peer disconnects and rejoins; a host level change with the avatar present | Both avatars appear (the mirror claim keeps its online escape) |
| Host and peer throw grenades near each other | Visuals as before |
| **Traffic and regressions** | |
| The host walks into a populated level | Count the host's `ITEM_STATE` CONDITION and SE_DATA sends for the online wave: about one per degradable NPC item, not a stream |
| Companion inventory UI (assigned-item markers, conditions) | As before (the companion filter is now part of NPC-held) |
| Join, walk 10 min, `xrr_goto` teleports | No new warnings; no `[claim]` refusals |
| Mags Redux, only in a profile that enables it: eject a magazine in a box | Magazine and weapon match on both |
| Solo, and host with no peers | Unchanged |

A deliberate id collision cannot be provoked from the console (`alife():create` takes no id), so the
claim's Wait and Refused arms are covered by reading and by the log census, not by a run.

#### Stage 7b-3, as built (2026-10-21, tested in-game, sessions A–C)

Built as planned above, with the review's corrections. Protocol 140.

- **The claim:** `xrr_claim_host_id` in `xr/sync/xrr_mirror_map.cpp`. `xrr_adopt_host_id` loses
  its section argument and its log, and only the claim and gear restore call it.
  - `xrr_host_row_claim_id` wraps the claim, keeping its reason strings and the story-id drop.
  - The mirror claim and the stash anchor call the claim with `spawns_online = false`.
  - Creation rows into an online parent claim every row first (`spawn_entry_online`), then spawn.
  - An id of `0xFFFF` is refused.
- **ITEM_SPAWN:**
  - `spawn_copy` claims and returns null on Wait or refusal, with a `waits` out-flag for the
    parented path, which parks.
  - The ground link's and the parented path's own section-mismatch evictions are gone; a mismatch
    falls through to the claim.
- **Gift:** claims; a Wait parks through the exported `xrr_park_parented_spawn` under
  `XRR_PARENT_OWN_ACTOR` and still notifies. The dead host-recipient branch is deleted.
- **Heli:** a same-section copy (client or server) counts as present. Anything else at the id goes
  to the claim.
- **World objects:** the claim runs before the split.
- **Grenade:** an unnamed throw (`host_grenade_id` 0) or an unclaimed id shows no visual.
- **Gear restore:** unchanged. It logs `minting identity-less` only for a real id (below `0xFFFF`)
  that is taken.
- **`CONTAINER_READY`:** `xrr_send_container_ready` / `xrr_receive_container_ready`; the flags
  are `TREASURE` 0x01 and `NONEMPTY` 0x02.
  - The box and corpse reply waits for `xrr_has_pending_creations`, under a 1 s cap.
  - The trader reply keeps the convergence wait (`xrr_schedule_trader_ready`, 3 s).
  - The parts mint stays in the reply sender.
- **Peer trade:**
  - `xrr_trader_ready_arrived` applies the profile and money, latches the 5 s trader TTL, and
    opens the window next frame.
  - The trade-open spawn wait, the stock cooldown and the reconcile hand-off are gone.
- **Arrival refresh:** the peer's `xrr_on_object_net_spawn` refreshes the panel when an
  inventory item spawns inside the container or trader opened last (`xrr_note_open_partner`, set by
  the open and stock requests). The parent is read from the CSE.
- **Host item-state voice:**
  - `host_voices_item` = own ∪ box/corpse ∪ companion ∪ `xrr_npc_ruck_item`. It serves the
    addon, upgrade, uses and parts-resync arms, and condition when `discrete`.
  - `xrr_on_item_ammo_set` is called from `CScriptGameObject::SetAmmoElapsed` and from a
    `cast_Weapon():SetAmmoElapsed` wrapper in `WeaponAK74.cpp`. It covers the ground world-channel
    weapons, box/corpse-held and NPC-ruck items, and is host only.
- **Restate:** `xrr_restate_item_to_sender` (`xr/sync/xrr_item_facts_host.cpp`), with the move
  encoder factored out of `broadcast_item_move`.
  - It is called for NoEntity or Collision at take, detach, unload, disassemble and the buy (via
    `xrr_item_resolve_diverged`).
  - It is called at drop, put and sell when an entity exists at the id. An absent id there is
    still the lease promote.
  - `xrr_retire_phantom_intent` is deleted.
- **Mags Redux:** `host_settle(objs…)` marks each touched object dirty, and re-voices a
  surviving ammo box's count through `XrrAlife():SetAmmoCount`.
- **Deleted:**
  - the reconcile and its helpers, the chunking, the corpse broadcast, S8, S9, and the
    `npc_full_list` path;
  - `XrrNpcInventoryQueue` (its files and project entries), and the `npc_inventory_pending` term;
  - the `BroadcastContainerContents` binding.
- **Docs:** `xrr_gns_lane_separation.md` drops the old message from its bulk class and lists the
  reply's ordering dependency. `xrr_container_sync_split.md` is left as the record it is.

**Review of the diff** (`side-session-notes/…/N_review_7b3_diff.md`; no must-fix). Applied:
- S2: the 0.01 condition cap is section-fingerprinted. Trader restocks recycle ids, and a new
  item's first value must go out.
- S1: the stash anchor never claims an id held by a saveable (static) box.
- S3: a parked gift sets the send-to-peer transfer mark.
- Nits: stale reconcile comments and the mirror-weapon log line; an xrRazom marker on the engine
  edit; an `is_host` bail in the reply handler.

**Known residuals (by design or deferred):**
- L1: a phantom item on the peer is no longer swept on open; the restate fixes it only when the
  peer acts on it.
- L2: a host se var write on an item held **offline** on the host never leaves the host (the parts
  resync needs a live or ground item). The old offline-box snapshot shipped it. No mod known to do
  this.
- N5/N6: the open-partner id stays set after the panel closes (a no-op refresh), and a long spawn
  trickle delays the panel refresh until 400 ms after the last item.
- N7: the online-parent row branch does not check that a nested child's parent survived its
  claim; unchanged from before.

**Sessions** (logs in `xrr-logs/2026-10-21-stage7b3-{A,B,C}`; C analysed in
`side-session-notes/…/O_session_c_analysis.md`):
- **A** (a short join): two trades opened cleanly. The peer later crashed on quit inside vanilla
  Lua teardown (`CGameObject::net_Destroy` → `CScriptStorage::object` → `lua_next` keyindex during
  `net_Stop`). No 7b-3 code is on that path, and it did not recur in B or C.
- **B** (a restock check): Ashot's restock went out as 845 rows. The host deferred the reply until
  converged, the peer created exactly 845 items in the trader, and the reply landed after the
  last row. No duplicates. This is the 7b-2 session A defect, fixed.
- **C** (3.5 h with a second player, 19 load segments across 9 levels, 4 host save loads):
  - 72 of 72 container replies (27 boxes, 32 corpses, 13 traders) and 13 of 13 trade opens.
  - Zero mints, claim refusals, reconciles or expired props.
  - Treasure stashes cleaned their map spot 10 times.
  - 4,030 creation rows were applied, apart from the expected drops.
  - Both machines closed cleanly. The player reported no problems.
- **Found in C:**
  - **P1 (moved to 7c):** the peer's debris and unsaved physics prop copies outlive their level.
    `spawn_world_object` sets `flCanSave FALSE`, but a physics skeleton's `can_save()` reads only
    `flNotSave` (`xrServer_Objects_ALife.cpp:813, 1318`). The copy survives the peer's
    level-change save and squats ids the host recycles. The claim evicted 14 such squatters in C,
    so no item was lost.
  - **P2 (must not be lost):** at every join and host reload, `ITEM_STATE` arrives for items whose
    row has not landed yet and is refused. That was 2,209 in C, about 400 per host reload. 7b-3
    widened it: NPC-held condition, and the ammo hook's new `0x104` mask (78). The fix is the
    deferred per-id STATE parking (7b-2's S6), replayed when the row lands. It is the next item
    after 7c's scope is settled.
  - **P3 (not connect-spawn):** `xrr_patch_task_guards.script` logs a multifetch description
    failure with no rate limit (2,665 lines on the peer). Whether the peer's PDA text was wrong
    is unverified.

#### Stage 7c, checked against the code (2026-10-21, plan, not built)

**Status:** approved 2026-10-21 with both decisions as recommended; being built. Checked against
f7ab896e6 by three read-only
investigations: `side-session-notes/…/stage7c/P_helis.md`, `Q_debris.md` and `R_stash_beds.md`.
Their key claims were re-checked in the code. An adversarial review (`stage7c/S_review_7c_plan.md`)
found no must-fix; its 6 should-fix items and the useful nits are folded in below. Protocol 141.

**What 7c is now.** The sketch had four items: helis to rows, debris in the cut, a release-only
`HELI_REMOVE`, and the stash-anchor wait. 7b-3's session C added P1. The check changed two of
these:
- **Helis go onto rows**, and two messages are deleted rather than reworked.
- **Debris stays off rows.** P1 is the one fix it needs.
- **Beds join rows**, which the stash-anchor change makes possible.
- **The stash anchor stops creating anything.** That also closes a latent 7b-3 regression.

##### Helis onto rows

**Why it fits** [checked]:
- A heli is born with `flSwitchOffline FALSE` (`xrServer_Objects_ALife.cpp:1790-1792`). The
  a-life switch onlines such an object at any range while its level is current, and never offlines
  it by distance (`alife_dynamic_object.cpp:170-176`).
- Peers always share the host's level, and a heli never changes level (`used_ai_locations()` is
  false). So a heli row on the peer comes online and goes offline exactly when the host's does.
  Creatures needed model B because this is not true for them.
- On the peer every heli is already a passive mirror (`xrr_on_heli_spawn`), driven by
  `HELI_STATE`. Until the first state arrives it hovers at the row pose; it never flies its own
  path.

**Change:**
1. **The cut and the drain:** delete the heli arm of `filter_root` (`xr/sync/xrr_world_rows.cpp:127`)
   and its `FilterStat` field. The creation drain reuses the same filter, so both move at once.
   - A destroyed hull carries `flNotSave` and drops out on its own. Its debris stays off rows, so a
     joiner after the explosion sees neither hull nor wreck; that is a cosmetic residual (below).
   - Helis join the row-owned set with no new code, which answers the open question of why
     `host_owns()` excluded them: they had no peer-side id set.
2. **Delete `HELI_SPAWN`:** its table row, `build_heli_spawn`, the send in `xrr_on_heli_spawn`,
   `xrr_handle_heli_spawn` and its dispatch case. Also delete the join replay
   (`xrr_send_join_helis`, `XrrJoinSync::helis`, and its call in `xrr_player_manager.cpp`).
3. **Delete `HELI_REMOVE`, not "make it release-only":** its table row, the send in `net_Destroy`,
   the handler and the dispatch case.
   - The release voice takes over: delete the heli line in `owned_by_another_channel`
     (`xr/sync/xrr_world_seed.cpp:28`), exactly as beds are deleted below. After 7c there is no
     separate heli channel, and a special release term would be a second source of truth. The
     existing seed arm then voices online and offline heli releases.
   - EXPLODE (`HELI_LIFECYCLE`) and the release travel on one ordered connection, so the explosion
     always lands first.
   - The peer's `STATIC_RELEASED` handler forgets the heli's interpolation state (`s_snaps`,
     `s_pending`). Otherwise a stale pending EXPLODE fires on a recycled id. This is the one piece
     of `xrr_handle_heli_remove` that must survive. The peer's `xrr_on_heli_spawn` clears both too,
     so a late unreliable `HELI_STATE` cannot leave a recycled id dead.
4. **Death as state, not a join edge:**
   - A heli's save holds no health or state, and `net_Spawn` resets it alive, which is vanilla
     load parity. So a joiner learns a hull is dead only from the stream.
   - `HELI_STATE` already carries `dead` as bit 0, and the peer ignores it. The peer applies it
     like `flaming`, through the idempotent `MirrorVisualDeath`.
   - The join DEATH replay and the `HELI_LIFECYCLE` DEATH arm then go. EXPLODE stays an edge.
5. **The mirror predicate:** `xrr_is_mirror_heli` becomes `xrr_is_peer_session()`, instead of a
   cache written at `net_Spawn`. The cache is cleared at `LOAD_LEVEL` receipt
   (`xr/net/xrr_rpc_join.cpp:561`), before the old level unloads, so an old-level heli briefly
   counts as host-owned. That defect exists today.
6. **The peer's heli binder runs no logic.**
   - Rows carry a heli's all.spawn custom data, which today's `HELI_SPAWN` copy (a bare section
     spawn) never had. So `bind_heli` would now set `is_story_heli` and run `xr_logic` on the peer.
     Story-heli logic fires effects such as `pri_a28_heli_1.ltx`'s `spawn_object` and a
     self-latching info portion, the self-latch class `xrr_patch_quest_story_effects.script`
     already describes.
   - Sim helis would also run their `heli_alife` registration against the peer's smart copy.
   - So on the peer `heli_binder` skips `xr_logic` and the sim registration in `update`,
     `net_spawn` and `net_destroy`. This is one wrapper in `xrr_patch_common.script`, which already
     patches `heli_binder.on_hit`. The mirror is driven by `HELI_STATE`, and its scheme outputs
     are gated setters anyway.

**Keep:** `HELI_STATE`, `HELI_LIFECYCLE` EXPLODE, `PEER_HELI_HIT`, the host tick, and every mirror
gate in `Helicopter*.cpp`.

**Risks:**
- A heli the host pins offline without releasing it (a script `safe_release`) stays frozen on the
  peer until the release arrives (a frame or two). It also freezes during the host's level-change
  window, as today.
- A host `set_switch_online` on a heli is not replicated; the old online-edge spawn covered it.
  Vanilla does it only through `safe_release`.
- The cut's refresh runs the host heli binder's Lua save; an error there is fatal in Release, the
  same exposure as any save.
- A runtime heli row waits out the peer's 120-frame post-load settle (about 15 s on GAMMA).

##### Debris: P1, and no rows

**Why debris does not go onto rows** [checked]. The host decides per piece whether break debris is
saved, and only later:
- `NotificatePart` gives a piece `SetAutoRemove` (timer plus client `flNotSave`) only if its
  visual has an autoremove section.
- The mark reaches the CSE only at the next `ClientSave`.
- A creation row is written before that decision, so a timed piece would arrive as a saveable
  record, which is P1 again on rows.
- The row's `source_id` would also hide the piece on the peer, whose hull copy still waits for
  its parts.
- Split copies would need `flSpawnCopy` stripped and a per-index `split_bone`.

That is three per-class patches for a cosmetic object that lives 60–120 s. Vanilla MP treats debris
the same way: a broadcast spawn, never persisted.

**Change:**
1. **P1:** `spawn_world_object` sets `CSE_PHSkeleton::flNotSave` on the peer's copy before
   `add_online`.
   - The spawn packet carries `_flags` into the client object, and `ClientSave` writes them back.
     So the copy drops out of the peer's level-change save, as the host's timed piece does.
   - `flCanSave FALSE` stays for lamps: `HangingLamp` reads that flag, while every physics class
     reads `flNotSave`.
   - No peer timer: the host's timed destroy already reaches the peer as `WORLD_OBJECT_REMOVE`
     (session C reused 11 debris ids cleanly 53–93 s after the break).
2. Correct the `xrr_is_break_spawn_debris` comment, which assumes host debris is always unsaved.

**Struck from the plan:**
- "debris in the cut" and its 7c test;
- 7b-2's "move `split_bone` into the row";
- the "verify the split bone's lifetime" item. It is verified: copies are registered in one split
  loop and pop their bones first in, first out at `net_Spawn`, so a drain a tick later would read
  the wrong bone.

**Not fixed (cosmetic):**
- A peer that joins after a break sees the crate gone but no pieces. The same holds for a heli
  that exploded before the join: no hull, no wreck.
- A rare permanent piece (no autoremove section) leaves the peer at its level change and comes
  back at the next rejoin.

##### Beds and the stash anchor

**What is wrong today** [checked]:
1. **The anchor's link test is box-only** (`xr/sync/xrr_pda_stash.cpp:111-117`). Any other entity
   at the host id falls through to `xrr_claim_host_id`, which releases it, and the peer then spawns
   an unsaved copy at the spot.
   - Item-anchored treasure spots exist: the October logs materialized `wpn_glock` and `powder_1`
     this way before the cut.
   - Since 7b-3 that path would evict the real item. It has not fired since the claim landed, but
     it is a **latent 7b-3 regression**.
2. **Beds never ride rows.** `xrr_is_sleep_deployable_section` keeps `ph_tent` and `ph_sleepbag`
   out of the cut, the creation rows, the world-object channel and the seed's release test.
   - So the peer always creates a bed from the stash spot, marked `flCanSave FALSE`. A physics
     prop ignores that flag, so the copy survives the peer's level-change save: P1's class.
   - An online release that skips the Lua spot removal sends nothing at all.
3. **The spot always reaches a peer before the row** of a deployed stash. The host sends the spot
   synchronously inside the deploy's Lua call, while the row is only queued for the next drain. A
   bare lookup would miss, so the anchor needs a short wait.

Peer-deployed stashes and beds already comply with identity-or-nothing: the host creates them at its
own id, and the row follows.

**Change:**
1. **Beds onto rows:** delete `xrr_is_sleep_deployable_section`, its three call sites, and
   `FilterStat::beds`.
   - Beds then come with the host's flags through the cut and creation rows, and leave through the
     ordinary release voices.
   - Keep `is_bed_section`: it is the separate rule that only deployed beds get a synced sleep
     spot.
2. **The anchor becomes "link or wait":**
   - Link means the same id and the same section, of any class, with no class test.
   - An add that does not resolve is parked and retried from `XrrPdaSync::update`.
   - **No deadline:** the park lives until `apply_remove`, a release of that id, or `stash_clear`.
     A 10 s deadline would expire inside the peer's ~15 s post-load settle. A bed deployed then
     would lose its marker for good, and the peer could not pack it up (`peer_packup` needs
     `StashHostId`).
   - The peer never spawns or claims a stash object.
   - `SetSerializable` follows whether the peer saves the anchor. An item in a mirror's inventory
     is not saved, so its spot is.
3. **The host's join bulk drops stale spots.** A destroyed bed's spot is removed in C++ and skips
   the Lua seam, so `s_host_known` keeps it, and `emit_stash_join_bulk` would re-send it to every
   joiner. The bulk skips and erases an entry whose entity is gone or whose section changed.
4. **Delete:**
   - the spawn half of `resolve_or_spawn_stash_anchor`, the static-box guard and the claim call;
   - the `flCanSave` write and the "materialized" log;
   - `peer_owned_anchor`, `spawned_fresh`, and their `SetSerializable` branch;
   - the anchor releases in `apply_remove`. The host's release voice and the entity's own
     `on_unregister` already remove the entity and its marker; verify this while building.
5. **Keep:** `s_tracked`, the backpack hand-back's `s_pending_removal`, hints,
   `JOIN_STASH_SPOTS`, and the Lua pack-up patches.

**Stale comments to fix while building:** `xr/net/xrr_msg_table.h` (the heli rows), `xr/sync/xrr_heli_sync.cpp:31`,
`xr/sync/xrr_entity_release.cpp:141-142`, `xr/sync/xrr_creation_rows.cpp:512-513`,
`xr/sync/xrr_pda_stash.cpp` (the materialize and "stash channel owns beds" comments),
`xr/sync/xrr_world_objects.cpp:37-38`, `xr/sync/xrr_world_seed.h:17`.

##### Order, wire, tests

- **Build order:** helis, then debris, then beds and the anchor. Check-cpp, then one build and one
  session.
- **Wire:** protocol 141, because the dead bit changes what `HELI_STATE` means to a peer. Deleting
  the two table rows already changes the fingerprint, which refuses a mixed build on its own.

**Decisions for the user** (recommendation first):
1. **Debris stays off rows**, so a joiner sees no pieces from a break that happened before the
   join. The alternative carries online debris in the cut only, which needs a cut-only filter
   exception.
2. **The mirror-heli predicate fix rides along.** It is one function and an existing defect.
   The alternative files it separately.

**Tests (7c).** Every run: no `vs local physic_destroyable_object` collisions, and no new peer Lua
errors from `bind_heli` or `heli_alife`.

| Run | Expect |
|---|---|
| **Helis** | |
| A peer joins with a heli on the level (Jupiter, or Agroprom's smart-terrain helis) | The peer has one heli, flying as the host's; peer log `[creation]` or cut row for its id |
| A heli is on a level neither player is on at the join; both travel there | One heli, from the cut's row |
| A heli is destroyed while the peer watches | The wreck explodes once on the peer; the hull is released (`STATIC_RELEASED` for its id) |
| A peer joins while a shot-down heli is still falling | The joiner sees it as dead (dead bit) |
| A peer joins after a heli exploded | No hull and no wreck: the accepted residual |
| The host leaves the heli's level and comes back, with the peer along | One heli on return, never two, never frozen |
| A host save-load with a heli online | One heli on the peer after the rejoin |
| A smart-terrain heli respawns (or `alife_create` one from the host console) | It appears on the peer through a creation row |
| A story heli with `[logic]`, if a GAMMA level has one | Its scheme effects run on the host only |
| **Debris** | |
| Break crates, then the host changes level and returns with the peer | 0 collision lines; `xrr_goto <piece id>` on the peer prints that no object is there |
| Break crates and wait 2 min | The pieces vanish on both. A piece that survives on the host identifies the permanent class |
| A splitting breakable, and a lamp | As before |
| **Beds and stashes** | |
| The host and the peer each deploy a tent, a sleepbag and a backpack stash, then each packs up | Present, openable and sleepable on both; gone on both after pack-up |
| The host deploys a tent on another level, then a peer joins and travels there | The tent is there (rows) and its marker links to it |
| The host deploys a tent within ~15 s after a peer's load | The marker parks, then links when the row lands; the peer can pack it up |
| A peer-deployed stash, then a level change and back | Still there, marker linked |
| Shoot a deployed tent on the host, then a peer joins | Destroyed on both; the joiner gets no spot for it |
| A static PDA treasure | Linked as before |
| **All** | |
| Solo, and host with no peers | Unchanged |

#### Stage 7c, as built (2026-10-21, tested in-game, session A)

Built as planned above. Protocol 141.

**Session A** (logs in `xrr-logs/2026-10-22-stage7c-A`; host save loads, peer rejoins, travel to
Agroprom and Marsh):
- **Helis:** 28480, 29155 and 28916 came online on both machines from their rows, and a respawned
  `simulation_helicopter_weak` reached the peer as a creation row. The user shot helis down,
  including during the peer's load; each went down on the peer side. No heli script error on
  either machine.
- **Debris:** 0 `vs local physic_destroyable_object` collisions on the peer (14 in 7b-3's session C).
- **Beds and stashes:** all 8 deploys by both players (3 backpacks, 3 tents, 2 sleeping bags)
  parked their spot, linked it a few milliseconds later when the row landed, and lost the marker
  at pack-up, after the host's `STATIC_RELEASED`. 0 peer-created anchors. Static PDA stashes linked
  as before.
- **No new warning class.** 491 `ItemState … refused` lines are P2.

- **Helis:**
  - The heli arms are gone from `filter_root` (`xr/sync/xrr_world_rows.cpp`) and from
    `owned_by_another_channel` (`xr/sync/xrr_world_seed.cpp`).
  - `HELI_SPAWN`, `HELI_REMOVE` and the join replay are deleted, along with the host's DEATH send
    (`Helicopter2.cpp`, back to vanilla).
  - `xr/sync/xrr_heli_sync.cpp`:
    - `s_helis` is a plain id set;
    - `xrr_is_mirror_heli` is `xrr_is_peer_session()`;
    - the dead bit sets a pending DEATH that does not override a pending EXPLODE;
    - the lifecycle reader takes EXPLODE only;
    - `xrr_heli_forget` is called from `STATIC_RELEASED`, from the peer's `net_Spawn` and from
      `net_Destroy`.
  - `xrr_is_world_object_se` still excludes helis: rows and `HELI_STATE` cover them, and a wrecked
    hull is no prop.
  - **Binder mute** (`patch_peer_heli_binder`, `xrr_patch_common.script`): on the peer it sets
    `is_story_heli`, `initialized` and `st.immortal` before vanilla's `net_spawn`. Vanilla's own
    guards then skip `xr_logic`, the smart-terrain setup, `heli_alife` and `check_health`'s death.
- **Debris:** `spawn_world_object` sets `CSE_PHSkeleton::flNotSave` on the peer's copy.
- **Beds and stashes:**
  - `xrr_is_sleep_deployable_section` is deleted with its three call sites and `FilterStat::beds`.
  - **The anchor** (`xr/sync/xrr_pda_stash.cpp`): `anchor_held` checks the same id and section. An
    add that misses goes to `s_parked_adds`, retried by `detail::stash_tick` from
    `XrrPdaSync::update` and dropped by `apply_remove` or `stash_clear`. The marker is serializable
    iff the anchor and its parents save. `apply_remove` removes the marker only, and keeps the
    backpack hand-back.
  - **The host's `emit_stash_join_bulk`** prunes entries whose object is gone or changed section.
  - `stash_peer_anchor` is deleted; a hint names the host id directly.

**Review of the diff** (`stage7c/T_review_7c_diff.md`; no must-fix). Applied:
- T2: a hint for a parked spot updates the parked add instead of being dropped.
- T3 + T4: `XrrPdaSync::forget_stash_object` runs on every release (`xrr_on_alife_entity_release`),
  on `STATIC_RELEASED` and on `ITEM_REMOVE`. A park never waits for, or links to, a recycled
  id, and the host forgets a spot the engine dropped past the Lua seam.
- Stale comments in `Helicopter.cpp`, `Helicopter2.cpp`, `xrr_heli_sync.cpp` and
  `xrr_alife_teleport.h`; two unused includes.

**Known residuals:**
- T1: a quest spot on an item an NPC carries loses its marker on the peer when that item is
  released there; it comes back at the next join.
- N6: at session end, peer helis stop being mirrors at once and run their own movement briefly
  (cosmetic).
- N7: on the peer's release of a heli assigned to a smart terrain, `se_heli:on_unregister` may
  run one `xr_logic` setup (likely benign).
- An online peer heli has never been tested under a host teleport.

#### Stage P2, checked against the code (2026-10-22, plan, not built)

**Status:** planned; no code until the user approves. Checked against 2550747ab by a log census
(`side-session-notes/…/p2/U_state_refusal_census.md`) and a code investigation
(`p2/V_state_parking_design.md`). Their key claims were re-checked in the code. An adversarial
review (`p2/W_review_p2_plan.md`) confirmed the reach rule and cut the rest back; see "What to
build". No protocol change.

**The problem.** The peer refuses an `ITEM_STATE` for an item it holds no entity for: 2,209 in
7b-3's session C, 491 in 7c's session A.

**What the check found.** P2 was filed as "park every refused STATE per id and replay it when the
row lands". That is the wrong fix for almost all of them.
- **Every refusal falls in the first 9 s after a peer's world-ready.** None happen in play.
  - **All of them come before the host's avatar spawns on the peer.**
  - The census counts are exact: the refused lines are not budgeted.
- **There are two classes, and they need opposite fixes.** Wire order decides which is which:
  - There is one ordered reliable stream, and only `PLAYER_STATE` and `JOIN_PRE_COMPLETE` jump
    the queue.
  - The host holds back STATE while an item's creation row is queued (`item_state_target`).
  - Rows and live snapshots carry values read from the live object at write time.

**Class A, almost all: STATE sent before the item's carrier. Fix it on the host.**
- **The cause.** `send_item_state` sends with `XrrReach::World` (`xr/sync/xrr_item_facts_host.cpp:421`).
  - A peer is world-subscribed from the cut on, but then holds only cut rows and creation rows.
    Neither carries an item whose root is the actor, a creature, an avatar or a squad.
  - Those items arrive only at `CLIENT_READY`: creature children with the join bulk (re-saved
    live), player items with the join `ITEM_SPAWN` (a live snapshot).
- **So such a STATE can never land, and what follows already holds a newer value.**
  - Most are the host actor's own inventory: remaining uses of eatables, refused again at every
    reload (about 75% in 7c's session A, 42–50% in session C). The rest are NPC-held condition
    and ammo.
  - Parking them would regress items. Example: an NPC's rifle reports 30 rounds at spawn and
    fires, and the join bulk carries 12; a parked replay would put 30 back.
- **Fix:** an item-state fact goes with `XrrReach::Ready` when the item's root is one the rows skip
  (`xrr_world_rows_skips_root`), and with `World` otherwise.
  - The root is found by walking `ID_Parent` through `xrr_server_entity`. A missing parent means
    Ready.
  - This applies to both `send_item_state` and `xrr_forward_item_state`.
  - It is vanilla MP's rule: a client gets updates for an object only after it has the object.
    The existing `Ready` reach already says a joining peer must not get deltas ahead of its bulk
    snapshot.
  - A root that is not a dynamic object goes `World`.
- **Checked by the review:**
  - `sync_join_all` marks the peer ready (`xr/player/xrr_player_manager.cpp:95`) before it sends
    the player items and the creature bulk.
  - Creature online-edge rows go to Ready peers only.
  - A host transition clears ready for every peer, and a save load clears ready and world.
  - When the host's avatar is not up yet, the join item spawn parks, and later STATEs merge into it
    (`merge_into_parked`).
  - So a Ready-reach STATE never lands ahead of its carrier, except in two harmless cases:
    - one sent between the ready mark and its carrier in the same call (the carrier is newer);
    - children of a creature row over the size cap, which no row ever carries (an existing
      hole).

**Class B, a few dozen: STATE behind a creation row still parked on the peer. Fix it on the peer.**
This is 7b-2's residual S6 and the peer half of N4.
- **Seen in session C:** id 6102 had its SE_DATA and ATTACHED states refused at 02:41:06.6, and
  its parked entry landed at 07.3. The STATE was lost.
- **Why these are safe to replay:** they are newer than the row, since the host sent them only
  after the row had left. So replaying them is correct.
  - One rare exception: an older child swept into a pending root's row.
- **The per-entry park, as designed (deferred, see "What to build"):** in
  `xrr_handle_item_state`, before the refusal: if a parked creation entry holds the
  id, and the local tenant is not that row's object (no entity, or a different section), append
  the raw STATE payload to that entry, in arrival order.
  - This is one early branch, plus a list on `ParkedEntry`.
  - The section check also stops a squatter being evicted during a claim wait from wrongly
    taking the STATE, as it does today.
- **Replay:** when the entry is done, only for the ids it registered or spawned itself. Each
  payload goes back through `xrr_handle_item_state` in order, so the newest wins and the existing
  FIXED, client-flags and pending-props paths are reused.
  - Facts for an id the entry found "already held" are dropped: that copy came from another
    carrier, which may be newer.
- **Lifetime:** the facts go with their entry when it lands, expires or is dropped (`peer_forget`,
  `peer_drop_pending`), and per id on `ITEM_REMOVE` / `STATIC_RELEASED`.
- **Not a register-object replay:** that seam fires before the row's own se blob and flags are
  applied, so the row would overwrite the replay.

**Gap G1 (deferred): apply to an entity with no client object yet.**
- **The gap:** `xrr_apply_item_state` on such an entity writes only the CSE fields and merges
  into an *existing* pending-props entry.
  - Client-only fields (remaining uses in `client_data`, GL rounds) are counted "applied" and
    lost.
  - An item spawned into an online parent already has its client spawn packet written, so even
    the CSE fields miss it.
- **Not** a pending-props entry built from a full CSE snapshot. Its `attached=false` would switch
  off a mirror NPC's torch through `apply_to`, and on the peer `xrr_defer_item_props` replaces a
  richer `ITEM_SPAWN` snapshot. The review's mechanism is below.

**Census:** count parked, replayed and dropped facts at the park and replay sites, not inside the
re-entered handler, or every replay counts twice.

**What the review changed:**
- **G1 has no mechanism as written.**
  - `XrrItemSnapshot::apply_to` has no field mask: it always sets condition, rewrites the
    magazine and sets attached (`xr/sync/xrr_item_snapshot.cpp:177, 220, 305`).
  - A new entry "for the named fields only" would reset condition to 100%, empty magazines and
    switch torches off.
  - A real fix needs a field mask on `PendingItemProps`, and must key on whether the CSE is online,
    as `apply_item_pinned` does, not on a client-only bit.
  - G1 is also a gap in live play, not only in P2's replay: session C has a STATE applied 0.1 s after
    a `created online`. So it leaves P2.
- **Every logged class-B loss is the peer's precache hold.**
  - Each entry landed in the frame the host's avatar spawned, under an NPC record the peer already
    held offline. `peer_tick` waited only on `!world_ready()`.
  - Two simpler fixes compete with the per-entry park:
    - applying, during precache, an entry whose parent is a held offline record (creature rows
      already register children then);
    - the park itself.
  - The evidence is a few dozen SE_DATA and ATTACHED facts per session.
- **If the park is ever built:** its branch sits above the `INV_F_FIXED` early return, or pins stay
  refused. Its replay must bypass the branch. It needs a section per row and the set of landed ids.

**What to build** (P2 now):
1. **The host reach rule** above, which removes almost all of the refusals.
2. **One diagnostic:** a peer log line, budgeted, for each STATE applied to an entity with no
   client object (the G1 case), and the existing refused census.

**Then decide from the next session's census:**
- whether class B needs the precache relaxation or the park;
- whether G1 needs the field-masked props.

**As built (uncommitted, not yet tested in-game):**
- **Host:** `item_state_reach` in `xr/sync/xrr_item_facts_host.cpp`. It is called from
  `send_item_state`, which both the broadcast and the forwarded path use.
- **Peer:** `xrr_handle_item_state` counts and logs, budgeted at 40 lines, each STATE that is
  applied to an online CSE with no live client object.
  - The log says `-> applied, no client object`.
  - The census line gains `no client object=N`.
- check-cpp is clean.

**Session A (GAMMA, Agroprom; a join, three peer reloads, NPC kills during the peer's loads;
logs `xrr-logs/2026-10-22-p2-A-snapshot`, read while both games ran):**
- **Refusals:** 8 in four loads, down from 491 in 7c's session A.
  - All are class B, and all fall between `JOIN_PRE_COMPLETE` and `world ready`: the precache
    hold.
  - Each id's creation row landed 0.4–0.75 s later.
  - What was lost: `SE_DATA` on three ammo boxes looted from a corpse during the load, and
    `SE_DATA` + `ATTACHED` on an NPC's `sigaret_for_nps`.
- **No client object:** 2, both `SE_DATA` on a ground weapon during a load. For one of them a
  condition STATE applied normally 0.17 s later.
- **Errors:** no FATAL. The two host `RELIABLE SEND FAILED` lines fall in the peer's disconnect
  millisecond.
- **Verdict:** the census is too small to justify the per-entry park or G1's field mask now. Both
  stay deferred.

**Not built:**
- a generic per-id park;
- a replay from `register_object` or `net_Spawn`;
- host sequence numbers.

**Optional follow-up:** `ITEM_MOVE` could use the same per-entry list and delete
`creationrows::peer_parked` and the MOVE branches that wait on it, leaving one mechanism instead of
two.

**Open, outside P2:**
- **N4's host half:** when the drain skips a queued row, the STATE held back for it is never sent.
  No session shows it.
- **Joiners and attached props:** creature rows carry no attach tail, so a torch lit before a
  join may stay off for the joiner.
- **The cut's deferred item se blobs** may overwrite an `SE_DATA` applied in the first live frames.
- **A ground `ITEM_SPAWN` on a claim wait** is dropped rather than parked.
- **A host-actor item put into a box between the cut and ready** may be lost on the joiner: the box
  row has no such child, and the move arrives before the item exists. No session shows it.

**Tests (P2).**

| Run | Expect |
|---|---|
| A fresh join, two host reloads, and a level transition, with eatables and partly used items in the host's inventory | `ItemState … refused` drops to the tens (was ~400 per reload); what remains is class B |
| The host uses its own eatables and drops a used one after the join | The peer's copy of the dropped item shows the host's remaining uses |
| A ground or box item changed (eaten from, condition changed) while a peer loads | The loading peer gets it (World reach still covers non-skipped roots) |
| NPC items change during a peer's transition load (a fight nearby) | No refusals after the peer is ready |
| Two peers, one gives the other a used item | Uses match on all three (the forwarded STATE path) |
| Solo, and host with no peers | Unchanged |

The diagnostic line and the refused census in that session decide the class-B and G1 follow-ups.

#### Pre-PR cleanups, checked against the code (2026-10-22, approved and built)

**Status:** approved and built, not yet tested in-game (see "As built" at the end). Five follow-ups named by stage 5 and P2,
checked against d36e172fb before the branch's PR by four investigations
(`side-session-notes/…/A`–`D`) and an adversarial review (`E_review_plan.md`), whose findings are
folded in below.

##### C1: the join emit moves into C++

**Today.** `handle_client_ready` (`xr/net/xrr_rpc_join.cpp:1070-1082`) pushes 12 arguments and
calls Lua `OnClientReady` (`xrr_net_server.script:58`). That callback:
- logs the arguments, and keeps `player_nicknames` and `player_ready` (both Lua-only; `player_ready`
  is read again by `OnPlayerDisconnected`);
- shows the "X joined" tip on a first join;
- calls `XrrPlayers():EmitJoinSyncTo` → `xrr_proxy_emit_join_sync_to` (C++);
- calls `xrr_patch_restrictor_logic.replay_sounds` (Lua, reads `xr_sound` tables);
- calls `XrrPlayers():SpawnPeerProxy` → `xrr_proxy_spawn` (C++), with the same arguments C++ pushed;
- starts the two radio rebroadcast timers (Lua).

Two of its steps are C++ → Lua → C++ round trips, and the emit is the only source of creatures at a
join. Besides the CLAUDE.md rule, the round trip is fragile:
- a Lua error before the emit skips it;
- `xrr_net_client.script:938` installs a no-op `_G.OnClientReady` "before the real one loads", so
  the host's join depends on `xrr_net_server` loading after it. If the order flips, the host emits
  nothing and logs nothing.

**Change.**
- `handle_client_ready` calls `xrr_proxy_emit_join_sync_to`, then `xrr_proxy_spawn`, itself, in
  that order, before the Lua call. Nothing else changes order on the wire: the emit still precedes
  the avatar, and `JOIN_BULK_COMPLETE` still follows both.
- `replay_sounds` now runs after the avatar spawn instead of before it. Its effects target replicated
  NPCs and restrictors, never the avatar, so the order does not matter.
- `OnClientReady` keeps only Lua's own work: the two tables, the tip, `replay_sounds` and the radio
  timers. The call drops from 12 arguments to 2, `(player_netid, nickname)`, and Lua's nickname
  fallback goes: C++ always pushes a string. The argument log moves into C++ and keeps its
  `[xrRazom][Server] Client ready: id=` prefix.
- The no-op stub at `xrr_net_client.script:937-938` is deleted. `xrr_lua_call_safe` already returns
  quietly when the global is missing, and the stub could only hide the real handler.
- The `EmitJoinSyncTo` and `SpawnPeerProxy` bindings are deleted. No other caller exists in `src/`,
  the repo scripts, `3rd party mods/` or the GAMMA mod set. Their mentions go too:
  `docs/guides/lua_api.md:404-405`, `docs/mt/96_join_levelload_vs_mt_loader.md:65` and
  `docs/designs/session/xrr_join_notify_and_ready_barrier.md:90`.
- The comments at `xrr_rpc_join.cpp:1084` and `:1096` that name `OnClientReady` as the emitter are
  corrected.
- **GAMMA test note:** the MO2 mod `xrRazom Co-op (FOMOD test)` carries an old
  `xrr_net_server.script` that calls both bindings. The top-priority xrRazom mod overrides it. If it
  ever won, its callback would stop at the first nil method, losing the sounds and radio replay; the
  emit and the avatar would be unaffected.

**Size:** about 30 lines changed.

##### C2: `MirrorRegistry` stays (rejected, no code)

Investigation: `side-session-notes/…/A_mirror_registry.md`.

**What the class holds.** Three membership sets: `m_client_ids` (mirrors and avatars),
`m_corpse_ids` and `m_never_onlined`. Everything else is peer live state and queues: the spawn and
setup queues, weapon, torch, prop and detector state, script anims, deferred `PLAYER_EQUIPPED`, the
grenade queue, goodwill and the AI edge caches. The `mirrors()` accessor has 95 call sites in 25
files, and the engine calls the mirror predicates 57 times.

**Membership cannot be derived from the alife registry.** The candidate rule was "peer session, a
creature CSE, not the actor, not an avatar, not a task shadow". It fails five ways:
1. **Avatars are members on both machines.** `register_player_dummy` adds them
   (`xr/net/xrr_net_manager.cpp:991`), and the host calls it at proxy spawn. So
   `xrr_is_mirror_npc(avatar)` is true on the host, and `Bolt.cpp:34`, `Missile.cpp:206, 610`,
   `ShootingObject.cpp:458`, `Explosive.cpp:419, 780` and `entity_alive.cpp:223` rely on it: an
   avatar's throw, shot or condition loss must not act on the host a second time.
2. **Task shadows look exactly like adopted rows.** `lua_alife_pin_shadow`
   (`xr/net/xrr_net_script.cpp:817-824`) sets the same two flags as `adopt_row`. A derived rule
   would count shadows as host-owned, refuse their release and leak them.
3. **The corpse edge is an event.** `move_to_dead` runs before `Die()` (`xr/net/xrr_rpc_alife.cpp:186-189`),
   and `xrr_on_entity_die` relies on that to not echo `PEER_NPC_KILLED`. A rule that reads "dead" off
   the CSE turns true only after `Die()`, so every host kill would echo back.
4. **Teardown.** `xrr_is_peer_session()` turns false in `end_session`, before `remove_objects`
   destroys the level's objects (on quit, `EndSession` runs before the original quit,
   `xrr_menu.script:206-213`; the exact frame gap was not measured). The sets are cleared only in
   `on_level_objects_removed`. If the mirror check went false in that window, the AI planner, sight
   manager and monster controls would run on mirrors that nothing drives, which the code's own
   comments name as a crash (`CustomMonster.cpp:367`, `ai_stalker.cpp:1024`,
   `base_monster.cpp:355-399`).
5. **Cost.** A live mirror asks 10–15 times a frame, and `GameObject.cpp:1126` asks on every
   object's scheduled update, on the host and in single player too. A derived rule is an a-life
   `std::map` find over 30–60k GAMMA objects plus a cast, against a hash probe today. That is slower,
   but the four reasons above decide it.

**Where the real duplication is.** Not the membership set, but "is this id host-owned?".
`host_owns` (`xr/sync/xrr_entity_release.cpp:142-146`) asks three sources: the static seed,
`s_row_owned` (world rows) and the mirror and corpse sets (creatures and avatars; its separate
avatar check is redundant). One host-owned id table, written when a row or record is adopted, could
serve them all. That is a design step with its own plan, not a deletion, and it belongs after this
PR.

**Nothing is deleted.** `m_never_onlined` looked dead, but it picks `MirrorSpawn` against
`MirrorReOnline` and drives the `mir_reon` counter of the `[xrr-stats]` line
(`xr/mirror/xrr_mirror_spawn.cpp:787-793`), which `xrr_mirror_register_before_online.md:283` cites
as re-online evidence. It stays.

**Rejected for this PR:**
- **Full removal.** About 1,500–2,500 lines of churn. It still needs a membership answer, and the
  five points above say that answer is a set.
- **Moving the parts that do not belong**, about 600–800 lines with no logic change:
  - avatar-only state (detector, prop, deferred `PLAYER_EQUIPPED`) to `player/`;
  - grenades to `sync/`;
  - about 470 lines of unrelated bridge functions out of `xrr_mirror_registry.cpp`.

  That is worth doing, but as its own PR after this one merges: a move on top of a 29-commit branch
  hides the real changes from review.

**Decision D1:** do the move as its own PR after this one (recommended), or in this PR.

##### C3: `xrr_release_in_flight` keeps only what the engine cannot show

Investigation: `side-session-notes/…/B_release_in_flight.md`.

**`xrr_client_slots_clear` fits none of the nine sites.** It answers "may I spawn into this id?"
and is false while a client object holds the id. Every site runs on an object whose client object
still exists, so it would always be false there.

**There is an exact engine signal instead.** Every world starts with `/single`
(`xrr_menu.script:224`, `console_commands.cpp:1322`), which sets `psNET_direct_connect`
(`src/xrNetServer/NET_Server.cpp:250-251`). So `CLevel::Send` runs the server inline
(`Level_network.cpp:307-311`). `Process_event_destroy` releases the CSE from a-life and calls
`entity_Destroy` before it returns (`xrServer_process_event_destroy.cpp:122-133`). The client's
`GE_OWNERSHIP_REJECT` and `GE_DESTROY` are queued, and the object leaves `map_NETID` only in a
later destroy pass. So for the whole window, **the client object is present and its server entity
is gone** (or, once the id is reused, names another section). That is the test `xrr_live_object`
already does at its tail (`xr/sync/xrr_entity_release.cpp:110-112`). Unlike the mark, it also
covers engine releases, a mod's direct `alife():release` and children.

| Site | Machine | What it asks | Verdict |
|---|---|---|---|
| `Actor.cpp:1315` | both | Is this actor the local player? | `xrr_is_remote_actor(this)` = `this != g_actor`, replacing both today's dummy check and the mark. `g_actor` is set only for the local player (`Actor_Network.cpp:533-534`); the avatar strips `ASPLAYER` first (`xr/player/xrr_peer_avatar.cpp:44`) |
| `ActorCameras.cpp:686` | both | The same | The same |
| `xr/sync/xrr_entity_release.cpp:108` (`xrr_live_object`) | both | Is this a live object for the id? | The signal: a missing server entity returns nullptr (today it passes) |
| `xr/net/xrr_item_intent_send.cpp:248` (drop hook) | peer | Is this reject part of a destroy? | The signal. On it, send `REMOVE(DEPLETED)` and no `DROP`, instead of returning: a mod that releases the item from its own `actor_on_item_drop` callback reaches the release hook with no parent and sends nothing, so the host's avatar would keep a ghost |
| `xr/net/xrr_item_intent_send.cpp:292` (take hook) | peer | Did a take callback release the item? | The signal |
| `GameObject.cpp:1127` (binder update) | both | Has the server entity been unregistered? (its crash is the nil `se_object[id]`) | The signal, session-gated. **Decision D2** |
| `xr/sync/xrr_alife_teleport.cpp:199` | peer | (`se` is in hand and section-checked) | Dropped: the mark only means a new CSE took the id, and the online gates already stop the one harmful case |
| `xr/sync/xrr_item_facts_host.cpp:160` (`parent_dying`) | host | Is the parent inside its destroy cascade? | **Keeps the mark.** Child hooks fire inside the parent's `Process_event_destroy` (`:64-66`), before the parent's own release, so no engine state shows it yet |
| `xr/sync/xrr_entity_release.cpp:249` (`xrr_release_squatter`) | peer | Did I already release this? | **Keeps the mark.** A second claim within two frames would otherwise release the copy the first claim just adopted. World objects, grenades and `spawn_copy` claim without a same-section check first |

- **One shared predicate, `xrr_server_entity_lost(id)`**, for the four "signal" rows:
  - true when a client object holds the id and its server entity is gone or names another section;
  - it looks `Level().Server->ID_to_entity` up first (a hash map) and the a-life registry only on a
    miss. An object switching offline leaves `Server->entities` but keeps its a-life CSE under the
    same id (`alife_switch_manager.cpp:96-100`), so it must not read as lost;
  - with neither a server nor an a-life simulator, it is false;
  - in `GameObject.cpp` it sits behind the session predicate, so single player is untouched. Its
    cost there is one hash probe per scheduled update.
  - The test logs show no client object without a server entity by design: 0 `orphan path` lines
    in 7b3-C and 7c-A, and unsaveable objects such as bolts live in `Server->entities`.
- **Id reuse is covered.** The one same-frame reuse path, `xrr_claim_host_id` →
  `xrr_adopt_host_id`, destroys the doomed client object synchronously (`setDestroy`,
  `xr/sync/xrr_entity_release.cpp:301-328`), so `getDestroy()` catches what the section test does
  not.
- **The prop queue's release drop goes to both machines.** Once `xrr_live_object` returns nullptr
  for a released item, the host's pending-props entry would wait out its deadline and log
  `EXPIRED`. The `peer &&` before the missing-CSE drop goes
  (`xr/sync/xrr_container_sync.cpp:226`).
- **Retiring the mark fully** would need a same-section rule in `xrr_claim_host_id` and a "destroy
  in progress" id set held across `Process_event_destroy` and `CALifeSimulatorBase::release`. That
  is an engine hook with its own decision, so it is not in this item.
- **Already done:** the plan's "engine-level `try_switch_online` gate" (stage 5, later steps) is
  `xrr_peer_online_waits` in `CSE_ALifeDynamicObject::try_switch_online`
  (`alife_dynamic_object.cpp:173, 187`), from 4ee7baff5.

**Decision D2, `GameObject.cpp:1127`.** Today only roots xrRazom released skip their binder update in
the destroy window. With the signal, in a session, every destroyed object skips it: engine
destroys, a mod's direct release, children. That is the crash condition itself, and the binder of
an object being destroyed has nothing left to do, so the recommendation is the signal. The
alternative keeps the mark here, and the mark then has three callers.

**Size:** about 50 lines.

##### C4: the mirror weapon is already a vanilla slot switch; one addon fix

Investigation: `side-session-notes/…/C_mirror_weapon.md`.

**The refactor is rejected: the switch is already vanilla's.**
- `reconcile_active_weapon` (`xr/mirror/xrr_mirror_weapon.cpp:124-128`) puts the slot's occupant
  in the ruck, slots the item and activates the slot. That is `CObjectActionShow`'s sequence
  (`object_actions.cpp:57-90`).
- A bare `Activate(slot)` would not do: a stalker's `Take` ignores the item's saved slot
  (`ai_stalker_events.cpp:50`), so the host's active item can sit in the ruck on the mirror.
- **NPCs are never minted a weapon.** `spawn_weapon_entity` only logs for an NPC (`:198-201`), and
  11 peer logs from 2026-10-20 on hold 0 such lines.
- **`weap_sec` cannot retire.** Rows carry the items but not which one is active: the root row
  strips `client_data` (`xr/sync/xrr_world_rows.cpp:588`). At best it becomes an item id: a protocol
  bump and about 40 lines for a small gain (a swap between two weapons of one section, which is
  not sent today).

**Fix: NPC mirrors lose their weapon's addons (a stage-5 regression).**
- NPC callers never state an addon state (`xr/mirror/xrr_mirror_spawn.cpp:843`,
  `xrr_mirror_weapon.cpp:380, 408`), so it is 0. Two avatar callers state none either: the setup
  drain without a deferred `PLAYER_EQUIPPED` (`xrr_mirror_spawn.cpp:843`) and the host's queued
  proxy weapon (`xr/sync/xrr_alife_send.cpp:321`), which writes onto the real weapon the peer's
  avatar carries.
- Every reconcile then runs `SetAddonsState(0)` + `InitAddons()` on the item (`:130-135`). Since
  stage 5 that item is the host's real weapon, whose addon flags came with its row. So the peer
  strips its scope, silencer or launcher.
- It runs every frame while an arm is pending. `InitAddons` re-registers physics geoms, which
  `xr/sync/xrr_item_snapshot.cpp:248-249` warns must happen only on a real change.
- **Change:** `ensure_weapon`'s `addon_state` defaults to "not stated" (`0xFF`, a value the addon
  bitfield never takes). The reconcile and the addon-only branch write it only when it is stated and differs
  from the item's own. `apply_equipped` (`xr/player/xrr_peer_avatar.cpp:493`), the one caller that
  states it, keeps today's behaviour. Everyone else leaves the flags the item arrived with. About 8
  lines.
  - Not "avatars only": that would still clobber at the two avatar callers above.
  - Not "never write in the reconcile": that changes the avatar path with no evidence either way.

**Open defect, not fixed here:** 51 `mirror weapon arm timeout` lines in those logs, all NPCs, all
`in_inv=1 act_slot=0`: the item is held, but the slot is not active within 6 s. Up to 10 NPCs time
out in one frame (`2026-10-22-stage7c-A/peer.log:14015-14024`).
- **Leading hypothesis:** that burst directly follows a 2.9 s load stall (`:14006`), and the
  deadline is wall-clock. `Activate` only sets the next slot (`Inventory.cpp:561-620`); the switch
  completes in `CInventory::Update`, which a mirror reaches only on its scheduled update. So the
  timeout may simply fire before the next scheduled tick. Dropping the entry does not clear the
  pending slot, so those NPCs probably arm a tick later.
- A repeated `Activate` of the slot already pending returns early (`Inventory.cpp:579-591`), so the
  per-frame retry does not restart the switch.
- Not verified. Whether those NPCs stay empty-handed is an in-game question.

##### C5: X10 is closed by the rows

Investigation: `side-session-notes/…/D_x10_props.md`.

**The census.** `pending item props EXPIRED` on the peer:

| Sessions | EXPIRED |
|---|---|
| 7a-A, 7b-1 A, 7b-1 B (before 7b-2) | 55, 32, 6 |
| 7b-2 A, 7b-3 A–C (C is 3 h), P2 A, 7c A | 0 in all six |

**Why.**
- X10 was the link arm keeping a free-standing copy whose CSE stayed offline on the peer.
- Since 7b-2, the host sends no item fact for an item the rows carry (`xrr_rows_carry_root`,
  `xr/sync/xrr_item_facts_host.cpp:514`).
- Link calls fell from 181 per level to 3–8.

**What the memory note proposed is mostly in place already.**
- The queue applies on the first tick a live object exists.
- On the peer, it drops an entry silently when its CSE is gone, that is, at release
  (`xr/sync/xrr_container_sync.cpp:221-227`).
- The `reconcile_set` coupling is gone.
- The only clock left is "the CSE exists but has no client object": 2 s by default, 120 s for a
  holder still awaiting its online and for the peer's own gear.
- No caller is dead, and rows never call `xrr_defer_item_props`.

**G1 is the same seam, one step later.**
- X10 is a queued entry whose CSE is offline. G1 is an online CSE whose client object is still
  being spawned, with no entry: the client spawns from the packet written at `add_online`, so a CSE
  write after that misses it.
- In P2's session A, both G1 hits were `mask=0x200` (`SE_DATA`), which lands on the CSE side
  anyway. No real loss was seen.

**Change now:** none to the queue. The `applied, no client object` line and its census counter
`s_state_unloaded` (`xr/sync/xrr_item_facts_peer.cpp:800-810, 832`) count only
`(field_mask & ~(INV_F_SE_DATA | INV_F_ATTACHED)) != 0`. `SE_DATA` lands on the CSE side and
`ATTACHED` has its own queue, so neither is a loss. The next census then shows real exposure:
remaining uses `0x40`, GL rounds `0x400`, and the CSE fields while the spawn is in flight. About 3
lines.

**Written down for when it fires again:**
- **X10:** take the `s_client_flags` lifetime rules (`xr/sync/xrr_item_facts_peer.cpp:88-118`):
  - an offline CSE keeps its entry with no clock;
  - an online CSE with no client object counts online frames;
  - the section is checked on the CSE;
  - a missing CSE drops the entry on both machines.

  About 15 lines.
- **G1:** park the raw `(mask, diff)` and replay it through `xrr_apply_item_state` on the first tick
  with a client object. It needs no field mask on `apply_to`, and never writes `attached=false` over
  a richer snapshot. About 25 lines.

**Decision D3:** keep the timer as it is (recommended, since it no longer fires), or build the X10
lifetime now.

##### Common

- **No wire change** in any item, so the protocol stays 141.
- **Commits**, each item alone, code before docs:
  - `refactor(join)`: C1;
  - `refactor(release)`: C3, with the prop queue's `peer &&`;
  - `fix(mirror)`: C4;
  - `chore(items)`: C5's diagnostic;
  - `docs(join)`: this section, as built.

**Tests.**

| Run | Expect |
|---|---|
| A fresh join and a level transition with a peer | `Client ready:` logged once per join; the joined tip once; creatures created as before; the avatar appears; looped restrictor sounds and the radio reach the peer |
| A peer drops and takes items, and uses an eatable to the end | Drops land on the ground for both; the eaten item leaves the host's avatar with no `DROP`; no new `InvRemove no-op` lines on the host |
| A mod or debug `alife():release` of an item the peer holds | The item leaves the host's avatar; no `DROP` |
| Ammo aggregation on the peer (picking up loose rounds) | No resurrected box on the host |
| The host releases a box with items in it while a peer watches | Items leave with the box; no stray state |
| Quit to menu and a disconnect, both mid-session, with NPCs around | No CTD, no binder Lua error |
| The peer near stalkers with scoped or silenced weapons | The mirrors show the attachments the host's NPCs carry |
| A host avatar throws a grenade, shoots and takes damage | As before |
| Solo, and host with no peers | Unchanged |

**As built (uncommitted, not yet tested in-game).** The user approved the plan with D1 (the move is
its own PR later), D2 (the signal in `GameObject.cpp`) and D3 (the X10 timer stays). check-cpp is
clean on the changed files and their callers; both changed scripts parse.
- **C1:** `handle_client_ready` logs `Client ready:`, then calls `xrr_proxy_emit_join_sync_to` and
  `xrr_proxy_spawn`, then Lua `OnClientReady(netid, nickname)`. The two bindings, the client stub and
  the doc mentions are gone.
- **C3:**
  - `xrr_server_entity_lost(const CObject*)` and `xrr_is_remote_actor(const CActor*)` replace
    `xrr_release_in_flight` in the bridge.
  - `xrr_live_object`, `GameObject.cpp`, the take hook and the drop hook use the signal; both actor
    sites use `xrr_is_remote_actor`; the teleport check is gone; the prop queue drops a missing
    CSE on both machines.
  - The mark keeps its two callers, `parent_dying` and `xrr_release_squatter`.
  - **No double REMOVE.** A destroy's reject carries `just_before_destroy`
    (`xrServer_process_event_destroy.cpp:98`), and `CActor::OnItemDrop` skips the drop hook for it
    (`Actor.cpp:2694`). So the hook sees only a plain drop whose item a callback released, and its
    REMOVE is the only one.
  - **"Single player" means no session.** A host with no peers is in a session, so its binder
    update follows the signal too.
- **C4:** `XRR_ADDONS_UNSTATED` is the default of `ensure_weapon` and `MirrorWeapon`. The reconcile
  and the addon-only branch write addons only when stated and different.
- **C5:** the `applied, no client object` line and `s_state_unloaded` skip masks made only of
  `SE_DATA` and `ATTACHED`.

**Session A** (GAMMA, built with `build_gamma.ps1 -SkipFlatten`, logs
`xrr-logs/2026-10-22-cleanups-A`; four joins: a join, two transitions, and a rejoin after a
disconnect):
- **The user saw no issue.** NPC mirrors show their weapon attachments; joins and transitions are
  correct.
- **C1:** each join logs `Client ready:`, then `EmitJoinSync:` (74–137 creatures as rows), then
  `Spawned peer proxy`, then `JOIN_BULK_COMPLETE`, within 15 ms. The peer created 425 creatures and
  refreshed 16.
- **C3:** no FATAL, no `Lua error`, no `online gate escape`, no `orphan path`. 3 host
  `InvRemove no-op` lines, against 5–40 in earlier sessions; all come from the release hook or a
  DROP the host had already applied, not from the new drop-hook branch.
- **C4:** 0 `mirror weapon arm timeout` (51 across the 11 sessions before).
- **C5:** 0 `EXPIRED`. One `applied, no client object` under the narrowed mask: a condition
  (`0x001`) on a silencer in the peer's own inventory during a load. `ItemState … refused`: 0.
- **Unrelated, seen as before:** GAMMA's load-time script errors (same count as P2's session A),
  1,690 lines of P3's multifetch description flood, and one caught `tasks_pump_station_defense`
  error in a peer `task_callback`.

## 4. Still open after this investigation

- **The real GNS send rate** (stage 1 logs it), and therefore join wall time.
- **Host hitch** for the cut (stage 1) and for the refresh pass (stage 4).
- **Not verified:**
  - whether car wheel / door health rides `CCar::net_Save`, which decides the vehicle join in stage 3;
  - whether exploded explosive props are released;
  - whether the zone binder `cur_layer` rides `client_data`;
  - whether `ZONE_STATE` covers disabled zones.
- **Unmuted first-run mods on the peer:** `TB_Remove_Bugged_Stashes`, Fair Fast Travel
  (`fft_restrictors_spawned`) and the release half of ZCP `item_removal_done`. Today the
  host-authority gates catch them; that the catch is complete is unverified.
- **Other `se_*` `STATE_Read` bodies that dereference ids of objects absent from the rows.** None
  was found; smart terrains tolerate them.
- **Why `host_owns()` excludes ground items and helis.** Stage 2 keeps the exclusion; widening it
  needs that answer first.
- **What lease windows key on once the frontier is deleted** (stage 3).
- **Smart-terrain job logic against creature rows** (stage 5).
- **A building boot with no cut.** Stage 1 only logs `WORLD_CREATE without a complete cut`. Before
  stage 2 turns that into an abort, rule out a building boot that legitimately carries no rows,
  such as a `CLIENT_READY` redirect (`with_seed=false`) reaching the peer's pre-game branch.
- **The DETACH cut has no item m_data.** Item blobs come from `xrr_item_mdata_capture`, which needs
  the per-item m_data prime, and the prime has not run inside the host's save load. Measured on the
  same save: 7,515 se blobs at a live join, 304 at the DETACH cut. Stage 2 must capture item m_data
  after the prime, or read it from the loaded save's `m_data`, before building from DETACH rows.
- **Lua cost of the se sidecar.** `xrr_capture_item_se_blob` is one `get_state()` pcall per row
  (`xr/sync/xrr_item_se_data.cpp:31-58`). If stage 1's `se` timing is large, look the `se_object`
  table up once per cut.
- **Stage 6 as a whole** (see its Open line).

## 5. Retirement map

| Sync | Goes in | Kept part |
|---|---|---|
| Static id table build half, `STATIC_LIVE_SET`, release / sweep / verify | 2 | `spawn_supplies` peer guards (actor), the reduced `build_begin` |
| `STATIC_RELEASED` journal and join replay | 2 (destructive on rows) | the runtime broadcast |
| World seed join walk, stash, retries, lamp hold | 3 | `DELTA` (until 7), `SE_MUTATE` |
| Container join snapshots | 3 | `CONTAINER_OPEN` fill, every runtime snapshot |
| Trader join snapshot | 3 (narrowed) | profile cfg apply |
| `JOIN_WORLD_ITEMS`, `JOIN_EXPLOSIVES_AUTH` | 3 | join player items (avatars), `link_existing_copy` for runtime |
| Heli join replay, vehicle join states | 3 | `HELI_SPAWN` until 7; `HELI_LIFECYCLE` and damage edges (now world-gated); seats |
| Adopt alarm, claim census, mint census, frontier plumbing | 3 | `xrr_adopt_host_id`, `xrr_release_squatter`, the lease |
| `JOIN_PHYS_OBJECTS`, `JOIN_DESTROYED_OBJECTS` join half | 4 | `PHYS_STATE_BULK`, `PHYS_IMPULSE`, destroy / explode edges |
| `JOIN_INTERACTABLES` doors and restrictors, restrictor nil-wait, `loaded=false` hacks | 4 | campfires, `LOGIC_SECTION` |
| `ANOMALY_ZONES_SYNC` join half | 4, if verified | post-emission rebroadcast |
| NPC join inventories, corpse-on-join `Die()`, `hold_first_onlines` | 5 | `reonline_mirror`, `ENTITY_OFFLINE`, `NPC_DIED`, `ENTITY_RELEASED`, mirror sets |
| Same-level beacons, squad join bulk, same-level task shadows | 6 | `SQUAD_REGISTRY` off-level |
| `ITEM_SPAWN` / `WORLD_OBJECT_SPAWN` / `HELI_SPAWN` creation, `create_mirror_cse` (NPCs) | 7 | avatars' create path |
| Container and trader snapshot item lists and reconcile, the trader join step and online seed, `XrrNpcInventoryQueue`, every identity-less mint of a host object | 7b-3 | `CONTAINER_OPEN`, `CONTAINER_READY` (flags, money, trade cfg); gear restore's mint of the peer's own gear |
| Peer world-init mutes | never | — |
| Info portions, tasks, map spots, relations, encyclopedia, PeerDb / pstor of the actor, stats, time, weather, zone states, torrid phases, artifact paths, live AI | never | — |

Rough size: stage 2–3 delete ~1,600–1,900 lines and add the row writer, assembler, builder,
gate and marker. Stage 5 deletes ~1,300 more, and stage 7 ~600–700.
