#pragma once

// xrRazom perf probe (docs/plans/perf/70). Runtime-toggled by the console cvar
// "xrr_perf_probe" (0 = off, the default). Main-thread only — never touched from
// the GNS poll thread. It does NOT rebuild the engine's rs_stats profiler; it
// adds only the two things the engine lacks: frame-time stutter detection, and a
// reliable *logged* capture of the engine's own frame/think/render timers (manual
// overlay reads proved too noisy).
//
// The cvars g_xrr_perf_probe / g_xrr_perf_stutter_ms are DEFINED in
// xrr_perf_probe.cpp and declared extern in xrr_engine_bridge.h (next to
// g_xrr_rpc_stats) so console_commands.cpp can register them.

// Per-frame hook. Call FIRST THING in XrrNetManager::update() (its single call
// site: CActor::UpdateCL -> xrr_tick -> update). The whole body is gated on
// g_xrr_perf_probe; when off it is a single cvar compare + return, so the
// single-player / no-session path stays byte-identical.
//
// Frame boundary is keyed on Device.dwFrame and the frame time is
// Device.dwTimeDelta (raw QPC ms) — NOT fTimeDelta (smoothed, hides spikes) and
// NOT a "time between my calls" timer (update() is skipped on paused frames while
// dwFrame keeps advancing, which would fake a stutter on every unpause).
void xrr_probe_frame();

// Inbound-RPC context tap. Called from XrrRpcDispatcher::dispatch_pending once
// per frame, only when g_xrr_perf_probe is on:
//   total     — inbound messages this frame
//   top_desc  — pre-formatted "TYPE:count TYPE:count" of the busiest types
//               (formatted in xrr_net_rpc.cpp where xrr_msg_type_name lives)
//   deferred  — messages the 4 ms dispatch budget pushed to next frame
// The probe stores the most recent record and attaches it to the next
// [xrr-stutter] line. dt lags one frame (it measures the frame that just ended),
// so the previous frame's inbound is the correct attribution for the stutter just
// detected — which is why this is a plain overwrite, not a queue.
void xrr_probe_note_inbound(u32 total, const char* top_desc, u32 deferred);

// ── Piece 3: xrRazom per-tick phase zones ────────────────────────────────────
// Bracket an update() phase with begin(zone) ... end(zone). Their accumulated ms
// per frame are folded into a window and surfaced in the [xrr-frame] line as
// mean/max ms per zone — the log equivalent of the rs_stats overlay, no UI. Own
// QPC timing (always-on, independent of rs_stats); both are a cvar compare + a
// QPC read when on, and a single cvar compare when off. A zone may be bracketed
// more than once per tick (its ms accumulate). SAFE with begin/end rather than
// RAII here because update() has no early return between any phase's begin and
// end (the only early returns are before the first zone).
enum XrrProbeZoneId
{
    XPZ_DISPATCH = 0,   // pull_inbound + dispatch_pending (inbound RPC → handlers)
    XPZ_DRAINS,         // mirror spawn/setup/weapon/slot/torch/grenade/npc-inv drains
    XPZ_POLLS,          // equip/quickslot/progress polls + world/container/trade ticks
    XPZ_CROW,           // peer-view refresh + crow-set rebuild
    XPZ_BROADCAST,      // host ai/phys/corpse/artifact/heli on_host_tick
    XPZ_PLAYER_SYNC,    // player-state tick + shot flushes + peer phys/inventory ticks
    XPZ_SQUAD,          // XrrSquadSync::update — full a-life registry walk every 2 s (plan 81 W7 gate)
    XPZ_COUNT
};

void xrr_probe_zone_begin(int zone);
void xrr_probe_zone_end(int zone);
