#pragma once
#include "xrr_buf.h"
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
    void      add_peer(u64 netid, HSteamNetConnection conn, pcstr nickname);
    void      remove_peer(u64 netid);
    xr_string peer_nickname(u64 netid) const;  // returns "" if not found

    // Bulk task sync builder (Sprint A)
    void begin_bulk_task(u64 netid);
    void add_bulk_task(pcstr task_id, u32 giver_id, u16 stage);
    void flush_bulk_task();

    // Server-ID ↔ local-ID translation table (host-side authoritative)
    void    register_id(u16 server_id, u16 local_id);
    void    unregister_server_id(u16 server_id);
    u16     local_id(u16 server_id)  const;  // returns 0xFFFF if not found
    u16     server_id(u16 local_id)  const;  // returns 0xFFFF if not found

    struct PeerInfo
    {
        u64                 netid;
        HSteamNetConnection conn;
        xr_string           nickname;
    };
    const xr_vector<PeerInfo>& peers() const { return m_peers; }

private:
    xr_vector<PeerInfo>     m_peers;

    struct IdPair { u16 server_id; u16 local_id; };
    xr_vector<IdPair>       m_id_table;

    // Bulk task builder state
    struct BulkTaskEntry { xr_string task_id; u32 giver; u16 stage; };
    u64                         m_bulk_task_netid{ 0 };
    xr_vector<BulkTaskEntry>    m_bulk_task_entries;
};
