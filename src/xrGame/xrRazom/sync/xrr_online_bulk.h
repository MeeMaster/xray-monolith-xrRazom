#pragma once
#include "../core/xrr_buf.h"

class XrrSendChannel;

// ALIFE_ONLINE_BULK accumulator.
// Send-side: caller calls begin(target_netid), add_entity(...) per online entity,
// flush() to send the final chunk. Mid-flushes happen automatically when the
// chunk reaches CHUNK_ENTITIES — the wire protocol allows multiple bulk packets
// per peer, and chunking keeps each one under the GNS unreliable MTU ceiling.
//
// Recv-side: stores the host's snetid pulled from the bulk header so
// drain_pending_mirror_spawns can key player-dummy registration to the right peer.
class OnlineBulkAccumulator
{
public:
    explicit OnlineBulkAccumulator(XrrSendChannel& channel) : m_channel(channel) {}

    // Send-side
    void begin(u64 target_netid);
    void add_entity(u32 host_id, pcstr section,
                    float x, float y, float z, u16 gvid, u32 lvid, u8 alive,
                    pcstr weapon_section, u8 active_slot,
                    pcstr visual_name, pcstr character_name,
                    u8 body_state, u8 mental_state, u8 movement_type,
                    u8 flags, u8 planner_state, u8 invulnerable = 0,
                    u64 owner_netid = 0);
    void flush();

    // Recv-side
    void set_inbound_source_netid(u64 n) { m_inbound_source = n; }
    u64  inbound_source_netid() const    { return m_inbound_source; }

    // Session teardown
    void reset();

private:
    static constexpr u16 CHUNK_ENTITIES = 30;

    XrrSendChannel& m_channel;
    XrrWriter      m_writer;
    u16            m_count{ 0 };
    u64            m_target_netid{ 0 };
    u64            m_inbound_source{ 0 };
};
