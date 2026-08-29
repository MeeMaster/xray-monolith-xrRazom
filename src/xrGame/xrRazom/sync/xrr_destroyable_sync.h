#pragma once
#include <steam/steamnetworkingtypes.h>
#include "xrCore/_stl_extensions.h"   // xr_vector (static-live-set bitset)

struct XrrReader;

// ── Destroyed-object tracking ───────────────────────────────────────────────
void xrr_destroyed_add(u16 object_id);
bool xrr_is_destroyed(u16 object_id);
void xrr_destroyed_clear();
// Id recycled by a new spawn — drop the stale join-replay entry (see
// xrr_on_object_net_spawn) so a late joiner never force-destroys the
// unrelated object the id was re-minted to.
void xrr_destroyed_prune(u16 object_id);

// ── Peer explosion flag ─────────────────────────────────────────────────────
// True while xrr_handle_explosive_explode is executing Explode() on the peer.
// Checked by Explosive.cpp to suppress fragment SendHits and blast wave.
bool xrr_is_peer_explosion();

// ── Join-time bulk ──────────────────────────────────────────────────────────
void xrr_send_join_destroyed_objects(HSteamNetConnection conn, u64 netid);

// ── Released generic statics (§3.3.5; impl in xrr_alife_send.cpp) ──────────
// Session-scoped (id, section) list of host-released spawn-registry objects,
// broadcast live via STATIC_RELEASED and replayed at join. Cleared alongside
// the destroyed-objects list.
void xrr_released_statics_clear();
void xrr_send_join_released_statics(HSteamNetConnection conn, u64 netid);
void xrr_handle_static_released(XrrReader& rd);   // peer side

// STATIC_LIVE_SET (Wave 2 Stage 0.5): join-time dead-statics reconciliation —
// host live spawn-id bitset out, peer ghost-static release in. Defined in
// xrr_alife_send.cpp next to the STATIC_RELEASED block. The primary sweep
// rides LOAD_LEVEL (stash → world-create); the RPC is the Phase-B catch-up.
u32  xrr_build_static_live_bitset(xr_vector<u8>& out_bits, u32& out_live);   // host; returns bit_count, 0 = degenerate
void xrr_send_static_live_set(HSteamNetConnection conn, u64 netid);
void xrr_handle_static_live_set(XrrReader& rd);   // peer side
void xrr_apply_static_live_set(const u8* bits, u32 bit_count, const char* site);  // peer sweep core
void xrr_peer_stash_static_live_set(const u8* bits, u32 bit_count);   // LOAD_LEVEL read
void xrr_peer_apply_static_live_set();   // world-create seam (xrr_inject_peer_gear)
void xrr_peer_drop_static_live_set();    // session end + non-rebuild LOAD_LEVEL branches

// ── Runtime handlers ────────────────────────────────────────────────────────
void xrr_handle_peer_destroyable_hit(XrrReader& rd);
void xrr_handle_destroyable_destroy(XrrReader& rd);
void xrr_handle_explosive_explode(XrrReader& rd);
void xrr_handle_join_destroyed_objects(XrrReader& rd);
