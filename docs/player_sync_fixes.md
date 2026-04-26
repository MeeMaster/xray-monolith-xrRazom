# Player Sync Fixes — Torso Rotation & Weapon Changes

**Historical.** Player sync shipped 2026-04-26. Canonical reference: [`player_sync.md`](player_sync.md). This file documents two early fixes (torso rotation + initial weapon-change debugging); both are now part of the shipped system.

## Issue 1: Torso Rotation Problem

### Symptom
When a player looks up or down, the proxy NPC rotates from its base (feet) by the vertical axis, instead of moving its torso/head properly.

### Root Cause
The mirror NPC's `sight().update()` and `Exec_Look()` were skipped entirely for mirror NPCs in `ai_stalker.cpp:1146-1158`. This meant:
- The NET deque was correctly populated with `o_torso.pitch` values
- But the stalker animation system's `Exec_Look()` never ran to apply these values to the head bone
- Without `Exec_Look()`, the torso pitch was applied to the entire model transform instead of the head bone

### Fix
Modified `ai_stalker.cpp` to call `Exec_Look()` for mirror NPCs while still skipping `sight().update()` (the AI targeting logic):

```cpp
if (!xrr_is_mirror_npc(ID()))
{
    // Normal NPC: run full sight update + Exec_Look
    sight().update();
    Exec_Look(client_update_fdelta());
}
else
{
    // Mirror NPC: skip AI sight logic, but still apply head rotation
    Exec_Look(client_update_fdelta());
}
```

The `Exec_Look()` function in `sight_manager.cpp:103` applies head rotation via:
- `angle_lerp_bounds(head.current.pitch, head.target.pitch, ...)`
- This correctly animates the head bone instead of rotating the entire model

### Files Changed
- `src/xrGame/ai/stalker/ai_stalker.cpp` — Added `Exec_Look()` call for mirror NPCs

---

## Issue 2: Weapon Change Not Reflected

### Symptom
When a player switches weapons (via hotkeys or inventory), the proxy NPC does not update to show the new weapon.

### Root Cause
Two problems:
1. The `PLAYER_EQUIPPED` message was only sent for armor/helmet changes, not for weapon slot changes
2. The Lua code had `if IIsHost() then return end` guards that prevented the host from sending its own weapon changes to peers

The Lua callbacks `on_actor_item_take` and `on_actor_item_drop` only triggered for outfit items:

```lua
local is_outfit = sec:match("^outfit_") or sec:match("^stalker_")
local is_helm = sec:match("^helm_")
if not is_outfit and not is_helm then return end
```

And all callbacks had guards preventing host from sending:

```lua
if IIsHost() then return end  -- This was wrong!
```

This meant:
- Host weapon switches were never sent to peers
- Peer weapon switches were only sent for armor changes, not weapons

### Fix
Removed the `if IIsHost() then return end` guards and added three mechanisms to detect weapon changes:

1. **`actor_item_to_slot` callback** — Detects when items are moved to slots via inventory
2. **`actor_on_update` callback** — Periodic check (every 10 frames) for weapon changes via hotkeys
3. **State tracking** — Tracks `last_active_slot` and `last_weapon_section` to detect actual changes

The C++ `send_player_equipped()` correctly handles both cases:
- **Host**: `send_rpc_all(PLAYER_EQUIPPED, ...)` — broadcasts to all peers
- **Peer**: `send_to_host_reliable(PLAYER_EQUIPPED, ...)` — sends to host, which then relays

```lua
local function check_weapon_change()
    local actor = db.actor
    if not actor then return end

    local current_slot = actor:active_slot() or 0
    local weapon = actor:active_item()
    local weapon_section = weapon and weapon:section() or ""
    
    -- Check if slot or weapon changed
    if last_active_slot ~= current_slot or last_weapon_section ~= weapon_section then
        last_active_slot = current_slot
        last_weapon_section = weapon_section
        
        -- Send PLAYER_EQUIPPED update
        SteamGameManager():SendPlayerEquipped(visual, armor_section, weapon_section, current_slot)
    end
end
```

