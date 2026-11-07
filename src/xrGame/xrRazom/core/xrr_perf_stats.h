#pragma once

// Always-on workload counters, logged while a session is active. They count
// volume, not wall time, so they hold up under same-machine contention.

struct XrrPerfStats
{
    u32 crow_forced        = 0;
    // Crow set by verdict tier, sum = crow_forced. An NPC takes the tier of the
    // first peer that crowed it, so with several peers the split is approximate.
    u32 crow_core          = 0;
    u32 crow_wedge         = 0;
    u32 crow_scope         = 0;
    u32 crow_dummy         = 0;
    // Reference only: NPCs vanilla's own rules would crow on the host. Reads 0
    // unless xrr_perf_probe is on.
    u32 crow_vanilla       = 0;
    u32 crow_peak          = 0;
    u32 crow_wedge_peak    = 0;
    // shedule_Scale calls where the peer bubble beat the host camera
    u32 sched_bubble_hits  = 0;

    // Last AI-broadcast tick
    u32 bcast_npc          = 0;
    u32 bcast_eligible     = 0;
    u32 bcast_emitted      = 0;
    u32 bcast_scan_us      = 0;
    // Per 10 s window. extract_us times the send loop of each tick that had a due NPC.
    // late = (tick - last check) / skip, sampled per due (NPC, peer) pair with a
    // baseline on every sweep it stays due; 1.0 = on time. A skip that drops
    // (scope on, cone entry) reads late at once.
    u32   bcast_extract_us_sum   = 0;
    u32   bcast_extract_us_max   = 0;
    u32   bcast_extract_ticks    = 0;
    float bcast_late_sum         = 0.f;
    float bcast_late_max         = 0.f;
    u32   bcast_late_n           = 0;
    u32   bcast_bytes_max        = 0;   // largest bulk payload sent to one peer

    u32 phys_scan_visited  = 0;
    u32 phys_scan_added    = 0;
    u32 corpse_scan_visited = 0;
    u32 corpse_scan_added  = 0;

    // Inbound RPCs handled / deferred by the dispatch budget
    u32 dispatch_msgs      = 0;
    u32 dispatch_deferred  = 0;

    u32 equipped_polls     = 0;

    // Peer-side; everything above is host-only. Mirror objects online, and the
    // live ones among them.
    u32 mirrors_online     = 0;
    u32 mirrors_live       = 0;
    // Mirrors switched offline / onlined
    u32 mir_off            = 0;
    u32 mir_on             = 0;
    // The mirror timeline allowance now, and samples whose spacing fitted the buffer
    // but arrived after the render time had passed the mirror's newest one (per window).
    u32 mir_j_ms           = 0;
    u32 mir_underruns      = 0;

    u32 next_log_ms        = 0;
};

inline XrrPerfStats& xrr_stats()
{
    static XrrPerfStats s;
    return s;
}

inline void xrr_stats_maybe_log(u32 now_ms)
{
    XrrPerfStats& s = xrr_stats();
    if (now_ms < s.next_log_ms) return;
    const bool first = (s.next_log_ms == 0);
    s.next_log_ms = now_ms + 10000;
    if (first) return;  // skip the partial first window
    Msg("[xrr-stats] crow=%u(core=%u wedge=%u scope=%u dummy=%u) van=%u crowpk=%u/%u sched=%u "
        "bcast=%u/%u/%u scan_us=%u extract_us=%u/%u late=%.2f/%.2f bulk_max=%u "
        "phys_scan=%u/%u corpse_scan=%u/%u disp=%u/%u eq_polls=%u "
        "mirrors=%u/%u mir_off=%u mir_on=%u mir_j=%u underrun=%u",
        s.crow_forced, s.crow_core, s.crow_wedge, s.crow_scope, s.crow_dummy,
        s.crow_vanilla, s.crow_peak, s.crow_wedge_peak, s.sched_bubble_hits,
        s.bcast_npc, s.bcast_eligible, s.bcast_emitted, s.bcast_scan_us,
        s.bcast_extract_ticks ? s.bcast_extract_us_sum / s.bcast_extract_ticks : 0u,
        s.bcast_extract_us_max,
        s.bcast_late_n ? double(s.bcast_late_sum / float(s.bcast_late_n)) : 0.0,
        double(s.bcast_late_max), s.bcast_bytes_max,
        s.phys_scan_visited, s.phys_scan_added,
        s.corpse_scan_visited, s.corpse_scan_added,
        s.dispatch_msgs, s.dispatch_deferred, s.equipped_polls,
        s.mirrors_live, s.mirrors_online, s.mir_off, s.mir_on, s.mir_j_ms, s.mir_underruns);
    s.mir_off = s.mir_on = s.mir_underruns = 0;
    s.sched_bubble_hits = 0;
    s.crow_peak = s.crow_wedge_peak = 0;
    s.bcast_extract_us_sum = s.bcast_extract_us_max = s.bcast_extract_ticks = 0;
    s.bcast_late_sum = s.bcast_late_max = 0.f;
    s.bcast_late_n = s.bcast_bytes_max = 0;
    s.phys_scan_visited = s.phys_scan_added = 0;
    s.corpse_scan_visited = s.corpse_scan_added = 0;
    s.dispatch_msgs = s.dispatch_deferred = 0;
    s.equipped_polls = 0;
}
