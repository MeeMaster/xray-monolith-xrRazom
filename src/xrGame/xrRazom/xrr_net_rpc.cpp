#include "stdafx.h"
#include "pch_script.h"
#include "xrr_lua_call.h"
#include "xrr_net_rpc.h"
#include "xrr_net_manager.h"
#include "xrr_buf.h"
#include "xrr_pstor_serialize.h"
#include "ai_space.h"
#include "script_engine.h"
#include "CustomMonster.h"
#include "ai/stalker/ai_stalker.h"
#include "stalker_animation_manager.h"
#include "Inventory.h"
#include "InventoryOwner.h"
#include "Weapon.h"
#include "xr_level_controller.h"
#include "../xrServerEntities/inventory_space.h"
#include "Level.h"
#include <cstring>
#include "../Include/xrRender/KinematicsAnimated.h"
#include "../Include/xrRender/animation_motion.h"
#include <steam/isteamnetworkingsockets.h>

static const u32 NET_DEQUE_MAX = 6; // max entries kept in peer mirror's NET deque

// ── Wire helpers ──────────────────────────────────────────────────────────────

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

void XrrRpcDispatcher::broadcast_unreliable(const xr_vector<HSteamNetConnection>& peers,
                                             XrrMsgType type,
                                             const xr_vector<u8>& payload)
{
    if (peers.empty()) return;
    auto pkt = make_packet(type, payload);
    for (auto conn : peers)
    {
        if (conn != k_HSteamNetConnection_Invalid)
            SteamNetworkingSockets()->SendMessageToConnection(
                conn, pkt.data(), static_cast<u32>(pkt.size()),
                k_nSteamNetworkingSend_Unreliable, nullptr);
    }
}

// ── Inbound message handlers ──────────────────────────────────────────────────

// Hoists db.actor and its give_info_portion method once, then calls it for each
// info portion in the packet.  luabind __index on userdata is not free — N lookups
// avoided by resolving once outside the loop.
static void handle_join_info_portions(XrrReader& rd, lua_State* L)
{
    lua_getglobal(L, "db");
    lua_getfield(L, -1, "actor");
    lua_remove(L, -2);                                   // stack: actor
    const bool has_actor = !lua_isnil(L, -1);
    bool has_method = false;
    if (has_actor)
    {
        lua_getfield(L, -1, "give_info_portion");        // stack: actor, method
        has_method = lua_isfunction(L, -1);
        if (!has_method) lua_pop(L, 1);
    }

    const u16 count = rd.r_u16();
    u16 applied = 0;
    for (u16 i = 0; i < count && rd.good(); ++i)
    {
        XrrStrView name = rd.r_str();
        if (has_method)
        {
            lua_pushvalue(L, -1);                        // method copy
            lua_pushvalue(L, -3);                        // self (actor)
            lua_pushlstring(L, name.ptr, name.len);
            if (xrr_lua_pcall(L, 2, 0, nullptr))
                ++applied;
        }
    }
    if (has_method) lua_pop(L, 1);                       // method
    lua_pop(L, 1);                                       // actor or nil
    Msg("[xrRazom] JoinInfoPortions: applied %u/%u", applied, count);
}

// Reads each pstor entry from the wire and calls save_var(db.actor, key, value).
static void handle_join_actor_pstor(XrrReader& rd, lua_State* L)
{
    lua_getglobal(L, "save_var");
    const bool has_save_var = lua_isfunction(L, -1);
    if (!has_save_var) { lua_pop(L, 1); return; }
    lua_getglobal(L, "db");
    lua_getfield(L, -1, "actor");
    lua_remove(L, -2);                  // stack: save_var, db.actor
    const bool has_actor = !lua_isnil(L, -1);

    const XrrPlayerManager* ids = nullptr;
    if (auto* mgr = XrrNetManager::get())
        ids = mgr->get_player_manager();

    const u16 count = rd.r_u16();
    u16 applied = 0;
    for (u16 i = 0; i < count; ++i)
    {
        XrrStrView key = rd.r_str();
        pstor_read_value(rd, L, ids);   // pushes value

        if (has_actor && !lua_isnil(L, -1))
        {
            lua_pushvalue(L, -3);       // save_var
            lua_pushvalue(L, -3);       // db.actor
            lua_pushlstring(L, key.ptr, key.len);
            lua_pushvalue(L, -4);       // value copy
            if (xrr_lua_pcall(L, 3, 0, nullptr))
                ++applied;
        }
        lua_pop(L, 1);                  // value
    }
    lua_pop(L, 2);                      // save_var, db.actor
    Msg("[xrRazom] JoinActorPstor: applied %u/%u entries", applied, count);
}

