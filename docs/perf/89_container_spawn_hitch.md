# 89 — Container and restock spawns bypass the spawn budget

Status: proposed, nothing built. **†** Nothing here has been run in game; the numbers are counts
read from two GAMMA host logs (Jupiter, `spawn_antifreeze_debug 1`), not timings.

## Symptom

1. Entering the level with the player's stashes freezes the game for a noticeable time.
2. Later on the same level, single hitches recur every few minutes with nothing visible happening.

## Mechanism

`CLevel::ProcessSpawnEvents` (`Level.cpp`) spends `spawn_antifreeze_budget` per frame (E15 in
`docs/engine/upstream-divergence.md`). It checks the budget **only before a parentless spawn**. Once
the budget is spent, a child still spawns in the same call whenever `Objects.net_Find` finds its
parent. Two commits set this up:

- 047c2fadf made NPC + inventory atomic, so an NPC never comes online empty-handed.
- 95a9d6e21 widened that to any parent already on the level, so a trade or reward item does not
  wait behind a backlog of new NPCs.

Both rules assume a parent has a handful of children. Two cases break that assumption.

**A container coming online.** The box is a parentless spawn and its contents are children, so all
of them spawn in the frame the box does. The stash-entry log has these groups, each with no
`budget spent` line inside it:

| Parent | Children spawned in one call |
|---|---|
| `placeable_storage02` (43009) | ~2,800 |
| `placeable_storage01` (54821), ammo | ~1,620 |
| `placeable_fridge` (6259) | ~1,110 |
| trader Ashot (19783) | ~1,240 |
| `jup_b217_stalker_tech` (19797) | ~320 |

**A trader restock.** The trader is already on the level, so every restocked item counts as "parent
online" and never waits. The later hitches line up with these restock batches, one per
`ProcessSpawnEvents` call:

| Trader | Items |
|---|---|
| Ashot (19783) | 797, then 44 |
| mechanic (19826) | 208, then 72 |
| tech (19797) | 205, then 72 |
| barman (19786) | 100, then 4 |
| medic (19789) | 99 |

These batches are trader restocks: the log line `! Trader has no supplies for this supply level`
comes from the `*_trade_inject.script` family, and `! ItemProcessor | section [...] doesn't exist`
comes from `itms_manager.script`, both printed during the Ashot batch.

Each item costs a `net_Spawn` plus whatever Lua callbacks GAMMA hangs on item spawn. Thousands of
items in one frame is the freeze; a few hundred is the hitch.

### Measured: the queue cost more than the spawns (2026-12-21)

Optick with sampling, `ProfiledDX11` on GAMMA, `spawn_antifreeze_budget 0`, walking up to the stashes.
The build was `enemy_eval`'s working tree, which already sorted each batch once (`queued_spawn`).

| Frame | Items | `ProcessGameEvents` | `ProcessSpawnEvents` | of which `cl_Process_Spawn` |
|---|---|---|---|---|
| 1,528 ms | 2,844 | 570 ms | 798 ms | 439 ms |
| 1,117 ms | 1,626 | 490 ms | 442 ms | 179 ms |
| 933 ms | 1,371 | 329 ms | 435 ms | 162 ms |

In the 1.5 s frame's 1,532 main-thread samples, ~950 fall in the two queue functions outside
`cl_Process_Spawn`, almost all of it in `RtlAllocateHeap` / `RtlFreeHeap` on 16 KB packets (X45 in
`docs/engine/upstream-divergence.md`). Creating the objects (`g_sv_Spawn`) took 406, about 0.14 ms an
item: flashlights building their light shader (`CFlashlight::net_Spawn` → `light::set_texture`) 123,
Lua run from `net_Spawn` 121. `ClientReceive` added 85–120 ms per frame, mostly freeing the network
layer's own packets (`INetQueue::Release`), which X45 does not touch. 500 bandages created into a box
by script cost 0.08 ms each in `cl_Process_Spawn`. Before X45, the budget could not help much: it
meters `ProcessSpawnEvents` only, and the queue's share in `ProcessGameEvents` stayed in the arrival
frame, which is why a frame of over 1 s could show only a few client spawns.

