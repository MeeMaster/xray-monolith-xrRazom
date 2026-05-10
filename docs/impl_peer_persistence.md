# Peer Persistence & Level Transition — Implementation Brief

## Status: Phase 1 Groups A–C implemented (2026-05-09), Phase 2 save-file sidecar implemented (2026-05-11)

## Goal

Make peer player data survive **disconnects** and **level transitions** within a session (Phase 1),
and eventually survive host save/load restarts (Phase 2). The host becomes the authoritative
owner of each peer's character state.

---

## Design Decisions (confirmed)

| Question | Answer |
|----------|--------|
| Level transition model | Peers follow host — all peers forced to host's new level |
| Persistence scope | Phase 1: in-memory (session). Phase 2: save-file sidecar |
| Death inventory model | Keep inventory on death/reconnect |
| Reconnect spawn position | Last known coords if same level; near host if different level |
| Primary peer identity | Player name (case-insensitive) |
| Duplicate name handling | Reject connection (already implemented for active peers) |
| Peer level load model | **Direct level load** — engine hook in `net_start2()` overrides actor graph vertex, eliminates fake_start for peers |

---

## Implemented State

| Component | State | Notes |
|-----------|-------|-------|
| `PeerPlayerData` struct | **Implemented** (Group A) | In-memory DB keyed by lowercase nickname |
| `XrrPeerDb` | **Implemented** (Group A) | `ensure()`, `find()`, `has()`, `clear()` — on `XrrNetManager` |
| Write-through capture | **Implemented** (Group A) | CLIENT_READY / PLAYER_STATE / PLAYER_EQUIPPED write to `m_peer_db` |
| Reconnect identity | **Implemented** (Group B) | HELLO resolves returning peers; `has_peer_data_lua` checks `has_character` |
| `has_peer_file()` → `HasPeerData()` | **Implemented** (Group B) | Lua calls `GameManager:HasPeerData(nick)` to decide SHOW_START vs LOAD_LEVEL |
| Direct level load | **Implemented** (Group C) | Engine hook overrides actor graph vertex in `net_start2()` — single level load, no fake_start |
| ChangeLevel guard | **Implemented** (Group C) | `xrr_patch_common` wraps `ChangeLevel` to suppress vanilla faction-start transition during join |
| LOAD_LEVEL pre-game trigger | **Implemented** (Group C) | `try_start_game()` in C++ calls `ui_main_menu.INSTANCE:StartGame()` for returning peers |
| Proxy lifecycle | Spawned on CLIENT_READY, destroyed on disconnect | No state captured before release |
| PLAYER_INVENTORY (0x4F) | **Not yet** | Peer → host inventory snapshot |
| Host level-change hook | **Not yet** | Broadcast LOAD_LEVEL to all peers on host transition |

---

## Group C: Direct Level Load (2026-05-09)

Eliminates fake_start for peer joins — the engine loads the host's target level directly
in a single level load instead of the previous three-load chain
(fake_start → faction start → host level).

### Engine boot hook

`xrr_override_actor_level()` in `Level_start.cpp` fires between `Server->Connect()` and
`Server->SLS_Default()` in `net_start2()`. When a pending join exists:

1. Retrieves actor server entity (ID 0) from alife
2. Moves actor from fake_start graph vertex to target via `graph.remove()` / `graph.add()`
3. Sets `m_tGraphID`, `m_tNodeID`, `o_Position` to host-supplied coords
4. Calls `CALifeGraphRegistry::reinitialize_level()` — deletes old `m_level` cache, rebuilds
   for target level so `level_name()` returns the correct level
5. Engine proceeds with `SLS_Default()` → loads target level geometry → actor goes online

### Pre-game trigger

For returning peers (LOAD_LEVEL on main menu), `try_start_game()` in `xrr_rpc_join.cpp` calls
`ui_main_menu.INSTANCE:StartGame()` to trigger the engine boot. New peers go through the
faction UI which calls `StartGame()` on user pick.

### ChangeLevel guard

`xrr_patch_common.script` wraps `ChangeLevel` to suppress the vanilla faction-start transition
(`ui_mm_faction_select.actor_on_first_update`) that would otherwise fire after the peer loads.
Guard: `IIsClient() and not _G.GameLoaded` — active only during the brief window before
xrr_callbacks sets `GameLoaded = true`.

