#include "stdafx.h"
#include "xrr_player_manager.h"
#include "xrr_net_rpc.h"
#include "xrr_buf.h"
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
}

xr_string XrrPlayerManager::peer_nickname(u64 netid) const
{
    for (const auto& p : m_peers)
        if (p.netid == netid) return p.nickname;
    return {};
}

// ── ID translation ────────────────────────────────────────────────────────────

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

// ── Targeted sync helpers ─────────────────────────────────────────────────────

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

void XrrPlayerManager::sync_emission_psy(u64 netid, bool is_psy, bool active)
{
    HSteamNetConnection conn = find_conn(m_peers, netid);
    if (conn == k_HSteamNetConnection_Invalid) return;
    XrrWriter w;
    w.w_u64(netid);
    w.w_bool(is_psy);
    w.w_bool(active);
    XrrRpcDispatcher::send_reliable(conn, XrrMsgType::EMISSION_SYNC_WITH, w.buf);
}

bool XrrPlayerManager::has_item(pcstr /*section*/) const
{
    // Phase 3: requires inventory snapshot sync via HELLO payload extension.
    return false;
}

// ── Bulk task builder ─────────────────────────────────────────────────────────

void XrrPlayerManager::begin_bulk_task(u64 netid)
{
    m_bulk_task_netid = netid;
    m_bulk_task_entries.clear();
}

void XrrPlayerManager::add_bulk_task(pcstr task_id, u32 giver_id, u16 stage)
{
    if (task_id)
        m_bulk_task_entries.push_back({ task_id, giver_id, stage });
}

void XrrPlayerManager::flush_bulk_task()
{
    if (m_bulk_task_entries.empty()) return;
    HSteamNetConnection conn = find_conn(m_peers, m_bulk_task_netid);
    if (conn == k_HSteamNetConnection_Invalid)
    {
        m_bulk_task_entries.clear();
        return;
    }
    XrrWriter w;
    w.w_u16(static_cast<u16>(m_bulk_task_entries.size()));
    for (const auto& e : m_bulk_task_entries)
    {
        w.w_str(e.task_id.c_str());
        w.w_u32(e.giver);
        w.w_u16(e.stage);
    }
    XrrRpcDispatcher::send_reliable(conn, XrrMsgType::JOIN_TASK_BULK, w.buf);
    Msg("[xrRazom] FlushBulkTask: %u tasks → peer %llu",
        static_cast<unsigned>(m_bulk_task_entries.size()), m_bulk_task_netid);
    m_bulk_task_entries.clear();
}
