# GNS Build Integration

How to integrate GameNetworkingSockets into `xray-monolith-xrRazom` (VS2022).

---

## 1. Version pinning

GNS does not guarantee ABI stability across releases. The pinned version is recorded in
`src/xrGame/xrRazom/xrr_gns_version.h`:

```cpp
#define XRR_GNS_VERSION "1.4.1"
```

**Current pin: v1.4.1** — matched to `GameNetworkingSockets.dll` SHA256
`835eb5de16daf5c46a60cbba1722f4fbfeb1895e1fa04bfdca35ed752324097a` (Enemy mod bin,
timestamp 2024-09-15). Never change this without verifying DLL SHA256 and re-running
the smoke tests. Details in [re_findings.md](re_findings.md).

**Serialization:** xrRazom uses its own `xrr_buf.h` (little-endian binary,
`XrrWriter`/`XrrReader`) — no external serialization library.

---

## 2. File layout

Download the matching GNS release from:
`https://github.com/ValveSoftware/GameNetworkingSockets/releases`

Place into the engine repo under `3rd party/`. **Already resolved** — files are in place
from the initial setup session (2026-04-17):

```
3rd party/
  gns/
    include/
      steam/
        isteamnetworkingsockets.h
        isteamnetworkingutils.h
        steamnetworkingsockets_flat.h
        steamnetworkingtypes.h
        steamclientpublic.h
    lib/
      x64/
        GameNetworkingSockets.lib    ← generated via lib.exe /DEF from Enemy mod DLL
        GameNetworkingSockets.exp
    bin/
      x64/
        GameNetworkingSockets.dll    ← gitignored; copy from Enemy mod bin/
        libcrypto-3-x64.dll
        libprotobuf.dll
```

`3rd party/gns/bin/` is in `.gitignore`. Headers and import `.lib` are committed.

---

## 3. vcxproj changes

`xrGame` is a **static library** — the final link happens in `xrEngine` (the Application
project that produces `AnomalyDX*.exe`). Changes go in two separate projects:

**`src/xrGame/xrGame.vcxproj`** — include path so `xrr_net_*.cpp` can see GNS headers
(already applied to all 5 configurations):

```
AdditionalIncludeDirectories: ..\..\3rd party\gns\include
```

**`src/xrEngine/xrEngine.vcxproj`** — lib path and import lib for the final link:

```
AdditionalLibraryDirectories: ..\..\3rd party\gns\lib\x64
AdditionalDependencies:       GameNetworkingSockets.lib
```

Apply both sets of changes to `Debug|x64` and `Release|x64` configurations.

---

## 4. Steam initialization sequence

`ISteamNetworkingSockets` requires `SteamAPI_Init()` to have been called first. Vanilla
Anomaly may already call it for Steam achievements — check `xrEngine` initialization before
adding a second call.

Required init before any xrRazom networking is active (called once at engine startup,
before scripts load):

```cpp
void xrr_net_global_init()
{
    // Call SteamAPI_Init() here only if xrEngine has not already done so.
    // Check by testing SteamNetworkingSockets() != nullptr after engine init.

    SteamNetworkingUtils()->InitRelayNetworkAccess(); // async warm-up for SDR path
}
```

`InitRelayNetworkAccess()` is only needed if using the Steam Datagram Relay NAT traversal
path (see [re_strategy.md — NAT Traversal Decision](re_strategy.md)). It is a no-op if
using direct UDP.

Hook `xrr_net_global_init()` into the engine's post-Steam-init phase, not into the Lua
`SteamGameManager()` constructor. By the time Lua calls the constructor, GNS must already
be ready.

---

## 5. Runtime DLLs

These go into the game's `bin/` directory at release time. Source from the official GNS
release pinned in step 1:

| DLL | Source |
|---|---|
| `GameNetworkingSockets.dll` | GNS release |
| `libcrypto-3-x64.dll` | GNS release (OpenSSL dep) |
| `libprotobuf.dll` | GNS release |
| `steam_api64.dll` | Steamworks SDK redistributable |

Vanilla Anomaly DLLs — do not replace:
`icudt65.dll`, `icuuc65.dll`, `discord_game_sdk.dll`, `soft_oal.dll`, `tbb.dll`
