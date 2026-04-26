# Player Sync — Implementation Brief

**Historical.** Player sync shipped 2026-04-26. Canonical reference: [`player_sync.md`](player_sync.md). This file documents the original implementation plan; some details (handler file split, flag bit additions, addon-state field) evolved during development.

> Derived from `docs/player_sync_plan.md` with concrete reuse decisions against the current codebase.
> Read alongside: `xrr_mirror_apply.cpp`, `xrr_ai_broadcast.cpp`, `xrr_ai_flags.h`, `xrr_net_rpc.h`.

---

## Framing

A peer's player is represented on every other client as a **CAI_Stalker mirror** — the exact same entity class used for NPC mirrors.  
The entire spawn/setup/registry infrastructure (`PendingMirrorSpawn`, `register_mirror()`, NET deque interpolation, `apply_stalker_flags()`, weapon management) is **reused verbatim**.  

The only structural difference from NPC sync:

| NPC mirrors | Player mirrors |
|---|---|
| Host reads stalker game state → sends `ALIFE_NPC_STATE_BULK` | Peer reads its own `CActor` → sends `PLAYER_STATE` to host → host relays |
| Host A-Life drives the NPC | Host A-Life is suppressed; peer is source of truth |
| Visual/weapon set at spawn, changes via `ALIFE_NPC_WEAPON_CHANGE` | Visual/weapon can change via `PLAYER_EQUIPPED` (reliable, on-change) |

---

## Reused without modification

Everything listed here compiles and runs today — we wire it in, not rewrite it.

