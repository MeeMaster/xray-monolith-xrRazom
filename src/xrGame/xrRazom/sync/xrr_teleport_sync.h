#pragma once
#include "xrCore/xrCore.h"   // Fvector, u16

struct XrrReader;
struct XrrWriter;
class  XrrNetManager;

// Intra-level teleport sync (PEER_TELEPORT_REQUEST / TELEPORT_ALL). The patched
// xr_effects.teleport_actor resolves its destination locally then routes the move
// through the host; the local actor is moved ONLY by xrr_teleport_apply_filtered,
// so every machine teleports as one authoritative, radius-gated, deduped step.

// The payload PEER_TELEPORT_REQUEST and TELEPORT_ALL both carry — the two are
// the same move, travelling up and then back down. radius rides along because
// the gate applies the ORIGINATOR's setting on every machine, not the
// recipient's. Writer and reader sit next to each other in the .cpp; this was
// one shared writer and two hand-written readers.
struct XrrTeleportWire
{
    Fvector dest   { 0.f, 0.f, 0.f };
    float   heading{ 0.f };
    bool    has_dir{ false };
    Fvector origin { 0.f, 0.f, 0.f };
    u16     gvid   { 0 };
    float   radius { 0.f };

    void write(XrrWriter& w) const;
    bool read(XrrReader& rd);   // false when the reader ran dry
};

// Host: build TELEPORT_ALL from the local actor (origin = own pre-teleport
// pos), apply to self if in range, then broadcast to all peers.
void xrr_teleport_send_all(XrrNetManager* mgr, const Fvector& dest, float heading,
                           bool has_dir, const Fvector& origin, u16 gvid);

// Peer: forward the resolved teleport to the host (does not move locally).
void xrr_teleport_send_request(XrrNetManager* mgr, const Fvector& dest, float heading,
                               bool has_dir, const Fvector& origin, u16 gvid);

// Host-side handler for PEER_TELEPORT_REQUEST: apply-to-self + re-broadcast.
void xrr_teleport_handle_request(XrrNetManager* mgr, XrrReader& rd);

// Shared gate: apply iff dest level == current level, dist(actor,origin) <=
// radius, and not within the dedup cooldown of the same dest. Fires Lua
// OnTeleportApply on pass.
void xrr_teleport_apply_filtered(const XrrTeleportWire& tp);

// Drop the dedup window at a session boundary, so the state is session-scoped
// like the rest of the module's. No observable defect rides on it: the window is
// 1500 ms and only a live session can write it, so nothing reaches a second
// apply that fast — this keeps a stale dest out of the next session, not a bug out.
void xrr_teleport_sync_reset();
