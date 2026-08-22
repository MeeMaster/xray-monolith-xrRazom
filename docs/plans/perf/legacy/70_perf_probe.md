# Plan 7 — Perf tooling: reuse `rs_stats`, build only stutter detection

Status: **design, revised 2026-07** after mapping the engine's `CStats`
(`Device.Statistic`) system. The first draft proposed a bespoke frame-time +
per-phase profiler; **most of that already exists in the engine.** This plan now
reuses it and builds only the one missing piece — stutter/hitch detection — plus
a thin hook to show xrRazom's own phases on the existing overlay.

## Key finding: the engine already profiles the frame — including live NPC think

`rs_stats 1` (console cvar, `xr_ioc_cmd.cpp:1009`) or the ImGui debug menu
**File → Stats** (`imgui_base.cpp:204`) toggles the `CStats` overlay. It already
shows, **live and per-frame**:

- **FPS / RFPS / TPS** (`Stats.cpp:170`).
- **`EngineTOTAL`** = whole-frame move (`device.cpp:725`), **`Sheduler`**
  (`xrSheduler.cpp:446`), **`UpdateClient`** (+ crow/total counts,
  `xr_object_list.cpp:247`), and the full **`RenderTOTAL`/`CALC`/`DUMP*`**
  breakdown.
- **`aiThink: <ms>, <count>`** (`Stats.cpp:276`) — **the NPC-think cost, live**,
  fed from `CAI_Stalker` (`ai_stalker.cpp:1411`) and `CCustomMonster`
  (`CustomMonster.cpp:400`); `count` = NPCs thought that frame. Plus live
  `AI_Path` / `AI_Node` / `AI_Vis*`. (`AI_Range` is a dead timer — ignore it.)

**This is the measurement we've wanted the whole time.** The "real sustained cost
is NPC think, but the counters only count bubble-*wins*, not ms" gap (Plan 2 /
the crow analysis) is closed for free: `aiThink.result` is the ms, `aiThink.count`
is the population paying it.

**The one gotcha:** `device.cpp:387` sets `g_bEnableStatGather = rsStatistic`
every frame, and every `CStatTimer::Begin/End` no-ops when it's false
(`FTimer.h:206`). So **all these timers read 0 unless `rs_stats` is on** — turning
the overlay on *is* the measurement switch. (Matters for our own timers below.)

## What the engine does NOT have → what we build

Confirmed absent across `Stats.*` / `FTimer.*` / `StatGraph.*`: **frame-time
history, min/max, 1%/0.1% lows, and hitch/spike detection.** `CStatTimer` keeps
only a smoothed `result` (jump-up / decay-down, `FTimer.cpp:19`). `CStatGraph` is
a history-ring widget but is wired only to the network BPS/RPC graphs. And the
overlay is **read by eye** — smoothed values, and manual screenshot reads are too
noisy to trust (confirmed in practice: two screenshots gave unreliable numbers).
So:

1. **Stutter/hitch detector** — the genuinely new part.
2. **Reliable engine-timer capture** — sample the engine timers every frame and
   **log windowed aggregates** (mean / min / max / p99), so `aiThink` &c. become
   a trustworthy logged number instead of an eyeball read.
3. **xrRazom phase lines on the overlay** (optional) — small; surfaces our
   per-tick cost (broadcast / crow / dispatch / player-sync) next to `aiThink`.

Everything else — frame total, FPS, render split, **think cost** — is reused
(read from `Device.Statistic`), not rebuilt.

## Immediate action (zero build)

Before any code: in a co-op session, `rs_stats 1` and read **`aiThink` (ms +
count)**, `updateClient`, `sheduler`, `EngineTOTAL`, FPS. Then the same spot
**solo** (or host-with-peer vs host-alone). The `aiThink` delta is the co-op
think cost — the number every crow/think discussion has been guessing at. That
alone may settle whether the think bubble is worth a knob, before we build
anything.

## Piece 1 — stutter detector

Self-contained module `net/xrr_perf_probe.{h,cpp}` (one `xrRazom.vcxproj` entry),
main-thread, its own timing (not `CStatTimer` — that's dead when `rs_stats` is
off, and we want stutter detection always available).

