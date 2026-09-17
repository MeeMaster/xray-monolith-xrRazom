#include "stdafx.h"
#include "pch_script.h"
#include "xrr_online_bulk.h"
#include "../net/xrr_net_manager.h"
#include "xrr_pstor_serialize.h"  // pstor_patch_u16
#include "../../xrEngine/xr_object.h"
#include "CustomMonster.h"
#include "movement_manager.h"

float xrr_spawn_body_yaw(CObject* o)
{
    // Prefer the movement manager's heading over the XFORM: XFORM is stale between
    // net_Spawn and the first UpdateCL rotate — a host save-load spawned mirrors at
    // the save's stale angle, and anim-controlled ones stuck there. m_body.current.yaw
    // is right from spawn (seeded o_torso), and for dormant NPCs no settle ever fixes.
    if (auto* mon = smart_cast<CCustomMonster*>(o))
        return mon->movement().m_body.current.yaw;
    // Actor / avatar / crow: XFORM heading (the actor's o_Angle is kept in
    // sync with o_torso by the engine, so its spawn XFORM is already right).
    float h, p, b;
    o->XFORM().getHPB(h, p, b);
    return -h;   // getHPB heading = -rotateY angle (see header note)
}

void OnlineBulkAccumulator::begin(u64 target_netid)
{
    m_writer = XrrWriter{};
    m_writer.w_u16(0);                         // count placeholder — patched in flush
    m_writer.w_u64(m_mgr.get_my_snetid());     // host identity — read by peer to key player dummy
    m_target_netid = target_netid;
    m_count        = 0;
}

void OnlineBulkAccumulator::add_entity(const PendingMirrorSpawn& e)
{
    e.write(m_writer);
    ++m_count;

    // Mid-accumulation flush when chunk threshold reached
    if (m_count >= CHUNK_ENTITIES)
    {
        pstor_patch_u16(m_writer.buf, 0, m_count);
        m_mgr.send_rpc_to(m_target_netid, XrrMsgType::ALIFE_ONLINE_BULK, m_writer.buf);
        Msg("[xrRazom] AlifeOnlineBulk mid-flush: %u entities → peer %llu", m_count, m_target_netid);
        m_writer = XrrWriter{};
        m_writer.w_u16(0);                         // count placeholder for next chunk
        m_writer.w_u64(m_mgr.get_my_snetid());     // host identity repeated for each chunk
        m_count = 0;
    }
}

void OnlineBulkAccumulator::flush()
{
    // Guard: mid-accumulation flush may have already drained the last chunk
    if (m_count == 0) return;

    pstor_patch_u16(m_writer.buf, 0, m_count);
    m_mgr.send_rpc_to(m_target_netid, XrrMsgType::ALIFE_ONLINE_BULK, m_writer.buf);
    Msg("[xrRazom] AlifeOnlineBulk: %u entities → peer %llu", m_count, m_target_netid);
}

void OnlineBulkAccumulator::reset()
{
    m_writer.buf.clear();
    m_count          = 0;
    m_target_netid   = 0;
    m_inbound_source = 0;
}
