#pragma once
#include "xrr_buf.h"
#include <steam/steamnetworkingtypes.h>

struct lua_State;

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

    // Join-time sync (reads Lua tables via C API, sends one packet each).
    // Called directly from dispatch_typed CLIENT_READY — no Lua round-trip.
    // Returns false and skips all sync if this peer already received its join bundle
    // (guards against duplicate CLIENT_READY from fake_start → real-level transition).
    bool sync_join_all(u64 netid, lua_State* L);

    // Called on disconnect to allow the peer to re-sync on reconnect.
    void clear_ready(u64 netid);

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
    void sync_join_info_portions(u64 netid);               // pure C++ — no Lua state needed
    void sync_join_actor_pstor  (u64 netid, lua_State* L);
    void sync_join_tasks        (u64 netid, lua_State* L);
    void sync_join_economy      (u64 netid, lua_State* L);
    void sync_join_entities     (u64 netid, lua_State* L);
    void sync_join_emission     (u64 netid, lua_State* L);

    xr_vector<PeerInfo>     m_peers;
    xr_vector<u64>          m_ready_peers;  // netids that already received join bundle

    struct IdPair { u16 server_id; u16 local_id; };
    xr_vector<IdPair>       m_id_table;
};