### Files changed

| File | Change |
|------|--------|
| `alife_graph_registry.h/.cpp` | `reinitialize_level()` — public method to rebuild level cache |
| `Level_start.cpp` | `xrr_override_actor_level()` hook in `net_start2()` |
| `xrr_net_manager.h` | `pending_join_*()` read-only accessors, `is_game_loaded()` |
| `xrr_net_manager.cpp` | Removed dead `xrr_do_pending_join` Lua call from `update()` |
| `xrr_rpc_join.cpp` | `try_start_game()`, called from `handle_load_level` when pre-game |
| `xrr_net_send_level.cpp` | Removed fake_start guard from `on_local_actor_net_spawned` |
| `xrr_callbacks.script` | Removed fake_start early return from `actor_on_first_update` |
| `xrr_net_client.script` | Removed fake_start condition from `OnLoadLevel` |
| `xrr_core.script` | Removed dead `_G.xrr_do_pending_join` function |
| `xrr_patch_common.script` | ChangeLevel guard for co-op join |

---

## Phase 1: In-Memory Peer Persistence

### 1.1 PeerPlayerData — the authoritative peer record

New C++ struct in `src/xrGame/xrRazom/player/xrr_peer_data.h`:

```cpp
struct PeerInventoryItem {
    xr_string   section;        // e.g. "wpn_ak74"
    u16         count;          // stack size (ammo boxes, meds)
    float       condition;      // [0..1]
    u16         ammo_elapsed;   // loaded magazine (weapons only)
    u8          addon_state;    // scope/silencer/GL bitfield
};

struct PeerPlayerData {
    // -- Identity (immutable after first join) --
    xr_string               nickname;       // primary key (case-insensitive)
    u64                     netid;          // latest known Steam/LAN ID
    xr_string               faction;        // "stalker", "dolg", etc.

    // -- Visual / equipment (updated from PLAYER_EQUIPPED) --
    xr_string               visual;         // body mesh
    xr_string               armor_section;  // outfit section
    xr_string               weapon_section; // active weapon section
    u8                      active_slot;    // 0 = holstered
    u8                      addon_state;    // scope/silencer/GL
    s8                      fire_mode;      // fire mode index
    u8                      gl_mode;        // grenade launcher mode

    // -- Positional (updated from PLAYER_STATE) --
    xr_string               last_level;     // level name at last capture
    Fvector                 last_pos;       // world position
    u32                     last_lvid;      // level vertex
    u32                     last_gvid;      // game vertex
    float                   last_yaw;       // body heading
    float                   last_aim_yaw;   // aim direction

    // -- Vitals (updated from PLAYER_STATE) --
    float                   health;         // [0..1]
    float                   radiation;      // [0..1]

    // -- Inventory (snapshot — updated on key events) --
    xr_vector<PeerInventoryItem>  inventory;
    u32                     money;

    // -- Lifecycle --
    bool                    connected;      // currently online
    bool                    has_character;   // true after first CLIENT_READY (ever)
    u32                     proxy_host_id;  // server object ID of live proxy (0 if released)
};
```

**Storage:** `std::unordered_map<xr_string, PeerPlayerData> m_peer_db` on `XrrNetManager`, keyed by **lowercase nickname**. Persists for the lifetime of the session (not wiped by `remove_peer()`).

### 1.2 Identity Resolution in HELLO

Current flow (`xrr_net_handshake.cpp`):

```
HELLO arrives → check dup netid → check dup nickname → reject or accept
```

New flow:

```
HELLO arrives
  → check dup netid in active peers → reject "already connected"
  → lookup nickname (case-insensitive) in m_peer_db:
      → found + connected == true  → reject "nickname taken"
      → found + connected == false → RECONNECT path (returning player)
      → not found                  → NEW PLAYER path (first join)
  → also check vs host nickname   → reject "nickname taken"
```

On reconnect, update `PeerPlayerData.netid` to the new connection's netid (peer may have a different LAN ID after restart — name is the stable key).

### 1.3 Continuous State Capture (host side)

The host already receives PLAYER_STATE and PLAYER_EQUIPPED every tick. We add a thin write-through to `m_peer_db`:

