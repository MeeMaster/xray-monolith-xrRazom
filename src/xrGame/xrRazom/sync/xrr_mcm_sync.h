#pragma once
#include <steam/steamnetworkingtypes.h>

struct XrrReader;
struct lua_State;

// ── Host-authored MCM configuration (MCM_AUTHORITY) ──────────────────────────
//
// The HELLO config fingerprint proves both installs ship the same LTX content;
// it says nothing about runtime MCM state. Two machines could therefore run the
// same mods with different world-affecting settings and simulate different
// worlds — DAO anomaly density is the recorded case.
//
// This module owns one map of `path → tagged value`, serving two roles:
//   • host — the values it authors, collected from its own MCM tree by
//     xrr_mcm_authority.script and pushed in through the Set* entry points
//   • peer — the overlay received from the host, which
//     modxml_xrr_mcm_authority.script answers `axr_main.config:r_value` from
//
// The map lives in C++ rather than in Lua because the snapshot must be sendable
// at HELLO accept and applicable on a peer that has no game VM yet: the join is
// a fresh new game, so a Lua-side overlay would be torn down at the exact moment
// the mods that read it are loading. Nothing here is ever written to the peer's
// own store — teardown is "stop answering", with nothing to undo.
//
// Deliberately NOT members of XrrNetManager: a layout change there invalidates
// every xrRazom TU and the incremental build misses some of them.
//
// Design: docs/plans/xrr_mcm_host_authority.md.
namespace XrrMcmSync
{
    // ── Host: author a value ────────────────────────────────────────────────
    // Upsert into the map and mark the key pending for the next flush(). Safe
    // to call with no session — the map is the durable half, and a peer that
    // joins later gets it whole through send_snapshot().
    void set_bool  (pcstr path, bool   v);
    void set_number(pcstr path, double v);
    void set_string(pcstr path, pcstr  v);

    // Host: this key is no longer authored — the peer reverts to its own value.
    void remove(pcstr path);

    // Host: send everything marked pending since the last call as one DELTA and
    // one REMOVE to every ready peer. No-op (but still clears) without a live
    // host session.
    void flush();

    // Host: the whole map to one joining peer. Sent even when empty — that is
    // the peer's "the authored set is empty" signal.
    void send_snapshot(HSteamNetConnection conn, u64 netid);

    // ── Peer: inbound MCM_AUTHORITY ─────────────────────────────────────────
    // L may be null, and at snapshot time it is the MENU VM rather than the
    // game one — so a SNAPSHOT never fires Lua callbacks. DELTA and REMOVE do,
    // once there is a world to consume them.
    void handle(lua_State* L, XrrReader& rd);

    // ── Peer: the overlay read path (Lua-facing) ────────────────────────────
    // overlay_tag returns -1 when the key is not authored; the typed accessors
    // coerce whatever was stored to the type the caller asked for, so the wrap
    // can pick by ini_file_ex's `typ` code without knowing the wire tag.
    int    overlay_tag   (pcstr path);
    bool   overlay_bool  (pcstr path);
    double overlay_number(pcstr path);
    pcstr  overlay_string(pcstr path);

    // Peer session end: stop answering, so the wrap falls through to the peer's
    // own store. Host-side this must NOT be called — a host's map is its own
    // authored data, not session state, and nothing re-collects it mid-world.
    // No Lua notify: every path that ends a peer's session returns it to the
    // main menu a frame or two later (see XrrNetManager::end_session), so there
    // is no surviving cache to revert and no world left to run mod callbacks in.
    void reset();
}
