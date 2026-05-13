# Wire Protocol Specification

## Overview

Typed binary protocol over GNS reliable messages. Replaces STogether's string-eval RPC
(`OnICustomScriptAction`). All messages are dispatched by `xrr_net_rpc.cpp`.

---

## Message framing

GNS reliable messages (`k_nSteamNetworkingSend_Reliable`) are **message-oriented**, not
stream-oriented. Each `SendMessage` call arrives as a discrete unit on the receiver.
**No length prefix is needed.** Do not implement a length-prefixed read loop.

Format:

```
[1 byte: message_type][payload bytes...]
```

Payload fields are packed in field order, **little-endian**, using the types below.
Serialization is handled by `XrrWriter` / `XrrReader` in `src/xrGame/xrRazom/core/xrr_buf.h`
(no external serialization library).

| Wire type | Size | Encoding |
| --- | --- | --- |
| `u8` | 1 byte | unsigned |
| `u16` | 2 bytes | LE unsigned |
| `u32` | 4 bytes | LE unsigned |
| `u64` | 8 bytes | LE unsigned |
| `f32` | 4 bytes | IEEE 754 LE |
| `bool` | 1 byte | `0x00` = false, `0x01` = true |
| `str` | 2 + N bytes | `u16` byte-length prefix, then UTF-8 bytes (no null terminator) |

---

## ID convention

**All object IDs in wire messages are server IDs** — host-assigned, stable for the
session lifetime. Local ID translation (`GetLocalIDByServerID` / `GetServerIDByLocalID`)
is a client-only concern done when handing values back to Lua callbacks.

This rule is enforced at the C++ boundary: `XrrRpcDispatcher` never passes a local ID
onto the wire.

---

## Connection handshake

Every connection begins with a `HELLO` exchange before any game traffic is sent.
If `protocol_version` does not match, close the connection immediately and log a
human-readable error.

| Field | Type | Notes |
|---|---|---|
| `message_type` | u8 | Always `0x00` |
| `protocol_version` | u8 | Increment on any breaking change. Current: `1` |
| `mod_version` | str | xrRazom release string (e.g. `"0.1.0"`) |
| `capabilities` | u32 | Bitmask for optional features (reserved, send `0` for now) |
| `steam64` | u64 | Sender's SteamID64 |
| `nickname` | str | Steam persona name of sender |

---

## Message type table

