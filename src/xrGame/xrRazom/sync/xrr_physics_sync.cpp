#include "stdafx.h"
#include "pch_script.h"
#include "xrr_physics_sync.h"
#include "xrr_telekinesis_sync.h"
#include "xrr_world_items.h"
#include "../net/xrr_net_manager.h"
#include "../net/xrr_net_rpc.h"
#include "../core/xrr_engine_bridge.h"
#include "Level.h"
#include "../../xrEngine/xr_object_list.h"
#include "PhysicsShellHolder.h"
#include "Entity.h"
#include "GameObject.h"
#include "inventory_item.h"
#include "Artefact.h"
#include "ExplosiveItem.h"
#include "../../xrServerEntities/PHSynchronize.h"
#include "../../xrphysics/PhysicsShell.h"
#include "alife_simulator.h"
#include "alife_object_registry.h"
#include "xrServer_Objects_ALife.h"
#include "ai_space.h"

// ── Wire format constants ──────────────────────────────────────────────────

static constexpr u8  FLAG_ENABLED     = 0x01;
static constexpr u8  FLAG_HAS_LINVEL  = 0x02;
static constexpr u8  FLAG_HAS_ANGVEL  = 0x04;

static constexpr float VEL_Q16_MIN    = -32.f;
static constexpr float VEL_Q16_MAX    =  32.f;
static constexpr float AVEL_Q16_MIN   = -32.f;
static constexpr float AVEL_Q16_MAX   =  32.f;

// ── Thresholds ─────────────────────────────────────────────────────────────

static constexpr u32   TICK_PERIOD_MS       = 100;   // 10 Hz correction
static constexpr u32   SCAN_EVERY_N_TICKS   = 10;    // proximity scan at 1 Hz (every 10 ticks at 10Hz)
static constexpr float POS_DELTA_SQ         = 0.03f * 0.03f;  // 3 cm
static constexpr float QUAT_DOT_THRESHOLD   = 0.9998f;        // ~2 degrees
static constexpr float DISPLACED_SQ         = 0.10f * 0.10f;  // 10 cm from spawn
static constexpr float SETTLED_DISPLACED_SQ = 0.30f * 0.30f;  // 30 cm from settled pos to re-track
static constexpr float SCAN_RANGE           = 50.f;
static constexpr float CULL_RANGE_SQ        = 100.f * 100.f;
static constexpr u32   GRACE_MS             = 3000;
static constexpr u32   SETTLE_MS            = 3000;
static constexpr float LINVEL_ZERO_SQ       = 0.001f;
static constexpr float ANGVEL_ZERO_SQ       = 0.001f;

// ── Correction constants (tunable) ─────────────────────────────────────────

static constexpr float CORRECTION_MIN_SQ    = 0.05f * 0.05f;  // <5cm: ignore drift
static constexpr float CORRECTION_SNAP_SQ   = 0.50f * 0.50f;  // >50cm: hard snap (velocity zeroed)
static constexpr float VEL_CORRECTION_K     = 5.0f;            // velocity nudge: close gap in ~0.2s
static constexpr float QUAT_SLERP_FACTOR    = 0.08f;           // gentle rotation correction

// ── Item freeze constants ─────────────────────────────────────────────────

static constexpr u32   FREEZE_SCAN_MS       = 1000;  // 1 Hz scan for settled items

// ── Helpers ────────────────────────────────────────────────────────────────

static bool is_physics_prop(CObject* obj)
{
    CGameObject* go = smart_cast<CGameObject*>(obj);
    if (!go) return false;
    if (smart_cast<CEntity*>(obj)) return false;
    // CInventoryItem covers actual pickupables (food, weapons, ammo) AND
    // CExplosiveItem (barrels / fuelcans).  Exclude the former — they ride
    // the world-item channel — but treat explosives as physics props so
    // kicks, hits, and explosion-area shoves replicate to peers.  Artefact
    // is also a CInventoryItem subclass and has its own sync channel; it's
    // implicitly carved out because artefacts always smart_cast to
    // CInventoryItem but never to CExplosiveItem.
    if (smart_cast<CInventoryItem*>(obj) && !smart_cast<CExplosiveItem*>(obj))
        return false;
    CPhysicsShellHolder* psh = go->cast_physics_shell_holder();
    if (!psh || !psh->PPhysicsShell()) return false;
    if (psh->PHGetSyncItemsNumber() == 0) return false;
    return true;
}

