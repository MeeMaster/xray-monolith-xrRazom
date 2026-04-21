#include "stdafx.h"
#include "pch_script.h"
#include "xrr_lua_call.h"
#include "xrr_net_rpc.h"
#include "xrr_net_manager.h"
#include "xrr_buf.h"
#include <steam/isteamnetworkingsockets.h>

// ── Wire helpers ─────────────────────────────────────────────────────────────

static xr_vector<u8> make_packet(XrrMsgType type, const xr_vector<u8>& payload)
{
    xr_vector<u8> buf;
    buf.reserve(1 + payload.size());
    buf.push_back(static_cast<u8>(type));
    buf.insert(buf.end(), payload.begin(), payload.end());
    return buf;
}

// ── Thread-safe inbound queue ─────────────────────────────────────────────────

void XrrRpcDispatcher::enqueue(HSteamNetConnection sender, const void* data, u32 size)
{
    XrrRawMessage msg;
    msg.sender = sender;
    msg.data.assign(static_cast<const u8*>(data),
                    static_cast<const u8*>(data) + size);
    std::lock_guard<std::mutex> lk(m_mutex);
    m_queue.push(std::move(msg));
}

// ── Outbound ──────────────────────────────────────────────────────────────────

void XrrRpcDispatcher::send_reliable(HSteamNetConnection conn,
                                     XrrMsgType type,
                                     const xr_vector<u8>& payload)
{
    if (conn == k_HSteamNetConnection_Invalid) return;
    auto pkt = make_packet(type, payload);
    SteamNetworkingSockets()->SendMessageToConnection(
        conn, pkt.data(), static_cast<u32>(pkt.size()),
        k_nSteamNetworkingSend_Reliable, nullptr);
}

void XrrRpcDispatcher::broadcast_reliable(const xr_vector<HSteamNetConnection>& peers,
                                          XrrMsgType type,
                                          const xr_vector<u8>& payload)
{
    for (auto conn : peers)
        send_reliable(conn, type, payload);
}

// ── Inbound typed dispatch (main-thread only) ─────────────────────────────────