**Frame source — the engine's, not a bespoke timer.** Key the frame boundary on
`Device.dwFrame` (+1 per `FrameMove`, `device.cpp:684`); the frame's wall time is
`Device.dwTimeDelta` (raw ms, `device.cpp:720`, same QPC clock). **Not**
`fTimeDelta` (smoothed `0.1·old+0.9·new`, `device.cpp:709` — hides spikes by
design). This is robust to the fact that `update()` is *skipped* on paused /
`fTimeDelta≈0` frames (`xr_object_list.cpp:200`) while `dwFrame` still advances —
a "time between my calls" timer would log a fake stutter on every unpause;
reading the engine's own per-frame delta does not.

`xrr_probe_frame()`, called first thing in `XrrNetManager::update()` (its one
call site: `CActor::UpdateCL → xrr_tick → update`):

1. if `Device.dwFrame == m_last_frame` → return (same frame).
2. `dt = Device.dwTimeDelta`; push into a ring (`N=256`); recompute rolling
   **median** (not mean — mean is dragged up by prior hitches).
3. **stutter check** — `dt > max(g_xrr_perf_stutter_ms /*33*/, k·median /*k≈2.5*/)`,
   OR a frame-to-frame jump `dt - prev_dt > J`. Suppress when `Device.Paused()`,
   under the `rsConstantFPS` sentinel, or when `dwFrame - m_last_frame > 1` (a
   menu/load gap — and the first live frame after it). Rate-limit ~1 log/250 ms.
4. on a stutter, log immediately with context (below); `m_last_frame = dwFrame`.
5. periodic window report (min / median / p99 / max / 1%-low + stutter count),
   ~every 10 s.

**Stutter context** — since we can't cheaply read the engine's per-phase timers
when `rs_stats` is off, the always-available context is: `dt`, the frame's
inbound RPC (count + top types, from a per-frame tap in `dispatch_pending`), and
deferred count. That already distinguishes the cases we care about (e.g. the
join `INV_ITEM_OP` flood shows as `disp` heavy). If `rs_stats` happens to be on,
also snapshot `Device.Statistic->aiThink/EngineTOTAL/RenderTOTAL.result` into the
line — free when available.

```
[xrr-stutter] dt=41ms (median 16, p99 24) jump=+25 | rpc-in=180(INV_ITEM_OP:120 PL_ITEM_PU:40) deferred=12 [aiThink=1.8 render=31 if rs_stats]
```

## Piece 2 — reliable engine-timer capture (the "manual reads are noisy" fix)

Manual overlay reads are unreliable (smoothed values, human sampling). Instead,
when `rs_stats` is on the probe **samples `Device.Statistic` every frame** and
logs windowed aggregates — a number you can trust and diff across runs. Sample
per frame in `xrr_probe_frame()`:

- `AI_Think.result` (ms) + `AI_Think.count` (NPCs thought), `EngineTOTAL.result`,
  `UpdateClient.result`, `Sheduler.result`, `RenderTOTAL.result`, `fFPS`.
- accumulate min / mean / max / p99 over the window; emit at the ~10 s report.

