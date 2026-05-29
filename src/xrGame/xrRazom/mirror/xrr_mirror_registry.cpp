#include "stdafx.h"
#include "pch_script.h"
#include "xrr_mirror_registry.h"
#include "../net/xrr_net_manager.h"
#include "../core/xrr_engine_bridge.h"
#include "../player/xrr_player_lean.h"
#include "../sync/xrr_entity_release.h"
#include "ai_space.h"
#include "alife_simulator.h"
#include "alife_object_registry.h"

// ── Mirror registry ──────────────────────────────────────────────────────────
// Authoritative registration / lookup for peer-side mirror NPCs and player
// dummies. xrr_is_mirror_npc() is the canonical check used in engine hooks
// (shedule_Update, UpdateCL) to suppress AI and enable the sync path for peer
// mirror entities. We deliberately do NOT use Local()/Remote() flags — those
// gate dormant vanilla MP paths (net_Export R_ASSERT, net_Relevant,
// MakeUpdatePackets) that must not activate in Anomaly's single-player context.
//
// Subsystems split across sibling .cpps:
//   xrr_mirror_weapon.cpp   — refill/release/ensure + slot activation drain
//   xrr_mirror_torch.cpp    — torch spawn/release + apply/drain
//   xrr_mirror_detector.cpp — detector mesh + arm pose
//   xrr_mirror_spawn.cpp    — pending mirror spawn/setup + peer grenade drain
//
// Peer/host hit RPC senders and host-side relay live in
// net/xrr_rpc_npc_hit.cpp alongside the receive-side handlers.

bool MirrorRegistry::is_mirror(u16 client_id) const
{
    return m_client_ids.count(client_id) != 0;
}

void MirrorRegistry::add(u32 host_id, u16 client_id)
{
    m_client_ids.insert(client_id);
    m_host_to_client[host_id] = client_id;
    m_client_to_host[client_id] = host_id;
}

void MirrorRegistry::remove(u32 host_id)
{
    auto it = m_host_to_client.find(host_id);
    if (it != m_host_to_client.end())
    {
        u16 client_id = it->second;
        release_weapon(client_id);
        release_torch(client_id);
        release_prop(client_id);

        const CALifeSimulator* ca = ai().get_alife();
        if (ca)
        {
            CSE_Abstract* se = ca->objects().object(client_id, true);
            if (se)
            {
                // The NPC itself is NOT destroyed here (it survives as a corpse on
                // death; the ENTITY_RELEASED caller GE_DESTROYs it). xrr_release_entity
                // sends GE_DESTROY for online children — each is detached from the
                // parent's children list cleanly, so a later parent cascade finds no
                // stale entries. (Was: raw release orphaned the live child CObjects +
                // recycled their ids, and produced "entity not found" reject spam.)
                // Copy: the release path mutates se->children in-place.
                const xr_vector<u16> children_copy = se->children;
                for (u16 child_id : children_copy)
                    xrr_release_entity(child_id);
            }
        }

        xrr_invalidate_player_lean(client_id);

        m_client_ids.erase(client_id);
        m_client_to_host.erase(client_id);
        m_host_to_client.erase(it);
        m_last_flags.erase(client_id);
        m_last_body_state.erase(client_id);
        m_last_mental_state.erase(client_id);
        m_rising_credit.erase(client_id);
    }
    m_dead_host_to_client.erase(host_id);
}

void MirrorRegistry::move_to_dead(u32 host_id)
{
    auto it = m_host_to_client.find(host_id);
    u16 cid = (it != m_host_to_client.end()) ? it->second : u16(-1);
    remove(host_id);
    if (cid != u16(-1))
        m_dead_host_to_client[host_id] = cid;
}

