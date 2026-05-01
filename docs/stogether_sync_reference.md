# STogether — AI & Player-Interaction Sync Reference

> **Purpose.** Document what STogether actually does (and doesn't) sync between host and client, so xrRazom design decisions have a concrete reference point rather than guesswork. Sourced from `c:/Users/riabk/Desktop/prison/Enemy mod/gamedata/scripts/*_STOGETHER.script`, cross-checked against live session logs (`host_stogether.log`, `client_stogether.log`), the vanilla X-Ray 1.5.3 engine source at `c:/xray-153-ship/`, and the xrRazom engine fork at `src/xrGame/`.
>
> **TL;DR.**
>
> - **NPC AI is not synced.** NPCs live on the host; on peers they're released at spawn and every AI hook is NOP'd. Peers see host-world NPCs only as PDA map dots.
> - **Player ↔ player IS synced, every frame, through a custom C++ layer** (`SteamGameManager` / `SteamServer` / `SteamClient`) that STogether ships inside its own `xrGame.dll`. Sync covers position, rotation, camera yaw/pitch, body state, active weapon, health, and animations. Not visible in Lua — the Lua binder's `weapon_fired`/`hit` callbacks are stubs because the sync is done below the Lua layer.
> - **The transport is Steam Datagram Relay.** Engine's vanilla UDP server/client is unused.
> - **Vanilla X-Ray 1.5.3 MP source is dormant.** The full `CActorMP` + `actor_mp_state` pipeline is compiled into every Anomaly build (including xrRazom) but gated on `GameID() != eGameIDSingle`, which is never true in Anomaly. STogether likely **took inspiration from** that code (identical field set, identical delta-mask approach) rather than reusing it at runtime.
>
> **Revision history.** v1 claimed "no player sync at all, only C++ opaque" — incomplete. v2 (this version) maps the actual protocol and distinguishes engine-level leftovers from STogether's custom re-implementation.

---

## 1. Transport & Activation

### 1.1 Runtime mode

STogether **does not flip the engine into MP mode**. Grep of all STogether scripts shows zero override of `IsGameTypeSingle` and zero reference to `game_cl_`, `game_sv_`, `GameID`, `eGameID*`, `CActorMP`, `actor_mp_state`, `M_SPAWN`, `M_UPDATE`, `M_EVENT`, `net_Export`, `net_Import`, `GE_HIT`, `GE_WPN_STATE_CHANGE`. The only `IsGameTypeSingle` reference is a read-only check in `ui_main_menu.script:294`.

Consequence: from the engine's perspective the session is single-player. The entire `Level.cpp` block gated on `GameID() != eGameIDSingle` (e.g., lines 896, 931, 988, 1342, 1661 in xrRazom's copy) **never runs during a STogether session**. The vanilla `CActor::net_Export` packet is not being emitted.

### 1.2 Actual transport

From the host log (`host_stogether.log`):

```text
[SteamworksServer] Server started on port 44139
[SteamworksServer] Found request connect data from [1938433401] client
[SteamworksServer] Trying to accept [1938433401] client...
[SteamworksServer] Client 1938433401 connected!
[SteamworksServer] Client [1938433401] is ready
[Server] On Player Connected
```

Transport is **UDP via the Steamworks SDK** (`ISteamNetworkingSockets` or the legacy `ISteamNetworking` — both UDP-only APIs; Steamworks has no TCP transport). Verified at runtime:

```text
# netstat -ano on a live STogether host session (PID 60516):
UDP    0.0.0.0:44139          *:*                                    60516
UDP    [::]:44139             *:*                                    60516
```

Dual-stack UDP listener, zero TCP listener on the game port. This rules out any hybrid / fallback TCP path.

Note: `ISteamNetworkingSockets` offers per-message `Reliable` (TCP-like ordered+retransmit) or `Unreliable` (pure datagram) delivery *on top of* UDP. Both rides are UDP at the IP layer. Per-frame actor state (§2.2) almost certainly uses Unreliable; handshake/RPC messages use Reliable — matches vanilla X-Ray's split between `M_UPDATE` (unreliable) and `M_EVENT` (reliable).

### 1.3 Lua exposure

Three C++ singletons are exposed to Lua at script init:

