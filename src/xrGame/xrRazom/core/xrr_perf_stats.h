#pragma once

// ── Always-on perf counters (xrRazom) ───────────────────────────────────────
//
// Near-zero-cost workload counters, logged ~every 10 s from
// XrrNetManager::update while a session is active (xrr_stats_maybe_log).
// Counters measure workload VOLUME, not wall time, so they stay trustworthy
// under same-machine (Sandboxie) contention — see docs/plans/perf/10.
//
// Two kinds of field:
//   snapshot  — overwritten each producing tick (crow set size, bcast tick)
//   accum     — summed between log lines, reset by the log (scans, dispatch)

struct XrrPerfStats
{
    // snapshot: force-crowed NPCs this frame (crow set size, plan 2 Stage A)
    u32 crow_forced        = 0;
    // snapshot: crow-set members by winning verdict tier. crow_core + crow_dummy
    // stay under the plan (host-computed close bubble + player proxies).
    // Sum = crow_forced. An NPC is tagged by the tier of the first peer that
    // crowed it (break-on-first-hit), so with multiple peers the core/wedge
    // split is approximate; with one peer it is exact.
    u32 crow_core          = 0;
    u32 crow_wedge         = 0;
    u32 crow_scope         = 0;
    u32 crow_dummy         = 0;
    // snapshot: reference only — alive NPCs the HOST's own vanilla rules would
    // crow (camera < 30 m, or host-rendered & < 60 m; xr_object.cpp). Does NOT
    // affect the crow set; lets us read the co-op crow load against vanilla-solo.
    u32 crow_vanilla       = 0;
    // window-max of crow_forced / crow_wedge (accum: reset by the log). Catches a
    // brief turning spike that the 10 s snapshot fields would miss between samples.
    u32 crow_peak          = 0;
    u32 crow_wedge_peak    = 0;
    // accum: shedule_Scale calls where the peer bubble beat the host camera
    u32 sched_bubble_hits  = 0;

    // snapshot: last AI-broadcast tick (alive / eligible / emitted / A.5 scan µs)
    u32 bcast_npc          = 0;
    u32 bcast_eligible     = 0;
    u32 bcast_emitted      = 0;
    u32 bcast_scan_us      = 0;

    // accum: discovery scans (objects visited / entries added)
    u32 phys_scan_visited  = 0;
    u32 phys_scan_added    = 0;
    u32 corpse_scan_visited = 0;
    u32 corpse_scan_added  = 0;

    // accum: inbound RPC dispatch (messages handled / deferred by the 4 ms budget)
    u32 dispatch_msgs      = 0;
    u32 dispatch_deferred  = 0;

    // accum: PLAYER_EQUIPPED polls actually run (plan 5 throttle check)
    u32 equipped_polls     = 0;

    // PEER-side mirror lifecycle — everything above is host-only and reads 0 here.
    // snapshot: registered mirrors vs those holding a live CObject. They differ by
    // design: the peer's own a-life cycles mirrors by distance.
    u32 mirrors_tracked    = 0;
    u32 mirrors_live       = 0;
    // accum: mirrors switched offline / re-onlined in place
    u32 mir_off            = 0;
    u32 mir_reon           = 0;

    u32 next_log_ms        = 0;
};

inline XrrPerfStats& xrr_stats()
{
    static XrrPerfStats s;
    return s;
}

// Log + reset accumulators. Call once per tick with Device.dwTimeGlobal;
// self-throttles to one line per 10 s. Caller gates on session-active so the
// line never appears in plain single-player.
// NOTE: van= (crow_vanilla) is collected only while xrr_perf_probe is on
// (plan 81 W8 gated its per-NPC camera/visual reads) — it reads 0 otherwise.
inline void xrr_stats_maybe_log(u32 now_ms)
{
    XrrPerfStats& s = xrr_stats();
    if (now_ms < s.next_log_ms) return;
    const bool first = (s.next_log_ms == 0);
    s.next_log_ms = now_ms + 10000;
    if (first) return;  // skip the partial first window
    Msg("[xrr-stats] crow=%u(core=%u wedge=%u scope=%u dummy=%u) van=%u crowpk=%u/%u sched=%u "
        "bcast=%u/%u/%u scan_us=%u "
        "phys_scan=%u/%u corpse_scan=%u/%u disp=%u/%u eq_polls=%u "
        "mirrors=%u/%u mir_off=%u mir_reon=%u",
        s.crow_forced, s.crow_core, s.crow_wedge, s.crow_scope, s.crow_dummy,
        s.crow_vanilla, s.crow_peak, s.crow_wedge_peak, s.sched_bubble_hits,
        s.bcast_npc, s.bcast_eligible, s.bcast_emitted, s.bcast_scan_us,
        s.phys_scan_visited, s.phys_scan_added,
        s.corpse_scan_visited, s.corpse_scan_added,
        s.dispatch_msgs, s.dispatch_deferred, s.equipped_polls,
        s.mirrors_live, s.mirrors_tracked, s.mir_off, s.mir_reon);
    s.mir_off = s.mir_reon = 0;
    s.sched_bubble_hits = 0;
    s.crow_peak = s.crow_wedge_peak = 0;
    s.phys_scan_visited = s.phys_scan_added = 0;
    s.corpse_scan_visited = s.corpse_scan_added = 0;
    s.dispatch_msgs = s.dispatch_deferred = 0;
    s.equipped_polls = 0;
}
