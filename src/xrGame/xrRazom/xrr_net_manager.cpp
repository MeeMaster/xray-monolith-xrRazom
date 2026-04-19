#include "stdafx.h"
#include "pch_script.h"
#include "xrr_net_manager.h"
#include "xrr_buf.h"
#include <steam/isteamuser.h>
#include <steam/isteamfriends.h>
#include <steam/isteamnetworkingsockets.h>
#include <steam/isteamnetworkingutils.h>
#include <steam/steamnetworkingtypes.h>
#include <algorithm>

XrrNetManager* XrrNetManager::s_instance = nullptr;

// Forward declaration — defined after update()
static void dispatch_hello_from_peer(lua_State* L, HSteamNetConnection conn,
                                     const xr_vector<u8>& raw,
                                     XrrPlayerManager& players);

// Standalone GNS requires one-time init after SteamAPI_Init().
// Called lazily from start_host/start_host_lan, not at engine startup.
extern "C" bool GameNetworkingSockets_Init(const SteamNetworkingIdentity*, SteamNetworkingErrMsg*);
static void ensure_gns_initialized()
{
    static bool s_done = false;
    if (s_done) return;
    SteamNetworkingErrMsg errMsg;
    if (GameNetworkingSockets_Init(nullptr, &errMsg))
        Msg("[xrRazom] GameNetworkingSockets_Init OK");
    else
        Msg("[xrRazom] GameNetworkingSockets_Init FAILED: %s", errMsg);
    s_done = true;
}

// ── Singleton ─────────────────────────────────────────────────────────────────

XrrNetManager* XrrNetManager::instance()
{
    if (!s_instance) s_instance = new XrrNetManager();
    return s_instance;
}

void XrrNetManager::destroy()
{
    delete s_instance;
    s_instance = nullptr;
}

XrrNetManager::XrrNetManager() = default;

// ── Steam accessors ───────────────────────────────────────────────────────────

u64 XrrNetManager::get_my_snetid() const
{
    return SteamUser()->GetSteamID().ConvertToUint64();
}

pcstr XrrNetManager::get_nickname() const
{
    return SteamFriends()->GetPersonaName();
}

// ── Settings (plain setters — no GNS side effects per RE findings) ────────────

void XrrNetManager::set_game_loaded(bool loaded)      { m_game_loaded = loaded; }
void XrrNetManager::set_max_players(int n)            { m_max_players = n; }
void XrrNetManager::set_friendly_fire(bool)           {}
void XrrNetManager::set_section_mismatch_check(bool)  {}
void XrrNetManager::set_transfer_to_another_lvl(bool) {}
void XrrNetManager::set_draw_network_stats(bool)      {}
void XrrNetManager::set_draw_player_marks(bool, bool) {}

// ── on_request — client signals host it is ready ──────────────────────────────

void XrrNetManager::on_request()
{
    if (!m_is_host && m_client.is_connected())
        send_hello(m_client.connection());
}

// ── ID translation ────────────────────────────────────────────────────────────

u16 XrrNetManager::get_local_id_by_server_id(u16 server_id) const
{
    return m_players.local_id(server_id);
}

u16 XrrNetManager::get_server_id_by_local_id(u16 local_id) const
{
    return m_players.server_id(local_id);
}

// ── Tick ──────────────────────────────────────────────────────────────────────

