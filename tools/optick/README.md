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
- `<out>.opt` is the stream zlib-compressed, as Optick's own file save writes it. Whether the GUI
  opens it has not been checked; the `.raw` beside it is what the analyzer reads.
- Capture status 5 in the handshake means the kernel tracer was refused (not admin):
  instrumentation only, no sampling.

## Analyze

```powershell
Add-Type -Path tools\optick\OptickZones.cs
[OptickZones]::Run("host.opt.raw", "xrr", 30)                          # inclusive ms and ms/frame per (thread, zone)
[OptickZones]::Callers("host.opt.raw", "Main Thread", "COLLIDER::ray_query", 3, 10)   # who encloses a zone
[OptickZones]::Callers("host.opt.raw", "Main Thread", "CActor UpdateCL", -1, 12)      # what runs inside it
[OptickZones]::Diff("peerless.opt.raw", "coop.opt.raw", 25)             # largest per-frame increases
```

- A zone that nests in itself, such as `xrCDB_ray::_stab`, is counted once per nesting level, so its
  inclusive sum over-counts. Use a non-recursive zone around it (`COLLIDER::ray_query`).
- For a with/without-peer comparison, run the peer on the other PC (`test.ps1 -Peer -PeerTarget
  remote`): with both games on one PC the frame mostly measures the two competing for the GPU.
- C#, not Python: the installed CPython 3.14.7 crashed in its own GC on these streams.

xrRazom's zones are `xrr::*` on the main thread, plus the "xrRazom Net Pump" thread
(`xrr::net_callbacks`).
