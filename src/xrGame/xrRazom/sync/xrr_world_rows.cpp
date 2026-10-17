#include "stdafx.h"
#include "xrr_world_rows.h"
#include "xrr_world_seed.h"
#include "xrr_world_objects.h"
#include "xrr_item_se_data.h"
#include "../net/xrr_net_rpc.h"
#include "../net/xrr_net_manager.h"
#include "../net/xrr_net_sockets.h"
#include "../core/xrr_buf.h"
#include "../core/xrr_engine_bridge.h"
#include "ai_space.h"
#include "game_graph.h"
#include "alife_simulator.h"
#include "alife_object_registry.h"
#include "xrMessages.h"
#include "xrServer_Objects_ALife.h"
#include "xrServer_Objects_ALife_Items.h"
#include "xrServer_Objects_ALife_Monsters.h"
#include "xrCore/rt_compressor.h"
#include <steam/isteamnetworkingsockets.h>
#include <steam/isteamnetworkingutils.h>
#include <chrono>

int g_xrr_rows_codec      = XRR_ROWS_RTC;
int g_xrr_rows_drop_chunk = -1;

namespace
{
    using Clock = std::chrono::steady_clock;

    u32 ms_since(Clock::time_point t0)
    {
        return u32(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - t0).count());
    }

    pcstr codec_name(u8 c)
    {
        switch (c)
        {
        case XRR_ROWS_RTC:  return "rtc";
        case XRR_ROWS_RTC9: return "rtc9";
        default:            return "?";
        }
    }

    u8 current_codec()
    {
        return g_xrr_rows_codec == XRR_ROWS_RTC9 ? u8(XRR_ROWS_RTC9) : u8(XRR_ROWS_RTC);
    }

    // rtc9 compresses against this file when present, and the config
    // fingerprint does not cover it.
    bool has_rtc9_dict()
    {
        string_path fn;
        FS.update_path(fn, "$game_config$", "mp\\lzo-dict.bin");
        return FS.exist(fn) != nullptr;
    }

    void compress(u8 codec, const xr_vector<u8>& raw, xr_vector<u8>& out)
    {
        const u32 n = u32(raw.size());
        out.resize(n + n / 16 + 64 + 3);   // LZO's documented worst case
        const u32 got = codec == XRR_ROWS_RTC
                      ? rtc_compress(out.data(), u32(out.size()), raw.data(), n)
                      : rtc9_compress(out.data(), u32(out.size()), raw.data(), n);
        out.resize(got);
    }

    // The LZO decoders are the unchecked variants: feed them only crc-verified input.
    u32 decompress(u8 codec, const xr_vector<u8>& packed, xr_vector<u8>& out, u32 raw_len)
    {
        out.resize(raw_len);
        return codec == XRR_ROWS_RTC
             ? rtc_decompress(out.data(), raw_len, packed.data(), u32(packed.size()))
             : rtc9_decompress(out.data(), raw_len, packed.data(), u32(packed.size()));
    }

    double ratio(size_t raw, size_t packed)
    {
        return packed ? double(raw) / double(packed) : 0.0;
    }

    void patch_u32(xr_vector<u8>& buf, size_t at, u32 v)
    {
        for (int i = 0; i < 4; ++i)
            buf[at + i] = u8(v >> (8 * i));
    }

    // Host: the row writer

    using Census = xr_map<shared_str, u32>;

    struct LevelStat { u32 rows = 0, bytes = 0; };

    struct FilterStat { u32 actor = 0, creatures = 0, squads = 0, helis = 0, beds = 0, debris = 0; };

    struct RowsBuild
    {
        XrrWriter          raw;
        xr_vector<u16>     ids;
        xr_map<u32, LevelStat> levels;   // the root's level; u32(-1) = no valid vertex
        FilterStat         filtered;
        Census             unsaved, redundant, child_unsaved;
    };

    // Roots another channel builds, or that the peer has none of yet.
    bool filter_root(CSE_ALifeDynamicObject* se, FilterStat& st)
    {
        if (se->ID == 0)                                      { ++st.actor;     return true; }
        if (se->cast_creature_abstract())                     { ++st.creatures; return true; }   // avatars too
        if (smart_cast<CSE_ALifeOnlineOfflineGroup*>(se))     { ++st.squads;    return true; }
        if (smart_cast<CSE_ALifeHelicopter*>(se))             { ++st.helis;     return true; }   // HELI_SPAWN
        if (xrr_is_sleep_deployable_section(se->s_name.c_str())) { ++st.beds;  return true; }   // stash channel
        if (xrr_is_break_spawn_debris(se))                    { ++st.debris;    return true; }   // WORLD_OBJECT_SPAWN
        return false;
    }

    u32 level_of(const CSE_ALifeDynamicObject* se)
    {
        const CGameGraph& gg = ai().game_graph();
        if (!gg.valid_vertex_id(se->m_tGraphID)) return u32(-1);
        return gg.vertex(se->m_tGraphID)->level_id();
    }

    pcstr level_name(u32 level)
    {
        const auto& levels = ai().game_graph().header().levels();
        const auto it = level == u32(-1) ? levels.end() : levels.find(GameGraph::_LEVEL_ID(level));
        return it != levels.end() ? it->second.name().c_str() : "<no level>";
    }

    // CALifeObjectRegistry::save's row, children skipped by its rule.
    void write_subtree(const CALifeSimulator* alife, CSE_ALifeDynamicObject* se, u32 level, RowsBuild& b)
    {
        const size_t before = b.raw.buf.size();
        NET_Packet pkt;
        se->Spawn_Write(pkt, TRUE);
        b.raw.w_u16(u16(pkt.B.count));
        b.raw.w_raw(pkt.B.data, u16(pkt.B.count));
        pkt.w_begin(M_UPDATE);
        se->UPDATE_Write(pkt);
        b.raw.w_u16(u16(pkt.B.count));
        b.raw.w_raw(pkt.B.data, u16(pkt.B.count));
        b.ids.push_back(u16(se->ID));

        LevelStat& ls = b.levels[level];
        ++ls.rows;
        ls.bytes += u32(b.raw.buf.size() - before);

        for (const ALife::_OBJECT_ID child_id : se->children)
        {
            CSE_ALifeDynamicObject* child = alife->objects().object(child_id, true);
            if (!child) continue;
            if (!child->can_save())
            {
                ++b.child_unsaved[child->s_name];
                continue;
            }
            write_subtree(alife, child, level, b);
        }
    }

    void log_census(pcstr what, const Census& c)
    {
        u32 logged = 0, rest_secs = 0, rest_objs = 0;
        for (const auto& kv : c)
        {
            if (logged < 256)
            {
                Msg("[xrRazom][rows]   skipped (%s) %4u x %s", what, kv.second, kv.first.c_str());
                ++logged;
            }
            else
            {
                ++rest_secs;
                rest_objs += kv.second;
            }
        }
        if (rest_secs)
            Msg("[xrRazom][rows]   skipped (%s) ... +%u sections / %u objects more", what, rest_secs, rest_objs);
    }

    struct Cut
    {
        bool valid = false;
        u8   codec = 0;
        xr_vector<u8> packed;
        u32  packed_crc = 0;
        u32  raw_len = 0;
        u32  raw_crc = 0;
    };

    Cut  s_cut;
    u32  s_batch_depth = 0;

    void build_cut(const CALifeSimulator* alife, u64 netid)
    {
        RowsBuild b;
        b.raw.buf.reserve(8u << 20);
        const size_t count_at = b.raw.buf.size();
        b.raw.w_u32(0);

        const auto t_rows = Clock::now();
        for (const auto& kv : alife->objects().objects())
        {
            CSE_ALifeDynamicObject* se = kv.second;
            if (se->ID_Parent != 0xffff) continue;
            if (filter_root(se, b.filtered)) continue;
            if (se->redundant()) { ++b.redundant[se->s_name]; continue; }
            // The save walk, widened to non-saved zones: mods spawn them non-saved.
            if (!se->can_save() && !smart_cast<CSE_ALifeCustomZone*>(se))
            {
                ++b.unsaved[se->s_name];
                continue;
            }
            write_subtree(alife, se, level_of(se), b);
        }
        patch_u32(b.raw.buf, count_at, u32(b.ids.size()));
        const u32 rows_ms = ms_since(t_rows);

        const auto t_se = Clock::now();
        const size_t se_count_at = b.raw.buf.size();
        b.raw.w_u32(0);
        u32 se_count = 0;
        for (const u16 id : b.ids)
        {
            const xr_vector<u8> blob = xrr_capture_item_se_blob(id);
            if (blob.empty()) continue;
            b.raw.w_u16(id);
            xrr_write_se_blob_field(b.raw, blob);
            ++se_count;
        }
        patch_u32(b.raw.buf, se_count_at, se_count);
        const u32 se_ms = ms_since(t_se);

        s_cut.valid   = true;
        s_cut.codec   = current_codec();
        s_cut.raw_len = u32(b.raw.buf.size());
        s_cut.raw_crc = crc32(b.raw.buf.data(), s_cut.raw_len);

        const auto t_c = Clock::now();
        compress(s_cut.codec, b.raw.buf, s_cut.packed);
        const u32 compress_ms = ms_since(t_c);
        s_cut.packed_crc = crc32(s_cut.packed.data(), u32(s_cut.packed.size()));

        Msg("[xrRazom][rows] cut for peer %llu: %u rows + %u se blobs, raw %u B -> %s %u B (%.2fx); "
            "serialize %u ms (rows %u, se %u), compress %u ms",
            netid, u32(b.ids.size()), se_count, s_cut.raw_len, codec_name(s_cut.codec),
            u32(s_cut.packed.size()), ratio(s_cut.raw_len, s_cut.packed.size()),
            rows_ms + se_ms, rows_ms, se_ms, compress_ms);
        for (const auto& kv : b.levels)
            Msg("[xrRazom][rows]   level %-24s %6u rows %9u B", level_name(kv.first), kv.second.rows, kv.second.bytes);
        const FilterStat& f = b.filtered;
        Msg("[xrRazom][rows]   filtered roots: actor %u, creatures %u, squads %u, helis %u, beds %u, debris %u",
            f.actor, f.creatures, f.squads, f.helis, f.beds, f.debris);
        log_census("not saveable", b.unsaved);
        log_census("redundant", b.redundant);
        log_census("child not saveable", b.child_unsaved);
    }

    void log_send_rate(HSteamNetConnection conn, u64 netid, u32 chunks, u32 queue_ms)
    {
        ISteamNetworkingSockets* sockets = SteamNetworkingSockets();
        ISteamNetworkingUtils*   utils   = SteamNetworkingUtils();
        if (!sockets || !utils) return;

        SteamNetConnectionRealTimeStatus_t st{};
        sockets->GetConnectionRealTimeStatus(conn, &st, 0, nullptr);

        auto cfg = [&](ESteamNetworkingConfigValue v) -> int
        {
            int32 out = 0;
            size_t cb = sizeof(out);
            const auto r = utils->GetConfigValue(v, k_ESteamNetworkingConfig_Connection, intptr_t(conn),
                                                 nullptr, &out, &cb);
            return (r == k_ESteamNetworkingGetConfigValue_OK
                 || r == k_ESteamNetworkingGetConfigValue_OKInherited) ? int(out) : -1;
        };

        Msg("[xrRazom][rows] cut -> peer %llu: %u chunks queued in %u ms; send rate %d B/s "
            "(config min %d, max %d), pending reliable %d B",
            netid, chunks, queue_ms, st.m_nSendRateBytesPerSecond,
            cfg(k_ESteamNetworkingConfig_SendRateMin), cfg(k_ESteamNetworkingConfig_SendRateMax),
            st.m_cbPendingReliable);
    }

    bool send_failed(HSteamNetConnection conn, u64 netid, pcstr what, u32 index, u32 chunks)
    {
        Msg("![xrRazom][rows] cut -> peer %llu: %s %u/%u send FAILED — closing the connection",
            netid, what, index, chunks);
        if (XrrNetManager* mgr = XrrNetManager::get())
            mgr->close_peer_conn(conn, "ui_xrr_session_lost_during_load");
        return false;
    }
}

