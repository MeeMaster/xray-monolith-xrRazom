# Engine/script boundary for weapon parts

Proposed 2026-12-08 against `single_weapon_model` @ `04402e56`; implemented 2026-12-28 on `weapon_parts_script_policy`. Built, not yet run in game. It amends WEAPON_ENGINE_PLAN.md §8.4, §9.1a, §10.1, §11 and §14, and brings the code back in line with the rule in §8.1:

> The engine fixes how a part is drawn, never where or why it goes there.

## 1. The rule

| Engine (C++) | Script (Lua, shipped with the exes) |
|---|---|
| Runs **every frame**, in **both views**, or on the **save, network or `Load` path** | Runs at **fit, drop, spawn or rebuild** time |
| *Mechanism*: draws, moves, stores, clamps, caches | *Policy*: decides, picks, refuses, remembers |
| Never refuses a fit for a design reason. It refuses only what would break the record (caps, missing parent, read-only). | Owns every "does it fit / where does it go / what does an NPC get" decision |

**Results go in the record, not the rules.** The script writes its decisions as parts and props. The engine replays them with no script running (offline, NPC guns, after a load). That is what keeps a gun deterministic. It is not a reason to put the rules themselves in C++.

**Performance.** Calling into Lua costs something (luabind, building tables, garbage). That matters per frame per gun, NPC guns included. It doesn't matter for events. Every engine-to-Lua call below runs at event frequency, or at most once a second per gun.

**Timing.** Everything §8.4 and §11 added was "built, not yet run in game", so no released save carries the actor's placement-memory block. The reader still skips that block, so saves from the 8.4 test builds load (§5).

## 2. Mount data: the engine parses, the script decides

The engine keeps parsing `part_mounts` sets (cached, bad lines logged once). It still stores `accepts`, `_blocks` and `_name`, but **as data it exposes, not rules it enforces**:
- Parsing LTX lines in Lua on every query would be slower and would duplicate the cache.
- `bone`, the offset, `length` and `_hides` are geometry the draw path needs anyway.

| Call | Rows |
|---|---|
| `obj:get_part_mounts(id)` | The mounts on the item (0) or its part `id`: `{name, bone, length, accepts, hides, blocks, label, set, used_by}`. `blocked_by` is gone: it was a rule. |
| `part_mounts(owner_section)` (new global) | The same rows, minus `used_by`, for the set a section names. Works offline and with no item: this is what the Lua rules read. |

## 3. How the engine asks: callbacks

Every hook uses the mechanism the branch already had for `set_part_drop_callback` and `set_part_npc_light_rule`: one function per slot, stored as a named registry field, `nil` to clear. (The proposal suggested calling Lua functions by name. The existing mechanism was kept so there is one way, not two.)

The shipped modules set thin dispatchers that call **their own module functions by name**, for example `function(t, i) return drop_target(t, i) end`. So a mod changes policy the usual Anomaly way, `mw_parts_rules.can_fit = function(...) ... end`, and that takes effect everywhere: the drop, `mw_parts_ui`'s menus, loadout rolls and `fit()`. A mod that sets a callback itself replaces the shipped one. Each module's `install()` sets its callbacks again.

| Callback | When the engine calls it | Answer | With no callback |
|---|---|---|---|
| `set_part_drop_callback(f(target, item))` | A part item is dropped on an item in the inventory window; `obj:drop_mount_for(item)`, `obj:fit_dropped(item)` | `{parent =, mount =}`, else not fitted | Drops aren't handled (vanilla drop) |
| `set_part_default_placement_callback(f(info))` | Inside `fit_part`, before commit, for a part with no `bone`, `rail_pos` or `mount_adjust` of its own | `{rail_pos =, mount_adjust =}` (either optional; normalised like `set_part_prop`) | The middle of the mount |
| `set_part_placed_callback(f(info))` | After `set_part_prop` changes `rail_pos`/`mount_adjust` (`info.event = "moved"`), and after `remove_part` commits, for each part that came off (`"removed"`, with the props it had) | none | Nothing |
| `set_part_loadout_callback(f(item, parent))` | `spawn_item`: a new item whose section has `parts_loadout`, created inside another object, with an empty record. `item` and `parent` are server objects. | none (it edits the item) | Nothing rolls |
| `set_part_npc_light_rule(f(npc, gun))` | At most once a second per NPC gun with a light or laser part; the answer is cached | `light, laser` (one value switches both) | Both off |

