#include "stdafx.h"
#include "pch_script.h"
#include "../net/xrr_net_manager.h"
#include "../core/xrr_buf.h"
#include "../core/xrr_engine_bridge.h"
#include "xrr_pstor_serialize.h"  // pstor_patch_u16
#include "Level.h"
#include "ai/stalker/ai_stalker.h"
#include "ai_object_location.h"
#include "Inventory.h"
#include "Actor.h"
#include "ai_space.h"
#include "alife_simulator.h"
#include "alife_object_registry.h"
#include "xrServer_Objects_ALife_Monsters.h"
#include "CustomMonster.h"
#include "InventoryOwner.h"
#include "GameObject.h"
#include <algorithm>
#include <cstring>

// ── A-Life entity mirroring: host → peer broadcasts ───────────────────────────
// Bulk sync of online entities, runtime deltas (entity online/released, NPC
// died, weapon change), Layer-3 script anim replication, and engine-side
// bridges (net_Spawn / Die) that gate when these fire.

void XrrNetManager::begin_online_bulk(u64 netid)
{
    m_online_bulk_writer = XrrWriter{};
    m_online_bulk_writer.w_u16(0);              // count placeholder — patched in flush
    m_online_bulk_writer.w_u64(get_my_snetid()); // host identity — read by peer to key player dummy
    m_online_bulk_netid  = netid;
    m_online_bulk_count  = 0;
}

void XrrNetManager::add_online_entity(u64 netid, u32 host_id, pcstr section,
                                       float x, float y, float z, u16 gvid, u32 lvid, u8 alive,
                                       pcstr weapon_section, u8 active_slot,
                                       pcstr visual_name, pcstr character_name,
                                       u8 body_state, u8 mental_state, u8 movement_type,
                                       u8 flags, u8 planner_state, u8 invulnerable)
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
    m_online_bulk_writer.w_u8(invulnerable);
    ++m_online_bulk_count;

    // Mid-accumulation flush when chunk threshold reached
    if (m_online_bulk_count >= XRR_ONLINE_BULK_CHUNK_ENTITIES) {
        pstor_patch_u16(m_online_bulk_writer.buf, 0, m_online_bulk_count);
        send_rpc_to(m_online_bulk_netid, XrrMsgType::ALIFE_ONLINE_BULK, m_online_bulk_writer.buf);
        Msg("[xrRazom] AlifeOnlineBulk mid-flush: %u entities → peer %llu", m_online_bulk_count, m_online_bulk_netid);
        m_online_bulk_writer = XrrWriter{};
        m_online_bulk_writer.w_u16(0);              // count placeholder for next chunk
        m_online_bulk_writer.w_u64(get_my_snetid()); // host identity repeated for each chunk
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
                                             u8 flags, u8 planner_state, u8 invulnerable)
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
    w.w_u8(invulnerable);
    send_rpc_all(XrrMsgType::ALIFE_ENTITY_ONLINE, w.buf);
}

void XrrNetManager::rpc_entity_released(u32 host_id)
{
    XrrWriter w;
    w.w_u32(host_id);
    send_rpc_all(XrrMsgType::ENTITY_RELEASED, w.buf);
}

void XrrNetManager::rpc_npc_died(u32 host_id)
{
    XrrWriter w;
    w.w_u32(host_id);
    send_rpc_all(XrrMsgType::NPC_DIED, w.buf);
}

void XrrNetManager::rpc_peer_npc_killed(u32 host_id)
{
    XrrWriter w;
    w.w_u64(get_my_snetid());  // sender netid → host resolves peer's proxy for kill attribution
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

// ── Engine bridge: object came online ─────────────────────────────────────────
// Replaces RegisterScriptCallback("game_object_on_net_spawn", on_entity_net_spawn)
// from xrr_net_server.script. Three filtering paths:
//   1. queued proxy weapon → equip via ensure_mirror_weapon, do not broadcast
//   2. peer-proxy stalker  → already known to the peer, do not broadcast
//   3. real NPC / monster  → broadcast ALIFE_ENTITY_ONLINE so peers mirror

void xrr_on_object_net_spawn(CGameObject* obj)
{
    if (!obj) return;

    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_session_active() || !mgr->is_host()) return;

    if (smart_cast<CActor*>(obj)) return;
    CCustomMonster* mon = smart_cast<CCustomMonster*>(obj);
    if (!mon) return;

    const u16 host_id = obj->ID();

    // Path 1: peer-proxy with queued initial weapon — equip and stop.
    {
        u8        qslot = 0;
        xr_string qsec;
        if (mgr->consume_proxy_spawn_weapon(host_id, qslot, qsec))
        {
            mgr->ensure_mirror_weapon(host_id, qslot, qsec.c_str());
            return;
        }
    }

    // Path 2: peer proxy without queued weapon — never broadcast.
    if (mgr->is_player_dummy(host_id)) return;

    // Path 3: regular NPC — collect data and broadcast.
    const Fvector& pos = mon->Position();
    u32 lvid = mon->ai_location().level_vertex_id();
    u16 gvid = mon->ai_location().game_vertex_id();

    pcstr section_name = obj->cNameSect().c_str();

    pcstr   weapon_sec  = "";
    u8      active_slot = 0;
    pcstr   visual_name = "";
    pcstr   char_name   = "";

    if (CAI_Stalker* stalker = smart_cast<CAI_Stalker*>(obj))
    {
        if (PIItem item = stalker->inventory().ActiveItem())
            weapon_sec = item->object().cNameSect().c_str();
        active_slot = static_cast<u8>(stalker->inventory().GetActiveSlot());
        visual_name = obj->cNameVisual().c_str();

        if (const CALifeSimulator* alife = ai().get_alife())
        {
            CSE_Abstract* se = alife->objects().object(host_id, true);
            if (auto* trader = smart_cast<CSE_ALifeTraderAbstract*>(se))
                char_name = trader->m_character_name.c_str();
        }
    }

    mgr->rpc_alife_entity_online(host_id, section_name,
                                 pos.x, pos.y, pos.z,
                                 gvid, lvid, /*alive=*/1,
                                 weapon_sec, active_slot,
                                 visual_name, char_name,
                                 /*body_state*/0, /*mental_state*/0, /*movement_type*/0,
                                 /*flags*/0, /*planner_state*/0);
}

// ── Engine bridge: entity died ────────────────────────────────────────────────
// Replaces RegisterScriptCallback("npc_on_death_callback", on_npc_death) from
// xrr_net_server.script. Fires for every CEntityAlive::Die — actor death is
// excluded so vanilla single-player flow is untouched.

void xrr_on_entity_die(CGameObject* victim)
{
    if (!victim) return;
    if (smart_cast<CActor*>(victim)) return;

    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_session_active() || !mgr->is_host()) return;

    // Player dummy death is driven by PLAYER_DIED, not NPC_DIED — skip to avoid
    // double-Die() on peers when the proxy is killed via the PLAYER_DIED handler.
    if (mgr->is_player_dummy_local(victim->ID())) return;

    mgr->rpc_npc_died(victim->ID());
}
