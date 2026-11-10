# Optick captures without the GUI

Scripted Optick captures of a running `ProfiledDX11` game (`build.ps1 -Config ProfiledDX11`), and
zone totals from them. Pairs with `test.ps1 -Exe AnomalyDX11.exe`, which loads a save and holds the
game in-world (`tests\repl.lua`).

## Capture

```powershell
python -I tools\optick\optick_capture.py 10 D:\Playground\OptickCaptures\host.opt                     # local game
python -I tools\optick\optick_capture.py 10 D:\Playground\OptickCaptures\peer.opt 3 31319             # second game on this PC
python -I tools\optick\optick_capture.py 10 D:\Playground\OptickCaptures\peer.opt 3 31318 192.168.88.210   # game on the other PC
```

- It sends the GUI's start and stop messages, then reads the stream until its end marker. It prints
  the thread table: one "X-Ray Worker Thread" record per pool thread is the healthy shape
  (`docs/engine/build-configs.md`, "Optick threads in ProfiledDX11").
- Each game takes the first free port from 31318. It serves one client, so close the GUI's
  connection first.
- A 10 s capture is about 1.3–2 GB raw; sending it takes 10–15 s locally and over a minute on the LAN.
- `<out>.opt` is the stream zlib-compressed, as Optick's own file save writes it (about a quarter
  of the raw size). Whether the GUI opens it has not been checked; the analyzer reads it, and
  still reads the `.raw` files older runs wrote.
- Capture status 5 in the handshake means the kernel tracer was refused (not admin):
  instrumentation only, no sampling.

## Analyze

```powershell
Add-Type -Path tools\optick\OptickZones.cs
[OptickZones]::Run("host.opt", "xrr", 30)                              # inclusive ms and ms/frame per (thread, zone)
[OptickZones]::Self("host.opt", "", 30)                                # exclusive time: where the time really goes
[OptickZones]::Frames("host.opt")                                      # mean, p50/p95/p99, max, frames over 33 ms
[OptickZones]::Callers("host.opt", "Main Thread", "COLLIDER::ray_query", 3, 10)   # who encloses a zone
[OptickZones]::Callers("host.opt", "Main Thread", "CActor UpdateCL", -1, 12)      # what runs inside it
[OptickZones]::Diff("peerless.opt", "coop.opt", 25)                    # largest per-frame increases
[OptickZones]::Breakdown("host.opt")                                   # self time by category and frame step
[OptickZones]::Lanes("host.opt", "Secondary Task 2", 40)               # one task's or frame step's zones
[OptickZones]::Summary("host.opt")                                     # the per-capture report
```

- A zone that nests in itself, such as `xrCDB_ray::_stab`, is counted once per nesting level, so its
  inclusive sum over-counts; `Self` counts it once.
- A zone called millions of times per capture (`R_constants::GetCBuffer`) carries Optick's own
  per-event cost, so its self time is inflated.
- `Breakdown`'s columns follow `CRenderDevice::on_idle`: the main thread runs "Render: Frame Move",
  starts the AI task ("Secondary Task 2", `XRay::Engine::GameThread`) and the other pool tasks,
  submits the render, then waits for them all. While the AI task outlasts the render submit, the
  frame is about Frame Move + the AI task; what the other columns cost does not reach the frame.
- A Lua callback has no zone of its own. Its time is the self time of the C++ zone that calls it,
  which is why `Breakdown` names those zones one by one; Lua inside the AI planner is not separable.

## GAMMA co-op scenario

```powershell
.\build_gamma.ps1 -Config ProfiledDX11 -To host,remote     # Mod Organizer closed on both PCs
.\tools\optick\gamma_coop_profile.ps1                      # remote agent running on the peer's PC
```

Runs `tools\xrr_test\tests\gamma_coop_profile.lua` with the peer on the `remote` GAMMA env:
P0 before the peer is launched, P1 4 m, P2 and P3 at the smart terrains nearest 150 m and
600 m, P4 a round-trip level transition, 40 extra creatures fighting near the host throughout. Each phase gets a capture, a `.summary.txt`, a diff
against P0, and the test's own frame and creature counts in `measures.txt`.
- For a with/without-peer comparison, run the peer on the other PC (`test.ps1 -Peer -PeerTarget
  remote`): with both games on one PC the frame mostly measures the two competing for the GPU.
- C#, not Python: the installed CPython 3.14.7 crashed in its own GC on these streams.

xrRazom's zones are `xrr::*` on the main thread, plus the "xrRazom Net Pump" thread
(`xrr::net_callbacks`).
