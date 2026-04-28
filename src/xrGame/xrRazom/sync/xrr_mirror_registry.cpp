#include "stdafx.h"
#include "pch_script.h"
#include "../net/xrr_net_manager.h"
#include "../core/xrr_engine_bridge.h"

// ── Mirror registry ──────────────────────────────────────────────────────────
// Authoritative registration / lookup for peer-side mirror NPCs and player
// dummies. xrr_is_mirror_npc() is the canonical check used in engine hooks
// (shedule_Update, UpdateCL) to suppress AI and enable the sync path for peer
// mirror entities. We deliberately do NOT use Local()/Remote() flags — those
// gate dormant vanilla MP paths (net_Export R_ASSERT, net_Relevant,
// MakeUpdatePackets) that must not activate in Anomaly's single-player context.
//
// Subsystems split out of this file:
//   xrr_mirror_weapon.cpp   — refill/release/ensure + slot activation drain
//   xrr_mirror_torch.cpp    — torch spawn/release + apply/drain
//   xrr_mirror_detector.cpp — detector mesh + arm pose
//   xrr_mirror_spawn.cpp    — pending mirror spawn/setup + peer grenade drain
//
// Peer/host hit RPC senders and host-side relay live in
// net/xrr_rpc_npc_hit.cpp alongside the receive-side handlers.

bool XrrNetManager::is_mirror_client(u16 client_id) const
{
    return m_mirror_client_ids.count(client_id) != 0;
}

void XrrNetManager::register_mirror(u32 host_id, u16 client_id)
{
    m_mirror_client_ids.insert(client_id);
    m_mirror_map[host_id] = client_id;
}

void XrrNetManager::unregister_mirror(u32 host_id)
{
    auto it = m_mirror_map.find(host_id);
    if (it != m_mirror_map.end())
    {
        u16 client_id = it->second;
        release_mirror_weapon(client_id);  // release dummy weapon before erasing
        release_mirror_torch(client_id);   // release dummy torch (player-dummy proxies)
        m_mirror_client_ids.erase(client_id);
        m_mirror_map.erase(it);
        m_mirror_last_flags.erase(client_id);
        m_mirror_last_body_state.erase(client_id);
        m_mirror_last_mental_state.erase(client_id);
        m_rising_credit.erase(client_id);
    }
}

void XrrNetManager::clear_mirror_map()
{
    // Release all mirror weapon alife entities before clearing the registry.
    // A bare clear() discards IDs without releasing, leaving weapon items live and
    // parented to their stalker when level teardown fires setDestroy — that causes
    // "incorrect destroy sequence" errors and a crash during level unload.
    // This teardown path always runs while the level is still up (disconnect fires
    // before level destruction), so release_mirror_weapon's alife guards succeed.
    {
        xr_vector<u16> clients;
        clients.reserve(m_mirror_weapons.size());
        for (const auto& kv : m_mirror_weapons)
            clients.push_back(kv.first);
        for (u16 cid : clients)
            release_mirror_weapon(cid);
    }

    // Release all mirror torches before clearing — same alife-release reasoning
    // as mirror weapons above.
    {
        xr_vector<u16> clients;
        clients.reserve(m_mirror_torches.size());
        for (const auto& kv : m_mirror_torches)
            clients.push_back(kv.first);
        for (u16 cid : clients)
            release_mirror_torch(cid);
    }

    m_mirror_client_ids.clear();
    m_mirror_map.clear();
    m_mirror_last_flags.clear();
    m_mirror_last_body_state.clear();
    m_mirror_last_mental_state.clear();
    m_rising_credit.clear();
    m_mirror_weapons.clear();
    m_mirror_detector_sections.clear();
    m_mirror_torches.clear();
    m_pending_activations.clear();
    m_pending_torch_switches.clear();
}

// Bridge function — called from vanilla engine files (CustomMonster.cpp, ai_stalker.cpp).
// Kept out of xrr_net_manager.h so engine files include only xrr_engine_bridge.h.
bool xrr_is_mirror_npc(u16 id)
{
    XrrNetManager* mgr = XrrNetManager::get();
    return mgr && mgr->is_mirror_client(id);
}

bool xrr_is_player_dummy(u16 id)
{
    XrrNetManager* mgr = XrrNetManager::get();
    return mgr && mgr->is_player_dummy_local(id);
}

bool xrr_friendly_fire()
{
    XrrNetManager* mgr = XrrNetManager::get();
    return mgr && mgr->friendly_fire();
}

u16 XrrNetManager::mirror_client_id(u32 host_id) const
{
    auto it = m_mirror_map.find(host_id);
    return (it != m_mirror_map.end()) ? it->second : u16(-1);
}

u32 XrrNetManager::mirror_host_id(u16 client_id) const
{
    for (const auto& kv : m_mirror_map)
    {
        if (kv.second == client_id)
            return kv.first;
    }
    return u32(0);  // not found — entity IDs start from 1
}
