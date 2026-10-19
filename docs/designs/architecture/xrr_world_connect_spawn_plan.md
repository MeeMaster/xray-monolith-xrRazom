# World by connect spawn: staged plan

**Status:** in-progress · stage 1 built, tested in-game and committed on `feat/world-connect-spawn`
(protocol 131). Stage 2 built (protocol 132), tested in-game on the join, DETACH and transition
paths, and committed. Stage 3 built (protocol 133), reviewed and tested in-game; one accepted gap
moves to stage 4. Stage 4 built (protocol 134), reviewed and tested in-game (session D). Its join halves
are retired on in-game evidence (protocol 135, tested; the far-item uses fix is not yet exercised). Stages 5–7 not built. An adversarial review checked the plan against the code,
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
| Peer world-init mutes | never | — |
| Info portions, tasks, map spots, relations, encyclopedia, PeerDb / pstor of the actor, stats, time, weather, zone states, torrid phases, artifact paths, live AI | never | — |

Rough size: stage 2–3 delete ~1,600–1,900 lines and add the row writer, assembler, builder,
gate and marker. Stage 5 deletes ~1,300 more, and stage 7 ~600–700.
