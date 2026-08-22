# Implementation prompt — xrRazom perf probe (Plan 7)

Self-contained brief to implement the perf tooling. Full design + rationale:
[`70_perf_probe.md`](70_perf_probe.md). Read it, then this. Do not re-research —
the engine facts below are source-verified (2026-07).

---

## TASK

Add a runtime-toggled perf diagnostic to the xrRazom co-op layer that (1) detects
frame-time **stutters** and (2) **reliably logs** the engine's frame/think timers
(manual overlay reads proved too noisy). Do **not** rebuild what the engine's
`rs_stats` already provides — reuse it. Cvar-gated, main-thread, near-zero cost
when off, no wire changes.

## CONSTRAINTS (hard)

- **Vanilla untouched:** all new work behind `xrr_perf_probe` cvar; single-player
  / no-session paths must be byte-identical. Follow the `xrr_engine_bridge.h`
  injection pattern for any engine-file touch.
- **Main-thread only.** `XrrNetManager::update()` and RPC dispatch are main-thread
  (verified); no locks needed, but do not touch probe state from the GNS poll
  thread.
- **No new engine profiler.** Reuse `Device.Statistic` (`rs_stats`) for
  frame/FPS/render/**aiThink**. Build only the stutter detector + the capture +
  the optional overlay hook.
- User triggers builds; you cannot build. Verify by reading + (if unsure) an
  independent review pass. State clearly it's unbuilt.
- Commit only when told.

## ENGINE FACTS (verified — do not re-derive)

- **Frame boundary/time:** `Device.dwFrame` (+1 per `FrameMove`, `device.cpp:684`)
  = the boundary; `Device.dwTimeDelta` (raw per-frame ms, `device.cpp:720`, QPC
  clock) = the frame time. **Do NOT use** `Device.fTimeDelta` (smoothed
  `0.1·old+0.9·new`, `device.cpp:709` — hides spikes). **Do NOT** measure "time
  between my calls" — `XrrNetManager::update()` is *skipped entirely* on paused /
  `fTimeDelta≈0` frames (`xr_object_list.cpp:200`) while `dwFrame` still advances.
- **`update()` call site (single):** `CActor::UpdateCL` (`Actor.cpp:1131`) →
  `xrr_tick` (`xrr_mirror_registry.cpp:474`) → `mgr->update(L)`. So the probe's
  per-frame hook goes first thing in `XrrNetManager::update()`
  (`xrr_net_manager.cpp:562`).
- **`rs_stats` / `CStats`:** console cvar `rs_stats` (`xr_ioc_cmd.cpp:1009`,
  bit `rsStatistic = 1<<5` in `psDeviceFlags`) or ImGui File→Stats. `CStats`
  (`Stats.h`, `Device.Statistic`) has **live** `AI_Think` (`.result` ms +
  `.count` NPCs, fed `ai_stalker.cpp:1411` + `CustomMonster.cpp:400`),
  `EngineTOTAL`, `UpdateClient`, `Sheduler`, `RenderTOTAL`, `fFPS`. `AI_Range` is
  DEAD (ignore).
- **GOTCHA:** `device.cpp:387` sets `g_bEnableStatGather = rsStatistic` each
  frame; `CStatTimer::Begin/End` no-op when false (`FTimer.h:206`) → **all engine
  timers read 0 unless `rs_stats` is on.** They also only advance while the
  overlay draws (`Show()` runs `FrameEnd/FrameStart`). `.result` = smoothed ms;
  `.accum` = raw per-frame ticks (zeroed by `FrameStart`). `.count` = `Begin()`
  calls this frame.
- **Overlay extension hook (zero engine edits):** `pureStats` /
  `CStats::seqStats` (`Stats.h:111`, processed `Stats.cpp:370`). Derive class,
  implement `OnStats()`, `Device.Statistic->seqStats.Add(this)`, draw with
  `Device.Statistic->Font()->OutNext(...)`.
- **Timer primitive:** `CTimerBase` (`FTimer.h`, QPC, `Start()`/`GetElapsed_sec()`)
  for our own always-on timing (NOT `CStatTimer` — dead when `rs_stats` off).

## WHAT TO BUILD

New module **`src/xrGame/xrRazom/net/xrr_perf_probe.{h,cpp}`** (add a `ClCompile`
entry to `src/xrGame/xrRazom/xrRazom.vcxproj` + a `ClInclude` for the header).
State: file-static or a small singleton, main-thread.

### Piece 1 — stutter detector + Piece 2 — engine-timer capture (one hook)

`void xrr_probe_frame();` — call **first thing** in `XrrNetManager::update()`.
Gate the whole body on `g_xrr_perf_probe`. Logic:

1. `if (Device.dwFrame == m_last_frame) return;` (same frame / defensive).
2. `u32 dt = Device.dwTimeDelta;` push into a `u32 ring[256]` (wrapping index).
   Track `prev_dt`.
3. **Stutter test:** `bool spike = dt > max(g_xrr_perf_stutter_ms, u32(2.5f*median))`
   `|| (dt > prev_dt && dt - prev_dt > JUMP_MS /*~15*/);` where `median` =
   median of the ring (compute lazily — a partial `nth_element` on a scratch copy,
   only when needed, not every frame). **Suppress** when `Device.Paused()`, when
   `Device.dwTimeDelta` is the `rsConstantFPS` sentinel (33 with that flag set),
   or when `Device.dwFrame - m_last_frame > 1` (menu/load gap) — and rate-limit
   stutter logs to ~1 / 250 ms (`Device.dwTimeGlobal`).
4. On a spike (not suppressed): emit `[xrr-stutter]` with `dt`, median, p99,
   jump, and the **per-frame inbound RPC** context (Piece-1b below) + deferred
   count. If `psDeviceFlags.test(rsStatistic)`: also `AI_Think.result`,
   `EngineTOTAL.result`, `RenderTOTAL.result`.
5. **Engine-timer capture (Piece 2):** if `rsStatistic` is set, sample
   `Device.Statistic->{AI_Think.result, AI_Think.count, EngineTOTAL.result,
   UpdateClient.result, Sheduler.result, RenderTOTAL.result, fFPS}` and fold into
   window min/mean/max/p99 accumulators. **Nail the sampling:** read once per
   `dwFrame`; prefer `.result` (accept engine smoothing) unless a quick check
   shows `.accum` gives a cleaner per-frame series given the `FrameStart/FrameEnd`
   cycle — document which you chose and why in a comment.
6. `m_last_frame = Device.dwFrame;` roll window; every ~10 s emit `[xrr-frame]`
   (dt min/median/p99/max/1%-low + stutter count; and if `rs_stats` was on this
   window, the engine-timer aggregates; else note "rs_stats off").

Output formats (match the design doc):
```
[xrr-stutter] dt=41ms (median 16, p99 24) jump=+25 | rpc-in=180(INV_ITEM_OP:120 PL_ITEM_PU:40) deferred=12 [aiThink=1.8 render=31]
[xrr-frame]   win=600f dt: min=14 median=16 p99=24 max=41 1%low=48fps stutters=3 | rs_stats: aiThink=1.8/3.1ms(n~82) engineTOTAL=15.2 updateCL=2.1 render=11.4
```

### Piece 1b — per-frame inbound RPC tap

In `XrrRpcDispatcher::dispatch_pending` (`xrr_net_rpc.cpp`), after the inbound
`msgs` vector is built, when `g_xrr_perf_probe` is on record this frame's inbound
count + a tiny top-types tally (reuse the existing `xrr_msg_type_name` for the
label; count per `msgs[i].data[0]`). Expose it to the probe (a small
`xrr_probe_note_inbound(count, by_type)` or have the probe read a shared per-frame
buffer). Reset per frame. This is what makes the stutter line say "join
INV_ITEM_OP flood," the case we already found.

### Piece 3 — xrRazom phases on the overlay (OPTIONAL — do last, or skip)

Only if a stutter/aiThink points at an xrRazom phase. A `pureStats` registrant
whose `OnStats()` prints xrRazom per-tick zone times next to `aiThink`. Zones =
`CTimerBase` RAII scopes (always-on, own timing) around the `update()` phases:
`pull_inbound_messages`(:634)+`dispatch_pending`(:706)=DISPATCH; drains(:707-717);
polls(:721-738); crow(:751-752); broadcasts(:767-771); host player_sync/flushes
(:780,798,809)+peer on_peer_tick/inventory_tick(:783,813-814)=PLAYER_SYNC.
Register once (e.g. on first host tick) via `Device.Statistic->seqStats.Add`.

## CVARS (follow the `xrr_rpc_stats` pattern exactly)

- Define `int g_xrr_perf_probe = 0;` and `int g_xrr_perf_stutter_ms = 33;` in
  `xrr_perf_probe.cpp`.
- `extern` both in `xrr_engine_bridge.h` (near `g_xrr_rpc_stats`).
- Register in `console_commands.cpp` next to `xrr_rpc_stats`:
  `CMD4(CCC_Integer, "xrr_perf_probe", &g_xrr_perf_probe, 0, 1);`
  `CMD4(CCC_Integer, "xrr_perf_stutter_ms", &g_xrr_perf_stutter_ms, 0, 1000);`

## VERIFICATION (before declaring done)

- Grep: no probe symbol leaks; format strings balance (%u/%f count == args); cvar
  wired (def + extern + CMD4).
- Logic: stutter suppressed on pause/unpause/menu-gap; `dt` from `dwTimeDelta`
  not `fTimeDelta`; engine-timer capture gated on `rsStatistic`; probe-off path is
  a `dwFrame` compare + return.
- Spawn an independent reviewer on the diff (compile-sanity + the pause/unpause
  suppression + the `.result`/`.accum` choice). You cannot build — say so.

## DELIVERABLE ORDER

Stage 1 (Pieces 1 + 1b + 2) is the whole value — ship that first. Stage 2 (Piece
3 overlay) only if warranted. Then hand back for the user to build + run
`xrr_perf_probe 1` (and `rs_stats 1` for the engine-timer half) in a co-op session.
