#pragma once
#include <steam/steamnetworkingtypes.h>

struct XrrReader;
class  XrrNetManager;

// ── AI helicopter sync ──────────────────────────────────────────────────────
//
// Host-authoritative kinematic mirror.  A helicopter (CHelicopter, CEntity) is a
// static all.spawn object, so its alife id is identical on host and peer — all
// messages key on that shared id directly (no mirror-map translation needed).
//
// Host streams the heli's kinematic pose (HELI_STATE, unreliable, ~18 Hz) and
// authoritative lifecycle edges (HELI_LIFECYCLE, reliable: death / explosion).
// Peer suppresses its local ph_heli brain + integrator (see Helicopter.cpp mirror
// branch + xrr_patch_client) and renders the streamed transform with snapshot
// interpolation; it forwards its own hits to the host (PEER_HELI_HIT).
//
// The engine-facing bridge functions (xrr_on_heli_spawn / xrr_is_mirror_heli /
// xrr_heli_get_interp_xform / xrr_heli_consume_lifecycle / xrr_send_peer_heli_hit /
// xrr_on_heli_death / xrr_on_heli_explode / xrr_on_heli_destroy) are declared in
// core/xrr_engine_bridge.h and implemented in xrr_heli_sync.cpp.

// Host per-tick broadcast of every live registered helicopter's kinematic pose.
// No-op on peer, outside a session, or with no active peers.
void xrr_heli_host_tick(u32 dt_ms, XrrNetManager* mgr);

// Inbound handlers (called from dispatch_one).
void xrr_handle_heli_state(XrrReader& rd);
void xrr_handle_heli_lifecycle(XrrReader& rd);
void xrr_handle_peer_heli_hit(XrrReader& rd);
void xrr_handle_heli_spawn(XrrReader& rd);   // peer: mint mirror heli (host-only / warfare)
void xrr_handle_heli_remove(XrrReader& rd);  // peer: release mirror heli

// Join-bulk: host sends one HELI_SPAWN per live helicopter to a joining peer so
// late joiners mint the warfare heli that's already airborne.
void xrr_send_join_helis(HSteamNetConnection conn, u64 netid);

// Session / level-transition teardown — clears registry, snapshots, pending events.
void xrr_heli_sync_reset();
