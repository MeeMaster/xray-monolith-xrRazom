#pragma once
#include <steam/steamnetworkingtypes.h>
#include "xrCore/_stl_extensions.h"

struct XrrReader;

// Destroyed-object tracking
void xrr_destroyed_add(u16 object_id);
bool xrr_is_destroyed(u16 object_id);
void xrr_destroyed_clear();
// Id recycled by a new spawn — drop the stale join-replay entry so a late
// joiner never force-destroys the unrelated object the id was re-minted to.
void xrr_destroyed_prune(u16 object_id);

// True while a peer replays a host explosion: Explode() must skip its fragment
// hits and blast wave, which are the host's to deal.
bool xrr_is_peer_explosion();

void xrr_send_join_destroyed_objects(HSteamNetConnection conn, u64 netid);

// Host-released spawn-registry objects: broadcast via STATIC_RELEASED, replayed at join.
void xrr_released_statics_clear();
void xrr_send_join_released_statics(HSteamNetConnection conn, u64 netid);
void xrr_handle_static_released(XrrReader& rd);   // peer side

// The host's static id table (spawn_id -> object id, 0xFFFF = none). It heads
// WORLD_CREATE, where the peer build executes it; world-create releases, sweeps
// and verifies against it, and STATIC_LIVE_SET is the Phase-B catch-up.
struct XrrWriter;
void xrr_build_static_id_table(xr_vector<u16>& out);   // empty = degenerate host state
void xrr_write_static_id_table(XrrWriter& w, const xr_vector<u16>& table);
// u32 count + u16[count]; false, with rd.ok cleared, on a malformed block.
bool xrr_read_static_id_table(XrrReader& rd, xr_vector<u16>& out);
void xrr_send_static_live_set(HSteamNetConnection conn, u64 netid);
void xrr_handle_static_live_set(XrrReader& rd);
void xrr_apply_static_live_set(const xr_vector<u16>& table, const char* site, bool after_build);
void xrr_peer_stash_static_table(xr_vector<u16>&& table, const char* from);
void xrr_peer_apply_static_live_set();
void xrr_peer_drop_static_live_set();

// Runtime handlers
void xrr_handle_peer_destroyable_hit(XrrReader& rd);
void xrr_handle_destroyable_destroy(XrrReader& rd);
void xrr_handle_explosive_explode(XrrReader& rd);
void xrr_tick_pending_explosions();
void xrr_handle_join_destroyed_objects(XrrReader& rd);