### Files Changed
- `xrRazom/gamedata/scripts/xrr_player_sync.script` — Added weapon change detection

---

## Issue 3: Weapon Pose (Mental State)

### Symptom
When a player has a weapon equipped (in arms, not strapped), other players see the proxy NPC standing freely with weapon down, instead of in a "weapon ready" pose.

### Root Cause
Players don't have mental states like NPCs do. The `derive_player_flags()` function only set crouch/strapped/firing flags, but never set mental state bits. This meant the proxy NPC defaulted to `eMentalStateFree`, which causes the stalker to hold weapons in a relaxed pose.

### Fix
Modified `derive_player_flags()` in `xrr_player_sync.cpp` to encode mental state based on weapon status:

```cpp
CWeapon* w = smart_cast<CWeapon*>(actor->inventory().ActiveItem());
if (w)
{
    if (w->IsWorking())
        flags |= FLAG_FIRING;
    if (w->strapped_mode())
    {
        flags |= FLAG_STRAPPED;
        // Weapon strapped → Free mental state (relaxed)
    }
    else
    {
        // Weapon in hand (not strapped) → Danger mental state (weapon ready pose)
        flags |= FLAG_MENTAL_LO;  // 01 = Danger
    }
}
// else: no weapon → Free mental state (default, bits stay 00)
```

### Mental State Mapping

| Player State | Mental State | Visual Effect |
|--------------|--------------|---------------|
| No weapon equipped | `eMentalStateFree` | Arms at sides, relaxed |
| Weapon strapped (on back) | `eMentalStateFree` | Arms at sides, relaxed |
| Weapon in hand (active slot) | `eMentalStateDanger` | Weapon raised, ready pose |
| Weapon firing | `eMentalStateDanger` + `FLAG_FIRING` | Weapon firing |

### Why This Works

The stalker animation system uses mental state to select different animation sets:
- **Free**: Relaxed standing, weapon down or holstered
- **Danger**: Combat ready, weapon raised
- **Panic**: Fleeing, weapon down

By setting `eMentalStateDanger` when the player has a weapon in hand, the proxy NPC adopts the correct combat stance with weapon raised, matching the player's actual pose.

### Files Changed
- `src/xrGame/xrRazom/sync/xrr_player_sync.cpp` — Added mental state encoding in `derive_player_flags()`

---

## Issue 3: Wrong Weapon on Host-Side Proxy

### Symptom
When a peer joins, the host sees the peer's proxy NPC with a default weapon (from NPC section) instead of the peer's actual equipped weapon.

### Root Cause
The `CLIENT_READY` message only sent visual and faction, but not the current weapon. The host spawned the proxy NPC using `sim_default_<faction>_0` which has a default weapon loadout, and there was no mechanism to equip the peer's actual weapon.

### Fix
Extended `CLIENT_READY` to include weapon info and added a weapon queue system:

**C++ Changes:**
1. `send_client_ready()` now reads the actor's active weapon and slot
2. `CLIENT_READY` packet includes `weapon_section` and `active_slot` fields
3. `handle_client_ready()` passes weapon info to Lua

**Lua Changes:**
1. `OnClientReady()` receives weapon parameters
2. `proxy_spawn_weapons` table queues weapons for proxy NPCs
3. `on_entity_net_spawn()` detects queued weapons and calls `ensure_mirror_weapon()`

### Flow
```
Peer actor → send_client_ready(visual, faction, pos, lvid, gvid, weapon, slot)
  → CLIENT_READY packet
  → handle_client_ready() → OnClientReady(weapon, slot)
  → alife_create(proxy NPC)
  → proxy_spawn_weapons[proxy.id] = {weapon, slot}
  → on_entity_net_spawn(proxy) detects queued weapon
  → ensure_mirror_weapon(proxy.id, slot, weapon)
  → C++ spawns weapon item and activates slot
```

