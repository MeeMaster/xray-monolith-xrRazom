#pragma once
#include <steam/steamnetworkingtypes.h>

struct lua_State;
class  XrrNetManager;
class  XrrReader;

// WORLD_MDATA (docs/plans/xrr_peer_nearby_stash_reads.md §6): the mirror image
// of the peer-m_data surrogate. A peer never saves, so vanilla's load_state
// never populates its m_data and every world-registry mod (the stash registry
// first among them) reads an empty table. The host re-encodes one manifest key
// per tick straight out of the live m_data — no save_state fire at any cadence
// — and broadcasts it only when the bytes changed. The manifest lives in
// xrr_world_mdata.script and is what bounds the channel.
//
// Host-authoritative in both directions: a peer that locally nils an entry
// re-converges on the host's copy at the next rotation.

// Host: one-key-per-5 s rotation (no-op on a peer / with no peers connected).
void xrr_world_mdata_tick(XrrNetManager* mgr, lua_State* L);

// Host: push every manifest key to a joining peer (sync_join_all, Phase A).
void xrr_world_mdata_send_join(HSteamNetConnection conn, lua_State* L);

// Peer: decode one key and assign it into the live m_data (dispatch_one).
void xrr_world_mdata_handle(XrrReader& rd, lua_State* L);

// end_session: disarm + drop the byte cache.
void xrr_world_mdata_reset();
