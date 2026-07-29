#include "stdafx.h"
#include "pch_script.h"
#include "xrr_net_handshake.h"
#include "xrr_net_manager.h"
#include "xrr_net_rpc.h"
#include "../core/xrr_lua_call.h"
#include "../core/xrr_buf.h"
#include "xrr_transport.h"  // forwards SteamNetworkingSockets() to active transport
#include <cstring>   // memcpy — raw spawn-header decode (world fingerprint)

// Protocol version. Bump on any wire-format change so a stale peer install
// refuses the handshake cleanly instead of mis-parsing.
// Per-version history retired 2026-07-29 (git log -p on this constant has it).
// Wave 6 stage 6 (the ITEM_INTENT fold + host-actor sentinel) changed the wire
// WITHOUT a bump, on the user's call: this branch is unpublished and all dev
// installs rebuild together — so exe-timestamp comparison across the installs
// is the only stale-build guard until the next published bump.
static constexpr u8 XRR_PROTOCOL_VERSION = 67;

// Mod release version (semver-ish display string). Independent of
// XRR_PROTOCOL_VERSION above — this is the human-facing "xrRazom v1.1" tag
// shown in the main-menu/loading-screen brand (string_table.cpp) and sent
// over HELLO as mod_ver (currently informational only; the peer doesn't
// reject on it — proto_ver + config fingerprint already gate compatibility).
static constexpr pcstr XRR_MOD_VERSION = "1.1";

pcstr xrr_mod_version()
{
    return XRR_MOD_VERSION;
}

// CRC32 over the entire merged config (pSettings). Host and peer each compute
// their own; a difference means the two installs run different addon configs,
// which silently desyncs spawns. Computed once — pSettings is immutable after
// engine init. sections() is already sorted deterministically (by section name,
// then by key within a section), so iteration order matches across machines.
// Provenance metadata (filename/depth/insertionIndex) is intentionally excluded.
//
// [string_table] is skipped: it holds the display language + font_prefix (from
// localization.ltx), which the player picks per-install and has nothing to do
// with addon/spawn determinism. The translated text itself lives in
// configs/text/<lang>/*.xml (loaded by CStringTable, not pSettings), so this is
// the only language-varying section in the merged config. Without the skip, an
// English host and a Russian peer would hash differently and hard-reject each
// other as a mod mismatch.
static u32 xrr_local_config_fingerprint()
{
    static bool s_done = false;
    static u32  s_fp   = 0;
    if (s_done)
        return s_fp;

    u32 crc = 0;
    if (pSettings)
    {
        for (const CInifile::Sect& sect : pSettings->sections())
        {
            pcstr sn = sect.Name.c_str();
            if (sn && xr_strcmp(sn, "string_table") == 0)
                continue;
            if (sn)
                crc = crc32(sn, (u32)xr_strlen(sn), crc);
            for (const CInifile::Item& item : sect.Data)
            {
                pcstr k = item.first.c_str();
                pcstr v = item.second.c_str();
                if (k)
                    crc = crc32(k, (u32)xr_strlen(k), crc);
                if (v)
                    crc = crc32(v, (u32)xr_strlen(v), crc);
            }
        }
    }

    s_fp   = crc;
    s_done = true;
    return s_fp;
}

