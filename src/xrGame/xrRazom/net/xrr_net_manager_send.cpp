#include "stdafx.h"
#include "pch_script.h"
#include "xrr_net_manager.h"
#include "../core/xrr_engine_bridge.h"
#include "../core/xrr_buf.h"
#include "../sync/xrr_pstor_serialize.h"
#include "../core/xrr_lua_call.h"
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
#include <steam/isteamnetworkingsockets.h>
#include <algorithm>
#include <cstring>

// ── Internal send helpers ─────────────────────────────────────────────────────

void XrrNetManager::send_rpc_all(XrrMsgType type, const xr_vector<u8>& payload)
{
    if (m_players.peers().empty()) return;
    xr_vector<HSteamNetConnection> conns;
    conns.reserve(m_players.peers().size());
    for (const auto& p : m_players.peers())
        conns.push_back(p.conn);
    m_rpc.broadcast_reliable(conns, type, payload);
}

void XrrNetManager::send_rpc_all_unreliable(XrrMsgType type, const xr_vector<u8>& payload)
{
    if (m_players.peers().empty()) return;
    xr_vector<HSteamNetConnection> conns;
    conns.reserve(m_players.peers().size());
    for (const auto& p : m_players.peers())
        conns.push_back(p.conn);
    m_rpc.broadcast_unreliable(conns, type, payload);
}

void XrrNetManager::send_rpc_to(u64 netid, XrrMsgType type, const xr_vector<u8>& payload)
{
    for (const auto& p : m_players.peers())
    {
        if (p.netid == netid)
        {
            m_rpc.send_reliable(p.conn, type, payload);
            return;
        }
    }
}

// ── Outbound: level transitions ───────────────────────────────────────────────

void XrrNetManager::send_load_level(u64 peer_netid, pcstr level_name,
                                    u32 lvid, u32 gvid,
                                    float x, float y, float z)
{
    XrrWriter w;
    w.w_str(level_name);
    w.w_u32(lvid);
    w.w_u32(gvid);
    w.w_f32(x);
    w.w_f32(y);
    w.w_f32(z);
    send_rpc_to(peer_netid, XrrMsgType::LOAD_LEVEL, w.buf);
    Msg("[xrRazom] Sent LOAD_LEVEL to peer %llu: level=%s", peer_netid, level_name);
}

void XrrNetManager::send_show_start(u64 peer_netid, pcstr level_name,
                                    u32 lvid, u32 gvid,
                                    float x, float y, float z)
{
    XrrWriter w;
    w.w_str(level_name);
    w.w_u32(lvid);
    w.w_u32(gvid);
    w.w_f32(x);
    w.w_f32(y);
    w.w_f32(z);
    send_rpc_to(peer_netid, XrrMsgType::SHOW_START, w.buf);
    Msg("[xrRazom] Sent SHOW_START to peer %llu: level=%s", peer_netid, level_name);
}

void XrrNetManager::send_client_ready(pcstr visual, pcstr faction,
                                      float x, float y, float z, u32 lvid, u16 gvid)
{
    if (!m_client.is_connected()) return;
    XrrWriter w;
    w.w_u64(get_my_snetid());
    w.w_str(visual  ? visual  : "");
    w.w_str(faction ? faction : "");
    w.w_f32(x); w.w_f32(y); w.w_f32(z);
    w.w_u32(lvid);
    w.w_u16(gvid);
    m_rpc.send_reliable(m_client.connection(), XrrMsgType::CLIENT_READY, w.buf);
    Msg("[xrRazom] ClientReady sent: visual=%s faction=%s pos=(%.1f,%.1f,%.1f) lvid=%u gvid=%u",
        visual, faction, x, y, z, lvid, gvid);
}

// ── Outbound: game events ─────────────────────────────────────────────────────

void XrrNetManager::rpc_script_action(pcstr /*mod*/, pcstr /*fn*/, pcstr /*args*/,
                                      bool /*exec_on_self*/, u64 /*netid*/)
{
    // String-eval RPC is a no-op. Remaining callers (map spots, companion dialogs)
    // are deferred until Phase 5.6 typed-message replacements land.
}

void XrrNetManager::rpc_animation(pcstr anim, pcstr section,
                                  bool exec_on_self, float duration, pcstr sound)
{
    XrrWriter w;
    w.w_str(anim);
    w.w_str(section);
    w.w_bool(exec_on_self);
    w.w_f32(duration);
    w.w_str(sound ? sound : "");
    send_rpc_all(XrrMsgType::ANIMATION, w.buf);
}

void XrrNetManager::rpc_interact(u16 obj_id, u8 type, bool state)
{
    XrrWriter w;
    w.w_u32(obj_id);
    w.w_u8(type);
    w.w_bool(state);
    send_rpc_all(XrrMsgType::INTERACT, w.buf);
}

void XrrNetManager::rpc_drop(u16 obj_id, u16 target_id)
{
    XrrWriter w;
    w.w_u32(obj_id);
    w.w_u32(target_id);
    send_rpc_all(XrrMsgType::DROP_ITEM, w.buf);
}

