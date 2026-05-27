#include "stdafx.h"
#include "pch_script.h"
#include "xrr_net_manager.h"
#include "../core/xrr_buf.h"
#include "../player/xrr_player_sync.h"
#include "../sync/xrr_trade_sync.h"
#include "../sync/xrr_npc_lock.h"
#include "../sync/xrr_container_sync.h"
#include "../sync/xrr_destroyable_sync.h"
#include "../sync/xrr_artifact_sync.h"
#include "../sync/xrr_world_items.h"
#include "../sync/xrr_world_objects.h"
#include "../sync/xrr_physics_sync.h"
#include "../sync/xrr_heli_sync.h"
#include "ai_space.h"
#include "game_graph.h"
#include "Level.h"
#include "saved_game_wrapper.h"
#include <cmath>

// ── Per-level sync cache clear ───────────────────────────────────────────────
// Reusable between on_host_level_change (host) and handle_load_level (peer).
// Does NOT touch mirrors, dummy maps, or broadcast state — callers handle
// those separately (m_mirrors.clear, clear_player_dummy_maps, etc.).

void XrrNetManager::clear_level_sync_state()
{
    xrr_clear_synced_containers();
    m_npc_inv_queue.clear();
    xrr_clear_pending_npc_lock();
    m_online_bulk.reset();
    xrr_trade_sync_clear();
    xrr_npc_lock_clear();
    xrr_destroyed_clear();
    xrr_artifact_sync_clear();
    xrr_world_items_reset_maps();   // clears shared mirror map (no entity release)
    xrr_world_objects_reset_maps(); // drops world-object accumulator + fixup queue
    xrr_physics_sync_reset();
    xrr_heli_sync_reset();          // drops heli registry + snapshots + pending events
}

void XrrNetManager::reset_level_state()
{
    // Mirror NPCs are not collected for deferred release: they spawn
    // flCanSave=FALSE (never serialized, so the cross-level autosave reload
    // resurrects none) and the engine's net_Stop/Unload destroys the live
    // CObjects for free. m_mirrors.clear() just drops the peer-side registry +
    // detaches tracked weapons/torches/props.
    m_mirrors.clear();
    clear_player_dummy_maps();
    clear_level_sync_state();
    clear_pending_restore();

    // Peer load-screen hold: re-arm closed for the level we're entering. The
    // cross-level branch in handle_load_level re-sets m_pending_world_sync after
    // this; the host's broadcast-settle fields are intentionally left untouched
    // (on_host_level_change manages them).
    m_pending_world_sync = false;
    m_join_bulk_received = false;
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

    // A same-level ChangeLevel (e.g. a debug PDA teleport the engine promotes
    // to a transition) re-spawns the peer's actor EMPTY.  A cross-level change
    // instead reloads the peer's autosave, so the actor comes back with its
    // inventory intact.  Ship the inventory bundle ONLY on a same-level change
    // — the peer applies it as an additive reconciliation.  Sending it
    // cross-level would race the engine's own inventory reload and could spawn
    // duplicates.
    const bool same_level =
        g_pGameLevel && (0 == xr_strcmp(level_name, Level().name().c_str()));

    // ── 1. Broadcast LOAD_LEVEL to each peer (with slight XZ spread) ─────────

    int peer_idx = 0;
    for (const auto& peer : m_players.peers())
    {
        xr_string nick = m_players.peer_nickname(peer.netid);
        PeerPlayerData* pd = m_peer_db.find(nick.c_str());
        pcstr faction = (pd && !pd->faction.empty()) ? pd->faction.c_str() : "";

        if (pd)
        {
            pd->last_level = level_name;
            // Keep last_pos in sync with last_level: the autosave fired by
            // change_level() runs before peer can send PLAYER_STATE from the
            // new level, so without this the sidecar pairs the new level
            // with stale old-level coords -> peer reloads under the map.
            pd->last_pos   = target_pos;
        }

        const float angle = peer_idx * 2.09f;  // ~120° apart
        const float ox    = std::cos(angle) * 1.5f;
        const float oz    = std::sin(angle) * 1.5f;

        // Same-level -> actor respawns empty, send the bundle for refill.
        // Cross-level -> engine restores inventory; skip to avoid duplication.
        send_load_level(peer.netid, level_name, target_lvid, target_gvid,
                        target_pos.x + ox, target_pos.y, target_pos.z + oz,
                        faction, same_level ? pd : nullptr);
        ++peer_idx;
    }

    // ── 2. Collect stale proxy host IDs for deferred alife release ────────────

    m_stale_cleanup.clear_proxies();
    for (const auto& peer : m_players.peers())
    {
        u32 hid = player_dummy_host_id(peer.netid);
        if (hid != 0)
            m_stale_cleanup.add_proxy(hid);
    }

    // ── 3. Clear level-specific tracking state ────────────────────────────────

    reset_level_state();

    // ── 4. Allow sync_join_all to re-run on the new level's CLIENT_READY ──────

    for (const auto& peer : m_players.peers())
        m_players.clear_ready(peer.netid);

    // ── 5. Reset broadcast state (host never calls set_game_loaded(false)
    //       during its own transition — this is the only place). ───────────────

    m_game_loaded = false;
    m_ai_broadcast.reset();
    m_phys_broadcast.reset();
    xrr_player_sync_reset();

    // Mark a transition in progress so set_game_loaded(true) arms the broadcast
    // settle when the host's new level goes live (distinguishes transition from
    // initial join). Close the gate now; set_game_loaded re-arms the deadline.
    m_host_post_transition = true;
    m_broadcast_resume_at  = 0;

    Msg("[xrRazom] Host level change: broadcast done, state reset for %s.", level_name);
}