| Message | Fields captured → PeerPlayerData |
|---------|----------------------------------|
| PLAYER_STATE (0x22) | `last_pos`, `last_yaw`, `last_aim_yaw`, `health`, `radiation`, `last_lvid`, `last_gvid` |
| PLAYER_EQUIPPED (0x23) | `visual`, `armor_section`, `weapon_section`, `active_slot`, `addon_state`, `fire_mode`, `gl_mode` |
| CLIENT_READY (0x14) | `faction`, `visual`, initial `weapon_section`, `active_slot`, set `has_character = true` |

**Key:** PLAYER_STATE doesn't currently carry `lvid/gvid` — these are only in CLIENT_READY. Either:
- (A) Add lvid/gvid to PLAYER_STATE delta mask (2× u32 extra per tick — acceptable at 50 Hz? ~8 bytes, probably fine with delta mask gating), or
- (B) Set `last_level` from the level name at CLIENT_READY time, and `last_lvid/gvid` from position-to-vertex lookup on host side during capture

**Recommendation:** (B) — the host can compute `level_vertex_id` from `last_pos` via `ai().level_graph().vertex_id(pos)` whenever it needs the vertex. Avoid bloating the per-tick packet. `last_level` is set on CLIENT_READY and never changes within a level (peers always follow host).

### 1.4 Inventory Snapshot

**Problem:** The host does NOT maintain a running model of the peer's inventory. `PLAYER_ITEM_DROP/PICKUP` are fire-and-forget. The proxy NPC on host only holds the active weapon. We need a new mechanism to get the peer's full inventory to the host.

**Solution: `PLAYER_INVENTORY` message (new, 0x4F)**

Direction: **peer → host** (reliable, on-demand)

The peer serializes its full `db.actor` inventory and sends it to the host. Host writes it into `PeerPlayerData.inventory`.

**When peer sends PLAYER_INVENTORY:**

1. **On host request before level transition** — host sends a lightweight `REQUEST_INVENTORY` (0x50) to all peers. Peers respond with `PLAYER_INVENTORY`. Host waits (with timeout) before proceeding with ChangeLevel.
2. **Periodically as heartbeat** — e.g. every 30s, peer sends a full snapshot. Limits data loss on crash to 30s of looting.
3. **On significant change** — after trade completes, after picking up/dropping item (debounced 2s).

**Wire format:**

```
u32  money
u16  item_count
for each item:
    str  section
    u16  count          // stack size (ammo, meds)
    f32  condition       // [0..1]
    u16  ammo_elapsed    // loaded magazine (weapons)
    u8   addon_state     // scope/silencer/GL bitfield
    u8   slot            // which inventory slot (0xFF = ruck)
```

**Peer-side serialization (Lua):**

```lua
-- iterate actor's inventory
db.actor:iterate_inventory(function(owner, item)
    -- pack: item:section(), item:condition(), ammo_elapsed, addons, slot
end, db.actor)
```

**Host-side storage:** Overwrites `PeerPlayerData.inventory` vector entirely on each receive. No delta tracking — full snapshot is simpler and more robust.

**Fallback for crash disconnect:** If peer crashes without sending final inventory, host uses the last received snapshot (possibly up to 30s stale). Acceptable for Phase 1.