void XrrNetManager::rpc_get_task(pcstr task, u32 giver_id, u16 stage)
{
    XrrWriter w;
    w.w_u64(get_my_snetid());
    w.w_str(task);
    w.w_u32(giver_id);
    w.w_u16(stage);
    w.w_u8(0);  // state=0 means "in progress / newly acquired"
    send_rpc_all(XrrMsgType::TASK_UPDATE, w.buf);
}

void XrrNetManager::rpc_forced_task_state(pcstr task_id, u8 state)
{
    XrrWriter w;
    w.w_u64(get_my_snetid());
    w.w_str(task_id);
    w.w_u8(state);
    send_rpc_all(XrrMsgType::FORCED_TASK, w.buf);
}

void XrrNetManager::rpc_quest_spawner(u16 se_id)
{
    XrrWriter w;
    w.w_u32(se_id);
    if (!m_is_host && m_client.is_connected())
        m_rpc.send_reliable(m_client.connection(), XrrMsgType::QUEST_SPAWN, w.buf);
}

void XrrNetManager::rpc_entity_spawned(u16 se_id, u64 netid)
{
    XrrWriter w;
    w.w_u32(se_id);
    if (netid != 0)
        send_rpc_to(netid, XrrMsgType::ENTITY_SPAWNED, w.buf);
    else
        send_rpc_all(XrrMsgType::ENTITY_SPAWNED, w.buf);
}

void XrrNetManager::rpc_emission_psy(bool is_psy, bool active)
{
    XrrWriter w;
    w.w_bool(is_psy);
    w.w_bool(active);
    send_rpc_all(XrrMsgType::EMISSION, w.buf);
}

void XrrNetManager::rpc_custom_sound(pcstr name, const Fvector& pos, u16 se_id)
{
    XrrWriter w;
    w.w_str(name);
    w.w_f32(pos.x);
    w.w_f32(pos.y);
    w.w_f32(pos.z);
    w.w_u32(se_id);
    send_rpc_all(XrrMsgType::SOUND, w.buf);
}

void XrrNetManager::rpc_time_changed()
{
    static const xr_vector<u8> empty;
    send_rpc_all(XrrMsgType::TIME_SYNC, empty);
}

void XrrNetManager::rpc_weather_changed(bool changed)
{
    XrrWriter w;
    w.w_bool(changed);
    send_rpc_all(XrrMsgType::WEATHER_SYNC, w.buf);
}

void XrrNetManager::rpc_info_portion(pcstr name)
{
    if (!m_is_host || m_players.peers().empty()) return;
    if (!name || !*name) return;
    for (const auto& b : m_blocked_info_portions)
        if (b == name) return;
    XrrWriter w;
    w.w_u16(1);
    w.w_str(name);
    send_rpc_all(XrrMsgType::JOIN_INFO_PORTIONS, w.buf);
}

void xrr_on_actor_info_portion(const char* info_id)
{
    if (auto* mgr = XrrNetManager::get())
        mgr->rpc_info_portion(info_id);
}

void XrrNetManager::request_entity_despawn(u16 se_id)
{
    XrrWriter w;
    w.w_u32(se_id);
    if (!m_is_host && m_client.is_connected())
        m_rpc.send_reliable(m_client.connection(), XrrMsgType::DESPAWN_REQUEST, w.buf);
}

// ── A-Life entity mirroring ────────────────────────────────────────────────

void XrrNetManager::begin_online_bulk(u64 netid)
{
    m_online_bulk_writer = XrrWriter{};
    m_online_bulk_writer.w_u16(0);  // count placeholder — patched in flush
    m_online_bulk_netid  = netid;
    m_online_bulk_count  = 0;
}

void XrrNetManager::add_online_entity(u64 netid, u32 host_id, pcstr section,
                                       float x, float y, float z, u16 gvid, u32 lvid, u8 alive,
                                       pcstr weapon_section, u8 active_slot,
                                       pcstr visual_name, pcstr character_name,
                                       u8 body_state, u8 mental_state, u8 movement_type,
                                       u8 flags, u8 planner_state)
{
    m_online_bulk_writer.w_u32(host_id);
    m_online_bulk_writer.w_str(section);
    m_online_bulk_writer.w_f32(x);
    m_online_bulk_writer.w_f32(y);
    m_online_bulk_writer.w_f32(z);
    m_online_bulk_writer.w_u16(gvid);
    m_online_bulk_writer.w_u32(lvid);
    m_online_bulk_writer.w_u8(alive);
    m_online_bulk_writer.w_str(weapon_section);
    m_online_bulk_writer.w_u8(active_slot);
    m_online_bulk_writer.w_str(visual_name);
    m_online_bulk_writer.w_str(character_name);
    // Initial AI state for spawn-time animation sync
    m_online_bulk_writer.w_u8(body_state);
    m_online_bulk_writer.w_u8(mental_state);
    m_online_bulk_writer.w_u8(movement_type);
    m_online_bulk_writer.w_u8(flags);
    m_online_bulk_writer.w_u8(planner_state);
    ++m_online_bulk_count;

    // Mid-accumulation flush when chunk threshold reached
    if (m_online_bulk_count >= XRR_ONLINE_BULK_CHUNK_ENTITIES) {
        pstor_patch_u16(m_online_bulk_writer.buf, 0, m_online_bulk_count);
        send_rpc_to(m_online_bulk_netid, XrrMsgType::ALIFE_ONLINE_BULK, m_online_bulk_writer.buf);
        Msg("[xrRazom] AlifeOnlineBulk mid-flush: %u entities → peer %llu", m_online_bulk_count, m_online_bulk_netid);
        m_online_bulk_writer = XrrWriter{};
        m_online_bulk_writer.w_u16(0);  // count placeholder for next chunk
        m_online_bulk_count = 0;
    }
}

