#include "stdafx.h"
#include "xrr_net_health.h"
#include "../core/xrr_engine_bridge.h"
#include "ui_base.h"   // UI().Font() — CGameFont itself comes via stdafx

#include <unordered_map>
#include <algorithm>
#include <iterator>

namespace xrr::nethealth
{
namespace
{
    // ── Tier thresholds ──────────────────────────────────────────────────────
    // Tier 0 = healthy (no indicator). 1..4 map to max_ping_warn_1..4, whose
    // texture alpha ramps 30→64→160→255 — so tier == visible severity.

    // Latency (ms). Below T1 = healthy.
    constexpr int   PING_T1 = 150;
    constexpr int   PING_T2 = 300;
    constexpr int   PING_T3 = 600;
    constexpr int   PING_T4 = 1000;

    // Link quality (fraction of packets arriving, 0..1). Lower = worse.
    constexpr float QUAL_T1 = 0.90f;
    constexpr float QUAL_T2 = 0.70f;
    constexpr float QUAL_T3 = 0.50f;
    constexpr float QUAL_T4 = 0.30f;

    // Stall detection: the symptom we actually care about — link stays "Connected"
    // but reliable traffic stops moving. GNS keeps buffering our outbound reliable
    // bytes; the backlog climbs and never drains. If it stays backed up beyond
    // STALL_MS, force the top tier regardless of the (possibly still-low) ping.
    constexpr int   BACKLOG_BYTES = 2048;   // pending + sent-unacked reliable
    constexpr u32   STALL_MS      = 3000;

    struct ConnState { u32 backlog_since_ms = 0; };
    std::unordered_map<HSteamNetConnection, ConnState> s_conns;

    // Display list, written by evaluate() (main tick) and read by
    // xrr_render_net_health() (CLevel::OnRender). Both run on the primary
    // thread — the engine's secondary thread is the alife update, which never
    // touches this — so plain data is safe; no synchronisation needed. (The
    // nameplates atomic guards a Lua-fed value, a different hazard.)
    struct Entry
    {
        int      tier;
        int      ping;
        bool     stalled;
        string64 label;     // empty → unattributed "CONNECTION:" line (peer side)
    };
    constexpr u32 MAX_ENTRIES = 8;
    Entry s_entries[MAX_ENTRIES];
    u32   s_entry_count = 0;

    int tier_from_ping(int ping)
    {
        if (ping >= PING_T4) return 4;
        if (ping >= PING_T3) return 3;
        if (ping >= PING_T2) return 2;
        if (ping >= PING_T1) return 1;
        return 0;
    }

    int tier_from_quality(float q)
    {
        // Quality can read -1 when not yet measured; ignore until known.
        if (q < 0.0f)     return 0;
        if (q < QUAL_T4)  return 4;
        if (q < QUAL_T3)  return 3;
        if (q < QUAL_T2)  return 2;
        if (q < QUAL_T1)  return 1;
        return 0;
    }