void XrrNetManager::update(lua_State* L)
{
    // Drain peer disconnects queued from the GNS callback thread.
    xr_vector<u64> discs;
    {
        std::lock_guard<std::mutex> lk(m_pending_disc_mutex);
        std::swap(discs, m_pending_disconnects);
    }
    for (u64 netid : discs)
    {
        m_players.remove_peer(netid);
        if (L)
        {
            lua_getglobal(L, "OnPlayerDisconnected");
            if (lua_isfunction(L, -1))
            {
                lua_pushnumber(L, static_cast<lua_Number>(netid));
                lua_pushstring(L, "");
                lua_pcall(L, 2, 0, 0);
            }
            else lua_pop(L, 1);
        }
    }

    // Notify Lua when client connection is established.
    if (m_pending_client_connected.exchange(false) && L)
    {
        lua_getglobal(L, "OnConnected");
        if (lua_isfunction(L, -1))
        {
            lua_pushboolean(L, false);
            lua_pcall(L, 1, 0, 0);
        }
        else lua_pop(L, 1);
    }

    // Pull inbound GNS messages — server side (all clients via poll group).
    if (m_poll_group != k_HSteamNetPollGroup_Invalid)
    {
        SteamNetworkingMessage_t* msgs[64];
        int n = SteamNetworkingSockets()->ReceiveMessagesOnPollGroup(m_poll_group, msgs, 64);
        for (int i = 0; i < n; ++i)
        {
            auto* msg = msgs[i];
            if (msg->m_cbSize > 0)
            {
                const u8 type_byte = *static_cast<const u8*>(msg->m_pData);
                if (static_cast<XrrMsgType>(type_byte) == XrrMsgType::HELLO)
                {
                    const auto* p = static_cast<const u8*>(msg->m_pData);
                    xr_vector<u8> raw;
                    raw.assign(p, p + msg->m_cbSize);
                    dispatch_hello_from_peer(L, msg->m_conn, raw, m_players);
                }
                else
                    m_rpc.enqueue(msg->m_conn, msg->m_pData, static_cast<u32>(msg->m_cbSize));
            }
            msg->Release();
        }
    }

    // Pull inbound GNS messages — client side (from host).
    if (m_client.is_connected())
    {
        SteamNetworkingMessage_t* msgs[64];
        int n = SteamNetworkingSockets()->ReceiveMessagesOnConnection(
            m_client.connection(), msgs, 64);
        for (int i = 0; i < n; ++i)
        {
            m_rpc.enqueue(msgs[i]->m_conn,
                          msgs[i]->m_pData,
                          static_cast<u32>(msgs[i]->m_cbSize));
            msgs[i]->Release();
        }
    }

    m_rpc.dispatch_pending(L);
}

// ── Internal send helpers ─────────────────────────────────────────────────────

void XrrNetManager::send_rpc_all(XrrMsgType type, const xr_vector<u8>& payload)
{
    if (m_players.peers().empty()) return;
    xr_vector<HSteamNetConnection> conns;
    conns.reserve(m_players.peers().size());
    for (const auto& p : m_players.peers())
        conns.push_back(p.conn);
    m_rpc.broadcast_reliable(conns, type, payload);
}

void XrrNetManager::send_rpc_to(u64 netid, XrrMsgType type, const xr_vector<u8>& payload)
{
    for (const auto& p : m_players.peers())
    {
        if (p.netid == netid)
        {
            m_rpc.send_reliable(p.conn, type, payload);
            return;
        }
    }
}

// ── HELLO handshake ───────────────────────────────────────────────────────────

void XrrNetManager::send_hello(HSteamNetConnection conn)
{
    XrrWriter w;
    w.w_u8(1);                  // protocol_version
    w.w_str("0.1.0");           // mod_version
    w.w_u32(0);                 // capabilities (reserved)
    w.w_u64(get_my_snetid());   // steam64
    w.w_str(get_nickname());    // nickname
    m_rpc.send_reliable(conn, XrrMsgType::HELLO, w.buf);
}

static void dispatch_hello_from_peer(lua_State* L, HSteamNetConnection conn,
                                     const xr_vector<u8>& raw,
                                     XrrPlayerManager& players)
{
    if (raw.size() <= 1) return;
    XrrReader rd(raw.data() + 1, raw.size() - 1);

    u8         proto_ver = rd.r_u8();
    XrrStrView mod_ver   = rd.r_str();
    u32        caps      = rd.r_u32();
    u64        steam64   = rd.r_u64();
    XrrStrView nickname  = rd.r_str();
    (void)mod_ver; (void)caps;

    if (!rd.good())
    {
        Msg("[xrRazom] Malformed HELLO from peer");
        SteamNetworkingSockets()->CloseConnection(conn, 0, "bad hello", false);
        return;
    }
    if (proto_ver != 1)
    {
        Msg("[xrRazom] HELLO rejected: protocol version mismatch (got %u, want 1)", proto_ver);
        SteamNetworkingSockets()->CloseConnection(conn, 0, "version mismatch", false);
        return;
    }

    players.add_peer(steam64, conn);

    if (L)
    {
        lua_getglobal(L, "OnPlayerConnected");
        if (lua_isfunction(L, -1))
        {
            lua_pushnumber(L, static_cast<lua_Number>(steam64));
            lua_pushlstring(L, nickname.ptr, nickname.len);
            lua_pcall(L, 2, 0, 0);
        }
        else
            lua_pop(L, 1);
    }
}