| Value | Name | Direction | Fields |
|---|---|---|---|
| `0x00` | `HELLO` | both | See handshake above |
| `0x01` | `INTERACT` | host → clients | `obj_id(u32)`, `type(u8)`, `state(bool)` |
| `0x02` | `ENTITY_SPAWNED` | host → client | `server_id(u32)` |
| `0x03` | `TASK_UPDATE` | host → clients | `netid(u64)`, `task_id(str)`, `giver_id(u32)`, `stage(u16)`, `state(u8)` |
| `0x04` | `SOUND` | host → clients | `name(str)`, `x(f32)`, `y(f32)`, `z(f32)`, `se_id(u32)` |
| `0x05` | `ANIMATION` | host → clients | `anim(str)`, `section(str)`, `exec_self(bool)`, `duration(f32)`, `sound(str)` |
| `0x06` | `EMISSION` | host → clients | `is_psy(bool)`, `active(bool)` |
| `0x07` | `DROP_ITEM` | client → host | `obj_id(u32)`, `target_id(u32)` |
| `0x08` | `CHAT` | any → all | `netid(u64)`, `nickname(str)`, `msg(str)` |
| `0x09` | `QUEST_SPAWN` | client → host | `se_id(u32)` |
| `0x0A` | `DESPAWN_REQUEST` | client → host | `server_id(u32)` |
| `0x0B` | `TIME_SYNC` | host → clients | _(no payload — triggers client time resync)_ |
| `0x0C` | `WEATHER_SYNC` | host → clients | `changed(bool)` |
| `0x0D` | `TASK_SYNC_WITH` | host → targeted client | `netid(u64)`, `task_id(str)`, `giver_id(u32)`, `stage(u16)` |
| `0x0E` | `EMISSION_SYNC_WITH` | host → targeted client | `netid(u64)`, `is_psy(bool)`, `active(bool)` |
| `0x0F` | `FORCED_TASK` | host → clients | `netid(u64)`, `task_id(str)`, `state(u8)` |
| `0x10` | `JOIN_TASK_BULK` | host → joining client | `count(u16)`, then `count` × `[task_id(str), giver_id(u32), stage(u16)]` |
| `0x11` | `JOIN_MAP_SPOTS` | host → joining client | `count(u16)`, then `count` × `[spot_type(str), server_id(u32)]` |
| `0x12` | `JOIN_DIFFICULTY` | host → joining client | `diff_game(pstor_table)`, `diff_eco(pstor_table)` — full difficulty factor tables |
| `0x13` | `LOAD_LEVEL` | host → client | `level_name(str)`, `lvid(u32)`, `gvid(u32)`, `x(f32)`, `y(f32)`, `z(f32)` |
| `0x14` | `CLIENT_READY` | client → host | `snetid(u64)`, `visual(str)`, `faction(str)`, `x(f32)`, `y(f32)`, `z(f32)` |
| `0x15` | `SHOW_START` | host → client | `level_name(str)`, `lvid(u32)`, `gvid(u32)`, `x(f32)`, `y(f32)`, `z(f32)` |
| `0x16` | `JOIN_ENTITIES_BULK` | host → joining client | `count(u16)`, then `count` × `[server_id(u32), items_data(str)]` — loot state of inv-boxes / corpses host already opened |
| `0x17` | `JOIN_ACTOR_PSTOR` | host → joining client | Full actor pstor: typed key-value pairs (bool/number/string/table, depth 3, strip list applied) |
| `0x18` | `JOIN_INFO_PORTIONS` | host → joining client | `count(u16)`, then `count` × `info_id(str)` — host's ALife info-portion registry |
| `0x19` | `ALIFE_ONLINE_BULK` | host → joining client | Per-entity: `host_id(u32)`, `section(str)`, `x/y/z(f32)`, `gvid(u16)`, `lvid(u32)`, `alive(u8)`, `weapon_section(str)`, `active_slot(u8)`, `visual_name(str)`, `character_name(str)`. Sentinel `host_id=0xFFFFFFFF` terminates. |
| `0x1A` | `ALIFE_ENTITY_ONLINE` | host → all peers | Same fields as `0x19` entry — single entity went online at runtime |
| `0x1B` | `ENTITY_RELEASED` | host → all peers | `host_id(u32)` |
| `0x1C` | `PEER_NPC_KILLED` | peer → host | `host_id(u32)` |
| `0x1D` | `ALIFE_NPC_STATE_BULK` | host → all peers (unreliable) | `server_tick(u32)`, `count(u16)`, then per-entry: `host_id(u32)`, `mask(u16)`, masked fields. See `ai_sync_design.md §5` for full encoding. |
| `0x1E` | `ALIFE_NPC_SCRIPT_ANIM` | host → all peers | `host_id(u32)`, `flags(u8)`. If `flags != 0xFF`: `anim_name(str)`. Flags: bit0=add_animation, bit1=hand, bit2=use_movement_ctrl. `0xFF` = clear all. |
| `0x1F` | `ALIFE_NPC_WEAPON_CHANGE` | host → all peers | `host_id(u32)`, `section(str)`, `slot(u8)` |
| `0x20` | `ALIFE_NPC_INVENTORY` | host → targeted peer | `host_id(u32)`, `client_id(u16)`, `items_data(str)` (`"section:count:cond,..."`) |
| `0x21` | `GRENADE_THROW` | host → all peers | `thrower_id(u32)`, `section(str)`, `origin(3×f32)`, `velocity(3×f32)` — NPC grenade throw, peer attaches mirror grenade to mirror stalker |
| `0x22` | `PLAYER_STATE` | peer → host → all peers (unreliable, ~50 Hz) | `sender_netid(u64)`, `mask(u16)`, then masked fields. Mask uses the same `AI_*` / `PLAYER_*` bits as `ALIFE_NPC_STATE_BULK` (`AI_POS`, `AI_YAW`, `AI_AIM`, `AI_HEALTH`, `AI_FLAGS`, `PLAYER_RADIATION`, `PLAYER_LEAN`, `PLAYER_SHOTS`). One entry per packet (no count/server-tick header). See `ai_sync_design.md §5` for field encoding. |
| `0x23` | `PLAYER_EQUIPPED` | peer → host → all peers, reliable on-change | `sender_netid(u64)`, `visual(str)`, `armor_section(str)`, `weapon_section(str)`, `active_slot(u8)`, `addon_state(u8)`, `detector_section(str)`, `fire_mode_index(u8)`, `gl_mode(u8)`, `torch_on(u8)`, `torch_section(str)` |
| `0x24` | `PLAYER_GRENADE_THROW` | peer → host → all peers (host echoes) | `sender_netid(u64)`, `section(str)`, `origin(3×f32)`, `velocity(3×f32)` |
| `0x25` | `NPC_DIED` | host → all peers | `host_id(u32)` — peer ragdolls mirror via `Die()` |
| `0x26` | `PEER_NPC_HIT` | peer → host | `sender_netid(u64)`, `target_host_id(u16)`, `power(f32)`, `dir(3×f32)`, `bone_id(u16)`, `hit_type(u8)`, `impulse(f32)` — peer's actor landed a hit on a mirrored NPC; host applies authoritative damage |
| `0x27` | `NPC_HIT_PEER` | host → targeted peer | `attacker_host_id(u32)`, `power(f32)`, `dir(3×f32)`, `bone_id(u16)`, `hit_type(u8)`, `impulse(f32)` — host's NPC hit a player-dummy proxy; targeted peer plays the hit on its actor |
| `0x28` | `PLAYER_DIED` | peer → host → all peers (host echoes) | `sender_netid(u64)` — local actor died; remote clients call `Die()` on the proxy and play ragdoll |
| `0x29` | `PEER_ACTOR_HIT` | peer → host (FF-gated) | `sender_netid(u64)`, `power(f32)`, `dir(3×f32)`, `bone_id(u16)`, `hit_type(u8)`, `impulse(f32)` — peer's actor landed a hit on the host's player-dummy; target is implicit (host's own actor). Sent only when MCM `FriendlyFire` is on |
| `0x2A` | `PLAYER_ITEM_DROP` | peer → host → all peers (host echoes) | `section(str)`, `x/y/z(f32)`, `lvid(u32)`, `gvid(u16)`, `condition(f32)` |
| `0x2B` | `PLAYER_ITEM_PICKUP` | peer → host → all peers (host echoes) | `section(str)`, `x/y/z(f32)` |
| `0x2C` | `MAP_SPOT_DELTA` | host → all peers | `action(u8)`, then variant payload — see _MAP_SPOT_DELTA actions_ below |
| `0x2D` | `JOIN_FACTION_SPOTS` | host → joining client | `count(u16)`, then `count` × `[squad_srv(u32), commander_srv(u32), faction_id(u8)]` — friendly-squad faction-spot bulk (Phase A of `sync_join_all`) |
| `0x2E` | `JOIN_PRE_COMPLETE` | host → joining client | _(empty payload)_ — sentinel ending Phase A of `sync_join_all`; opens the peer's first-update gate |

**Note:** `SCRIPT_ACTION` (open string-eval dispatch) is intentionally absent from this
protocol. It will not be added. See Migration note below.

---

## INTERACT type values (0x01)

| `type` | Meaning |
|---|---|
| `0` | campfire |
| `1` | door |
| `2` | button |

Confirmed complete. RE session 2026-04-17 grepped STogether's Lua scripts — only `{0, 1, 2}` appear as call-site literals.

---

## MAP_SPOT_DELTA actions (0x2C)

Each `MAP_SPOT_DELTA` packet starts with an action byte followed by an
action-specific payload. Action codes are mirrored on both sides — keep
`xrr_net_manager_send.cpp` and `handle_map_spot_delta` in `xrr_net_rpc.cpp` in
sync.

| `action` | Name | Payload |
| --- | --- | --- |
| `0x01` | `ROLE_ADD` | `srv_id(u32)`, `spot_type(str)` — NPC role marker on a stalker (trader/medic/quest-giver icons). Peer translates `srv_id` via `MirrorClientId`. |
| `0x02` | `ROLE_REMOVE` | `srv_id(u32)`, `spot_type(str)` |
| `0x03` | `FACTION_ADD` | `squad_srv(u32)`, `commander_srv(u32)`, `faction_id(u8)` — friendly-squad badge. `commander_srv` is the squad commander's alife id; `faction_id` indexes the warfare community list. |
| `0x04` | `FACTION_REMOVE` | `squad_srv(u32)` |
| `0x05` | `STERRAIN_ADD` | `srv_id(u32)`, `spot_type(str)` — direct-id spot on a static level entity (smart terrain warfare circles, `primary_object` story landmarks). Peer applies `srv_id` directly without `MirrorClientId`. |
| `0x06` | `STERRAIN_REMOVE` | `srv_id(u32)`, `spot_type(str)` |

---

## Join-time bulk sync (two-phase + gate)

Triggered when the client sends `CLIENT_READY (0x14)` from `actor_on_first_update`
on a real level (fake_start is suppressed). `XrrPlayerManager::sync_join_all`
emits the bulks in two phases separated by an empty `JOIN_PRE_COMPLETE (0x2E)`
sentinel:

**Phase A — peer needs this before its first-update body runs.** Feeds
`pda.fill_primary_objects` (`has_alife_info` + `level.map_has_object_spot`) and
the task manager.

- `JOIN_INFO_PORTIONS (0x18)` — info-portion list from host's ALife registry.
- `JOIN_TASK_BULK (0x10)` — active tasks. One `OnJoinTask` per entry.
- `JOIN_MAP_SPOTS (0x11)` — role markers + direct-id spots (`primary_object`, warfare circles).
- `JOIN_FACTION_SPOTS (0x2D)` — friendly squad spots.
- `JOIN_PRE_COMPLETE (0x2E)` — sentinel, no payload. Opens the peer's gate.

**Phase B — streams into a running world after the gate opens.** Touches global
tables and alife objects but is not consulted during first-update.

- `JOIN_ACTOR_PSTOR (0x17)` — full actor pstor.
- `JOIN_DIFFICULTY (0x12)` — full difficulty factor tables (diff_game + diff_eco).
- `JOIN_ENTITIES_BULK (0x16)` — loot state of inv-boxes / corpses host already opened.
- `EMISSION_SYNC_WITH (0x0E)` — current surge / psi-storm state.

The peer-side gate is implemented by wrapping `actor_binder.update` in
`xrr_callbacks.on_game_start`. Pass 1 (gate closed) fires
`bind_stalker_ext.actor_on_first_update` so `xrr_callbacks` sends
`CLIENT_READY`, then suppresses the inline first-update body for that tick by
toggling `bCheckStart`. Pass 2 (gate open) lets the original update run
normally, so `pda.fill_primary_objects` reads fully-populated info portions.
Solo / host bypass the gate. A 5 s timeout forces the gate open if the
sentinel never arrives; on late arrival, `OnJoinPreComplete` re-runs
`fill_primary_objects` (idempotent via `level.map_has_object_spot`).

## Level join flow (0x13–0x15)

```text
Host receives HELLO from peer
  → [peer has no save] host sends SHOW_START (0x15) — carries target level + spawn coords
  → [peer has existing save] host sends LOAD_LEVEL (0x13) — same payload, no faction UI

Client receives SHOW_START / LOAD_LEVEL
  → C++ stores pending join (level, lvid, gvid, x/y/z)
  → SHOW_START also invokes ShowFactionUI; peer picks faction + loadout
  → Vanilla fake_start fires (actor_on_first_update suppressed for fake_start)
  → Vanilla faction-start level loads; actor_on_first_update fires on REAL level
  → SetGameLoaded(true) → pending join fires → ChangeLevel to host's level
  → actor_on_first_update on host's level → SendClientReady (0x14)
    (peer-side gate is now closed: bCheckStart suppressed for this tick)

Host receives CLIENT_READY (0x14)
  → sync_join_all Phase A: info_portions, tasks, role+faction spots
  → JOIN_PRE_COMPLETE (0x2E)  ──── opens peer's first-update gate ────
  → sync_join_all Phase B: actor_pstor, economy, entities, emission

Peer receives JOIN_PRE_COMPLETE → _G.XrrJoinSyncReady = true
  → next bind_stalker:update tick: pass 2 runs the original first-update
    body against fully-populated info portions; fill_primary_objects
    sees host's story landmarks immediately.
```

`LOAD_LEVEL` and `SHOW_START` carry identical payloads; the difference is UI behaviour only.

---

## Migration escape hatch

During Phase 2.5 (compatibility shim), some Lua modules may not yet have typed
replacements for all their RPC calls. Do **not** add `SCRIPT_ACTION` to the protocol.

Instead, implement a static allowlist in `xrr_net_rpc.cpp`:

```cpp
static const std::unordered_map<uint64_t, RpcHandler> k_AllowedActions = {
    { fnv1a("xrr_economy", "sync_stash"),   &dispatch_stash_sync   },
    { fnv1a("xrr_tasks",   "force_state"),  &dispatch_force_state  },
    // ...
};
```

Keys are compile-time hashes of `(module, func)` pairs. The set is finite and auditable.
No arbitrary code execution. Remove entries as typed messages are implemented.
