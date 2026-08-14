#pragma once
#include <atomic>
#include "xrr_transport.h"  // pulls in steam_api_common + isteamnetworkingsockets types

// Wraps the GNS listen socket on the host side.
// Lua: XrrNet():IsListening() / StopListening().
class XrrServer
{
public:
    XrrServer()  = default;
    ~XrrServer() { close_listen_socket(); }

    bool open_listen_socket(u16 virtual_port = 0,
                            PFN_SteamNetConnectionStatusChanged callback = nullptr);
    bool open_listen_socket_ip(u16 port,
                               PFN_SteamNetConnectionStatusChanged callback = nullptr);

    // Lua API
    bool is_socket_open()    const;
    void close_listen_socket();

    void assign_socket(HSteamListenSocket s) { m_socket = s; }
    HSteamListenSocket socket() const { return m_socket; }

private:
    HSteamListenSocket m_socket{ k_HSteamListenSocket_Invalid };
};


// Wraps the GNS outbound connection on the client side.
// Lua: XrrNet():IsConnected() / Disconnect().
class XrrClient
{
public:
    XrrClient()  = default;
    ~XrrClient() { disconnect(); }

    bool connect(const SteamNetworkingIdentity& host_identity, u16 virtual_port = 0,
                 PFN_SteamNetConnectionStatusChanged callback = nullptr);
    bool connect_ip(pcstr addr_port,
                    PFN_SteamNetConnectionStatusChanged callback = nullptr);

    // Lua API
    bool is_connected() const;
    // linger: let GNS flush queued reliable data before the connection actually
    // closes. Required on a clean leave — anything sent in end_session (the
    // PEER_PSTOR flush and m_data harvest) is still queued at that point and is
    // discarded outright without it. Default off: the pre-connect cleanup wants
    // the old handle gone immediately, not flushed.
    void disconnect(bool linger = false);

    HSteamNetConnection connection() const { return m_connection.load(std::memory_order_relaxed); }
    void assign_connection(HSteamNetConnection c) { m_connection.store(c, std::memory_order_relaxed); }

private:
    std::atomic<HSteamNetConnection> m_connection{ k_HSteamNetConnection_Invalid };
};
