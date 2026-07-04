#pragma once
#include "xrCore/xrCore.h"
#include <unordered_map>
#include <unordered_set>

struct XrrReader;
class  XrrNetManager;

// ── Corpse pose sync (host-authoritative, awake-only streaming) ──────────────
//
// A dead NPC's ragdoll is a multi-element skeleton shell.  Vanilla plays the
// death ragdoll and settle *locally* on each machine, so host and peer corpses
// drift apart in resting pose/position and never react to each other's pushes,
// shots or grenades.  This module makes the HOST the single authority: it
// streams the corpse's per-element pose (the vanilla SaveNetState/RestoreNetState
// bone-state model) to peers while the ragdoll is *awake* (ODE body enabled),
// and stops once it settles — so a corpse that isn't being disturbed costs zero
// bandwidth.  Peers replay the stream onto a Disabled (kinematic) mirror shell.
//
// Reaction cases resolve on the host and echo back through this stream:
//   • host player push / shot / grenade → host ragdoll wakes → streamed.
//   • peer grenade (explodes host-side) / peer proxy body shove → same.
//   • peer bullet → PEER_NPC_HIT corpse branch shoves the host ragdoll → same.
// The peer never simulates corpse physics itself; it is pure playback, so
// peer-local reactions render after ~RTT + stream latency (the same cost the
// host-authoritative physics-prop channel already pays).  "Close enough".
//
// Rejected: routing corpses through PHYS_STATE_BULK (that channel's
// is_physics_prop excludes CEntity and assumes a single PHGetSyncItem(0)).

struct CorpseEntry
{
    u32         uid{ 0 };              // never-recycled identity (wire key)
    bool        awake_prev{ false };   // ragdoll was enabled last poll
    bool        settled_sent{ false }; // final settled frame already emitted
    u32         last_emit_ms{ 0 };
    Fvector     last_root_pos{ 0.f, 0.f, 0.f };
    Fquaternion last_root_quat{ 0.f, 0.f, 0.f, 1.f };
};

class XrrCorpseBroadcast
{
public:
    XrrCorpseBroadcast() = default;

    // Host: record a freshly-dead NPC so its fall streams immediately.  Tolerant
    // of the ragdoll shell not being active yet — on_host_tick re-validates.
    void register_corpse(u16 host_id);
    void on_object_removed(u16 host_id);   // corpse released / recycled

    void on_host_tick(u32 dt_ms, XrrNetManager* mgr);

    // Host: is this id a corpse we're streaming? The proxy contact callback uses it
    // to wake a settled corpse ragdoll on proxy contact — the proxy's custom contact
    // callback replaced the engine's default object-contact wake, so a sleeping
    // corpse it now collides with wouldn't otherwise integrate the push.
    bool is_tracked(u16 host_id) const { return m_corpses.count(host_id) != 0; }

    // Peer: sync-uid of the corpse this peer is currently drag-relaying (0 = none).
    // Tracks the grab so the next use-press relays a release (the peer has no local
    // PHCapture to toggle — the drag is pure host authority + CORPSE_POSE playback).
    void set_peer_drag(u32 uid) { m_peer_drag_uid = uid; }
    void clear_peer_drag()      { m_peer_drag_uid = 0; }
    u32  peer_drag_uid() const  { return m_peer_drag_uid; }

    void reset();

private:
    // host-id → tracked corpse.  host_id re-resolves each tick via net_Find;
    // dropped when the entity is gone, alive again, or has no active shell.
    std::unordered_map<u16, CorpseEntry> m_corpses;
    u32 m_emit_accum{ 0 };
    u32 m_scan_cursor{ 0 };     // amortized corpse-discovery cursor over Level().Objects
    u32 m_peer_drag_uid{ 0 };   // peer-side: corpse currently being drag-relayed
    u32 m_first_tick_ms{ 0 };   // first on_host_tick after reset — scan-soak baseline
                                // (plan 3: MISSED lines only after the 60 s backfill window)
    // Corpses dropped by the distance cull: their scan re-add on approach is
    // by-design, not a death-hook gap — excluded from the MISSED soak log.
    std::unordered_set<u16> m_culled;

    void scan_for_corpses(XrrNetManager* mgr);
};

// ── Runtime handlers (called from dispatch) ─────────────────────────────────
void xrr_handle_corpse_pose(XrrReader& rd);
void xrr_handle_corpse_drag(XrrReader& rd);

// ── Reset (level transition / session end) ──────────────────────────────────
void xrr_corpse_sync_reset();
