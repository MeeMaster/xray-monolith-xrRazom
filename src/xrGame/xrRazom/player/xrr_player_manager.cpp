#include "stdafx.h"
#include "pch_script.h"
#include "xrr_player_manager.h"
#include "../sync/xrr_join_sync.h"
#include "../sync/xrr_squad_sync.h"
#include "../net/xrr_net_rpc.h"
#include "../core/xrr_buf.h"
#include <algorithm>

// ── Peer registry ─────────────────────────────────────────────────────────────

void XrrPlayerManager::add_peer(u64 netid, HSteamNetConnection conn, pcstr nickname)
{
    m_peers.push_back({ netid, conn, nickname ? nickname : "" });
}

void XrrPlayerManager::remove_peer(u64 netid)
{
    auto it = std::find_if(m_peers.begin(), m_peers.end(),
                           [netid](const PeerInfo& p) { return p.netid == netid; });
    if (it != m_peers.end())
        m_peers.erase(it);

    auto rit = std::find(m_ready_peers.begin(), m_ready_peers.end(), netid);
    if (rit != m_ready_peers.end())
        m_ready_peers.erase(rit);
}

void XrrPlayerManager::rename_peer(u64 netid, pcstr new_nickname)
{
    if (!new_nickname || !new_nickname[0]) return;
    for (auto& p : m_peers)
        if (p.netid == netid) { p.nickname = new_nickname; return; }
}

xr_string XrrPlayerManager::peer_nickname(u64 netid) const
{
    for (const auto& p : m_peers)
        if (p.netid == netid) return p.nickname;
    return {};
}

xr_string XrrPlayerManager::peer_nickname_by_conn(HSteamNetConnection conn) const
{
    for (const auto& p : m_peers)
        if (p.conn == conn) return p.nickname;
    return {};
}

u64 XrrPlayerManager::netid_by_conn(HSteamNetConnection conn) const
{
    for (const auto& p : m_peers)
        if (p.conn == conn) return p.netid;
    return 0;
}

// ── ID translation ─────────────────────────────────────────────────────────────

void XrrPlayerManager::register_id(u16 server_id, u16 local_id)
{
    m_id_table.push_back({ server_id, local_id });
}

void XrrPlayerManager::unregister_server_id(u16 server_id)
{
    auto it = std::find_if(m_id_table.begin(), m_id_table.end(),
                           [server_id](const IdPair& p) { return p.server_id == server_id; });
    if (it != m_id_table.end())
        m_id_table.erase(it);
}

u16 XrrPlayerManager::local_id(u16 server_id) const
{
    for (const auto& p : m_id_table)
        if (p.server_id == server_id) return p.local_id;
    return 0xFFFF;
}

u16 XrrPlayerManager::server_id(u16 local_id) const
{
    for (const auto& p : m_id_table)
        if (p.local_id == local_id) return p.server_id;
    return 0xFFFF;
}

// ── Targeted in-session sync ──────────────────────────────────────────────────

static HSteamNetConnection find_conn(const xr_vector<XrrPlayerManager::PeerInfo>& peers, u64 netid)
{
    for (const auto& p : peers)
        if (p.netid == netid) return p.conn;
    return k_HSteamNetConnection_Invalid;
}

void XrrPlayerManager::sync_task_with(u64 netid, pcstr task, u32 giver_id, u16 stage)
{
    HSteamNetConnection conn = find_conn(m_peers, netid);
    if (conn == k_HSteamNetConnection_Invalid) return;
    XrrWriter w;
    w.w_u64(netid);
    w.w_str(task);
    w.w_u32(giver_id);
    w.w_u16(stage);
    XrrRpcDispatcher::send_reliable(conn, XrrMsgType::TASK_SYNC_WITH, w.buf);
}

// ── Join-time sync ────────────────────────────────────────────────────────────

bool XrrPlayerManager::sync_join_all(u64 netid, lua_State* L)
{
    for (u64 id : m_ready_peers)
        if (id == netid) return false;

    m_ready_peers.push_back(netid);

    HSteamNetConnection conn = find_conn(m_peers, netid);
    if (conn == k_HSteamNetConnection_Invalid) return true;

    // Phase A — peer's first-update body reads these (info portions, pstor,
    // and map spots feed pda.fill_primary_objects / dialog state).
    // Sent before the gate-open sentinel so peer can run actor_on_first_update
    // against fully-populated state.
    XrrJoinSync::info_portions(conn, netid);
    XrrJoinSync::tasks        (conn, netid, L);
    XrrJoinSync::actor_pstor  (conn, netid, L);
    XrrJoinSync::role_markers (conn, netid, L);

    // Gate-open sentinel: empty payload, marks end of Phase A.
    Msg("[xrRazom] HOST: sending JOIN_PRE_COMPLETE to peer %llu", netid);
    XrrRpcDispatcher::send_reliable(conn, XrrMsgType::JOIN_PRE_COMPLETE, xr_vector<u8>{});

    // Phase B — streams into a running world after the peer's first-update
    // gate has opened. These touch global tables and alife objects but do not
    // feed first_update.
    // Dead-statics reconcile FIRST (Wave 2 Stage 0.5): frees the ghost-static
    // ids before the sweeps below try to adopt into them (same reliable
    // stream → processed in order; the handler releases synchronously).
    XrrJoinSync::static_live_set(conn, netid);
    XrrJoinSync::difficulty    (conn, netid, L);
    XrrJoinSync::entities     (conn, netid, L);
    XrrJoinSync::time_sync    (conn, netid);
    XrrJoinSync::weather_sync (conn, netid);
    // After time_sync: the peer's clock is fast-forwarded, so emission() can
    // reconstruct inited_time = now − elapsed and resume a mid-surge in phase.
    XrrJoinSync::emission     (conn, netid, L);
    XrrJoinSync::stash_spots    (conn, netid, L);
    // Squad registry: full snapshot on first join, delta-only catch-up on a
    // level-transition re-join (Phase B — peer-local state, doesn't feed the
    // first-update gate; replaces the retired faction_spots emit).
    XrrSquadSync::emit_join_bulk(conn, netid);
    XrrJoinSync::interactables  (conn, netid, L);
    XrrJoinSync::anomaly_zones  (conn, netid, L);
    XrrJoinSync::torrid_zones   (conn, netid);
    XrrJoinSync::containers     (conn, netid);
    XrrJoinSync::traders        (conn, netid);
    XrrJoinSync::world_items       (conn, netid);
    XrrJoinSync::explosives_auth   (conn, netid);
    XrrJoinSync::world_objects_auth(conn, netid);
    XrrJoinSync::helis             (conn, netid);
    XrrJoinSync::artifact_paths    (conn, netid, L);
    XrrJoinSync::destroyed_objects  (conn, netid);
    XrrJoinSync::physics_objects    (conn, netid);
    XrrJoinSync::telekinesis_objects(conn, netid);
    XrrJoinSync::achievements       (conn, netid, L);
    XrrJoinSync::routes             (conn, netid, L);
    XrrJoinSync::encyclopedia       (conn, netid, L);
    return true;
}

bool XrrPlayerManager::is_ready(u64 netid) const
{
    for (u64 id : m_ready_peers)
        if (id == netid) return true;
    return false;
}

void XrrPlayerManager::clear_ready(u64 netid)
{
    auto it = std::find(m_ready_peers.begin(), m_ready_peers.end(), netid);
    if (it != m_ready_peers.end())
        m_ready_peers.erase(it);
}

void XrrPlayerManager::reset()
{
    m_peers.clear();
    m_ready_peers.clear();
    m_id_table.clear();
}
