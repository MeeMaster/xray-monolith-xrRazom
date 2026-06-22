# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## What this repo is

xrRazom is a peer-to-peer co-op networking layer bolted onto STALKER Anomaly (xray-monolith engine). Its own code lives in `src/xrGame/xrRazom/` (C++) and `xrRazom/gamedata/scripts/` (Lua), but it **does** modify engine files directly where needed — added methods (e.g. `CWeaponMagazined::RefillMagazineForMirror`), gated branches (e.g. the mirror path in `CAI_Stalker::OnItemDrop`), and small defensive fixes.

The constraint is **behavioural, not territorial**: never change vanilla / single-player behaviour unless that *is* the task. Every engine-side edit must be guarded by the `xrr_engine_bridge.h` predicates (`xrr_is_host()`, `xrr_is_mirror_npc(id)`, `xrr_is_player_dummy(id)`, session-active checks) so the baseline code path is byte-for-byte unchanged when xrRazom is inactive. Prefer `xrr_engine_bridge.h` free-function injection for non-trivial logic (keeps engine files clean); keep inline engine edits minimal, guarded, and commented as xrRazom.

---

## Architecture principle: align with vanilla, don't reinvent it

When a sync does markedly **more** than vanilla does for the same visible effect — spawning/destroying entities where vanilla flips the active slot, force-placing items, hand-rolling a state machine the engine already runs, `GE_DESTROY`-ing things under live objects — treat that over-complexity as a symptom of an **architectural mismatch**, not the normal cost of the feature. When a fix needs *yet another* guard / retry / strip / defer layered on a hand-rolled engine substitute, stop and align with the vanilla mechanism (inventory slot switch, `strapped_mode`, natural `OnActiveItem`/`OnHiddenItem` show-hide) instead of adding another patch. Two sources of truth for one engine concept (two systems both populating a mirror's weapon) is the same smell. Most of the recent commit history has been unwinding early-development syncs that fought the engine — don't add to that pile; surface the mismatch and fix the model.

---

## Think Before Coding

**Don't assume. Don't hide confusion. Surface tradeoffs.**

Before implementing:
- State your assumptions explicitly. If uncertain, ask.
- If multiple interpretations exist, present them - don't pick silently.
- If a simpler approach exists, say so. Push back when warranted.
- If something is unclear, stop. Name what's confusing. Ask.

## Simplicity First

**Minimum code that solves the problem. Nothing speculative.**

- No features beyond what was asked.
- No abstractions for single-use code.
- No "flexibility" or "configurability" that wasn't requested.
- No error handling for impossible scenarios.
- If you write 200 lines and it could be 50, rewrite it.

Ask yourself: "Would a senior engineer say this is overcomplicated?" If yes, simplify.

## Build & deploy

**User always triggers the build manually. Never run `build.ps1` or MSBuild yourself.**

```powershell
# Default: build DX11-AVX + deploy scripts, exe, GNS dlls to both test installs
.\build.ps1

# Script-only change (no C++ touched):
.\build.ps1 -SkipBuild

# Other configs:
.\build.ps1 -Config DX11
.\build.ps1 -All          # all DX8..DX11-AVX
```

Toolchain: MSVC v143, Win10 SDK 10.0.22621.0, `/std:c++17`.  
Solution: `src/engine.sln`, project: `src/xrGame/xrRazom/xrRazom.vcxproj`.

Deploy targets: `D:\Games\Anomaly xrRazom\` (host) and `D:\Games\Anomaly xrRazom Peer\` (Sandboxie peer).

**Script edits:** always edit `xrRazom/gamedata/scripts/` in the repo. Never touch `D:/Games/.../gamedata` directly — `build.ps1 -SkipBuild` copies them.

---

## xrRazom C++ layout

```
src/xrGame/xrRazom/
  core/     xrr_engine_bridge.h    ← only header engine files include
            xrr_buf.h              ← XrrWriter/XrrReader (message serialisation)
            xrr_lua_call.h         ← safe Lua callback helpers
            xrr_gns_version.h      ← GNS protocol version constant
  net/      xrr_net_manager.h/cpp  ← XrrNetManager singleton (Lua: XrrNet())
            xrr_net_manager_send.cpp ← generic outbound RPCs (events, anim, items, news, save)
            xrr_net_rpc.h          ← XrrMsgType enum + AiStateMask + XrrRpcDispatcher
            xrr_net_rpc.cpp        ← all inbound message handlers (dispatch_one switch)
            xrr_net_handshake.h/cpp ← connection handshake + nickname validation
            xrr_net_init.h/cpp     ← XrrNetManager global init/shutdown
            xrr_net_sockets.h/cpp  ← GNS socket wrappers
            xrr_transport.h/cpp    ← dual-mode transport: Steam SDK (P2P/SDR/Friends) or
                                     standalone GameNetworkingSockets (LAN/IP only)
            xrr_steam.h/cpp        ← engine-facing lifecycle shim (init/tick/shutdown) → transport
            xrr_net_script.cpp     ← luabind registrations (XrrNet/Players/Mirrors/Alife/World)
            xrr_net_level_change.cpp ← level transition orchestration
            xrr_net_send_level.cpp ← LOAD_LEVEL outbound
            xrr_rpc_join.cpp       ← join-phase bulk handlers
            xrr_rpc_alife.cpp      ← NPC online/state handlers
            xrr_rpc_player_sync.cpp
            xrr_rpc_npc_hit.cpp
            xrr_rpc_monster_ability.h/cpp ← monster ability effect handlers
  player/   xrr_player_manager.h/cpp ← peer registry (netid ↔ proxy mapping)
            xrr_proxy_stalker.h/cpp ← CProxyStalker: the peer avatar entity
            xrr_peer_proxy.cpp     ← proxy spawn/release helpers
            xrr_peer_data.h        ← PeerPlayerData struct
            xrr_peer_db.h/cpp      ← persistent peer data (inventory, faction, etc.)
            xrr_peer_anim.cpp      ← PEER_ANIM state machine
            xrr_player_sync.h/cpp  ← outbound PLAYER_STATE delta baseline
            xrr_player_lean.h/cpp  ← spine bone callbacks for lean/pitch
  mirror/   xrr_mirror_registry.h/cpp ← NPC mirror set (peer side)
            xrr_mirror_apply.h/cpp ← apply incoming NPC state to mirror entity
            xrr_mirror_helpers.h   ← shared mirror utility functions
            xrr_mirror_spawn.cpp   ← spawn/release mirror entities
            xrr_mirror_weapon.cpp  ← mirror weapon ensure/swap
            xrr_mirror_detector.cpp ← mirror detector ensure/swap
            xrr_mirror_torch.cpp   ← mirror torch sync
            xrr_npc_inventory.cpp  ← NPC inventory sync on join
            xrr_device_torso.h/cpp ← per-frame detector/PDA torso overlay
  sync/     xrr_join_sync.h/cpp    ← two-phase join orchestration
            xrr_online_bulk.h/cpp  ← ALIFE_ONLINE_BULK accumulator
            xrr_physics_sync.h/cpp
            xrr_artifact_sync.h/cpp
            xrr_destroyable_sync.h/cpp
            xrr_container_sync.h/cpp ← box/corpse container sync + sends + synced tracking
            xrr_world_items.h/cpp
            xrr_pda_sync.h/cpp     ← PDA spot sync coordinator + all map-spot sends
            xrr_pda_detail.h       ← internal per-family hooks
            xrr_pda_sterrain.cpp   ← smart-terrain circle/fast_travel spots
            xrr_pda_role.cpp       ← NPC role markers (trader/mechanic/medic)
            xrr_pda_faction.cpp    ← warfare faction spots (PDA-tier-gated)
            xrr_pda_stash.cpp      ← treasure/stash/deployable spots
            xrr_npc_lock.h/cpp     ← NPC lock + pending state + lock/unlock sends
            xrr_trade_sync.h/cpp   ← trader stock/buy/sell sync + sends
            xrr_send_to_peer.h/cpp ← peer-to-peer item gift suppression + spawn helper
            xrr_pstor_serialize.h/cpp
            xrr_pstor_types.h      ← pstor key/type definitions
            xrr_telekinesis_sync.h/cpp ← burer/poltergeist telekinesis grab/release sync
            xrr_tag_sync.h/cpp     ← co-op ping/tag registry + keypress + wire format
            xrr_grenade_send.cpp   ← grenade launch replication
            xrr_sound_send.cpp     ← NPC sound replication
            xrr_alife_send.cpp     ← alife entity online/offline send helpers
  ai/       xrr_ai_broadcast.h/cpp ← per-tick ALIFE_NPC_STATE_BULK delta encoder
            xrr_ai_flags.h
```

---

## Engine injection pattern

Engine files `#include "xrRazom/core/xrr_engine_bridge.h"` — that is the **only** xrRazom header they see. All injection points are free functions declared there:

```cpp
bool xrr_is_host();
bool xrr_is_mirror_npc(u16 id);
bool xrr_is_player_dummy(u16 id);
bool xrr_is_mirror_torch_item(u16 id);
void xrr_on_object_net_spawn(CGameObject*);
void xrr_on_entity_die(CGameObject*);
void xrr_send_peer_npc_hit(u16 target_client_id, const SHit&);
void xrr_relay_npc_hit_to_peer(u16 target_local_id, const SHit&);
// ... (see xrr_engine_bridge.h for full list)
```

**Never use `Local()` / `Remote()` flags to detect xrRazom mirrors** — those gate dormant vanilla MP paths. Use `xrr_is_mirror_npc(id)` / `xrr_is_player_dummy(id)` instead.

Key engine files that call xrRazom: `Level_start.cpp`, `Level_Bullet_Manager.cpp`, `Actor.cpp`, `Actor_Network.cpp`, `CustomMonster.cpp`, `entity_alive.cpp`, `alife_update_manager.cpp`, `alife_storage_manager.cpp`, `CGameObject::net_Spawn`, `CEntityAlive::Die`, `CSoundPlayer::play()`.

---

## Message protocol

**`XrrMsgType`** is defined in `src/xrGame/xrRazom/net/xrr_net_rpc.h` (enum class, u8).  
**Next free slot: `0x88`** (last assigned: `DOOR_STATE = 0x87`). The enum was regrouped into 12 logical sections and renumbered contiguously (no gaps) 2026-05-28 — append a new type at the end of the matching section and bump the next-free slot.

Some channels reuse existing message types via sentinel flags rather than new slots — e.g. `ALIFE_NPC_SCRIPT_ANIM = 0x3E` uses `flags=0xFF` for "clear all", `0xFE`/`0xFD` for prop attach/detach with the name field carrying the prop section. Prefer sentinel reuse when the wire shape and logical domain match exactly.

Group same-domain variants under one message with a leading sub-action byte rather than minting one slot per variant — e.g. `MAP_SPOT_DELTA` (role/faction/sterrain/stash add+remove), `MONSTER_ABILITY_EFFECT = 0x48` (`effect_type`), `MONSTER_CONTROL_EDGE = 0x46` (jump/rotation-jump/psy-hit/threaten begin+end+ground via `MonsterControlEdge`).

Adding a message requires four symmetric changes:
1. `xrr_net_rpc.h` — add enum entry with comment
2. `xrr_net_manager.h/cpp` (or `xrr_net_manager_send.cpp`) — writer (outbound RPC method)
3. `xrr_net_rpc.cpp` — reader (`dispatch_one` switch case)
4. `xrr_net_client.script` or `xrr_net_server.script` — Lua handler (if needed)

**Wire format:** `XrrWriter` / `XrrReader` from `xrr_buf.h`. Messages begin with `XrrMsgType` (1 byte) prepended by `XrrRpcDispatcher::send_reliable` / `send_unreliable`. Don't include the type byte in the payload vector — the dispatcher adds it.

**Handshake:** `xrr_net_handshake.cpp` owns the `HELLO` exchange. Its first byte is `XRR_PROTOCOL_VERSION` (currently `4`) — bump it on any HELLO wire-format change so a stale install rejects cleanly instead of mis-parsing. HELLO also carries a trailing `u32` config fingerprint (CRC32 over the entire merged `pSettings`, computed once in `xrr_local_config_fingerprint()`); the host hard-rejects a peer whose fingerprint differs (mod/addon mismatch) via `CloseConnection`, and the reason string surfaces on the peer through `m_pending_error` → `PendingError()` polled in `ui_main_menu:Update`.

**`u64` in Lua bindings:** luabind cannot bind `u64` directly, and `lua_Number` (double) truncates real Steam IDs (~57 bits) at the 53-bit mantissa boundary — a round-trip silently corrupts the low bits. Use the decimal-string helpers in `core/xrr_lua_call.h`:

- `xrr_lua_push_u64_str(L, v)` — direct push from RPC handlers
- `xrr_str_to_u64(s)` — parse from a luabind `pcstr` parameter
- For luabind return values, use a function-static `char buf[32] + snprintf` returning `const char*` (luabind copies into a Lua string before returning)

Never use `lua_pushnumber(L, (lua_Number)netid)` or take a `double netid` parameter — that's the bug we keep regressing into.

**`AiStateMask`** (also in `xrr_net_rpc.h`): delta bits for `ALIFE_NPC_STATE_BULK`. Only set bits are serialised. `PLAYER_RADIATION`, `PLAYER_LEAN`, `PLAYER_SHOTS` are player-proxy-specific.

---

## Lua scripts

```
xrRazom/gamedata/scripts/
  xrr_core.script              ← init, module registration
  xrr_callbacks.script         ← lifecycle callbacks (actor_on_first_update, etc.)
  xrr_net_client.script        ← peer-side RPC handlers (OnXxx callbacks from C++)
  xrr_net_server.script        ← host-side RPC handlers
  xrr_binder_player.script     ← CProxyStalker Lua binder
  xrr_mcm.script               ← MCM options UI
  xrr_patch_client.script      ← peer-side alife/spawn patches
  xrr_patch_common.script      ← shared patches (both host + peer)
  xrr_patch_quests.script      ← full quest sync (supersedes xrr_patch_tasks)
  xrr_patch_weather.script     ← weather sync patches
  xrr_patch_anomalies.script   ← anomaly zone sync patches
  xrr_patch_activatables.script ← door/campfire/button sync patches
  xrr_patch_pda.script         ← PDA rankings + NPC messages + stat sync
  xrr_patch_inventory.script   ← "Send to <peer>" RMB entries (Tronex UIInventory monkey-patch)
  ui_main_menu.script          ← main menu override (host/join UI)
```

**Cross-script globals:** write `_G.MyName = value`; read as `MyName`. Never use `setfenv` on xrRazom modules.

**Lua accessor objects** (registered in `xrr_net_script.cpp`):

| Accessor | Lua type | Backed by | Purpose |
| --- | --- | --- | --- |
| `XrrNet()` | `XrrNetType` | `XrrNetManager` | Session / connection / config |
| `XrrPlayers()` | `XrrPlayersType` | facade → `XrrNetManager` | Peer proxy, animation, save/load |
| `XrrMirrors()` | `XrrMirrorsType` | facade → `MirrorRegistry` | Mirror NPC ID lookup |
| `XrrAlife()` | `XrrAlifeType` | facade → `XrrNetManager` | Entity lifecycle, ID mapping, tasks |
| `XrrWorld()` | `XrrWorldType` | facade → sync modules | Weather, anomalies, interactables, containers |

`_G.GameManager = XrrNet()` — cached at module-load in `xrr_core.script` for session-level calls.

**DLL → Lua → DLL round-trips are forbidden.** If C++ fires a Lua callback and that callback's only work is to call back into C++ (XrrNet / XrrPlayers / engine methods), that is a loop — move the logic to C++.

**Heavy sync logic belongs in C++.** Lua gets only essentials: callbacks, MCM, thin wrappers. Promote Lua prototypes to C++ when they need performance, stability, or closure from Lua's scripting environment.

---

## Runtime topology

- `XrrNetManager::instance()` — singleton; Lua sees it as `XrrNet()` (session/config only) and `_G.GameManager`.
- `XrrNetManager::is_host()` — true on the server-side process. `IsGameTypeSingle()` is always true in Anomaly; ignore it entirely.
- The GNS poll thread calls `enqueue()` on the inbound queue. `dispatch_pending()` drains it on the main game tick (`XrrNetManager::update`).
- Join is two-phase: Phase A = host sends bulk snapshots; `JOIN_PRE_COMPLETE (0x1C)` closes Phase A and opens the peer's first-update gate. Phase B = real-time delta stream begins.
- Player proxies: host spawns a `CAI_Stalker`-backed `CProxyStalker` per peer. Peer sees a local mirror of this stalker. `XrrNetManager::register_player_dummy` / `release_player_dummy` track the `netid ↔ host_id ↔ client_id` mapping.
- Mirror NPCs: peer spawns local `CAI_Stalker` clones of host's online entities. `MirrorRegistry` tracks them. State delivered via `ALIFE_NPC_STATE_BULK` (unreliable, per-tick delta-encoded).

---

## Configs & assets

```
xrRazom/gamedata/
  configs/mod_system_xrr_attachments.ltx  ← weapon attachment overrides
  configs/mod_system_xrr_proxy.ltx        ← proxy stalker profile
  configs/text/eng|rus/ui_xrrazom.xml     ← UI strings
  meshes/actors/modded_stalker_animations/ ← OMF animation assets for peer proxy
```

Unpacked vanilla configs for reference: `C:\tmp\anomaly_unpacked\configs\`.

---

## Commit discipline

**Do not commit before the user has tested the change in-game.** "Implement this" ≠ "commit this". Wait for an explicit commit instruction after in-game verification.
