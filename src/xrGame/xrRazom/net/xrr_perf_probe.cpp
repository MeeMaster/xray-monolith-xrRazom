#include "stdafx.h"
#include "pch_script.h"
#include "xrr_perf_probe.h"
#include "../core/xrr_engine_bridge.h"   // g_xrr_perf_probe / g_xrr_perf_stutter_ms externs (definitions below)
#include "../../../xrEngine/device.h"    // Device: dwFrame / dwTimeDelta / dwTimeGlobal / Statistic / Paused(); CStats; CStatTimer
#include "../../../xrEngine/defines.h"   // psDeviceFlags, rsStatistic, rsConstantFPS

// ── Console cvars ─────────────────────────────────────────────────────────────
// Declared extern in xrr_engine_bridge.h, registered in console_commands.cpp
// (next to xrr_rpc_stats). Default 0 → the probe is a single cvar compare per
// frame and the SP / no-session path is byte-identical.
//   xrr_perf_probe       0/1      master switch
//   xrr_perf_stutter_ms  0..1000  absolute stutter threshold in ms (0 = relative-only)
int g_xrr_perf_probe      = 0;
int g_xrr_perf_stutter_ms = 33;

namespace
{
// Tunables.
constexpr u32   HIST_N         = 512;    // 1 ms buckets 0..511; LOAD_FRAME_MS < HIST_N so no clamping
constexpr u32   LOAD_FRAME_MS  = 500;    // dt above this = level load / streaming stall, NOT a gameplay
                                         //   stutter: logged distinctly, kept OUT of the window stats
constexpr u32   SETTLE_FRAMES  = 120;    // after a discontinuity, frames to skip engine-timer sampling
                                         //   (let CStatTimer.result decay past the load spike first)
constexpr u32   JUMP_MS        = 15;     // frame-to-frame rise that counts as a hitch
constexpr u32   STUTTER_GAP_MS = 250;    // min wall-clock between [xrr-stutter] log lines
constexpr u32   WINDOW_MS      = 10000;  // [xrr-frame] report cadence
constexpr u32   BASE_MIN_N     = 30;     // samples before the relative baseline is trusted
constexpr u32   BASE_RECALC_F  = 30;     // frames between baseline-median recomputes
constexpr float REL_MULT       = 2.5f;   // dt > REL_MULT * rolling-median → stutter

// Windowed accumulator for one engine timer (Piece 2). The engine exposes only
// the smoothed .result (a jump-up / EWMA-decay value), so min/mean/max is the
// meaningful summary — a true p99 of an already-smoothed series ≈ its max, not
// worth 7 histograms.
struct Acc
{
    double sum = 0.0;
    float  mn  = 0.f;
    float  mx  = 0.f;
    u32    n   = 0;
    void add(float v)
    {
        if (n == 0) { mn = mx = v; }
        else { if (v < mn) mn = v; if (v > mx) mx = v; }
        sum += v;
        ++n;
    }
    float mean() const { return n ? float(sum / n) : 0.f; }
};

struct ProbeState
{
    u32 last_frame          = 0;   // Device.dwFrame at the previous probe tick
    u32 prev_dt             = 0;   // previous frame's dt (for the jump test)
    u32 base_median         = 0;   // cached rolling median (ms); sticky across window resets
    u32 frames_since_recalc = 0;
    u32 settle_frames       = 0;   // >0 = skip engine-timer sampling (envelope settling after a discontinuity)

    // Window histogram + scalars (reset each report). Serves the [xrr-frame] line.
    u32  hist[HIST_N] = {0};
    u32  win_count    = 0;
    u64  win_sum      = 0;
    u32  win_min      = 0;
    u32  win_max      = 0;
    u32  win_stutters = 0;
    u32  win_start_ms = 0;
    bool win_started  = false;

    // Piece 2: engine-timer window accumulators + count of frames rs_stats was on.
    u32 rsstat_frames = 0;
    Acc ai_ms, ai_cnt, eng, ucl, shed, rend;

    // Stutter-log rate limiter.
    u32 last_stutter_log_ms = 0;