void xrr_world_rows_write_begin(XrrWriter& w)
{
    w.w_u8(current_codec());
    w.w_u8(has_rtc9_dict() ? 1 : 0);
}

bool xrr_world_rows_send(HSteamNetConnection conn, u64 netid)
{
    const CALifeSimulator* alife = ai().get_alife();
    if (!alife) return true;

    const bool reuse = s_batch_depth && s_cut.valid && s_cut.codec == current_codec();
    if (reuse)
        Msg("[xrRazom][rows] cut for peer %llu: reusing the batch's cut (%u B %s)",
            netid, u32(s_cut.packed.size()), codec_name(s_cut.codec));
    else
        build_cut(alife, netid);

    constexpr u32 XRR_ROWS_CHUNK_BYTES = 64 * 1024;
    const u32 packed_len = u32(s_cut.packed.size());
    const u32 chunks     = (packed_len + XRR_ROWS_CHUNK_BYTES - 1) / XRR_ROWS_CHUNK_BYTES;

    // A cut that cannot fit would close a join over data this build does not use
    // yet; its END still goes, so the peer logs the cut as incomplete.
    bool send_chunks = true;
    {
        SteamNetConnectionRealTimeStatus_t st{};
        if (SteamNetworkingSockets()->GetConnectionRealTimeStatus(conn, &st, 0, nullptr) == k_EResultOK)
        {
            constexpr s64 XRR_ROWS_TAIL_BYTES = 256 * 1024;   // WORLD_CREATE + actor snapshot
            const s64 pending = s64(st.m_cbPendingReliable) + st.m_cbPendingUnreliable;
            if (pending + packed_len + XRR_ROWS_TAIL_BYTES > XRR_NET_SEND_BUFFER_BYTES)
            {
                send_chunks = false;
                Msg("![xrRazom][rows] cut -> peer %llu: %u B + %lld B pending would overflow the "
                    "%d B send buffer — chunks NOT sent", netid, packed_len, pending, XRR_NET_SEND_BUFFER_BYTES);
            }
        }
    }

    const auto t0 = Clock::now();
    for (u32 i = 0; send_chunks && i < chunks; ++i)
    {
        if (int(i) == g_xrr_rows_drop_chunk)
        {
            g_xrr_rows_drop_chunk = -1;
            Msg("![xrRazom][rows] debug: chunk %u/%u NOT sent (xrr_rows_drop_chunk)", i, chunks);
            continue;
        }
        const u32 off = i * XRR_ROWS_CHUNK_BYTES;
        const u32 n   = _min(XRR_ROWS_CHUNK_BYTES, packed_len - off);
        XrrWriter w;
        w.buf.reserve(4 + n);
        w.w_u16(XRR_ROWS_CHUNK);
        w.w_u16(u16(i));
        w.buf.insert(w.buf.end(), s_cut.packed.begin() + off, s_cut.packed.begin() + off + n);
        if (!XrrRpcDispatcher::send_reliable(conn, XrrMsgType::JOIN_WORLD_SEED, w.buf))
            return send_failed(conn, netid, "chunk", i, chunks);
    }

    XrrWriter end;
    end.w_u16(XRR_ROWS_END);
    end.w_u16(u16(chunks));
    end.w_u32(packed_len);
    end.w_u32(s_cut.packed_crc);
    end.w_u32(s_cut.raw_len);
    end.w_u32(s_cut.raw_crc);
    if (!XrrRpcDispatcher::send_reliable(conn, XrrMsgType::JOIN_WORLD_SEED, end.buf))
        return send_failed(conn, netid, "END", chunks, chunks);

    log_send_rate(conn, netid, send_chunks ? chunks : 0, ms_since(t0));
    return true;
}

