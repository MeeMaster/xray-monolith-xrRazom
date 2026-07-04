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
