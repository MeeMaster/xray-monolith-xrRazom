#pragma once
#include <steam/steamnetworkingtypes.h>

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

// ── Runtime handlers ────────────────────────────────────────────────────────
void xrr_handle_peer_destroyable_hit(XrrReader& rd);
void xrr_handle_destroyable_destroy(XrrReader& rd);
void xrr_handle_explosive_explode(XrrReader& rd);
void xrr_handle_join_destroyed_objects(XrrReader& rd);
