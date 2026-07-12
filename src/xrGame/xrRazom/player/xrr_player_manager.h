#pragma once
#include "../core/xrr_buf.h"
#include <steam/steamnetworkingtypes.h>

struct lua_State;

// Per-player state and targeted in-session sync.
// Exposed to Lua via the XrrPlayers() facade.
// Join-time bulk sync lives in xrr_join_sync.h — called via sync_join_all.
class XrrPlayerManager
{
public:
    // Lua API — targeted in-session sync
    void sync_task_with   (u64 netid, pcstr task, u32 giver_id, u16 stage);

    // Called by XrrNetManager on connect/disconnect
    void      add_peer     (u64 netid, HSteamNetConnection conn, pcstr nickname);
    void      remove_peer  (u64 netid);
    // Mid-session rename (PLAYER_NAME_CHANGE) — host-side routing update only;
    // XrrPeerDb::rename re-keys the identity separately.
    void      rename_peer  (u64 netid, pcstr new_nickname);
    xr_string peer_nickname(u64 netid) const;  // returns "" if not found
    xr_string peer_nickname_by_conn(HSteamNetConnection conn) const;
    u64       netid_by_conn(HSteamNetConnection conn) const;  // returns 0 if not found

    // Join-time sync — called from dispatch on CLIENT_READY.
    // Returns false and skips sync if this peer already received its join bundle.
    bool sync_join_all(u64 netid, lua_State* L);

    // Allows re-sync on reconnect without removing the peer from the registry.
    void clear_ready(u64 netid);

    // Full reset — called from end_session.
    void reset();

    // Server-ID ↔ local-ID translation table (host-side authoritative)
    void register_id         (u16 server_id, u16 local_id);
    void unregister_server_id(u16 server_id);
    u16  local_id (u16 server_id) const;  // returns 0xFFFF if not found
    u16  server_id(u16 local_id)  const;  // returns 0xFFFF if not found

    struct PeerInfo
    {
        u64                 netid;
        HSteamNetConnection conn;
        xr_string           nickname;
    };
    const xr_vector<PeerInfo>& peers() const { return m_peers; }

    bool is_ready(u64 netid) const;

private:
    xr_vector<PeerInfo>  m_peers;
    xr_vector<u64>       m_ready_peers;  // netids that already received join bundle

    struct IdPair { u16 server_id; u16 local_id; };
    xr_vector<IdPair>    m_id_table;
};