void XrrNetManager::flush_online_bulk(u64 netid)
{
    // Guard: mid-accumulation flush may have already drained the last chunk
    if (m_online_bulk_count == 0) return;

    pstor_patch_u16(m_online_bulk_writer.buf, 0, m_online_bulk_count);
    send_rpc_to(m_online_bulk_netid, XrrMsgType::ALIFE_ONLINE_BULK, m_online_bulk_writer.buf);
    Msg("[xrRazom] AlifeOnlineBulk: %u entities → peer %llu", m_online_bulk_count, m_online_bulk_netid);
}

void XrrNetManager::rpc_alife_entity_online(u32 host_id, pcstr section,
                                             float x, float y, float z, u16 gvid, u32 lvid, u8 alive,
                                             pcstr weapon_section, u8 active_slot,
                                             pcstr visual_name, pcstr character_name,
                                             u8 body_state, u8 mental_state, u8 movement_type,
                                             u8 flags, u8 planner_state)
{
    XrrWriter w;
    w.w_u32(host_id);
    w.w_str(section);
    w.w_f32(x); w.w_f32(y); w.w_f32(z);
    w.w_u16(gvid);
    w.w_u32(lvid);
    w.w_u8(alive);
    w.w_str(weapon_section);
    w.w_u8(active_slot);
    w.w_str(visual_name);
    w.w_str(character_name);
    // Initial AI state
    w.w_u8(body_state);
    w.w_u8(mental_state);
    w.w_u8(movement_type);
    w.w_u8(flags);
    w.w_u8(planner_state);
    send_rpc_all(XrrMsgType::ALIFE_ENTITY_ONLINE, w.buf);
}

void XrrNetManager::rpc_entity_released(u32 host_id)
{
    XrrWriter w;
    w.w_u32(host_id);
    send_rpc_all(XrrMsgType::ENTITY_RELEASED, w.buf);
}

void XrrNetManager::rpc_peer_npc_killed(u32 host_id)
{
    XrrWriter w;
    w.w_u32(host_id);
    if (!m_is_host && m_client.is_connected())
        m_rpc.send_reliable(m_client.connection(), XrrMsgType::PEER_NPC_KILLED, w.buf);
}

void XrrNetManager::send_npc_weapon_change(u32 host_id, pcstr section, u8 slot)
{
    XrrWriter w;
    w.w_u32(host_id);
    w.w_str(section);
    w.w_u8(slot);
    send_rpc_all(XrrMsgType::ALIFE_NPC_WEAPON_CHANGE, w.buf);
}

void XrrNetManager::send_npc_inventory(u64 peer_netid, u32 host_id, u16 client_id, const char* items_data)
{
    XrrWriter w;
    w.w_u32(host_id);
    w.w_u16(client_id);
    w.w_str(items_data);  // JSON-like string: "section1:count1:cond1,section2:count2:cond2,..."
    send_rpc_to(peer_netid, XrrMsgType::ALIFE_NPC_INVENTORY, w.buf);
}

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

// AI_FLAGS bit layout (matches xrr_mirror_apply.cpp)
static const u8 FLAG_CROUCH    = 0x01;
static const u8 FLAG_RUN       = 0x02;
static const u8 FLAG_SPRINT    = 0x04;
static const u8 FLAG_MENTAL_LO = 0x08;
static const u8 FLAG_MENTAL_HI = 0x10;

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

// ── Layer 3: NPC script animation replication ────────────────────────────────

void XrrNetManager::send_npc_script_anim(u32 host_id, LPCSTR anim, u8 flags)
{
    if (!anim || !anim[0]) return;
    u8 name_len = static_cast<u8>(std::min(std::strlen(anim), size_t(255)));
    XrrWriter w;
    w.w_u32(host_id);
    w.w_u8(flags);
    w.w_u8(name_len);
    w.w_raw(anim, name_len);
    send_rpc_all(XrrMsgType::ALIFE_NPC_SCRIPT_ANIM, w.buf);
}

void XrrNetManager::send_npc_script_anim_clear(u32 host_id)
{
    XrrWriter w;
    w.w_u32(host_id);
    w.w_u8(0xFFu);  // sentinel: clear all script animations
    w.w_u8(0u);     // name_len = 0
    send_rpc_all(XrrMsgType::ALIFE_NPC_SCRIPT_ANIM, w.buf);
}