`info` = `{event, item, item_section, owner, part, section, parent, parent_section, mount, mount_set, rail_pos, mount_adjust}`. `owner` is the inventory holding the item (65535: none). `mount_set` is the section the part's mount is in, or `""` when there is none.

**Why the loadout trigger stays in C++.** `spawn_item` is the one place that knows an item is newly created rather than loaded. Anomaly's `server_entity_on_register` fires on load too, so a Lua-only hook would re-roll a gun that had rolled nothing every time the game loads. The engine filters cheaply (a parent, an empty record, a `parts_loadout` line, a callback set). Who rolls and what is Lua.

## 4. The Lua side (gamedata/scripts)

### `mw_parts_rules.script`: fit policy

`item` is a `game_object` or a server object; both have `get_parts()`. `parent` 0 is the item itself.

| Function | What it does |
|---|---|
| `can_fit(item, sec, parent, mount)` | `ok, reason`. The mount is in the owner's set and takes the part (`mount_type` ∩ `accepts`), holds nothing, and isn't blocked by a part on a mount its `_blocks` names. An owner without `part_mounts` takes anything. |
| `free_mounts(item, sec [, first_only])` | Every free mount that takes the part: the item's own (engine order), then those on its parts (by part id). `{{parent, mount, label, owner}}` |
| `find_mount_for(item, sec)` | `{found, parent, mount}` |
| `blocker(item, parent, mount [, ignore])` | The part blocking the mount, 0 if none |
| `mounts_with_state(item, parent)` | Mount rows plus `used_by` and `blocked_by` (also for server objects) |
| `fit(item, part_or_sec [, parent, mount, props])` | `can_fit`, then the engine's `fit_part`. No mount given: the first free one. |
| `drop_target(target, item)` | The shipped drop answer: the first free mount |
| `npc_light_rule(npc, gun)` | The shipped NPC rule: lights at night in combat, lasers never |
| `mount_ok`, `accepts`, `used_by`, `parts_of`, `mounts_of`, `section_of`, `id_of` | Building blocks for the above, and for mods |

### `mw_parts_memory.script`: the player's placements

Replaces `CPartPlacementMemory`. It is the same table, keyed by (mount set, mount, part section) → `rail_pos`, `mount_adjust`, at most 256 entries with the oldest dropped first. It is saved through `save_state`/`load_state` under `mw_part_placements`. It applies to items held by the actor, lying on the ground or in a box, and never to an NPC's. It recalls through the default placement callback and remembers through the placed callback. API: `list()`, `find`, `remember`, `forget`, `clear`, `enabled`, `install()`.

### `mw_parts_loadout.script`: NPC, trader and stash rolls

Replaces `part_loadout.cpp` line for line, with the same LTX format (§11.1, §11.2) and the same tier table. Rolled parts are raw record adds (`record_add_part`), so the player's memory isn't asked. `on_spawn(item, parent)` decides who rolls: an `IsInvbox` parent gets the stash tier, a non-actor `IsStalker` parent rolls by its rank, nothing else rolls. API: `roll(item, loadout [, tier])`, `roll_item`, `tier_of_rank`, `stash_tier`, `enabled` (replaces the console `wpn_part_loadouts`), `install()`.

One difference from the C++: when the target is online, each rolled part is its own record edit, so a scripted roll onto a gun in someone's hands rebuilds it once per part. At spawn the item isn't online, so the edits go to the server copy and cost nothing.

## 5. Engine changes

### Removed