// ── GNS connection state callback ─────────────────────────────────────────────

void XrrNetManager::s_on_connection_changed(SteamNetConnectionStatusChangedCallback_t* info)
{
    if (s_instance) s_instance->on_connection_changed(info);
}

void XrrNetManager::on_connection_changed(SteamNetConnectionStatusChangedCallback_t* info)
{
    const auto newState = info->m_info.m_eState;
    const auto oldState = info->m_eOldState;
    const HSteamNetConnection conn = info->m_hConn;

    if (m_is_host)
    {
        if (newState == k_ESteamNetworkingConnectionState_Connecting)
        {
            SteamNetworkingSockets()->AcceptConnection(conn);
            if (m_poll_group != k_HSteamNetPollGroup_Invalid)
                SteamNetworkingSockets()->SetConnectionPollGroup(conn, m_poll_group);
        }
        else if (newState == k_ESteamNetworkingConnectionState_ClosedByPeer ||
                 newState == k_ESteamNetworkingConnectionState_ProblemDetectedLocally)
        {
            // Find peer netid and queue removal + Lua notification for main thread.
            for (const auto& p : m_players.peers())
            {
                if (p.conn == conn)
                {
                    Msg("[xrRazom] Peer disconnected: netid=%llu", p.netid);
                    std::lock_guard<std::mutex> lk(m_pending_disc_mutex);
                    m_pending_disconnects.push_back(p.netid);
                    break;
                }
            }
            SteamNetworkingSockets()->CloseConnection(conn, 0, nullptr, false);
        }
    }
    else
    {
        if (newState == k_ESteamNetworkingConnectionState_Connected &&
            (oldState == k_ESteamNetworkingConnectionState_FindingRoute ||
             oldState == k_ESteamNetworkingConnectionState_Connecting))
        {
            send_hello(conn);
            Msg("[xrRazom] Connected to host, HELLO sent");
            m_pending_client_connected = true;
        }
        else if (newState == k_ESteamNetworkingConnectionState_ClosedByPeer ||
                 newState == k_ESteamNetworkingConnectionState_ProblemDetectedLocally)
        {
            Msg("[xrRazom] Disconnected from host");
            m_client.assign_connection(k_HSteamNetConnection_Invalid);
        }
    }
}

// ── Hosting / joining ─────────────────────────────────────────────────────────

void XrrNetManager::start_host(u16 virtual_port)
{
    ensure_gns_initialized();
    m_is_host = true;
    m_poll_group = SteamNetworkingSockets()->CreatePollGroup();
    // Warm up SDR here — SteamAPI is live by the time Lua calls StartHost().
    SteamNetworkingUtils()->InitRelayNetworkAccess();
    m_server.open_listen_socket(virtual_port, &XrrNetManager::s_on_connection_changed);
    Msg("[xrRazom] Listen socket opened on virtual port %u", virtual_port);
}

void XrrNetManager::join_host(u64 host_steam64, u16 virtual_port)
{
    ensure_gns_initialized();
    m_is_host = false;
    SteamNetworkingIdentity id;
    id.SetSteamID64(host_steam64);
    m_client.connect(id, virtual_port, &XrrNetManager::s_on_connection_changed);
    Msg("[xrRazom] Connecting to host steam64=%llu port=%u", host_steam64, virtual_port);
}

void XrrNetManager::start_host_lan(u16 port)
{
    ensure_gns_initialized();
    m_is_host = true;
    m_poll_group = SteamNetworkingSockets()->CreatePollGroup();
    m_server.open_listen_socket_ip(port, &XrrNetManager::s_on_connection_changed);
    Msg("[xrRazom] LAN listen socket opened on port %u", port);
}

void XrrNetManager::join_host_lan(pcstr addr_port)
{
    ensure_gns_initialized();
    m_is_host = false;
    m_client.connect_ip(addr_port, &XrrNetManager::s_on_connection_changed);
    Msg("[xrRazom] Connecting to LAN host at %s", addr_port);
}

void XrrNetManager::connect(pcstr input)
{
    if (strchr(input, '.'))
    {
        char buf[64];
        if (strchr(input, ':'))
            xr_strcpy(buf, sizeof(buf), input);
        else
            xr_sprintf(buf, "%s:27015", input);
        join_host_lan(buf);
    }
    else
    {
        const u64 steam64 = strtoull(input, nullptr, 10);
        if (steam64) join_host(steam64);
    }
}

