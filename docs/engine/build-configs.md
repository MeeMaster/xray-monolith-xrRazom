# Build configurations and the engine baseline

Facts about how the engine is compiled that change what the source means: which configurations
evaluate `VERIFY`, what the shipping build therefore does not check, how xrRazom's cross-module includes
resolve, and which commit is the vanilla 1.5.3 engine. **Vanilla** marks engine behaviour; **xrRazom**
marks what this repo adds. How to run a build is in the header of `build.ps1`, not here.

Where files live: `xrDebug_macros.h`, `net_utils.h` and `blackbox/` are in `src/xrCore/`; `pure.h` is in
`src/xrEngine/`; a bare `.cpp` or `.h` is in `src/xrGame/`; xrRazom's own code is in
`src/xrGame/xrRazom/`.

## Contents

- [When the exe disagrees with the source](#when-the-exe-disagrees-with-the-source) — link-time
  optimization folded a flag, and how to check the shipped code.
- [Which builds evaluate VERIFY](#which-builds-evaluate-verify) — the macro, the configurations that
  define it, and the trap in reasoning from a `VERIFY` body.
- [What the shipping build does not check](#what-the-shipping-build-does-not-check) — `CHK_DX`,
  duplicate frame registration, `NET_Packet` overflow.
- [Cross-module includes in xrRazom](#cross-module-includes-in-xrrazom) — why `../../<Module>/` works at
  any folder depth.
- [The vanilla engine baseline](#the-vanilla-engine-baseline) — the commit the 1.5.3 exe came from.

## When the exe disagrees with the source

**xrRazom, observed in Release-AVX:** whole-program optimization (`WholeProgramOptimization` in
`xrRazom.vcxproj`) folded every read of one file-static `bool`, the rescue hold's
`s_hold_was_valid` in `sync/xrr_wounded.cpp`, to `false`. It kept the one `= true` store. A plain
`cl /O2` of the same file keeps every read, so the fold happens at link time; the reason was not
found. The readers vanished from the exe: the engine input gates, the teardown, and helpers only
reachable through them (`xrr_wounded_view_stop`, `hold_target_in_reach`). Making the flag `volatile` and
forcing a full rebuild brought every read back. Which of the two fixed it is not known: an
incremental link that kept stale code is as likely as a real fold, so force a full rebuild before
blaming the optimizer. `build.ps1 -Force` is that rebuild: for the configurations being built, it
drops the xrGame/xrRazom objects and the exe link's `/LTCG:INCREMENTAL` state
(`_build\intermediate\<config>\xrEngine\*.iobj`, `*.ipdb`), so the LTCG link regenerates code for
every function; other projects' objects are reused. `<config>` is the xrEngine project
configuration (`ReleaseR4-AVX` for DX11-AVX), not the `-Config` name. The flag is a plain `bool`
again, and a later DX11-AVX build keeps its reads (checked with `u` in `CActor::g_cl_CheckControls`;
`hold_target_in_reach` is present).

**An ordinary build keeps the link state, so an inlined constant or layout can stay stale.**
Observed: 14 world-reach senders kept a retired enum value (`Live == 3`) in an exe built that way;
a forced link of the same source had none. The `heli_mirror` test covers only the helicopter
stream, so a green run does not clear the other streams. After changing an enum, a struct layout or an
inline function body that many files use, force the rebuild before judging a run.

When the log contradicts every path in the code, read the shipped code before reasoning further.
The build's PDB is beside the exe in `_build\_game\bin_dbg`:

    cdbX64.exe -z "<install>\bin\AnomalyDX11AVX.exe" -y "<repo>\_build\_game\bin_dbg" -lines \
               -c "uf AnomalyDX11AVX!<function>; q"

`x AnomalyDX11AVX!<name>` shows whether a function still exists at all, or only as an inline
record in its callers.

## Which builds evaluate VERIFY

**Vanilla: outside `DEBUG`, `VERIFY(expr)` evaluates `expr` only when `USE_VERIFY_IN_RELEASE` is
defined.** Without it, `xrDebug_macros.h` defines `VERIFY` as `do {} while (0)`. With it, a failed
`VERIFY` calls `Debug.soft_fail`. No xrGame configuration in `src/engine.sln` defines `DEBUG`.

`src/xrGame/xrGame.vcxproj` defines `USE_VERIFY_IN_RELEASE` only in the `Verified*` configurations:
`VerifiedDX11`, `Verified` and `VerifiedDX11ASAN`. `Release`, `Release-AVX` and `ProfiledDX11` do not.
`build.ps1`'s default `-Config DX11-AVX` builds xrGame as `Release-AVX` (`src/engine.sln`), so the
shipping build never evaluates a `VERIFY`. Two consequences:
1. **A `VERIFY` body is not a crash risk in the shipping build.** For example,
   `CALifeSwitchManager::add_online` wraps `ai().game_graph().vertex(object->m_tGraphID)->level_id()` in
   a `VERIFY`. `CGameGraph::vertex` (`game_graph_inline.h`) does no bounds check, so an unknown id reads
   past the vertex array. In `Release` that read never happens. A stale graph id is still a bug there,
   just not an out-of-bounds read.
2. **Do not validate a fix on a `Verified*` build.** There the expression runs and can `soft_fail`, which
   the shipping build never does.

**Vanilla: `R_ASSERT` is live in every configuration.** `CSE_ALifeDynamicObject::switch_online` and
`switch_offline` really abort on a wrong `m_bOnline`.

Do not confuse the `VERIFY` above with the one in `blackbox/DiagAssert.h`. That header's fallback
`VERIFY(x)` is `((void)(x))`, which does evaluate. No xrGame translation unit includes it; only
`blackbox/*.cpp` do.

## What the shipping build does not check

- **Vanilla: `CHK_DX(x)` is just `x` outside `DEBUG`** (`xrDebug_macros.h`). The DXGI call runs and its
  `HRESULT` is dropped, so a failed call that leaves a null out-pointer becomes an access violation. For
  example, `GetContainingOutput` returns `DXGI_ERROR_UNSUPPORTED` when the window sits on a monitor that
  the device's adapter does not own (hybrid-graphics laptops). xrRazom checks that one call
  (`src/Layers/xrRender/xr_effgamma.cpp`).
- **Vanilla: `CRegistrator::Add` (`pure.h`) does not refuse a duplicate.** Its duplicate check is
  `DEBUG`-only, and it always appends. A level adds itself to `Device.seqFrame` in `IGame_Level::Load`
  and removes itself only in its destructor. A second `Device.seqFrame.Add(g_pGameLevel)` runs
  `CLevel::OnFrame` twice per frame; the bullet manager then queues each `EVENT_REMOVE` twice and crashes
  in `CBulletManager::CommitEvents`. Never add the level again.
- **Vanilla: `NET_Packet::w` checks its bounds only with a `VERIFY`** (`net_utils.h`). The buffer is a
  fixed `NET_PacketSizeLimit` (16 KB), so an overflow writes past it into `B.count` without a word.
  Destroying a box with several hundred children packs one reject and one destroy sub-event per child
  into one `M_EVENT_PACK`, about 25 bytes per child. xrRazom: `xrServer::Process_event_destroy`
  (`xrServer_process_event_destroy.cpp`) appends each sub-event through an overflow-checked
  `append_packed`.

## Cross-module includes in xrRazom

**xrRazom: `../../<Module>/…` reaches an engine module from any folder depth.** Most files in
`src/xrGame/xrRazom/<subsystem>/` write `#include "../../xrSound/Sound.h"` or
`"../../xrEngine/defines.h"`: two levels up, however deep the file is. That path does not resolve
relative to the file, which would point at `src/xrGame/xrSound/`. It resolves through an
`AdditionalIncludeDirectories` entry in `xrRazom.vcxproj`, `$(SolutionDir)3rd party\luabind\`: from
`src/3rd party/luabind/`, `../../xrSound` is `src/xrSound`.

The file-relative form also compiles: `#include "../../../xrEngine/xr_ioconsole.h"` from
`net/xrr_net_rpc.cpp` resolves to `src/xrEngine`. A few files use it. Both work; copy the form a
sibling file in the same subsystem uses, so a folder reads consistently.

## The vanilla engine baseline

**Vanilla: the Anomaly 1.5.3 exe matches commit `b8d8e42cb`.** Its message is "X-Ray Monolith Engine for
S.T.A.L.K.E.R. Anomaly 1.5.3" (author `Anomaly`), and it is an ancestor of `develop-mt`. Diff an engine
file against this commit to see what vanilla 1.5.3 did before the modded-exes upstream and xrRazom
changed it.
