#include "stdafx.h"
#include "pch_script.h"
#include "xrr_peer_pstor.h"
#include "xrr_pstor_serialize.h"
#include "xrr_pstor_essentials.h"
#include "../net/xrr_net_manager.h"
#include "../net/xrr_net_rpc.h"
#include "../player/xrr_player_manager.h"
#include "../player/xrr_peer_db.h"
#include "../core/xrr_lua_call.h"
#include "../ai/xrr_ai_broadcast.h"   // XRR_BULK_CHUNK_BYTES
#include <map>
#include <cstring>

namespace
{

constexpr u32 REPORT_PERIOD_MS = 5000;

// Session state (file-static, reset by xrr_peer_pstor_reset). Baseline maps
// key → last-reported PSTOR bytes; the reporter stays disarmed until the join
// RESTORE seeds it (§5.6 — a fresh VM's first diff must never read as a mass
// delete of the peer's own PeerDb keys).
bool s_armed = false;
u32  s_next_report_ms = 0;
u32  s_restore_applied = 0;
std::map<xr_string, xr_vector<u8>> s_baseline;

using ByteMap = std::map<xr_string, xr_vector<u8>>;

// Serialize every capturable actor-pstor key: non-essential, string-keyed,
// codec-representable, within caps. Essentials are excluded wholesale — the
// host redelivers them every join; own-only task-field capture arrives with
// the merge-apply stage. A key over the value cap keeps its previous baseline
// bytes (the host's stored copy stays the last good value) instead of reading
// as a delete.
bool snapshot_capturable(lua_State* L, ByteMap& out, u32& over_cap)
{
    if (!xrr_lua_collect_table(L, "xrr_get_actor_pstor", "PeerPstor: xrr_get_actor_pstor()"))
        return false;

    lua_pushnil(L);
    while (lua_next(L, -2) != 0)
    {
        if (lua_isstring(L, -2))
        {
            size_t klen = 0;
            const char* key = lua_tolstring(L, -2, &klen);
            const int vt = lua_type(L, -1);
            if (vt != LUA_TFUNCTION && vt != LUA_TUSERDATA && vt != LUA_TTHREAD
                && klen > 0
                && !XrrPstorEssentials::is_essential(key, klen, L))
            {
                xr_string k(key, klen);
                if (klen > XRR_PEER_PSTOR_KEY_MAX || out.size() >= XRR_PEER_PSTOR_COUNT_MAX)
                {
                    ++over_cap;
                }
                else
                {
                    XrrWriter w;
                    pstor_write_value(w, L, -1, 3);
                    if (w.buf.size() > XRR_PEER_PSTOR_VALUE_MAX)
                    {
                        ++over_cap;
                        auto prev = s_baseline.find(k);
                        if (prev != s_baseline.end())
                            out.emplace(std::move(k), prev->second);
                    }
                    else
                        out.emplace(std::move(k), std::move(w.buf));
                }
            }
        }
        lua_pop(L, 1);
    }
    lua_pop(L, 1);  // pstor table
    return true;
}

void send_delta_chunk(XrrNetManager* mgr, XrrWriter& w, size_t count_off, u16& count)
{
    if (count == 0) return;
    pstor_patch_u16(w.buf, count_off, count);
    mgr->send_to_host_reliable(XrrMsgType::PEER_PSTOR, w.buf);
    w.buf.clear();
    w.w_u8(XRR_PSTOR_DELTA);
    w.w_u16(0);
    count = 0;
}

void report(XrrNetManager* mgr, lua_State* L, pcstr reason)
{
    ByteMap now;
    u32 over_cap = 0;
    if (!snapshot_capturable(L, now, over_cap))
        return;

    XrrWriter w;
    w.w_u8(XRR_PSTOR_DELTA);
    const size_t count_off = 1;
    w.w_u16(0);
    u16 count = 0;
    u32 changed = 0, deleted = 0, bytes = 0;

    for (const auto& kv : now)
    {
        auto it = s_baseline.find(kv.first);
        if (it != s_baseline.end() && it->second == kv.second) continue;
        w.w_str(kv.first.c_str());
        w.w_u16(static_cast<u16>(kv.second.size()));
        w.buf.insert(w.buf.end(), kv.second.begin(), kv.second.end());
        bytes += static_cast<u32>(kv.second.size());
        ++changed; ++count;
        if (w.buf.size() > XRR_BULK_CHUNK_BYTES - 256)
            send_delta_chunk(mgr, w, count_off, count);
    }
    for (const auto& kv : s_baseline)
    {
        if (now.count(kv.first)) continue;
        w.w_str(kv.first.c_str());
        w.w_u16(0);
        ++deleted; ++count;
        if (w.buf.size() > XRR_BULK_CHUNK_BYTES - 256)
            send_delta_chunk(mgr, w, count_off, count);
    }
    send_delta_chunk(mgr, w, count_off, count);

    if (changed || deleted || over_cap)
        Msg("[xrRazom][PeerPstor] report(%s): %u keys, %u deleted (%u B)%s",
            reason, changed, deleted, bytes, over_cap ? " — some keys over cap, dropped" : "");
    if (over_cap)
        Msg("![xrRazom][PeerPstor] %u key(s) over cap at capture — not reported", over_cap);

    s_baseline = std::move(now);
}

// ── Host side: store a peer's delta ──────────────────────────────────────────

void handle_delta(XrrNetManager* mgr, XrrReader& rd, HSteamNetConnection sender)
{
    const u64 netid = mgr->get_player_manager()->netid_by_conn(sender);
    if (netid == 0) return;
    const xr_string nick = mgr->get_player_manager()->peer_nickname(netid);
    PeerPlayerData* pd = mgr->peer_db().find(nick.c_str());
    if (!pd) return;

    const u16 count = rd.r_u16();
    u16 stored = 0, erased = 0;
    for (u16 i = 0; i < count && rd.good(); ++i)
    {
        XrrStrView key = rd.r_str();
        const u16 len = rd.r_u16();
        if (!rd.good() || key.len == 0 || key.len > XRR_PEER_PSTOR_KEY_MAX
            || len > XRR_PEER_PSTOR_VALUE_MAX)
        {
            Msg("![xrRazom][PeerPstor] %s: malformed entry (key=%u len=%u) — chunk dropped",
                pd->nickname.c_str(), key.len, len);
            return;
        }
        xr_string k(key.ptr, key.len);
        if (len == 0)
        {
            erased += pd->pstor.erase(k) ? 1 : 0;
            continue;
        }
        xr_vector<u8> value(len);
        rd.r_raw(value.data(), len);
        if (!rd.good()) return;

        if (!pd->pstor.count(k) && pd->pstor.size() >= XRR_PEER_PSTOR_COUNT_MAX)
        {
            Msg("![xrRazom][PeerPstor] %s: key '%s' over count cap — dropped",
                pd->nickname.c_str(), k.c_str());
            continue;
        }
        u32 total = static_cast<u32>(len);
        for (const auto& kv : pd->pstor)
            if (kv.first != k) total += static_cast<u32>(kv.second.size());
        if (total > XRR_PEER_PSTOR_TOTAL_MAX)
        {
            Msg("![xrRazom][PeerPstor] %s: key '%s' over bucket cap — dropped",
                pd->nickname.c_str(), k.c_str());
            continue;
        }
        pd->pstor[std::move(k)] = std::move(value);
        ++stored;
    }
    if (stored || erased)
        Msg("[xrRazom][PeerPstor] %s: stored %u keys, %u deleted (%u held)",
            pd->nickname.c_str(), stored, erased, static_cast<u32>(pd->pstor.size()));
}

// ── Peer side: apply the RESTORE, seed the baseline, arm on terminator ───────

void handle_restore(XrrReader& rd, lua_State* L)
{
    const u16 count = rd.r_u16();
    if (count == 0)
    {
        s_armed = true;
        s_next_report_ms = 0;
        Msg("[xrRazom][PeerPstor] restore: applied %u keys — reporter armed", s_restore_applied);
        s_restore_applied = 0;
        return;
    }

    for (u16 i = 0; i < count && rd.good(); ++i)
    {
        XrrStrView key = rd.r_str();
        const u16 len = rd.r_u16();
        if (!rd.good() || key.len == 0 || len == 0) return;

        xr_vector<u8> value(len);
        rd.r_raw(value.data(), len);
        if (!rd.good()) return;

        // Seed the baseline with the host's exact bytes — APPLIED keys only. A
        // key that failed to apply (no actor yet) must not enter the baseline:
        // absent from the live pstor, it would diff as a delete and erase the
        // host's stored copy. Unseeded, it is simply retried next rejoin.
        // (First re-serialize of a table value may differ in field order and
        // emit one spurious idempotent delta; the baseline self-corrects.)
        XrrReader vr(value.data(), static_cast<u32>(value.size()));
        if (L && pstor_apply_actor_var(L, key.ptr, key.len, vr))
        {
            ++s_restore_applied;
            s_baseline[xr_string(key.ptr, key.len)] = std::move(value);
        }
    }
}

} // namespace

