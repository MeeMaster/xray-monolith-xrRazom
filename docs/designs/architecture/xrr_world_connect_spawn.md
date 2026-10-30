# World by connect spawn: the peer's world is the host's object registry

> **Implemented** (PR 97). For how the system works now, read
> [world_sync_overview.md](../../guides/world_sync_overview.md). This page is the design record.

**Status:** proposed · 2026-10-17. This is a direction, not a plan: it records the decisions made
so far, the measurements, and the open questions. The staged implementation plan, which resolves
the open questions below and corrects several claims here (marked *Corrected*), is
[xrr_world_connect_spawn_plan.md](xrr_world_connect_spawn_plan.md). Builds on
[xrr_static_id_table.md](../ids/xrr_static_id_table.md) and weighs the brute-force alternative of loading the host's save on the peer
([session_lifecycle.md](../../guides/session_lifecycle.md#decisions-that-stand)).

## Why

A joining peer builds its own world from all.spawn. A layer of join-time reconcilers then corrects
how that world drifted from the host's:
- the static live set and its sweeps;
- `STATIC_RELEASED`;
- the world seed;
- the container, world-item, explosive, phys and destroyed snapshots;
- NPC inventory snapshots;
- the hand-built mirror record.

Each one fixes one class of drift, and the static id bug showed that the premise under all of them
("both builds come out the same") does not hold. Vanilla MP has no such layer, because its client
never builds a world.

## How vanilla MP does it

The server owns every entity and mints every id (`xrServer_process_spawn.cpp:88-117`). On connect,
`xrServer::SendConnectionData` (`xrServer_CL_connect.cpp:75-83`) walks every entity through
`Perform_connect_spawn` (`:9-63`). For each one it:
- recurses into the parent first;
- writes `Spawn_Write` + `UPDATE_Write`;
- sends the result reliably.

The client creates its objects from those packets at the server's ids. Later creations arrive as
`M_SPAWN` and removals as `GE_DESTROY`.

The alife save stores objects in exactly this format: `u16 len + Spawn_Write(TRUE)`, then
`u16 len + UPDATE_Write`, with children right after their parent
(`alife_object_registry.cpp:28-58`). Vanilla's own load builds a world from those rows. Its sequence
(`alife_storage_manager.cpp:134-180`) is: header → time → spawns → objects → register each at its
saved id → registry → `on_register`. The spawns step needs only the spawn file's name and guid; the
file itself is read from local disk (`alife_spawn_registry.cpp:54-79`).

## Measured: the naive channel

These sizes are exact, because the save rows are the connect-spawn payload. They are GAMMA saves on
the current build.

| Save | Objects | Raw | zlib |
|---|---|---|---|
| Fresh new game | 22,374 | 5.3 MB | 0.95 MB |
| Aged, Jupiter (two saves) | ~40,100 | 9.4–9.5 MB | 1.64–1.65 MB |

Breakdown of the aged world:

| Part | Raw | zlib |
|---|---|---|
| Statics (17,516) | 4.0 MB | 0.86 MB |
| Statics that differ from a fresh build | 2.2–2.6 MB | 0.50–0.55 MB |
| Dynamics and all children | 5.5 MB | 0.77 MB |
| …of which ~1,000 stalkers (~1.2 KB each), their ~10k items, and ~680 monsters (~0.9 KB each) | ~3.5 MB | — |
| Non-creature dynamics (rough) | ~2.5 MB | ~0.35 MB |

Per object: stalkers ~1.2 KB, monsters ~0.9 KB, statics and items 160–300 B.

*Corrected.* Measured per scope on five GAMMA saves (the plan's §1):
- **Step one** (whole map minus the actor, creatures and squads) is 0.86 MB zlib fresh and
  1.15–1.34 MB aged. The ~0.35 MB below counted non-creature dynamics only, but a complete
  substitute also carries every static, which is 0.82–1.0 MB zlib.
- **The engine has no zlib**, but it has three codecs (the plan's §1.1). Its fast LZO
  (`rtc_compress`, the save's codec) gives the pessimistic bound: 1.07 MB fresh and 1.47–1.76 MB
  aged. LZO1X-999 (`rtc9`, vanilla's network codec) and PPMd (vanilla MP's update compressor)
  should land at or below the zlib figures. Stage 1 measures all three.
- **Step two** for one level (creatures, squads and their inventories) is 46–74 KB zlib on the
  busiest level.

**What differs in an aged static is `client_data`.** In an aged save 40–47 % of statics match a
fresh build byte for byte (95 % in an early save). Nearly all of the rest differ in their
`client_data`. That block is written at save time from each online object's `net_Save`, which is
its script binder state, logic state included (`CLevel::ClientSave` → `xrServer::Process_save` →
`E->load`, `xrServer_process_update.cpp:60-82`). It survives a level unload, because
`remove_online` does not clear it; only `switch_offline` does (`alife_dynamic_object.cpp:72`).
Vanilla itself drops it at load for anything off the current level (`on_register`,
`alife_dynamic_object.cpp:39-40`).

In practice, `client_data` is how vanilla restores a level's object logic when you come back to it.
**The peer never receives it today**: its statics re-derive their logic, which `LOGIC_SECTION` and
the logic-heal patch then correct.

## Direction so far

1. **Complete substitute, not overlay or recreate.** The peer does not build statics from
   all.spawn. Its world is the host's object registry, filtered, created from the host's rows at
   the host's ids. That is what the engine's load already does from save rows.
   *Corrected (seam):* the rows are registered inside `new_game`, after the peer's own actor, not
   through `CALifeStorageManager::load(buffer)`. The plan's §1.6 gives the four reasons.
   - **Overlay** (patch a built world) would send ~0.36 MB less compressed for an aged world.
     But it keeps the build machinery: the static id table's reserve, the spawn-list rewrite and
     the children suppression.
   - **Recreate** adds churn.
2. **Filtered on the host, so nothing arrives to be discarded.** This is the difference from
   shipping the save. Left out:
   - the host's actor;
   - the `.scoc` (per-player Lua);
   - the alife registry chunk (info portions, relations, tasks and stats keep their own channels);
   - in step one, all creatures and squads, because today the peer has none either;
   - `client_data` of rows off the peer's level, which vanilla would drop at `on_register` anyway.
     *Corrected: not filtered.* Vanilla drops it only when `keep_saved_data_anyway()` is false
     (`alife_dynamic_object.cpp:318-326`). That predicate is true only for anomalous zones and the
     companion `se_projector` / `se_stmgun`; every other class loses its off-level `client_data` on
     the host's own load as well. The engine's own `on_register` does the same scoping on the peer,
     and a host strip would save 13–20 KB.
3. **Scope.** Items, containers, world objects and anomalies cover the whole map at join, about
   0.35 MB compressed for non-creature dynamics. *Corrected:* with the statics included, the join
   is 1.47–1.76 MB LZO aged (see Measured). A level transition then carries no item or
   container sync. NPCs stay per level.
4. **Mirrors ride it later.** That is the biggest sync this retires, but it is not step one.
   - Once a mirror's entity is in the peer's registry, bringing it online is the engine's own
     `switch_online` → `add_online` → `Process_spawn`. That is the path `reonline_mirror`
     (`xrr_mirror_spawn.cpp:532`) already takes for registered-but-offline mirrors.
   - xrRazom keeps deciding *when* (the host's online set), the mirror flags, AI suppression, and
     deaths.
   - The hand-built entity in `create_mirror_cse` goes away.
   - *Corrected (2026-10-19):* the rows ride the online edge, not a per-level burst. A vanilla MP
     client holds an object only while the server has it online, and the peer copies that for
     creatures.
5. **One spawn message for runtime creations, as vanilla's `M_SPAWN`.** A new host entity of any
   kind sends its row, which collapses the per-kind spawn messages into one: `ALIFE_ENTITY_ONLINE`'s
   record, the `ITEM_SPAWN` variants, and seed deltas.

## What it builds on

- **The world seed.** It is this channel in embryo. It sends full rows (`Spawn_Write` +
  `UPDATE_Write`, then the object's `se_object` Lua data) for script fixtures, plus blob-only
  `se_object` entries for all.spawn statics (`xrr_world_seed.cpp:51, 79-90, 216`). The peer
  rebuilds those objects with `Spawn_Read` at the host id. *Corrected:* smart-terrain job state
  is **in** the packet. The marshal early-return in `STATE_Write`/`STATE_Read` is what is
  commented out (`smart_terrain.script:924-1010`), so `npc_info` and `arriving_npc` ride in the
  row.
- **The static id table's await step.** A read-only loading step before net_start1 is already how
  host data reaches the peer before `Server->Connect`, on the loading screen.
- **Register-before-online (PR 91).** Mirrors already split registering the entity from bringing
  it online.

## Join-time syncs this retires

When the substitute lands (step one), these go:
- the static live set (its release, sweep and verify);
- the static id table itself (no build to align);
- `STATIC_RELEASED`;
- `JOIN_WORLD_SEED`, absorbed into the channel;
- container and trader snapshots;
- `JOIN_WORLD_ITEMS`;
- `JOIN_EXPLOSIVES_AUTH`;
- the T0 state of phys objects, cars and helis;
- existence of dynamic anomalies.

*Corrected:* the peer world-init mutes **stay**. A row-built peer still has fresh m_data, its own
actor and no `.scoc`, so first-run mods still see a new game. Their results now arrive as host
rows, which makes the mutes more necessary, not less. The plan's §5 gives the exact stage at
which each sync goes.

When mirrors land (step two), these go:
- NPC join inventories;
- the spawn half of `ALIFE_ONLINE_BULK`;
- squad existence;
- mirror claim/squatter handling.

These stay:
- the alife registry and Lua state: info portions, tasks, map spots, relations, encyclopedia,
  pstor and m_data, stats;
- time and weather;
- runtime-only state: zone states, torrid phases, artifact paths, live AI;
- the live delta layer.

## Open questions and risks

- **The consistency cut moves.** The rows must reach the peer before its build, so the snapshot is
  cut when `WORLD_CREATE` is sent, not at the ready flip. The joiner must be subscribed to world
  deltas from that moment. The peer already holds non-join-flow messages until the world is live
  (`xrr_net_rpc.cpp` inbound queue), but the host's `ready_conns()` gating has to include the
  joiner earlier. The deltas then apply on top of the snapshot world for the first time.
- **Transfer.** About 1 MB compressed exceeds the 512 KB GNS message cap, and the reliable send
  buffer is 4 MB with silent drops on overflow. So the rows go as paced chunks. The await step
  assembles them; they are data-only messages, so consuming them before `Connect` runs no Lua.
- **The actor row.** The peer still makes its own actor from the all.spawn actor spawn, as today.
  Vanilla's load expects the actor among the objects (`VERIFY(graph().actor())`).
- **Lua on load.** `STATE_Read` of script classes, `on_register` and `server_entity_on_register`
  run for every object, as in a normal load. Check that the peer's smart-terrain stubs
  (`xrr_patch_client.script`) accept host state.
- **Per-object pstor must ride with `client_data`, or neither should.** An object's state is its
  row plus two Lua tables keyed by its id.
  - **`client_data` carries the logic *position*.** `xr_logic.save_obj` (`xr_logic.script:1133-1164`)
    writes the ini file, logic section, active section, gulag, activation times and the schemes'
    own save.
  - **The pstor values are not in the packet.** Under `USE_MARSHAL` (Anomaly's default),
    `pstor_save_all` returns early (`:1027-1033`). `CALifeStorageManager_before_save` copies
    `db.storage[id].pstor` into `m_data.game_object[id].pstor_all` instead
    (`alife_storage_manager.script:174-185`).
  - *Corrected:* statics have no persisted pstor in Anomaly. `before_save` copies pstor only into
    an existing `m_data.game_object[id]`, and only actors, stalkers, monsters and traders create
    one. So the host's own load already brings a static up with an empty pstor, and
    `client_data` alone is vanilla-load parity. The pstor sidecar is a refinement against the
    host's *live* pstor (plan, stage 4).
  - **Sending one without the other creates a mismatch the channel itself caused.** An object
    would come online in the host's active section with an empty pstor, and any condition there
    that reads a `save_var` value would branch differently from the host. Today the peer starts
    section and pstor both from scratch, so the two at least agree.
  - **Today's coverage is piecemeal.** The actor's pstor is sent at join, essentials only
    (`xrr_join_sync.cpp:89`). An NPC's pstor goes only with a dialog lock (`write_npc_pstor_blob`).
    Statics get nothing.
  - **The fix is the world seed's pattern.** It already sends `m_data.se_object[id]` beside the
    row; `m_data.game_object[id].pstor_all` is the sibling table. Send it for in-scope rows that
    carry `client_data` (objects with logic on the peer's level).
- **Unverified:** whether breakable-object state lives in the entity; GAMMA's `se_projector` and
  `se_stmgun` keeping `client_data` offline. *Resolved in the plan:*
  - A broken breakable is released, so it is absent from the rows. Partial damage is client-only,
    as in vanilla.
  - `se_projector` and `se_stmgun` come from the repo-root companion gamedata, not GAMMA. Both
    keep `client_data` offline (`keep_saved_data_anyway`).
- **Not measured yet:** the per-level share of differing statics, and the real join size once
  scoped.

## Steps (order only; staged in the plan)

1. **The substitute for everything except creatures.** Whole-map rows through the await step, the
   peer world created by load, the retired syncs above deleted.
2. **Creatures the vanilla-MP way.** *Corrected (2026-10-19, model B):* no per-level offline burst.
   A creature's online edge sends its row and its inventory rows. The peer creates the record, or
   refreshes the one it kept, and the engine's own switching brings it online. Offline keeps the
   record and its ids; only a release deletes. See the plan's stage-5 model-B block.
3. **Runtime spawns** through the one row message.
