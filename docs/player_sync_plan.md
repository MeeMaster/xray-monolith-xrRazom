# Player-Sync Layer — Design Plan

**Historical.** Player sync shipped 2026-04-26. Canonical reference: [`player_sync.md`](player_sync.md). This file is preserved as the original design rationale.

> Companion to `docs/stogether_sync_reference.md`. That document reverse-engineered what STogether does; this document records our own design decisions and integration approach.

## Context

xrRazom's alife-broadcast work (`fa8cd8f7`) gets a joining client the host's static world (inventory boxes, quest items, stashes). It does **not** yet make players visible to each other — WIP commit summary: *"client sees static npcs, actors not visible to each other"*. The next phase needs a per-frame player-state stream so peers are mutually visible, can aim, shoot, and damage each other.

The vanilla X-Ray 1.5.3 MP source tree — `actor_mp_*` (11 files, ~1250 LOC), `Hit.h`/SHit, `xrMessages.h` — is present in xrRazom, compiled but dormant (gated on `GameID() != eGameIDSingle`, never true in Anomaly). STogether kept the vanilla data model (delta-compressed `actor_mp_state` snapshot) and rewrote the plumbing around it (Steamworks transport, own RPC envelope). We do the same.

---

## Scope

- **Movement + combat in one pass.** Per-frame state stream (position, rotation, camera yaw/pitch, body flags, active weapon slot, health, radiation) **plus** typed `WEAPON_FIRED` and `DAMAGE_EVENT` messages.
- **Port the data model, don't `#include` vanilla MP headers.** Copy struct layout and delta-mask serializer into new `src/xrGame/xrRazom/xrr_actor_state.{h,cpp}`. Vanilla files stay dormant — zero coupling risk with CActorMP / game_sv_mp headers.
- **Engine stays in `eGameIDSingle`.** Every vanilla MP gate (`GameID() != eGameIDSingle`) stays closed. Our code runs in xrRazom's own dispatch.
- **Host authority for damage.** Client sends intent, host validates, host re-broadcasts resolved event. No client-side prediction this pass.
- **Out of scope (this pass):** peer-actor proxy class, reload/weapon-switch as discrete messages (inferred from state stream), lag-compensation rewind, interpolation smoothing.

---

## Transport