// ── Public entry points ──────────────────────────────────────────────────────

void xrr_peer_pstor_tick(XrrNetManager* mgr, lua_State* L)
{
    if (!mgr || mgr->is_host() || !s_armed || !L) return;
    const u32 now = Device.dwTimeGlobal;
    if (now < s_next_report_ms) return;
    s_next_report_ms = now + REPORT_PERIOD_MS;
    report(mgr, L, "tick");
}

void xrr_peer_pstor_flush(XrrNetManager* mgr, lua_State* L, pcstr reason)
{
    if (!mgr || mgr->is_host() || !s_armed || !L) return;
    report(mgr, L, reason);
}

void xrr_peer_pstor_on_level_change(lua_State* L)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || mgr->is_host()) return;
    xrr_peer_pstor_flush(mgr, L, "level change");
    // Disarmed until the rejoin's RESTORE re-seeds the baseline — the fresh
    // VM's near-empty pstor must never diff as a mass delete.
    s_armed = false;
    s_baseline.clear();
    s_restore_applied = 0;
}

void xrr_peer_pstor_handle(XrrReader& rd, HSteamNetConnection sender, lua_State* L)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr) return;

    const u8 sub = rd.r_u8();
    if (!rd.good()) return;

    if (sub == XRR_PSTOR_DELTA && mgr->is_host())
        handle_delta(mgr, rd, sender);
    else if (sub == XRR_PSTOR_RESTORE && !mgr->is_host())
        handle_restore(rd, L);
}

