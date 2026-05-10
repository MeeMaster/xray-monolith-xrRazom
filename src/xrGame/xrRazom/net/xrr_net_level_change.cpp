#include "stdafx.h"
#include "pch_script.h"
#include "xrr_net_manager.h"
#include "../core/xrr_buf.h"
#include "../player/xrr_player_sync.h"
#include "../sync/xrr_trade_sync.h"
#include "../sync/xrr_npc_lock.h"
#include "../sync/xrr_destroyable_sync.h"
#include "../sync/xrr_artifact_sync.h"
#include "../sync/xrr_world_items.h"
#include "ai_space.h"
#include "game_graph.h"
#include "Level.h"
#include <cmath>

// ── Per-level sync cache clear ───────────────────────────────────────────────
// Reusable between on_host_level_change (host) and handle_load_level (peer).
// Does NOT touch mirrors, dummy maps, or broadcast state — callers handle
// those separately (clear_player_dummy_maps, collect_stale_mirrors, etc.).

void XrrNetManager::clear_level_sync_state()
{
    m_synced_containers.clear();
    m_pending_inventories.clear();
    m_pending_npc_lock_host_id  = 0;
    m_pending_npc_lock_local_id = u16(-1);
    m_online_bulk.reset();
    xrr_trade_sync_clear();
    xrr_npc_lock_clear();
    xrr_destroyed_clear();
    xrr_artifact_sync_clear();
    xrr_world_items_reset_maps();
}

// ── Host-initiated level transition ──────────────────────────────────────────
// Called from CALifeUpdateManager::change_level() BEFORE the engine unloads
// the current level. Broadcasts LOAD_LEVEL to every peer, collects stale proxy
// host IDs for post-load cleanup, and resets per-level broadcast state.

void XrrNetManager::on_host_level_change(u16 target_gvid, u32 target_lvid,
                                         const Fvector& target_pos)
{
    if (!m_is_host || m_players.peers().empty())
        return;

    // Resolve level name from game vertex.
    const CGameGraph::CVertex* gv = ai().game_graph().vertex(target_gvid);
    LPCSTR level_name = *ai().game_graph().header().level(gv->level_id()).name();

    Msg("[xrRazom] Host level change -> %s.  Broadcasting LOAD_LEVEL to %u peers.",
        level_name, (u32)m_players.peers().size());

    // ── 1. Broadcast LOAD_LEVEL to each peer (with slight XZ spread) ─────────

    int peer_idx = 0;
    for (const auto& peer : m_players.peers())
    {
        xr_string nick = m_players.peer_nickname(peer.netid);
        PeerPlayerData* pd = m_peer_db.find(nick.c_str());
        pcstr faction = (pd && !pd->faction.empty()) ? pd->faction.c_str() : "";

        if (pd)
            pd->last_level = level_name;

        const float angle = peer_idx * 2.09f;  // ~120° apart
        const float ox    = std::cos(angle) * 1.5f;
        const float oz    = std::sin(angle) * 1.5f;

        // Mid-session: peer's inventory survives ChangeLevel() via autosave.
        // Pass nullptr to skip the inventory bundle (only needed for reconnect).
        send_load_level(peer.netid, level_name, target_lvid, target_gvid,
                        target_pos.x + ox, target_pos.y, target_pos.z + oz,
                        faction, nullptr);
        ++peer_idx;
    }

    // ── 2. Collect stale proxy host IDs for deferred alife release ────────────

    m_stale_proxy_host_ids.clear();
    for (const auto& peer : m_players.peers())
    {
        u32 hid = player_dummy_host_id(peer.netid);
        if (hid != 0)
            m_stale_proxy_host_ids.push_back(hid);
    }

    // ── 3. Clear level-specific tracking state ────────────────────────────────

    clear_player_dummy_maps();
    collect_stale_mirrors();
    m_mirrors.clear();
    clear_level_sync_state();

    // ── 4. Allow sync_join_all to re-run on the new level's CLIENT_READY ──────

    for (const auto& peer : m_players.peers())
        m_players.clear_ready(peer.netid);

    // ── 5. Reset broadcast state (host never calls set_game_loaded(false)
    //       during its own transition — this is the only place). ───────────────

    m_game_loaded = false;
    m_ai_broadcast.reset();
    m_phys_broadcast.reset();
    xrr_player_sync_reset();

    Msg("[xrRazom] Host level change: broadcast done, state reset for %s.", level_name);
}

// ── Peer-initiated level transition ─────────────────────────────────────────
// Peer → host: forward level-changer target to the host so it can initiate
// a group transition via the normal on_host_level_change path.

void XrrNetManager::send_peer_level_request(u16 gvid, u32 lvid,
                                             const Fvector& pos, const Fvector& angles)
{
    XrrWriter w;
    w.w_u16(gvid);
    w.w_u32(lvid);
    w.w_f32(pos.x);
    w.w_f32(pos.y);
    w.w_f32(pos.z);
    w.w_f32(angles.x);
    w.w_f32(angles.y);
    w.w_f32(angles.z);
    send_to_host_reliable(XrrMsgType::PEER_LEVEL_REQUEST, w.buf);

    const CGameGraph::CVertex* gv = ai().game_graph().vertex(gvid);
    LPCSTR level_name = *ai().game_graph().header().level(gv->level_id()).name();
    Msg("[xrRazom] Sent PEER_LEVEL_REQUEST to host: level=%s gvid=%u lvid=%u",
        level_name, (u32)gvid, lvid);
}

// Host-side: inject M_CHANGE_LEVEL into the local engine pipeline so the
// existing on_host_level_change hook fires naturally.

void XrrNetManager::handle_peer_level_request(u16 gvid, u32 lvid,
                                               const Fvector& pos, const Fvector& angles)
{
    if (!m_is_host) return;

    const CGameGraph::CVertex* gv = ai().game_graph().vertex(gvid);
    LPCSTR level_name = *ai().game_graph().header().level(gv->level_id()).name();
    Msg("[xrRazom] Received PEER_LEVEL_REQUEST: level=%s gvid=%u lvid=%u — injecting M_CHANGE_LEVEL.",
        level_name, (u32)gvid, lvid);

    GameGraph::_GRAPH_ID gid = static_cast<GameGraph::_GRAPH_ID>(gvid);
    NET_Packet p;
    p.w_begin(M_CHANGE_LEVEL);
    p.w(&gid, sizeof(gid));
    p.w(&lvid, sizeof(lvid));
    p.w_vec3(pos);
    p.w_vec3(angles);
    Level().Send(p, net_flags(TRUE));
}
