#include "stdafx.h"
#include "pch_script.h"
#include "xrr_net_manager.h"
#include "xrr_net_sockets.h"
#include "../player/xrr_player_manager.h"
#include "../player/xrr_player_sync.h"
#include "../sync/xrr_container_sync.h"
#include "ai_space.h"
#include "level_graph.h"
#include "game_level_cross_table.h"

using namespace luabind;

static XrrNetManager* lua_SteamGameManager() { return XrrNetManager::instance(); }
static XrrServer*     lua_SteamServer()      { return XrrNetManager::instance()->get_server(); }
static XrrClient*     lua_SteamClient()      { return XrrNetManager::instance()->get_client(); }

// u64 has no default luabind converter — all u64 crossing the Lua boundary use double.
// Matches how C++ pushes peer_id via lua_pushnumber; Steam IDs fit in double (53-bit mantissa).
static double lua_GetMySNETID(XrrNetManager* m) { return static_cast<double>(m->get_my_snetid()); }

// XrrPlayerManager — netid params are u64; wrap to double.
static void lua_sync_task_with(XrrPlayerManager* pm, double netid, pcstr task, u32 giver, u16 stage)
    { pm->sync_task_with(static_cast<u64>(netid), task, giver, stage); }
static void lua_sync_emission_psy(XrrPlayerManager* pm, double netid, bool is_psy, bool active)
    { pm->sync_emission_psy(static_cast<u64>(netid), is_psy, active); }

// rpc_entity_spawned — optional netid; register both arities.
static void lua_rpc_entity_spawned(XrrNetManager* m, u16 se_id)
    { m->rpc_entity_spawned(se_id); }
static void lua_rpc_entity_spawned_to(XrrNetManager* m, u16 se_id, double netid)
    { m->rpc_entity_spawned(se_id, static_cast<u64>(netid)); }

// MirrorRegistry — accessor wrappers (methods migrated to MirrorRegistry).
static void lua_unregister_mirror(XrrNetManager* m, u32 host_id)
    { m->mirrors().remove(host_id); }
static u16  lua_mirror_client_id(XrrNetManager* m, u32 host_id)
    { return m->mirrors().client_id(host_id); }
static u32  lua_mirror_host_id(XrrNetManager* m, u16 client_id)
    { return m->mirrors().host_id(client_id); }
static u16  lua_mirror_client_id_dead(XrrNetManager* m, u32 host_id)
    { return m->mirrors().client_id_including_dead(host_id); }
static u32  lua_mirror_host_id_dead(XrrNetManager* m, u16 client_id)
    { return m->mirrors().host_id_including_dead(client_id); }

// A-Life entity mirroring — u64 netid params wrapped to double.
// The bulk-target netid that Lua passes is unused by OnlineBulkAccumulator on
// the add/flush calls (it's captured in begin()); the wrappers preserve the
// Lua API arity but ignore those args.
static void lua_begin_online_bulk(XrrNetManager* m, double netid)
    { m->online_bulk().begin(static_cast<u64>(netid)); }
static void lua_add_online_entity(XrrNetManager* m, double /*netid*/, u32 host_id, pcstr section,
    float x, float y, float z, u16 gvid, u32 lvid, u8 alive, pcstr weapon_section, u8 active_slot,
    pcstr visual_name, pcstr character_name,
    u8 body_state, u8 mental_state, u8 movement_type, u8 flags, u8 planner_state)
    { m->online_bulk().add_entity(host_id, section, x, y, z, gvid, lvid, alive, weapon_section, active_slot, visual_name, character_name, body_state, mental_state, movement_type, flags, planner_state); }
static void lua_flush_online_bulk(XrrNetManager* m, double /*netid*/)
    { m->online_bulk().flush(); }
static void lua_rpc_alife_entity_online(XrrNetManager* m, u32 host_id, pcstr section,
    float x, float y, float z, u16 gvid, u32 lvid, u8 alive, pcstr weapon_section, u8 active_slot,
    pcstr visual_name, pcstr character_name,
    u8 body_state, u8 mental_state, u8 movement_type, u8 flags, u8 planner_state)
    { m->rpc_alife_entity_online(host_id, section, x, y, z, gvid, lvid, alive, weapon_section, active_slot, visual_name, character_name, body_state, mental_state, movement_type, flags, planner_state); }
