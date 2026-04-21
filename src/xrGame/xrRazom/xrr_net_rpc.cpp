#include "stdafx.h"
#include "pch_script.h"
#include "xrr_lua_call.h"
#include "xrr_net_rpc.h"
#include "xrr_net_manager.h"
#include "xrr_buf.h"
#include "ai_space.h"
#include "script_engine.h"
#include <steam/isteamnetworkingsockets.h>
#include <cstring>

// ── Pstor typed-value deserialiser (mirrors write_typed_value in xrr_player_manager.cpp) ──

#include "xrr_pstor_types.h"

// Known table-field keys whose numeric values are alife server IDs → translate to local IDs.
static bool pstor_is_id_field(const char* k, size_t n)
{
    static const char* const ID_FIELDS[] = { "target_id", "item_2_id", "squad_id" };
    for (const char* f : ID_FIELDS)
        if (std::strlen(f) == n && std::memcmp(k, f, n) == 0) return true;
    return false;
}

// Reads one typed value from the wire and pushes it onto the Lua stack.
// key_for_id / key_len: non-null when reading a table field — enables ID translation.
static void read_typed_value(XrrReader& rd, lua_State* L,
                             const char* key_for_id = nullptr, size_t key_len = 0)
{
    if (!rd.good()) { lua_pushnil(L); return; }

    const u8 tag = rd.r_u8();
    switch (tag)
    {
    case PSTOR_BOOL:
        lua_pushboolean(L, rd.r_u8() != 0);
        break;
    case PSTOR_NUMBER:
    {
        u64 bits = rd.r_u64();
        double v; std::memcpy(&v, &bits, 8);
        if (key_for_id && pstor_is_id_field(key_for_id, key_len))
        {
            u16 server_id = static_cast<u16>(v);
            if (auto* mgr = XrrNetManager::get())
            {
                u16 loc = mgr->get_player_manager()->local_id(server_id);
                if (loc != 0xFFFF) v = static_cast<double>(loc);
            }
        }
        lua_pushnumber(L, v);
        break;
    }
    case PSTOR_STRING:
    {
        XrrStrView s = rd.r_str();
        lua_pushlstring(L, s.ptr, s.len);
        break;
    }
    case PSTOR_TABLE:
    {
        const u16 count = rd.r_u16();
        lua_createtable(L, 0, count);
        for (u16 i = 0; i < count && rd.good(); ++i)
        {
            // Read key — only string and number keys are written by the host.
            const u8 kt = rd.r_u8();
            const char* kptr = nullptr; size_t klen = 0;
            if (kt == PSTOR_STRING)
            {
                XrrStrView ks = rd.r_str();
                lua_pushlstring(L, ks.ptr, ks.len);
                kptr = ks.ptr; klen = ks.len;
            }
            else if (kt == PSTOR_NUMBER)
            {
                u64 bits = rd.r_u64(); double n; std::memcpy(&n, &bits, 8);
                lua_pushnumber(L, n);
            }
            else
            {
                // Malformed key type — can't reliably skip; abort this table.
                lua_pushnil(L);
                read_typed_value(rd, L);  // consume value bytes as best we can
                lua_pop(L, 2);            // discard nil key + value
                break;
            }
            // Read value (pass key name for ID translation of known fields).
            read_typed_value(rd, L, kptr, klen);
            // Discard nil-key entries; rawset everything else.
            if (!lua_isnil(L, -2))
                lua_rawset(L, -3);
            else
                lua_pop(L, 2);
        }
        break;
    }
    default:  // PSTOR_NIL or unknown tag — no payload
        lua_pushnil(L);
        break;
    }
}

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
    {
        // Resolve db.actor and its give_info_portion method once, then loop.
        // luabind __index on userdata is not free — hoisting avoids N lookups.
        lua_getglobal(L, "db");
        lua_getfield(L, -1, "actor");
        lua_remove(L, -2);                                   // stack: actor
        const bool has_actor = !lua_isnil(L, -1);
        bool has_method = false;
        if (has_actor)
        {
            lua_getfield(L, -1, "give_info_portion");        // stack: actor, method
            has_method = lua_isfunction(L, -1);
            if (!has_method) lua_pop(L, 1);                  // drop non-function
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
                if (lua_pcall(L, 2, 0, 0) == 0)
                    ++applied;
                else
                    lua_pop(L, 1);                           // error string
            }
        }
        if (has_method) lua_pop(L, 1);                       // method
        lua_pop(L, 1);                                       // actor or nil
        Msg("[xrRazom] JoinInfoPortions: applied %u/%u", applied, count);
        break;
    }
    case XrrMsgType::JOIN_ACTOR_PSTOR:
    {
        // Call save_var(db.actor, key, value) for each pstor entry received from host.
        // Overwrites peer's pstor with host's state; the strip list on the host side
        // already excludes entries that should remain peer-specific.
        lua_getglobal(L, "save_var");
        const bool has_save_var = lua_isfunction(L, -1);
        if (!has_save_var) { lua_pop(L, 1); break; }
        lua_getglobal(L, "db");
        lua_getfield(L, -1, "actor");
        lua_remove(L, -2);  // stack: save_var, db.actor
        const bool has_actor = !lua_isnil(L, -1);

        u16 count = rd.r_u16();
        u16 applied = 0;
        for (u16 i = 0; i < count; ++i)
        {
            XrrStrView key = rd.r_str();
            read_typed_value(rd, L);  // pushes value

            if (has_actor && !lua_isnil(L, -1))
            {
                // save_var(db.actor, key, value)
                lua_pushvalue(L, -3);           // save_var
                lua_pushvalue(L, -3);           // db.actor
                lua_pushlstring(L, key.ptr, key.len);
                lua_pushvalue(L, -4);           // value copy
                if (lua_pcall(L, 3, 0, 0) != 0)
                    lua_pop(L, 1);              // drop error string
                else
                    ++applied;
            }
            lua_pop(L, 1);  // pop value
        }
        lua_pop(L, 2);  // save_var, db.actor
        Msg("[xrRazom] JoinActorPstor: applied %u/%u entries", applied, count);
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