static float dist_sq_to_nearest_player(const Fvector& pos, const Fvector& host_pos,
                                        const Fvector* peer_pos)
{
    float d = host_pos.distance_to_sqr(pos);
    if (peer_pos)
    {
        float dp = peer_pos->distance_to_sqr(pos);
        if (dp < d) d = dp;
    }
    return d;
}

static bool get_player_positions(XrrNetManager* mgr, Fvector& host_pos, Fvector& peer_pos,
                                  bool& have_peer)
{
    have_peer = false;
    CObject* actor = Level().CurrentEntity();
    if (!actor) return false;
    host_pos = actor->Position();

    for (u32 hid : mgr->player_dummy_host_ids())
    {
        CObject* dummy = Level().Objects.net_Find(static_cast<u16>(hid));
        if (dummy)
        {
            peer_pos = dummy->Position();
            have_peer = true;
            break;
        }
    }
    return true;
}

static CObject* resolve_object(u16 id)
{
    CObject* obj = Level().Objects.net_Find(id);
    if (obj) return obj;
    u16 local_id = xrr_host_to_local_item_id(id);
    if (local_id != u16(-1))
        obj = Level().Objects.net_Find(local_id);
    return obj;
}

// ── Wire write / read helpers ──────────────────────────────────────────────

static void write_phys_entry(XrrWriter& w, u16 object_id, const SPHNetState& st)
{
    u8 flags = 0;
    if (st.enabled)                                         flags |= FLAG_ENABLED;
    bool has_lv = st.linear_vel.square_magnitude()  > LINVEL_ZERO_SQ;
    bool has_av = st.angular_vel.square_magnitude() > ANGVEL_ZERO_SQ;
    if (has_lv)                                             flags |= FLAG_HAS_LINVEL;
    if (has_av)                                             flags |= FLAG_HAS_ANGVEL;

    w.w_u16(object_id);
    w.w_u8(flags);
    w.w_f32(st.position.x);
    w.w_f32(st.position.y);
    w.w_f32(st.position.z);
    w.w_float_q8(st.quaternion.x, -1.f, 1.f);
    w.w_float_q8(st.quaternion.y, -1.f, 1.f);
    w.w_float_q8(st.quaternion.z, -1.f, 1.f);
    w.w_float_q8(st.quaternion.w, -1.f, 1.f);

    if (has_lv)
    {
        w.w_float_q16(st.linear_vel.x, VEL_Q16_MIN, VEL_Q16_MAX);
        w.w_float_q16(st.linear_vel.y, VEL_Q16_MIN, VEL_Q16_MAX);
        w.w_float_q16(st.linear_vel.z, VEL_Q16_MIN, VEL_Q16_MAX);
    }
    if (has_av)
    {
        w.w_float_q16(st.angular_vel.x, AVEL_Q16_MIN, AVEL_Q16_MAX);
        w.w_float_q16(st.angular_vel.y, AVEL_Q16_MIN, AVEL_Q16_MAX);
        w.w_float_q16(st.angular_vel.z, AVEL_Q16_MIN, AVEL_Q16_MAX);
    }
}

static bool read_phys_entry(XrrReader& rd, u16& out_id, SPHNetState& st)
{
    out_id = rd.r_u16();
    u8 flags = rd.r_u8();
    st.position.x = rd.r_f32();
    st.position.y = rd.r_f32();
    st.position.z = rd.r_f32();
    st.quaternion.x = rd.r_float_q8(-1.f, 1.f);
    st.quaternion.y = rd.r_float_q8(-1.f, 1.f);
    st.quaternion.z = rd.r_float_q8(-1.f, 1.f);
    st.quaternion.w = rd.r_float_q8(-1.f, 1.f);
    st.previous_position = st.position;
    st.previous_quaternion = st.quaternion;
    st.enabled = !!(flags & FLAG_ENABLED);

    if (flags & FLAG_HAS_LINVEL)
    {
        st.linear_vel.x = rd.r_float_q16(VEL_Q16_MIN, VEL_Q16_MAX);
        st.linear_vel.y = rd.r_float_q16(VEL_Q16_MIN, VEL_Q16_MAX);
        st.linear_vel.z = rd.r_float_q16(VEL_Q16_MIN, VEL_Q16_MAX);
    }
    else
        st.linear_vel.set(0.f, 0.f, 0.f);

    if (flags & FLAG_HAS_ANGVEL)
    {
        st.angular_vel.x = rd.r_float_q16(AVEL_Q16_MIN, AVEL_Q16_MAX);
        st.angular_vel.y = rd.r_float_q16(AVEL_Q16_MIN, AVEL_Q16_MAX);
        st.angular_vel.z = rd.r_float_q16(AVEL_Q16_MIN, AVEL_Q16_MAX);
    }
    else
        st.angular_vel.set(0.f, 0.f, 0.f);

    st.force.set(0.f, 0.f, 0.f);
    st.torque.set(0.f, 0.f, 0.f);

    return rd.good();
}

