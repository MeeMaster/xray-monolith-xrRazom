#include "stdafx.h"
#include "pch_script.h"
#include "xrr_online_bulk.h"
#include "../net/xrr_send_channel.h"
#include "xrr_pstor_serialize.h"  // pstor_patch_u16
#include "xrr_sync_uid.h"          // xrr_uid_for_host_id — never-recycled NPC identity

void OnlineBulkAccumulator::begin(u64 target_netid)
{
    m_writer = XrrWriter{};
    m_writer.w_u16(0);                         // count placeholder — patched in flush
    m_writer.w_u64(m_channel.get_my_snetid());     // host identity — read by peer to key player dummy
    m_target_netid = target_netid;
    m_count        = 0;
}

void OnlineBulkAccumulator::add_entity(u32 host_id, pcstr section,
                                       float x, float y, float z, u16 gvid, u32 lvid, u8 alive,
                                       pcstr weapon_section, u8 active_slot,
                                       pcstr visual_name, pcstr character_name,
                                       u8 body_state, u8 mental_state, u8 movement_type,
                                       u8 flags, u8 planner_state, u8 invulnerable,
                                       u64 owner_netid)
{
    m_writer.w_u32(host_id);
    m_writer.w_u32(xrr_uid_for_host_id(host_id));   // never-recycled identity (peer keys mirror map on this)
    m_writer.w_str(section);
    m_writer.w_f32(x);
    m_writer.w_f32(y);
    m_writer.w_f32(z);
    m_writer.w_u16(gvid);
    m_writer.w_u32(lvid);
    m_writer.w_u8(alive);
    m_writer.w_str(weapon_section);
    m_writer.w_u8(active_slot);
    m_writer.w_str(visual_name);
    m_writer.w_str(character_name);
    // Initial AI state for spawn-time animation sync
    m_writer.w_u8(body_state);
    m_writer.w_u8(mental_state);
    m_writer.w_u8(movement_type);
    m_writer.w_u8(flags);
    m_writer.w_u8(planner_state);
    m_writer.w_u8(invulnerable);
    // Owner netid — non-zero only for player-dummy entries (planner_state == 254).
    // Used by drain_pending_mirror_spawns to register the dummy under the right peer.
    m_writer.w_u64(owner_netid);
    ++m_count;

    // Mid-accumulation flush when chunk threshold reached
    if (m_count >= CHUNK_ENTITIES)
    {
        pstor_patch_u16(m_writer.buf, 0, m_count);
        m_channel.send_rpc_to(m_target_netid, XrrMsgType::ALIFE_ONLINE_BULK, m_writer.buf);
        Msg("[xrRazom] AlifeOnlineBulk mid-flush: %u entities → peer %llu", m_count, m_target_netid);
        m_writer = XrrWriter{};
        m_writer.w_u16(0);                         // count placeholder for next chunk
        m_writer.w_u64(m_channel.get_my_snetid());     // host identity repeated for each chunk
        m_count = 0;
    }
}

void OnlineBulkAccumulator::flush()
{
    // Guard: mid-accumulation flush may have already drained the last chunk
    if (m_count == 0) return;

    pstor_patch_u16(m_writer.buf, 0, m_count);
    m_channel.send_rpc_to(m_target_netid, XrrMsgType::ALIFE_ONLINE_BULK, m_writer.buf);
    Msg("[xrRazom] AlifeOnlineBulk: %u entities → peer %llu", m_count, m_target_netid);
}

void OnlineBulkAccumulator::reset()
{
    m_writer.buf.clear();
    m_count          = 0;
    m_target_netid   = 0;
    m_inbound_source = 0;
}
