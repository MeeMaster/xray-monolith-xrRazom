#include "stdafx.h"
#include "pch_script.h"
#include "../net/xrr_net_manager.h"
#include "../core/xrr_buf.h"
#include "../core/xrr_engine_bridge.h"
#include "xrr_ai_flags.h"
#include "ai/stalker/ai_stalker.h"
#include "stalker_movement_manager_smart_cover.h"
#include "stalker_animation_manager.h"
#include "Inventory.h"
#include "Weapon.h"
#include "WeaponMagazined.h"
#include "ai_space.h"
#include "alife_simulator.h"
#include "alife_registry_container.h"
#include "alife_object_registry.h"
#include "CustomMonster.h"
#include "InventoryOwner.h"
#include "ai_object_location.h"
#include "Level.h"
#include "xrServer.h"
#include "xrMessages.h"
#include "xrServer_Objects_Abstract.h"
#include "xrServer_Objects_ALife_Monsters.h"
#include "ai_monster_space.h"
#include "Missile.h"
#include <algorithm>
#include <cstring>

// ── Mirror registry ──────────────────────────────────────────────────────────
// xrr_is_mirror_npc() is the canonical check used in engine hooks (shedule_Update,
// UpdateCL) to suppress AI and enable the sync path for peer mirror entities.
// We deliberately do NOT use Local()/Remote() flags — those gate dormant vanilla
// MP paths (net_Export R_ASSERT, net_Relevant, MakeUpdatePackets) that must not
// activate in Anomaly's single-player context.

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
        m_mirror_client_ids.erase(client_id);
        m_mirror_map.erase(it);
        m_mirror_last_flags.erase(client_id);  // clear cached flags for fire edge detection
    }
}

void XrrNetManager::clear_mirror_map()
{
    m_mirror_client_ids.clear();
    m_mirror_map.clear();
    m_mirror_last_flags.clear();  // clear all cached flags
    m_mirror_weapons.clear();     // clear dummy weapon registry
    m_pending_activations.clear(); // clear deferred slot activations
}

