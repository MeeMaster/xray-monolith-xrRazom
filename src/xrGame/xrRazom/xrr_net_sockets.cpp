#include "stdafx.h"
#include "xrr_net_sockets.h"
#include <steam/isteamnetworkingsockets.h>

// ── XrrServer ────────────────────────────────────────────────────────────────

bool XrrServer::open_listen_socket(u16 virtual_port,
                                   PFN_SteamNetConnectionStatusChanged callback)
{
    SteamNetworkingConfigValue_t opt;
    opt.SetPtr(k_ESteamNetworkingConfig_Callback_ConnectionStatusChanged,
               reinterpret_cast<void*>(callback));

    m_socket = SteamNetworkingSockets()->CreateListenSocketP2P(
        virtual_port, callback ? 1 : 0, callback ? &opt : nullptr);
    return m_socket != k_HSteamListenSocket_Invalid;
}

bool XrrServer::is_socket_open() const
{
    return m_socket != k_HSteamListenSocket_Invalid;
}

void XrrServer::close_listen_socket()
{
    if (m_socket != k_HSteamListenSocket_Invalid)
    {
        SteamNetworkingSockets()->CloseListenSocket(m_socket);
        m_socket = k_HSteamListenSocket_Invalid;
    }
}

bool XrrServer::open_listen_socket_ip(u16 port,
                                       PFN_SteamNetConnectionStatusChanged callback)
{
    SteamNetworkingIPAddr localAddr;
    localAddr.Clear();
    localAddr.m_port = port;

    SteamNetworkingConfigValue_t opts[2];
    opts[0].SetPtr(k_ESteamNetworkingConfig_Callback_ConnectionStatusChanged,
                   reinterpret_cast<void*>(callback));
    opts[1].SetInt32(k_ESteamNetworkingConfig_IP_AllowWithoutAuth, 2);

    m_socket = SteamNetworkingSockets()->CreateListenSocketIP(
        localAddr, callback ? 2 : 1, callback ? opts : &opts[1]);
    return m_socket != k_HSteamListenSocket_Invalid;
}

// Parse "a.b.c.d:port" without calling SteamNetworkingIPAddr::ParseString,
// which is not inlined in the Steamworks SDK and has no import lib entry.
static bool parse_ip_addr(pcstr addr_port, SteamNetworkingIPAddr& out)
{
    out.Clear();
    char  ip_str[64] = {};
    int   port = 0;
    sscanf(addr_port, "%63[^:]:%d", ip_str, &port);
    if (port <= 0 || port > 65535) return false;

    unsigned a, b, c, d;
    if (sscanf(ip_str, "%u.%u.%u.%u", &a, &b, &c, &d) != 4) return false;
    if (a > 255 || b > 255 || c > 255 || d > 255)             return false;

    // IPv4-mapped IPv6 address layout (RFC 4291): ::ffff:a.b.c.d
    out.m_ipv6[10] = 0xFF;
    out.m_ipv6[11] = 0xFF;
    out.m_ipv6[12] = static_cast<uint8>(a);
    out.m_ipv6[13] = static_cast<uint8>(b);
    out.m_ipv6[14] = static_cast<uint8>(c);
    out.m_ipv6[15] = static_cast<uint8>(d);
    out.m_port     = static_cast<uint16>(port);
    return true;
}

// ── XrrClient ────────────────────────────────────────────────────────────────

bool XrrClient::connect(const SteamNetworkingIdentity& host_identity, u16 virtual_port,
                        PFN_SteamNetConnectionStatusChanged callback)
{
    SteamNetworkingConfigValue_t opt;
    opt.SetPtr(k_ESteamNetworkingConfig_Callback_ConnectionStatusChanged,
               reinterpret_cast<void*>(callback));

    m_connection = SteamNetworkingSockets()->ConnectP2P(
        host_identity, virtual_port, callback ? 1 : 0, callback ? &opt : nullptr);
    return m_connection != k_HSteamNetConnection_Invalid;
}

bool XrrClient::connect_ip(pcstr addr_port,
                            PFN_SteamNetConnectionStatusChanged callback)
{
    SteamNetworkingIPAddr addr;
    if (!parse_ip_addr(addr_port, addr))
        return false;

    SteamNetworkingConfigValue_t opts[2];
    opts[0].SetPtr(k_ESteamNetworkingConfig_Callback_ConnectionStatusChanged,
                   reinterpret_cast<void*>(callback));
    opts[1].SetInt32(k_ESteamNetworkingConfig_IP_AllowWithoutAuth, 2);

    m_connection = SteamNetworkingSockets()->ConnectByIPAddress(
        addr, callback ? 2 : 1, callback ? opts : &opts[1]);
    return m_connection != k_HSteamNetConnection_Invalid;
}

bool XrrClient::is_connected() const
{
    return m_connection != k_HSteamNetConnection_Invalid;
}

void XrrClient::disconnect()
{
    if (m_connection != k_HSteamNetConnection_Invalid)
    {
        SteamNetworkingSockets()->CloseConnection(m_connection, 0, nullptr, false);
        m_connection = k_HSteamNetConnection_Invalid;
    }
}