// ── XrrPhysBroadcast ───────────────────────────────────────────────────────

void XrrPhysBroadcast::mark_interesting(u16 object_id)
{
    m_settled.erase(object_id);
    m_frozen_items.erase(object_id);

    if (m_tracked.count(object_id)) return;

    PhysSyncEntry e{};
    e.last_sent_tick    = 0;
    e.last_changed_tick = Device.dwTimeGlobal;
    e.last_sent_pos.set(0.f, 0.f, 0.f);
    e.last_scan_pos.set(0.f, 0.f, 0.f);
    e.last_sent_qx = e.last_sent_qy = e.last_sent_qz = 0.f;
    e.last_sent_qw = 1.f;
    e.grace_expire  = 0;
    m_tracked[object_id] = e;

    CObject* obj = g_pGameLevel ? Level().Objects.net_Find(object_id) : nullptr;
    // Freeze settled props for performance, but never freeze explosives —
    // they must stay interactive so a kick / shot after settling still
    // works.  Artefacts excluded as before (separate sync channel).
    if (obj && smart_cast<CInventoryItem*>(obj)
        && !smart_cast<CArtefact*>(obj)
        && !smart_cast<CExplosiveItem*>(obj))
        add_freeze_candidate(object_id);

    Msg("[xrRazom] PHYS mark_interesting id=%u section=%s tracked=%u",
        object_id, obj ? obj->cNameSect().c_str() : "?",
        static_cast<u32>(m_tracked.size()));
}

void XrrPhysBroadcast::mark_explosion_area(const Fvector& center, float radius)
{
    if (!g_pGameLevel) return;
    const float r_sq = radius * radius;
    CObjectList& list = Level().Objects;
    const u32 n = list.o_count();

    for (u32 i = 0; i < n; ++i)
    {
        CObject* obj = list.o_get_by_iterator(i);
        if (!obj) continue;
        if (center.distance_to_sqr(obj->Position()) > r_sq) continue;

        if (is_physics_prop(obj))
        {
            mark_interesting(obj->ID());
        }
        else if (smart_cast<CInventoryItem*>(obj) && !smart_cast<CArtefact*>(obj))
        {
            add_freeze_candidate(obj->ID());
        }
    }
}

void XrrPhysBroadcast::add_freeze_candidate(u16 object_id)
{
    if (m_frozen_items.count(object_id)) return;
    m_freeze_candidates.insert(object_id);
}

void XrrPhysBroadcast::on_object_destroyed(u16 id)
{
    m_tracked.erase(id);
    m_settled.erase(id);
    m_frozen_items.erase(id);
    m_push_debounce.erase(id);
    m_freeze_candidates.erase(id);
}

void XrrPhysBroadcast::reset()
{
    m_tracked.clear();
    m_settled.clear();
    m_push_debounce.clear();
    m_frozen_items.clear();
    m_freeze_candidates.clear();
    m_accum = 0;
    m_tick  = 0;
    m_peer_accum = 0;
    m_peer_tick  = 0;
    m_freeze_accum = 0;
    m_peer_prev_valid = false;
}

// ── Item freeze: make settled CInventoryItem non-interactive ──────────────

static void frozen_item_contact_cb(bool& do_colide, bool bo1, dContact& c,
                                    SGameMtl* material_1, SGameMtl* material_2)
{
    do_colide = false;
}