void xrr_world_rows_cut_done()
{
    if (!s_batch_depth)
        s_cut = Cut{};
}

XrrWorldRowsBatch::XrrWorldRowsBatch()
{
    ++s_batch_depth;
}

XrrWorldRowsBatch::~XrrWorldRowsBatch()
{
    if (--s_batch_depth == 0)
        s_cut = Cut{};
}

void xrr_world_rows_clear()
{
    s_cut = Cut{};
}

// Peer: the assembler

namespace
{
    enum class RowsState : u8 { Idle, InFlight, Ok, Failed };

    pcstr state_name(RowsState s)
    {
        switch (s)
        {
        case RowsState::Idle:     return "none received";
        case RowsState::InFlight: return "no END";
        case RowsState::Ok:       return "ok";
        default:                  return "failed";
        }
    }

    struct PeerRows
    {
        RowsState state     = RowsState::Idle;
        bool      expected  = false;
        u8        codec     = 0;
        bool      host_dict = false;
        u32       begin_ms  = 0;
        u32       received  = 0;
        xr_vector<xr_vector<u8>> chunks;
    };
    PeerRows s_peer;

    constexpr u32 XRR_ROWS_MAX_CHUNKS = 4096;
    constexpr u32 XRR_ROWS_MAX_RAW    = 256u << 20;

