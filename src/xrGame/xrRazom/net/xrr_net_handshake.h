#pragma once
#include "xrr_transport.h"  // pulls in steam_api_common + isteamnetworkingsockets types

struct lua_State;
class XrrNetManager;

// Sends HELLO to conn using the caller's identity.
void xrr_send_hello(HSteamNetConnection conn, u64 snetid, pcstr nickname);

// Validates and processes an inbound HELLO from a connecting peer.
// Registers the peer in players, updates peer_db, and fires
// OnPlayerConnected in Lua on success.
void xrr_on_hello_received(lua_State* L, HSteamNetConnection conn,
                            const xr_vector<u8>& raw,
                            XrrNetManager& mgr);