void XrrPhysBroadcast::freeze_settled_items()
{
    if (!g_pGameLevel) return;
    if (m_freeze_candidates.empty()) return;

    for (auto it = m_freeze_candidates.begin(); it != m_freeze_candidates.end(); )
    {
        const u16 id = *it;
        CObject* obj = Level().Objects.net_Find(id);
        if (!obj)
        {
            it = m_freeze_candidates.erase(it);
            continue;
        }

        CGameObject* go = smart_cast<CGameObject*>(obj);
        if (!go) { it = m_freeze_candidates.erase(it); continue; }

        CPhysicsShellHolder* psh = go->cast_physics_shell_holder();
        if (!psh) { it = m_freeze_candidates.erase(it); continue; }

        CPhysicsShell* shell = psh->PPhysicsShell();
        if (!shell || !shell->isActive())
        {
            it = m_freeze_candidates.erase(it);
            continue;
        }

        if (psh->PHGetSyncItemsNumber() == 0) { ++it; continue; }

        CPHSynchronize* sync = psh->PHGetSyncItem(0);
        if (!sync) { ++it; continue; }

        SPHNetState st;
        sync->get_State(st);
        if (st.enabled) { ++it; continue; }

        const u16 ne = shell->get_ElementsNumber();
        for (u16 e = 0; e < ne; ++e)
        {
            CPhysicsElement* elem = shell->get_ElementByStoreOrder(e);
            if (!elem) continue;
            elem->set_ObjectContactCallback(frozen_item_contact_cb);
            elem->set_ApplyByGravity(false);
        }
        shell->Disable();
        m_frozen_items.insert(id);
        it = m_freeze_candidates.erase(it);
    }
}

// ── Host tick: broadcast correction state at 10 Hz ────────────────────────

void XrrPhysBroadcast::on_host_tick(u32 dt_ms, XrrNetManager* mgr)
{
    m_freeze_accum += dt_ms;
    if (m_freeze_accum >= FREEZE_SCAN_MS)
    {
        m_freeze_accum -= FREEZE_SCAN_MS;
        freeze_settled_items();
    }

    m_accum += dt_ms;
    if (m_accum < TICK_PERIOD_MS) return;
    m_accum -= TICK_PERIOD_MS;
    ++m_tick;

    if (!g_pGameLevel) return;

    // if ((m_tick % 120) == 1)
    //     Msg("[xrRazom] PHYS on_host_tick alive, tick=%u tracked=%u",
    //         m_tick, static_cast<u32>(m_tracked.size()));

    Fvector host_pos, peer_pos;
    bool have_peer = false;
    if (!get_player_positions(mgr, host_pos, peer_pos, have_peer))
        return;

    const Fvector* pp = have_peer ? &peer_pos : nullptr;
    const u32 now = Device.dwTimeGlobal;

    // Proximity scan every 1s — find newly interesting objects
    if ((m_tick % SCAN_EVERY_N_TICKS) == 0)
    {
        CObjectList& list = Level().Objects;
        const u32 n = list.o_count();
        const float scan_sq = SCAN_RANGE * SCAN_RANGE;

        const CALifeSimulator* alife = ai().get_alife();

        for (u32 i = 0; i < n; ++i)
        {
            CObject* obj = list.o_get_by_iterator(i);
            if (!obj) continue;
            if (m_tracked.count(obj->ID())) continue;
            if (!is_physics_prop(obj)) continue;

            if (dist_sq_to_nearest_player(obj->Position(), host_pos, pp) > scan_sq) continue;

            // Re-check settled objects: did they move from where they settled?
            auto sit = m_settled.find(obj->ID());
            if (sit != m_settled.end())
            {
                if (obj->Position().distance_to_sqr(sit->second) < SETTLED_DISPLACED_SQ)
                    continue;  // still at settled position
                // moved since settling — re-track
            }
            else if (alife)
            {
                CSE_Abstract* se = alife->objects().object(obj->ID(), true);
                if (se && obj->Position().distance_to_sqr(se->o_Position) < DISPLACED_SQ)
                    continue;  // never moved from spawn
            }

            mark_interesting(obj->ID());
        }

        xrr_tele_mark_grabbed_interesting(mgr);
    }

    // Main loop: gather state for tracked objects
    XrrWriter w;
    w.w_u32(now);
    u16 count = 0;
    size_t count_offset = w.buf.size();
    w.w_u16(0);  // placeholder

    xr_vector<u16> to_erase;

    for (auto& kv : m_tracked)
    {
        const u16 id = kv.first;
        PhysSyncEntry& entry = kv.second;

        CObject* obj = Level().Objects.net_Find(id);
        if (!obj || !is_physics_prop(obj))
        {
            to_erase.push_back(id);
            continue;
        }

        CPhysicsShellHolder* psh = smart_cast<CGameObject*>(obj)->cast_physics_shell_holder();
        CPHSynchronize* sync = psh->PHGetSyncItem(0);
        if (!sync) { to_erase.push_back(id); continue; }

        SPHNetState st;
        sync->get_State(st);

        // Telekinetically grabbed objects bypass distance cull and settle
        const bool tele_grabbed = xrr_tele_is_grabbed(id);

        // Distance cull
        float d_sq = dist_sq_to_nearest_player(st.position, host_pos, pp);
        if (!tele_grabbed && d_sq > CULL_RANGE_SQ)
        {
            if (entry.grace_expire == 0)
                entry.grace_expire = now + GRACE_MS;
            else if (now >= entry.grace_expire)
            {
                to_erase.push_back(id);
                continue;
            }
        }
        else
        {
            entry.grace_expire = 0;
        }

        // Detect whether the object is still moving
        float scan_d_sq = entry.last_scan_pos.distance_to_sqr(st.position);
        entry.last_scan_pos = st.position;
        if (scan_d_sq > POS_DELTA_SQ)
            entry.last_changed_tick = now;

        // Settle detection — store XFORM position (matches scan comparison source)
        if (!tele_grabbed && now - entry.last_changed_tick > SETTLE_MS)
        {
            m_settled[id] = obj->Position();
            to_erase.push_back(id);
            continue;
        }

        // Delta check — skip if nothing changed since last send
        {
            float pos_d_sq = entry.last_sent_pos.distance_to_sqr(st.position);
            float qdot = entry.last_sent_qx * st.quaternion.x
                       + entry.last_sent_qy * st.quaternion.y
                       + entry.last_sent_qz * st.quaternion.z
                       + entry.last_sent_qw * st.quaternion.w;
            if (qdot < 0.f) qdot = -qdot;

            if (pos_d_sq < POS_DELTA_SQ && qdot > QUAT_DOT_THRESHOLD)
                continue;
        }

        // Check chunk limit before writing
        if (w.buf.size() > XRR_BULK_CHUNK_BYTES - 40)
        {
            memcpy(w.buf.data() + count_offset, &count, 2);
            mgr->send_rpc_all_unreliable(XrrMsgType::PHYS_STATE_BULK, w.buf);

            w.buf.clear();
            w.w_u32(now);
            count = 0;
            count_offset = w.buf.size();
            w.w_u16(0);
        }

        write_phys_entry(w, id, st);
        ++count;

        entry.last_sent_tick = now;
        entry.last_sent_pos  = st.position;
        entry.last_sent_qx   = st.quaternion.x;
        entry.last_sent_qy   = st.quaternion.y;
        entry.last_sent_qz   = st.quaternion.z;
        entry.last_sent_qw   = st.quaternion.w;
    }

    for (u16 id : to_erase)
        m_tracked.erase(id);

    if (count > 0)
    {
        memcpy(w.buf.data() + count_offset, &count, 2);
        mgr->send_rpc_all_unreliable(XrrMsgType::PHYS_STATE_BULK, w.buf);
    }

    xrr_tele_host_tick(mgr);
}