**Money:** NOT currently synced to host. The trade system (`xrr_trade_sync.cpp`) only tracks the **NPC trader's** balance — never the peer player's. Peer money exists only at `db.actor:money()` on the peer. Two options:
- (A) **Peer sends money in PLAYER_EQUIPPED** — piggyback a `u32 money` at the tail. Low-bandwidth (only on change). Requires peer to actually detect changes.
- (B) **Snapshot on demand** — host requests money from peer before level transition or disconnect. Simpler, but adds latency (can't capture if peer crashes).
- **Recommendation:** (A) — add to PLAYER_EQUIPPED tail. Peer already polls equipment changes; add a money delta check in the same poller.

### 1.5 Level Transition Flow (Host Initiates)

```
Host player walks into level changer
  │
  ├─ 1. Host captures all peer states → m_peer_db
  │     (iterate each connected peer's proxy → snapshot inventory, pos, vitals)
  │
  ├─ 2. Host releases all peer proxies (alife destroy + entity_released broadcast)
  │     (proxy_host_id = 0, connected stays true)
  │
  ├─ 3. Host sends LOAD_LEVEL to each peer with new level coords
  │     (peers are NOT disconnected — GNS connection stays alive)
  │
  ├─ 4. Host goes through its own level load (engine ChangeLevel)
  │     (C++ state survives: m_peer_db, m_peers, GNS connections all persistent)
  │     (Lua state RESETS: script VM restarts on level load)
  │
  ├─ 5. Peers receive LOAD_LEVEL → clear mirrors → ChangeLevel to new level
  │
  ├─ 6. Peers arrive on new level → send CLIENT_READY
  │
  └─ 7. Host receives CLIENT_READY for returning peer:
        ├─ has_character == true → skip faction UI (already done in step 3's SendLoadLevel)
        ├─ Spawn proxy at SAVED position (if last_level matches, use last_pos; otherwise near host)
        ├─ Restore saved inventory onto proxy
        ├─ Run join sync (Phase A + B) for the new level's state
        └─ Peer renders normally
```

**Critical timing issue:** Between step 4 and step 7, the host is loading the new level. During this time:
- GNS poll thread keeps the connection alive (runs independently of game loop)
- RPC queue buffers incoming CLIENT_READY messages
- Once host's actor spawns and `update()` resumes, queued RPCs drain normally
- The `m_peer_db` in C++ survives the level load (it's on `XrrNetManager`, which is a singleton)

**Lua VM restart concern:** All Lua state (player_nicknames, player_ready, cleanup hooks) resets on level load. `xrr_net_server.on_game_start()` re-registers cleanup hooks. `player_ready` map is empty — peers sending CLIENT_READY will be treated as fresh arrivals by Lua. This is actually fine because `OnClientReady` checks `player_ready[netid]` to prevent duplicates — the cleared map lets the returning peer through.

### 1.6 Reconnect Flow (Peer Disconnected + Rejoins Same Session)

```
Peer disconnects (crash, alt-F4, network drop)
  │
  ├─ Host: on_connection_changed → remove_peer(netid)
  │   ├─ Capture proxy state → m_peer_db (inventory, pos, vitals)
  │   ├─ Release proxy
  │   ├─ m_peer_db[nickname].connected = false
  │   └─ m_peer_db[nickname].netid cleared (will be re-set on reconnect)
  │
  ├─ ... time passes ...
  │
  └─ Same player reconnects with same nickname:
      ├─ HELLO → nickname lookup in m_peer_db → found, connected==false → RECONNECT
      ├─ Update netid, set connected = true
      ├─ has_peer_file() equivalent → true → SendLoadLevel (NOT SendShowStart)
      │   (peer skips faction UI entirely)
      ├─ Peer loads level → CLIENT_READY
      └─ Host spawns proxy with saved state:
          ├─ last_level == current → spawn at last_pos
          ├─ last_level != current → spawn near host
          └─ Inventory restored from snapshot
```

### 1.7 Inventory Restore Protocol

New message: `PEER_INVENTORY_RESTORE` (0x4F)

Direction: **host → peer** (reliable, after proxy spawn)

Purpose: Tell the peer-side what items the proxy should have, so the peer can verify/display correctly. On the host side, items are spawned as proxy NPC children via `alife_create` during proxy spawn.

Wire format:
```
u8  item_count
for each item:
    str  section
    u16  count
    f32  condition
    u16  ammo_elapsed
    u8   addon_state
```

**Host-side spawn:** After `SpawnPeerProxy()`, iterate `PeerPlayerData.inventory` and call `alife()->spawn_item(section, proxy_pos, ...)` for each item, then `Slot()` the active weapon/armor. This replaces the current "drain default supplies + force our weapon" pattern.

**Alternative (simpler):** Don't use a new message. Just spawn items as proxy children on host (server-authoritative). The peer doesn't need to know the inventory list — it only sees the proxy's visual + weapon, which come from `PLAYER_EQUIPPED` as before. The proxy's children are engine-managed.

**Recommendation:** The simpler approach. The peer doesn't manage the proxy's inventory — host does. We only need to ensure the correct weapon is in the proxy's hands (already handled by `register_proxy_spawn_weapon`).

### 1.8 Required Changes Summary

| File | Change |
|------|--------|
| **NEW** `xrr_peer_data.h` | `PeerPlayerData`, `PeerInventoryItem` structs |
| `xrr_net_manager.h` | Add `m_peer_db` map, `peer_data(nickname)` accessor |
| `xrr_net_manager.cpp` | Don't wipe `m_peer_db` in `remove_peer()`. Wipe only in `end_session()` |
| `xrr_net_handshake.cpp` | Reconnect path: lookup by nickname in `m_peer_db` |
| `xrr_rpc_player_sync.cpp` | Write-through to `m_peer_db` on PLAYER_STATE / PLAYER_EQUIPPED |
| `xrr_rpc_player_sync.cpp` | New: handle `PLAYER_INVENTORY` (0x4F) → store in `m_peer_db` |
| `xrr_net_manager_send.cpp` | New: `send_player_inventory()` peer→host, `request_inventory_all()` host→peers |
| `xrr_net_rpc.h` | New: `PLAYER_INVENTORY = 0x4F`, `REQUEST_INVENTORY = 0x50` |
| `xrr_rpc_join.cpp` | `handle_client_ready()` — check `has_character`, branch spawn logic |
| `xrr_peer_proxy.cpp` | `spawn_peer_proxy()` — accept optional inventory for restore |
| `xrr_net_send_level.cpp` | New: `send_load_level_all()` — broadcast to all peers |
| `xrr_net_server.script` | `has_peer_file()` → call C++ `HasPeerData(nickname)` |
| `xrr_net_server.script` | `OnClientReady` — pass saved inventory flag to proxy spawn |
| `xrr_core.script` | Hook level-change interceptor to notify C++ before transition |
| `xrr_player_sync.script` | Peer-side: inventory serialization + periodic/on-change send |

### 1.9 Host Level-Change Hook

Currently `ChangeLevel` is intercepted in `xrr_core.script` only for the **peer** (join flow). For the **host**, we need to intercept the engine's level-change trigger.

**Options:**
- (A) **C++ hook in `CLevel::net_Save` or the level-changer script** — `Level_Changer.script` calls `ChangeLevel()`. We can hook before it fires.
- (B) **Anomaly's `on_before_level_changing` callback** — if it exists in Anomaly's callback system.
- (C) **Monkey-patch `ChangeLevel` globally** (already done for peer join) — extend the interceptor to also handle host transitions.

**Recommendation:** (C) — the `ChangeLevel` interceptor in `xrr_core.script` already wraps the global function. Extend it: if `GameManager:IsHost()` and `GameManager:HasActivePeers()`, capture peer states and send LOAD_LEVEL to all peers before proceeding.

However, ChangeLevel is **async** — it queues the level change, doesn't execute it synchronously. So the sequence is:
1. Interceptor fires → capture all peer states → send LOAD_LEVEL → proxy release
2. Engine processes the queued level change (may be next frame)
3. Level loads on host

The capture + send must happen **before** the level-change queue is processed. Since the interceptor runs in the same frame, this should be safe.

---

## Phase 2: Save-File Integration (implemented 2026-05-11)

### 2.1 Sidecar File

Anomaly saves live in `$app_data_root$/savedgames/`. Each save produces:
- `savename.scop` — binary alife + engine state
- `savename.scoc` — script custom data (actor pstor, etc.)

We add a third file:
- `savename.xrr_peers` — binary peer player data

**Why sidecar:** Touching `.scop`/`.scoc` format risks breaking vanilla save compatibility. A separate file is safe — if missing, peers just have no saved data (graceful degradation to Phase 1).

### 2.2 Save Hook

Hooked directly in C++ in `alife_storage_manager.cpp` after the main `.scop` write completes:

```cpp
// alife_storage_manager.cpp:110-111, after FS.w_close(writer):
if (auto* mgr = XrrNetManager::get())
    mgr->peer_db().save(save_name);
```

**Skip guard:** `XrrPeerDb::save()` returns early if no peer has `has_character == true`. Solo saves never overwrite an existing sidecar from a prior co-op session.

### 2.3 Load Hook

Hooked in `XrrNetManager::start_host()` and `start_host_lan()`:

```cpp
if (m_peer_db.empty() && g_last_saved_game[0])
    m_peer_db.load(g_last_saved_game);
```

**Why here, not in `alife_storage_manager::load()`:** `XrrNetManager` is a lazy singleton — it may not exist when the engine loads a save. By hooking in `start_host[_lan]()`, we guarantee the manager exists. The `m_peer_db.empty()` guard prevents overwriting fresh in-memory data from an active session.

### 2.4 Binary Format (v1)

```
u32   magic    = 0x52525058  ("XPRR")
u32   version  = 1
u32   count    = peers with has_character

Per peer:
  stringZ      nickname
  u64          netid
  stringZ      faction, visual, armor_section, helmet_section,
               detector_section, torch_section, weapon_section
  u8           active_slot, addon_state
  s8           fire_mode
  u8           gl_mode
  stringZ      last_level
  fvector3     last_pos
  float        last_yaw, last_aim_yaw, health, radiation
  u32          money
  stringZ[4]   quick_slots
  u8           has_character
  u16          inventory_count
  Per item:  stringZ section, u16 count, float condition,
             u16 ammo_elapsed, u8 addon_state, u8 slot, u8 place
```

### 2.5 Files Changed

| File | Change |
|------|--------|
| `xrr_peer_db.h` | `save()`, `load()`, `has_any_character()` declarations |
| `xrr_peer_db.cpp` | Binary serialization via engine `IWriter`/`IReader` |
| `alife_storage_manager.cpp` | Include + 2-line save hook after `.scop` write |
| `xrr_net_manager.cpp` | Extern `g_last_saved_game` + load hook in `start_host`/`start_host_lan` |

### 2.6 Risks & Mitigations

| Risk | Mitigation |
|------|------------|
| Save made with peers → loaded without mod | `.xrr_peers` file ignored; main save unaffected |
| Corrupt/truncated sidecar | Magic + version + count validation; per-peer `eof()` check; log + skip |
| Solo save after co-op | `has_any_character()` guard skips write → preserves old sidecar |
| Orphaned sidecar on save delete | Harmless (~1-10 KB); no cleanup hook for v1 |

---

## Resolved Questions

1. **Money sync** — RESOLVED: Peer money is NOT tracked on host. Trade system (`xrr_trade_sync.cpp:318`) only syncs NPC trader balances via TRADER_DELTA. **Fix:** add `u32 money` to PLAYER_EQUIPPED tail (see §1.4).

2. **Peer inventory on host** — RESOLVED: Host does NOT maintain a running peer inventory. `PLAYER_ITEM_DROP` (0x2A) spawns a world object; `PLAYER_ITEM_PICKUP` (0x2B) destroys a world object. Both fire-and-forget — neither updates a per-peer item list. Proxy NPC only holds the active weapon. **Fix:** peer sends full inventory snapshot to host (new `PLAYER_INVENTORY` message) periodically or on key events (level transition, disconnect warning). See §1.4.

3. **Quest state per peer** — RESOLVED: Host-authoritative. Peers inherit host's info portions (`JOIN_INFO_PORTIONS`) and pstor (`JOIN_ACTOR_PSTOR`) on every join. No per-peer quest/info persistence needed.

4. **Actor pstor per peer** — RESOLVED: Host-authoritative. `JOIN_ACTOR_PSTOR` (0x17) is a one-way host→peer copy via `save_var(db.actor, key, value)`. Peers don't send pstor back. Re-sync on every join/transition.

5. **`last_level` field purpose** — Purely a comparison key: if `last_level != host_current_level`, spawn near host instead of at `last_pos`. Peers always follow host; multi-level is never happening.

---

## Implementation Order

```
1. PeerPlayerData struct + m_peer_db on XrrNetManager
2. HELLO reconnect path (nickname lookup in m_peer_db)
3. Write-through from PLAYER_STATE / PLAYER_EQUIPPED → m_peer_db
4. PLAYER_INVENTORY (0x4F) message: peer→host full inventory snapshot
5. REQUEST_INVENTORY (0x50) message: host→peers (pre-transition demand)
6. Inventory restore on proxy spawn (returning peer)
7. Host level-change hook: ChangeLevel interceptor → request inventory → LOAD_LEVEL broadcast
8. has_peer_file() → calls C++ HasPeerData()
9. Reconnect spawn position logic (same level = last pos, different = near host)
10. Money sync: add u32 money to PLAYER_EQUIPPED tail
---
11. (Phase 2) Save/load sidecar file
12. (Phase 2) actor_binder_mp:save/load hooks
```
