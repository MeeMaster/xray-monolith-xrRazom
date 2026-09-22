#pragma once
#include "../core/xrr_buf.h"

struct lua_State;
class  XrrNetManager;

// Host-side: periodic position broadcast for wild artifacts (2 Hz).
// Peer-side: receive handler applies correction.
void xrr_artifact_pos_host_tick(u32 dt_ms, XrrNetManager* mgr);
void xrr_handle_artifact_pos(XrrReader& rd);

// Lifecycle registry hooks — called from CArtefact::net_Spawn / net_Destroy.
// Keeps a host-side set of live artifact IDs so xrr_artifact_pos_host_tick can
// iterate just artifacts instead of the full Level().Objects list every tick.
// Both hooks are no-ops outside a session; safe to call on peer (the registry
// is host-only consumed but lookup cost is trivial).
void xrr_artifact_register(u16 local_id);
void xrr_artifact_unregister(u16 local_id);

// Reveal sync: called when a local detector reveals an artifact.
// Broadcasts ARTIFACT_REVEAL so other player sees the effect.
void xrr_on_artifact_revealed(u16 local_id);
void xrr_handle_artifact_reveal(XrrReader& rd);
void xrr_reveal_keepalive(u16 local_id);

// Detector beep sync: called when the local detector plays a beep.
// Broadcasts DETECTOR_BEEP so nearby player hears a 3D sound.
void xrr_on_detector_beep();
void xrr_handle_detector_beep(XrrReader& rd);

// Session lifecycle.
void xrr_artifact_sync_clear();

// Query: is this artifact ID currently being remotely revealed?
// Used to suppress echo re-broadcast.
bool xrr_is_remote_reveal(u16 local_id);

// ── JOIN_ARTIFACT_PATHS ──────────────────────────────────────────────────────
// One wild artifact's FollowByPath assignment. Two senders speak it and differ
// only in framing: the live re-push (xrr_alife_send_artifact_paths) puts every
// entry in one message, the join bulk chunks them.
//
// path is BORROWED — the Lua stack when sending, the message buffer when
// receiving — and neither outlives its handler.
struct XrrArtifactPathWire
{
    u32        host_id { 0 };
    XrrStrView path    { "", 0 };
    u16        waypoint{ 0 };
    float      force_xz{ 0.f };
    float      force_y { 0.f };

    void write(XrrWriter& w) const
    {
        w.w_u32(host_id);
        w.w_str(path);
        w.w_u16(waypoint);
        w.w_f32(force_xz);
        w.w_f32(force_y);
    }

    bool read(XrrReader& rd)
    {
        host_id  = rd.r_u32();
        path     = rd.r_str();
        waypoint = rd.r_u16();
        force_xz = rd.r_f32();
        force_y  = rd.r_f32();
        return rd.good();
    }
};

// Pull the next entry off the collector table at the top of L's stack — the
// flat table xrr_collect_artifact_paths returns, a count then five values per
// artifact — and write it. idx walks the table. Pull and write are one call
// because the path is borrowed from the stack: its pointer dies with the pop.
void xrr_write_artifact_path_entry(lua_State* L, int& idx, XrrWriter& w);