// ── Peer tick: contact push detection + housekeeping ──────────────────────

static constexpr float PUSH_RANGE_SQ       = 1.2f * 1.2f;
static constexpr u32   PUSH_DEBOUNCE_MS    = 100;     // min ms between pushes per object
static constexpr float PUSH_MIN_DELTA_SQ   = 0.02f * 0.02f;  // 2cm per tick (~0.2 m/s at 10Hz)
static constexpr u16   PUSH_STATE_FLAG     = 0xFFFF;  // bone_id sentinel: state report, not impulse

void XrrPhysBroadcast::detect_contact_push(XrrNetManager* mgr)
{
    if (!g_pGameLevel) return;

    CObject* actor = Level().CurrentEntity();
    if (!actor) return;

    const Fvector& pos = actor->Position();

    if (!m_peer_prev_valid)
    {
        m_peer_prev_pos   = pos;
        m_peer_prev_valid = true;
        return;
    }

    Fvector delta;
    delta.sub(pos, m_peer_prev_pos);
    float speed_sq = delta.square_magnitude();
    m_peer_prev_pos = pos;

    if (speed_sq < PUSH_MIN_DELTA_SQ)
        return;

    Fvector dir;
    dir.set(delta).normalize_safe();

    const u32 now = Device.dwTimeGlobal;
    CObjectList& list = Level().Objects;
    const u32 n = list.o_count();

    for (u32 i = 0; i < n; ++i)
    {
        CObject* obj = list.o_get_by_iterator(i);
        if (!obj) continue;

        float d_sq = pos.distance_to_sqr(obj->Position());
        if (d_sq > PUSH_RANGE_SQ) continue;
        if (!is_physics_prop(obj)) continue;

        Fvector to_obj;
        to_obj.sub(obj->Position(), pos);
        if (dir.dotproduct(to_obj) <= 0.f) continue;

        auto it = m_push_debounce.find(obj->ID());
        if (it != m_push_debounce.end() && now - it->second < PUSH_DEBOUNCE_MS)
            continue;
        m_push_debounce[obj->ID()] = now;

        CPhysicsShellHolder* psh = smart_cast<CGameObject*>(obj)->cast_physics_shell_holder();
        CPHSynchronize* sync = psh->PHGetSyncItem(0);
        if (!sync) continue;

        SPHNetState st;
        sync->get_State(st);

        u16 wire_id = obj->ID();
        u32 host_id = xrr_local_to_host_item_id(wire_id);
        if (host_id != 0)
            wire_id = static_cast<u16>(host_id);

        // Send actual crate state: position in "hit_pos" slots, velocity in "dir" slots
        XrrWriter w;
        w.w_u16(wire_id);
        w.w_f32(st.position.x);    w.w_f32(st.position.y);    w.w_f32(st.position.z);
        w.w_f32(st.linear_vel.x);  w.w_f32(st.linear_vel.y);  w.w_f32(st.linear_vel.z);
        w.w_f32(0.f);              // impulse field unused
        w.w_u16(PUSH_STATE_FLAG);  // sentinel: state report, not impulse

        mgr->send_to_host_reliable(XrrMsgType::PHYS_IMPULSE, w.buf);
    }

    // Expire stale push debounce entries
    for (auto it = m_push_debounce.begin(); it != m_push_debounce.end(); )
    {
        if (now - it->second > 2000)
            it = m_push_debounce.erase(it);
        else
            ++it;
    }
}