| What | Was in | Now |
|---|---|---|
| `mount_accepts`, `mount_blocker` | weapon_parts.h/.cpp | `mw_parts_rules.accepts`, `.blocker` |
| The blocked-mount refusal in `fit()` | instance_record_script.cpp | `fit_part` is the raw commit; `mw_parts_rules.can_fit`/`.fit` refuse |
| `free_mounts`, `find_free_mount`, `obj:find_mount_for`, `obj:find_mounts_for` | instance_record_script.cpp, script_game_object_script3.cpp | `mw_parts_rules.free_mounts`, `.find_mount_for` |
| The engine's own drop choice (first free mount, then the callback) | instance_record_script.cpp | The drop callback alone; `mw_parts_rules.drop_target` is the shipped one |
| `CPartPlacementMemory`, the actor's `m_part_placements`, its save block, `part_placement_memory()`, `forget_part_placement`, `clear_part_placements` | PartPlacementMemory.h/.cpp (deleted), xrServer_Objects_ALife_Monsters.h, xrServer_Object_Base.h/.cpp, instance_record_script.cpp | `mw_parts_memory` |
| `part_loadout` (rolls, tiers), `g_wpn_part_loadouts` and the console `wpn_part_loadouts`, `obj:roll_parts`, `se:roll_parts`, `part_loadout_tier`, `part_loadout_stash_tier` | part_loadout.h/.cpp (deleted), console_commands.cpp, both script registrations | `mw_parts_loadout` |
| The engine's NPC rule (night and combat) | weapon_part_devices.cpp `owner_rule` | `mw_parts_rules.npc_light_rule`; without a rule, off |

### Changed

| What | Change |
|---|---|
| `fit()` | Calls the default placement callback where it used to recall the actor's memory |
| `set_part_prop` (game and server) | Fires the placed callback (`"moved"`) where it used to write the memory |
| `remove_part` | Fires the placed callback (`"removed"`) for each part that came off, after the record is committed (it used to write the memory before) |
| `spawn_item` | Calls the loadout callback where it used to roll |
| `run_npc_light_rule` | Returns light and laser separately |
| `get_part_mounts` | No `blocked_by`; shares its rows with the new `part_mounts(section)` |
| `CSE_Abstract::Spawn_Read` | For the actor, skips anything left in the frame after its state: the placement block of 8.4 test saves |

### Kept as they are

| What | Why it's engine |
|---|---|
| `CSE_InstanceRecord`, save and network blocks, generated sections, `ReloadConfig` | Save format and the C++ `Load` path. Must be deterministic offline. |
| `stat_mods` | Runs inside config generation. Amounts come from data and scripts. |
| `weapon_parts`: props, `part_value`, roles, sight/muzzle/launcher layers, `normalise_prop`, `read_placement`, mount set parsing, `resolve_placement` (mount × rail_pos × adjust, clamp, middle default) | Geometry and config generation. Evaluated on every tree build and must be identical in both views. |
| Bind poses (`model_bones`, `bone_bind_transform`, `resolve_model`) | Needs the loaded model |
| `CWeaponPartTree`: build, the fast path for placement-only changes, rendering in both passes, hides, view and aim hides, lights on parts, collision | **Per frame, per gun** |
| `CWeaponPartDevices`: switching, power, drain accumulation and throttled write, laser beam and dot; the 1 Hz throttle and cache for the NPC rule | Per frame, plus raycasts |
| `part_aim` | Derived from geometry the tree owns. The fast path needs it. Only runs on rebuild. |
| `part_paint`, `part_items` | Texture swaps on visuals; spawning items from server code |
| `place_parts` hooks, the device toggle callbacks, the record API (`fit_part`, `remove_part`, `record_add_part`, `set_part_prop`, ...), `drop_mount_for`, `fit_dropped`, and the inventory window's drop hook | The scripts' way in |

## 6. What the engine still does without any script

- Every gun with parts draws correctly, offline included, from what the record stores.
- A part with no placement props draws in the middle of its mount, clamped to the rail.
- `fit_part` / `remove_part` work and keep the record valid.
- No loadouts roll, drag-and-drop fits nothing, NPC lights stay off, and no placement is remembered.

This is the "nothing calls into Lua, an unmodded game pays nothing" baseline from §8.1. The three shipped modules are the default game behaviour on top of it.

## 7. Still to check in game

- **Callbacks before the first spawns.** Anomaly runs `on_game_start` from `start_game_callback` when ALife starts. The callbacks must be set before a new game creates its NPCs' gear, or new-game NPC guns roll nothing. `mw_ir.loadouts()` and `mw_ir.tiers()` check spawns made after load, not this.
- **Server objects passed to Lua.** The loadout callback receives `CSE_ALifeDynamicObject*` pushed through luabind, the same way `alife():object()` returns them. Lua should see the script class (`se_weapon`, `se_stalker`) with `record_add_part`, `rank` and `clsid`.
- **The test suite** (`mw_ir.all()`, then `mw_ir.mounts_check()` after a save/load). It was updated for the moved calls: `mounts()`, `loadouts()`, `tiers()`, `drops()`, `devices()`, `paint()`.
