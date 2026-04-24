#include "stdafx.h"
#include "pch_script.h"
#include "xrr_net_handshake.h"
#include "xrr_net_rpc.h"
#include "../core/xrr_lua_call.h"
#include "../core/xrr_buf.h"
#include <steam/isteamnetworkingsockets.h>

void xrr_send_hello(HSteamNetConnection conn, u64 snetid, pcstr nickname)
{
    XrrWriter w;
    w.w_u8(1);              // protocol_version
    w.w_str("0.1.0");       // mod_version
    w.w_u32(0);             // capabilities (reserved)
    w.w_u64(snetid);
    w.w_str(nickname);
    XrrRpcDispatcher::send_reliable(conn, XrrMsgType::HELLO, w.buf);
}

void xrr_on_hello_received(lua_State* L, HSteamNetConnection conn,
                            const xr_vector<u8>& raw,
                            XrrPlayerManager& players, pcstr host_nickname)
{
    if (raw.size() <= 1)
    {
        Msg("[xrRazom] Empty HELLO from peer — closing");
        SteamNetworkingSockets()->CloseConnection(conn, 0, "bad hello", false);
        return;
    }
    XrrReader rd(raw.data() + 1, raw.size() - 1);

    u8         proto_ver = rd.r_u8();
    XrrStrView mod_ver   = rd.r_str();
    u32        caps      = rd.r_u32();
    u64        peer_id   = rd.r_u64();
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

    // Ignore duplicate HELLO from already-registered peer (e.g. second call from actor_on_first_update).
    xr_string nick_str(nickname.ptr, nickname.len);
    for (const auto& p : players.peers())
    {
        if (p.netid == peer_id)
        {
            Msg("[xrRazom] HELLO from already-known peer %llu (%s) — ignored", peer_id, nick_str.c_str());
            return;
        }
    }

    for (const auto& p : players.peers())
    {
        if (_stricmp(p.nickname.c_str(), nick_str.c_str()) == 0)
        {
            Msg("[xrRazom] HELLO rejected: nickname '%s' already taken", nick_str.c_str());
            SteamNetworkingSockets()->CloseConnection(conn, 0, "nickname taken", false);
            return;
        }
    }
    if (host_nickname && _stricmp(host_nickname, nick_str.c_str()) == 0)
    {
        Msg("[xrRazom] HELLO rejected: nickname '%s' matches host", nick_str.c_str());
        SteamNetworkingSockets()->CloseConnection(conn, 0, "nickname taken", false);
        return;
    }

    players.add_peer(peer_id, conn, nick_str.c_str());
    Msg("[xrRazom] HELLO accepted: peer_id=%llu nick=%s", peer_id, nick_str.c_str());

    if (L)
    {
        lua_pushnumber(L, static_cast<lua_Number>(peer_id));
        lua_pushlstring(L, nickname.ptr, nickname.len);
        xrr_lua_call_safe(L, "OnPlayerConnected", 2);
    }
}