void XrrPhysBroadcast::on_peer_tick(u32 dt_ms, XrrNetManager* mgr)
{
    m_freeze_accum += dt_ms;
    if (m_freeze_accum >= FREEZE_SCAN_MS)
    {
        m_freeze_accum -= FREEZE_SCAN_MS;
        freeze_settled_items();
    }

    m_peer_accum += dt_ms;
    if (m_peer_accum < TICK_PERIOD_MS) return;
    m_peer_accum -= TICK_PERIOD_MS;
    ++m_peer_tick;

    detect_contact_push(mgr);
}

// ── Peer handler: PHYS_STATE_BULK — velocity correction ─────────────────

void xrr_handle_phys_state_bulk(XrrReader& rd)
{
    if (!g_pGameLevel) return;

    const u32 server_tick = rd.r_u32();
    (void)server_tick;
    const u16 count = rd.r_u16();

    u16 applied = 0, snapped = 0;
    for (u16 i = 0; i < count; ++i)
    {
        u16 object_id;
        SPHNetState host_st;
        if (!read_phys_entry(rd, object_id, host_st)) break;

        CObject* obj = resolve_object(object_id);
        if (!obj || !is_physics_prop(obj)) continue;

        CPhysicsShellHolder* psh = smart_cast<CGameObject*>(obj)->cast_physics_shell_holder();
        CPHSynchronize* sync = psh->PHGetSyncItem(0);
        if (!sync) continue;

        // Telekinesis-grabbed: feed target to per-frame interpolation instead
        // of touching the physics shell (which is disabled during grab).
        if (xrr_tele_is_peer_grabbed(obj->ID()))
        {
            xrr_tele_peer_set_target(obj->ID(), host_st.position, host_st.quaternion);
            ++applied;
            continue;
        }

        if (xrr_tele_in_throw_grace(obj->ID()))
            continue;

        SPHNetState local_st;
        sync->get_State(local_st);

        Fvector error;
        error.sub(host_st.position, local_st.position);
        float error_sq = error.square_magnitude();

        if (error_sq < CORRECTION_MIN_SQ)
            continue;

        if (error_sq > CORRECTION_SNAP_SQ)
        {
            host_st.enabled = true;
            host_st.linear_vel.set(0.f, 0.f, 0.f);
            host_st.angular_vel.set(0.f, 0.f, 0.f);
            sync->set_State(host_st);
            Fmatrix m;
            m.mk_xform(host_st.quaternion, host_st.position);
            psh->XFORM().set(m);
            ++snapped;
            ++applied;
            continue;
        }

        // Velocity correction: nudge velocity toward host position instead of
        // teleporting. The object drifts there naturally without visual jumps.
        SPHNetState blended = local_st;
        Fvector vel_nudge;
        vel_nudge.set(error);
        vel_nudge.mul(VEL_CORRECTION_K);
        blended.linear_vel.add(vel_nudge);
        blended.quaternion.slerp(local_st.quaternion, host_st.quaternion, QUAT_SLERP_FACTOR);
        blended.enabled = true;
        sync->set_State(blended);

        ++applied;
    }

    if (applied > 0)
        Msg("[xrRazom] PHYS BULK correction=%u/%u snapped=%u",
            applied, count, snapped);
}