static void lua_send_npc_inventory(XrrNetManager* m, double netid, u32 host_id, u16 client_id, pcstr items_data)
    { m->send_npc_inventory(static_cast<u64>(netid), host_id, client_id, items_data); }

// join_host — steam64 is u64; virtual_port defaults to 0.
static void lua_join_host(XrrNetManager* m, double steam64)
    { m->join_host(static_cast<u64>(steam64)); }
static void lua_join_host_port(XrrNetManager* m, double steam64, u16 port)
    { m->join_host(static_cast<u64>(steam64), port); }

// send_client_ready — lvid and gvid are u32; luabind maps them from Lua numbers directly.
static void lua_send_client_ready(XrrNetManager* m, pcstr visual, pcstr faction,
                                   float x, float y, float z, u32 lvid, u32 gvid)
    { m->send_client_ready(visual, faction, x, y, z, lvid, gvid); }

// send_load_level / send_level_change — peer_netid is u64.
// Auto-resolves PeerDb for returning peers to bundle inventory into LOAD_LEVEL.
static void lua_send_load_level(XrrNetManager* m, double netid, pcstr level,
                                u32 lvid, u32 gvid, float x, float y, float z,
                                pcstr faction)
{
    u64 id = static_cast<u64>(netid);
    xr_string nick = m->get_player_manager()->peer_nickname(id);
    const PeerPlayerData* pd = nick.empty() ? nullptr : m->peer_db().find(nick.c_str());
    Msg("[xrRazom] lua_send_load_level: nick=%s pd=%s inv=%u money=%u armor=%s weapon=%s",
        nick.c_str(), pd ? "yes" : "no",
        pd ? (u32)pd->inventory.size() : 0, pd ? pd->money : 0,
        pd ? pd->armor_section.c_str() : "", pd ? pd->weapon_section.c_str() : "");

    if (pd && !pd->last_level.empty() && xr_strcmp(pd->last_level.c_str(), level) == 0
        && pd->last_pos.square_magnitude() > 0.01f)
    {
        u32 saved_lvid = ai().level_graph().vertex_id(pd->last_pos);
        if (ai().level_graph().valid_vertex_id(saved_lvid))
        {
            x = pd->last_pos.x;
            y = pd->last_pos.y;
            z = pd->last_pos.z;
            lvid = saved_lvid;
            gvid = ai().cross_table().vertex(lvid).game_vertex_id();
            Msg("[xrRazom] lua_send_load_level: overriding pos from PeerDb: (%.1f,%.1f,%.1f) lvid=%u gvid=%u",
                x, y, z, lvid, gvid);
        }
        else
        {
            Msg("[xrRazom] lua_send_load_level: saved pos (%.1f,%.1f,%.1f) has no valid vertex — using actor pos",
                pd->last_pos.x, pd->last_pos.y, pd->last_pos.z);
        }
    }

    m->send_load_level(id, level, lvid, gvid, x, y, z, faction, pd);
}

// Lookup peer faction by nickname from the host-side PeerDb.
static pcstr lua_get_peer_faction(XrrNetManager* m, pcstr nickname)
{
    const PeerPlayerData* pd = m->peer_db().find(nickname);
    return (pd && !pd->faction.empty()) ? pd->faction.c_str() : "";
}
static void lua_send_show_start(XrrNetManager* m, double netid, pcstr level,
                                u32 lvid, u32 gvid, float x, float y, float z)
    { m->send_show_start(static_cast<u64>(netid), level, lvid, gvid, x, y, z); }

// Player dummy management — peer_netid is u64.
static void lua_register_player_dummy(XrrNetManager* m, double peer_netid, u32 host_id, u16 client_id)
    { m->register_player_dummy(static_cast<u64>(peer_netid), host_id, client_id); }
static void lua_release_player_dummy(XrrNetManager* m, double peer_netid)
    { m->release_player_dummy(static_cast<u64>(peer_netid)); }
static void lua_send_player_sync_full(XrrNetManager* m, double peer_netid)
    { xrr_player_sync_send_full(m, static_cast<u64>(peer_netid)); }
static void lua_send_player_equipped(XrrNetManager* m, pcstr visual, pcstr armor, pcstr weapon, u8 slot)
    { xrr_player_sync_send_equipped(m, visual, armor, weapon, slot); }
static void lua_emit_join_sync_to(XrrNetManager* m, double peer_netid)
    { m->emit_join_sync_to(static_cast<u64>(peer_netid)); }
