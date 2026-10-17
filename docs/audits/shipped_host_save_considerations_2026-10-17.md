# Shipping the host's save to the peer: things to consider

**Status:** reference · 2026-10-17. Investigation notes, not a design or a plan.

## The idea

On join, the peer would load the host's alife save (`.scop` + `.scoc`) instead of building its own
world from all.spawn. It would start with the host's exact world: ids, box contents, world-mode
flags, managers, tasks, info portions.

This came out of the static-id shift bug (`docs/designs/ids/xrr_static_id_table.md`). That bug
disproved the only recorded reason the peer builds its own world, "statics already match by ID"
(`docs/designs/ids/xrr_shared_id_space.md:76-85`). No doc ever weighed the alternative.

## Why it looks attractive, and why that is suspicious

A shipped save would retire most of the join-time reconciliation layer:
- the static live set and both sweeps
- the STATIC_RELEASED replay
- the static id table
- the world seed at join
- frontier capture
- the container, world-item, explosive, phys and destroyed snapshots
- the join halves of the info, task, map, achievement and relation bulks
- the peer world-init mutes

It also gives mirrors full host CSEs (specific character, rank, money) instead of section defaults.

**But it is brute force.** It ships 4–7 MB on GAMMA (4.15 MB `.scop` + 2.65 MB `.scoc` measured),
and then large parts of it have to be discarded or overridden on arrival:
- the host's actor and its inventory
- the host's id-0 registry rows
- the host's actor pstor and per-player m_data
- every squad and creature, whose AI must not run on the peer

That gap between what is sent and what is used suggests the direction (the host's world as the
source of truth) may be right while this method is not.

## What a full shipped save would cost

The engine has no hard blocker. The cost is semantic.

| Problem | Note |
|---|---|
| Actor at id 0 is the host's | Strip after load at the pre-`SLS_Default` seam (`Level_start.cpp:141-150`). Its position already follows `xrr_relocate_join_actor` on the load path (`alife_graph_registry.cpp:69`). |
| Host per-player Lua data arrives | Turns today's *opt-in* model (manifests list what to send) into *opt-out* (filter everything that arrived). With 577 mods, opt-out is the riskier default. A filter could wrap `alife_storage_manager.CALifeStorageManager_load`, which the engine resolves by name (`alife_storage_manager.cpp:139-141`). |
| Offline A-Life would run host squads on the peer | Today only going online is gated (`alife_dynamic_object.cpp:158`). Squads would need a freeze in the human and monster `update()` bodies, a gate on `redundant()` corpse release, and a squad detach. The A-Life update can run on the MT thread. |
| Mirror model vs loaded CSEs | Workable. `claim_host_id` (`xrr_mirror_spawn.cpp:381-407`) would need an adopt-in-place branch instead of evicting a loaded CSE as a squatter. |
| Consistency cut | The host keeps playing during save, transfer and load. Subscribing the peer at the save frame could work, but many edges (offline releases and deaths, NPC ruck moves, squad deltas) have never been replayed onto a T0 world. |
| Transfer | No chunking exists. The cap is 512 KB per message with a 4 MB send buffer, and an overflowing reliable send is dropped silently (`xrr_net_rpc.cpp:319-333`). The data must also be on disk before StartGame, because the load is file-based: the spawn registry asserts `FS.exist` (`alife_spawn_registry.cpp:56`). |
| Host hitch per join | A save is synchronous and runs every mod's `before_save` (`save_state` alone takes 51–70 ms on GAMMA). Host save-load is the exception: the file just loaded can be shipped as-is. |

The engine pieces that already help:
- Avatars are `flCanSave=FALSE` (`xrr_peer_proxy.cpp:432`), so they are not in the save.
- Leased and gear ids are reservations, not saved objects, so they are free in the blob.
- The `.scop` already passes through a `CMemoryWriter` (`alife_storage_manager.cpp:87-99`).

## Directions worth thinking about instead

These are open questions, not proposals.

- **Today's reconcilers are a hand-rolled diff of the host's world against a fresh all.spawn
  build.** Each one covers a single kind of drift. A shipped save is the opposite extreme: the
  whole state, no diff. Could the host produce that diff *generically* from the save machinery,
  as per-object CSE `Spawn_Write`/`UPDATE_Write` rows for objects that differ from their all.spawn
  baseline? That would ship only what changed. `docs/designs/ids/xrr_mirror_spawn_cse_blob.md`
  already moves mirrors toward host CSE blobs.
- **World state vs player state.** Most of the cost above comes from per-player data mixed into
  world data: the actor row, id-0 registry rows, actor pstor, per-player m_data. A clean split,
  with the world sent by the host and the player restored from PeerDb, is useful whatever the
  transport.
- **Ship only what the peer actually keeps.** Statics' ids and existence, container contents,
  and world-level m_data are what get used. Creatures, squads and the actor are discarded.
  Filtering on the host side, inside `objects().save`, avoids the strip on the peer entirely.
- **DETACH as the cheap first experiment.** The host already holds the exact file it just loaded.
  Shipping it there needs no cut and causes no hitch, so it would measure transfer and load costs
  without committing to the model.