    void peer_fail(pcstr why)
    {
        Msg("![xrRazom][rows] rx FAILED: %s (%u chunks held)", why, s_peer.received);
        s_peer.state = RowsState::Failed;
        s_peer.chunks.clear();
        s_peer.received = 0;
    }

    // The framing end to end: a row stream that parses but leaves bytes over is
    // still a writer/reader mismatch.
    bool walk_stream(const xr_vector<u8>& raw, u32& rows, u32& se)
    {
        XrrReader rd(raw.data(), raw.size());
        rows = rd.r_u32();
        for (u32 i = 0; i < rows && rd.good(); ++i)
        {
            rd.r_str_raw(rd.r_u16());
            rd.r_str_raw(rd.r_u16());
        }
        se = rd.r_u32();
        xr_vector<u8> blob;
        for (u32 i = 0; i < se && rd.good(); ++i)
        {
            rd.r_u16();
            if (!xrr_read_se_blob_field(rd, blob)) return false;
        }
        return rd.good() && rd.p == rd.end;
    }
}

void xrr::worldrows::peer_begin(XrrReader& rd, u32 recv_ms)
{
    const u8   codec = rd.r_u8();
    const bool dict  = rd.r_u8() != 0;
    if (s_peer.state == RowsState::InFlight)
        Msg("![xrRazom][rows] rx: BEGIN drops an unfinished cut (%u chunks)", s_peer.received);

    s_peer.chunks.clear();
    s_peer.received = 0;
    if (!rd.good() || codec > XRR_ROWS_RTC9)
    {
        peer_fail("BEGIN malformed");
        return;
    }
    s_peer.state     = RowsState::InFlight;
    s_peer.codec     = codec;
    s_peer.host_dict = dict;
    s_peer.begin_ms  = recv_ms;
    Msg("[xrRazom][rows] rx BEGIN: codec=%s", codec_name(codec));
}

