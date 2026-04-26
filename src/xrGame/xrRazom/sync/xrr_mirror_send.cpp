#include "stdafx.h"
#include "pch_script.h"
#include "../net/xrr_net_manager.h"
#include "../core/xrr_buf.h"
#include "xrr_pstor_serialize.h"
#include "Level.h"
#include "ai/stalker/ai_stalker.h"
#include <algorithm>

// ── A-Life entity mirroring sends ─────────────────────────────────────────────
// Host → peers: bulk sync of online entities, runtime deltas (weapon change,
// inventory), and Layer 3 script animation replication.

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

void XrrNetManager::send_grenade_throw(u32 thrower_id, pcstr section, Fvector origin, Fvector vel)
{
    XrrWriter w;
    w.w_u32(thrower_id);
    w.w_str(section);
    w.w_f32(origin.x); w.w_f32(origin.y); w.w_f32(origin.z);
    w.w_f32(vel.x);    w.w_f32(vel.y);    w.w_f32(vel.z);
    send_rpc_all(XrrMsgType::GRENADE_THROW, w.buf);
}

// Engine-bridge free function — called from Missile.cpp via xrr_engine_bridge.h
void xrr_send_grenade_throw(u32 thrower_id, pcstr section)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr) return;
    if (mgr->is_mirror_client(u16(thrower_id))) return;  // skip mirrors
    CObject* obj = Level().Objects.net_Find(thrower_id);
    CAI_Stalker* st = smart_cast<CAI_Stalker*>(obj);
    if (!st) return;
    // Send computed origin + velocity — already valid from host AI throw decision.
    // Peer uses these directly; no need to recompute throw params on the mirror stalker.
    mgr->send_grenade_throw(thrower_id, section, st->computed_throw_position(), st->throw_velocity());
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