### Files Changed
- `src/xrGame/xrRazom/net/xrr_net_send_level.cpp` — Added weapon to CLIENT_READY
- `src/xrGame/xrRazom/net/xrr_rpc_join.cpp` — Parse weapon from CLIENT_READY
- `xrRazom/gamedata/scripts/xrr_net_server.script` — Queue and equip initial weapon

---

## Testing Checklist

### Torso Rotation
- [ ] Player looks up → proxy NPC head tilts up (not entire body)
- [ ] Player looks down → proxy NPC head tilts down (not entire body)
- [ ] Player looks left/right → proxy NPC turns normally
- [ ] Proxy NPC animations remain smooth during torso rotation

### Weapon Changes
- [ ] Player switches weapon via hotkey (1-4) → proxy NPC shows new weapon
- [ ] Player switches weapon via inventory → proxy NPC shows new weapon
- [ ] Player equips new weapon → proxy NPC shows new weapon
- [ ] Player unequips weapon → proxy NPC shows empty hands
- [ ] Weapon change is reflected within ~300ms (10 frame throttle)
- [ ] Host weapon changes visible on peer clients
- [ ] Peer weapon changes visible on host and other peers

### Weapon Pose (Mental State)
- [ ] Player has no weapon → proxy NPC stands relaxed (Free)
- [ ] Player has weapon strapped → proxy NPC stands relaxed (Free)
- [ ] Player has weapon in hand → proxy NPC has weapon raised (Danger)
- [ ] Player fires weapon → proxy NPC fires with correct pose
- [ ] Player crouches with weapon → proxy NPC crouches with weapon raised
- [ ] Mental state transitions are smooth

### Initial Weapon Sync
- [ ] Peer joins with weapon equipped → host sees correct weapon
- [ ] Peer joins with no weapon → host sees empty hands
- [ ] Peer joins with different weapon attachments → host sees correct variant
- [ ] Initial weapon matches peer's actual loadout

---

## Technical Notes

### Exec_Look and Head Animation
The `CSightManager::Exec_Look()` function applies head rotation via the stalker's movement manager:
- `head.current.pitch` is lerped toward `head.target.pitch`
- The animation system reads this for head bone rotation
- This is separate from the body rotation which comes from `body.current.yaw`

For mirror NPCs:
- `m_head.current.pitch` is set from NET deque in `ai_stalker.cpp:1088`
- `m_head.target.pitch` is set from NET deque in `ai_stalker.cpp:1089`
- `Exec_Look()` lerps between them for smooth animation

### Weapon Change Detection Trade-offs
The periodic check (every 10 frames) was chosen because:
- Hotkey slot changes don't trigger `actor_item_to_slot`
- `actor_on_update` runs every frame, so we throttle to avoid overhead
- 10 frames ≈ 166ms at 60 FPS — fast enough for visual sync
- The `actor_item_to_slot` callback provides immediate response for inventory actions

---

## Related Code Paths

### Torso Rotation Flow
```
CActor (player) → cam_Active()->pitch
  → xrr_player_sync_tick() → w.w_f32(torso_pitch)
  → PLAYER_STATE packet
  → xrr_dispatch_alife_msg() → apply_net_update()
  → mon->NET.back().o_torso.pitch = torso_pitch
  → CAI_Stalker::client_Update() (mirror NPC)
  → movement().m_head.current.pitch = latest.o_torso.pitch
  → Exec_Look() → angle_lerp_bounds(head.current.pitch, ...)
  → Animation system applies to head bone
```

### Weapon Change Flow
```
CActor (player) → active_slot change
  → check_weapon_change() detects slot/weapon change
  → SendPlayerEquipped(visual, armor, weapon, slot)
  → PLAYER_EQUIPPED packet
  → xrr_dispatch_alife_msg() → handle_player_equipped()
  → ensure_mirror_weapon(mirror_id, slot, weapon_section)
  → C++ spawns weapon item in mirror NPC's inventory
  → PendingSlotActivation activates the slot
  → Mirror NPC shows new weapon
```
