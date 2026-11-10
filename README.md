# xrRazom

Peer-to-peer co-op networking layer for STALKER Anomaly (xray-monolith engine).
xrRazom adds a Steam SDK / standalone GameNetworkingSockets transport, peer
mirror entities, and the sync subsystems needed to keep two players' worlds in
agreement during co-op play.

The engine is based on upstream Modded Exes MT release **2026.10.11**
(`themrdemonized/xray-monolith`, branch `all-in-one-vs2022-wpo-mt`). Its README —
vanilla Modded Exes documentation, patch list, full changelog — is preserved at
[README-modded-exes.md](README-modded-exes.md).

## Repo layout

xrRazom lives in two trees:

- `src/xrGame/xrRazom/` — C++ (XrrNetManager, mirror/proxy registries, RPC handlers, sync modules).
- `xrRazom/gamedata/scripts/` — Lua callbacks, MCM, RPC handler shims, UI overrides.

Engine files are edited directly too. Co-op hooks sit behind
`xrr_engine_bridge.h` predicates, so solo play runs the upstream path; engine
fixes and features that change solo play on purpose are listed in
[docs/engine/upstream-divergence.md](docs/engine/upstream-divergence.md).
See [CLAUDE.md](CLAUDE.md) for the full architecture, message protocol, and
contribution rules.

## Getting the dependencies

A fresh clone needs three things the repo does not carry:

1. **Submodules** (the Optick profiler): `git submodule update --init --recursive`.
2. **The Steamworks SDK.** It is Valve's and sits behind a Steamworks partner
   login, so download it from
   [partner.steamgames.com/downloads](https://partner.steamgames.com/downloads/list),
   then install it into the checkout:

   ```powershell
   .\tools\setup_steamworks.ps1 -Sdk <steamworks_sdk zip or extracted folder>
   ```

   The script copies the headers, `steam_api64.lib` and `steam_api64.dll` into
   place and warns if the SDK's interface versions differ from the ones the code
   is written against. `build.ps1` stops with a pointer to it while the SDK is
   missing.
3. **`GameNetworkingSockets.dll`** in `xrRazom\bin\`: build it as described
   [below](#building-gamenetworkingsockets-from-source) (v1.5.1; the pinned
   SHA256 is in `src/xrGame/xrRazom/core/xrr_gns_version.h`), or copy it from an
   xrRazom release zip's `bin\`.

The upstream engine's own prerequisites are in
[README-modded-exes.md](README-modded-exes.md).

## Building the engine

Toolchain: VS2022 + Windows SDK 10.0.22621.0 + v143 + `/std:c++17`.
Solution `src/engine.sln`, project `src/xrGame/xrRazom/xrRazom.vcxproj`.

The [build.ps1](build.ps1) script handles MSBuild + deploy to the
install roots declared in the gitignored `build.local.ps1` (see
`build.local.example.ps1`).

```powershell
.\build.ps1                  # DX11-AVX + deploy
.\build.ps1 -SkipBuild       # script-only redeploy
.\build.ps1 -All             # all DX8..DX11-AVX
.\build.ps1 -Zip             # also stage a release zip
```

Script edits always go in `xrRazom/gamedata/scripts/` — never edit an
install's `gamedata` directly; `build.ps1 -SkipBuild` is the deploy path.

## Building GameNetworkingSockets from source

The standalone (non-Steam) transport links against `GameNetworkingSockets.dll`,
built from Valve's open-source [GameNetworkingSockets](https://github.com/ValveSoftware/GameNetworkingSockets)
tree. The build statically links OpenSSL and protobuf into the DLL, so the only
file we ship is `GameNetworkingSockets.dll` itself — no separate
`libcrypto-*.dll` / `libprotobuf.dll` / `abseil_*.dll` runtime deps.

### Prerequisites

- VS2022 Build Tools (or any VS2022 edition) with the **MSVC v143 toolchain** —
  same one the engine uses. CMake (≥3.10) and ninja both ship inside the VS
  install; no separate install is needed.
- Git on PATH.
- A working tree of GameNetworkingSockets cloned anywhere *outside* this repo
  (e.g. `C:\dev\GameNetworkingSockets`).

### Build

1. From the GNS workspace, clone and bootstrap vcpkg (the project's
   `vcpkg.json` pins protobuf + OpenSSL via manifest mode):

   ```powershell
   cd C:\dev\GameNetworkingSockets
   git clone https://github.com/microsoft/vcpkg
   .\vcpkg\bootstrap-vcpkg.bat -disableMetrics
   ```

   If you ever used `--depth 1` and CMake later complains about a missing
   baseline commit, run `git -C vcpkg fetch --unshallow`.

2. Configure + build through a `vcvars64.bat`-aware wrapper. vcpkg's MSVC
   detection also needs `vswhere.exe` on PATH:

   ```bat
   @echo off
   set GNS_ROOT=C:\dev\GameNetworkingSockets
   set VCVARS="C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
   set NINJA="C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja\ninja.exe"

   cd /d "%GNS_ROOT%" || exit /b 1
   call %VCVARS%      || exit /b 1
   set PATH=%PATH%;C:\Program Files (x86)\Microsoft Visual Studio\Installer

   cmake -S . -B build -G Ninja ^
     -DCMAKE_MAKE_PROGRAM=%NINJA% ^
     -DCMAKE_BUILD_TYPE=Release ^
     -DCMAKE_TOOLCHAIN_FILE=vcpkg\scripts\buildsystems\vcpkg.cmake ^
     -DVCPKG_TARGET_TRIPLET=x64-windows-static-md ^
     -DBUILD_SHARED_LIB=ON -DBUILD_STATIC_LIB=OFF ^
     -DOPENSSL_USE_STATIC_LIBS=ON ^
     -DProtobuf_USE_STATIC_LIBS=ON ^
     -DMSVC_CRT_STATIC=OFF
   if errorlevel 1 exit /b 1

   %NINJA% -C build GameNetworkingSockets
   ```

   The vcpkg install of static OpenSSL + protobuf is the slow phase (~10–20
   minutes the first time; subsequent rebuilds reuse the cached binaries).

3. Verify the DLL has no leaked deps — only system DLLs + the MSVC redist
   should appear:

   ```powershell
   dumpbin /dependents build\bin\GameNetworkingSockets.dll
   ```

   If `libcrypto`, `libprotobuf`, or anything `abseil_*` shows up, the static
   flags didn't take — re-check `OPENSSL_USE_STATIC_LIBS` / `Protobuf_USE_STATIC_LIBS`
   and the `x64-windows-static-md` triplet.

### Drop into the engine repo

Two artifacts move into `xray-monolith-xrRazom`:

| From (in the GNS build) | To (in this repo) |
| --- | --- |
| `build\bin\GameNetworkingSockets.dll` | `xrRazom\bin\GameNetworkingSockets.dll` *(gitignored; deployed by build.ps1)* |
| `build\src\GameNetworkingSockets.lib` | `3rd party\gns\lib\x64\GameNetworkingSockets.lib` *(checked in; engine link target)* |

Then bump [`src/xrGame/xrRazom/core/xrr_gns_version.h`](src/xrGame/xrRazom/core/xrr_gns_version.h)
with the new DLL's SHA256, rebuild the engine (`build.ps1`), and verify the
standalone-GNS path (a peer install running without Steam) connects cleanly. The
relinked engine's PE import table now references `GameNetworkingSockets.dll`
directly — no rename hack at deploy time.

### Headers come from the Steamworks SDK

`3rd party/gns/include/steam/` holds the **full Steamworks SDK headers** that
`tools/setup_steamworks.ps1` installs, not the GNS-only subset that the
open-source tree ships. They serve double duty: the Steam transport path needs
`isteamuser.h` / `isteamfriends.h` / `steam_api.h`; the standalone GNS path
needs the three networking interfaces (`Sockets012` / `Utils004` /
`Messages002`). The relevant struct layouts and vtable order are stable across
GNS releases at the same interface version, so the SDK headers continue to
drive newer GNS DLLs correctly. **Do not overwrite this directory from the GNS
source drop** — you would lose the Steam-side headers.

## License

The engine is GSC Game World's, under the non-commercial terms in
[License.txt](License.txt); xrRazom's own code is distributed under the same
terms. [NOTICE.txt](NOTICE.txt) lists the third-party components in a build,
and their license texts are in [`3rd party/licenses/`](3rd%20party/licenses/);
release zips carry all of them in `bin\licenses\`.

## Commit discipline

Do not commit binaries or sync changes before the change has been verified
in-game with a real peer session. "Implement this" ≠ "commit this" — wait for
explicit instruction once both installs have confirmed the behaviour.