// ── Host in-game save load ──────────────────────────────────────────────────
// Called from Level_network_messages.cpp before M_LOAD_GAME / M_RELOAD_GAME
// processing. Loads the target save's .xrr_peers sidecar, sends LOAD_LEVEL
// (with inventory) to peers that exist in the sidecar, sends SESSION_RESET
// (reason=1) to peers without data, and resets all level-specific state.

void XrrNetManager::on_host_save_load(pcstr save_name)
{
    if (!m_is_host || m_players.peers().empty())
        return;

    if (!save_name || !save_name[0])
        return;

    // ── 1. Load the target save's sidecar into a temporary PeerDb ────────────

    XrrPeerDb save_db;
    save_db.load(save_name);

    // ── 2. Resolve the save's target level ───────────────────────────────────

    if (!CSavedGameWrapper::saved_game_exist(save_name))
    {
        Msg("[xrRazom] on_host_save_load: save '%s' not found — skipping peer notify", save_name);
        return;
    }

    CSavedGameWrapper wrapper(save_name);
    LPCSTR level_name = wrapper.level_name();

    // Find a game graph vertex on that level for gvid/lvid + fallback spawn pos.
    const CGameGraph::SLevel& lvl = ai().game_graph().header().level(level_name);
    GameGraph::_GRAPH_ID best_gvid = GameGraph::_GRAPH_ID(-1);
    Fvector fallback_pos{ 0, 0, 0 };
    {
        GameGraph::_GRAPH_ID n = ai().game_graph().header().vertex_count();
        for (GameGraph::_GRAPH_ID i = 0; i < n; ++i)
        {
            if (ai().game_graph().vertex(i)->level_id() == lvl.id())
            {
                best_gvid   = i;
                fallback_pos = ai().game_graph().vertex(i)->level_point();
                break;
            }
        }
    }
    if (best_gvid == GameGraph::_GRAPH_ID(-1))
    {
        Msg("! [xrRazom] on_host_save_load: no game vertex found for level '%s'", level_name);
        return;
    }
    u32 best_lvid = ai().game_graph().vertex(best_gvid)->level_vertex_id();

    Msg("[xrRazom] on_host_save_load: save='%s' level='%s' gvid=%u lvid=%u  peers=%u  sidecar_entries=%s",
        save_name, level_name, (u32)best_gvid, best_lvid,
        (u32)m_players.peers().size(), save_db.empty() ? "empty" : "present");

    // ── 3. Notify each peer ──────────────────────────────────────────────────

    xr_vector<u64> peers_to_keep;
    int peer_idx = 0;

    for (const auto& peer : m_players.peers())
    {
        xr_string nick = m_players.peer_nickname(peer.netid);
        PeerPlayerData* pd = save_db.find(nick.c_str());

        if (pd)
        {
            pcstr faction = pd->faction.empty() ? "" : pd->faction.c_str();

            // Use the peer's saved position if available, otherwise fallback.
            Fvector spawn_pos = (pd->last_pos.magnitude() > 0.1f) ? pd->last_pos : fallback_pos;

            // Slight XZ spread for multiple peers.
            const float angle = peer_idx * 2.09f;
            spawn_pos.x += std::cos(angle) * 1.5f;
            spawn_pos.z += std::sin(angle) * 1.5f;

            send_load_level(peer.netid, level_name, best_lvid, best_gvid,
                            spawn_pos.x, spawn_pos.y, spawn_pos.z,
                            faction, pd);
            peers_to_keep.push_back(peer.netid);
            ++peer_idx;

            Msg("[xrRazom] on_host_save_load: LOAD_LEVEL sent to '%s' (netid=%llu) with %u inv items",
                nick.c_str(), peer.netid, (u32)pd->inventory.size());
        }
        else
        {
            // No sidecar data for this peer — disconnect with reason.
            XrrWriter w;
            w.w_u8(1);  // reason: no peer data in loaded save
            send_rpc_to(peer.netid, XrrMsgType::SESSION_RESET, w.buf);

            Msg("[xrRazom] on_host_save_load: SESSION_RESET (no data) sent to '%s' (netid=%llu)",
                nick.c_str(), peer.netid);
        }
    }

    // ── 4. Collect stale proxy host IDs for deferred alife release ────────────

    m_stale_cleanup.clear_proxies();
    for (const auto& peer : m_players.peers())
    {
        u32 hid = player_dummy_host_id(peer.netid);
        if (hid != 0)
            m_stale_cleanup.add_proxy(hid);
    }

    // ── 5. Clear level-specific tracking state ───────────────────────────────

    reset_level_state();

    // ── 6. Allow sync_join_all to re-run on CLIENT_READY after reload ────────

    for (const auto& peer : m_players.peers())
        m_players.clear_ready(peer.netid);

    // ── 7. Reset broadcast state ─────────────────────────────────────────────
    // Don't set m_game_loaded = false: same-level QuickLoad won't fire
    // actor_on_first_update, so the flag would stay false forever — gating
    // dispatch_pending and blocking CLIENT_READY from reconnecting peers.
    // Cross-level MakeReconnect calls set_game_loaded(true) from
    // actor_on_first_update; calling it here is idempotent (stale lists
    // already cleared after the first run).

    m_ai_broadcast.reset();
    m_phys_broadcast.reset();
    xrr_player_sync_reset();
    set_game_loaded(true);   // releases stale proxies + keeps dispatch gate open

    // ── 8. Reload PeerDb from sidecar, preserving live connection state ──────

    m_peer_db.clear();
    m_peer_db.load(save_name);
    for (u64 netid : peers_to_keep)
    {
        xr_string nick = m_players.peer_nickname(netid);
        if (PeerPlayerData* pd = m_peer_db.find(nick.c_str()))
        {
            pd->netid     = netid;
            pd->connected = true;
        }
    }

    Msg("[xrRazom] on_host_save_load: state reset complete for save '%s'.", save_name);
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