**Implementation caveat to nail:** the engine timers only advance while the
overlay is drawn (`g_bEnableStatGather`, and `Show()` runs `FrameEnd/FrameStart`);
`.result` is the *smoothed* value, `.accum` the raw per-frame ticks (zeroed by
`FrameStart` each `Show()`). Verify which to sample for a clean per-frame series
(likely `.result` sampled once per `dwFrame`, accepting the engine's smoothing) —
and gate the whole capture on `psDeviceFlags.test(rsStatistic)` so it reads zeros
when the overlay is off (log "rs_stats off — engine timers unavailable" rather
than logging zeros as data).

```
[xrr-frame] win=600f dt: min=14 median=16 p99=24 max=41 1%low=48fps stutters=3 | rs_stats: aiThink=1.8/3.1ms(n~82) engineTOTAL=15.2 updateCL=2.1 render=11.4  [or: rs_stats off]
```

The headline this finally delivers: **co-op-vs-solo `aiThink` delta**, logged and
averaged over a window, instead of two noisy screenshots.

## Piece 3 — xrRazom phases on the overlay (optional, small)

The engine exposes the intended extension point: `pureStats` /
`CStats::seqStats` (`Stats.h:111`), processed every overlay frame
(`Stats.cpp:370`). Derive an xrRazom `OnStats()` registrant, register once via
`Device.Statistic->seqStats.Add(this)`, and `OutNext(...)` our lines — **zero
engine-file edits**. It appends, next to `aiThink`, the xrRazom per-tick cost we
already zone-time (broadcast / crow / dispatch / drains / player-sync). Time
those with our own `CTimerBase` zones (always accumulating, independent of
`g_bEnableStatGather`); display via `OnStats()` when the overlay is up.

This is a nice-to-have: the steady polls already measured *cheap* (`scan_us`
~26 µs, dispatch 0-deferred, equip 4 Hz), so xrRazom phase attribution is
lower-value than the stutter detector. Build it only if a stutter or the
`aiThink` reading points at an xrRazom phase.

Zone spans (if built), over `xrr_net_manager.cpp:562-822` — must include the
pre-gate receive and peer-side ticks or they leak into "unattributed":
`pull_inbound_messages` (:634) + `dispatch_pending` (:706) → DISPATCH; drains
(:707-717) → DRAINS; polls (:721-738) → POLLS; crow (:751-752) → CROW; broadcasts
(:767-771) → BROADCAST; host `player_sync_tick`/shot-flushes (:780,798,809) +
peer `on_peer_tick`/`inventory_tick` (:783,813-814) → PLAYER_SYNC.

## Cvars

| Cvar | Range | Default | Effect |
|---|---|---|---|
| `xrr_perf_probe` | 0/1 | 0 | frame ring + stutter detection + `[xrr-frame]`/`[xrr-stutter]` |
| `xrr_perf_stutter_ms` | 0–1000 | 33 | absolute stutter threshold (0 = relative-only) |

`rs_stats` (engine) stays the switch for frame/think/render/phase display; our
`pureStats` lines ride on it. `xrr_rpc_stats` stays the volume dump.

## Overhead

- `xrr_perf_probe 0`: `xrr_probe_frame()` reads `dwFrame`, compares, returns.
  Free.
- On: 1 ring push + a median (partial-sort) once per report, not per frame; the
  per-frame inbound tap is a count. Negligible.
- Piece-2 zones (only when built): ~6 `CTimerBase` scopes/frame (~0.3 µs).

## Implementation stages

1. **Stutter detector + engine-timer capture (Pieces 1 & 2).**
   `xrr_perf_probe.{h,cpp}`, `xrr_probe_frame()` at top of `update()`,
   `dwFrame/dwTimeDelta` ring + stutter, and (when `rs_stats` on) `Device.Statistic`
   sampling → `[xrr-frame]`/`[xrr-stutter]`, cvars. The whole point of this plan.
2. **Inbound-RPC context** in the stutter line (per-frame tap in
   `dispatch_pending`).
3. *(optional)* **Piece 3** — `pureStats` registrant + xrRazom zones on the
   overlay.

## Validation

- Piece 1: induce a hitch (open a huge trader — the known `INV_ITEM_OP` flood) →
  `[xrr-stutter]` fires with `rpc-in` heavy; steady play → `[xrr-frame]` median
  tracks the HUD/rs_stats FPS.
- Reuse check: `rs_stats 1` in a heavy fight → `aiThink` rises with NPC count;
  co-op vs solo `aiThink` delta is the peer-bubble think cost.
- Overhead: `xrr_perf_probe 1` vs `0` in one spot — median within noise.

## Risks / notes

- **`CStatTimer` is dead when `rs_stats` is off** (`g_bEnableStatGather`) — so our
  stutter detector must use its own timer/frame source (it does: `dwTimeDelta`).
  Only the Piece-2 overlay lines depend on `rs_stats` being on.
- **`aiThink`/engine timers only update while the overlay is drawn** — fine for
  interactive reads, not for background logging. If we want think ms *logged*
  without the overlay, that's a separate (larger) hook; not in scope — the
  overlay read is enough for now.
- **Non-engine attribution is a black box** — reuse `EngineTOTAL` vs render vs
  `aiThink` from `rs_stats`; we don't re-derive it.
- **Sandboxie contention** — same-machine peer stutters may be second-instance
  contention, not co-op logic; trust cross-run deltas / a real remote peer.

## Design review (2026-07)

Both revisions are source-verified: (1) `dwFrame`/`dwTimeDelta` are the correct
frame signals and `update()` is skipped on paused frames (so a bespoke
inter-call timer is wrong); (2) `CStats` already provides frame/FPS/render/**live
`aiThink`** via `rs_stats`, gated by `g_bEnableStatGather`, with `pureStats` as
the zero-edit extension hook, and has **no** stutter/history — which is the only
thing worth building.