// ── Handler: PHYS_IMPULSE — apply replicated impulse or peer state report ─

static constexpr float PUSH_VEL_BLEND = 0.3f;  // how much to blend toward peer velocity

void xrr_handle_phys_impulse(XrrReader& rd)
{
    if (!g_pGameLevel) return;

    const u16 target_id = rd.r_u16();
    Fvector field_pos, field_dir;
    field_pos.x = rd.r_f32(); field_pos.y = rd.r_f32(); field_pos.z = rd.r_f32();
    field_dir.x = rd.r_f32(); field_dir.y = rd.r_f32(); field_dir.z = rd.r_f32();
    const float impulse = rd.r_f32();
    const u16 bone_id   = rd.r_u16();

    CObject* obj = resolve_object(target_id);
    if (!obj || !is_physics_prop(obj)) return;

    CPhysicsShellHolder* psh = smart_cast<CGameObject*>(obj)->cast_physics_shell_holder();
    CPhysicsShell* shell = psh->PPhysicsShell();
    if (!shell) return;

    XrrNetManager* mgr = XrrNetManager::get();

    if (bone_id == PUSH_STATE_FLAG)
    {
        // Peer contact-push state report: field_pos = peer crate position,
        // field_dir = peer crate velocity. Apply velocity nudge on host so
        // host physics moves the crate toward where the peer sees it.
        CPHSynchronize* sync = psh->PHGetSyncItem(0);
        if (!sync) return;

        SPHNetState local_st;
        sync->get_State(local_st);

        Fvector error;
        error.sub(field_pos, local_st.position);
        float error_sq = error.square_magnitude();

        if (error_sq < CORRECTION_MIN_SQ)
            return;

        SPHNetState nudged = local_st;
        // Position-proportional velocity nudge
        Fvector vel_nudge;
        vel_nudge.set(error);
        vel_nudge.mul(VEL_CORRECTION_K);
        nudged.linear_vel.add(vel_nudge);

        // Blend toward peer's reported velocity
        Fvector vel_blend;
        vel_blend.sub(field_dir, local_st.linear_vel);
        vel_blend.mul(PUSH_VEL_BLEND);
        nudged.linear_vel.add(vel_blend);

        nudged.enabled = true;
        sync->set_State(nudged);

        if (mgr)
            mgr->phys_broadcast().mark_interesting(obj->ID());

        Msg("[xrRazom] PHYS push-state id=%u err=%.3f peer_vel=(%.1f,%.1f,%.1f)",
            obj->ID(), _sqrt(error_sq),
            field_dir.x, field_dir.y, field_dir.z);
        return;
    }

    // Regular impulse — apply directly via physics engine
    shell->applyHit(field_pos, field_dir, impulse, bone_id, ALife::eHitTypeStrike);

    if (mgr)
        mgr->phys_broadcast().mark_interesting(obj->ID());

    Msg("[xrRazom] PHYS impulse applied id=%u impulse=%.1f", obj->ID(), impulse);
}

// ── Bridge: replicate impulse bidirectionally ─────────────────────────────

