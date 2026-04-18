#pragma once
#include <steam/steamnetworkingtypes.h>

// Per-player state and targeted sync operations.
// Exposed to Lua via GameManager:GetPlayerManager().
class XrrPlayerManager
{
public:
    // Lua API
    void sync_task_with(u64 netid, pcstr task, u32 giver_id, u16 stage);
    void sync_emission_psy(u64 netid, bool is_psy, bool active);
    bool has_item(pcstr section) const;  // true if any connected player carries the section

    // Internal — called by XrrNetManager on connect/disconnect
    void add_peer(u64 netid, HSteamNetConnection conn);
    void remove_peer(u64 netid);

    // Server-ID ↔ local-ID translation table (host-side authoritative)
    void    register_id(u16 server_id, u16 local_id);
    void    unregister_server_id(u16 server_id);
    u16     local_id(u16 server_id)  const;  // returns 0xFFFF if not found
    u16     server_id(u16 local_id)  const;  // returns 0xFFFF if not found

    struct PeerInfo
    {
        u64                 netid;
        HSteamNetConnection conn;
    };
    const xr_vector<PeerInfo>& peers() const { return m_peers; }

private:
    xr_vector<PeerInfo>     m_peers;

    struct IdPair { u16 server_id; u16 local_id; };
    xr_vector<IdPair>       m_id_table;
};