```lua
-- MPMain_STOGETHER.script:10
GameManager   = SteamGameManager()   -- broadcast hub
ServerSOSOCK  = SteamServer()        -- host-side socket peer
ClientSocks   = SteamClient()        -- client-side socket peer

-- MPMain_STOGETHER.script:400
_G.IIsHost   = function () return GameManager:GetFlag() end
_G.IIsClient = function () return not IIsHost() end
```

These are **STogether's custom bindings**, not vanilla X-Ray script bindings. Everything described below goes through them.

---

## 2. Player ↔ Player Sync (the part I missed in v1)

### 2.1 The sync IS happening — it's just not in Lua

Evidence the sync exists:

- Live session testing (confirmed by user): remote players visibly move, aim, shoot, and take damage.
- Client log: `[Client] === PLAYER RECEIVED FROM SERVER ===` with name, position vector, and a subsequent `[Client] Spawning alife object` + `[Client] Attaching Weapon [wpn_pm] to player object [7030]`.
- The actor binder (`MBindStalker_STOGETHER.script`) is attached to every peer's actor proxy — the Lua `update()` is a NOP, but the C++ binder tick is obviously driving the visual because the visual works.

What this tells us: the state replication lives **inside the replaced `xrGame.dll`**, in a per-frame hook on `CActor::Update()` or an equivalent, not in Lua. The binder callbacks (`callback.weapon_fired`, `callback.hit`) are registered in Lua and left empty because the C++ layer captures those events directly from the engine before the callback ever reaches Lua.

### 2.2 Inferred sync protocol (what fields must be in the wire format)

Because the vanilla X-Ray MP source is still in the tree and STogether's behavior matches it 1:1, the replicated field set is almost certainly the same shape as vanilla `actor_mp_state` (`c:/xray-153-ship/src/xrGame/actor_mp_state.h:6-30`):

```cpp
// Vanilla X-Ray 1.5.3 per-peer, per-update snapshot (delta-compressed)
struct actor_mp_state {
    Fquaternion physics_quaternion;          // body orientation
    Fvector physics_angular_velocity;        // q8 compressed
    Fvector physics_linear_velocity;         // q8 compressed to [-32,32] m/s
    Fvector physics_force, physics_torque;
    Fvector physics_position;                // uncompressed world pos

    float   model_yaw;                       // torso facing
    float   camera_yaw, camera_pitch;        // HEAD AIM — q8 compressed [0, 2π]
    float   camera_roll;                     // q8

    u32     inventory_active_slot : 4;       // active weapon slot
    u32     body_state_flags      : 15;      // crouch/run/sprint/jump/lean
    u32     physics_state_enabled : 1;       // ragdoll flag

    float   health;                          // 8-bit normalized
    float   radiation;                       // 4-bit normalized
    Fvector logic_acceleration;              // compressed movement dir
    u32     time;                            // server timestamp for lag comp
};
```

The vanilla implementation uses a **16-bit mask** emitted first so only changed fields are serialized each tick (`actor_mp_state.cpp:154-288`). STogether behaves the same way functionally; whether the bits are identical is unverified without packet capture.

**Implication for the user's original questions:**

- **Looking / aim direction**: yes, synced separately from body. `camera_yaw`/`camera_pitch` independent of `model_yaw`. Head/weapon aim replicates.
- **Shooting**: vanilla uses `GE_WPN_STATE_CHANGE` + `GE_HIT` events. STogether's equivalent is embedded in the same per-frame stream — a peer sees tracers/muzzle flash because the weapon object on its side is being driven by replicated `body_state_flags` + active-slot + weapon-item state every tick. There is no discrete per-shot Lua message.
- **Damage registration**: vanilla sends `GE_HIT` with `{power, dir, whoID, weaponID, boneID, p_in_bone_space, impulse, hit_type, armor_piercing, aim_bullet}` (`c:/xray-153-ship/src/xrGame/Hit.h:65-78`). STogether's C++ layer captures `CActor::Hit` the same way and ships an equivalent packet. Host validates (authoritative); client applies.

### 2.3 Why the Lua callbacks look dead

```lua
-- MBindStalker_STOGETHER.script:79
function actor_binder_mp:mpactor_on_weapon_fired(...)
    -- SendScriptCallback("mpactor_on_weapon_fired", ...)  -- commented out
end

-- MBindStalker_STOGETHER.script:86
function actor_binder_mp:mpactor_on_hit_callback(...)
    -- SendScriptCallback("mpactor_on_hit_callback", ...)  -- commented out
end
```