// Bridge function — called from vanilla engine files (CustomMonster.cpp, ai_stalker.cpp).
// Kept out of xrr_net_manager.h so engine files include only xrr_engine_bridge.h.
bool xrr_is_mirror_npc(u16 id)
{
    XrrNetManager* mgr = XrrNetManager::get();
    return mgr && mgr->is_mirror_client(id);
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

// ── Mirror weapon magazine refill (peer-side fire sync) ───────────────────────

void XrrNetManager::refill_mirror_weapon(CAI_Stalker* st)
{
    if (!st) return;

    CWeaponMagazined* w = smart_cast<CWeaponMagazined*>(st->inventory().ActiveItem());
    if (!w) return;

    // If magazine has enough ammo, no refill needed
    if (w->GetAmmoElapsed() >= 5) return;

    // Refill magazine to full — prevents VERIFY(m_magazine.size()) failure in FireTrace
    // This is a visual-only sync: mirror bullets don't deal damage (SendHitAllowed guard)
    w->RefillMagazineForMirror();

    Msg("[xrRazom][fire] MAGAZINE REFILL mirror=%s ammo=%d/%d",
        st->Name(), w->GetAmmoElapsed(), w->GetAmmoMagSize());
}

// ── Mirror weapon state management (peer-side) ─────────────────────────────────

void XrrNetManager::release_mirror_weapon(u16 client_id)
{
    auto it = m_mirror_weapons.find(client_id);
    if (it == m_mirror_weapons.end()) return;

    u16 item_id = it->second.item_id;
    CALifeSimulator* a = const_cast<CALifeSimulator*>(ai().get_alife());
    if (!a) return;

    // Level().Server exists even in singleplayer (local server for A-Life)
    // but we guard for safety during level transitions
    if (!Level().Server) return;

    CSE_Abstract* se = Level().Server->ID_to_entity(item_id);
    if (se)
    {
        a->release(se, true);
        Msg("[xrRazom][Client] release_mirror_weapon: client_id=%u item_id=%u", client_id, item_id);
    }
    m_mirror_weapons.erase(it);
}

void XrrNetManager::ensure_mirror_weapon(u16 client_id, u8 slot, pcstr section)
{
    if (!g_pGameLevel) return;

    CObject* obj = Level().Objects.net_Find(client_id);
    if (!obj) return;

    CInventoryOwner* io = smart_cast<CInventoryOwner*>(obj);
    if (!io) return;

    // slot 0 = NO_ACTIVE_SLOT → deactivate
    if (slot == 0)
    {
        io->inventory().Activate(0);
        return;
    }

    // No weapon section → nothing to spawn
    if (!section || !section[0]) return;

    // Same slot and section → no-op
    auto it = m_mirror_weapons.find(client_id);
    if (it != m_mirror_weapons.end()
        && it->second.slot == slot
        && it->second.section == section)
    {
        return;
    }

    // Release old dummy if present
    release_mirror_weapon(client_id);

    CALifeSimulator* a = const_cast<CALifeSimulator*>(ai().get_alife());
    if (!a) return;

    CCustomMonster* monster = smart_cast<CCustomMonster*>(obj);
    if (!monster) return;

    const Fvector& pos = monster->Position();
    u32 lvid = monster->ai_location().level_vertex_id();
    u16 gvid = monster->ai_location().game_vertex_id();

    // Mirror NPCs are always online, so we must use server().Process_spawn()
    // to properly register the item with the server entity registry.
    // This matches the Lua alife():create() path for online parents.
    NET_Packet packet;
    packet.w_begin(M_SPAWN);
    packet.w_stringZ(section);

    // Create the entity with temporary ID
    CSE_Abstract* item = a->spawn_item(section, pos, lvid, gvid, client_id, false);
    if (!item)
    {
        Msg("![xrRazom][Client] ensure_mirror_weapon: spawn_item(%s) failed for client_id=%u",
            section, client_id);
        return;
    }

    // Write spawn packet and process through server
    item->Spawn_Write(packet, FALSE);
    a->server().FreeID(item->ID, 0);
    F_entity_Destroy(item);

    ClientID clientID;
    clientID.set(0xffff);

    u16 dummy;
    packet.r_begin(dummy);
    VERIFY(dummy == M_SPAWN);
    CSE_Abstract* se = a->server().Process_spawn(packet, clientID);

    if (!se)
    {
        Msg("![xrRazom][Client] ensure_mirror_weapon: Process_spawn failed for client_id=%u", client_id);
        return;
    }

    m_mirror_weapons[client_id] = { section, se->ID, slot };
    m_pending_activations.push_back({ client_id, slot, Device.dwTimeGlobal + 3000u });

    Msg("[xrRazom][Client] ensure_mirror_weapon: client_id=%u section=%s slot=%u item_id=%u",
        client_id, section, slot, se->ID);
}

void XrrNetManager::drain_pending_slot_activations()
{
    if (!g_pGameLevel || m_pending_activations.empty()) return;

    auto it = std::remove_if(m_pending_activations.begin(), m_pending_activations.end(),
        [](PendingSlotActivate& entry)
        {
            CObject* obj = Level().Objects.net_Find(entry.client_id);
            if (!obj) return true;  // mirror gone

            CInventoryOwner* io = smart_cast<CInventoryOwner*>(obj);
            if (!io) return true;   // not an inventory owner

            io->inventory().Activate(entry.slot);

            if (io->inventory().GetActiveSlot() == entry.slot)
            {
                Msg("[xrRazom][Client] slot %u activated on mirror %u", entry.slot, entry.client_id);
                return true;  // done
            }

            if (Device.dwTimeGlobal > entry.deadline_ms)
            {
                Msg("![xrRazom][Client] activate_slot timeout: client_id=%u target_slot=%u active_slot=%d",
                    entry.client_id, entry.slot, io->inventory().GetActiveSlot());
                return true;  // timeout
            }

            return false;  // keep retrying
        });

    m_pending_activations.erase(it, m_pending_activations.end());
}

// ── Mirror spawn/setup (replaces Lua OnAlifeOnlineBulk path) ─────────────────

void XrrNetManager::drain_pending_mirror_spawns()
{
    if (!g_pGameLevel || m_pending_mirror_spawns.empty()) return;

    CALifeSimulator* a = const_cast<CALifeSimulator*>(ai().get_alife());
    if (!a) return;

    auto it = std::remove_if(m_pending_mirror_spawns.begin(), m_pending_mirror_spawns.end(),
        [this, a](PendingMirrorSpawn& entry)
        {
            // Already mirrored?
            if (mirror_client_id(entry.host_id) != u16(-1))
                return true;

            Fvector pos{ entry.x, entry.y, entry.z };
            CSE_Abstract* se = a->spawn_item(entry.section.c_str(), pos, entry.lvid, entry.gvid, u16(-1), true);
            if (!se)
            {
                Msg("![xrRazom][Client] MirrorSpawn failed: host=%u sec=%s", entry.host_id, entry.section.c_str());
                return true;
            }

            // Set visual if provided
            if (!entry.visual.empty())
            {
                if (auto* visual = smart_cast<CSE_Visual*>(se))
                    visual->set_visual(entry.visual.c_str());
            }

            // Set character name if provided
            if (!entry.char_name.empty())
            {
                if (auto* trader = smart_cast<CSE_ALifeTraderAbstract*>(se))
                    trader->m_character_name = entry.char_name;
            }

            u16 client_id = static_cast<u16>(se->ID);
            register_mirror(entry.host_id, client_id);

            // Push setup entry for deferred CObject work
            PendingMirrorSetup setup;
            setup.client_id     = client_id;
            setup.weap_slot     = entry.weap_slot;
            setup.weap_sec      = entry.weap_sec;
            setup.visual        = entry.visual;
            setup.body_state    = entry.body_state;
            setup.mental_state  = entry.mental_state;
            setup.movement_type = entry.movement_type;
            setup.flags         = entry.flags;
            setup.planner_state = entry.planner_state;
            setup.deadline_ms   = Device.dwTimeGlobal + 3000u;
            m_pending_mirror_setups.push_back(std::move(setup));

            Msg("[xrRazom][Client] MirrorSpawn: host=%u → client=%u sec=%s",
                entry.host_id, client_id, entry.section.c_str());
            return true;
        });

    m_pending_mirror_spawns.erase(it, m_pending_mirror_spawns.end());
}

void XrrNetManager::drain_pending_mirror_setups()
{
    if (!g_pGameLevel || m_pending_mirror_setups.empty()) return;

    CALifeSimulator* a = const_cast<CALifeSimulator*>(ai().get_alife());
    if (!a) return;

    auto it = std::remove_if(m_pending_mirror_setups.begin(), m_pending_mirror_setups.end(),
        [this, a](PendingMirrorSetup& entry)
        {
            CObject* obj = Level().Objects.net_Find(entry.client_id);
            if (!obj)
            {
                if (Device.dwTimeGlobal > entry.deadline_ms)
                {
                    Msg("![xrRazom][Client] MirrorSetup timeout: client=%u", entry.client_id);
                    return true;
                }
                return false;  // keep waiting
            }

            // Inventory cleanup: release non-outfit/non-helmet items
            CInventoryOwner* io = smart_cast<CInventoryOwner*>(obj);
            if (io)
            {
                xr_vector<u16> to_release;
                for (auto it_item = io->inventory().m_all.begin();
                     it_item != io->inventory().m_all.end(); ++it_item)
                {
                    CInventoryItem* item = *it_item;
                    pcstr sec = item->object().cNameSect().c_str();
                    // Keep outfit and helmet
                    if (std::strncmp(sec, "outfit_", 7) != 0 && std::strncmp(sec, "helm_", 5) != 0)
                        to_release.push_back(item->object().ID());
                }
                for (u16 item_id : to_release)
                {
                    // objects() is protected for non-const; use const version via const_cast
                    const CALifeSimulator* ca = ai().get_alife();
                    CSE_Abstract* item_se = ca->objects().object(item_id, true);
                    if (item_se) a->release(item_se, true);
                }
            }

            // Attach mirror weapon
            ensure_mirror_weapon(entry.client_id, entry.weap_slot, entry.weap_sec.c_str());

            // Apply initial AI state for stalkers
            CAI_Stalker* st = smart_cast<CAI_Stalker*>(obj);
            if (st)
            {
                using namespace MonsterSpace;

                // Decode body state from flags
                EBodyState body = (entry.flags & FLAG_CROUCH) ? eBodyStateCrouch : eBodyStateStand;

                // Decode movement type (vtier is encoded in movement_type field directly)
                EMovementType mtype;
                if (entry.movement_type == 0)
                    mtype = eMovementTypeStand;
                else if (entry.movement_type == 1)
                    mtype = eMovementTypeWalk;
                else
                    mtype = eMovementTypeRun;

                // Decode mental state from flags bits
                u8 mental_bits = entry.flags & (FLAG_MENTAL_LO | FLAG_MENTAL_HI);
                EMentalState mental;
                if (mental_bits == FLAG_MENTAL_LO)
                    mental = eMentalStateDanger;
                else if (mental_bits == FLAG_MENTAL_HI)
                    mental = eMentalStatePanic;
                else
                    mental = eMentalStateFree;

                // Apply body and movement state
                st->movement().set_body_state(body);
                st->movement().set_movement_type(mtype);

                // Apply mental state — guard Free+Crouch (invalid combination)
                if (!(mental == eMentalStateFree && body == eBodyStateCrouch))
                    st->movement().set_mental_state(mental);

                // Apply planner state for Layer 2 animations
                if (entry.planner_state != u8(-1))
                    st->animation().set_mirror_planner_state(static_cast<u32>(entry.planner_state));
            }

            Msg("[xrRazom][Client] MirrorSetup done: client=%u", entry.client_id);
            return true;
        });

    m_pending_mirror_setups.erase(it, m_pending_mirror_setups.end());
}

// ── Peer grenade throw handling ───────────────────────────────────────────────
// Host sends GRENADE_THROW with target position. Peer reconstructs trajectory
// from mirror stalker's position, spawns grenade, activates physics shell.

void XrrNetManager::drain_pending_grenades()
{
    if (!g_pGameLevel || m_pending_peer_grenades.empty()) return;

    CALifeSimulator* a = const_cast<CALifeSimulator*>(ai().get_alife());
    if (!a) return;

    auto it = std::remove_if(m_pending_peer_grenades.begin(), m_pending_peer_grenades.end(),
        [this, a](PendingPeerGrenade& e)
        {
            // Phase 1: spawn the grenade entity
            if (e.entity_id == 0)
            {
                CSE_Abstract* se = a->spawn_item(e.section.c_str(), e.pos, e.lvid, e.gvid, u16(-1), true);
                if (!se)
                {
                    Msg("![xrRazom] PeerGrenade spawn failed: sec=%s", e.section.c_str());
                    return true;
                }
                e.entity_id = se->ID;
                e.deadline_ms = Device.dwTimeGlobal + 500u;
                return false;  // keep waiting for CObject
            }

            // Phase 2: activate physics shell once CObject is available
            CObject* obj = Level().Objects.net_Find(e.entity_id);
            if (!obj)
            {
                if (Device.dwTimeGlobal > e.deadline_ms)
                {
                    Msg("![xrRazom] PeerGrenade timeout: entity=%u sec=%s", e.entity_id, e.section.c_str());
                    return true;
                }
                return false;  // keep waiting
            }

            CMissile* missile = smart_cast<CMissile*>(obj);
            if (missile)
            {
                missile->peer_activate_throw(e.pos, e.vel);
            }
            return true;  // done
        });

    m_pending_peer_grenades.erase(it, m_pending_peer_grenades.end());
}