void xrr_on_phys_impulse(u16 target_id, const Fvector& hit_pos,
                         const Fvector& dir, float impulse, u16 bone_id)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_session_active()) return;
    if (impulse < 0.01f) return;

    Msg("[xrRazom] PHYS impulse id=%u impulse=%.1f host=%d",
        target_id, impulse, mgr->is_host() ? 1 : 0);

    mgr->phys_broadcast().mark_interesting(target_id);

    u16 wire_id = target_id;
    if (!mgr->is_host())
    {
        u32 host_id = xrr_local_to_host_item_id(target_id);
        if (host_id != 0)
            wire_id = static_cast<u16>(host_id);
    }

    XrrWriter w;
    w.w_u16(wire_id);
    w.w_f32(hit_pos.x); w.w_f32(hit_pos.y); w.w_f32(hit_pos.z);
    w.w_f32(dir.x);     w.w_f32(dir.y);     w.w_f32(dir.z);
    w.w_f32(impulse);
    w.w_u16(bone_id);

    if (mgr->is_host())
        mgr->send_rpc_all(XrrMsgType::PHYS_IMPULSE, w.buf);
    else
        mgr->send_to_host_reliable(XrrMsgType::PHYS_IMPULSE, w.buf);
}

// ── Bridge: mark explosion area ────────────────────────────────────────────

void xrr_mark_phys_explosion(const Fvector& center, float radius)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host()) return;
    mgr->phys_broadcast().mark_explosion_area(center, radius);
}

// ── Query: is this item frozen? ────────────────────────────────────────────

bool xrr_is_item_frozen(u16 id)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr) return false;
    return mgr->phys_broadcast().is_item_frozen(id);
}

// ── Reset (level transition) ───────────────────────────────────────────────

void xrr_physics_sync_reset()
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (mgr)
        mgr->phys_broadcast().reset();
    xrr_tele_reset();
}

// ── Join-time bulk ─────────────────────────────────────────────────────────

void xrr_send_join_physics_objects(HSteamNetConnection conn, u64 netid)
{
    if (!g_pGameLevel) return;
    const CALifeSimulator* alife = ai().get_alife();
    if (!alife) return;

    CObjectList& list = Level().Objects;
    const u32 n = list.o_count();

    XrrWriter w;
    u16 count = 0;
    size_t count_offset = w.buf.size();
    w.w_u16(0);  // placeholder

    for (u32 i = 0; i < n; ++i)
    {
        CObject* obj = list.o_get_by_iterator(i);
        if (!obj) continue;
        if (!is_physics_prop(obj)) continue;

        CPhysicsShellHolder* psh = smart_cast<CGameObject*>(obj)->cast_physics_shell_holder();
        CPHSynchronize* sync = psh->PHGetSyncItem(0);
        if (!sync) continue;

        SPHNetState st;
        sync->get_State(st);

        CSE_Abstract* se = alife->objects().object(obj->ID(), true);
        if (se && st.position.distance_to_sqr(se->o_Position) < DISPLACED_SQ)
            continue;

        if (w.buf.size() > XRR_BULK_CHUNK_BYTES - 40)
        {
            memcpy(w.buf.data() + count_offset, &count, 2);
            XrrRpcDispatcher::send_reliable(conn, XrrMsgType::JOIN_PHYS_OBJECTS, w.buf);

            w.buf.clear();
            count = 0;
            count_offset = w.buf.size();
            w.w_u16(0);
        }

        write_phys_entry(w, obj->ID(), st);
        ++count;
    }

    if (count > 0)
    {
        memcpy(w.buf.data() + count_offset, &count, 2);
        XrrRpcDispatcher::send_reliable(conn, XrrMsgType::JOIN_PHYS_OBJECTS, w.buf);
    }

    Msg("[xrRazom] JOIN_PHYS_OBJECTS: %u entries -> peer %llu", count, netid);
}

// ── Peer handler: JOIN_PHYS_OBJECTS ────────────────────────────────────────

void xrr_handle_join_phys_objects(XrrReader& rd)
{
    if (!g_pGameLevel) return;

    const u16 count = rd.r_u16();
    u16 applied = 0;

    for (u16 i = 0; i < count; ++i)
    {
        u16 object_id;
        SPHNetState st;
        if (!read_phys_entry(rd, object_id, st)) break;

        CObject* obj = resolve_object(object_id);
        if (!obj || !is_physics_prop(obj)) continue;

        CPhysicsShellHolder* psh = smart_cast<CGameObject*>(obj)->cast_physics_shell_holder();
        CPHSynchronize* sync = psh->PHGetSyncItem(0);
        if (!sync) continue;

        st.enabled = true;
        sync->set_State(st);

        Fmatrix m;
        m.mk_xform(st.quaternion, st.position);
        psh->XFORM().set(m);

        ++applied;
    }

    Msg("[xrRazom] JOIN_PHYS_OBJECTS: %u/%u applied", applied, count);
}