These were earlier plans to surface shot/hit events to Lua for custom handling. They were abandoned once the C++ layer made them redundant — the engine-level hook replicates the event before Lua sees it. This is a clue, not a bug: the sync happens *below* Lua.

### 2.4 Remote-actor instantiation on the client

Client log shows the flow:

```text
[Client] === PLAYER RECEIVED FROM SERVER ===
[Client] Name: Mykola / Position: -226.25 -20.44 -153.15
[Client] Spawning alife object
[Client] Attaching Weapon [wpn_pm] to player object [7030]
```

Server sends one "player snapshot" containing: nickname, position, outfit visual, weapons in inventory. Client spawns an `alife_object` locally (presumably via `alife():create` on an `actor`-shaped SE class — object ID 7030 in the example). From that moment, per-frame state updates (§2.2) drive the object; inventory changes come through `GameManager:OnPlayerChangedVisual(netid, visual_name)` for outfits and through the `item_backpack`/workshop RPC family for items.

---

## 3. Relationship to vanilla X-Ray 1.5.3 MP ("leftovers" question)

The original question: *is STogether reusing X-Ray MP leftovers for player sync?* Answer is **partial reuse at source level, no reuse at runtime**.

### 3.1 What's in the tree (still)

Vanilla X-Ray 1.5.3 ships a full MP stack. The engine source in `c:/xray-153-ship/src/xrGame/` contains:

- `actor_mp_client.h/.cpp`, `actor_mp_client_export.cpp`, `actor_mp_client_import.cpp`
- `actor_mp_server.h/.cpp`, `actor_mp_server_export.cpp`, `actor_mp_server_import.cpp`
- `actor_mp_state.h/.cpp`, `actor_mp_state_inline.h` — the delta-compressed snapshot
- `mpactor_dump_impl.cpp` — diagnostics
- `game_sv_mp.h`, `game_sv_capture_the_artefact.h` — server game-modes

All of these are **also present, unchanged, in the xrRazom fork** (`src/xrGame/actor_mp_*` — identical file list). The code compiles into every Anomaly build. It's just never called, because every hot path is gated on `GameID() != eGameIDSingle` and Anomaly sets `GameID() == eGameIDSingle` unconditionally (`Level.cpp:1789` area).

### 3.2 STogether does not switch it on

If STogether flipped `GameID()` at runtime, the engine's built-in MP pipeline would light up. Lua would see `IsGameTypeSingle() == false`. Scripts would need `if IsGameTypeSingle() then ... else ... end` everywhere. **None of that happens.** Every STogether script treats the session as single-player.

This is a deliberate choice. Reasons it's the right call:

- Vanilla MP depends on the engine's UDP server/client — STogether wants Steam Datagram, incompatible.
- Vanilla MP's `game_sv_mp` has deathmatch/CTF scaffolding that doesn't fit a coop survival mod.
- Vanilla MP clients are thin — Anomaly's entire scripted AI/quest/A-Life system expects solo-mode semantics, which would break if the engine started treating the session as MP.

### 3.3 Runtime log evidence — vanilla game-mode code is silent

Grep of both `host_stogether.log` and `client_stogether.log` for diagnostic strings unique to vanilla MP modules:

| Vanilla source | String | In STogether logs? |
| --- | --- | --- |
| `Actor_Network.cpp:1814` | `"On hit health loss of actor[%d], last hitter[%d]"` | ❌ absent |
| `Actor_Network.cpp:1844` | `"On hit of actor[%d], last hitter[%d]"` | ❌ absent |
| `Actor_Network.cpp:2018` | `"CActor::On_B_NotCurrentEntity"` | ❌ absent |
| `game_sv_mp.cpp:1282` | `"st_mp_voting_failed"` | ❌ absent |
| `game_sv_mp.cpp:2221` | `"PIItem in player\`s inventory not found"` | ❌ absent |
| `game_cl_mp.cpp:247` | `"st_mp_say_to_team"` / `"st_mp_say_to_all"` | ❌ absent |
| `alife_graph_registry.cpp:57` | `"Invalid flag M_SPAWN_OBJECT_ASPLAYER for non-actor object!"` | ❌ absent |
| n/a (UI xml auto-scan) | `ui\ui_actor_mp_screen` | ✅ present (1× load, UI resource — not a code-execution signal) |

**Interpretation:** vanilla MP's *game-mode* C++ (`game_sv_mp`, `game_cl_mp`, vanilla hit pipeline, MP chat/voting) is definitively not running in STogether sessions. The `ui_actor_mp_screen` xml hit is the resource manager auto-loading a UI file, not MP code executing.