// Calls ui_main_menu.INSTANCE:ShowFactionUI() if the main-menu instance exists.
// xrr_net_client.script may not be loaded when SHOW_START arrives (reconnect path),
// so we navigate the OO hierarchy directly rather than calling a named _G function.
static void try_show_faction_ui(lua_State* L)
{
    lua_getglobal(L, "ui_main_menu");
    if (lua_istable(L, -1))
    {
        lua_getfield(L, -1, "INSTANCE");
        if (!lua_isnil(L, -1))
        {
            lua_getfield(L, -1, "ShowFactionUI");
            if (lua_isfunction(L, -1))
            {
                lua_pushvalue(L, -2);   // self
                xrr_lua_pcall(L, 1, 0, "ShowFactionUI");
            }
            else lua_pop(L, 1);
        }
        lua_pop(L, 1);  // INSTANCE or nil
    }
    lua_pop(L, 1);  // ui_main_menu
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
        xrr_lua_call_safe(L, "OnTaskSyncWith", 4);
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
        {
            mgr->set_pending_join(level_str.c_str(), lvid, gvid, x, y, z);
            mgr->clear_mirror_map();  // mirrors from old level are gone after the transition
        }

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

        xr_string level_str(level_name.ptr, level_name.len);
        if (auto* mgr = XrrNetManager::get())
            mgr->set_pending_join(level_str.c_str(), lvid, gvid, x, y, z);

        try_show_faction_ui(L);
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
    case XrrMsgType::JOIN_ENTITIES_BULK:
    {
        u16 count = rd.r_u16();
        for (u16 i = 0; i < count; ++i)
        {
            u32 server_id = rd.r_u32();
            u8  kind      = rd.r_u8();
            u8  flags     = rd.r_u8();
            lua_pushnumber(L, server_id);
            lua_pushnumber(L, kind);
            lua_pushnumber(L, flags);
            xrr_lua_call_safe(L, "OnJoinEntity", 3);
        }
        break;
    }
    case XrrMsgType::JOIN_INFO_PORTIONS:
        handle_join_info_portions(rd, L);
        break;
    case XrrMsgType::JOIN_ACTOR_PSTOR:
        handle_join_actor_pstor(rd, L);
        break;
    case XrrMsgType::ALIFE_ONLINE_BULK:
    {
        u16 count = rd.r_u16();
        for (u16 i = 0; i < count; ++i)
        {
            u32        host_id = rd.r_u32();
            XrrStrView sec     = rd.r_str();
            float      x       = rd.r_f32();
            float      y       = rd.r_f32();
            float      z       = rd.r_f32();
            u16        gvid    = rd.r_u16();
            u32        lvid    = rd.r_u32();
            u8         alive   = rd.r_u8();
            XrrStrView weap_sec = rd.r_str();
            u8         weap_slot = rd.r_u8();
            XrrStrView visual_name = rd.r_str();
            XrrStrView char_name = rd.r_str();
            lua_pushnumber (L, host_id);
            lua_pushlstring(L, sec.ptr, sec.len);
            lua_pushnumber (L, x);
            lua_pushnumber (L, y);
            lua_pushnumber (L, z);
            lua_pushnumber (L, gvid);
            lua_pushnumber (L, lvid);
            lua_pushnumber (L, alive);
            lua_pushlstring(L, weap_sec.ptr, weap_sec.len);
            lua_pushnumber (L, weap_slot);
            lua_pushlstring(L, visual_name.ptr, visual_name.len);
            lua_pushlstring(L, char_name.ptr, char_name.len);
            xrr_lua_call_safe(L, "OnAlifeOnlineBulk", 12);
        }
        break;
    }
    case XrrMsgType::ALIFE_ENTITY_ONLINE:
    {
        u32        host_id = rd.r_u32();
        XrrStrView sec     = rd.r_str();
        float      x       = rd.r_f32();
        float      y       = rd.r_f32();
        float      z       = rd.r_f32();
        u16        gvid    = rd.r_u16();
        u32        lvid    = rd.r_u32();
        u8         alive   = rd.r_u8();
        XrrStrView weap_sec = rd.r_str();
        u8         weap_slot = rd.r_u8();
        XrrStrView visual_name = rd.r_str();
        XrrStrView char_name = rd.r_str();
        lua_pushnumber (L, host_id);
        lua_pushlstring(L, sec.ptr, sec.len);
        lua_pushnumber (L, x);
        lua_pushnumber (L, y);
        lua_pushnumber (L, z);
        lua_pushnumber (L, gvid);
        lua_pushnumber (L, lvid);
        lua_pushnumber (L, alive);
        lua_pushlstring(L, weap_sec.ptr, weap_sec.len);
        lua_pushnumber (L, weap_slot);
        lua_pushlstring(L, visual_name.ptr, visual_name.len);
        lua_pushlstring(L, char_name.ptr, char_name.len);
        xrr_lua_call_safe(L, "OnAlifeEntityOnline", 12);
        break;
    }
    case XrrMsgType::ENTITY_RELEASED:
    {
        u32 host_id = rd.r_u32();
        lua_pushnumber(L, host_id);
        xrr_lua_call_safe(L, "OnEntityReleased", 1);
        break;
    }
    case XrrMsgType::ALIFE_NPC_WEAPON_CHANGE:
    {
        u32        host_id = rd.r_u32();
        XrrStrView sec     = rd.r_str();
        u8         slot    = rd.r_u8();
        lua_pushnumber(L, host_id);
        lua_pushlstring(L, sec.ptr, sec.len);
        lua_pushnumber(L, slot);
        xrr_lua_call_safe(L, "OnNpcWeaponChange", 3);
        break;
    }
    case XrrMsgType::ALIFE_NPC_INVENTORY:
    {
        u32        host_id    = rd.r_u32();
        u16        client_id  = rd.r_u16();
        XrrStrView items_data = rd.r_str();
        lua_pushnumber(L, host_id);
        lua_pushnumber(L, client_id);
        lua_pushlstring(L, items_data.ptr, items_data.len);
        xrr_lua_call_safe(L, "OnNpcInventory", 3);
        break;
    }
    case XrrMsgType::PEER_NPC_KILLED:
    {
        u32 host_id = rd.r_u32();
        lua_pushnumber(L, host_id);
        xrr_lua_call_safe(L, "OnPeerNpcKilled", 1);
        break;
    }
    case XrrMsgType::ALIFE_NPC_STATE_BULK:
    {
        XrrNetManager* mgr = XrrNetManager::get();
        if (!mgr || !g_pGameLevel) break;  // level gone (main-menu path) — discard

        /* server_tick — for lag-comp reference */
        [[maybe_unused]] u32 server_tick = rd.r_u32();
        u16 count = rd.r_u16();

        for (u16 i = 0; i < count; ++i)
        {
            u32 host_id = rd.r_u32();
            u16 mask    = rd.r_u16();

            // Read all present fields (must happen even if we can't apply them,
            // so the reader position advances correctly).
            Fvector pos       { 0.f, 0.f, 0.f };
            float   body_yaw  { 0.f };
            float   torso_yaw { 0.f }, torso_pitch { 0.f };
            float   health    { 0.f };
            u8      flags     { 0 }, slot { 0xFF }, vtier { 0 };
            u8      planner_state { u8(-1) };
            u8      weapon_state { 0 }, weapon_substate { 0 };

            if (mask & AI_POS)   { pos.x = rd.r_f32(); pos.y = rd.r_f32(); pos.z = rd.r_f32(); }
            if (mask & AI_YAW)   { body_yaw = rd.r_f32(); }
            if (mask & AI_AIM)   { torso_yaw = rd.r_f32(); torso_pitch = rd.r_f32(); }
            if (mask & AI_HEALTH){ health = rd.r_f32(); }
            if (mask & AI_FLAGS)         { flags = rd.r_u8(); slot = rd.r_u8(); vtier = rd.r_u8(); }
            if (mask & AI_PLANNER_STATE) { planner_state = rd.r_u8(); }
            if (mask & AI_WEAPON_STATE)  { weapon_state = rd.r_u8(); weapon_substate = rd.r_u8(); }

            u16 client_id = mgr->mirror_client_id(host_id);
            if (client_id == u16(-1)) continue;

            CObject* obj = Level().Objects.net_Find(client_id);
            if (!obj) continue;

            CCustomMonster* mon = smart_cast<CCustomMonster*>(obj);
            if (!mon) continue;

            // Push a fresh net_update into the deque.
            // The engine's CCustomMonster::UpdateCL interpolation path picks it up.
            // Partial masks (e.g. AI_YAW without AI_POS) fall back to NET.back() for
            // missing fields — guard against empty deque before any back() access.
            if ((mask & (AI_POS | AI_YAW | AI_AIM)) && (mask & AI_POS || !mon->NET.empty()))
            {
                CCustomMonster::net_update N;
                N.dwTimeStamp  = Level().timeServer();
                N.p_pos        = (mask & AI_POS)  ? pos          : mon->NET.back().p_pos;
                N.o_model      = (mask & AI_YAW)  ? body_yaw     : mon->NET.back().o_model;
                N.o_torso.yaw  = (mask & AI_AIM)  ? torso_yaw    : mon->NET.back().o_torso.yaw;
                N.o_torso.pitch= (mask & AI_AIM)  ? torso_pitch  : mon->NET.back().o_torso.pitch;
                N.fHealth      = (mask & AI_HEALTH)? health       : mon->NET.back().fHealth;

                if (!mon->NET.empty() && static_cast<u32>(mon->NET.size()) >= NET_DEQUE_MAX)
                    mon->NET.pop_front();
                mon->NET.push_back(N);
            }
            else if ((mask & AI_HEALTH) && !mon->NET.empty())
            {
                mon->NET.back().fHealth = health;
            }

            // Health: also set directly (for HUD indicators once we add them)
            if (mask & AI_HEALTH)
                mon->SetfHealth(health);

            // FLAGS: fire Lua callback for state_mgr re-derivation (rare, on change only)
            if (mask & AI_FLAGS)
            {
                mgr->fire_mirror_state_change(client_id, flags, slot, vtier);

                // FLAG_STRAPPED (0x20) bit controls CWeapon::strapped_mode — the
                // "weapon on back vs in hand" distinction that assign_torso_animation
                // reads to pick no_object_animation (idle gestures) vs weapon_animation
                // (stiff ready pose).  Apply directly in C++ — no Lua binding needed.
                if (auto* st = smart_cast<CAI_Stalker*>(mon))
                {
                    CWeapon* w = smart_cast<CWeapon*>(st->inventory().ActiveItem());
                    const bool want_strap = (flags & 0x20) != 0;
                    bool before = false, after = false, can_strap = false;
                    if (w)
                    {
                        before = w->strapped_mode();
                        can_strap = w->can_be_strapped();
                        w->strapped_mode(want_strap);
                        after = w->strapped_mode();
                    }

                    // Named-NPC strapped-path trace — prints only when flags change.
                    auto* io = smart_cast<CInventoryOwner*>(st);
                    const char* nm = io ? io->Name() : "";
                    if (nm && std::strstr(nm, "Fanatic"))
                    {
                        Msg("[xrRazom][AI-trace][PEER STRAP %s id=%u] "
                            "wire flags=0x%02x want=%d active=%s can_strap=%d "
                            "strapped_before=%d strapped_after=%d slot=%u",
                            nm, client_id, (unsigned)flags, (int)want_strap,
                            w ? "yes" : "NULL", (int)can_strap,
                            (int)before, (int)after, (unsigned)slot);
                    }

                    // FLAG_FIRING (0x40) edge detection — fire sync for mirror NPCs.
                    // Rising edge: refill magazine and start firing.
                    // Falling edge: stop firing.
                    const u8 FLAG_FIRING = 0x40;
                    u8 prev_flags = mgr->m_mirror_last_flags.count(client_id)
                                    ? mgr->m_mirror_last_flags[client_id] : 0;
                    bool was_firing = (prev_flags & FLAG_FIRING) != 0;
                    bool now_firing = (flags & FLAG_FIRING) != 0;

                    if (!was_firing && now_firing)
                    {
                        // Rising edge: start firing
                        Msg("[xrRazom][fire] FIRE START mirror=%u host=%u", client_id, host_id);
                        mgr->refill_mirror_weapon(st);
                        st->inventory().Action(kWPN_FIRE, CMD_START);
                    }
                    else if (was_firing && !now_firing)
                    {
                        // Falling edge: stop firing
                        Msg("[xrRazom][fire] FIRE STOP mirror=%u host=%u", client_id, host_id);
                        st->inventory().Action(kWPN_FIRE, CMD_STOP);
                    }

                    mgr->m_mirror_last_flags[client_id] = flags;
                }
            }

            // AI_PLANNER_STATE: drive Layer 2 (planner-driven torso animations).
            // Stores the received ObjectHandler planner state in CStalkerAnimationManager
            // so assign_torso_animation() selects the correct draw/holster/aim/fire torso
            // motion instead of falling through to the Layer 1 base-pose path.
            if ((mask & AI_PLANNER_STATE) && planner_state != u8(-1))
            {
                if (auto* st = smart_cast<CAI_Stalker*>(mon))
                    st->animation().set_mirror_planner_state(static_cast<u32>(planner_state));
            }

            // AI_WEAPON_STATE: drive weapon state machine (reload animations).
            // The weapon's internal state machine drives reload/show/hide animations,
            // which are NOT handled by the planner state. We call SwitchState()
            // so the weapon's switch2_* handlers run and play sounds.
            if ((mask & AI_WEAPON_STATE) && weapon_state != 0)
            {
                if (auto* st = smart_cast<CAI_Stalker*>(mon))
                {
                    CWeapon* w = smart_cast<CWeapon*>(st->inventory().ActiveItem());
                    if (w)
                    {
                        // Only sync non-idle states (reload, fire, etc.)
                        // Idle is the default and doesn't need explicit sync
                        if (weapon_state != CWeapon::eIdle)
                        {
                            // SwitchState() triggers OnStateSwitch() which plays sounds
                            w->SwitchState(weapon_state);
                            w->SetReloadState(weapon_substate);
                        }
                    }
                }
            }
        }
        break;
    }
    case XrrMsgType::ALIFE_NPC_SCRIPT_ANIM:
    {
        XrrNetManager* mgr = XrrNetManager::get();
        if (!mgr || !g_pGameLevel) break;

        u32 host_id  = rd.r_u32();
        u8  flags    = rd.r_u8();
        u8  name_len = rd.r_u8();

        char anim_name[256] = {};
        if (name_len > 0) rd.r_raw(anim_name, name_len);

        u16 client_id = mgr->mirror_client_id(host_id);
        if (client_id == u16(-1)) break;

        CObject* obj = Level().Objects.net_Find(client_id);
        if (!obj) break;

        CAI_Stalker* st = smart_cast<CAI_Stalker*>(obj);
        if (!st || !st->g_Alive()) break;

        auto* io = smart_cast<CInventoryOwner*>(st);
        const char* npc_name = io ? io->Name() : "";
        const bool trace = npc_name && std::strstr(npc_name, "Fanatic");

        // Handle clear sentinel (flags = 0xFF)
        if (flags == 0xFFu)
        {
            st->animation().clear_script_animations();
            if (trace)
                Msg("[xrRazom][AI-trace][PEER SCRIPT_ANIM clear %s id=%u]", npc_name, client_id);
            break;
        }

        const bool is_add_anim       = (flags & 0x01) != 0;
        const bool mix_in_or_hand    = (flags & 0x02) != 0;
        const bool use_movement_ctrl = (flags & 0x04) != 0;

        if (is_add_anim)
        {
            st->animation().add_script_animation(anim_name, mix_in_or_hand, use_movement_ctrl);
            if (trace)
                Msg("[xrRazom][AI-trace][PEER SCRIPT_ANIM add %s id=%u] anim=%s hand=%d move_ctrl=%d",
                    npc_name, client_id, anim_name, (int)mix_in_or_hand, (int)use_movement_ctrl);
        }
        else
        {
            IKinematicsAnimated* sa = smart_cast<IKinematicsAnimated*>(st->Visual());
            if (sa)
            {
                MotionID m = sa->ID_Cycle_Safe(anim_name);
                if (m)
                {
                    sa->PlayCycle(m, (BOOL)mix_in_or_hand);
                    if (trace)
                        Msg("[xrRazom][AI-trace][PEER SCRIPT_ANIM play_cycle %s id=%u] anim=%s mix=%d",
                            npc_name, client_id, anim_name, (int)mix_in_or_hand);
                }
            }
        }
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
        u32        lvid    = rd.r_u32();
        u16        gvid    = rd.r_u16();

        // Idempotent per peer: duplicate CLIENT_READY (fake_start → real-level
        // transition) is silently dropped by sync_join_all.
        if (auto* mgr = XrrNetManager::get())
            mgr->get_player_manager()->sync_join_all(snetid, L);

        lua_pushnumber(L, static_cast<lua_Number>(snetid));
        lua_pushlstring(L, visual.ptr, visual.len);
        lua_pushlstring(L, faction.ptr, faction.len);
        lua_pushnumber(L, x);
        lua_pushnumber(L, y);
        lua_pushnumber(L, z);
        lua_pushnumber(L, static_cast<lua_Number>(lvid));
        lua_pushnumber(L, static_cast<lua_Number>(gvid));
        xrr_lua_call_safe(L, "OnClientReady", 8);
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
