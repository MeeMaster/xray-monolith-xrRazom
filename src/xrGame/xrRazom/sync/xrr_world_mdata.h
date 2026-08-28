#pragma once
#include <steam/steamnetworkingtypes.h>

struct lua_State;
class  XrrNetManager;
class  XrrReader;

// WORLD_MDATA: mirrors host world-m_data keys to peers, which never save and so
// read an empty table. Host-authoritative — a peer-local write re-converges on
// the next rotation. The manifest in xrr_world_mdata.script bounds the channel.

// Host: one-key-per-5 s rotation (no-op on a peer / with no peers connected).
void xrr_world_mdata_tick(XrrNetManager* mgr, lua_State* L);

// Host: broadcast one manifest key now, for a consumer that cannot wait out the
// rotation's (key count × 5 s) per-key period. Diffs against the same cache; an
// unlisted key is refused.
void xrr_world_mdata_touch(pcstr key);

// Host: push every manifest key to a joining peer (sync_join_all).
void xrr_world_mdata_send_join(HSteamNetConnection conn, lua_State* L);

// Peer: decode one key and assign it into the live m_data (dispatch_one).
void xrr_world_mdata_handle(XrrReader& rd, lua_State* L);

// end_session: disarm + drop the byte cache.
void xrr_world_mdata_reset();