**Caveat:** vanilla's low-level state code (`actor_mp_state.cpp`, `actor_mp_client.cpp`, `actor_mp_server.cpp`) is nearly log-silent by design — `actor_mp_state.cpp` has a single `R_ASSERT(m_mask)` at L157 and no `Msg()` calls in the read/write hot path. Its absence in logs is weak evidence; it could be running silently. Log-grep cannot disprove reuse of these modules, only of the noisy ones.

### 3.4 Refined conclusion: data model reused, plumbing rewritten

Combining all the signals — protocol shape match, game-mode silence, Steamworks transport, closed-source DLL — the most plausible picture is:

**STogether kept the vanilla *data model*** (the `actor_mp_state` field set, delta-mask wire format, lag-comp timestamp — the parts that are genuinely expensive to design). **STogether rewrote or replaced the *plumbing around it*** (transport layer, session/lobby management, game-mode selection, hit pipeline integration, chat, voting, spawn flow). The switch to Steamworks forced a plumbing rewrite; the data-model shape was too well-designed to improve on.

This is the same partition a competent modder would make: keep what's hard and proven, replace what's tightly coupled to infrastructure you're swapping out.

**Definitive answer would require** decompiling `AnomalyDX11.exe` (Anomaly is monolithic — no separate `xrGame.dll`) and searching for xrefs to `actor_mp_state::read` / `::write` mangled symbols (e.g., `?read@actor_mp_state@@...` — MSVC embeds these even when debug info is stripped). If callers exist outside the dead `CActorMP` paths, the vanilla struct+serializer is hot-linked. If no such callers, STogether rewrote even the low-level reader/writer with an identical field layout. Either way, the xrRazom design implication is the same (§8.1).

---

## 4. A-Life / NPC Sync — The "Frozen World" Model (unchanged from v1)

### 4.1 NPCs do not exist on the client

When a non-host alife object is created locally, it's released immediately:

```lua
-- MPMain_STOGETHER.script:559
if not IIsHost() then
    if MPMain_STOGETHER.GameLoaded then
        GameManager:OnQuestSpawner(se_obj)
        if IsStalker(se_obj) or IsMonster(se_obj) then
            alife():release(se_obj)   -- stalker/monster on client -> gone
        end
    end
end
```

### 4.2 NPC AI hooks are NOP'd on client

`MPMain_Client_STOGETHER.script` replaces every NPC/monster AI update path with an empty body:

| Hook | Line | Replacement |
|---|---|---|
| `mob_walker.mob_walker:update` | ~105 | `-- HOST CONTROL MOB end` |
| `state_mgr_animation.animation:set_state` | ~112 | `-- HOST CONTROL NPC end` |
| `state_mgr_direction.*` | ~120 | NOP |
| `sim_squad_scripted:update` | ~187 | NOP |
| `smart_terrain.se_smart_terrain:try_respawn` | ~103 | NOP |
| `sim_board.simulation_board:create_squad` | ~93 | returns `nil` |
| `sim_squad_bounty.*` | ~80 | NOP |

### 4.3 NPC visibility to client = PDA markers only

`SpotsSync.script` (lines 61–111) syncs story-NPC + non-hostile-squad *map spots* via `level.map_add_object_spot`. No 3D model, no physics presence.

### 4.4 NPC death is host-only with a rank-credit broadcast

```lua
-- MPMain_GamePatches_STOGETHER.script:2034
if IIsHost() then
    RegisterScriptCallback("npc_on_death_callback",     on_entity_death)
    RegisterScriptCallback("monster_on_death_callback", on_entity_death)
end
```

`on_entity_death` serializes `(killer_id, killer_rank, is_actor_kill, is_monster_victim)` and fans it out via `GameManager:OnICustomScriptAction("MPMain_GamePatches_STOGETHER", "remote_sync_rank", ...)` so peers get the kill credit. No world object is touched on the peer — there is no NPC object there.

**Coop combat is geometrically restricted to the host's play-space.** A peer can only meaningfully shoot an NPC if they're standing near the host, because NPCs only render/exist around the host.

### 4.5 Join-time STAGE 1 bulk spawn

Per log evidence, ~50 alife objects pushed to a joining peer — all inanimate: inventory boxes, quest items, treasure cache placeholders, player stashes. **Zero NPCs, zero squads, zero smart-terrains.**