Not the cause, for the record:
- New NPC squads already spread one NPC per frame (`budget spent, N spawns deferred` after each
  group).
- Model prefetch runs in `ProcessPrefetchEvents` before the spawn and was small in both logs.

## Costs the engine budget cannot reach

- **Creating the server objects.** The restock script builds all ~800 server objects
  (`alife_create_item`) in one Lua call, before any of them reaches `ProcessSpawnEvents`. That cost
  is not budgetable here and is unmeasured. If the hitch survives the change below, this is the next
  suspect, and the fix would be a mod patch that spreads the restock.
- **Debug logging.** `spawn_antifreeze_debug 1` writes one or two log lines per spawned item inside
  the same frame, which lengthens every hitch above. Measure with it set to `0`.
- **Missing NPC sounds.** One NPC spawn logged 36 `!Sound [...] not found for [sim_default_isg_1]`
  lines. That is a per-spawn config miss: small and unmeasured.

## Proposed change

All of it goes in `CLevel::ProcessSpawnEvents`:

1. **Check the budget before every spawn**, not only before parentless ones.
2. **Once the budget is spent, a child still spawns now only if one of these holds:**
   - its parent is the actor. This keeps 95a9d6e21's point: bought and rewarded items appear at once.
   - its parent is a `CInventoryOwner` that spawned in this same call. This keeps 047c2fadf's
     point: an NPC comes online with its inventory.
3. **Every other child defers to the next frame**, in queue order and with its `spawn_events_data`
   entry, the same way deferred parentless spawns are already re-queued. This covers box and
   fridge contents, and restocks for a trader who is already online.

Step 2 needs the ids of the inventory owners spawned in this call again: a small `xr_vector<u16>`,
the list 95a9d6e21 turned into a flag.

`CLevel::EventWaitsForSpawn` already holds events addressed to a spawn that is still queued, so a
deferred item's ownership or trade event is delivered after the item exists, as for deferred NPCs
today.

The change is correct without a co-op session, so it is ungated, goes in its own commit, and
updates the E15 row.

### What it does not fix

- **A trader coming online for the first time on level entry** (Ashot's ~1,240 items) still lands
  in one frame. The trader is an inventory owner spawned in this call, and the spawn packet does not
  say which children are equipped and which are trade stock. Splitting stock from gear would need
  that information; left open.
- **Deferred restocks wait behind new parentless spawns.** The batch sort puts parentless spawns
  first, so restocked items queue behind any squad arriving at the same time. They are invisible
  until the trade window opens, so this is acceptable.

### Risks to check before building

- **GAMMA's `ItemProcessor` may give up on late items** (`itms_manager.script`). It sets condition,
  uses and ammo on freshly created items once their game object exists. Every `update()` that finds
  only the server object ("server object exists, no game object yet") counts toward
  `Cycles = 10`, and after that the request is dropped. If restock items pass through it and
  `update()` runs every frame, an item deferred for more than about 10 frames keeps its default
  condition or ammo. The caller of `ItemProcessor:update` is not in any MO2 mod (it is likely
  vanilla's packed `bind_stalker`). Find it and its call rate first. If it is per frame, either
  raise the processor's patience in a mod patch or cap how long a child may wait.
- **Scripts that read a box's contents right after the box comes online** see a partial box for a
  few frames. With vanilla's full drain they saw it complete one frame after the box.

## Test plan

Run with `spawn_antifreeze_debug 0`, frame time recorded with Optick or the frame-time overlay:

1. Enter the stash level. Expect no single long frame, and the stash contents to finish arriving
   within a second or two.
2. Wait on the level through a restock (or force one). Expect no hitch at the restock, and
   restocked items with their normal conditions and ammo counts (the `ItemProcessor` risk above).
3. Buy and sell at a trader, and take a quest reward. Items must appear in the same frame as today.
4. Let a squad come online near the player. No NPC may appear empty-handed.
