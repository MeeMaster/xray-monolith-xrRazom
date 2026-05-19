# Delta Inventory Architecture — Implementation Brief

> **STATUS: IMPLEMENTED 2026-05-19** — all 7 steps shipped on `develop` plus a slot/place sync fix exposed by step 7. See commits `046c5407` through `90c24841`. Historical brief retained below for design context. As-built decisions and deviations from this brief are tracked in the project memory.

Reference: `memory/delta_inventory_architecture.md`. Status was "designed, deferred." This brief is the prep work for picking it up.

---

## 0. Goal recap

Replace `PLAYER_INVENTORY` snapshot + `PLAYER_ITEM_DROP/PICKUP` (section-keyed, no addon/ammo/upgrades/uses, 30 s heartbeat) with **ID-keyed field-mask deltas**, so:

- Workshop / cook / repair stop guessing snapshot timing (drop the deferred `CreateTimeEvent` hack).
- Mid-life mutations (reload, addon, upgrade, condition repair, food uses) reach the host immediately.
- Drop/pickup carry the same item identity end-to-end (so a scoped/upgraded weapon dropped peer-side reaches host with attachments intact).
- Snapshot demotes to recovery-only (join + drift signal).

The per-item wire primitive already exists: `XrrItemSnapshot` ([src/xrGame/xrRazom/sync/xrr_item_snapshot.h:15](src/xrGame/xrRazom/sync/xrr_item_snapshot.h#L15)).

---

## 1. Current state — what gets replaced

### 1.1 The wire (4 RPCs in scope)

| MsgType | Code | Direction | Currently carries | Fate |
|---|---|---|---|---|
| `PLAYER_INVENTORY`    | 0x4F | peer→host | full inventory blob (section + ammo/addon/slot/place/upgrades) | demoted to **recovery snapshot** (rare) |
| `REQUEST_INVENTORY`   | 0x50 | host→peer | empty (forces an immediate snapshot send) | kept; used for drift recovery |
| `PLAYER_ITEM_DROP`    | 0x2A | peer→host (and host→all on host actor) | section + pos + lvid/gvid + condition | **removed** (replaced by INV_DELTA REMOVE + spawn payload) |
| `PLAYER_ITEM_PICKUP`  | 0x2B | peer→host (and host→all on host actor) | section + pos + host_item_id | **removed** (replaced by INV_DELTA ADD + world-item release) |

`PLAYER_QUICKSLOTS = 0x52` is orthogonal — leave it alone.

Next free `XrrMsgType` slot is **0x68** (CLAUDE.md is authoritative; the memory snapshot's 0x66 is stale — mines took 0x66/0x67 on 2026-05-17).

### 1.2 The store

[src/xrGame/xrRazom/player/xrr_peer_data.h:16-26](src/xrGame/xrRazom/player/xrr_peer_data.h#L16-L26) — `PeerInventoryItem` already has the right fields (`condition`, `ammo_elapsed`, `addon_state`, `slot`, `place`, `upgrades`). Missing: a **stable item id** key, and `remaining_uses` (food/multi-use tools).

[src/xrGame/xrRazom/player/xrr_peer_db.h:35-44](src/xrGame/xrRazom/player/xrr_peer_db.h#L35-L44) — current API:
- `store_inventory(nick, money, items)` — full rebuild
- `on_item_dropped(nick, section)` — section-keyed pop
- `on_item_picked_up(nick, section, condition)` — section-keyed push (loses addon/upgrades/ammo)
- `on_trader_buy/sell` (delegate to the above two)

Storage is `xr_vector<PeerInventoryItem>` on `PeerPlayerData.inventory` ([xrr_peer_data.h:70](src/xrGame/xrRazom/player/xrr_peer_data.h#L70)). This is what the plan switches to `std::unordered_map<u32, PeerInventoryItem>`.

### 1.3 The snapshot encode/decode/save sites

All four places do the **same per-item layout** by hand — they don't share a writer. Each must learn the new `peer_item_id` field, then move to a shared writer.

| Site | Direction | File |
|---|---|---|
| Send (peer)  | `xrr_player_sync.cpp:782-823` | [src/xrGame/xrRazom/player/xrr_player_sync.cpp:782-823](src/xrGame/xrRazom/player/xrr_player_sync.cpp#L782-L823) |
| Recv (host)  | `xrr_rpc_player_sync.cpp:422-439` | [src/xrGame/xrRazom/net/xrr_rpc_player_sync.cpp:422-439](src/xrGame/xrRazom/net/xrr_rpc_player_sync.cpp#L422-L439) |
| LOAD_LEVEL re-broadcast (host→returning peer) | `xrr_net_send_level.cpp:35-50` | [src/xrGame/xrRazom/net/xrr_net_send_level.cpp:35-50](src/xrGame/xrRazom/net/xrr_net_send_level.cpp#L35-L50) |
| LOAD_LEVEL receive (peer)                     | `xrr_rpc_join.cpp:170-188`     | [src/xrGame/xrRazom/net/xrr_rpc_join.cpp:170-188](src/xrGame/xrRazom/net/xrr_rpc_join.cpp#L170-L188) |
| Sidecar save                                  | `xrr_peer_db.cpp:287-300`      | [src/xrGame/xrRazom/player/xrr_peer_db.cpp:287-300](src/xrGame/xrRazom/player/xrr_peer_db.cpp#L287-L300) (bump `XRR_PEERS_VERSION = 3 → 4`) |
| Sidecar load                                  | `xrr_peer_db.cpp:408-428`      | [src/xrGame/xrRazom/player/xrr_peer_db.cpp:408-428](src/xrGame/xrRazom/player/xrr_peer_db.cpp#L408-L428) |

`XrrItemSnapshot` already covers `condition + ammo_count + remaining_uses + addon_state + upgrades` ([src/xrGame/xrRazom/sync/xrr_item_snapshot.h:14-31](src/xrGame/xrRazom/sync/xrr_item_snapshot.h#L14-L31)). It does **not** carry `slot`/`place` (which are owner-state, not item-state). Use it as the "common item fields" block inside each new RPC and the snapshot rewrite — add `slot`/`place` as siblings, not inside `XrrItemSnapshot`.

### 1.4 The restore path (peer-side, on returning from level transition)

[src/xrGame/xrRazom/player/xrr_pending_restore.cpp:65-159](src/xrGame/xrRazom/player/xrr_pending_restore.cpp#L65-L159) — for each item in `m_inventory` it calls `alife->spawn_item(section, …)`, sets `m_fCondition`, `a_elapsed`, `m_addon_flags`, and `add_upgrade()` on the server entity, then re-runs the spawn packet through `alife->server().Process_spawn`. Returns new local ids; the peer's actor inventory is what we now want to be the source of truth, so the **new** peer-side IDs become the new `peer_item_id` going forward — the delta arch needs to publish those new IDs as `ADD_ITEM` after the restore completes (since the host's `pd->inventory` map still keys on the *old* peer's pre-transition ids).

This means: **after `try_restore()` finishes, send a `PLAYER_INVENTORY` snapshot** (now an authoritative re-key) so host rebuilds its hashmap with the new IDs. The snapshot is no longer load-bearing for mutation tracking, but it remains the canonical re-baseline.

### 1.5 The workshop hack to remove

[xrRazom/gamedata/scripts/xrr_patch_workshop.script:72-82](xrRazom/gamedata/scripts/xrr_patch_workshop.script#L72-L82) — `schedule_inventory_snapshot()` uses two `CreateTimeEvent` calls (1 s + 3 s after the craft) to force `PLAYER_INVENTORY` re-send because the engine's alife mutations don't reflect synchronously. Replace with synchronous `REMOVE_ITEM(id)` per consumed item + `ADD_ITEM(new_id, …)` for the crafted result.

Four call sites in that script all call `schedule_inventory_snapshot()`:
- `UIWorkshopCraft:Craft` (line 126)
- `UIWorkshopRepair:Repair` (line 166)
- `UICook:OnCook` (line 217)
- `UIRepair:OnRepair` (line 240)

The Lua doesn't need to send the deltas — it just needs to call its `release_item` (already in script) and `alife_create_item`. The C++ engine seams below produce the deltas automatically. **Verify in test**: confirm `alife_release` and `alife_create_item` fire `OnItemDrop`/`OnItemTake` on the actor synchronously enough that the C++ seams catch them. If not, add explicit `Notify_*` calls.

### 1.6 PvP / world-item interactions (don't break)

`xrr_world_items.h/cpp` uses `xrr_suppress_world_item` after each drop/pickup so host's normal world-item broadcast doesn't echo back to the originator ([src/xrGame/xrRazom/net/xrr_rpc_player_sync.cpp:316,397](src/xrGame/xrRazom/net/xrr_rpc_player_sync.cpp#L316-L397)). The new INV_DELTA needs the same suppression — the dropped/picked item is also a `WORLD_ITEM_SPAWN/REMOVE` event.

`xrr_container_sync.cpp:25` already gates `OnItemTake` calls during container transfers via `xrr_is_container_transfer(item->object().ID())` — keep this guard on the new C++ seams.

---

## 2. Design — the three new RPCs

Single new `XrrMsgType` slot at **0x68** (`INV_ITEM_OP`), sub-op byte selects ADD/REMOVE/MUTATE. Saves header overhead vs three separate slots.

### 2.1 Wire format

```
INV_ITEM_OP (0x68):
  u8  op                          // 0=ADD, 1=REMOVE, 2=MUTATE
  u32 peer_item_id                // peer's local CGameObject::ID() — opaque to host
  switch (op):
    ADD:    XrrItemSnapshot snap  // section + condition + ammo_count + uses + addon + upgrades
            u8 slot               // 0xFF = ruck/unslotted
            u8 place              // 0=undef, 1=slot, 2=belt, 3=ruck
    REMOVE: (nothing else)
    MUTATE: u16 field_mask        // bit field below
            [w_f32(condition)]    if BIT_CONDITION
            [w_u16(count)]        if BIT_COUNT
            [w_u16(ammo_elapsed)] if BIT_AMMO_ELAPSED
            [w_u8 (addon_state)]  if BIT_ADDON_STATE
            [w_u8 (slot)]         if BIT_SLOT
            [w_u8 (place)]        if BIT_PLACE
            [w_u8 (uses)]         if BIT_REMAINING_USES
            [u8 cnt + str[]]      if BIT_UPGRADES
```

`peer_item_id` is `CGameObject::ID()` on the peer (u16). Use **u32 on the wire and in the hashmap** — gives headroom + keeps the map key explicit; one-time cost is +2 bytes per RPC. (The plan said u32 keys; I'd stick with that.)

`field_mask` bits:
```cpp
enum InvFieldMask : u16 {
    BIT_CONDITION      = 0x0001,
    BIT_COUNT          = 0x0002,  // ammo box stack only
    BIT_AMMO_ELAPSED   = 0x0004,  // weapon magazine
    BIT_ADDON_STATE    = 0x0008,
    BIT_SLOT           = 0x0010,
    BIT_PLACE          = 0x0020,
    BIT_REMAINING_USES = 0x0040,
    BIT_UPGRADES       = 0x0080,
};
```

### 2.2 The store

```cpp
struct PeerInventoryItem {
    u32                  peer_item_id;   // NEW — key (also stored inline for sidecar)
    xr_string            section;
    u16                  count;
    float                condition;
    u16                  ammo_elapsed;
    u8                   addon_state;
    u8                   slot;
    u8                   place;
    u8                   remaining_uses; // NEW — promoted from XrrItemSnapshot
    xr_vector<xr_string> upgrades;
};

class XrrPeerDb {
    // PeerPlayerData.inventory becomes:
    //   std::unordered_map<u32, PeerInventoryItem>  inventory_by_id;
    //
    // Replace the section-keyed API:
    void on_item_add   (pcstr nick, u32 peer_item_id, const PeerInventoryItem& it);
    void on_item_remove(pcstr nick, u32 peer_item_id);
    void on_item_mutate(pcstr nick, u32 peer_item_id, u16 mask, const PeerInventoryItem& diff);

    // store_inventory becomes the recovery path (full re-key):
    void rekey_inventory(pcstr nick, u32 money,
                         const xr_vector<std::pair<u32, PeerInventoryItem>>& items);
};
```

Keep `on_trader_buy/sell` removed — trader sync goes through `TRADER_DELTA` already and shouldn't double-feed peer-inventory state. (Confirm before removing — quick grep for callers.)

---

## 3. Engine seams (peer side, where deltas originate)

All seams call into `xrr_engine_bridge.h` like the existing `xrr_on_actor_item_drop/take`. Each is a no-op on host / outside a session / for container transfers. New bridges to add:

| Trigger | Engine site | New bridge | Sends |
|---|---|---|---|
| Drop / discard      | `CActor::OnItemDrop` (existing) [Actor.cpp:2517](src/xrGame/Actor.cpp#L2517) | already wired — rewrite `xrr_on_actor_item_drop` to emit REMOVE + a WORLD_ITEM_SPAWN sibling | INV REMOVE |
| Pickup              | `CActor::OnItemTake` (existing) [Actor.cpp:2510](src/xrGame/Actor.cpp#L2510) | rewrite `xrr_on_actor_item_take` to emit ADD with full `XrrItemSnapshot::from_item` payload | INV ADD |
| Reload              | end of `CWeaponMagazined::ReloadMagazine` [WeaponMagazined.cpp:497-606](src/xrGame/WeaponMagazined.cpp#L497-L606) | `xrr_on_weapon_reload(weapon_id, new_ammo_elapsed, consumed_box_id, consumed_count)` | MUTATE(weapon, AMMO_ELAPSED) + MUTATE(box, COUNT) or REMOVE(box) if depleted |
| Addon change        | `CWeapon::OnEvent(GE_ADDON_CHANGE)` [Weapon.cpp:1170-1175](src/xrGame/Weapon.cpp#L1170-L1175) | `xrr_on_weapon_addon_change(weapon_id, new_state)` | MUTATE(weapon, ADDON_STATE) |
| Upgrade install     | `Manager::upgrade_install` [inventory_upgrade_manager.cpp:366-403](src/xrGame/inventory_upgrade_manager.cpp#L366-L403) | `xrr_on_item_upgrade_installed(item_id)` — read full upgrade list back out, send whole list | MUTATE(item, UPGRADES) |
| Repair / discrete condition write | `CScriptGameObject::SetCondition` [script_game_object.cpp:786-797](src/xrGame/script_game_object.cpp#L786-L797) — Lua-driven only, fires once per workshop/field repair | `xrr_on_item_condition_set(item_id, new_cond)` | MUTATE(item, CONDITION) |
| Eatable direct use  | end of `CEatableItem::UseBy` [eatable_item.cpp:154-164](src/xrGame/eatable_item.cpp#L154-L164) — covers player Use key on food/drink/booster | `xrr_on_eatable_use(item_id, new_uses)` | MUTATE(item, REMAINING_USES) |
| Toolkit / Lua discharge | `CEatableItem::SetRemainingUses` inline setter [eatable_item.h:49](src/xrGame/eatable_item.h#L49) — reached via `CScriptGameObject::SetRemainingUses` from Lua `utils_item.discharge` (workshop toolkits, cook ingredient stack remainder) | `xrr_on_remaining_uses_changed(item_id, new_uses)` | MUTATE(item, REMAINING_USES) |
| Lua-driven destruction (toolkit exhausted, ingredient consumed, degraded item below threshold) | `CALifeSimulatorBase::release` [alife_simulator_base.cpp:269](src/xrGame/alife_simulator_base.cpp#L269) — guard on `abstract->ID_Parent == Actor()->ID()` so only actor-owned releases fire | `xrr_on_alife_actor_item_release(item_id)` | REMOVE(item) |
| Slot/place change   | inventory `Slot/Belt/Ruck` move | option A: piggyback on the existing equipped-poll (no per-item RPC, just full re-poll); option B: new bridge. Recommend A — slot/place changes are infrequent and the equipped-poll already runs |
| Money change        | `CActor::set_money` | small one-shot RPC `INV_MONEY` (u32) — orthogonal to per-item ops. Optional; current `PLAYER_EQUIPPED` already carries money |

**Why not `CInventoryItem::ChangeCondition`?** That function fires on every bullet/shot via `Hit()` and `WeaponFire` — naive bridging floods the wire with 20-30 RPCs/sec from one peer in a firefight. The discrete-write path (`CScriptGameObject::SetCondition`, which is what `obj:set_condition` and `utils_item.degrade` both route through) catches every Lua-driven jump (workshop / field repair / degrade) without touching the per-shot attrition path at all. Attrition deltas are below human perceptual threshold over single-shot windows; they'll reconcile via snapshot recovery or future on-pickup ADD payloads.

**Why a third seam for `alife_release`?** Lua `alife_release(item)` destroys an actor-owned item **without** firing `CActor::OnItemDrop`, so the rewritten drop bridge (§3 row 1) misses it. Three vanilla flows hit this in the workshop script alone: ingredient consumption in `Craft` / `OnCook`, depleted toolkit in `Repair`, degrade-to-zero in `utils_item.degrade` / `discharge`. Without this seam the workshop hack can't be removed — host's `pd->inventory` would keep ghost items until the next recovery snapshot. The recursive-children branch in `release` (lines 279-298) handles dying-actor cascades naturally: when the actor itself is released, kids fire too, but that's exactly when the host wants to clean up the whole peer's inventory anyway.

### 3.1 Bridge placement (architectural note)

These bridges must run on the **peer process**, not host. Inside each: `if (mgr->is_host()) return;`. The host's own inventory mutations go through the local vanilla path — no RPCs needed because host *is* the authority.

Host's own actor still needs to **announce** mutations to peers for PvP / observability, but that's a host→peer broadcast that's orthogonal to this delta arch (and was never present even for the snapshot — host's inventory was never replicated). Out of scope for this work.

---

## 4. Receiving (host side)

[src/xrGame/xrRazom/net/xrr_rpc_player_sync.cpp:546-562](src/xrGame/xrRazom/net/xrr_rpc_player_sync.cpp#L546-L562) — add one case `XrrMsgType::INV_ITEM_OP → handle_inv_item_op(rd, sender)`.

```cpp
static void handle_inv_item_op(XrrReader& rd, HSteamNetConnection sender) {
    u8  op  = rd.r_u8();
    u32 pid = rd.r_u32();
    auto* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host()) return;
    xr_string nick = mgr->get_player_manager()->peer_nickname_by_conn(sender);
    if (nick.empty()) return;

    switch (op) {
    case 0: { // ADD
        XrrItemSnapshot snap; snap.read(rd);
        u8 slot = rd.r_u8();
        u8 place = rd.r_u8();
        PeerInventoryItem it;
        it.peer_item_id  = pid;
        it.section       = snap.section;
        it.condition     = snap.condition;
        it.count         = snap.ammo_count;   // see note below
        it.addon_state   = snap.addon_state;
        it.remaining_uses= snap.remaining_uses;
        it.upgrades      = snap.upgrades;
        it.slot          = slot;
        it.place         = place;
        mgr->peer_db().on_item_add(nick.c_str(), pid, it);
        break;
    }
    case 1: // REMOVE
        mgr->peer_db().on_item_remove(nick.c_str(), pid);
        break;
    case 2: { // MUTATE
        u16 mask = rd.r_u16();
        PeerInventoryItem diff{};
        if (mask & BIT_CONDITION)      diff.condition      = rd.r_f32();
        if (mask & BIT_COUNT)          diff.count          = rd.r_u16();
        if (mask & BIT_AMMO_ELAPSED)   diff.ammo_elapsed   = rd.r_u16();
        if (mask & BIT_ADDON_STATE)    diff.addon_state    = rd.r_u8();
        if (mask & BIT_SLOT)           diff.slot           = rd.r_u8();
        if (mask & BIT_PLACE)          diff.place          = rd.r_u8();
        if (mask & BIT_REMAINING_USES) diff.remaining_uses = rd.r_u8();
        if (mask & BIT_UPGRADES) {
            u8 n = rd.r_u8();
            for (u8 i = 0; i < n; ++i) {
                XrrStrView sv = rd.r_str();
                diff.upgrades.emplace_back(sv.ptr, sv.len);
            }
        }
        mgr->peer_db().on_item_mutate(nick.c_str(), pid, mask, diff);
        break;
    }
    }
}
```

**Drift detection:** if MUTATE arrives for an unknown `pid`, host calls `mgr->send_request_inventory_all()` (or per-peer) to force a recovery snapshot. Bound this to once per 5 s per peer to avoid storms.

Note on field overlap: `XrrItemSnapshot.ammo_count` is the ammo-box stack count AND a weapon magazine elapsed both currently — confirm with a quick read of `from_item`. Looking at [src/xrGame/xrRazom/sync/xrr_item_snapshot.cpp:62-66](src/xrGame/xrRazom/sync/xrr_item_snapshot.cpp#L62-L66): it's `m_boxCurr` for `CWeaponAmmo` only, so we still need `ammo_elapsed` for `CWeaponMagazined`. The ADD case has to fold that in via `from_item` extension OR send it as a sibling u16. Cleaner: extend `XrrItemSnapshot` to carry both `ammo_count` (box) and `ammo_elapsed` (weapon mag) — they're never both meaningful on the same item.

---

## 5. Lua surface

Drop `XrrPlayers():ForceSendInventorySnapshot()` calls from `xrr_patch_workshop.script`. No new Lua API needed for the deltas — the engine seams handle them.

If we want a Lua hook for "I just did something that mutates an item" (e.g. for custom mods), expose `XrrPlayers():EmitItemMutation(item_id, field_name, value)` — defer until a use case appears.

---

## 6. Migration order (revised from memory)

1. **Add `peer_item_id` + `remaining_uses` to `PeerInventoryItem`.** Switch `PeerPlayerData.inventory` to `std::unordered_map<u32, PeerInventoryItem>`. Bump sidecar `XRR_PEERS_VERSION = 3 → 4`. Update all 6 encode/decode sites in §1.3 to include the new fields. Old saves: skip (write a fresh sidecar; we're pre-1.0). [Sidecar: xrr_peer_db.cpp:213-215](src/xrGame/xrRazom/player/xrr_peer_db.cpp#L213-L215)
2. **Extend `XrrItemSnapshot`** with `u16 ammo_elapsed`. Bump version not needed — the snapshot type is internal-only (no on-disk format), but every existing caller (`CONTAINER_*`, `TRADER_*`, `ALIFE_NPC_INVENTORY`) reads/writes the same wire blob, so adding a field requires a matching reader update in all of them. Audit: `grep XrrItemSnapshot::read|write src/xrGame/xrRazom`.
3. **Add `INV_ITEM_OP = 0x68` enum + dispatch case.** Wire format per §2.1. Add `XrrPeerDb::on_item_add/remove/mutate` per §2.2.
4. **Rewire `xrr_on_actor_item_drop/take` engine bridges** ([xrr_net_manager_send.cpp:492-545](src/xrGame/xrRazom/net/xrr_net_manager_send.cpp#L492-L545)) to send `INV_ITEM_OP` REMOVE/ADD with the new fields. Keep the world-item suppression (`xrr_suppress_world_item`) — drop/pickup still need to suppress the host-side echo. Delete `PLAYER_ITEM_DROP/PICKUP` (or leave the enum slots reserved as `// removed in v…`).
5. **Add new engine bridges** at the mutation seams in §3. One at a time, with a separate commit each so regressions bisect cleanly. Order is constrained: the `alife_release` seam **must land before** the workshop hack is removed in step 6 (without it, ingredient/toolkit destruction leaves ghost items in host's `pd->inventory`). Within that constraint, order by risk:
   - `xrr_on_weapon_addon_change` (low-risk, infrequent)
   - `xrr_on_item_upgrade_installed` (low-risk, infrequent, already has `inventory_upgrade_manager` single chokepoint)
   - `xrr_on_eatable_use` (low-risk, infrequent)
   - `xrr_on_remaining_uses_changed` (low-risk; one-line setter)
   - `xrr_on_item_condition_set` (low-risk — Lua chokepoint, not the hot per-shot `ChangeCondition` path)
   - `xrr_on_alife_actor_item_release` (medium — `release` is recursive on dying actors, guard correctly on `ID_Parent == Actor()->ID()` to scope to live actor-owned items only) **← gate for step 6**
   - `xrr_on_weapon_reload` (medium — must figure out which ammo box was consumed)
6. **Drop the workshop snapshot hack** ([xrr_patch_workshop.script:72-82](xrRazom/gamedata/scripts/xrr_patch_workshop.script#L72-L82)). Verify in-game that craft / repair / cook still produce consistent host state via the new deltas — specifically that exhausted toolkits, consumed ingredients, and `degrade`-released items all disappear from `pd->inventory` immediately (the `alife_release` seam is what makes this work).
7. **Demote `PLAYER_INVENTORY` to recovery-only.** Send it: (a) once after `XrrPendingRestore::try_restore()` finishes (rekey), (b) on host's `REQUEST_INVENTORY` (already wired — fires on `ADD` for unknown id), (c) optionally on a 5-min slow heartbeat as insurance. Drop the 30 s tick in `xrr_player_inventory_tick` ([xrr_player_sync.cpp:835-865](src/xrGame/xrRazom/player/xrr_player_sync.cpp#L835-L865)).

---

## 7. Test plan (per migration step)

Each step is a separate build/test cycle since the user triggers builds and tests manually:

- **Step 1-2 (storage + snapshot):** existing snapshot flow continues to work; host's PeerDb behavior unchanged from user-visible side. Save sidecar v4 round-trips correctly.
- **Step 3 (INV_ITEM_OP plumbing only):** add the RPC handler but don't wire any senders yet. Confirm nothing fires.
- **Step 4 (drop/pickup rewire):** drop a scoped weapon, pick it back up — host should see addon+upgrades persist in `pd->inventory`. Compare against current behavior where they're lost.
- **Step 5 (per seam):** verify each seam in isolation. For reload: peer reloads a weapon, host's PeerDb shows the new `ammo_elapsed` immediately (was previously stale for up to 30 s). For addon: peer attaches a scope, host sees the bit flip. For upgrade: peer upgrades an item at a mechanic, host sees the upgrade name in `pd->inventory[id].upgrades`. For condition: peer repairs an item, host sees the condition jump.
- **Step 6 (workshop hack removed):** peer crafts ingredient → result; F5 immediately, F9, verify the crafted item persists and ingredients stay consumed. This is the regression that motivated the whole arch.
- **Step 7 (snapshot demotion):** confirm restore-after-transition still works (it should re-baseline via the post-restore snapshot send).

Single ItemSnapshot wire format change in step 2 breaks compatibility with mid-session reconnects across the upgrade — full restart required for testers. Not a real cost (single-user testing).

---

## 8. Open questions to answer before coding

1. **`CInventoryItem::ChangeCondition` rate-cap strategy.** The naive seam fires per hit. Options:
   - (a) Per-item baseline tracking in `xrr_engine_bridge` storage (1 byte per item).
   - (b) Thread-local "this is a repair, do emit" flag set by repair paths only.
   - (c) Send aggregated deltas on a tick (50ms accumulator like player-state).

   Recommend (a): cheap, doesn't tangle with vanilla call sites, fires only on real jumps (e.g. ≥0.01).

2. **Stable peer_item_id across save/load.** `CGameObject::ID()` is reassigned across save/load (engine generates new ids during alife load). If the host's `pd->inventory` map carries pre-save ids and the peer's F9'd ids differ, every item looks new. Confirmed via [xrr_pending_restore.cpp:122-124](src/xrGame/xrRazom/player/xrr_pending_restore.cpp#L122-L124): `Process_spawn` returns new server entities with new ids. **The post-restore snapshot send in §6.7 is what rebases the host's map**; this is non-optional, not just optimization.

3. **Does `alife_release` from Lua workshop trigger `CActor::OnItemDrop` synchronously?** If yes, the C++ seam catches it and Lua doesn't need to send anything extra. If no, the workshop patch needs an explicit Lua → C++ hook (`XrrPlayers():EmitItemRemove(item_id)` style). Verify with `Msg` from the bridge during a craft test.

4. **Should `trader_buy/sell` still feed into peer inventory at all?** Vanilla trader sells transfer item ownership atomically — the engine fires the same `OnItemTake`/`OnItemDrop` callbacks on the actor side, so the new bridges should catch trader transactions automatically. Remove the explicit `on_trader_*` calls from `xrr_peer_db.cpp` once §4 is verified working through normal channels. Check `xrr_rpc_alife.cpp` / `xrr_trade_sync.cpp` for who calls them today.

---

## 9. Effort estimate (refined)

| Step | Effort |
|---|---|
| 1. PeerInventoryItem + map rekey + 6 sites | ~3-4 hrs C++ |
| 2. XrrItemSnapshot ammo_elapsed field | ~30 min |
| 3. INV_ITEM_OP RPC + dispatch + PeerDb API | ~1.5 hrs |
| 4. Drop/pickup rewire + suppression | ~1 hr (delicate but small) |
| 5. Five engine seams | ~3-4 hrs total (most are <30 min each; condition rate-cap is the long one) |
| 6. Drop workshop hack + verify | ~30 min code + testing time |
| 7. Snapshot demotion | ~1 hr |

Total: **~10-12 focused hours C++** (the memory's "2-3 sessions" was right). Add testing/iteration time.

---

## 10. Files that will be touched (commit-grouping suggestion)

```
# Commit 1: storage + sidecar
src/xrGame/xrRazom/player/xrr_peer_data.h
src/xrGame/xrRazom/player/xrr_peer_db.h
src/xrGame/xrRazom/player/xrr_peer_db.cpp

# Commit 2: snapshot field + all callers
src/xrGame/xrRazom/sync/xrr_item_snapshot.h
src/xrGame/xrRazom/sync/xrr_item_snapshot.cpp
(callers in container/trader/npc-inventory sync — audit with grep)

# Commit 3: INV_ITEM_OP RPC scaffolding
src/xrGame/xrRazom/net/xrr_net_rpc.h               (add 0x68 + InvFieldMask)
src/xrGame/xrRazom/net/xrr_net_rpc.cpp             (dispatch name)
src/xrGame/xrRazom/net/xrr_rpc_player_sync.cpp     (handle_inv_item_op)
src/xrGame/xrRazom/net/xrr_net_manager_send.cpp    (rpc_inv_item_add/remove/mutate senders)

# Commit 4: drop/pickup rewire
src/xrGame/xrRazom/net/xrr_net_manager_send.cpp    (rewrite xrr_on_actor_item_drop/take)
src/xrGame/xrRazom/net/xrr_rpc_player_sync.cpp     (delete handle_player_item_drop/pickup)

# Commits 5a-5e: per engine seam
src/xrGame/Weapon.cpp                              (addon change)
src/xrGame/WeaponMagazined.cpp                     (reload)
src/xrGame/inventory_upgrade_manager.cpp           (upgrade install)
src/xrGame/eatable_item.cpp                        (use)
src/xrGame/inventory_item.cpp                      (condition change) — last, riskiest

# Commit 6: drop the hack
xrRazom/gamedata/scripts/xrr_patch_workshop.script (delete schedule_inventory_snapshot)

# Commit 7: snapshot demotion
src/xrGame/xrRazom/player/xrr_player_sync.cpp      (remove 30s heartbeat)
src/xrGame/xrRazom/player/xrr_pending_restore.cpp  (post-restore re-baseline send)
```