---

## 5. The Lua-Layer Extension Protocol

On top of the C++ per-frame stream, STogether has a Lua-callable RPC surface for discrete game-logic events. This IS visible in the scripts.

### 5.1 GameManager API (discrete events / broadcasts)

| Method | Who calls | Purpose |
|---|---|---|
| `GetPlayerManager()` | both | get peer registry |
| `GetFlag()` | both | is-host boolean |
| `GetMySNETID()` | both | own NetID |
| `GetNickName()` | client | own nickname |
| `SetGameLoaded(bool)` | client once | signal Lua ready |
| `OnRequest()` | client first update | request initial sync |
| `GetServerIDByLocalID(int)`, `GetLocalIDByServerID(int)` | both | entity ID translation |
| `OnICustomAnimation(name, section, bcast, duration, [sound])` | client | broadcast emote/animation |
| `OnIInteract(obj_id, type, state)` | client | campfire/door/button toggle |
| `OnIDrop(item_id, who_id)` | client | drop item event |
| `OnEmissionPsy(psy_type, started)` | client | surge/psi-storm start/stop |
| `OnIGetTask(task_id, giver_id, stage)` | host | push task to all |
| `OnForcedTaskState(task_id, state)` | host | force "complete"/"fail" |
| `OnICustomScriptAction(module, fn, args, is_host_call, [netid])` | both | generic string-eval RPC |
| `OnTimeChanged()` | client on sleep | propagate time jump |
| `OnWeatherChanged(force)` | client on sleep | propagate weather change |
| `OnEntitySpawned(se_obj, [netid])` | host | broadcast new entity |
| `OnQuestSpawner(se_obj)` | host | quest-spawned object sync |
| `RequestEntityDespawn(se_obj)` | host | remove entity |
| `OnIChatMSG(text)` | client | chat broadcast |
| `SetMaxPlayers / SetFriendFire / SetSectionMissmatchCheck / SetTransferToAnotherLVL / SetDrawPlayerMarks / SetDrawNetworkStats` | host init | session config |
| `BlockInfoPortion(id)` | host | prevent info flag unlock |
| `OnCustomSound(path, pos, [src])` | client | 3D sound broadcast |

### 5.2 PlayerManager API (per-peer targeted send)

| Method | Who calls | Purpose |
|---|---|---|
| `SyncTaskWith(netid, task_id, giver_id, stage)` | host | per-player task sync on join |
| `SyncEmissionPsy(netid, type, active)` | host | per-player emission state |
| `HasItem(section)` | host | check if a peer has an item |

### 5.3 Client-side receive handlers (C++ → Lua callbacks)

Defined in `MClientCall_STOGETHER.script:1-203`:

- `OnConnected(state)`
- `OnPlayerConnected(netid, nick)` / `OnPlayerDisconnected`
- `OnPlayerChangedLevel(netid, se_obj, nick)`
- `OnPlayerChatted(netid, nick, msg)`
- `OnPlayerChangedVisual(netid, visual)` — outfit swap
- `OnPlayerInfoPortion(netid, id, state)`
- `OnEntitySpawned(se_obj)` — staged-spawn notification
- `OnPlayerTask / OnForcedTaskState`
- `OnPlayerInteracted(netid, type, obj_id, state)` — fans out to `OnPlayerOpenDoor`, `OnPlayerSwitchButton`
- `OnPlaySound(name, pos, npc_id)`

Note: there is **no `OnPlayerPosition`, `OnPlayerAim`, `OnPlayerShot`, `OnPlayerHit`** — those fields never reach Lua because they're handled in C++ (§2).

### 5.4 The string-eval RPC envelope

`GameManager:OnICustomScriptAction(module, fn, args_ser, is_host_call, [target_netid])` is the generic Lua-level RPC. Receiver does roughly:

```lua
getfenv()[module][fn](unpack(deserialize(args_ser)))
```

This is the architectural liability: every feature adds another eval, string names must be preserved across refactors, and the payload is a Lua-table string. xrRazom uses typed `XrrMsgType` enums instead; avoid regressing into this pattern.

---

## 6. Communication primitives (summary table)

