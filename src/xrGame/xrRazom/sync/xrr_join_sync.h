#pragma once
#include <steam/steamnetworkingtypes.h>

struct lua_State;
class  XrrWriter;

// Host-side join-time bulk sync.
// Called by XrrPlayerManager::sync_join_all after the connection is resolved.
// Each function reads current host game state and sends one packet to conn.
namespace XrrJoinSync
{
    void info_portions(HSteamNetConnection conn, u64 netid);
    void actor_pstor  (HSteamNetConnection conn, u64 netid, lua_State* L);
    void tasks        (HSteamNetConnection conn, u64 netid, lua_State* L);
    void difficulty    (HSteamNetConnection conn, u64 netid, lua_State* L);
    void entities     (HSteamNetConnection conn, u64 netid, lua_State* L);
    void emission     (HSteamNetConnection conn, u64 netid, lua_State* L);
    void time_sync    (HSteamNetConnection conn, u64 netid);
    void weather_sync (HSteamNetConnection conn, u64 netid);
    void role_markers (HSteamNetConnection conn, u64 netid, lua_State* L);
    void faction_spots(HSteamNetConnection conn, u64 netid, lua_State* L);
    void stash_spots  (HSteamNetConnection conn, u64 netid, lua_State* L);
    void interactables(HSteamNetConnection conn, u64 netid, lua_State* L);
    void anomaly_zones(HSteamNetConnection conn, u64 netid, lua_State* L);
    void containers         (HSteamNetConnection conn, u64 netid);
    void traders            (HSteamNetConnection conn, u64 netid);
    void world_items        (HSteamNetConnection conn, u64 netid);
    void explosives_auth    (HSteamNetConnection conn, u64 netid);
    void world_objects_auth (HSteamNetConnection conn, u64 netid);
    void helis              (HSteamNetConnection conn, u64 netid);
    void artifact_paths     (HSteamNetConnection conn, u64 netid, lua_State* L);
    void destroyed_objects  (HSteamNetConnection conn, u64 netid);
    void physics_objects    (HSteamNetConnection conn, u64 netid);
    void telekinesis_objects(HSteamNetConnection conn, u64 netid);
    void torrid_zones       (HSteamNetConnection conn, u64 netid);
    void achievements       (HSteamNetConnection conn, u64 netid, lua_State* L);
    void routes             (HSteamNetConnection conn, u64 netid, lua_State* L);
    void encyclopedia       (HSteamNetConnection conn, u64 netid, lua_State* L);

    // Writes shadow-spawn metadata for a task target into the provided writer:
    //   str section, f32 x, f32 y, f32 z, u32 lvid, u16 gvid
    // Empty section + zeros indicates "no shadow possible". Used by both the
    // join bulk (xrr_join_sync.cpp tasks()) and the runtime TASK_UPDATE delta
    // (xrr_net_manager_send.cpp rpc_get_task) so peer's OnJoinTask /
    // OnPlayerTask can spawn an offline anchor for off-level story NPCs that
    // can't exist on peer due to suppressed smart-terrain respawns.
    void write_task_shadow_meta(XrrWriter& w, u32 target_id);
}