// ── Spawn-file (world) fingerprint ───────────────────────────────────────────
// The config fingerprint above covers merged pSettings; all.spawn is NOT in it,
// and all.spawn is what BOTH machines build their ~18.7k static world from. That
// build is never exchanged — id N means the same object on both only because the
// two files are identical — so a divergent all.spawn is a silent, total identity
// failure: every adopt falls back, the session plays on, and nothing says why
// (measured shape: 1757 fallbacks in one session while everything "worked").
//
// The engine already mints the exact token we need. The spawn header carries a
// GUID generated when all.spawn was compiled, and the engine itself uses it for
// this class of check — CALifeSpawnRegistry::load asserts a save's GUID against
// it ("Saved game doesn't correspond to the spawn"). Hash it together with the
// graph GUID and the counts.
//
// Read from the FILE, never from a loaded registry, so host and peer compute it
// the same way: the peer is at the main menu when it sends HELLO and has no
// alife at all. Only chunk 0 is read (a handful of bytes), then cached.
//
// Fails OPEN: an unreadable spawn file yields 0 and the host skips the check
// with a loud log. This is a detector for a silent failure, not an entitlement
// gate — a path quirk must not make the mod unplayable.
static u32 xrr_local_spawn_fingerprint()
{
    static bool s_done = false;
    static u32  s_fp   = 0;
    if (s_done)
        return s_fp;
    s_done = true;

    // "all" is the spawn name Anomaly always boots with — the menu issues
    // `start server(all/single/alife/new)` — and it is what a save reload
    // resolves to as well.
    string_path file_name;
    if (!FS.exist(file_name, "$game_spawn$", "all", ".spawn"))
    {
        Msg("![xrRazom] spawn fingerprint: all.spawn not found — world check DISABLED");
        return 0;
    }

    IReader* file = FS.r_open(file_name);
    if (!file)
    {
        Msg("![xrRazom] spawn fingerprint: cannot open %s — world check DISABLED", file_name);
        return 0;
    }

    if (IReader* chunk = file->open_chunk(0))
    {
        // Read the header bytes DIRECTLY — deliberately not CALifeSpawnHeader
        // ::load, whose first act is
        //   R_ASSERT2(XRAI_CURRENT_VERSION == m_version, "'game.spawn' version mismatch!")
        // and R_ASSERT is live in release. Borrowing that loader would CTD a
        // peer whose all.spawn came from a different engine version — the exact
        // case this check exists to handle gracefully. Read raw, let the version
        // fall into the hash, and let the mismatch be an ordinary clean reject.
        //
        // Layout (alife_spawn_registry_header.cpp): u32 version, xrGUID guid,
        // xrGUID graph_guid, u32 count, u32 level_count = 44 bytes.
        constexpr u32 HEADER_BYTES = 4 + 16 + 16 + 4 + 4;
        if (chunk->length() >= (int)HEADER_BYTES)
        {
            const u8* p = static_cast<const u8*>(chunk->pointer());
            s_fp = crc32(p, HEADER_BYTES, 0);

            u32 version = 0, count = 0, levels = 0;
            std::memcpy(&version, p,      sizeof(version));
            std::memcpy(&count,   p + 36, sizeof(count));
            std::memcpy(&levels,  p + 40, sizeof(levels));
            Msg("[xrRazom] spawn fingerprint: %08x (version %u, %u spawn points, %u levels)",
                s_fp, version, count, levels);
        }
        else
            Msg("![xrRazom] spawn fingerprint: header chunk is %d bytes, expected >= %u "
                "— world check DISABLED", chunk->length(), HEADER_BYTES);
        chunk->close();
    }
    else
        Msg("![xrRazom] spawn fingerprint: %s has no header chunk — world check DISABLED",
            file_name);

    FS.r_close(file);
    return s_fp;
}

void xrr_send_hello(HSteamNetConnection conn, u64 snetid, pcstr nickname)
{
    XrrWriter w;
    w.w_u8(XRR_PROTOCOL_VERSION);
    w.w_str(XRR_MOD_VERSION);  // mod_version
    w.w_u32(0);             // capabilities (reserved)
    w.w_u64(snetid);
    w.w_str(nickname);
    w.w_u32(xrr_local_config_fingerprint());
    w.w_u32(xrr_local_spawn_fingerprint());
    XrrRpcDispatcher::send_reliable(conn, XrrMsgType::HELLO, w.buf);
}

