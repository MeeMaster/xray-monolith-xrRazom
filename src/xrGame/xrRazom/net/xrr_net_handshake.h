#pragma once
#include "xrr_transport.h"

struct lua_State;
class XrrNetManager;

void xrr_send_hello(HSteamNetConnection conn, u64 snetid, pcstr nickname);

// Also warms the lazy fingerprint caches; call on the main thread before the
// poll thread exists, after pSettings is loaded.
void xrr_handshake_log_identity();

// Must be consumed at receive time, never through the queued dispatch that
// end_session flushes: it arrives right before the host closes the connection.
void xrr_on_mods_diff_received(const xr_vector<u8>& raw);

// Answered now, or held, its connection open, until the host has a live world that
// nothing is replacing; a second HELLO from a held connection replaces the first.
void xrr_on_hello_received(lua_State* L, HSteamNetConnection conn,
                            const xr_vector<u8>& raw,
                            XrrNetManager& mgr);
// Each tick, ahead of the pull; a no-op while the host still cannot answer.
void xrr_release_held_hellos(lua_State* L, XrrNetManager& mgr);
void xrr_drop_held_hello(HSteamNetConnection conn);

// Scripted tests only: "1" makes the host hold every HELLO, "0" lets them through.
void xrr_test_hold_hello_cmd(pcstr args);