    // Piece 1b: most recent frame's inbound context (from the dispatch tap).
    u32  inb_total    = 0;
    u32  inb_deferred = 0;
    char inb_desc[96] = {0};
};

ProbeState g_probe;

// Percentile (ms) from the 1 ms-bucket histogram. Returns the bucket whose
// cumulative count first exceeds pct*total; buckets are ms, so the return is ms.
// Frames >= HIST_N ms clamp into the top bucket (catastrophic hitches read as
// "255" — good enough; they still count as a stutter).
u32 hist_percentile(const u32* h, u32 total, float pct)
{
    if (total == 0) return 0;
    const u32 target = u32(pct * float(total));
    u32 cum = 0;
    for (u32 b = 0; b < HIST_N; ++b)
    {
        cum += h[b];
        if (cum > target) return b;
    }
    return HIST_N - 1;
}

void window_reset(u32 now_ms)
{
    ProbeState& s = g_probe;
    memset(s.hist, 0, sizeof(s.hist));
    s.win_count = 0;
    s.win_sum = 0;
    s.win_min = 0;
    s.win_max = 0;
    s.win_stutters = 0;
    s.win_start_ms = now_ms;
    s.rsstat_frames = 0;
    s.ai_ms = s.ai_cnt = s.eng = s.ucl = s.shed = s.rend = Acc{};
    // base_median is intentionally NOT reset — it stays warm across window
    // boundaries so the stutter test keeps a sane threshold right after a report.
}

void emit_window_report()
{
    ProbeState& s = g_probe;
    const u32   med  = hist_percentile(s.hist, s.win_count, 0.50f);
    const u32   p99  = hist_percentile(s.hist, s.win_count, 0.99f);
    const float mean = s.win_count ? float(double(s.win_sum) / s.win_count) : 0.f;
    // 1%-low fps ≈ 1000 / (99th-percentile frame time). One number the eye can read.
    const float low1 = p99 ? (1000.f / float(p99)) : 0.f;

    // aiThink is avg/peak — avg is the co-op-vs-solo think-cost metric. The engine
    // phase timers are min/max ("typical/peak"): CStatTimer.result is a max-hold /
    // slow-decay envelope, so its MEAN is inflated by the decay tail after a spike;
    // min (the envelope trough during a calm stretch) ≈ the true steady cost, max ≈
    // the worst frame. Sampling is settle-gated so a load spike can't leak in. The
    // rs_stats(Nf) count = frames actually sampled (< win_count after a settle).
    if (s.rsstat_frames > 0)
        Msg("[xrr-frame] win=%uf dt: min=%u mean=%.1f median=%u p99=%u max=%u 1%%low=%.0ffps stutters=%u | "
            "rs_stats(%uf): aiThink=%.1f/%.1fms(n~%.0f) engineTOTAL=%.1f/%.1f updateCL=%.1f/%.1f "
            "sheduler=%.1f/%.1f render=%.1f/%.1f",
            s.win_count, s.win_min, mean, med, p99, s.win_max, low1, s.win_stutters,
            s.rsstat_frames,
            s.ai_ms.mean(), s.ai_ms.mx, s.ai_cnt.mean(),
            s.eng.mn, s.eng.mx, s.ucl.mn, s.ucl.mx, s.shed.mn, s.shed.mx, s.rend.mn, s.rend.mx);
    else
        Msg("[xrr-frame] win=%uf dt: min=%u mean=%.1f median=%u p99=%u max=%u 1%%low=%.0ffps stutters=%u | rs_stats off",
            s.win_count, s.win_min, mean, med, p99, s.win_max, low1, s.win_stutters);
}
} // namespace

void xrr_probe_note_inbound(u32 total, const char* top_desc, u32 deferred)
{
    ProbeState& s = g_probe;
    s.inb_total    = total;
    s.inb_deferred = deferred;
    xr_sprintf(s.inb_desc, "%s", top_desc ? top_desc : "");
}