void xrr_on_hello_received(lua_State* L, HSteamNetConnection conn,
                            const xr_vector<u8>& raw,
                            XrrNetManager& mgr)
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
    u32        cfg_hash  = rd.r_u32();
    u32        spawn_hash = rd.r_u32();
    (void)mod_ver; (void)caps;

    if (!rd.good())
    {
        Msg("[xrRazom] Malformed HELLO from peer");
        SteamNetworkingSockets()->CloseConnection(conn, 0, "bad hello", false);
        return;
    }
    // Close reasons are string-table TOKENS, not prose — the reason crosses the
    // wire raw, so the PEER translates it (game.translate_string in the menu
    // display paths). Free-text reasons pass through translate_string unchanged.
    if (proto_ver != XRR_PROTOCOL_VERSION)
    {
        Msg("[xrRazom] HELLO rejected: protocol version mismatch (got %u, want %u)",
            proto_ver, XRR_PROTOCOL_VERSION);
        SteamNetworkingSockets()->CloseConnection(conn, 0, "ui_xrr_version_mismatch", false);
        return;
    }
    if (cfg_hash != xrr_local_config_fingerprint())
    {
        Msg("[xrRazom] HELLO rejected: config mismatch (peer=%08x host=%08x)",
            cfg_hash, xrr_local_config_fingerprint());
        SteamNetworkingSockets()->CloseConnection(conn, 0, "ui_xrr_mods_mismatch", false);
        return;
    }
    // Separate reason from the config mismatch on purpose: the remedy differs.
    // A config mismatch means "your mods differ"; this means the two all.spawn
    // files differ, which no addon toggle fixes — it needs the same game build /
    // spawn recompile. Zero on either side = the check is disabled (unreadable
    // spawn file); say so rather than silently letting it pass unmentioned.
    const u32 host_spawn = xrr_local_spawn_fingerprint();
    if (!spawn_hash || !host_spawn)
        Msg("![xrRazom] HELLO: world check SKIPPED (peer=%08x host=%08x — one side could not read all.spawn)",
            spawn_hash, host_spawn);
    else if (spawn_hash != host_spawn)
    {
        Msg("[xrRazom] HELLO rejected: world (all.spawn) mismatch (peer=%08x host=%08x)",
            spawn_hash, host_spawn);
        SteamNetworkingSockets()->CloseConnection(conn, 0, "ui_xrr_world_mismatch", false);
        return;
    }

    XrrPlayerManager& players = *mgr.get_player_manager();
    xr_string nick_str(nickname.ptr, nickname.len);

    // Ignore duplicate HELLO from already-registered peer.
    for (const auto& p : players.peers())
    {
        if (p.netid == peer_id)
        {
            Msg("[xrRazom] HELLO from already-known peer %llu (%s) — ignored", peer_id, nick_str.c_str());
            return;
        }
    }

    // max_players is the peer slot count (the host is not counted), so peers cap at max.
    const int cap = mgr.max_players();
    if (cap > 0 && static_cast<int>(players.peers().size()) >= cap)
    {
        Msg("[xrRazom] HELLO rejected: session full (%d peers, max_players=%d)",
            (int)players.peers().size(), cap);
        SteamNetworkingSockets()->CloseConnection(conn, 0, "session full", false);
        return;
    }

    // Reject if nickname is in use by an active peer.
    for (const auto& p : players.peers())
    {
        if (_stricmp(p.nickname.c_str(), nick_str.c_str()) == 0)
        {
            Msg("[xrRazom] HELLO rejected: nickname '%s' already taken", nick_str.c_str());
            SteamNetworkingSockets()->CloseConnection(conn, 0, "nickname taken", false);
            return;
        }
    }
    if (_stricmp(mgr.get_nickname(), nick_str.c_str()) == 0)
    {
        Msg("[xrRazom] HELLO rejected: nickname '%s' matches host", nick_str.c_str());
        SteamNetworkingSockets()->CloseConnection(conn, 0, "nickname taken", false);
        return;
    }

    players.add_peer(peer_id, conn, nick_str.c_str());
    mgr.peer_db().ensure(nick_str.c_str(), peer_id);
    Msg("[xrRazom] HELLO accepted: peer_id=%llu nick=%s", peer_id, nick_str.c_str());

    if (L)
    {
        xrr_lua_push_u64_str(L, peer_id);   // see xrr_lua_call.h — preserves all 64 bits
        lua_pushlstring(L, nickname.ptr, nickname.len);
        xrr_lua_call_safe(L, "OnPlayerConnected", 2);
    }
}