xrRazom is on **UDP** via GameNetworkingSockets ([xrr_net_manager.cpp:26](../src/xrGame/xrRazom/xrr_net_manager.cpp#L26)) — same as STogether. Steamworks has no TCP transport. No transport migration needed.

We currently send everything with `k_nSteamNetworkingSend_Reliable` ([xrr_net_rpc.cpp:45](../src/xrGame/xrRazom/xrr_net_rpc.cpp#L45)) — TCP-like reliability layered on top of UDP. That's correct for discrete events but wrong for a per-frame delta stream: one dropped packet causes head-of-line blocking for every later update until the retransmit arrives. Vanilla MP split `M_UPDATE` (unreliable) from `M_EVENT` (reliable) for this reason.

**Per-message delivery mode:**

| Message | Mode | Rationale |
| --- | --- | --- |
| `PLAYER_STATE` | Unreliable | 20 Hz delta stream; next packet supersedes the dropped one 50 ms later. |
| `DAMAGE_EVENT` | Reliable | Discrete event, loss is unacceptable. |
| `WEAPON_FIRED` | Reliable | Audio/visual cue matters more than bandwidth; reconsider only if profiling demands it. |

**Pre-req:** add `send_unreliable` / `broadcast_unreliable` to `XrrRpcDispatcher` — one-line change, pass `k_nSteamNetworkingSend_Unreliable` instead of `Reliable`.

---

## Reusable pieces from vanilla MP

### Verbatim-portable
- [src/xrGame/actor_mp_state.h:6-30](../src/xrGame/actor_mp_state.h#L6-L30) — 16-field snapshot struct (transport-agnostic). Port as `XrrActorState`.
- [src/xrGame/actor_mp_state.cpp:154-288](../src/xrGame/actor_mp_state.cpp#L154-L288) — delta-mask read/write via `NET_Packet::w_float_q8` / `w_sdir`.
- [src/xrGame/actor_mp_state_inline.h](../src/xrGame/actor_mp_state_inline.h) — small helpers.
- [src/xrGame/Hit.h:5-89](../src/xrGame/Hit.h#L5-L89) — `SHit` struct with `Read_Packet` / `Write_Packet`. Not MP-gated; reuse the header directly.

### Reference-only (read but do not use)
- `actor_mp_client_export.cpp` / `actor_mp_client_import.cpp` — fill-from-actor and apply-to-actor helpers. Read for reference; rewrite in xrRazom to avoid CActorMP inheritance and the `IsDemoPlay()` branch at [actor_mp_client_import.cpp:77](../src/xrGame/actor_mp_client_import.cpp#L77).
- `CActor::net_Export` / `net_Import` in [Actor_Network.cpp:125](../src/xrGame/Actor_Network.cpp#L125) — hard-gated on `GameID() == eGameIDSingle`.
- `game_sv_mp.{h,cpp}` / `game_cl_mp.{h,cpp}` — deathmatch/CTF scaffolding. Do not touch.

### Already in place in xrRazom
- `XrrNetManager::update(lua_State*)` at [xrr_net_manager.cpp:197](../src/xrGame/xrRazom/xrr_net_manager.cpp#L197) — called every frame from `CActor::UpdateCL()` at [Actor.cpp:1131](../src/xrGame/Actor.cpp#L1131). Natural send-tick site.
- `XrrMsgType` enum at [xrr_net_rpc.h](../src/xrGame/xrRazom/xrr_net_rpc.h) — 24 types today; add `PLAYER_STATE`, `WEAPON_FIRED`, `DAMAGE_EVENT`.
- `send_rpc_all` / `send_rpc_to` at [xrr_net_manager_send.cpp](../src/xrGame/xrRazom/xrr_net_manager_send.cpp) — new sends plug in here.

---

## Files to create / modify

### New files (`src/xrGame/xrRazom/`)
- `xrr_actor_state.h` — `XrrActorState` struct + `NET_Packet` read/write signatures.
- `xrr_actor_state.cpp` — ported delta-mask serializer.
- `xrr_player_sync.h` / `xrr_player_sync.cpp` — orchestrator:
  - `fill_from_actor(CActor*, XrrActorState&)` — mirrors `actor_mp_client_export.cpp:fill_state`.
  - `apply_to_proxy(netid, const XrrActorState&)` — mirrors `actor_mp_client_import.cpp:net_Import`.
  - `tick_send()` — called from `XrrNetManager::update` at ~20 Hz.
- `xrr_damage_sync.h` / `xrr_damage_sync.cpp` — hooks `CActor::Hit`, serializes `SHit`, sends `DAMAGE_EVENT` to host. Host validates and re-broadcasts.

### Modified files
- [xrr_net_rpc.h](../src/xrGame/xrRazom/xrr_net_rpc.h) — append `PLAYER_STATE`, `WEAPON_FIRED`, `DAMAGE_EVENT` to `XrrMsgType`.
- [xrr_net_rpc.cpp](../src/xrGame/xrRazom/xrr_net_rpc.cpp) — dispatch arms for the three new types; add `send_unreliable` / `broadcast_unreliable` sibling methods (`k_nSteamNetworkingSend_Unreliable`). `PLAYER_STATE` dispatches C++ only. `DAMAGE_EVENT` / `WEAPON_FIRED` dispatch C++ with a thin typed Lua callback — never string-eval.
- [xrr_net_manager.cpp](../src/xrGame/xrRazom/xrr_net_manager.cpp) — call `xrr_player_sync::tick_send()` in `update()` after existing poll/drain. Throttle to ~20 Hz.
- [Actor.cpp](../src/xrGame/Actor.cpp) — one call-out to `xrr_damage_sync::on_local_hit(SHit&)` inside `CActor::Hit`. Single line, zero logic in the engine file.
- [xrr_net_script.cpp](../src/xrGame/xrRazom/xrr_net_script.cpp) — expose typed Lua callbacks for kill feed and damage-taken. No new string-eval surface.

---

## Integration call-site map

| Direction | Call chain | Description |
| --- | --- | --- |
| Send tick | `CActor::UpdateCL` → `XrrNetManager::update` → `xrr_player_sync::tick_send` | Fill `XrrActorState` from local actor, delta-encode, `broadcast_unreliable(PLAYER_STATE)` ~20 Hz |
| Recv apply | `dispatch_one(PLAYER_STATE)` → `xrr_player_sync::apply_to_proxy` | Decode snapshot, apply to peer proxy |
| Damage send | `CActor::Hit` → `xrr_damage_sync::on_local_hit` | Client `send_reliable(host, DAMAGE_EVENT)`; host validates, `broadcast_reliable(DAMAGE_EVENT)` |
| Weapon fire | `CWeapon::FireTrace` (or existing hook) → `broadcast_reliable(WEAPON_FIRED)` | Payload: `{weapon_section, muzzle_pos, dir, ammo_section, active_slot}` |

---

## Assumptions

- **Peer-actor representation already exists.** The alife-broadcast work spawns peer objects with a targetable ID. `apply_to_proxy` writes into that. If no such object exists, a thin proxy class is a prerequisite. **Verify first when implementation starts.**
- **`NET_Packet` is safe outside the engine's MP context.** It's a pure serialization buffer; no MP coupling in the class itself.
- **20 Hz send rate is adequate.** Tune after first live test.
- **Delta-mask keeps bandwidth flat.** Stationary actor tick can be < 10 bytes with the 16-bit field mask. Validate with telemetry.

---

## Known problems and mitigations

1. **Missing proxy-actor class.** If alife-broadcast only creates inert server entities with no renderable `CActor`-like binding, `apply_to_proxy` has nowhere to write. Would need `CXrrPeerActor` first.

2. **`SHit` carries `CObject*`.** Pointer is meaningless over the wire. `SHit::Write_Packet` serializes by NetID — verify [Hit.h:57-58](../src/xrGame/Hit.h#L57-L58) handles the cross-peer case, or add a `netid` → `CObject*` resolution step using `XrrPlayerManager`'s existing ID translation.

3. **Camera yaw/pitch source.** `actor_mp_state` stores `camera_yaw/pitch` and `model_yaw` independently. Verify the exact `CActor` accessors in xrRazom — check `actor_mp_client_export.cpp:fill_state` for the pattern, then confirm field names haven't been renamed in this 18-year-old tree.

4. **Ragdoll quaternion.** When `physics_state_enabled` flips (death), `character_physics_support()` may have no meaningful quaternion. Port the vanilla branch faithfully.

5. **Weapon-fired event timing.** `WEAPON_FIRED` may arrive before the next `PLAYER_STATE` updates the active slot on the peer. Mitigation: include `active_slot` in the `WEAPON_FIRED` payload itself.

6. **Damage loopback.** Host re-broadcasts a `DAMAGE_EVENT` that includes itself as recipient. Check whether `broadcast_reliable` already skips the sender; add a guard if not.

7. **Delta-mask baseline per peer.** Delta compression requires a last-sent baseline per recipient. Start with a single shared baseline (simpler; slight wire-size cost when a peer joins late). Upgrade to per-connection baselines if bandwidth profiling demands it.

8. **Join-time full state.** First `PLAYER_STATE` to a joining peer must be a full (non-delta) snapshot so the receiver has a baseline. Add a "force full" flag on the sender, mirroring vanilla's `write` call with `mask = 0xFFFF`.

9. **Engine file hooks.** Every added line in `Actor.cpp` or weapon fire path is a future merge-conflict risk. Keep hooks to a single call-out forwarding into xrRazom — zero logic in the engine file.

10. **Net-proto review required.** Three new messages with four symmetry points each (writer, reader, enum, Lua handler). Run `netproto-reviewer` before merge.

---

## Verification

**Build check** — add new files + enum entries + empty dispatch arms, verify clean build under v143 before writing any logic.

**Round-trip unit test** — serialize a populated `XrrActorState` into a `NET_Packet`, read it back, assert bit-exact. No game session needed.

**Two-client live test:**
- Both players visible, moving smoothly.
- Head yaw independent of body yaw (aim replicates).
- Weapon fire: both see muzzle flash + tracer, target takes damage.
- Death: `physics_state_enabled` flips, remote sees ragdoll.
- Peer log (`C:\Sandbox\riabk\New_Box\drive\D\Games\Anomaly xrRazom Peer\appdata\logs\`) shows `PLAYER_STATE` at ~20 Hz, no overread errors, `IsGameTypeSingle()` still true.

**Net-proto review** — run `netproto-reviewer` agent on all three new messages end-to-end.

---

## Deferred

- Interpolation smoothing on the receiver side.
- Lag-compensation rewind for damage.
- Dedicated `RELOAD` / `WEAPON_SWITCH` messages (inferred from state stream for now).
- `docs/actor_state_sync_reference.md` — final wire-format record, written after first live test once the format is stable.