void MirrorRegistry::clear()
{
    // Release all mirror weapon alife entities before clearing the registry.
    // A bare clear() discards IDs without releasing, leaving weapon items live and
    // parented to their stalker when level teardown fires setDestroy — that causes
    // "incorrect destroy sequence" errors and a crash during level unload.
    // This teardown path always runs while the level is still up (disconnect fires
    // before level destruction), so release_weapon's alife guards succeed.
    {
        xr_vector<u16> clients;
        clients.reserve(m_weapons.size());
        for (const auto& kv : m_weapons)
            clients.push_back(kv.first);
        for (u16 cid : clients)
            release_weapon(cid);
    }

    // Release all mirror torches before clearing — same alife-release reasoning
    // as mirror weapons above.
    {
        xr_vector<u16> clients;
        clients.reserve(m_torches.size());
        for (const auto& kv : m_torches)
            clients.push_back(kv.first);
        for (u16 cid : clients)
            release_torch(cid);
    }

    // Release all mirror cosmetic props — same alife-release reasoning.
    {
        xr_vector<u16> clients;
        clients.reserve(m_props.size());
        for (const auto& kv : m_props)
            clients.push_back(kv.first);
        for (u16 cid : clients)
            release_prop(cid);
    }

    // NPC entity + children release is NOT done here — these entities may be
    // online (active CObjects), and releasing them mid-frame crashes the engine.
    // No explicit release is needed: mirror NPCs spawn flCanSave=FALSE (never
    // serialized, so the autosave reload resurrects none) and the engine's
    // net_Stop/Unload destroys the live CObjects for free on quit/transition.

    for (u16 cid : m_client_ids)
        xrr_invalidate_player_lean(cid);

    m_client_ids.clear();
    m_host_to_client.clear();
    m_client_to_host.clear();
    m_dead_host_to_client.clear();
    m_last_flags.clear();
    m_last_body_state.clear();
    m_last_mental_state.clear();
    m_rising_credit.clear();
    m_weapons.clear();
    m_detector_sections.clear();
    m_torches.clear();
    m_props.clear();
    m_pending_slot_activations.clear();
    m_pending_weapon_changes.clear();
    m_pending_torch_switches.clear();
    m_pending_spawns.clear();
    m_pending_setups.clear();
    m_pending_grenades.clear();
    m_deferred_equipped.clear();
}

u16 MirrorRegistry::client_id(u32 host_id) const
{
    auto it = m_host_to_client.find(host_id);
    return (it != m_host_to_client.end()) ? it->second : u16(-1);
}

u32 MirrorRegistry::host_id(u16 client_id) const
{
    auto it = m_client_to_host.find(client_id);
    return (it != m_client_to_host.end()) ? it->second : u32(0);
}

u16 MirrorRegistry::client_id_including_dead(u32 host_id) const
{
    u16 cid = client_id(host_id);
    if (cid != u16(-1))
        return cid;
    auto it = m_dead_host_to_client.find(host_id);
    return (it != m_dead_host_to_client.end()) ? it->second : u16(-1);
}

u32 MirrorRegistry::host_id_including_dead(u16 client_id) const
{
    u32 hid = host_id(client_id);
    if (hid != u32(0))
        return hid;
    // O(n) scan over dead table — bounded by kills per session (typically < 50).
    for (const auto& kv : m_dead_host_to_client)
    {
        if (kv.second == client_id)
            return kv.first;
    }
    return u32(0);
}

// Bridge function — called from vanilla engine files (CustomMonster.cpp, ai_stalker.cpp).
// Kept out of xrr_net_manager.h so engine files include only xrr_engine_bridge.h.
bool xrr_is_mirror_npc(u16 id)
{
    XrrNetManager* mgr = XrrNetManager::get();
    return mgr && mgr->mirrors().is_mirror(id);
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

bool xrr_is_host()
{
    XrrNetManager* mgr = XrrNetManager::get();
    return !mgr || mgr->is_host();
}

bool xrr_is_peer_session()
{
    XrrNetManager* mgr = XrrNetManager::get();
    return mgr && mgr->is_session_active() && !mgr->is_host();
}

bool xrr_session_active()
{
    XrrNetManager* mgr = XrrNetManager::get();
    return mgr && mgr->is_session_active();
}

bool xrr_should_hold_load()
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->pending_world_sync())
        return false;
    if (mgr->world_sync_ready())
    {
        // Full join bulk landed and mirror NPCs have spawned — release the hold
        // and disarm so subsequent frames (and a same-frame re-poll) don't re-hold.
        mgr->set_pending_world_sync(false);
        return false;
    }
    return true;
}

void xrr_on_host_save_load(const char* save_name)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (mgr) mgr->on_host_save_load(save_name);
}

void xrr_broadcast_game_saved(const char* save_name)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (mgr && mgr->is_host())
        mgr->broadcast_game_saved(save_name);
}

void xrr_send_peer_load_last_save_request()
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (mgr) mgr->send_peer_load_last_save_request();
}

#include "Level.h"
#include "entity_alive.h"

CEntityAlive* xrr_find_nearest_proxy(const Fvector& pos, float max_dist)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr) return nullptr;

    const auto& ids = mgr->player_dummy_host_ids();
    if (ids.empty()) return nullptr;

    CEntityAlive* best = nullptr;
    float best_dist_sq = max_dist * max_dist;

    for (u32 host_id : ids)
    {
        CObject* obj = Level().Objects.net_Find(u16(host_id));
        if (!obj) continue;
        CEntityAlive* ea = smart_cast<CEntityAlive*>(obj);
        if (!ea || !ea->g_Alive()) continue;
        float d_sq = pos.distance_to_sqr(ea->Position());
        if (d_sq < best_dist_sq)
        {
            best_dist_sq = d_sq;
            best = ea;
        }
    }
    return best;
}