static void dispatch_typed(lua_State* L, XrrMsgType type, XrrReader& rd)
{
    // HELLO is handled directly in on_connection_changed — ignore here.
    if (type == XrrMsgType::HELLO) return;

    switch (type)
    {
    case XrrMsgType::INTERACT:
    {
        u32  obj_id = rd.r_u32();
        u8   t      = rd.r_u8();
        bool state  = rd.r_bool();
        if (t == 1)
        {
            lua_pushnumber(L, 0);
            lua_pushnumber(L, obj_id);
            lua_pushboolean(L, state);
            xrr_lua_call_safe(L, "OnPlayerOpenDoor", 3);
        }
        else if (t == 2)
        {
            lua_pushnumber(L, 0);
            lua_pushnumber(L, obj_id);
            lua_pushboolean(L, state);
            xrr_lua_call_safe(L, "OnPlayerSwitchButton", 3);
        }
        else
        {
            lua_pushnumber(L, 0);
            lua_pushnumber(L, t);
            lua_pushnumber(L, obj_id);
            lua_pushboolean(L, state);
            xrr_lua_call_safe(L, "OnPlayerInteracted", 4);
        }
        break;
    }
    case XrrMsgType::ENTITY_SPAWNED:
    {
        u32 server_id = rd.r_u32();
        lua_pushnumber(L, server_id);
        xrr_lua_call_safe(L, "OnEntitySpawned", 1);
        break;
    }
    case XrrMsgType::TASK_UPDATE:
    {
        u64        netid    = rd.r_u64();
        XrrStrView task_id  = rd.r_str();
        u32        giver_id = rd.r_u32();
        u16        stage    = rd.r_u16();
        u8         state    = rd.r_u8();
        lua_pushnumber(L, static_cast<lua_Number>(netid));
        lua_pushlstring(L, task_id.ptr, task_id.len);
        lua_pushnumber(L, giver_id);
        lua_pushnumber(L, 0);   // task_mid (STogether artifact, unused)
        lua_pushnumber(L, state);
        lua_pushnumber(L, stage);
        xrr_lua_call_safe(L, "OnPlayerTask", 6);
        break;
    }
    case XrrMsgType::FORCED_TASK:
    {
        u64        netid   = rd.r_u64();
        XrrStrView task_id = rd.r_str();
        u8         state   = rd.r_u8();
        lua_pushnumber(L, static_cast<lua_Number>(netid));
        lua_pushlstring(L, task_id.ptr, task_id.len);
        lua_pushnumber(L, state);
        xrr_lua_call_safe(L, "OnForcedTaskState", 3);
        break;
    }
    case XrrMsgType::SOUND:
    {
        XrrStrView name  = rd.r_str();
        float      x     = rd.r_f32();
        float      y     = rd.r_f32();
        float      z     = rd.r_f32();
        u32        se_id = rd.r_u32();
        lua_pushlstring(L, name.ptr, name.len);
        lua_createtable(L, 0, 3);
        lua_pushnumber(L, x); lua_setfield(L, -2, "x");
        lua_pushnumber(L, y); lua_setfield(L, -2, "y");
        lua_pushnumber(L, z); lua_setfield(L, -2, "z");
        lua_pushnumber(L, se_id);
        xrr_lua_call_safe(L, "OnPlaySound", 3);
        break;
    }
    case XrrMsgType::ANIMATION:
    {
        XrrStrView anim      = rd.r_str();
        XrrStrView section   = rd.r_str();
        bool       exec_self = rd.r_bool();
        float      duration  = rd.r_f32();
        XrrStrView sound     = rd.r_str();
        lua_pushlstring(L, anim.ptr, anim.len);
        lua_pushlstring(L, section.ptr, section.len);
        lua_pushboolean(L, exec_self);
        lua_pushnumber(L, duration);
        lua_pushlstring(L, sound.ptr, sound.len);
        xrr_lua_call_safe(L, "OnPlayerAnimation", 5);
        break;
    }
    case XrrMsgType::EMISSION:
    {
        bool is_psy = rd.r_bool();
        bool active = rd.r_bool();
        lua_pushboolean(L, is_psy);
        lua_pushboolean(L, active);
        xrr_lua_call_safe(L, "OnEmissionPsy", 2);
        break;
    }
    case XrrMsgType::DROP_ITEM:
    {
        u32 obj_id    = rd.r_u32();
        u32 target_id = rd.r_u32();
        lua_pushnumber(L, obj_id);
        lua_pushnumber(L, target_id);
        xrr_lua_call_safe(L, "OnPlayerDrop", 2);
        break;
    }
    case XrrMsgType::CHAT:
    {
        u64        netid    = rd.r_u64();
        XrrStrView nickname = rd.r_str();
        XrrStrView msg      = rd.r_str();
        lua_pushnumber(L, static_cast<lua_Number>(netid));
        lua_pushlstring(L, nickname.ptr, nickname.len);
        lua_pushlstring(L, msg.ptr, msg.len);
        xrr_lua_call_safe(L, "OnPlayerChatted", 3);
        break;
    }
    case XrrMsgType::QUEST_SPAWN:
    {
        u32 se_id = rd.r_u32();
        lua_pushnumber(L, se_id);
        xrr_lua_call_safe(L, "OnQuestSpawner", 1);
        break;
    }
    case XrrMsgType::DESPAWN_REQUEST:
    {
        u32 server_id = rd.r_u32();
        lua_pushnumber(L, server_id);
        xrr_lua_call_safe(L, "OnEntityDespawnRequest", 1);
        break;
    }
    case XrrMsgType::TIME_SYNC:
    {
        xrr_lua_call_safe(L, "OnTimeChanged", 0);
        break;
    }
    case XrrMsgType::WEATHER_SYNC:
    {
        bool changed = rd.r_bool();
        lua_pushboolean(L, changed);
        xrr_lua_call_safe(L, "OnWeatherChanged", 1);
        break;
    }
    case XrrMsgType::TASK_SYNC_WITH:
    {
        u64        netid    = rd.r_u64();
        XrrStrView task_id  = rd.r_str();
        u32        giver_id = rd.r_u32();
        u16        stage    = rd.r_u16();
        lua_pushnumber(L, static_cast<lua_Number>(netid));
        lua_pushlstring(L, task_id.ptr, task_id.len);
        lua_pushnumber(L, giver_id);
        lua_pushnumber(L, stage);
        xrr_lua_call_safe(L, "OnPlayerTask", 4);
        break;
    }
    case XrrMsgType::EMISSION_SYNC_WITH:
    {
        u64  netid  = rd.r_u64();
        bool is_psy = rd.r_bool();
        bool active = rd.r_bool();
        lua_pushnumber(L, static_cast<lua_Number>(netid));
        lua_pushboolean(L, is_psy);
        lua_pushboolean(L, active);
        xrr_lua_call_safe(L, "OnEmissionPsyTarget", 3);
        break;
    }
    case XrrMsgType::LOAD_LEVEL:
    {
        XrrStrView level_name = rd.r_str();
        u32        lvid       = rd.r_u32();
        u32        gvid       = rd.r_u32();
        float      x         = rd.r_f32();
        float      y         = rd.r_f32();
        float      z         = rd.r_f32();
        Msg("[xrRazom] LOAD_LEVEL | target=%.*s lvid=%u gvid=%u",
            (int)level_name.len, level_name.ptr, lvid, gvid);

        // Persist in C++ — survives Lua VM restart for pre-game (reconnect) path.
        xr_string level_str(level_name.ptr, level_name.len);
        if (auto* mgr = XrrNetManager::get())
            mgr->set_pending_join(level_str.c_str(), lvid, gvid, x, y, z);

        // In-game: xrr_net_client is loaded, OnLoadLevel calls ChangeLevel directly.
        // Pre-game (reconnect): C++ pending join read by actor_on_first_update.
        lua_pushlstring(L, level_name.ptr, level_name.len);
        lua_pushnumber(L, static_cast<lua_Number>(lvid));
        lua_pushnumber(L, static_cast<lua_Number>(gvid));
        lua_pushnumber(L, x);
        lua_pushnumber(L, y);
        lua_pushnumber(L, z);
        xrr_lua_call_safe(L, "OnLoadLevel", 6);
        break;
    }
    case XrrMsgType::SHOW_START:
    {
        XrrStrView level_name = rd.r_str();
        u32        lvid       = rd.r_u32();
        u32        gvid       = rd.r_u32();
        float      x         = rd.r_f32();
        float      y         = rd.r_f32();
        float      z         = rd.r_f32();
        Msg("[xrRazom] SHOW_START | target=%.*s lvid=%u gvid=%u",
            (int)level_name.len, level_name.ptr, lvid, gvid);

        // Persist in C++ — survives the Lua VM restart that happens when StartGame() fires.
        xr_string level_str(level_name.ptr, level_name.len);
        if (auto* mgr = XrrNetManager::get())
            mgr->set_pending_join(level_str.c_str(), lvid, gvid, x, y, z);

        // Trigger faction UI directly — C++ navigates the OO hierarchy via lua_getglobal/getfield
        // rather than calling a named _G function, because xrr_net_client.script may not be
        // loaded yet when SHOW_START arrives at the main menu.
        lua_getglobal(L, "ui_main_menu");
        if (lua_istable(L, -1))
        {
            lua_getfield(L, -1, "INSTANCE");
            if (!lua_isnil(L, -1))
            {
                lua_getfield(L, -1, "ShowFactionUI");
                if (lua_isfunction(L, -1))
                {
                    lua_pushvalue(L, -2); // self
                    if (lua_pcall(L, 1, 0, 0) != 0)
                    {
                        Msg("[xrRazom] ShowFactionUI error: %s", lua_tostring(L, -1));
                        lua_pop(L, 1);
                    }
                }
                else lua_pop(L, 1); // ShowFactionUI not a function
            }
            lua_pop(L, 1); // INSTANCE or nil
        }
        lua_pop(L, 1); // ui_main_menu
        break;
    }
    case XrrMsgType::JOIN_TASK_BULK:
    {
        u16 count = rd.r_u16();
        for (u16 i = 0; i < count; ++i)
        {
            XrrStrView task_id  = rd.r_str();
            u32        giver_id = rd.r_u32();
            u16        stage    = rd.r_u16();
            lua_pushlstring(L, task_id.ptr, task_id.len);
            lua_pushnumber(L, giver_id);
            lua_pushnumber(L, stage);
            xrr_lua_call_safe(L, "OnJoinTask", 3);
        }
        break;
    }
    case XrrMsgType::JOIN_MAP_SPOTS:
    {
        u16 count = rd.r_u16();
        for (u16 i = 0; i < count; ++i)
        {
            XrrStrView spot_type = rd.r_str();
            u32        server_id = rd.r_u32();
            lua_pushlstring(L, spot_type.ptr, spot_type.len);
            lua_pushnumber(L, server_id);
            xrr_lua_call_safe(L, "OnJoinMapSpot", 2);
        }
        break;
    }
    case XrrMsgType::JOIN_ECONOMY:
    {
        float diff_game = rd.r_f32();
        float diff_eco  = rd.r_f32();
        lua_pushnumber(L, diff_game);
        lua_pushnumber(L, diff_eco);
        xrr_lua_call_safe(L, "OnJoinEconomy", 2);
        break;
    }
    case XrrMsgType::CLIENT_READY:
    {
        u64        snetid  = rd.r_u64();
        XrrStrView visual  = rd.r_str();
        XrrStrView faction = rd.r_str();
        float      x       = rd.r_f32();
        float      y       = rd.r_f32();
        float      z       = rd.r_f32();
        lua_pushnumber(L, static_cast<lua_Number>(snetid));
        lua_pushlstring(L, visual.ptr, visual.len);
        lua_pushlstring(L, faction.ptr, faction.len);
        lua_pushnumber(L, x);
        lua_pushnumber(L, y);
        lua_pushnumber(L, z);
        xrr_lua_call_safe(L, "OnClientReady", 6);
        break;
    }
    default:
        Msg("[xrRazom][RPC] Unhandled message type 0x%02X", static_cast<u8>(type));
        break;
    }
}

// ── Queue drain (main-thread only) ────────────────────────────────────────────

void XrrRpcDispatcher::dispatch_pending(lua_State* L)
{
    std::queue<XrrRawMessage> local;
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        std::swap(m_queue, local);
    }
    while (!local.empty())
    {
        auto& msg = local.front();
        if (!msg.data.empty())
            dispatch_one(L, msg.sender, msg.data);
        local.pop();
    }
}

void XrrRpcDispatcher::dispatch_one(lua_State* L, HSteamNetConnection /*sender*/,
                                    const xr_vector<u8>& raw)
{
    if (raw.empty()) return;
    const u8 type_byte = raw[0];
    XrrReader rd(raw.data() + 1, raw.size() - 1);
    dispatch_typed(L, static_cast<XrrMsgType>(type_byte), rd);
    if (!rd.good())
        Msg("[xrRazom][RPC] Malformed message type=0x%02X (truncated payload)", type_byte);
}
