# World State Sync — Investigation Brief

> Date: 2026-05-03  
> Status: Investigation only, no implementation yet  
> Scope: Anomalies, world items, destroyables, doors, activatables, artifacts, containers, traders, weather/time/emissions, physics

---

## Table of Contents

1. [Anomaly Zones](#1-anomaly-zones)
2. [World Items (Ground Loot, NPC Death Drops)](#2-world-items)
3. [Destroyable Objects](#3-destroyable-objects)
4. [Doors](#4-doors)
5. [Activatable / Interactive Objects](#5-activatable-objects)
6. [Artifacts](#6-artifacts)
7. [Containers (Stashes, Corpses, Inventory Boxes)](#7-containers)
8. [Traders](#8-traders)
9. [Weather, Time, Emissions](#9-weather-time-emissions)
10. [Physics Sync](#10-physics-sync)
11. [STogether Precedent](#11-stogether-precedent)
12. [Open Questions & Decisions](#12-open-questions)

---

## 1. Anomaly Zones

### Engine Architecture

**Server-side hierarchy** (`xrServer_Objects_ALife_Monsters.h`):
```
CSE_ALifeSpaceRestrictor
  └── CSE_ALifeCustomZone         — m_tHitType, m_enabled_time/m_disabled_time, m_start_time_shift
        ├── CSE_ALifeAnomalousZone — m_artefact_spawn_count, m_offline_interactive_radius
        │     └── CSE_ALifeZoneVisual (+ CSE_Visual) — attack_animation
        └── CSE_ALifeTorridZone (+ CSE_Motion)
```

**Client-side** (`CustomZone.h`):
```
CCustomZone (CSpaceRestrictor + Feel::Touch)
  ├── CRadioactiveZone       — continuous low-level damage
  ├── CBaseGraviZone          — telekinesis pull/throw
  │     ├── CGraviZone
  │     └── CMincer           — destroy objects caught in blowout
  ├── CMosquitoBald            — continuous secondary hit
  │     └── CZoneCampfire     — turn_on_script/turn_off_script
  ├── CNoGravityZone
  ├── CHairsZone
  ├── CZoneVisual              — idle/attack animations
  │     └── CAmebaZone (+ CPHUpdateObject) — physics-driven deformation
  └── CSmartZone               — non-damaging AI restrictor
```

### State Machine (EZoneState)

```
Idle ──(object enters)──> Awaking ──(awaking_time)──> Blowout ──(blowout_time)──> Accumulate
                                                         ^                            │
                                                         └──(still active)────────────┘
                                                                    │
                                                              (no objects) → Idle
Any state ──(ZoneDisable)──> Disabled
```

- State durations: `m_StateTime[eZoneState]` (ms)
- Power: `m_fMaxPower * (1 - attenuation * (dist/radius)^2)`
- Hit type: `m_eHitTypeBlowout` (radiation, fire, shock, psi, etc.)
- Network event: `GE_ZONE_STATE_CHANGE` (payload: u8 EZoneState)

### Static vs Dynamic Spawning

| Aspect | Static (Level-Baked) | Dynamic (Script/Surge) |
|--------|---------------------|------------------------|
| Creation | Level load via `.level` | `alife().spawn_item()` or surge manager |
| Persistence | Always saved | Optional (TTL-based if owner_id set, ~40s) |
| On/Off Cycling | `eUseOnOffTime` flag + m_enabled_time/m_disabled_time | Script ZoneEnable/ZoneDisable |

### Sync Implications

- **Static zones**: identical on host and peer from level data — no sync needed if anomaly shuffle is suppressed on peer
- **Dynamic zones**: surge-spawned anomalies need either deterministic seeding (same on both sides) or explicit position sync
- **State changes**: `GE_ZONE_STATE_CHANGE` already has a network event — hook it
- **On/off cycling**: time-based, so depends on game time sync being accurate

### Key Files
- `src/xrGame/CustomZone.h/.cpp` — client state machine
- `src/xrServerEntities/xrServer_Objects_ALife_Monsters.h` — server entities
- `src/xrGame/alife_surge_manager.h/.cpp` — dynamic spawn during surges

---

## 2. World Items

### Item Entity Model

**Server-side** (`xrServer_Objects_ALife_Items.h`):
```
CSE_ALifeObject
  └── CSE_ALifeDynamicObject
        └── CSE_ALifeDynamicObjectVisual
              └── CSE_ALifeItem (+ CSE_ALifeInventoryItem)
                    ├── CSE_ALifeItemWeapon
                    ├── CSE_ALifeItemAmmo
                    ├── CSE_ALifeItemArtefact
                    └── ... (torch, detector, PDA, etc.)
```

**Ownership model**: `ID_Parent` field in `CSE_Abstract`:
- `0xffff` = on ground (independent)
- `entity_id` = in someone's inventory

**Client-side** (`inventory_item.h`):
- `CInventoryItem::m_pInventory` — null if on ground, points to owner's `CInventory` if carried
- `EIIFlags`: FCanTake, FCanTrade, Fbelt, Fruck, FIsQuestItem, etc.

### Item Lifecycle Flows

**NPC Death → Item Drop**:
1. `CEntityAlive::Die()` fires death callback
2. `CInventory::DropItem()` called for each inventory item
3. Item becomes independent: `OnH_B_Independent()`, `ID_Parent = 0xffff`
4. Physics shell activated via `processing_activate()`
5. Network event: `GE_OWNERSHIP_REJECT`

**Player Pickup**:
1. Network event: `GE_OWNERSHIP_TAKE`
2. `O->H_SetParent(player)` — item becomes child
3. `CInventory::Take()` — placed in slot/belt/ruck
4. `ID_Parent = player_id`

**Crate Destruction → Item Spawn**:
1. `CDestroyablePhysicsObject::Hit()` reduces health to zero
2. `CPHDestroyable::Destroy()` called
3. `GenSpawnReplace()` creates new `CSE_ALifeItem` entities at destruction position
4. `GE_SPAWN` events sent to clients

### Sync Strategy Options

**Option A — Host-authoritative item ownership**:
- Host runs all item creation/destruction
- Peer picks up → message to host → host validates → broadcasts ownership change
- Safest, prevents duplication exploits

**Option B — Broadcast events**:
- Any player can pick up → broadcasts `GE_OWNERSHIP_TAKE` equivalent
- Faster but needs conflict resolution (two players grab same item)

### Key Files
- `src/xrGame/Inventory.h/.cpp` — Take/Drop logic
- `src/xrGame/inventory_item.h/.cpp` — item lifecycle
- `src/xrGame/entity_alive.cpp:339` — CEntityAlive::Die()
- `src/xrGame/DestroyablePhysicsObject.h` — crate destruction
- `src/xrGame/PHDestroyable.h` — GenSpawnReplace

---

## 3. Destroyable Objects

### Class Hierarchy

```
CPhysicObject (CPhysicsShellHolder + CPHSkeleton)
  └── CDestroyablePhysicsObject (+ CPHDestroyable + CPHCollisionDamageReceiver + CHitImmunity + CDamageManager)

CBreakableObject — simpler breakable static objects (health, break_time, break_state)
```

### CPHDestroyable State

```cpp
enum {
    fl_destroyable = 1 << 0,  // can be destroyed
    fl_destroyed   = 1 << 1,  // is destroyed
    fl_released    = 1 << 2,  // fully removed
};
```

- `m_fHealth` — current health
- `m_fatal_hit` — the SHit that killed it
- `m_destroyed_obj_visual_names` — replacement visuals after destruction

### Destruction Flow

1. Object receives `Hit(SHit*)` → health decremented
2. Health ≤ 0 → `Destroy(ref_id, section)` called
3. `GenSpawnReplace()` — spawns replacement items/debris at position
4. Server creates new `CSE_ALifeItem` entities → `GE_SPAWN` to clients
5. Particles + sound played locally

### Network State

- `CPhysicObject` has `net_Export()`/`net_Import()` for physics pose
- Server entity: `CSE_ALifeObjectPhysic`
- Destruction event: implicit via `GE_DESTROY` when object is removed
- No dedicated "destruction happened" network event exists

### Sync Strategy

**Minimal approach**: sync the hit that causes destruction
- When host destroys an object, broadcast `{object_id, hit_power, hit_direction}`
- Peer applies the same hit → same destruction → same item spawns (if deterministic)
- Problem: item spawn may not be deterministic (random loot tables)

**Better approach**: host-authoritative destruction
- Only host can destroy objects
- On destruction, host broadcasts `{object_id, destroyed=true, spawned_items[]}`
- Peer removes object and creates the specified items

### Key Files
- `src/xrGame/DestroyablePhysicsObject.h/.cpp`
- `src/xrGame/PHDestroyable.h/.cpp`
- `src/xrGame/BreakableObject.h/.cpp`
- `src/xrGame/PhysicObject.h/.cpp`

---

## 4. Doors

### Architecture

Doors are **NOT** dedicated CSE_* server entities. They piggyback on `CPhysicObject` → `CSE_ALifeObjectPhysic`.

**Door system classes** (`src/xrGame/doors_*.h`):
```
doors::manager    — centralized manager, CQuadTree<door> spatial index
doors::door       — wraps CPhysicObject, tracks state + initiators + lock
doors::actor      — NPC-side wrapper (wraps CAI_Stalker)
```

### Door State

```cpp
enum door_state { door_state_open, door_state_closed };
```

- `m_state` — current state
- `m_previous_state` — before last change
- `m_target_state` — requested state
- `m_locked` — lock flag
- `m_initiators` — list of actors holding door open/closed (reference counting)
- `m_open_vector` / `m_closed_vector` — derived from "door" bone joint limits

### Interaction Flow

1. Player presses Use key → `CUsableScriptObject::use(who_use)` 
2. Checks if door is blocked → if so, returns false
3. Fires callback: `callback(GameObject::eUseObject)(door_lua_obj, actor_lua_obj)`
4. Script handler triggers door animation (bone rotation)
5. Animation complete → `on_door_is_open()` or `on_door_is_closed()` notifies manager

### Script API (CScriptGameObject)

- `register_door()` / `unregister_door()`
- `on_door_is_open()` / `on_door_is_closed()`
- `lock_door_for_npc()` / `unlock_door_for_npc()`
- `is_door_locked_for_npc()`

### Sync Strategy

Simple event-based sync (STogether pattern works well here):
- `WORLD_INTERACT { u16 obj_id, u8 type=DOOR, bool new_state }`
- Host opens door → broadcast to peers
- Peer opens door → send to host → host validates → broadcast
- Lock state: sync on change

### Key Files
- `src/xrGame/doors_door.h/.cpp`
- `src/xrGame/doors_manager.h/.cpp`
- `src/xrGame/doors_actor.h/.cpp`
- `src/xrGame/UsableScriptObject.h/.cpp`
- Script: `ph_door.script`

---

## 5. Activatable Objects

### Base Interface

All interactive objects inherit `CUsableScriptObject`:
- `use(CGameObject* who_use)` — virtual, triggers `eUseObject` callback
- `tip_text()` — UI tooltip
- `set_nonscript_usable(bool)` — toggle non-script interaction

### Known Activatable Types

| Type | Class | Notes |
|------|-------|-------|
| Doors | CPhysicObject + doors::door | See section 4 |
| Campfires | CZoneCampfire | `turn_on_script()`/`turn_off_script()`, `is_on()` |
| Breakables | CBreakableObject | Destroyed via Hit(), no use callback |
| Turrets/Mounts | CHolderEntityObject | Actor attachment, keyboard/mouse input |
| Generic physics | CPhysicObject | Script-driven via eUseObject callback |

### Callback System

```cpp
// GameObject::ECallbackType enum
eUseObject      // player uses object
eTradeStart     // trade begins
eZoneEnter      // enters zone
eDeath          // entity dies
eHit            // receives hit
eSound          // hears sound
eActorSleep     // actor sleeps
```

Each `CGameObject` has `CALLBACK_MAP* m_callbacks` — map of `ECallbackType → CScriptCallbackEx<void>`.

### Sync Strategy

Same `WORLD_INTERACT` envelope as doors, with type discriminator:
- `type=0` — campfire toggle
- `type=1` — door open/close
- `type=2` — button/switch
- Extensible to new types

### Key Files
- `src/xrGame/UsableScriptObject.h/.cpp`
- `src/xrGame/GameObject.h` — callback system
- `src/xrGame/game_object_space.h` — ECallbackType enum
- `src/xrGame/HolderEntityObject.h` — mountable objects

---

## 6. Artifacts

### Class Hierarchy

**Client**: `CArtefact` (CHudItemObject + CPHUpdateObject)
- Subclasses: CMercuryBall, CBlackDrops, CBastArtefact, CZudaArtefact, etc.
- Contains `SArtefactActivation*` (state machine for zone-spawning activation)
- Contains `SArtefactDetectorsSupport*` (visibility control for detectors)

**Server**: `CSE_ALifeItemArtefact` (CSE_ALifeItem)
- `float m_fAnomalyValue`

### Spawn Mechanics

**Static**: placed in levels via editor, loaded as `CSE_ALifeItemArtefact`

**Surge-spawned**: `CALifeSurgeManager::spawn_new_objects()` creates artifacts during surges via spawn registry flags (`flSpawnEnabled`, `flSpawnOnSurgeOnly`, `flSpawnInfiniteCount`)

**Player activation**: artifact state machine:
```
eStarting → eFlying → eBeforeSpawn → eSpawnZone (creates anomaly zone) → artifact destroyed
```

### Artifact States

```
net_Spawn() → eHidden
  → eIdle (in world, with particles/lights)
  → picked up: OnH_A_Child() — stops particles, removes detector support
  → dropped: OnH_B_Independent() — re-enables particles
  → activated: eStarting → ... → SpawnAnomaly() → DestroyObject()
```

### Detector Interaction

- Detectors use `CAfList` (CDetectList<CArtefact>) with `feel_touch_update()` spatial queries
- Detection filtered by rank: `af_rank` ≤ detector rank
- Invisible artifacts (`can_be_controlled=true`) only show within `m_fAfVisRadius`
- Signal frequency: `period = freq.min + (freq.max - freq.min) * (dist/detect_radius)^2`

### Sync Implications

- Artifact spawning during surges needs to be either deterministic or host-authoritative
- Pickup: same as any world item (`GE_OWNERSHIP_TAKE`)
- Detector queries are local (spatial) — no sync needed for detection itself
- Activation (zone spawning) needs to be synced via `GEG_PLAYER_ACTIVATEARTEFACT` event

### Key Files
- `src/xrGame/Artefact.h/.cpp`
- `src/xrGame/artefact_activation.h/.cpp`
- `src/xrGame/CustomDetector.h/.cpp`
- `src/xrServerEntities/xrServer_Objects_ALife_Items.h`
- `src/xrGame/alife_surge_manager.cpp`

---

## 7. Containers

### Inventory Boxes

**Client**: `CInventoryBox` (CGameObject)
- `m_items` — `xr_vector<u16>` of item object IDs
- `m_in_use`, `m_can_take`, `m_closed` — access state
- Events: `GE_TRADE_BUY`/`GE_OWNERSHIP_TAKE` (item enters), `GE_TRADE_SELL`/`GE_OWNERSHIP_REJECT` (item exits)
- UI callback: `eInvBoxItemTake`

**Server**: `CSE_ALifeInventoryBox` (CSE_ALifeDynamicObjectVisual)
- `m_can_take`, `m_closed`, `m_tip_text`
- State sync: `GE_INV_BOX_STATUS` event

### Corpse Looting

- Dead NPCs retain their `CInventoryOwner` — acts as a container
- `m_deadbody_can_take`, `m_deadbody_closed` control access
- UI mode: `mmDeadBodySearch` in actor menu
- Items accessed via `CInventoryOwner::inventory().AddAvailableItems()`
- NPC looting: `CSE_ALifeHumanAbstract::vfProcessItems()`/`vfAttachItems()` for offline NPCs

### Stash/Treasure System

- Script-driven: `treasure_manager` tracks `caches` map (opened/not-opened)
- PDA map spots mark stash locations
- Contents generated on first access (script-side)

### Sync Strategy

**Container state** (open/closed/locked):
- `CONTAINER_STATE { u16 box_id, bool can_take, bool closed }`

**Container content changes**:
- Option A: host-authoritative — peer requests item, host validates and broadcasts
- Option B: event-based — any player taking/putting item broadcasts the delta
- Need conflict resolution for simultaneous access

**Corpse looting**:
- Since NPCs exist on peer (xrRazom), corpse inventory should be host-authoritative
- Peer opens corpse → requests contents from host → host sends item list
- Peer takes item → host removes from corpse, broadcasts to all

### Key Files
- `src/xrGame/InventoryBox.h/.cpp`
- `src/xrGame/Inventory.h/.cpp`
- `src/xrGame/InventoryOwner.h/.cpp`
- `src/xrGame/ui/UIActorMenuDeadBodySearch.cpp`
- `src/xrServerEntities/xrServer_Objects_ALife.h:655-666` — CSE_ALifeInventoryBox

---

## 8. Traders

### Trader Architecture

**Client**: `CAI_Trader` (CEntityAlive + CInventoryOwner + CScriptEntity + CAI_PhraseDialogManager)
- Uses standard `CInventory`
- Money: `m_dwMoney` (u32)
- Bone callback for "look at player" animation

**Server**: `CSE_ALifeTrader` (CSE_ALifeDynamicObjectVisual + CSE_ALifeTraderAbstract)
- `m_dwMoney`, `m_fMaxItemMass`, `m_trader_flags`
- `m_community_index`, `m_reputation`, `m_rank`
- `spawn_supplies()` — initial stock

### Trade Transaction Flow

`CTrade::TransferItem(pItem, bBuying, bFree)`:
1. Calculate price: `GetItemPrice(pItem, bBuying, bFree)`
2. Seller drops: `GE_TRADE_SELL` event with item ID
3. Money transferred: seller gets +price, buyer gets -price
4. Buyer takes: `GE_TRADE_BUY` event with item ID
5. Artefact special handling: `pTrader->BuyArtefact(pArtefact)`

### Stock Management

- Generated at spawn via `spawn_supplies()` → config-driven purchase lists
- Stock is persistent during session (NOT regenerated)
- Pricing: `CTradeParameters` with condition factor, sell exponent, deficit factor

### Sync Strategy (Most Complex)

**Host-authoritative trader inventory**:
1. Peer opens trade UI → sends `TRADER_OPEN { u16 trader_id }` to host
2. Host sends `TRADER_INVENTORY_BULK { trader_id, item_list[] }` back
3. Peer displays trade UI with host's inventory
4. Peer buys item → sends `TRADER_BUY { trader_id, item_section, price }` to host
5. Host validates (item still available, price correct) → removes item → broadcasts `TRADER_ITEM_DELTA { trader_id, item_id, removed=true }` to all peers
6. Peer sells item → sends `TRADER_SELL { trader_id, item_id }` to host
7. Host adds item to trader → broadcasts delta

**Challenges**:
- Concurrent buyers: two peers try to buy the same item simultaneously
- Dynamic pricing (deficit-based) may differ between host and peer
- Trader restock timing if implemented

### Key Files
- `src/xrGame/ai/trader/ai_trader.h/.cpp`
- `src/xrGame/trade.h/.cpp`, `trade2.cpp`
- `src/xrGame/trade_parameters.h/.cpp`
- `src/xrServerEntities/xrServer_Objects_ALife_Monsters.h:25-121`

---

## 9. Weather, Time, Emissions

### Time System

**C++**: `CEnvironment` (`src/xrEngine/Environment.h`)
- `float fGameTime` — current time in seconds (0-86400)
- `float fTimeFactor` — time acceleration (default 12)

**ALife time**: `CALifeTimeManager` (`src/xrGame/alife_time_manager.h`)
- `m_game_time` (u64) — game time in milliseconds
- Formula: `game_time = m_game_time + time_factor * (Device.dwTimeGlobal - m_start_time)`

**Lua API**: `level.get_time_factor()`, `level.set_time_factor()`, `game.get_game_time()`

### Weather System

**CEnvironment state**:
- `CurrentWeatherName` — active weather cycle
- `Current[2]` — two CEnvDescriptor pointers for lerping
- `CurrentEnv` — CEnvDescriptorMixer (blended result)
- Weather FX: `bWFX`, `wfx_time`

**CEnvDescriptor** properties per time-of-day: sky, clouds, fog (color, density, distance), rain (density, color), wind (velocity, direction), ambient/hemi lighting, sun direction, lens flare, thunderbolts.

**Script**: `WeatherManager` class in `level_weathers.script` — manages hourly transitions, day/night cycles, brightness modifiers.

**APIs**: `level.set_weather()`, `level.set_weather_fx()`, `level.stop_weather_fx()`, `level.is_wfx_playing()`

### Emissions / Surges

**CSurgeManager** (`surge_manager.script`):
- Lifecycle: not started → starting → active (stages) → finishing
- Duration: 222 seconds (3.7 min game time)
- Time factor override: 10x during surge
- Stages: `beginning`, intermediate wave impacts, damage zones
- Saved state: `started`, `inited_time`, `last_surge_time`, `_delta`, `effector_set`, `ui_disabled`

**CPsiStormManager** (`psi_storm_manager.script`):
- Similar lifecycle, 254 seconds duration
- `vortexes` table, random vortex spawn intervals
- Damage: psi (200m), electro (50m), NPC (50m)

### Sync Strategy

**Time**: sync once at join, then periodic corrections
- `TIME_SYNC { u64 game_time_ms, float time_factor }`
- Send at join (Phase A) and after sleep/time changes

**Weather**: host-authoritative
- `WEATHER_SYNC { string weather_name, bool forced }`
- Send at join + on change (`OnWeatherChanged`)
- Suppress autonomous weather changes on peer (`level.set_weather = NOP`)

**Emissions**: event-based
- `EMISSION_STATE { u8 type (surge=0, psi_storm=1), bool started }`
- Host starts/stops → broadcast to peers
- Peer calls `surge_manager.start_surge(true)` / `stop_surge(true)` with force flag
- Known gap: intra-surge timing drift (countdown runs independently on each side)

### Key Files
- `src/xrEngine/Environment.h/.cpp` — weather/time
- `src/xrGame/alife_time_manager.h/.cpp` — game time
- Vanilla scripts: `surge_manager.script`, `psi_storm_manager.script`, `level_weathers.script`

---

## 10. Physics Sync

### Engine: ODE (Open Dynamics Engine)

Embedded in `src/3rd party/ode/`, v0.12 era.

### Physics Class Hierarchy

```
CPHObject (base, activation/freeze state, island membership)
  └── CPHElement (dBodyID, mass, inertia, interpolation, sleep/wake)
        └── via CPHShell (collection of elements + joints)

CPhysicObject (game-level, CPhysicsShellHolder + CPHSkeleton)
  — net_Export/net_Import, interpolation queue
```

### State Representation: SPHNetState

```cpp
struct SPHNetState {
    Fvector    position;
    Fvector    previous_position;
    Fquaternion quaternion;
    Fquaternion previous_quaternion;
    Fvector    linear_vel;
    Fvector    angular_vel;
    Fvector    force;     // NOT synced (recomputed locally)
    Fvector    torque;    // NOT synced
    bool       enabled;   // awake in ODE?
};
```

### Existing Network Code

**Sync interface** (`PHSynchronize.h`):
- `get_State(SPHNetState&)` / `set_State(const SPHNetState&)`
- `net_Export(NET_Packet&)` / `net_Import(NET_Packet&)`

**Compression** (q8 quantization):
- Position: 3 x u8 within bounding box → 3 bytes (vs 12 raw)
- Quaternion: 4 x u8 clamped [-1,1] → 4 bytes (vs 16 raw)
- Per-bone total: ~10 bytes compressed

**Interpolation** (`CPhysicObject::interpolate_states`):
- Lerp for position, SLERP for rotation
- Queue of up to 5 updates
- Extrapolation if update is late

### Bandwidth Estimates

| Scenario | Packet size | Rate | Bandwidth per object |
|----------|------------|------|---------------------|
| Single dynamic object | ~50 bytes | 20 Hz | ~11.2 kbps |
| 16-bone skeleton (ragdoll) | ~190 bytes | 2 Hz | ~3 kbps |
| 20 objects × 32 clients | — | 20 Hz | ~7.2 Mbps server uplink |

### Sleep/Wake (CPHDisablingFull)

- L1: per-frame velocity/acceleration threshold check
- L2: slower checks, triggers `dBodyDisable()` 
- Re-enable factor: ~1.5x disable threshold
- Sleeping objects: very infrequent sync (every few seconds)

### Practical Sync Approaches

**Option A — Full state replication (engine's existing approach)**:
- Server runs authoritative physics
- Broadcasts SPHNetState at 20 Hz
- Clients interpolate
- Pro: simple, proven. Con: bandwidth-heavy for many objects

**Option B — Event-driven + periodic resync**:
- Only send on significant change (impact, player push, destruction)
- Heartbeat resync every ~3 seconds
- Delta thresholds: position > 5cm, rotation > 2 degrees
- Pro: much lower bandwidth. Con: can drift between resyncs

**Option C — Selective sync (recommended for xrRazom)**:
- Only sync objects a player is interacting with or that are "interesting"
- Objects > 100m from any player: stop syncing
- Sleeping objects: sync once on sleep, once on wake
- Player-pushed objects: high-frequency sync while moving, then settle
- Pro: practical balance. Con: edge cases when object enters/exits interest range

**Option D — Physics authority per object**:
- Object is "owned" by the player who last touched it
- Owner runs authoritative physics, sends state to others
- Pro: reduces server load. Con: authority handoff is complex

### What to NOT sync
- Microsecond collision timings (frame-rate dependent)
- Individual contact forces (recomputed locally)
- Small background props nobody is looking at
- Sleeping objects that haven't been touched

### Key Files
- `src/xrPhysics/PHElement.h`, `PHShell.h`, `PHWorld.h`, `PHObject.h`
- `src/xrServerEntities/PHNetState.h/.cpp`
- `src/xrGame/PhysicObject.h/.cpp`
- `src/xrGame/Actor_Network.cpp` — `net_ExportDeadBody()` shows per-bone q8 compression
- `src/xrPhysics/PHInterpolation.h`
- `src/xrPhysics/PHDisabling.h`

---

## 11. STogether Precedent

### What STogether Synced

| Domain | Synced? | Method | Gaps |
|--------|---------|--------|------|
| Anomaly zones | No | NOP dynamic shuffle on client | Dynamic anomalies diverge silently |
| Ground loot | Suppressed | NOP `death_manager.*`, player drops via `OnIDrop` | No item condition/ammo delta |
| Destroyable objects | No | — | Complete gap |
| Doors | Yes | `OnIInteract(id, 1, state)` typed C++ msg | INVALID_ID race on missed events |
| Buttons | Yes | `OnIInteract(id, 2, state)` | Same INVALID_ID risk |
| Campfires | Yes | `OnIInteract(id, 0, state)` | Same INVALID_ID risk |
| Artifacts | No | NOP `force_spawn_artefacts` | Peers cannot loot artifacts |
| Stashes | Partial | Join bulk + mid-session via string-eval RPC | O(n^2) join spike |
| Backpack stashes | Partial | Join bulk + per-deploy host echo | String-eval RPC |
| Corpse looting | No | NPCs don't exist on client | Peers cannot loot corpses |
| Traders | No | — | Complete gap |
| Weather | Yes | STAGE 0 C++ msg + `OnWeatherChanged` | None notable |
| Game time | Yes | STAGE 0 C++ msg + `OnTimeChanged` | |
| Surge/Psi-storm | Yes | `OnEmissionPsy(type, bool)` typed msg | Timing drift within surge |
| Physics | No | — | Complete gap |

### Patterns to Adopt
- `OnIInteract(obj_id, type, state)` — minimal typed payload for interactables
- Emission start/stop as discrete events (not per-frame)
- Weather/time authoritative on host + join-time bulk
- Suppressing anomaly shuffle on peer

### Patterns to Avoid
- `OnICustomScriptAction` string-eval RPC for stash sync — use typed C++ messages
- `serialize_table_simple` for bulk payloads — causes O(n^2) join spike
- `alife_create_awaite` poll loop with global sentinel — timer collision bug
- Raw Lua string injection (`"db.actor:give_money(%d)"`)

---

## 12. Open Questions & Decisions

### Must-Decide Before Implementation

1. **Anomaly shuffle determinism**: Does `bind_anomaly_field.dyn_anomalies_refresh` produce identical layout on both machines given the same alife state? If not, need `ANOMALY_ZONE_STATE` message per zone. **Action**: test by running a session and comparing zone positions after shuffle.

2. **Item authority model**: Who is authoritative for world items?
   - Host-only (safest, prevents duplication) vs broadcast (faster pickup)
   - Conflict resolution: two players grab same item simultaneously
   - NPC death drops: host creates items and broadcasts, or each side creates independently?

3. **Artifact spawning**: If a peer kills an NPC near an anomaly zone, does the artifact spawn on the peer or only on the host? Determines need for `WORLD_ITEM_SPAWN` message.

4. **Destroyable scope**: 
   - Full physics destruction sync (hard, needs physics state + item spawn sync)
   - Script-event destruction only (medium, just broadcast "object X destroyed")
   - Skip entirely for now (STogether's approach)

5. **Trader concurrent access**: Can two peers buy from the same trader simultaneously? Need mutex or queue on host side.

6. **Physics scope**: 
   - All physics objects (very expensive bandwidth)
   - Only player-interacted objects (practical)
   - Only scripted physics events (minimal)
   - Skip entirely for now

7. **Container access**: Can host and peer loot the same corpse simultaneously? Need item-level locking or turn-based access.

### Estimated Complexity (Rough)

| Feature | Complexity | Dependencies |
|---------|-----------|--------------|
| Weather/Time sync | Low | None (standalone) |
| Emission sync | Low | Time sync |
| Door/Activatable sync | Low | Object ID mapping |
| Anomaly zones (static) | None | Suppress shuffle on peer |
| Container content sync | Medium | Object ID mapping, item model |
| World item sync | Medium-High | Item authority model, physics |
| Artifact sync | Medium | Anomaly zone + item sync |
| Trader sync | Medium-High | Container sync, pricing model |
| Destroyable sync | Medium-High | Physics + item spawn |
| Physics sync | High | Bandwidth budget, authority model |

### Suggested Implementation Order

1. **Weather / Time / Emissions** — standalone, immediate visible impact
2. **Doors / Activatables** — low complexity, proven STogether pattern
3. **Anomaly zone suppression** — NOP shuffle on peer, verify determinism
4. **Container content sync** — enables corpse looting on peer
5. **World item sync** — ground loot visibility, NPC death drops
6. **Artifact sync** — builds on item sync + anomaly knowledge
7. **Trader sync** — builds on container sync
8. **Destroyable objects** — builds on item sync + physics
9. **Physics sync** — last, most complex, most bandwidth-intensive