static void lua_spawn_peer_proxy(XrrNetManager* m, double peer_netid, pcstr nickname,
                                  pcstr visual, pcstr faction,
                                  pcstr weapon_section, u8 active_slot,
                                  float x, float y, float z, u32 lvid, u32 gvid)
    { m->spawn_peer_proxy(static_cast<u64>(peer_netid), nickname, visual, faction,
                          weapon_section, active_slot, x, y, z, lvid, gvid); }
static void lua_release_peer_proxy(XrrNetManager* m, double peer_netid)
    { m->release_peer_proxy(static_cast<u64>(peer_netid)); }

void XrrNetManager::script_register(lua_State* L)
{
    module(L)
    [
        class_<XrrPlayerManager>("PlayerManager")
            .def("SyncTaskWith",    &lua_sync_task_with)
            .def("SyncEmissionPsy", &lua_sync_emission_psy),

        class_<XrrServer>("SteamServerType")
            .def("IsSteamSocketOpen",  &XrrServer::is_socket_open)
            .def("CloseListenSocket",  &XrrServer::close_listen_socket),

        class_<XrrClient>("SteamClientType")
            .def("IsConnected",  &XrrClient::is_connected)
            .def("Disconnect",   &XrrClient::disconnect),

        // TODO: removed STogether dead binds (OnICustomScriptAction, OnIDrop,
        // OnRequest, SetSectionMissmatchCheck, SetTransferToAnotherLVL,
        // SetDrawNetworkStats). Investigate whether any deserve typed replacements:
        //   - item drop sync (was OnIDrop — need inventory sync design)
        //   - section mismatch checking (mod compat validation)
        //   - network stats overlay (debug HUD)
        class_<XrrNetManager>("SteamGameManagerType")
            .def("IsHost",                   &XrrNetManager::is_host)
            .def("GetNickName",              &XrrNetManager::get_nickname)
            .def("GetMySNETID",              &lua_GetMySNETID)
            .def("GetPlayerManager",         &XrrNetManager::get_player_manager)
            .def("SetGameLoaded",            &XrrNetManager::set_game_loaded)
            .def("SetMaxPlayers",            &XrrNetManager::set_max_players)
            .def("SetFriendFire",            &XrrNetManager::set_friendly_fire)
            .def("SetDrawPlayerMarks",       &XrrNetManager::set_draw_player_marks)
            .def("OnPeerAnim",               &XrrNetManager::rpc_peer_anim)
            .def("OnPeerAnimLoop",           &XrrNetManager::rpc_peer_anim_loop)
            .def("OnPeerAnimItem",           &XrrNetManager::rpc_peer_anim_item)
            .def("OnPeerAnimLoopItem",       &XrrNetManager::rpc_peer_anim_loop_item)
            .def("OnPeerAnimCancel",         &XrrNetManager::rpc_peer_anim_cancel)
            .def("OnInteract",               &XrrNetManager::rpc_interact)
            .def("OnGetTask",                &XrrNetManager::rpc_get_task)
            .def("OnForcedTaskState",        &XrrNetManager::rpc_forced_task_state)
            .def("OnQuestSpawner",           &XrrNetManager::rpc_quest_spawner)
            .def("OnEntitySpawned",          &lua_rpc_entity_spawned)
            .def("OnEntitySpawned",          &lua_rpc_entity_spawned_to)
            .def("OnEmissionPsy",            &XrrNetManager::rpc_emission_psy)
            .def("OnAnomalyZonesSync",       &XrrNetManager::rpc_anomaly_zones_sync)
            .def("OnArtifactPathsSync",      &XrrNetManager::rpc_artifact_paths_sync)
            .def("OnCustomSound",            &XrrNetManager::rpc_custom_sound)
            .def("OnTimeChanged",            &XrrNetManager::rpc_time_changed)
            .def("OnWeatherChanged",         &XrrNetManager::rpc_weather_changed)
            .def("RequestEntityDespawn",     &XrrNetManager::request_entity_despawn)
            .def("BlockInfoPortion",         &XrrNetManager::block_info_portion)
            .def("BeginOnlineBulk",          &lua_begin_online_bulk)
            .def("AddOnlineEntity",          &lua_add_online_entity)
            .def("FlushOnlineBulk",          &lua_flush_online_bulk)
            .def("SendAlifeEntityOnline",    &lua_rpc_alife_entity_online)
            .def("SendEntityReleased",       &XrrNetManager::rpc_entity_released)
            .def("SendPeerNpcKilled",        &XrrNetManager::rpc_peer_npc_killed)
            .def("SendNpcWeaponChange",      &XrrNetManager::send_npc_weapon_change)
            .def("SendNpcInventory",         &lua_send_npc_inventory)
            .def("GetLocalIDByServerID",     &XrrNetManager::get_local_id_by_server_id)
            .def("GetServerIDByLocalID",     &XrrNetManager::get_server_id_by_local_id)
            .def("StartHost",                &XrrNetManager::start_host)
            .def("JoinHost",                 &lua_join_host)
            .def("JoinHost",                 &lua_join_host_port)
            .def("StartHostLAN",             &XrrNetManager::start_host_lan)
            .def("JoinHostLAN",              &XrrNetManager::join_host_lan)
            .def("Connect",                  &XrrNetManager::connect)
            .def("SendLoadLevel",            &lua_send_load_level)
            .def("SendShowStart",            &lua_send_show_start)
            .def("SetNickName",              &XrrNetManager::set_nickname)
            .def("Update",                   &XrrNetManager::tick)
            .def("SendClientReady",          &lua_send_client_ready)
            .def("HasPendingJoin",           &XrrNetManager::has_pending_join)
            .def("ConsumePendingAutoRejoin", &XrrNetManager::consume_pending_auto_rejoin)
            .def("UnregisterMirror",         &lua_unregister_mirror)
            .def("MirrorClientId",           &lua_mirror_client_id)
            .def("MirrorHostId",             &lua_mirror_host_id)
            .def("MirrorClientIdDead",       &lua_mirror_client_id_dead)
            .def("MirrorHostIdDead",         &lua_mirror_host_id_dead)
            .def("RegisterPlayerDummy",      &lua_register_player_dummy)
            .def("ReleasePlayerDummy",       &lua_release_player_dummy)
            .def("IsPlayerDummy",            &XrrNetManager::is_player_dummy)
            .def("RegisterProxySpawnWeapon", &XrrNetManager::register_proxy_spawn_weapon)
            .def("EmitJoinSyncTo",           &lua_emit_join_sync_to)
            .def("SpawnPeerProxy",           &lua_spawn_peer_proxy)
            .def("ReleasePeerProxy",         &lua_release_peer_proxy)
            .def("SendPlayerSyncFull",       &lua_send_player_sync_full)
            .def("SendPlayerEquipped",       &lua_send_player_equipped)
            .def("SendMapSpotRoleAdd",       &XrrNetManager::send_map_spot_role_add)
            .def("SendMapSpotRoleRemove",    &XrrNetManager::send_map_spot_role_remove)
            .def("SendMapSpotFactionAdd",    &XrrNetManager::send_map_spot_faction_add)
            .def("SendMapSpotFactionRemove", &XrrNetManager::send_map_spot_faction_remove)
            .def("SendMapSpotSterrainAdd",   &XrrNetManager::send_map_spot_sterrain_add)
            .def("SendMapSpotSterrainRemove",&XrrNetManager::send_map_spot_sterrain_remove)
            .def("SendMapSpotStashAdd",      &XrrNetManager::send_map_spot_stash_add)
            .def("SendMapSpotStashRemove",   &XrrNetManager::send_map_spot_stash_remove)
            .def("SendPeerStashDeploy",      &XrrNetManager::send_peer_stash_deploy)
            .def("SetNewsBroadcast",         &XrrNetManager::set_news_broadcast)
            .def("BroadcastContainerContents", &XrrNetManager::broadcast_container_contents)
            .def("EndSession",               &XrrNetManager::end_session)
            .def("HasPeerData",              &XrrNetManager::has_peer_data_lua)
            .def("GetPeerFaction",           &lua_get_peer_faction)
            .def("SendRequestInventory",     &XrrNetManager::send_request_inventory_all)
            .def("SendPeerQuicksaveRequest",     &XrrNetManager::send_peer_quicksave_request)
            .def("SendPeerLoadLastSaveRequest",  &XrrNetManager::send_peer_load_last_save_request),

        def("SteamGameManager",       &lua_SteamGameManager),
        def("SteamServer",            &lua_SteamServer),
        def("SteamClient",            &lua_SteamClient),
        def("xrr_force_destroy_object", &xrr_force_destroy_object)
    ];
}