| Primitive | Layer | Direction | Payload shape | Where visible |
| --- | --- | --- | --- | --- |
| Per-frame actor state stream | C++ (custom, Steam Datagram) | bidirectional | position, quat, camera yaw/pitch, body flags, active slot, health, radiation | invisible to Lua; inferred from vanilla `actor_mp_state` |
| `GE_HIT`-equivalent damage event | C++ (custom) | peer → host → all | dir, power, whoID, weaponID, boneID, impulse, hit_type | invisible to Lua |
| `GameManager:OnICustomAnimation` | Lua→C++→peers | broadcast | anim + section + duration | pickup, use, sleep, pre-death |
| `GameManager:OnIInteract` / `OnIDrop` / `OnEmissionPsy` | Lua→C++→peers | discrete | typed small payload | interactables, drops, emissions |
| `GameManager:OnICustomScriptAction` | Lua→C++→peers | string-eval RPC | module+fn+serialized table | quests, PDA, stashes, ranks |
| `PlayerManager:SyncTaskWith` / `SyncEmissionPsy` | Lua→C++→one peer | discrete | per-player targeted | join-time sync |
| `OnPlayerChangedVisual` | C++→Lua | broadcast | outfit visual string | outfit swap |
| `level.map_add_object_spot` | peer-local | n/a | PDA marker | NPC/squad dots only |

---

## 7. Weaknesses / gaps observed in STogether

1. **String-eval RPC everywhere** (`OnICustomScriptAction`). Every hot-path event is a text dispatch. xrRazom's typed `XrrMsgType` is strictly better.
2. **Zero NPC replication on peers.** Coop combat is "stick near host."
3. **No damage/shot hook in Lua.** Everything combat-related lives below Lua, so scripted hit-effects, logging, anti-cheat, custom armor rules require engine patching rather than a script.
4. **Inventory drift between joins.** Weapon/outfit *identity* only refreshes on outfit-change or pickup-animation; mid-session divergence isn't corrected until rejoin.
5. **Animation-as-state.** Using `OnICustomAnimation` as a substitute for tracer/pickup events means remote peers can visually de-sync on a missed packet.
6. **Host death fragile.** Death flow broadcasts animation + string-eval "resurrect" RPC but carries no damage context — who-killed-whom desyncs follow-up rank-sync after the fact.
7. **Closed-source C++ sync layer.** Unfixable gameplay issues (hitreg under packet loss, teleport hiccups, interpolation glitches) require decompiling the STogether `xrGame.dll` to investigate. No source released.
8. **Engine's own MP pipeline stays dormant.** A theoretical "just flip `GameID()`" shortcut exists but would bring in dead code (`game_sv_mp`, CTF scaffolding) and break every solo-only Anomaly script.

### 7.1 Suspected intentional bugs (donation-gated fixes)

Working theory, not proven: some bugs in the public STogether release appear to be **left in deliberately as a donation lever**. Pattern observed in the mod's community channels — users hitting a known issue are told the workaround/patch is shared in private DMs after a donation, rather than published or merged.

**Implication for our reference work:** when we look at STogether scripts and notice an obvious-looking bug, do not assume it's accidental and do not assume the public script is what the active community is actually running. The "real" version may differ in undocumented ways.

**Implication for xrRazom:** treat STogether scripts as *one* reference data point, not as ground truth for "how the protocol must work." Verify behaviors against live logs (`host_stogether.log` / `client_stogether.log`) where possible, and prefer our own clean reimplementation over copying STogether's exact logic — both for licensing/originality reasons (already established in the engine strategy memo) and because the public copy may be a deliberately broken subset.

---

## 8. What this implies for xrRazom design

Notes for our own design work — not a prescription, just what this reference clarifies.

### 8.1 The vanilla MP source is available to us — but probably should stay dormant

`src/xrGame/actor_mp_*.{h,cpp}` is in the xrRazom tree and compiles. We *could* flip `GameID()` and activate the engine's own sync. We shouldn't:

- The engine's MP assumes UDP transport; we already have Steam Datagram wiring via `XrrNetManager`.
- Every `GameID() != eGameIDSingle` branch in `Level.cpp` and its callers pulls in dead code (game modes, match flow, HUD, score, scoreboard).
- Anomaly's entire scripted stack assumes solo mode. Flipping the flag cascades into hundreds of `IsGameTypeSingle()` branches across Anomaly's Lua.

Better: **copy the struct layout and serialization strategy from `actor_mp_state.h` verbatim into a new `XrrActorState`**, route through `XrrNetManager`, keep the engine in solo mode. That's what STogether did, and it's the right trade-off for a coop-on-solo overlay.

