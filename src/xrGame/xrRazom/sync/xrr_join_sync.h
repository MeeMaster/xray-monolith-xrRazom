#pragma once
#include <steam/steamnetworkingtypes.h>

struct lua_State;

// Host-side join-time bulk sync.
// Called by XrrPlayerManager::sync_join_all after the connection is resolved.
// Each function reads current host game state and sends one packet to conn.
namespace XrrJoinSync
{
    void info_portions(HSteamNetConnection conn, u64 netid);
    void actor_pstor  (HSteamNetConnection conn, u64 netid, lua_State* L);
    void tasks        (HSteamNetConnection conn, u64 netid, lua_State* L);
    void economy      (HSteamNetConnection conn, u64 netid, lua_State* L);
    void entities     (HSteamNetConnection conn, u64 netid, lua_State* L);
    void emission     (HSteamNetConnection conn, u64 netid, lua_State* L);
    void role_markers (HSteamNetConnection conn, u64 netid, lua_State* L);
    void faction_spots(HSteamNetConnection conn, u64 netid, lua_State* L);
}