void xrr_peer_pstor_send_restore(HSteamNetConnection conn, u64 netid)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host()) return;
    const xr_string nick = mgr->get_player_manager()->peer_nickname(netid);
    const PeerPlayerData* pd = mgr->peer_db().find(nick.c_str());

    XrrWriter w;
    w.w_u8(XRR_PSTOR_RESTORE);
    w.w_u16(0);
    u16 count = 0;
    u32 chunks = 0, total = 0;

    if (pd)
    {
        for (const auto& kv : pd->pstor)
        {
            w.w_str(kv.first.c_str());
            w.w_u16(static_cast<u16>(kv.second.size()));
            w.buf.insert(w.buf.end(), kv.second.begin(), kv.second.end());
            ++count; ++total;
            if (w.buf.size() > XRR_BULK_CHUNK_BYTES - 256)
            {
                pstor_patch_u16(w.buf, 1, count);
                XrrRpcDispatcher::send_reliable(conn, XrrMsgType::PEER_PSTOR, w.buf);
                w.buf.clear();
                w.w_u8(XRR_PSTOR_RESTORE);
                w.w_u16(0);
                count = 0;
                ++chunks;
            }
        }
    }
    if (count)
    {
        pstor_patch_u16(w.buf, 1, count);
        XrrRpcDispatcher::send_reliable(conn, XrrMsgType::PEER_PSTOR, w.buf);
        w.buf.clear();
        w.w_u8(XRR_PSTOR_RESTORE);
        w.w_u16(0);
        ++chunks;
    }
    // Terminator — always, even for an empty bucket, so the reporter arms.
    XrrRpcDispatcher::send_reliable(conn, XrrMsgType::PEER_PSTOR, w.buf);

    if (total)
        Msg("[xrRazom][PeerPstor] restore → %s: %u keys (%u chunks)",
            nick.c_str(), total, chunks);
}

void xrr_peer_pstor_reset()
{
    s_armed = false;
    s_next_report_ms = 0;
    s_restore_applied = 0;
    s_baseline.clear();
}