void xrr::worldrows::peer_chunk(XrrReader& rd)
{
    const u16 idx = rd.r_u16();
    if (s_peer.state != RowsState::InFlight)
    {
        Msg("![xrRazom][rows] rx: chunk %u outside a cut (%s) — dropped", u32(idx), state_name(s_peer.state));
        return;
    }
    if (!rd.good() || rd.p == rd.end || idx >= XRR_ROWS_MAX_CHUNKS)
    {
        peer_fail("chunk malformed");
        return;
    }
    if (s_peer.chunks.size() <= idx)
        s_peer.chunks.resize(idx + 1);
    if (!s_peer.chunks[idx].empty())
    {
        peer_fail("duplicate chunk");
        return;
    }
    s_peer.chunks[idx].assign(rd.p, rd.end);
    ++s_peer.received;
}

void xrr::worldrows::peer_end(XrrReader& rd, u32 recv_ms)
{
    const u32 count      = rd.r_u16();
    const u32 packed_len = rd.r_u32();
    const u32 packed_crc = rd.r_u32();
    const u32 raw_len    = rd.r_u32();
    const u32 raw_crc    = rd.r_u32();
    if (s_peer.state != RowsState::InFlight)
    {
        Msg("![xrRazom][rows] rx: END outside a cut (%s) — dropped", state_name(s_peer.state));
        return;
    }
    if (!rd.good()) { peer_fail("END malformed"); return; }
    if (s_peer.received != count || s_peer.chunks.size() != count)
    {
        string128 why;
        xr_sprintf(why, "chunks missing: %u of %u", s_peer.received, count);
        peer_fail(why);
        return;
    }

    size_t held = 0;
    for (const xr_vector<u8>& c : s_peer.chunks)
        held += c.size();
    xr_vector<u8> packed;
    packed.reserve(held);
    for (const xr_vector<u8>& c : s_peer.chunks)
        packed.insert(packed.end(), c.begin(), c.end());
    s_peer.chunks.clear();

    if (packed.size() != packed_len || crc32(packed.data(), packed_len) != packed_crc)
    {
        peer_fail("packed crc mismatch");
        return;
    }
    if (s_peer.codec == XRR_ROWS_RTC9 && s_peer.host_dict != has_rtc9_dict())
    {
        peer_fail("rtc9 dictionary present on one machine only");
        return;
    }
    if (raw_len > XRR_ROWS_MAX_RAW)
    {
        peer_fail("raw length out of range");
        return;
    }

    xr_vector<u8> raw;
    const auto t0  = Clock::now();
    const u32  got = decompress(s_peer.codec, packed, raw, raw_len);
    const u32  d_ms = ms_since(t0);
    if (got != raw_len || crc32(raw.data(), raw_len) != raw_crc)
    {
        peer_fail("raw crc mismatch after decompress");
        return;
    }

    u32 rows = 0, se = 0;
    if (!walk_stream(raw, rows, se))
    {
        peer_fail("row stream framing broken");
        return;
    }

    s_peer.state = RowsState::Ok;
    Msg("[xrRazom][rows] rx complete: %u rows + %u se blobs, %u chunks, %u -> %u B (%s), "
        "decompress %u ms, transfer %u ms, crc ok",
        rows, se, count, packed_len, raw_len, codec_name(s_peer.codec), d_ms, recv_ms - s_peer.begin_ms);
}

void xrr::worldrows::peer_reset(pcstr why)
{
    if (s_peer.state == RowsState::InFlight)
        Msg("[xrRazom][rows] rx: unfinished cut dropped (%s, %u chunks)", why, s_peer.received);
    s_peer = PeerRows{};
}

void xrr::worldrows::peer_arm_expected()
{
    s_peer.expected = true;
}

void xrr::worldrows::peer_note_world_create()
{
    if (!s_peer.expected) return;
    s_peer.expected = false;
    if (s_peer.state == RowsState::Ok) return;
    Msg("![xrRazom][rows] WORLD_CREATE without a complete cut (%s, %u/%u chunks) — "
        "the build goes on from the static table",
        state_name(s_peer.state), s_peer.received, u32(s_peer.chunks.size()));
}