    // Worst tier across one connection, plus whether it's an outright stall.
    int evaluate_conn(HSteamNetConnection conn, int& out_ping, bool& out_stalled)
    {
        auto* sockets = SteamNetworkingSockets();
        if (!sockets) return 0;

        SteamNetConnectionRealTimeStatus_t st{};
        if (sockets->GetConnectionRealTimeStatus(conn, &st, 0, nullptr) != k_EResultOK)
            return 0;

        out_ping = st.m_nPing;

        float qual = st.m_flConnectionQualityLocal;
        if (st.m_flConnectionQualityRemote >= 0.0f)
            qual = (qual < 0.0f) ? st.m_flConnectionQualityRemote
                                 : std::min(qual, st.m_flConnectionQualityRemote);

        int tier = std::max(tier_from_ping(st.m_nPing), tier_from_quality(qual));

        // Reliable backlog stall tracking (per connection).
        const u32 now     = Device.dwTimeGlobal;
        const int backlog = st.m_cbPendingReliable + st.m_cbSentUnackedReliable;
        ConnState& cs = s_conns[conn];
        if (backlog > BACKLOG_BYTES)
        {
            if (cs.backlog_since_ms == 0)
                cs.backlog_since_ms = now;
        }
        else
            cs.backlog_since_ms = 0;

        const bool stalled =
            (cs.backlog_since_ms != 0 && now - cs.backlog_since_ms >= STALL_MS)
            || st.m_eState == k_ESteamNetworkingConnectionState_ProblemDetectedLocally;

        if (stalled)
        {
            tier        = 4;
            out_stalled = true;
        }
        return tier;
    }

}

void evaluate(const xr_vector<WatchedConn>& conns)
{
    s_entry_count = 0;
    for (const WatchedConn& wc : conns)
    {
        if (wc.conn == k_HSteamNetConnection_Invalid) continue;
        int  ping    = 0;
        bool stalled = false;
        int  tier    = evaluate_conn(wc.conn, ping, stalled);
        if (tier <= 0 || s_entry_count >= MAX_ENTRIES) continue;

        Entry& e = s_entries[s_entry_count++];
        e.tier    = tier;
        e.ping    = ping;
        e.stalled = stalled;
        xr_strcpy(e.label, (wc.label && *wc.label) ? wc.label : "");
    }

    // Forget stall state for connections we no longer own (disconnected peers).
    for (auto it = s_conns.begin(); it != s_conns.end(); )
    {
        const bool present = std::find_if(conns.begin(), conns.end(),
            [&](const WatchedConn& wc) { return wc.conn == it->first; }) != conns.end();
        it = present ? std::next(it) : s_conns.erase(it);
    }
}

void clear()
{
    s_conns.clear();
    s_entry_count = 0;
}
}

// Render hook — called from CLevel::OnRender right after xrr_render_nameplates.
// Top-center warning text, one line per problematic connection: the peer sees
// its own host link ("CONNECTION: 1002 ms"), the host sees each affected peer
// by name ("kulya: 1002 ms") — one name lit = that peer's problem, all names
// lit = the host's own uplink. Severity-colored, blinking at the top tier.
// Never touches GNS or Lua from the render slot.
void xrr_render_net_health()
{
    using namespace xrr::nethealth;

    if (s_entry_count == 0) return;

    CGameFont* font = UI().Font().pFontGraffiti22Russian;
    if (!font) return;

    static const u32 tier_colors[5] = {
        0,
        0xB4EE9B17,   // t1: vanilla warn orange, slightly translucent
        0xFFEE9B17,   // t2: warn orange, full
        0xFFE06A19,   // t3: deep orange
        0xFFE03A2A,   // t4: red
    };

    // Top tier blinks (2 Hz, 70% duty) — sustained outage must not fade into
    // the scenery the way a static element does. One phase for all lines so a
    // multi-peer outage flashes as a block, not a shimmer.
    const float phase   = Device.fTimeGlobal * 2.0f;
    const bool  blanked = (phase - int(phase)) > 0.7f;

    const float x      = float(Device.dwWidth) * 0.5f;
    float       y      = float(Device.dwHeight) * 0.08f;
    const float line_h = font->GetHeight() * 1.1f;

    for (u32 i = 0; i < s_entry_count; ++i)
    {
        const Entry& e = s_entries[i];
        if (e.tier >= 4 && blanked) { y += line_h; continue; }

        string128 buf;
        pcstr who = e.label[0] ? e.label : "CONNECTION";
        if (e.stalled)
            xr_sprintf(buf, "%s: NO RESPONSE", who);
        else
            xr_sprintf(buf, "%s: %d ms", who, e.ping);

        font->SetAligment(CGameFont::alCenter);
        font->SetColor(tier_colors[e.tier]);
        font->Out(x, y, "%s", buf);
        y += line_h;
    }
}
