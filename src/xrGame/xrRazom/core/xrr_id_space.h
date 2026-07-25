#pragma once

// xrRazom — shared ID space (Wave 0 / 0.5: telemetry only).
//
// The design (docs/plans/xrr_shared_id_space.md §3.3) needs two measurements
// before any allocation policy changes: the host's ID-space occupancy shape
// (Wave 0 — answered: mature hosts wrap the whole range, no free blocks), and
// the peer's session-time fresh-mint volume (Wave 0.5 — sizes the host-leased
// ID pool that replaced the disproven fixed partition).

namespace xrr
{
namespace idspace
{
    // Log the host's ID-space occupancy: live alife object count + highest live
    // ID, the generator's used-count / virgin-tail frontier, and the free-block
    // distribution (count, longest contiguous run, fill histogram). `tag`
    // identifies the call site in the log line.
    void log_high_water(const char* tag);

    // ── Wave 0.5: peer fresh-mint census ────────────────────────────────────
    // The lease design assumes the peer's session-time fresh mints are few and
    // funneled. Every fresh (0xffff) PerformIDgen on a peer during a live
    // session is counted here, attributed by section, via the
    // xrr_note_fresh_id_mint bridge call in the engine mint sites.

    // Reset counters; if any mints were recorded since the last reset, dump
    // them first (as a closed segment) so transitions don't lose data.
    void reset_mint_stats(const char* reason);

    // Log total mint count + per-section breakdown accumulated since the last
    // reset. No-op when nothing was counted.
    void dump_mint_stats(const char* tag);
}
}
