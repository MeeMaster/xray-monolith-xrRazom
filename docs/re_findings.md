# Reverse Engineering Findings — STogether (AT2.0)

Targeted behavioral audit of the closed-source STogether binaries at
`C:\Users\riabk\Desktop\prison\Enemy mod\bin\` (AT2.0 Build 16, timestamp 2026-04-02).
This document is companion reading for [re_strategy.md](re_strategy.md) and
[protocol_spec.md](protocol_spec.md).

**Status:** Complete (2026-04-17, Ghidra sessions 1–2). All three Phase-1 behavioral
unknowns resolved. Wire-format capture (Step 5) remains optional and is not required
for Phase 2 implementation.

---

## Non-goals (explicit)

- **Not a full decompilation** of the STogether exe. Only the three behavioral unknowns
  in [re_strategy.md §Phase 1](re_strategy.md#phase-1--recover-the-lua-api-surface-reverse-engineering)
  are targeted.
- **Not a wire-format clone.** xrRazom defines its own typed protocol
  ([protocol_spec.md](protocol_spec.md)). RE confirms our design doesn't overlook
  anything STogether encodes, but we do not aim for byte-compatibility.
- **Not a launcher hook.** We never modify the STogether binaries. Analysis is
  read-only; dynamic analysis (x64dbg) uses breakpoints, not patches.
- **Not a DLL-injection path.** Option B from
  [engine_research.md](engine_research.md#option-b--dll-injection--lua_state-hook) is
  explicitly rejected. Our engine layer is a recompile of xray-monolith.

---

## Binary identity

### STogether executables (AT2.0 Build 16, built 2026-04-02 22:2x–22:37)

SHA256 of each shipped variant in `Enemy mod/bin/`:

| File | SHA256 |
|---|---|
| AnomalyDX8.exe     | `4b0f23ffb46397704fb2497fefa6a8b7772edb198485ad57bb4eb53c7f8071bb` |
| AnomalyDX8AVX.exe  | `21132acc3dc06672b941ca90e11dcb32d13e97e26fd3326dfae46bbdfcad7be7` |
| AnomalyDX9.exe     | `df67b92f27deeb4116b5460290970d1f0c4f9c2389c8a8e08e4afc2f862d2b37` |
| AnomalyDX9AVX.exe  | `f197d2837097d8a3a3f63dd306f2a56acd4dcde1192d0ebe8349309fd128c3fc` |
| AnomalyDX10.exe    | `f5240ba756b8738a09cdb50ff34efc3e8d610708942340bd062f0ef66556becb` |
| AnomalyDX10AVX.exe | `01815415b7cba2509d60741f89c813e00e519497e34952f921d4411ba7eb5ac6` |
| AnomalyDX11.exe    | `01d69963f26fb9246336e806ba1ea0b4b45bedbf943e1e1b4c3bebfb838101bd` |
| AnomalyDX11AVX.exe | `86fd2aea806f11a47e9a4156df8bf9bee51c6866258dd90bfe5e90d1bc9b5b3c` |

### Shipped runtime DLLs (STogether distribution)

| File | SHA256 | Source |
|---|---|---|
| GameNetworkingSockets.dll | `835eb5de16daf5c46a60cbba1722f4fbfeb1895e1fa04bfdca35ed752324097a` | Valve GNS release (timestamp 2024-09-15) |
| libcrypto-3-x64.dll       | `dda8a7315b2ce22c34b00b299079eefb7c5d4dde208d98e6ad79e932b04fcde2` | Bundled with GNS release (OpenSSL 3.x) |
| libprotobuf.dll           | `235743100f98c349ae981ea070621519bfc36ad960f40853a005ac0d4e0018c9` | Bundled with GNS release |
| steam_api64.dll           | `e082bf5c9f881c822b1540a76b74f9d15e18019a73ebd206a559595badcb7f65` | Steamworks SDK redistributable |

**Audit target:** `AnomalyDX11.exe` is the canonical analysis target. All 8 variants
were rebuilt from the same source within a ~15-minute window, so findings generalize.
DX11 (non-AVX) is chosen because it's the widest-compatibility build and matches most
users' runtime.

---

## PE-level findings (dumpbin, read-only)

Confirmed without Ghidra, from `dumpbin /HEADERS` and `/IMPORTS:`:

- **Format**: PE32+ (x64), Windows GUI subsystem.
- **Linker**: 14.44 (VS2022).
- **Entry point**: `0x140E4FBD8`, image base `0x140000000` (size ≈ 20.8 MB text section).
- **Security flags**: NX, High Entropy VA, Terminal Server Aware. **Relocations stripped**,
  no ASLR. No debug directory content of interest (no embedded PDB path).
- **No PDBs shipped** anywhere under `Enemy mod/`.
- **Exports present** (0x10E0 bytes of export directory) — unusual for an application;
  worth investigating in Ghidra whether STogether re-exports anything for a launcher /
  sidecar DLL to consume.

### GNS imports (confirms STogether uses a standalone GNS build)

`AnomalyDX11.exe` imports from `GameNetworkingSockets.dll`:

- `GameNetworkingSockets_Init`
- `GameNetworkingSockets_Kill`
- `SteamNetworkingSockets_LibV12`
- `SteamNetworkingUtils_LibV4`
- `SteamNetworkingIPAddr_ParseString`

### Steam imports (confirms listen-server topology at binary level)

From `steam_api64.dll`:

- User interface: `SteamInternal_SteamAPI_Init`, `SteamAPI_RunCallbacks`, `SteamAPI_Shutdown`,
  `SteamInternal_FindOrCreateUserInterface`, `SteamInternal_ContextInit`,
  `SteamAPI_GetHSteamUser`, `SteamAPI_IsSteamRunning`.
- GameServer interface: `SteamGameServer_GetHSteamUser`, `SteamGameServer_RunCallbacks`,
  `SteamGameServer_Shutdown`, `SteamInternal_FindOrCreateGameServerInterface`.
- Callback registration: `SteamAPI_RegisterCallback`, `SteamAPI_UnregisterCallback`.

Using both the User and GameServer interfaces on the same process is classic
listen-server design — consistent with [re_strategy.md](re_strategy.md) topology
assumptions.

---

## ⚠ Critical divergence: STogether's init path is NOT what we want

**STogether uses standalone GNS init.** The import of `GameNetworkingSockets_Init` is
the dead giveaway: that entry point only exists in the standalone (non-Steamworks)
GNS build. In that mode GNS does not go through Steam for identity or relays — it uses
its own crypto and direct sockets.

**xrRazom (SDR / Option A) must NOT mirror this.** SDR requires:

```cpp
SteamAPI_Init();                                         // not GameNetworkingSockets_Init
SteamNetworkingUtils()->InitRelayNetworkAccess();        // warm up SDR relays
// SteamNetworkingSockets() returns the Steamworks-integrated variant,
// not the one registered by GameNetworkingSockets_Init.
```

STogether _can_ initialize both Steam and standalone GNS in the same process because
they live in different namespaces (the standalone exports have the `GameNetworkingSockets_`
prefix). But the two networking instances do not share relays, identities, or
connections. xrRazom uses only the Steamworks-integrated path and does not link
against `GameNetworkingSockets_Init`.

See [build_integration.md §4](build_integration.md#4-steam-initialization-sequence) for
our init sequence.

---

## Toolchain (to be confirmed during Step 1 install)

Expected versions once Step 1 of the RE plan is completed. Fill in exact versions after
install so reproducing the analysis yields byte-identical offsets.

| Tool | Version | Install path |
| --- | --- | --- |
| Ghidra          | installed (version TBD) | `C:\tools\ghidra\` |
| x64dbg          | _pending_ | `C:\tools\x64dbg\` |
| Python          | 3.12.0    | `C:\Users\riabk\AppData\Local\Programs\Python\Python312\` |
| pefile          | _not installed (not needed yet)_ | pip |
| capstone        | _not installed (not needed yet)_ | pip |
| dumpbin.exe     | 14.37.32822 (VS2022 BuildTools) | Already installed |

Ghidra project location: `C:\tools\ghidra-projects\STogether\`.

---

## GNS version pinning

GNS DLL resource table has no `VS_VERSION_INFO` block (Valve does not embed one). File
timestamp is 2024-09-15.

**Pinning procedure (pending Step 1 of RE plan):**

1. Download candidate GNS releases from
   https://github.com/ValveSoftware/GameNetworkingSockets/releases — start with tags
   released in July–September 2024.
2. For each candidate, compute SHA256 of the `GameNetworkingSockets.dll` in the official
   zip and compare against `835eb5de16daf5c46a60cbba1722f4fbfeb1895e1fa04bfdca35ed752324097a`.
3. If no exact match, diff exported ordinals (`dumpbin /EXPORTS`) between candidate and
   STogether copy. The version with matching ordinals is the match.
4. Record the chosen tag here, in `3rd party/gns/VERSION.txt` in the engine repo, and in
   `src/xrGame/xrr_gns_version.h` per
   [build_integration.md §1](build_integration.md#1-version-pinning).

**Pinned version: v1.4.1** (GNS release 2024-09-15). SHA256 of `GameNetworkingSockets.dll`
matches `835eb5de16daf5c46a60cbba1722f4fbfeb1895e1fa04bfdca35ed752324097a`. Recorded in
`src/xrGame/xrRazom/xrr_gns_version.h` and [build_integration.md §1](build_integration.md#1-version-pinning).

---

## Resolved behavioral unknowns

Three questions from [re_strategy.md §Phase 1](re_strategy.md#phase-1--recover-the-lua-api-surface-reverse-engineering)
that cannot be answered from Lua source alone. Each is filled in after Ghidra Step 4.

### `GetMySNETID()` — what value is returned, and is it stable?

**Status:** ✅ resolved.

**Location:** `0x140484e60` (renamed in Ghidra to `SteamGameManager_GetMySNETID`).
Called from the master Lua registration function via a `.def` shim at
`FUN_14048e310` (renamed `luabind_def_GetMySNETID_shim`). The method-name string
`"GetMySNETID"` lives at `0x140f50e88`.

**Decompilation:**

```c
undefined4 SteamGameManager_GetMySNETID(longlong param_1)
{
    return *(undefined4 *)(param_1 + 400);  // param_1 + 0x190
}
```

**Analysis:**

- Return type is `undefined4` = **32-bit unsigned integer**. Not Steam64 (that would be
  8 bytes). The earlier working hypothesis was wrong.
- No Steam API call, no derivation — it's a pure field read from offset `0x190` (400)
  of the `CSteamSocketGameManager` object.
- The 32-bit value is almost certainly one of:
  - **`HSteamNetConnection`** (GNS typedefs it as `uint32`) — ephemeral, changes on every
    `ConnectP2P`.
  - **A host-assigned slot / player index** — stable for the session, 0 = host
    convention.
- Disambiguation _(optional, not required for our implementation)_: find the single
  write site for `this + 0x190` — either a call to
  `SteamNetworkingSockets::AcceptConnection` / `ConnectP2P` (HSteamNetConnection) or a
  counter increment on peer join (slot index).

**Implication for xrRazom:**

We do **not** match STogether's 32-bit type. See Design Decisions §_snetid_.
`XrrNetManager::get_my_snetid()` returns `u64` (Steam64) — intentional divergence, not
an oversight. Field population timing is irrelevant under our design because the Steam64
comes from `SteamUser()->GetSteamID().ConvertToUint64()` at `SteamAPI_Init` time, not
at connect time.

### `SetGameLoaded(bool)` — gate or state-machine transition?

**Status:** ✅ resolved.

**Location:** `0x140484d90` (renamed `SteamGameManager_SetGameLoaded`). Registered via
`FUN_14048e7d0` shim; method-name string `"SetGameLoaded"` at `0x140f50e28`.

**Decompilation:**

```c
void SteamGameManager_SetGameLoaded(longlong param_1, undefined1 param_2)
{
    if (*(char *)(param_1 + 0x181) != '\0') {
        *(char *)(param_1 + 0x185) = param_2;
        return;
    }
    // silent no-op (Ghidra shows *x = *x — compiler artifact of empty else)
    return;
}
```

Reconstructed original:

```cpp
void CSteamSocketGameManager::SetGameLoaded(bool loaded) {
    if (!m_ready) return;       // this + 0x181
    m_game_loaded = loaded;     // this + 0x185
}
```

**Analysis:**

- **Not** a state-machine transition. Just a byte store.
- **Not** a connection-accept gate — no `AcceptConnection`, `CreateListenSocketP2P`,
  or `SetConnectionUserData` calls in this function.
- **Is** silently gated by a prerequisite flag at `this + 0x181` (likely
  `m_ready` / `m_networking_initialized`). Calls before the prerequisite fires are
  dropped without error.
- Whatever reads `this + 0x185` (the accept path, probably) lives in a different
  function and was not investigated — not needed for our implementation.

**Likely cause of a known xrRazom-side bug:** scripts call `SetGameLoaded(true)`
early in the join flow; if the prerequisite flag isn't yet set, the write is
discarded and the connection-accept path continues to see stale `false`. Matches
the "join-time sync collision" symptom in the weak-points notes.

**Implication for xrRazom:**

`XrrNetManager::set_game_loaded(bool)` can be a **plain setter** — no prerequisite
gate, no init-ordering constraint vs `CreateListenSocketP2P`. SDR's own connection
state machine (`InitRelayNetworkAccess` + GNS connection-state callbacks) handles
readiness. We replace STogether's fragile m_ready-gate with explicit
`XrrConnectionManager` state observability.

### `OnIInteract` type values — is the table complete?

**Status:** ✅ resolved.

**Two overloads found** (LuaBind method overloading, same name different signatures):

- `SteamGameManager_OnIInteract_v1` at `0x140152e80` — takes `(this, game_object_ptr, type, state)`.
- `SteamGameManager_OnIInteract_v2` at `0x140152f50` — takes `(this, object_id_u16, type, state)`,
  internally resolves id → pointer via `FUN_140134fe0` on something like a level-object
  registry at `*(longlong *)(DAT_141260dc0 + 0x88938)`.

Registration in the master via shims `FUN_1404933b0` and `FUN_1404936a0`. The name
string `"OnIInteract"` at `0x140f513e0` is **only** xref'd from those two shims — not
from the master directly, because of the `pcVar6` reuse pattern (see Gotchas below).

**Both overloads do identical work after signature normalization:** gate on
`this + 0x185` (our `m_game_loaded` flag from `SetGameLoaded`), translate local
obj_id → server_id via `FUN_1400fb5d0`, pack a 24-byte fixed-size struct, send
reliable. **Neither has a `switch` on `type`.** The value is forwarded straight
from Lua to the wire.

**Type-value enumeration done via script grep** (10× cheaper than finding the
host-side receiver). All call sites in STogether's
`Enemy mod/gamedata/scripts/MPMain_GamePatches_STOGETHER.script`:

| Line | Call | Type |
| --- | --- | --- |
| 408 | `OnIInteract(obj:id(), 0, false)` | `0` — campfire off |
| 424 | `OnIInteract(obj:id(), 0, true)` | `0` — campfire on |
| 483 | `OnIInteract(self.object:id(), 2, true)` | `2` — button |
| 1167 | `OnIInteract(self.object:id(), 1, self.st.closed)` | `1` — door |

**Type values in the wild: `{0, 1, 2}` only.** Our
[protocol_spec.md INTERACT table](protocol_spec.md#interact-type-values-0x01) is
correct and complete — no changes needed.

**Wire-format observation (STogether's packet layout, for reference — we do NOT mirror it):**

```text
offset 0:  uint32 = 4       (field count? size? unknown — fixed value)
offset 4:  8 bytes of zero  (header/padding)
offset 12: uint8 = 0x25     (STogether's internal message-type byte for Interact)
offset 13: 7 bytes reserved (remainder of offset-12 slot)
offset 20: uint16 server_id
offset 22: uint8  type      (0/1/2)
offset 23: uint8  state     (bool)
```

Send flags = `8` = `k_nSteamNetworkingSend_Reliable`. Total 24 bytes. Fixed-size C
struct, no msgpack. xrRazom's protocol is unrelated — our
[protocol_spec.md](protocol_spec.md) uses `[1 byte: type][msgpack payload]`; STogether's
`0x25` byte at offset 12 has no relation to our `0x01` INTERACT marker.

---

## LuaBind landmarks

### Master registration function

**`luabind_register_all_classes` at `0x140486820`** (Ghidra auto-name
`FUN_140486820`). All Lua-exposed classes and all console commands are registered in
this single function. It is the unique root for the entire Lua-facing API surface.

Call-graph anchor: if you're ever lost in the decompilation, come back here.

### Classes bound to Lua (6 total — 4 expected, 2 previously unknown)

| Lua name | C++ class (from RTTI) | Our mapping |
| --- | --- | --- |
| `SteamServer` | `CSteamOfflineSocketServer` | `XrrServer` |
| `SteamClient` | `CSteamOfflineSocketClient` | `XrrClient` |
| `PlayerManager` | `PlayerManager` | `XrrPlayerManager` |
| `SteamGameManager` | `CSteamSocketGameManager` | `XrrNetManager` |
| `SteamNetConnectionRealTimeStatus_t` | GNS struct | _not yet mapped — see Discovered API below_ |
| `PlayerData` | `PlayerData` | _not yet mapped — see Discovered API below_ |

The "Offline" prefix on `CSteamOfflineSocketServer` / `CSteamOfflineSocketClient` is
notable — STogether may have historical offline-only variants of these that were
retrofitted with GNS, or the prefix is a misleading internal name. Worth one Ghidra
breakpoint during dynamic analysis (Step 5) to confirm these are the classes actually
used in online play.

### Class-registration helper functions (in `luabind_register_all_classes`)

These write the RTTI / typeinfo slots for each class. Useful as landmarks when
navigating the decompilation:

| Class | Helper called in body |
| --- | --- |
| `SteamServer` | `FUN_1404a2330` |
| `SteamClient` | `FUN_1404a23f0` |
| `PlayerManager` | `FUN_1404a24b0` |
| `SteamGameManager` | `FUN_1404a25e0` |
| `SteamNetConnectionRealTimeStatus_t` | `LAB_1404a26a0` |
| `PlayerData` | `LAB_1404a22f0` (ctor/init: `LAB_1404a2310`) |

### `.def()` shim pattern

Every `.def("Name", &Class::Method)` expands to a templated shim function at a
unique address (e.g. `FUN_14048e310` for `GetMySNETID`). Inside each shim, the
method name is **hardcoded** (Ghidra sees it as a literal pointer like
`0x140f50e88`), even though the shim also takes the name as a parameter. This
happens because the compiler specializes the template per signature and inlines
the string constant.

Practical consequence: to locate the actual C++ implementation of a given Lua
method, don't stop at the `FUN_xxxxxxxx` shim from a string xref — back up to the
master registration function and take the function pointer (the `local_res8 =`
assignment) immediately preceding the shim call.

### Gotcha — `pcVar6` reuse for overloads

When a LuaBind method has **overloads** (same name, different signatures), the
compiler reuses the local string pointer variable across the overload registrations:

```c
local_res8 = <impl for overload #1>;
pcVar6 = "OnIInteract";   // explicitly loaded here (this line is hidden if name is compile-time constant)
lVar3 = <shim_v1>(lVar3, 0x140f513e0, &local_res8);  // first overload — literal address
local_res8 = <impl for overload #2>;
lVar3 = <shim_v2>(lVar3, pcVar6, &local_res8);       // subsequent overloads — reuse pcVar6
```

The result: **`Ctrl+F` on the method-name string address in the master registration
finds only the first overload**, or nothing at all if Ghidra folded the string
literal into `pcVar6` before the first use. The only reliable way to enumerate all
overloads is to xref the **method-name string** itself (`Ctrl+Shift+F`), which
lands you in each per-overload shim. Then xref each shim to find its call site in
the master.

`OnIInteract` was the first method we hit where this mattered — the string
`0x140f513e0` has two xrefs (to `FUN_1404933b0` and `FUN_1404936a0`, the two
overload shims), and the master's calls to both use `pcVar6`, not the literal.

---

## Discovered API surface (not in pre-RE inventory)

RE confirmed the four known classes but also revealed **two additional classes** bound
to Lua, plus **many additional methods** on the known classes. These were missing from
the inventory in [re_strategy.md §Phase 1](re_strategy.md#phase-1--recover-the-lua-api-surface-reverse-engineering)
because they either aren't called from the xrRazom scripts we already read, or they
were called via `OnICustomScriptAction` string-eval and so left no surface-level trace.

### New Lua-exposed classes

**`PlayerData`** — per-player data block.

Methods observed (non-exhaustive): `GetPosition`, `GetVisual`, `GetNickName`, and
~8 more still at unresolved string-pointer addresses. C++ type: `PlayerData` (RTTI
matches Lua name exactly). No bridge in our interfaces yet; will likely map to an
`XrrPlayerData` struct exposed via `XrrPlayerManager::get_player_data(netid)`.

**`SteamNetConnectionRealTimeStatus_t`** — GNS's live connection stats struct, exposed
directly to Lua.

This is GNS's own POD (`SteamNetConnectionRealTimeStatus_t`) — ping, bytes/sec, packet
loss, etc. STogether scripts can read live network stats. Our equivalent would be
exposing the same struct through `XrrNetManager::get_connection_status(netid)`,
probably only if scripts actually want the data. Audit the Lua side before adding this
to our C++ layer.

### Additional methods on `SteamGameManager`

Observed in the `.def()` chain but not in our pre-RE inventory:

`GetOurWebsite`, `SetNickName`, `SetServerName`, `IsStashFirstFilled`,
`OnEntityDestroyed`, `OnEntityUpdateID`, `OnEntityDropWeapon`, `OnWeatherFXChanged`,
`OnIInfoPortion`, `OnIChatMSG`, `OnIChangedFaction`, `OnSaveGame`.

Plus roughly a dozen more `.def()` calls whose method-name argument is a raw
`0x140f51xxx` string pointer Ghidra hasn't auto-decoded — resolving these is a
mechanical walk (`G` → address, examine, rename).

### Additional methods on `PlayerManager`

`SyncTimeWith`, `PlayerExist`, `PlayerObjectExist`, `SendRewardToAll`,
`SyncLevelObjectsWith`.

### Console commands (not bound to Lua — registered as X-Ray console commands)

Registered in the same master function via `CCC_*` vtables. These are admin / debug
console commands, not part of the Lua API:

`mp_olmode`, `mp_nickname`, `sendmoney`, `kickplayer`, `connect`, `reconnect`,
`createserver`, `mdisconnect`, `sync_time_with_clients`, `sync_weather_with_clients`,
`sync_weatherfx_with_clients`, `chat_msg`.

We may or may not want to replicate these for xrRazom. Not MVP. Worth a checkbox at
Phase 3 to decide per-command.

### Implication for [re_strategy.md §Phase 2](re_strategy.md#phase-2--engine-fork--c-implementation)

The "New source files to add" list does not yet account for `PlayerData` or
`SteamNetConnectionRealTimeStatus_t`. Before writing C++, audit the xrRazom Lua layer
for calls to these — if scripts use them, add `xrr_player_data.h/.cpp` and wrap the
GNS status struct. If scripts don't, skip.

---

## Design decisions flowing from RE

### SNETID: Steam64 (u64), not u32 — intentional divergence from STogether

STogether's `GetMySNETID()` returns a 32-bit field (see Resolved Unknowns above).
xrRazom's `XrrNetManager::get_my_snetid()` returns `u64`, specifically a Steam64 ID
obtained from `SteamUser()->GetSteamID().ConvertToUint64()` at `SteamAPI_Init` time.

**Why diverge:**

1. **Stability across reconnects.** Steam64 is tied to the Steam account, not the
   connection handle. Scripts can safely use it as a persistent routing key.
2. **SDR alignment.** Option A (our chosen NAT path) uses
   `SteamNetworkingIdentity::SetSteamID64(...)` — Steam64 is already the canonical
   peer address in our transport.
3. **Unknown-by-design acceptable.** Whether STogether's u32 is
   `HSteamNetConnection` or a host-assigned slot id does not affect us: neither
   matches our semantics, so we replace the concept entirely.
4. **Rewriting scripts anyway.** We're not preserving STogether's Lua API
   byte-for-byte — `xrr_*.script` modules pick up Steam64 as they're ported.

**Affected code:**

- [xrr_net_manager.h](../xray-monolith-xrRazom/src/xrGame/xrRazom/xrr_net_manager.h) —
  `u64 get_my_snetid() const;` already correct.
- [xrr_player_manager.h](../xray-monolith-xrRazom/src/xrGame/xrRazom/xrr_player_manager.h) —
  `sync_task_with(u64 netid, ...)` already correct. The `add_peer` and `remove_peer`
  signatures take `u64 netid` — keep as-is.
- Wire protocol — `TASK_SYNC_WITH` and `EMISSION_SYNC_WITH` in
  [protocol_spec.md](protocol_spec.md#message-type-table) already use `netid(u64)`.
  No change needed.

No implementation changes land from this decision — the existing headers are already
designed around Steam64. Documenting here so the u64/u32 mismatch with STogether's
binary does not get "fixed" later by someone chasing byte-compatibility.

---

## Wire-format observations

**Status:** _pending x64dbg capture (Step 5, optional for MVP)._

Only needed if Steps 1–4 leave ambiguity about whether STogether sends any traffic before
application-level messages (e.g. a pre-handshake negotiation). If no such ambiguity
remains after the decompilation, skip this step.

**To record if captured:**

- [ ] First 32 bytes of the first `SendMessageToConnection` call after
      `ConnectP2P` / `AcceptConnection`.
- [ ] Whether STogether uses `k_nSteamNetworkingSend_Reliable` or `_Unreliable` for
      HELLO-analog traffic.
- [ ] Any bytes that don't correspond to a known field in
      [protocol_spec.md HELLO](protocol_spec.md#connection-handshake).

---

## Changelog

- 2026-04-17 — Initial findings doc. Binary hashes, PE-level imports/exports, and the
  standalone-GNS-vs-SDR divergence recorded from `dumpbin` output. Ghidra / x64dbg
  sections left as placeholders pending Steps 1–5 of the RE plan.
- 2026-04-17 — Ghidra analysis session 1 (Step 3 + partial Step 4):
  - Master registration function identified at `0x140486820`
    (`luabind_register_all_classes`).
  - Six Lua-bound classes confirmed (not four) — `PlayerData` and
    `SteamNetConnectionRealTimeStatus_t` added to the Discovered API section.
  - `GetMySNETID` resolved: `0x140484e60`, returns u32 from `this + 0x190`. Not
    Steam64. Design decision recorded to diverge and use Steam64 in xrRazom anyway.
  - Additional methods + console commands discovered and itemized for future mapping.
  - LuaBind `.def` shim pattern documented (templated per-signature, method name
    hardcoded in shim).
  - `SetGameLoaded` and `OnIInteract` still pending.
- 2026-04-17 — Ghidra analysis session 2 (Step 4 complete):
  - `SetGameLoaded` resolved: `0x140484d90`. Plain flag setter gated by
    `this + 0x181` prerequisite; silent no-op if prerequisite not set. Writes
    `m_game_loaded` at `this + 0x185`. Same flag is read by `OnIInteract`, so
    the gate is load-bearing across the networking code.
  - `OnIInteract` resolved: two LuaBind overloads at `0x140152e80` (takes game
    object pointer) and `0x140152f50` (takes u16 object id, resolves via
    registry). Neither has a type switch — raw pass-through to wire.
  - Type values confirmed via STogether script grep:
    `MPMain_GamePatches_STOGETHER.script` uses only `{0, 1, 2}`. No
    undocumented types; `protocol_spec.md` INTERACT table is complete.
  - `pcVar6` reuse gotcha documented — Ctrl+F on method-name addresses in the
    master misses overloads; must xref the name-string itself and walk outward
    through each overload's shim.
  - STogether wire-format for Interact captured as reference only (msg_type
    byte `0x25` at offset 12 of a 24-byte fixed struct). xrRazom's protocol
    remains unrelated.
  - **All three Phase-1 behavioral unknowns now resolved.** No further Ghidra
    work required before starting Phase 2 C++ implementation, unless Lua
    migration surfaces additional unknowns from the Discovered API section
    (`PlayerData`, `SteamNetConnectionRealTimeStatus_t`, the dozen methods
    with unresolved string pointers).