### Wire layer
- `XrrRpcDispatcher::broadcast_unreliable()` — [xrr_net_rpc.cpp:56](../src/xrGame/xrRazom/net/xrr_net_rpc.cpp#L56): already exists, used by `XrrAiBroadcast`.
- `XrrNetManager::send_rpc_all_unreliable()` — [xrr_net_manager.h:149](../src/xrGame/xrRazom/net/xrr_net_manager.h#L149): already exists.
- `XrrWriter` / `XrrReader` — [xrr_buf.h](../src/xrGame/xrRazom/core/xrr_buf.h): serialization layer, no changes.

### Apply helpers (peer-side, called from the new receive path)
- `apply_net_update()` — [xrr_mirror_apply.cpp:61](../src/xrGame/xrRazom/sync/xrr_mirror_apply.cpp#L61): push NET deque entry; identical call signature.
- `apply_stalker_flags()` — [xrr_mirror_apply.cpp:145](../src/xrGame/xrRazom/sync/xrr_mirror_apply.cpp#L145): body/movement/mental state + strap + fire edge. Player dummy NPC is a `CAI_Stalker`, same path.
- `apply_firing_state()` — [xrr_mirror_apply.cpp:118](../src/xrGame/xrRazom/sync/xrr_mirror_apply.cpp#L118): edge-detected `kWPN_FIRE` start/stop; `m_mirror_last_flags` already handles it.
- `apply_strapped_mode()` — [xrr_mirror_apply.cpp:87](../src/xrGame/xrRazom/sync/xrr_mirror_apply.cpp#L87).

### Flag encoding
- `AiFlagBit` enum — [xrr_ai_flags.h:8](../src/xrGame/xrRazom/sync/xrr_ai_flags.h#L8): all bits apply directly to a player actor (`FLAG_CROUCH`, `FLAG_FIRING`, `FLAG_STRAPPED`, mental bits).
- `derive_flags_stalker()` — [xrr_ai_broadcast.cpp:58](../src/xrGame/xrRazom/sync/xrr_ai_broadcast.cpp#L58): read this for reference; for player we write an equivalent `derive_player_flags(CActor*)`.

### Delta mask type
- `AiStateMask` — [xrr_net_rpc.h:49](../src/xrGame/xrRazom/net/xrr_net_rpc.h#L49): reuse `AI_POS`, `AI_YAW`, `AI_AIM`, `AI_HEALTH`, `AI_FLAGS`, `AI_DEAD`. Add two player-only bits at the end.

### Mirror registry
- `XrrNetManager::register_mirror()` / `is_mirror_client()` / `mirror_client_id()` — player dummy NPC goes through the exact same registry. `xrr_is_mirror_npc()` guards it on both sides without change.
- `ensure_mirror_weapon()` / `release_mirror_weapon()` — [xrr_net_manager.h:122](../src/xrGame/xrRazom/net/xrr_net_manager.h#L122): player dummy NPC weapon updates use this existing path.
- `m_mirror_last_flags` — [xrr_net_manager.h:194](../src/xrGame/xrRazom/net/xrr_net_manager.h#L194): fire-edge tracking; player dummy NPC keyed by its client_id, same as NPC mirrors.

### Actor state reference
- `CActorMP::fill_state()` — [actor_mp_client_export.cpp:40](../src/xrGame/actor_mp_client_export.cpp#L40): source for field accessors: `r_model_yaw`, `unaffected_r_torso.yaw/pitch`, `mstate_real`, `GetfHealth()`, `g_Radiation()`.

### Spawn/setup pipeline
- `PendingMirrorSpawn` / `PendingMirrorSetup` — [xrr_net_manager.h:218](../src/xrGame/xrRazom/net/xrr_net_manager.h#L218): player dummy NPC spawn is queued here, fields identical.
- `drain_pending_mirror_spawns()` / `drain_pending_mirror_setups()`: no changes.
- `send_client_ready()` — already sends `visual`, `faction`, spawn position. The host uses these to kick off the dummy NPC spawn (same path as today, no change).

---

## New enum entries

```cpp
// xrr_net_rpc.h — append after GRENADE_THROW (0x21)
PLAYER_STATE    = 0x22,  // unreliable 20 Hz: per-player position/state stream
PLAYER_EQUIPPED = 0x23,  // reliable on-change: armor visual + weapon section
```

### Extended delta mask bits

```cpp
// xrr_net_rpc.h — AiStateMask additions (player-only, no collision with NPC bits)
PLAYER_RADIATION = 0x0200,  // radiation level changed
PLAYER_FULL      = 0x8000,  // force full snapshot (first send to a new peer)
```

---

## Wire formats

### PLAYER_STATE (0x22) — unreliable, ~20 Hz

Sent peer→host; host applies to local dummy NPC + relays verbatim to all other peers.  
Sent host→peers directly for the host player.  
The `sender_netid` field lets recipients identify whose state this is.

```
sender_netid : u64
mask         : u16            (AiStateMask | PLAYER_RADIATION | PLAYER_FULL)
[AI_POS]       pos   : 3×f32
[AI_YAW]       body_yaw : f32
[AI_AIM]       torso_yaw : f32, torso_pitch : f32
[AI_HEALTH]    health : f32   (0.0–1.0)
[AI_FLAGS]     flags : u8, slot : u8, vtier : u8
[AI_DEAD]      (no payload; bit alone signals death)
[PLAYER_RADIATION] radiation : f32
```

Total worst case (all bits set): 8 + 2 + 12 + 4 + 8 + 4 + 3 + 4 = 45 bytes. Well within MTU.

### PLAYER_EQUIPPED (0x23) — reliable, sent on armor or weapon change

```
sender_netid    : u64
visual_name     : str   (resolved Lua-side: actor visual path, e.g. "actors\stalker_xxx.ogf")
armor_section   : str   (ltx section name; "" = no armor)
weapon_section  : str   ("" = empty hand)
active_slot     : u8
```

Recipient calls `ensure_mirror_weapon(dummy_client_id, active_slot, weapon_section)` (existing path) and queues a visual-change callback into Lua for the skin update.

---

## A-Life suppression on host

**Problem**: the host has a CAI_Stalker dummy NPC for each peer. `XrrAiBroadcast::write_entity()` iterates all online entities including it — broadcasting stale A-Life data over the player's own state stream.

**Fix**: track player dummy host-IDs in `XrrNetManager`. Skip them in `write_entity`.

### Data
```cpp
// xrr_net_manager.h private section
std::unordered_set<u32> m_player_dummy_host_ids;  // host_ids of peer-actor dummies (host only)
std::unordered_map<u64, u32> m_netid_to_dummy_host_id;  // peer_netid → dummy host_id (host only)
std::unordered_map<u64, u16> m_netid_to_dummy_client_id; // peer_netid → mirror client_id (peer only)
```

### New public methods on XrrNetManager
```cpp
void register_player_dummy(u64 peer_netid, u32 host_id, u16 client_id);
void release_player_dummy(u64 peer_netid);
bool is_player_dummy(u32 host_id) const;         // host-side check for broadcast skip
u16  player_dummy_client_id(u64 peer_netid) const; // peer-side mirror lookup
u32  player_dummy_host_id(u64 peer_netid)   const; // host-side apply lookup
```

### Skip in xrr_ai_broadcast.cpp
```cpp
// XrrAiBroadcast::write_entity() — first line after resolving host_id
if (mgr->is_player_dummy(host_id)) return 0;  // peer is source of truth, skip
```

`is_player_dummy()` is O(1) unordered_set lookup — no measurable overhead in the 30 Hz loop.

---

## Send path — local player

Called from `XrrNetManager::update()` after the existing AI broadcast tick, at ~20 Hz (same throttle pattern).

**New file**: `src/xrGame/xrRazom/sync/xrr_player_sync.h` / `.cpp`

```cpp
// xrr_player_sync.h
struct XrrPlayerSentState {
    Fvector pos        { 0.f, 0.f, 0.f };
    float   body_yaw   { 0.f };
    float   torso_yaw  { 0.f };
    float   torso_pitch{ 0.f };
    float   health     { -1.f };   // -1 = unknown baseline
    float   radiation  { 0.f };
    u8      flags      { 0 };
    u8      slot       { 0xFF };
    u8      vtier      { 0 };
};

void xrr_player_sync_tick(XrrNetManager* mgr);   // called from update()
void xrr_player_sync_send_full(XrrNetManager* mgr, u64 to_netid); // join-time full snapshot
void xrr_player_sync_reset();                    // on level transition
```

`xrr_player_sync_tick()` logic:

1. `CActor* actor = smart_cast<CActor*>(Level().CurrentViewEntity())` — local player.
2. If null or `!actor->g_Alive()` → skip (or send AI_DEAD once if transitioning).
3. Fill fields from actor using the accessors documented in `actor_mp_client_export.cpp:fill_state`.
4. Compute delta mask against `XrrPlayerSentState` baseline (same threshold constants as NPC sync: `POS_THRESH = 0.05f`, `YAW_THRESH = 0.035f`, `HEALTH_THRESH = 1.0f`).
5. Heartbeat every 60 ticks: OR in `PLAYER_FULL` to force resync.
6. Serialize with `XrrWriter`, send:
   - Host: `send_rpc_all_unreliable(PLAYER_STATE, w.buf)`.
   - Peer: `send_to_host_unreliable(PLAYER_STATE, w.buf)` — add this one-liner to XrrNetManager (analogous to the existing reliable path in `rpc_peer_npc_killed`).

`derive_player_flags(CActor*)` — new function, equivalent to `derive_flags_stalker()`:
- `FLAG_CROUCH` from `actor->mstate_real & mcCrouch`
- `FLAG_FIRING` from `actor->inventory().ActiveItem()` → `CWeapon::IsWorking()`
- `FLAG_STRAPPED` from active weapon `strapped_mode()`
- Mental bits: not applicable to player → 0
- `vtier` from `character_physics_support()->movement()->GetVelocityActual()`

---

## Receive path — PLAYER_STATE dispatch

### On host (receives from peer, applies + relays)

```cpp
// xrr_rpc_alife.cpp or new xrr_rpc_player.cpp
void handle_player_state_host(HSteamNetConnection sender, XrrReader& rd, XrrNetManager* mgr)
{
    u64 peer_netid = rd.r_u64();
    u16 mask       = rd.r_u16();
    // ... read fields per mask (identical read pattern as xrr_apply_npc_state_bulk) ...

    // Apply to host-local dummy NPC
    u32 host_id  = mgr->player_dummy_host_id(peer_netid);
    u16 dummy_id = 0xFFFF;
    if (host_id != 0) {
        // host has the dummy as a local NPC — find by its server-assigned client_id
        dummy_id = mgr->get_local_id_by_server_id(u16(host_id));
    }
    if (dummy_id != 0xFFFF) {
        CObject* obj = Level().Objects.net_Find(dummy_id);
        CCustomMonster* mon = smart_cast<CCustomMonster*>(obj);
        if (mon) {
            apply_net_update(mon, mask, pos, body_yaw, torso_yaw, torso_pitch, health);
            if ((mask & AI_HEALTH) && !mon->NET.empty()) mon->SetfHealth(health);
            if (mask & AI_FLAGS)
                apply_stalker_flags(mgr, smart_cast<CAI_Stalker*>(mon),
                                    flags, slot, vtier, dummy_id, host_id);
        }
    }

    // Relay verbatim to all peers except sender
    mgr->relay_player_state_to_all_except(sender, rd.raw_buf());
}
```

`relay_player_state_to_all_except()` is a thin wrapper: iterate `m_players.peers()`, skip the peer whose `conn == sender`, call `XrrRpcDispatcher::send_reliable` or unreliable per preference. Keep unreliable since the next packet supersedes dropped ones.

### On peer (receives relayed state from host)

```cpp
void handle_player_state_peer(XrrReader& rd, XrrNetManager* mgr)
{
    u64 peer_netid = rd.r_u64();
    u16 mask       = rd.r_u16();
    // ... read fields ...

    u16 mirror_id = mgr->player_dummy_client_id(peer_netid);
    if (mirror_id == 0xFFFF) return;  // dummy not spawned yet — discard

    CObject* obj = Level().Objects.net_Find(mirror_id);
    CCustomMonster* mon = smart_cast<CCustomMonster*>(obj);
    if (!mon) return;

    apply_net_update(mon, mask, pos, body_yaw, torso_yaw, torso_pitch, health);
    if ((mask & AI_HEALTH) && !mon->NET.empty()) mon->SetfHealth(health);
    if (mask & AI_FLAGS)
        apply_stalker_flags(mgr, smart_cast<CAI_Stalker*>(mon),
                            flags, slot, vtier, mirror_id, 0);
}
```

---

## Receive path — PLAYER_EQUIPPED dispatch

C++ does the wire decode and weapon update via the existing `ensure_mirror_weapon()` path.  
Visual/skin update is dispatched to a Lua callback — C++ does not resolve armor → visual path.

```cpp
void handle_player_equipped(XrrReader& rd, XrrNetManager* mgr, lua_State* L)
{
    u64   peer_netid      = rd.r_u64();
    char  visual_name[256]; rd.r_str(visual_name, sizeof(visual_name));
    char  armor_section[256]; rd.r_str(armor_section, sizeof(armor_section));
    char  weapon_section[256]; rd.r_str(weapon_section, sizeof(weapon_section));
    u8    active_slot     = rd.r_u8();

    u16 mirror_id = mgr->is_host()
        ? mgr->get_local_id_by_server_id(u16(mgr->player_dummy_host_id(peer_netid)))
        : mgr->player_dummy_client_id(peer_netid);
    if (mirror_id == 0xFFFF) return;

    // Weapon: reuse existing path
    mgr->ensure_mirror_weapon(mirror_id, active_slot, weapon_section);

    // Visual: delegate to Lua — C++ passes visual_name + mirror client_id
    xrr_lua_call_2s_1i(L, "xrr_on_player_equipped",
                        visual_name, armor_section, (int)mirror_id);
}
```

`xrr_on_player_equipped(visual, armor_section, obj_id)` in Lua:
- `local obj = alife_object(obj_id)` — get the server entity.
- `obj:set_visual(visual)` if the binding exists, or schedule a deferred visual swap via the same approach used for NPC visual setup in `xrr_mirror_apply` callbacks.

---

## Skin / Visual update — Lua side

Players start with the skin provided in `CLIENT_READY` (already sent as `visual` field, used at dummy NPC spawn). Armor changes trigger `PLAYER_EQUIPPED`.

In `bind_stalker.script` (host's local actor) or the equivalent xrRazom hook:
- Intercept `actor_on_item_take` / `actor_on_item_drop` for armor items.
- Resolve equipped armor → visual path (use `character_visual_path()` or the same Lua helper used for NPC visuals in `xrr_npc_sync.script`).
- Call `GameManager:send_player_equipped(visual_name, armor_section, weapon_section, slot)` — new Lua-exposed method on XrrNetManager.
- This sends `PLAYER_EQUIPPED` to host (peer) or broadcasts to all (host).

---

## "Supported actions" — interaction callback on dummy NPC

When a player approaches another player's dummy NPC, Anomaly's interaction system calls the NPC's `npc_interaction` callbacks. Set these up at dummy NPC spawn time in Lua (the same script that calls `register_player_dummy`):

```lua
-- xrr_player_sync.script
function on_dummy_npc_interaction(npc, actor)
    -- show a UI popup: peer nickname, health bar (last received health), equipped weapon
    local peer_info = xrr_get_peer_display_info(npc:id())
    xrr_show_player_info_ui(peer_info)
end
```

`xrr_get_peer_display_info(client_id)` reads from a Lua table maintained by the `PLAYER_STATE` receive callback (health, weapon, nickname from `XrrPlayerManager::peer_nickname()`). No new network message needed — all data already arrives via the state stream and `PLAYER_EQUIPPED`.

---

## Files to create

| File | Purpose |
|---|---|
| `src/xrGame/xrRazom/sync/xrr_player_sync.h` | `XrrPlayerSentState`, send/receive declarations |
| `src/xrGame/xrRazom/sync/xrr_player_sync.cpp` | `xrr_player_sync_tick()`, `xrr_player_sync_send_full()`, `handle_player_state_host/peer()`, `handle_player_equipped()`, `derive_player_flags()` |
| `gamedata/scripts/xrr_player_sync.script` | Spawn dummy NPC, register, armor change hook, `on_dummy_npc_interaction`, `xrr_on_player_equipped` |

---

## Files to modify

| File | Change |
|---|---|
| [xrr_net_rpc.h](../src/xrGame/xrRazom/net/xrr_net_rpc.h) | Add `PLAYER_STATE = 0x22`, `PLAYER_EQUIPPED = 0x23`; add `PLAYER_RADIATION = 0x0200`, `PLAYER_FULL = 0x8000` to `AiStateMask` |
| [xrr_net_rpc.cpp](../src/xrGame/xrRazom/net/xrr_net_rpc.cpp) | Dispatch arms for `PLAYER_STATE` and `PLAYER_EQUIPPED`; host/peer branch inside each arm |
| [xrr_net_manager.h](../src/xrGame/xrRazom/net/xrr_net_manager.h) | Add `m_player_dummy_host_ids`, `m_netid_to_dummy_host_id`, `m_netid_to_dummy_client_id`; public `register_player_dummy()`, `release_player_dummy()`, `is_player_dummy()`, `player_dummy_client_id()`, `player_dummy_host_id()`; `send_player_equipped()` Lua API; `send_to_host_unreliable()` private helper |
| [xrr_net_manager.cpp](../src/xrGame/xrRazom/net/xrr_net_manager.cpp) | Implement new methods; call `xrr_player_sync_tick()` in `update()` after AI broadcast tick |
| [xrr_ai_broadcast.cpp](../src/xrGame/xrRazom/sync/xrr_ai_broadcast.cpp) | `write_entity()`: early-out `if (mgr->is_player_dummy(host_id)) return 0;` |
| [xrr_net_script.cpp](../src/xrGame/xrRazom/net/xrr_net_script.cpp) | Expose `register_player_dummy`, `release_player_dummy`, `send_player_equipped` to Lua via luabind |
| [xrr_mirror_apply.h](../src/xrGame/xrRazom/sync/xrr_mirror_apply.h) | Add `apply_net_update()` and `apply_stalker_flags()` to public header so `xrr_player_sync.cpp` can call them without duplicating |

> **Note on xrr_mirror_apply.h**: `apply_net_update` and `apply_stalker_flags` are currently `static` in the .cpp. Either move them to the header as `inline` or extract to a shared `xrr_mirror_helpers.h`. Do not duplicate.

---

## Integration call-site map

| Direction | Chain | Notes |
|---|---|---|
| Local player send | `XrrNetManager::update()` → `xrr_player_sync_tick()` → `send_rpc_all_unreliable / send_to_host_unreliable` | 20 Hz throttle, same pattern as AI broadcast |
| Join-time full snapshot | `XrrNetManager::update()` detects new peer → `xrr_player_sync_send_full(peer_netid)` with `PLAYER_FULL` bit | Triggers on `CLIENT_READY` same frame after sync_join_all |
| Host receive + relay | `dispatch_one(PLAYER_STATE)` → `handle_player_state_host()` → apply to local dummy + `relay_player_state_to_all_except()` | |
| Peer receive | `dispatch_one(PLAYER_STATE)` → `handle_player_state_peer()` → apply to mirror | |
| Armor/weapon change | `bind_stalker` actor hook → `GameManager:send_player_equipped()` → `PLAYER_EQUIPPED` reliable | Rare event |
| PLAYER_EQUIPPED receive | `dispatch_one(PLAYER_EQUIPPED)` → `handle_player_equipped()` → `ensure_mirror_weapon()` + Lua callback | |
| A-Life suppression | `XrrAiBroadcast::write_entity()` → `mgr->is_player_dummy(host_id)` → `return 0` | Host side |
| Interaction | Anomaly NPC callback → `xrr_player_sync.script:on_dummy_npc_interaction()` | Lua only, no new message |

---

## Known problems

**1. Host-side dummy NPC client_id resolution**  
`register_mirror()` maps host_id → client_id (peer-side). On the host, the dummy NPC's client_id is its ALife-assigned ID, which is the server_id from the host's perspective. `get_local_id_by_server_id()` resolves it but requires that `register_id()` was called at spawn time. Verify this happens in the dummy NPC spawn path; it currently does for AI mirrors.

**2. apply_stalker_flags helper visibility**  
`apply_stalker_flags()` and `apply_net_update()` are `static` in `xrr_mirror_apply.cpp`. They need to be visible in `xrr_player_sync.cpp`. Extract to `xrr_mirror_helpers.h` (inline or declared and defined in a shared .cpp). Do this first before writing player sync — it is a prerequisite compile step.

**3. `send_to_host_unreliable()` — new method**  
Add to `XrrNetManager`. Peer-only path: `m_rpc.send_unreliable(m_client.connection(), type, payload)` where `send_unreliable` is a new one-liner on `XrrRpcDispatcher` (pass `k_nSteamNetworkingSend_Unreliable`). Note `XrrRpcDispatcher::broadcast_unreliable` already exists — `send_unreliable` is just the single-connection variant.

**4. Player dummy NPC A-Life on host**  
Even with `is_player_dummy()` suppressing ALIFE_NPC_STATE_BULK, the dummy NPC's `shedule_Update()` still runs on host. This is fine — its AI brain is inert because it's a `CAI_Stalker` with no active planner target. Confirm it doesn't wander by checking that the dummy NPC's Lua-side setup clears its community/rank to prevent A-Life registering combat/squad goals. If it wanders, add `xrr_is_mirror_npc(id)` guard to `shedule_Update` analogous to the peer-side guard — but verify this isn't already handled before adding.

**5. Death and ragdoll**  
When `AI_DEAD` arrives: call `mon->SetfHealth(0.f)` then `mon->g_Die()` or equivalent. Check whether `apply_stalker_flags` already handles this through `eBodyState` transitions. The vanilla NPC sync path in `xrr_mirror_apply.cpp` handles `ENTITY_RELEASED` (the host-to-peer death signal for AI NPCs). For player death, `AI_DEAD` in `PLAYER_STATE` is the signal; the dummy NPC on peer side should then trigger the same death sequence. Verify that `m_mirror_client_ids` / `xrr_is_mirror_npc()` allows the death call to proceed — check if any guard blocks it.

**6. Relay packet identity**  
The `PLAYER_STATE` packet already starts with `sender_netid : u64`. When host relays to peers, no re-packing is needed — forward the raw payload as-is. The host MUST NOT strip the leading `sender_netid` before relaying. Verify `relay_player_state_to_all_except()` forwards `rd.raw_buf()` (or the original enqueued data), not a re-serialized copy.

**7. First-frame bootstrap**  
Peer spawns the host's dummy NPC during join-time bulk; host spawns the peer's dummy NPC when `CLIENT_READY` arrives. There is a window between `CLIENT_READY` and `register_player_dummy()` where `PLAYER_STATE` packets may arrive and be discarded (`mirror_id == 0xFFFF` guard). This is correct — discard until registered. The join-time full snapshot (`PLAYER_FULL`) sent right after registration fills the baseline.

**8. Net-proto review**  
Two new message types (`PLAYER_STATE`, `PLAYER_EQUIPPED`), each with writer in `xrr_player_sync.cpp`, reader in dispatch arms in `xrr_net_rpc.cpp`, enum entries in `xrr_net_rpc.h`, and Lua callbacks in `xrr_player_sync.script`. Run `netproto-reviewer` before merge.

---

## Build order

1. Add `PLAYER_STATE`, `PLAYER_EQUIPPED` to `XrrMsgType`; add mask bits to `AiStateMask`. Empty dispatch arms. **Build clean.**
2. Extract `apply_net_update` / `apply_stalker_flags` to shared header. **Build clean.**
3. Add `m_player_dummy_*` maps + `is_player_dummy()` to `XrrNetManager`. Wire `is_player_dummy()` into `write_entity()`. **Build clean.**
4. Implement `xrr_player_sync.cpp` — send tick first (no receive yet). **Build + live test: host sends PLAYER_STATE, Wireshark/log confirms 20 Hz packets.**
5. Implement receive path — host relay + peer apply. **Live test: peer dummy NPC moves.**
6. Implement `PLAYER_EQUIPPED` send and receive. **Live test: armor skin updates, weapon changes.**
7. Implement Lua `xrr_player_sync.script` — dummy NPC spawn, registration, interaction callback.
8. Run netproto-reviewer.