void xrr_probe_frame()
{
    if (!g_xrr_perf_probe) return;               // off-path: one cvar compare + return

    ProbeState& s = g_probe;
    const u32 frame = Device.dwFrame;
    if (frame == s.last_frame) return;           // same frame / defensive

    const u32  dt       = Device.dwTimeDelta;    // raw per-frame ms (device.cpp:722), NOT fTimeDelta
    const u32  gap      = frame - s.last_frame;  // frames since our last tick
    const bool first    = (s.last_frame == 0);
    const bool paused   = Device.Paused();
    const bool constfps = psDeviceFlags.test(rsConstantFPS);   // dt forced to 33 — a sentinel, not a real frame
    // update() is skipped entirely on paused frames while dwFrame still advances,
    // so a gap > 1 marks a menu/load/pause resume — its dt is a huge fake spike.
    const bool gap_skip = first || (gap > 1);
    // A single frame slower than LOAD_FRAME_MS is a level load / streaming stall, not
    // a gameplay stutter — logged distinctly and kept out of the window percentiles.
    const bool load_frame = (dt > LOAD_FRAME_MS);

    s.last_frame = frame;

    if (paused || constfps)
    {
        s.prev_dt = dt;   // transient (ESC pause / constant-FPS sentinel) — suppress silently
        return;
    }

    if (gap_skip || load_frame)
    {
        // Real discontinuity (level load / menu / probe re-enable / catastrophic
        // stall — normal play never skips update() nor exceeds LOAD_FRAME_MS). Log
        // the stall if it was one big frame (so a 2 s hitch is still visible), then
        // drop the partial window and let the engine timers settle — but keep this
        // frame OUT of the histogram so it can't pin median/p99.
        if (load_frame && (Device.dwTimeGlobal - s.last_stutter_log_ms >= STUTTER_GAP_MS))
        {
            s.last_stutter_log_ms = Device.dwTimeGlobal;
            Msg("[xrr-stutter] dt=%ums LOAD/STALL (window reset) | rpc-in=%u(%s) deferred=%u",
                dt, s.inb_total, s.inb_desc, s.inb_deferred);
        }
        s.prev_dt = dt;   // seed prev_dt so the NEXT real frame's jump test can't false-fire off the gap
        window_reset(Device.dwTimeGlobal);
        s.win_started   = false;
        s.settle_frames = SETTLE_FRAMES;
        return;
    }

    // ── Piece 1: stutter detection ───────────────────────────────────────────
    if (!s.win_started) { s.win_start_ms = Device.dwTimeGlobal; s.win_started = true; }

    // Window histogram + scalars.
    s.hist[dt < HIST_N ? dt : HIST_N - 1]++;
    if (s.win_count == 0) { s.win_min = s.win_max = dt; }
    else { if (dt < s.win_min) s.win_min = dt; if (dt > s.win_max) s.win_max = dt; }
    ++s.win_count;
    s.win_sum += dt;

    // Refresh the sticky rolling-median baseline — not every frame (BASE_RECALC_F),
    // and only once the current window has enough samples to be representative.
    if (++s.frames_since_recalc >= BASE_RECALC_F && s.win_count >= BASE_MIN_N)
    {
        s.base_median = hist_percentile(s.hist, s.win_count, 0.50f);
        s.frames_since_recalc = 0;
    }

    const bool warm    = (s.base_median > 0);
    const u32  abs_thr = (g_xrr_perf_stutter_ms > 0) ? u32(g_xrr_perf_stutter_ms) : 0;
    const u32  rel_thr = warm ? u32(REL_MULT * float(s.base_median)) : 0;
    const u32  thr     = abs_thr > rel_thr ? abs_thr : rel_thr;

    const bool spike_abs  = (thr > 0) && (dt > thr);
    const bool spike_jump = warm && (dt > s.prev_dt) && ((dt - s.prev_dt) > JUMP_MS);
    const bool spike      = spike_abs || spike_jump;

    if (spike)
    {
        ++s.win_stutters;
        const u32 now = Device.dwTimeGlobal;
        if (now - s.last_stutter_log_ms >= STUTTER_GAP_MS)   // rate-limit the log, not the count
        {
            s.last_stutter_log_ms = now;
            const u32 med  = hist_percentile(s.hist, s.win_count, 0.50f);
            const u32 p99  = hist_percentile(s.hist, s.win_count, 0.99f);
            const int jump = int(dt) - int(s.prev_dt);

            // Engine per-phase timers are free context IF rs_stats happens to be on
            // (otherwise CStatTimer reads 0 — g_bEnableStatGather).
            if (psDeviceFlags.test(rsStatistic) && Device.Statistic)
            {
                const CStats& st = *Device.Statistic;
                Msg("[xrr-stutter] dt=%ums (median %u, p99 %u) jump=%+d | rpc-in=%u(%s) deferred=%u "
                    "[aiThink=%.1f render=%.1f]",
                    dt, med, p99, jump, s.inb_total, s.inb_desc, s.inb_deferred,
                    st.AI_Think.result, st.RenderTOTAL.result);
            }
            else
            {
                Msg("[xrr-stutter] dt=%ums (median %u, p99 %u) jump=%+d | rpc-in=%u(%s) deferred=%u",
                    dt, med, p99, jump, s.inb_total, s.inb_desc, s.inb_deferred);
            }
        }
    }

    // ── Piece 2: engine-timer capture (only while rs_stats is on) ─────────────
    // Gate on rsStatistic: with the overlay off, g_bEnableStatGather is false and
    // every CStatTimer reads 0 (device.cpp:387 / FTimer.h:206), so logging them
    // would log zeros as data. We sample .result — last frame's smoothed per-frame
    // ms, fully computed in CStats::Show->FrameEnd. At this UpdateCL hook .accum is
    // only *partially* accumulated for the current frame, so .result is the clean
    // per-frame series. AI_Think.count is likewise partial-for-this-frame here,
    // hence reported as "n~" (approximate population), not an exact count.
    //
    // Settle gate: for SETTLE_FRAMES after a discontinuity we skip sampling so the
    // max-hold .result envelope has decayed past the load spike (otherwise it leaks
    // a fake ~500 ms into the phase min/max). dt-based stutter detection above is
    // unaffected — it runs every frame from dwTimeDelta.
    if (s.settle_frames > 0)
    {
        --s.settle_frames;
    }
    else if (psDeviceFlags.test(rsStatistic) && Device.Statistic)
    {
        const CStats& st = *Device.Statistic;
        ++s.rsstat_frames;
        s.ai_ms.add(st.AI_Think.result);
        s.ai_cnt.add(float(st.AI_Think.count));
        s.eng.add(st.EngineTOTAL.result);
        s.ucl.add(st.UpdateClient.result);
        s.shed.add(st.Sheduler.result);
        s.rend.add(st.RenderTOTAL.result);
    }

    s.prev_dt = dt;

    // ── Windowed report (~every 10 s) ─────────────────────────────────────────
    const u32 now = Device.dwTimeGlobal;
    if (now - s.win_start_ms >= WINDOW_MS && s.win_count > 0)
    {
        emit_window_report();
        window_reset(now);
    }
}
