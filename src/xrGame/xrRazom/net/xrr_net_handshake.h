#pragma once
#include "xrr_transport.h"  // pulls in steam_api_common + isteamnetworkingsockets types

struct lua_State;
class XrrNetManager;

// Sends HELLO to conn using the caller's identity.
void xrr_send_hello(HSteamNetConnection conn, u64 snetid, pcstr nickname);

// Startup identity log: mod + protocol version and both compatibility
// fingerprints. Also warms the lazy fingerprint/manifest caches on the main
// thread, before the connect/poll threads exist. Called from
// xrr_net_global_init (pSettings is loaded by then).
void xrr_handshake_log_identity();

// Peer side: host's per-file config manifest, sent right before a
// mods-mismatch close. Logs the local-vs-host file diff. Pure C++ (no Lua —
// the connecting peer sits at the main menu with a null lua_State); consumed
// at receive time from pull_inbound_messages or drain_lost_connection, never
// via the queued dispatch that end_session flushes.
void xrr_on_mods_diff_received(const xr_vector<u8>& raw);

// Validates and processes an inbound HELLO from a connecting peer.
// Registers the peer in players, updates peer_db, and fires
// OnPlayerConnected in Lua on success.
void xrr_on_hello_received(lua_State* L, HSteamNetConnection conn,
                            const xr_vector<u8>& raw,
                            XrrNetManager& mgr);
