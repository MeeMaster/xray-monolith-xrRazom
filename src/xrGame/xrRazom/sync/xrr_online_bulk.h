#pragma once
#include "../core/xrr_buf.h"
#include "../mirror/xrr_mirror_registry.h"   // PendingMirrorSpawn — the entry's wire form

class XrrNetManager;

// Body yaw of a live object in rotateY convention (same as the AI bulk's AI_YAW).
// getHPB heading is the negated rotateY angle for every class we mirror — stalker
// XFORM is rotateY(m_body.current.yaw), monsters and actor likewise. Used by every
// ALIFE_ENTITY_ONLINE / ALIFE_ONLINE_BULK writer so mirrors spawn facing the host's heading.
float xrr_spawn_body_yaw(class CObject* o);

// planner_state doubles as an entity-kind marker. 255 is u8(-1), which the spawn
// apply reads as "no planner override"; 254 says the record is a player avatar.
constexpr u8 XRR_PLANNER_PLAYER_DUMMY = 254;
constexpr u8 XRR_PLANNER_NPC          = 255;

// The one filler for a creature's spawn record. Both senders go through it —
// ALIFE_ONLINE_BULK at join and ALIFE_ENTITY_ONLINE at runtime — so a mirror
// minted mid-session matches one minted from the join snapshot. Filling this
// twice by hand is how the runtime path came to ship a default planner_state.
//
// pose_observable is false at the net_Spawn seam, which is the one thing the two
// senders genuinely do not share: nothing there has run yet, so body/mental/
// movement would be read out of a just-constructed movement manager. Say so
// rather than sampling it — see derive_stalker_initial_state.
void xrr_fill_creature_record(struct PendingMirrorSpawn& e, class CObject* o,
                              class CCustomMonster* mon, u16 host_id, pcstr section,
                              bool pose_observable);

// ALIFE_ONLINE_BULK accumulator. Send-side: begin(target_netid), add_entity(...) per
// online entity, flush() for the final chunk — mid-flushes fire at CHUNK_ENTITIES,
// which the GNS unreliable MTU ceiling bounds. Recv-side: stores the host's snetid
// from the bulk header so drain_pending_mirror_spawns can key dummy registration.
class OnlineBulkAccumulator
{
public:
    explicit OnlineBulkAccumulator(XrrNetManager& mgr) : m_mgr(mgr) {}

    // Send-side
    void begin(u64 target_netid);
    void add_entity(const PendingMirrorSpawn& e);
    void flush();

    // Recv-side
    void set_inbound_source_netid(u64 n) { m_inbound_source = n; }
    u64  inbound_source_netid() const    { return m_inbound_source; }

    // Session teardown
    void reset();

private:
    static constexpr u16 CHUNK_ENTITIES = 30;

    XrrNetManager& m_mgr;
    XrrWriter      m_writer;
    u16            m_count{ 0 };
    u64            m_target_netid{ 0 };
    u64            m_inbound_source{ 0 };
};