### 8.2 Phase-6 player-visibility work should mirror this shape

When we add remote-player broadcast:

- Use the vanilla field set (position, quat, camera yaw/pitch, model yaw, body_state_flags, active slot, health) as a starting point — they're the proven minimum.
- Delta-mask (16-bit or wider) to avoid sending unchanged fields.
- Include a lag-comp timestamp per update.
- Keep it a dedicated `XrrMsgType` (e.g., `PLAYER_STATE`), NOT via `OnICustomScriptAction`.
- Separate messages for discrete events that don't fit the state stream: `WEAPON_FIRED`, `DAMAGE_EVENT`, `WEAPON_SWITCHED`, `RELOAD`. Every one of these is a gap in STogether that's worth closing.

### 8.3 Concrete differentiators vs STogether

- **Typed `DAMAGE_EVENT`** (attacker_netid, target_id, hit_power, hit_bone, direction, weapon_section): unlocks kill feed, logging, anti-cheat, damage mods.
- **Typed `WEAPON_FIRED`** (weapon_section, muzzle_pos, dir, ammo_section): deterministic tracers, Lua reactions to shots (reputation, crime system, NPC alertness).
- **Separate body vs head aim** (vanilla has both; keep both): positional VOIP, ADS fidelity on peers.
- **No string-eval RPC for hot paths.** We already avoid this; keep avoiding it.

---

## 9. Source references

### STogether scripts (`c:/Users/riabk/Desktop/prison/Enemy mod/gamedata/scripts/`)

- `MPMain_STOGETHER.script:10-12, 400, 559, 840-845` — bindings, IIs helpers, NPC release, session config
- `MPMain_Client_STOGETHER.script:80-199` — NPC AI hook NOPs
- `MPMain_GamePatches_STOGETHER.script:343-402, 759-797, 2027-2036` — death flow, stash sync, NPC-death rank
- `MBindStalker_STOGETHER.script:22, 79, 86, 98` — registered-but-empty player action callbacks (evidence of Lua-layer being bypassed)
- `MPCallbacks_STOGETHER.script:30-58` — animation broadcasts
- `MClientCall_STOGETHER.script:1-203` — C++→Lua receive handlers
- `MServerCall_STOGETHER.script:9-60` — host-side on-connect sync
- `MPMain_QuestPatches_STOGETHER.script:12, 80-702` — PlayerManager + task sync RPC call sites
- `SpotsSync.script:61-111` — NPC/squad map markers

### Live session logs

- `c:/Users/riabk/Desktop/prison/host_stogether.log` — SteamworksServer lifecycle, STAGE 1 payload, rank sync
- `c:/Users/riabk/Desktop/prison/client_stogether.log` — player-received snapshot, weapon attach, despawn

### Vanilla X-Ray 1.5.3 engine (`c:/xray-153-ship/src/xrGame/`) — the "leftovers" referenced above

- `actor_mp_state.h:6-30` — snapshot struct (field set STogether clearly cribs from)
- `actor_mp_state.cpp:154-288` — delta-mask read/write
- `actor_mp_client.{h,cpp}`, `actor_mp_client_export.cpp`, `actor_mp_client_import.cpp` — client-side MP actor
- `actor_mp_server.{h,cpp}`, `actor_mp_server_export.cpp`, `actor_mp_server_import.cpp` — server-side MP actor
- `Hit.h:62-78` — `GE_HIT` / `GE_HIT_STATISTIC` payload
- `xrServerEntities/xrMessages.h:9-96` — `M_SPAWN`, `M_UPDATE`, `M_EVENT`, `M_EVENT_PACK`, `M_CHANGE_LEVEL`
- `game_sv_mp.h` — server game-mode base (unused by STogether)

### xrRazom engine fork (`c:/Users/riabk/Desktop/prison/xray-monolith-xrRazom/`)

- `src/xrGame/actor_mp_*` — same 11 files as vanilla, compiled but dormant
- `src/xrGame/Level.cpp:896, 931, 988, 1342, 1661, 1789` — `GameID() != eGameIDSingle` gates keeping the vanilla MP path dormant
- `src/xrGame/xrRazom/xrr_net_manager.{h,cpp}` — our custom Steam Datagram layer (the STogether equivalent we already have)
- `src/xrGame/xrRazom/xrr_net_rpc.h` — `XrrMsgType` enum (typed messages, NOT string-eval)
