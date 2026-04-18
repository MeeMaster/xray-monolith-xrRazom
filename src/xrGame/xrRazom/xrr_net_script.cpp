#include "stdafx.h"
#include "pch_script.h"
#include "xrr_net_manager.h"
#include "xrr_net_sockets.h"
#include "xrr_player_manager.h"

using namespace luabind;

static XrrNetManager* lua_SteamGameManager() { return XrrNetManager::instance(); }
static XrrServer*     lua_SteamServer()      { return XrrNetManager::instance()->get_server(); }
static XrrClient*     lua_SteamClient()      { return XrrNetManager::instance()->get_client(); }

void XrrNetManager::script_register(lua_State* L)
{
    module(L)
    [
        class_<XrrPlayerManager>("PlayerManager")
            .def("SyncTaskWith",    &XrrPlayerManager::sync_task_with)
            .def("SyncEmissionPsy", &XrrPlayerManager::sync_emission_psy)
            .def("HasItem",         &XrrPlayerManager::has_item),

        class_<XrrServer>("SteamServerType")
            .def("IsSteamSocketOpen",  &XrrServer::is_socket_open)
            .def("CloseListenSocket",  &XrrServer::close_listen_socket),

        class_<XrrClient>("SteamClientType")
            .def("IsConnected",  &XrrClient::is_connected)
            .def("Disconnect",   &XrrClient::disconnect),

        class_<XrrNetManager>("SteamGameManagerType")
            .def("GetFlag",                  &XrrNetManager::is_host)
            .def("GetNickName",              &XrrNetManager::get_nickname)
            .def("GetMySNETID",              &XrrNetManager::get_my_snetid)
            .def("GetPlayerManager",         &XrrNetManager::get_player_manager)
            .def("SetGameLoaded",            &XrrNetManager::set_game_loaded)
            .def("SetMaxPlayers",            &XrrNetManager::set_max_players)
            .def("SetFriendFire",            &XrrNetManager::set_friendly_fire)
            .def("SetSectionMissmatchCheck", &XrrNetManager::set_section_mismatch_check)
            .def("SetTransferToAnotherLVL",  &XrrNetManager::set_transfer_to_another_lvl)
            .def("SetDrawNetworkStats",      &XrrNetManager::set_draw_network_stats)
            .def("SetDrawPlayerMarks",       &XrrNetManager::set_draw_player_marks)
            .def("OnRequest",                &XrrNetManager::on_request)
            .def("OnICustomScriptAction",    &XrrNetManager::rpc_script_action)
            .def("OnICustomAnimation",       &XrrNetManager::rpc_animation)
            .def("OnIInteract",              &XrrNetManager::rpc_interact)
            .def("OnIDrop",                  &XrrNetManager::rpc_drop)
            .def("OnIGetTask",               &XrrNetManager::rpc_get_task)
            .def("OnForcedTaskState",        &XrrNetManager::rpc_forced_task_state)
            .def("OnQuestSpawner",           &XrrNetManager::rpc_quest_spawner)
            .def("OnEntitySpawned",          &XrrNetManager::rpc_entity_spawned)
            .def("OnEmissionPsy",            &XrrNetManager::rpc_emission_psy)
            .def("OnCustomSound",            &XrrNetManager::rpc_custom_sound)
            .def("OnTimeChanged",            &XrrNetManager::rpc_time_changed)
            .def("OnWeatherChanged",         &XrrNetManager::rpc_weather_changed)
            .def("RequestEntityDespawn",     &XrrNetManager::request_entity_despawn)
            .def("BlockInfoPortion",         &XrrNetManager::block_info_portion)
            .def("GetLocalIDByServerID",     &XrrNetManager::get_local_id_by_server_id)
            .def("GetServerIDByLocalID",     &XrrNetManager::get_server_id_by_local_id)
            .def("StartHost",                &XrrNetManager::start_host)
            .def("JoinHost",                 &XrrNetManager::join_host)
            .def("StartHostLAN",             &XrrNetManager::start_host_lan)
            .def("JoinHostLAN",              &XrrNetManager::join_host_lan)
            .def("Connect",                  &XrrNetManager::connect),

        def("SteamGameManager", &lua_SteamGameManager),
        def("SteamServer",      &lua_SteamServer),
        def("SteamClient",      &lua_SteamClient)
    ];
}