// ── block_info_portion (host-only guard, no wire message) ─────────────────────

void XrrNetManager::block_info_portion(pcstr name)
{
    m_blocked_info_portions.emplace_back(name);
}

// ── RPC outbound ──────────────────────────────────────────────────────────────

void XrrNetManager::rpc_script_action(pcstr /*mod*/, pcstr /*fn*/, pcstr /*args*/,
                                      bool /*exec_on_self*/, u64 /*netid*/)
{
    Msg("[xrRazom][WARN] rpc_script_action called — string-eval RPC is a no-op in Phase 2");
}

void XrrNetManager::rpc_animation(pcstr anim, pcstr section,
                                  bool exec_on_self, float duration, pcstr sound)
{
    XrrWriter w;
    w.w_str(anim);
    w.w_str(section);
    w.w_bool(exec_on_self);
    w.w_f32(duration);
    w.w_str(sound ? sound : "");
    send_rpc_all(XrrMsgType::ANIMATION, w.buf);
}

void XrrNetManager::rpc_interact(u16 obj_id, u8 type, bool state)
{
    XrrWriter w;
    w.w_u32(obj_id);
    w.w_u8(type);
    w.w_bool(state);
    send_rpc_all(XrrMsgType::INTERACT, w.buf);
}

void XrrNetManager::rpc_drop(u16 obj_id, u16 target_id)
{
    XrrWriter w;
    w.w_u32(obj_id);
    w.w_u32(target_id);
    send_rpc_all(XrrMsgType::DROP_ITEM, w.buf);
}

void XrrNetManager::rpc_get_task(pcstr task, u32 giver_id, u16 stage)
{
    XrrWriter w;
    w.w_u64(get_my_snetid());
    w.w_str(task);
    w.w_u32(giver_id);
    w.w_u16(stage);
    w.w_u8(0);  // state=0 means "in progress / newly acquired"
    send_rpc_all(XrrMsgType::TASK_UPDATE, w.buf);
}

void XrrNetManager::rpc_forced_task_state(pcstr task_id, u8 state)
{
    XrrWriter w;
    w.w_u64(get_my_snetid());
    w.w_str(task_id);
    w.w_u8(state);
    send_rpc_all(XrrMsgType::FORCED_TASK, w.buf);
}

void XrrNetManager::rpc_quest_spawner(u16 se_id)
{
    XrrWriter w;
    w.w_u32(se_id);
    if (!m_is_host && m_client.is_connected())
        m_rpc.send_reliable(m_client.connection(), XrrMsgType::QUEST_SPAWN, w.buf);
}

void XrrNetManager::rpc_entity_spawned(u16 se_id, u64 netid)
{
    XrrWriter w;
    w.w_u32(se_id);
    if (netid != 0)
        send_rpc_to(netid, XrrMsgType::ENTITY_SPAWNED, w.buf);
    else
        send_rpc_all(XrrMsgType::ENTITY_SPAWNED, w.buf);
}

void XrrNetManager::rpc_emission_psy(bool is_psy, bool active)
{
    XrrWriter w;
    w.w_bool(is_psy);
    w.w_bool(active);
    send_rpc_all(XrrMsgType::EMISSION, w.buf);
}

void XrrNetManager::rpc_custom_sound(pcstr name, const Fvector& pos, u16 se_id)
{
    XrrWriter w;
    w.w_str(name);
    w.w_f32(pos.x);
    w.w_f32(pos.y);
    w.w_f32(pos.z);
    w.w_u32(se_id);
    send_rpc_all(XrrMsgType::SOUND, w.buf);
}

void XrrNetManager::rpc_time_changed()
{
    static const xr_vector<u8> empty;
    send_rpc_all(XrrMsgType::TIME_SYNC, empty);
}

void XrrNetManager::rpc_weather_changed(bool changed)
{
    XrrWriter w;
    w.w_bool(changed);
    send_rpc_all(XrrMsgType::WEATHER_SYNC, w.buf);
}

void XrrNetManager::request_entity_despawn(u16 se_id)
{
    XrrWriter w;
    w.w_u32(se_id);
    if (!m_is_host && m_client.is_connected())
        m_rpc.send_reliable(m_client.connection(), XrrMsgType::DESPAWN_REQUEST, w.buf);
}
