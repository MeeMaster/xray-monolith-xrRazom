#pragma once
#include "../player/xrr_player_manager.h"
#include <steam/isteamnetworkingsockets.h>

struct lua_State;

// Sends HELLO to conn using the caller's identity.
void xrr_send_hello(HSteamNetConnection conn, u64 snetid, pcstr nickname);

// Validates and processes an inbound HELLO from a connecting peer.
// Registers the peer in players and fires OnPlayerConnected in Lua on success.
void xrr_on_hello_received(lua_State* L, HSteamNetConnection conn,
                            const xr_vector<u8>& raw,
                            XrrPlayerManager& players, pcstr host_nickname);
