#include "stdafx.h"
#include "pch_script.h"

#include "xrr_player_roster.h"
#include "xrr_peer_data.h"
#include "xrr_player_manager.h"

#include "../core/xrr_buf.h"
#include "../net/xrr_net_manager.h"

#include "Level.h"
#include "map_manager.h"
#include "map_location.h"
#include "map_spot.h"
#include "map_marks.h"

namespace {

constexpr u8 PALETTE_SIZE = u8(CMapMarkManager::palette_size);

struct RosterEntry { u64 netid; u8 index; };

// The table last sent (host) or received (peer); read every frame by the tint.
xr_vector<RosterEntry> s_table;

// A connected player's index is taken; an offline one's is kept for its rejoin unless
// nothing else is free. Index 0 is the host's.
void assign(XrrNetManager* mgr, PeerPlayerData& pd)
{
    bool taken[PALETTE_SIZE] = {};
    bool reserved[PALETTE_SIZE] = {};
    taken[0] = true;
    for (const auto& kv : mgr->peer_db())
    {
        const PeerPlayerData& other = kv.second;
        if (&other == &pd || other.palette_index >= PALETTE_SIZE)
            continue;
        (other.connected ? taken : reserved)[other.palette_index] = true;
    }
    if (pd.palette_index < PALETTE_SIZE && !taken[pd.palette_index])
        return;
    for (int honour_reserved = 1; honour_reserved >= 0; --honour_reserved)
        for (u8 i = 1; i < PALETTE_SIZE; ++i)
            if (!taken[i] && !(honour_reserved && reserved[i]))
            {
                pd.palette_index = i;
                return;
            }
}

void send_table(XrrNetManager* mgr)
{
    s_table.clear();
    s_table.push_back({ mgr->get_my_snetid(), 0 });
    XrrPlayerManager* pm = mgr->get_player_manager();
    for (const auto& p : pm->peers())
    {
        const PeerPlayerData* pd = mgr->peer_db().find(pm->peer_nickname(p.netid).c_str());
        if (pd && pd->palette_index < PALETTE_SIZE)
            s_table.push_back({ p.netid, pd->palette_index });
    }

    XrrWriter w;
    w.w_u8(u8(s_table.size()));
    for (const RosterEntry& e : s_table)
    {
        w.w_u64(e.netid);
        w.w_u8(e.index);
    }
    mgr->send_rpc_all(XrrMsgType::PLAYER_ROSTER, w.buf);
}

} // namespace

u8 xrr_player_palette_index(u64 netid)
{
    if (netid == 0)
        return 0;
    for (const RosterEntry& e : s_table)
        if (e.netid == netid)
            return e.index;
    return XRR_PALETTE_NONE;
}

u32 xrr_player_color(u64 netid)
{
    const u8 i = xrr_player_palette_index(netid);
    return i < PALETTE_SIZE ? CMapMarkManager::palette[i] : 0;
}

void xrr_player_roster_on_join(XrrNetManager* mgr, u64 netid)
{
    XrrPlayerManager* pm = mgr->get_player_manager();
    if (PeerPlayerData* pd = mgr->peer_db().find(pm->peer_nickname(netid).c_str()))
        assign(mgr, *pd);
    send_table(mgr);
}

void xrr_player_roster_receive(XrrReader& rd)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || mgr->is_host())
        return;

    const u8 count = rd.r_u8();
    xr_vector<RosterEntry> table(count);
    for (RosterEntry& e : table)
    {
        e.netid = rd.r_u64();
        e.index = rd.r_u8();
    }
    if (!rd.good())
    {
        Msg("![xrRazom][Roster] dropped: malformed table");
        return;
    }
    s_table.swap(table);
}

void xrr_player_roster_reset()
{
    s_table.clear();
}

void xrr_player_roster_tint_arrows(XrrNetManager* mgr)
{
    if (!g_pGameLevel || !mgr->is_session_active())
        return;

    static const shared_str spot_type("xrr_player_location");
    CMapManager& mm = Level().MapManager();
    for (const auto& kv : mgr->dummies().netid_to_client())
    {
        const u32 argb = xrr_player_color(kv.first);
        if (CMapLocation* ml = argb ? mm.GetMapLocation(spot_type, kv.second) : nullptr)
            xrr_tint_map_location(ml, argb);
    }
}

void xrr_tint_map_location(CMapLocation* ml, u32 argb)
{
    CMapSpot* spots[] = { ml->LevelMapSpotNC(), ml->MiniMapSpotNC(), ml->complex_spot() };
    for (CMapSpot* s : spots)
        if (s)
            s->SetTextureColor(argb);
}
