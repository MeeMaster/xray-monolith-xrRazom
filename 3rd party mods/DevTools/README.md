# Anomaly DevTools — Lua profiler & logger

Third-party mod: per-function Lua timings (calls, avg/median/min/max/total,
self time) in an ImGui window, with CSV, `.folded` flamegraph and `.dot`
call-graph export. It fills the gap Optick leaves: Optick sees Lua as one zone.
Test environment only — `Bundle = 'None'` in `lib\xrr-common.ps1`, so no release
zip carries it.

- **Author:** CDEV
- **Source:** https://www.moddb.com/mods/anomaly-devtools — the link the package's
  own README gives; it returned 404 on 2026-11-10, and ModDB's mod and addon
  searches found nothing for "devtools".
- **Original package:** `Anomaly_DevTools_v1.3.5.zip` (its `meta.ini` and docs
  still say 1.3.0). Its `README.md` / `documentation.md` are not staged.

## ⚠️ Payload is not tracked in git

The mod's files are **gitignored**: another author's redistributable content.
To rebuild the working tree, extract the zip's `gamedata\` into
`3rd party mods/DevTools/gamedata/`, or run `tools\fetch_mods.ps1 -From <folder>`
on the folder holding the zip.

## Deployment

```powershell
.\build.ps1 -SkipBuild -Mod devtools          # both Default installs
.\build_gamma.ps1 -SkipBuild -Mod devtools    # MO2 mod "xrRazom DevTools"
```

On a vanilla install it ships packed as `db\mods\30_devtools_gamedata.db0`,
not loose. Its `mod_script_devtools_early.ltx` adds the profiler to
`script.ltx`'s `[common] script` list, and a deploy prunes loose scripts but not
loose configs: a run without `-Mod devtools` would leave that list naming
scripts that are gone. The archive keeps both halves together — and stays
enabled until `db\mods\30_devtools_gamedata.db0` is deleted by hand.

`script.ltx` is its own ini in `CScriptEngine`, outside `pSettings`, so the mod
does not change the co-op config fingerprint: a host and peer may differ on it.

## Using it in co-op

In game: F11 → DevTools → Profiler. It times by replacing every function in
each `_G` module table with a wrapper (`devtools_profiler_wrap.script`), which
brings these hazards:

- **Disabling profiling can revert patches.** `unwrap_module` writes back the
  functions it saved at wrap time, over anything that patched the table since.
  Choose on or off before a session; restart instead of switching off.
- **Tracebacks point at the wrapper.** Wrapped calls go through `pcall` and are
  re-thrown with `error()`. Don't triage script errors with it on.
- **Self time and call graphs are unreliable on `develop-mt`.** The a-life tick
  runs Lua on `GameThread`; its frames land in the same shared call stack as the
  main thread's. Per-function totals are mostly sound.
- **It only sees calls through the module table.** A reference taken before
  wrapping (`local f = mod.fn`, a function handed to `RegisterScriptCallback`,
  a patch's stored original) stays unwrapped. `axr_main.make_callback` is
  special-cased, so callback dispatch shows up under the callback's name.
- **The wrapper allocates on every call**, which inflates small hot functions.
  Profile one module at a time (presets), with Minimal Mode and Timed Profiling.

Its exports default to `<install>\appdata\devtools\`, a folder nothing creates, so
they fail until it exists; `tools\xrr_test\tests\devtools_profile.lua` passes
`appdata\logs\` paths instead.

## Scripted run

```powershell
.\test.ps1 -Test tools\xrr_test\tests\devtools_profile.lua [-Peer]
```

Profiles `xr_conditions`, `xr_effects`, `xr_logic` and every loaded `xrr_*` module
for 60 s (`-ExtraArgs "-xrr_prof_sec N -xrr_prof_mods a,b"` to change), logs the
top 15 by total time, and writes `appdata\logs\xrr_devtools_<role>.csv` / `.folded`.
