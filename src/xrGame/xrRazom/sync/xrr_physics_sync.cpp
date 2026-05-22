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
#include "Actor.h"
#include "actor_defs.h"
#include "inventory_item.h"
#include "Artefact.h"
#include "ExplosiveItem.h"
#include "../../xrServerEntities/PHSynchronize.h"
#include "../../xrphysics/PhysicsShell.h"
#include "../../xrphysics/ExtendedGeom.h"
#include "../../xrphysics/IPhysicsShellHolder.h"
#include "../../xrphysics/PHCharacter.h"
#include "../../3rd party/ode/include/ode/objects.h"
#include "../../3rd party/ode/include/ode/mass.h"
#include "PHMovementControl.h"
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

static constexpr u32   HOUSEKEEP_PERIOD_MS  = 100;   // 10 Hz settle/change detection
static constexpr u32   SCAN_PERIOD_MS       = 1000;  // 1 Hz proximity scan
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

// Distance-band broadcast — peer's barrel body is kinematic and driven
// entirely by these state broadcasts, so closer objects need higher rate to
// look fluid.  Matches the AI broadcast pattern in xrr_ai_broadcast.cpp.
static constexpr float PHYS_BAND_NEAR_SQ    = 10.f * 10.f;
static constexpr float PHYS_BAND_MID_SQ     = 25.f * 25.f;
static constexpr float PHYS_BAND_FAR_SQ     = 50.f * 50.f;

static constexpr u32   PHYS_SKIP_NEAR       = 1;    // every host frame  (~host fps)
static constexpr u32   PHYS_SKIP_MID        = 3;    // ~25 Hz @ 75 fps
static constexpr u32   PHYS_SKIP_FAR        = 8;    // ~9 Hz  @ 75 fps
static constexpr u32   PHYS_SKIP_VERY_FAR   = 20;   // ~4 Hz  @ 75 fps

static constexpr u32   PHYS_AMORT_CAP       = 16;   // max entries written per host frame

static u32 phys_skip_for_dist_sq(float dist_sq)
{
    if (dist_sq <= PHYS_BAND_NEAR_SQ) return PHYS_SKIP_NEAR;
    if (dist_sq <= PHYS_BAND_MID_SQ)  return PHYS_SKIP_MID;
    if (dist_sq <= PHYS_BAND_FAR_SQ)  return PHYS_SKIP_FAR;
    return PHYS_SKIP_VERY_FAR;
}

// ── Contact-push kick (xrMPE-style) ────────────────────────────────────────
//
// One noticeable kick per touch event, applied locally on the pusher AND
// replicated to remotes.  Both sides' ODEs run normally and apply the same
// impulse, so motion stays in sync (modulo ODE non-determinism, which a
// gentle drift heartbeat catches).  PUSH_DEBOUNCE_MS gates per-object rate
// so each kick has time to scoot the prop away from the pusher before the
// next kick can land — matches the xrMPE feel where boxes/barrels visibly
// hop forward instead of being continuously dragged.

// Mass-aware kick model: instead of sending a fixed impulse (which gave
// constant Δv for one mass and orbits/non-motion for others), we send an
// impulse equal to (target Δv × prop mass).  Same Δv across all weights →
// consistent feel.  Walking gives target Δv 3 m/s; sprint capped to 5 m/s
// so fast-running into things stays bounded.  Heavy props get a large
// numeric impulse but normal-size ODE response.
static constexpr float DV_PER_PUSHER_SPEED    = 2.0f;            // Δv (m/s) imparted per m/s of pusher
static constexpr float MAX_DV_PER_KICK        = 5.0f;            // ceiling so sprint kicks don't launch
static constexpr float MAX_IMPULSE_NS         = 2000.0f;         // safety cap for very heavy props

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
    e.last_sent_frame  = 0;
    e.last_changed_ms  = Device.dwTimeGlobal;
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

// ── Snapshot interpolation (peer-side kinematic prop sync) ────────────────
//
// Each PHYS_STATE_BULK broadcast pushes a snapshot here; per-frame in
// on_peer_tick we lerp between the two most recent snapshots at
// (now - INTERP_DELAY_MS).  Peer renders ~100 ms behind real-time but
// motion is smooth — discrete broadcast snaps and host's ODE micro-jitter
// no longer produce single-frame teleports.

static constexpr u32 INTERP_DELAY_MS = 100;

void XrrPhysBroadcast::push_kinematic_snapshot(u16 id, const Fvector& pos,
                                                const Fquaternion& quat,
                                                CPhysicsShell* shell)
{
    auto& s = m_kin_snapshots[id];
    // Shift prev <- curr
    s.prev_ms   = s.curr_ms;
    s.prev_pos  = s.curr_pos;
    s.prev_quat = s.curr_quat;
    // Store new as curr
    s.curr_ms   = Device.dwTimeGlobal;
    s.curr_pos  = pos;
    s.curr_quat = quat;
    // Promote to has_prev once second snapshot arrives
    if (!s.has_prev && s.prev_ms != 0)
        s.has_prev = true;

    // One-shot Disable so local ODE doesn't drive this prop.  Geom stays
    // active; the per-frame interp loop stomps body+geom transform anyway.
    if (shell && m_body_disabled.insert(id).second)
        shell->Disable();
}

void XrrPhysBroadcast::apply_kinematic_interp()
{
    if (!g_pGameLevel) return;
    const u32 now_ms = Device.dwTimeGlobal;
    if (now_ms <= INTERP_DELAY_MS) return;
    const u32 render_ms = now_ms - INTERP_DELAY_MS;

    for (auto& kv : m_kin_snapshots)
    {
        const u16 id = kv.first;
        KinObjectState& s = kv.second;
        if (!s.has_prev) continue;  // need 2 snapshots to interpolate

        // Compute lerp t in [0, 1]
        float t;
        if (s.curr_ms <= s.prev_ms)
            t = 1.f;
        else if (render_ms <= s.prev_ms)
            t = 0.f;
        else if (render_ms >= s.curr_ms)
            t = 1.f;  // extrapolation cap — hold at latest
        else
            t = float(render_ms - s.prev_ms) / float(s.curr_ms - s.prev_ms);

        Fvector pos;
        pos.lerp(s.prev_pos, s.curr_pos, t);
        Fquaternion quat;
        quat.slerp(s.prev_quat, s.curr_quat, t);

        // Resolve object + shell
        CObject* obj = Level().Objects.net_Find(id);
        if (!obj || !is_physics_prop(obj)) continue;

        CGameObject* go = smart_cast<CGameObject*>(obj);
        if (!go) continue;
        CPhysicsShellHolder* psh = go->cast_physics_shell_holder();
        if (!psh) continue;
        CPhysicsShell* shell = psh->PPhysicsShell();
        if (!shell || !shell->isActive()) continue;

        // Diagnostic: sample body position pre-stomp so we can see what ODE
        // moved it to since the last stomp.  Throttled ~1 Hz per object.
        Fvector pre_body_pos;
        {
            CPHSynchronize* sync = psh->PHGetSyncItem(0);
            if (sync)
            {
                SPHNetState pre_st;
                sync->get_State(pre_st);
                pre_body_pos = pre_st.position;
            }
            else pre_body_pos = pos;
        }

        // SetGlTransformDynamic updates body position + orientation (and the
        // collision geom, which follows the body).  It does NOT re-enable the
        // body — TransformPosition just calls dBodySetPosition/Rotation.
        Fmatrix m;
        m.mk_xform(quat, pos);
        shell->SetGlTransformDynamic(m);

        // Belt + suspenders: render uses CGameObject XFORM; make sure it
        // matches what we just put on the body.
        psh->XFORM().set(m);

        // Diagnostic: log if body drifted significantly from last stomp
        // (ODE local motion between frames) or if interp target itself has
        // large Y.  Throttled ~1 Hz per object.
        const float body_drift_sq = pre_body_pos.distance_to_sqr(pos);
        const bool enabled_now = shell->isEnabled();
        static xr_hash_map<u16, u32> s_interp_log_ms;
        const u32 now_ms_log = Device.dwTimeGlobal;
        auto lit = s_interp_log_ms.find(id);
        const bool overdue = (lit == s_interp_log_ms.end()) ||
                             (now_ms_log - lit->second > 1000);
        const bool interesting = enabled_now || body_drift_sq > 0.0025f; // >5cm
        if (overdue && interesting)
        {
            s_interp_log_ms[id] = now_ms_log;
            Msg("[xrRazom] PHYS-INTERP id=%u enabled=%d body_drift=%.3fm "
                "interp_pos=(%.2f,%.2f,%.2f) prev_y=%.2f curr_y=%.2f t=%.2f",
                id, enabled_now ? 1 : 0, _sqrt(body_drift_sq),
                pos.x, pos.y, pos.z, s.prev_pos.y, s.curr_pos.y, t);
        }
    }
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
    m_kin_snapshots.clear();
    m_body_disabled.clear();
    m_tick = 0;
    m_housekeep_accum = 0;
    m_scan_accum = 0;
    m_freeze_accum = 0;
    m_cursor = 0;
    m_local_prev_valid = false;
}

// ── Item freeze: make settled CInventoryItem non-interactive ──────────────

static void frozen_item_contact_cb(bool& do_colide, bool bo1, dContact& c,
                                    SGameMtl* material_1, SGameMtl* material_2)
{
    do_colide = false;
}

// ── Proxy-stalker collision filter (vertical-normal rejector) ─────────────
//
// Installed alongside the heavy-mass proxy treatment.  Heavy mass alone made
// the barrel get pushed into the ground when the proxy's tall capsule
// overlapped the barrel's short cylinder from above — contact normal pointed
// upward, ODE resolution put all impulse on the (low-mass) barrel side,
// pushing it down into ground penetration where friction pinned it.
//
// We allow horizontal contacts (barrel rolling into proxy's side — proxy
// acts as a wall thanks to heavy mass) and reject contacts whose normal
// has a large vertical component (proxy stepping on/over barrel from above).
static void proxy_prop_contact_cb(bool& do_colide, bool bo1, dContact& c,
                                   SGameMtl*, SGameMtl*)
{
    dxGeomUserData* other_gd = bo1
        ? PHRetrieveGeomUserData(c.geom.g2)
        : PHRetrieveGeomUserData(c.geom.g1);
    if (!other_gd || !other_gd->ph_ref_object) return;
    CObject* other = Level().Objects.net_Find(other_gd->ph_ref_object->ObjectID());
    if (!other) return;
    if (!is_physics_prop(other)) return;

    // |normal.y| > 0.7 → contact normal within ~45° of vertical.
    // That's a "proxy above barrel" or "proxy below barrel" geometry, which
    // is exactly the case where heavy proxy slams the barrel into the
    // ground.  Reject so ODE doesn't create the contact joint.  Horizontal
    // contacts (normal.y small) pass through and the heavy-mass behavior
    // gives us the desired wall-against-barrel-rebound effect.
    const float ny = c.geom.normal[1];
    if (ny > 0.7f || ny < -0.7f)
        do_colide = false;
}

void xrr_install_proxy_prop_filter(CPHMovementControl* mc)
{
    if (mc) mc->SetOjectContactCallback(&proxy_prop_contact_cb);
}

// Asymmetric character↔phys-prop contact while in an xrr session.
//
// Goal: actor and proxy stay solid (avatars stop at boxes/barrels, props
// stop avatars) but the contact transfers ~zero momentum INTO the prop.
// Only the debounced kicks from detect_contact_push move the prop, on
// every side, identically.
//
// Mechanism: shrink the ACTOR/PROXY body's mass to 0.001 kg during the
// contact callback.  ODE's contact impulse magnitude scales with the
// reduced mass μ = m_actor × m_prop / (m_actor + m_prop).  With m_actor
// = 0.001, m_prop = 50, μ ≈ 0.001, so the per-contact impulse is tiny:
//   Δv_actor  ≈ v_rel        (actor stops normally)
//   Δv_prop   ≈ 2e-5 × v_rel (prop receives effectively nothing)
// Mass is saved and restored at end of step in xrr_phys_post_step(), so
// outside the contact callback gravity, walking, animation forces, and
// our applied kicks operate on the body's normal mass.
//
// Outside an xrr session the callback is a no-op — single-player physics
// unchanged.
static xr_hash_map<dBodyID, dMass> g_saved_actor_masses;

static void actor_phys_prop_filter_cb(bool& do_colide, bool bo1, dContact& c,
                                       SGameMtl*, SGameMtl*)
{
    if (!xrr_session_active()) return;
    dxGeomUserData* other_gd = bo1
        ? PHRetrieveGeomUserData(c.geom.g2)
        : PHRetrieveGeomUserData(c.geom.g1);
    if (!other_gd || !other_gd->ph_ref_object) return;
    CObject* other = Level().Objects.net_Find(other_gd->ph_ref_object->ObjectID());
    if (!other) return;
    if (!is_physics_prop(other)) return;

    // The "our" geom is on bo1's side: c.geom.g1 if bo1 (we are body1),
    // otherwise c.geom.g2.
    dGeomID our_geom = bo1 ? c.geom.g1 : c.geom.g2;
    dBodyID our_body = dGeomGetBody(our_geom);
    if (!our_body) return;

    // First contact this step for this body: snapshot the mass before
    // overwriting.  Subsequent contacts (same body, same step) skip — we
    // already have the original mass saved.
    if (g_saved_actor_masses.find(our_body) != g_saved_actor_masses.end())
        return;
    dMass m;
    dBodyGetMass(our_body, &m);
    g_saved_actor_masses[our_body] = m;

    dMass tiny;
    dMassSetSphereTotal(&tiny, 0.001f, 0.5f);  // 1 g pseudo-mass
    dBodySetMass(our_body, &tiny);
}

void xrr_phys_post_step()
{
    if (g_saved_actor_masses.empty()) return;
    for (auto& kv : g_saved_actor_masses)
    {
        if (kv.first) dBodySetMass(kv.first, &kv.second);
    }
    g_saved_actor_masses.clear();
}

void xrr_install_actor_prop_filter(CPHMovementControl* mc)
{
    if (mc) mc->SetOjectContactCallback(&actor_phys_prop_filter_cb);
}

void xrr_make_proxy_heavy(CPHMovementControl* mc)
{
    if (!mc) return;
    CPHCharacter* ch = mc->PHCharacter();
    if (ch) ch->SetMas(1.0e6f);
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

// ── Host tick: contact-push kicks + per-frame state broadcast ─────────────
//
// Two responsibilities:
//   1. Detect host's own contact push and fire kicks to all peers (symmetric
//      to on_peer_tick).  This is how host's pushes reach the peer.
//   2. Broadcast PHYS_STATE_BULK at distance-tiered rate.  Peer's barrels are
//      kinematic (body disabled on receive); their position is driven *only*
//      by these state broadcasts, so NEAR-band needs per-frame cadence to
//      look fluid.
//
// Settle/change detection runs at 10 Hz, proximity scan at 1 Hz.
void XrrPhysBroadcast::on_host_tick(u32 dt_ms, XrrNetManager* mgr)
{
    m_freeze_accum += dt_ms;
    if (m_freeze_accum >= FREEZE_SCAN_MS)
    {
        m_freeze_accum -= FREEZE_SCAN_MS;
        freeze_settled_items();
    }

    if (!g_pGameLevel) return;

    ++m_tick;

    // Symmetric contact-push detect: host's own actor pushing a barrel fires
    // kicks broadcast to all peers (xrr_on_phys_impulse routes via
    // send_rpc_all on host).  This replaces the role host-proxy-vs-prop ODE
    // collision used to play on the peer side (now filtered in CProxyStalker).
    detect_contact_push(mgr, dt_ms);

    Fvector host_pos, peer_pos;
    bool have_peer = false;
    if (!get_player_positions(mgr, host_pos, peer_pos, have_peer))
        return;

    const Fvector* pp = have_peer ? &peer_pos : nullptr;
    const u32 now = Device.dwTimeGlobal;

    // 10 Hz housekeeping accumulator: settle/change detection on tracked entries.
    m_housekeep_accum += dt_ms;
    const bool do_housekeep = m_housekeep_accum >= HOUSEKEEP_PERIOD_MS;
    if (do_housekeep) m_housekeep_accum -= HOUSEKEEP_PERIOD_MS;

    // 1 Hz proximity scan: discover newly-interesting objects nearby.
    m_scan_accum += dt_ms;
    if (m_scan_accum >= SCAN_PERIOD_MS)
    {
        m_scan_accum -= SCAN_PERIOD_MS;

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
                    continue;
            }
            else if (alife)
            {
                CSE_Abstract* se = alife->objects().object(obj->ID(), true);
                if (se && obj->Position().distance_to_sqr(se->o_Position) < DISPLACED_SQ)
                    continue;
            }

            mark_interesting(obj->ID());
        }

        xrr_tele_mark_grabbed_interesting(mgr);
    }

    // ── Build eligible list: walk m_tracked, filter, settle, delta-check ──

    struct Eligible { u16 id; PhysSyncEntry* entry; SPHNetState st; };
    xr_vector<Eligible> eligible;
    eligible.reserve(m_tracked.size());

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

        const bool tele_grabbed = xrr_tele_is_grabbed(id);

        // Distance cull (uses synced position, not XFORM, to match write path)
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

        // Settle/change detection at 10 Hz, decoupled from broadcast rate so
        // the 3 cm POS_DELTA_SQ threshold isn't beaten by single-frame motion.
        if (do_housekeep)
        {
            float scan_d_sq = entry.last_scan_pos.distance_to_sqr(st.position);
            entry.last_scan_pos = st.position;
            if (scan_d_sq > POS_DELTA_SQ)
                entry.last_changed_ms = now;

            if (!tele_grabbed && now - entry.last_changed_ms > SETTLE_MS)
            {
                m_settled[id] = obj->Position();
                to_erase.push_back(id);
                continue;
            }
        }

        // Distance-band skip: is this object due to emit this frame?
        const u32 skip = phys_skip_for_dist_sq(d_sq);
        if (skip > 1 && entry.last_sent_frame != 0
            && m_tick - entry.last_sent_frame < skip)
            continue;

        // Delta check — nothing to say if state hasn't moved enough.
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

        eligible.push_back({ id, &entry, st });
    }

    for (u16 id : to_erase)
        m_tracked.erase(id);

    if (eligible.empty())
    {
        xrr_tele_host_tick(mgr);
        return;
    }

    // ── Amortized emit with round-robin cursor ───────────────────────────
    //
    // Cap entries per frame so a swarm of explosion-displaced objects can't
    // stall the host frame.  Cursor wraps so objects skipped this frame get
    // priority next frame.

    const u32 total = static_cast<u32>(eligible.size());
    if (m_cursor >= total) m_cursor = 0;

    XrrWriter w;
    w.w_u32(now);
    size_t count_offset = w.buf.size();
    w.w_u16(0);
    u16 count = 0;
    u32 emitted = 0;

    for (u32 idx = 0; idx < total && emitted < PHYS_AMORT_CAP; ++idx)
    {
        const u32 wrapped = (m_cursor + idx) % total;
        Eligible& e = eligible[wrapped];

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

        write_phys_entry(w, e.id, e.st);
        ++count;
        ++emitted;

        e.entry->last_sent_frame = m_tick;
        e.entry->last_sent_pos   = e.st.position;
        e.entry->last_sent_qx    = e.st.quaternion.x;
        e.entry->last_sent_qy    = e.st.quaternion.y;
        e.entry->last_sent_qz    = e.st.quaternion.z;
        e.entry->last_sent_qw    = e.st.quaternion.w;
    }

    m_cursor = (m_cursor + emitted) % total;

    if (count > 0)
    {
        memcpy(w.buf.data() + count_offset, &count, 2);
        mgr->send_rpc_all_unreliable(XrrMsgType::PHYS_STATE_BULK, w.buf);
    }

    xrr_tele_host_tick(mgr);
}

// ── Contact-push kick detection (runs on both host and peer) ──────────────
//
// Each side watches its local actor for in-contact pushing of physics props.
// When detected, fires a discrete impulse event via xrr_on_phys_impulse —
// the same path shots and explosions use.  The other side applies via
// shell->applyHit, which produces matched ODE motion since neither side's
// proxy stalker pushes the prop via collision (filtered in CProxyStalker).

static constexpr float PUSH_RANGE_SQ       = 1.2f * 1.2f;
static constexpr u32   PUSH_DEBOUNCE_MS    = 175;     // ~5.7 Hz — slightly less rapid than 150 ms
static constexpr float PUSH_MIN_SPEED      = 0.2f;    // m/s — pusher must be moving at least this fast

void XrrPhysBroadcast::detect_contact_push(XrrNetManager* mgr, u32 dt_ms)
{
    if (!g_pGameLevel) return;
    if (dt_ms == 0) return;

    CObject* actor = Level().CurrentEntity();
    if (!actor) return;

    const Fvector& pos = actor->Position();

    if (!m_local_prev_valid)
    {
        m_local_prev_pos   = pos;
        m_local_prev_valid = true;
        return;
    }

    Fvector delta;
    delta.sub(pos, m_local_prev_pos);
    m_local_prev_pos = pos;

    // Zero Y so kicks push barrels horizontally, not upward.  Peer walking
    // up uneven terrain otherwise injects a vertical component into every
    // kick — at 10 Hz it ratchets the barrel skyward faster than gravity
    // can bring it back.
    delta.y = 0.f;

    float speed = delta.magnitude() * 1000.f / float(dt_ms);
    Fvector dir;
    dir.set(delta).normalize_safe();

    // Walking-intent override.  When the actor is holding W against a prop,
    // ODE contact stops them at the box surface so position delta → 0 and
    // the kick magnitude collapses to "barely above static friction" — the
    // box "grips" the floor.  In that case, use the actor's intended walking
    // velocity (from camera heading × walking-speed-by-state) as the push
    // speed so kicks reflect actual push effort rather than the
    // contact-clamped realized motion.
    if (CActor* a = smart_cast<CActor*>(actor))
    {
        const u32 ms = a->MovingState();

        // Airborne / landing → don't push anything.  Otherwise jumping
        // onto a short crate sends it scooting because the run-up phase
        // matches push criteria (forward motion + box in front + in
        // range) right up until the actor's feet clear the box top.
        // mcFall covers descent + step-off-edge, mcLanding* the landing
        // frames.  Position tracking (m_local_prev_pos) was already
        // updated above, so this is a safe early return.
        if (ms & (mcJump | mcFall | mcLanding | mcLanding2))
            return;

        if (ms & mcAnyMove)
        {
            float intent_speed = 1.5f;                  // walk
            if (ms & mcSprint)      intent_speed = 5.0f;
            else if (ms & mcAccel)  intent_speed = 3.0f;
            else if (ms & mcCrouch) intent_speed = 1.0f;

            // Local-space motion direction (X=strafe, Z=forward)
            Fvector intent_dir = {0, 0, 0};
            if (ms & mcFwd)      intent_dir.z += 1.f;
            if (ms & mcBack)     intent_dir.z -= 1.f;
            if (ms & mcLStrafe)  intent_dir.x -= 1.f;
            if (ms & mcRStrafe)  intent_dir.x += 1.f;
            if (intent_dir.square_magnitude() > EPS_S && intent_speed > speed)
            {
                intent_dir.normalize();
                const Fmatrix& xf = a->XFORM();
                Fvector world_dir;
                xf.transform_dir(world_dir, intent_dir);
                world_dir.y = 0.f;
                if (world_dir.square_magnitude() > EPS_S)
                {
                    world_dir.normalize();
                    speed = intent_speed;
                    dir = world_dir;
                }
            }
        }
    }

    if (speed < PUSH_MIN_SPEED)
        return;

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

        // Skip if actor is ON TOP of the prop.  Use the prop's bounding
        // box for the footprint check so this is independent of whether
        // actor.Position() is reported at feet, hip, or center for a
        // given entity type.  Two conditions must both hold:
        //   (a) actor's xz position is within the prop's xz footprint
        //       (with 0.7× margin — clearly over the box, not just at
        //       its edge), AND
        //   (b) actor's y is above the prop's reference y (any positive
        //       height delta — actor is standing/walking up there).
        const Fvector& obj_pos = obj->Position();
        if (ICollisionForm* cform = obj->CFORM())
        {
            const Fbox& bb = cform->getBBox();
            Fvector half_extent;
            bb.getradius(half_extent);
            const float xz_half  = (half_extent.x > half_extent.z) ? half_extent.x : half_extent.z;
            const float xz_thr   = xz_half * 0.7f;
            const float xz_dx    = pos.x - obj_pos.x;
            const float xz_dz    = pos.z - obj_pos.z;
            const float xz_dist_sq = xz_dx * xz_dx + xz_dz * xz_dz;
            const bool actor_over_xz = xz_dist_sq < xz_thr * xz_thr;
            const bool actor_above_y = pos.y > obj_pos.y;
            if (actor_over_xz && actor_above_y) continue;
        }

        Fvector to_obj;
        to_obj.sub(obj_pos, pos);
        if (dir.dotproduct(to_obj) <= 0.f) continue;

        auto it = m_push_debounce.find(obj->ID());
        if (it != m_push_debounce.end() && now - it->second < PUSH_DEBOUNCE_MS)
            continue;
        m_push_debounce[obj->ID()] = now;

        // field_pos = prop's COM (zero lever, zero torque, pure translation).
        // Earlier we used pusher.y to add a vertical lever for tipping —
        // intended to give barrels a natural "lean into push" feel — but
        // on boxes that torque rocked the body and the front edge dug
        // into the floor, which combined with high ODE friction made
        // them feel like they were gripping the surface.  COM-applied
        // kicks just translate the body cleanly.  Barrels still roll on
        // flat ground because ODE friction at the cylinder's contact
        // patch converts forward translation into rolling angular
        // velocity naturally.
        const Fvector& applied_pos = obj->Position();

        // Mass-aware impulse: target a fixed Δv per kick (proportional to
        // pusher speed), then compute impulse = Δv × target_mass.  Same
        // perceptual Δv on light debris and heavy crates — fragments don't
        // launch, heavy boxes still budge in the same time pattern.
        CPhysicsShellHolder* psh_lookup = smart_cast<CGameObject*>(obj)->cast_physics_shell_holder();
        float target_mass = 50.0f;
        if (psh_lookup)
        {
            if (CPhysicsShell* shell_for_mass = psh_lookup->PPhysicsShell())
            {
                float m = shell_for_mass->getMass();
                if (m > 0.1f) target_mass = m;
            }
        }
        float target_dv = speed * DV_PER_PUSHER_SPEED;
        if (target_dv > MAX_DV_PER_KICK) target_dv = MAX_DV_PER_KICK;
        float impulse_mag = target_dv * target_mass;
        if (impulse_mag > MAX_IMPULSE_NS) impulse_mag = MAX_IMPULSE_NS;

        // Apply locally AND replicate.  In xrr sessions PHHit (eHitTypeStrike)
        // for physics props is now suppressed engine-side (see
        // PhysicsShellHolder::PHHit), so this kick is the *only* path that
        // imparts momentum on the pusher's barrel — without the local apply
        // here, peer's avatar would only push the barrel via geometry
        // penetration resolution (which is just to separate overlapping
        // geoms, no momentum transfer) and barrels would feel like walking
        // through fog.  Both sides apply the same impulse on the same
        // schedule → motion stays in lockstep, bulk corrections rarely
        // need to fire.
        if (CPhysicsShellHolder* psh = smart_cast<CGameObject*>(obj)->cast_physics_shell_holder())
        {
            if (CPhysicsShell* shell = psh->PPhysicsShell())
                shell->applyHit(applied_pos, dir, impulse_mag, /*bone_id*/ 0, ALife::eHitTypeStrike);
        }
        xrr_on_phys_impulse(obj->ID(), applied_pos, dir, impulse_mag, /*bone_id*/ 0);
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

    detect_contact_push(mgr, dt_ms);
}

// ── Peer handler: PHYS_STATE_BULK — buffer for interpolation ────────────
//
// Peer's physics props are host-authoritative.  Each broadcast is buffered
// (push_kinematic_snapshot) but NOT applied immediately — apply_kinematic_interp
// runs per frame in on_peer_tick and lerps between the two most recent
// snapshots at (now - INTERP_DELAY_MS), so peer renders ~100 ms behind real
// time but smoothly.  Direct per-broadcast application caused single-frame
// teleports from host's ODE micro-jitter + ODE penetration push-up.
//
// Peer's own contact-pushes still reach the host via discrete kicks
// (detect_contact_push → xrr_on_phys_impulse).  Round-trip lag + interp delay
// = visible push response delay; that is the cost of pure host-authority
// and matches the xrMPE approach.

void xrr_handle_phys_state_bulk(XrrReader& rd)
{
    if (!g_pGameLevel) return;

    const u32 server_tick = rd.r_u32();
    (void)server_tick;
    const u16 count = rd.r_u16();

    u16 applied = 0;
    for (u16 i = 0; i < count; ++i)
    {
        u16 object_id;
        SPHNetState host_st;
        if (!read_phys_entry(rd, object_id, host_st)) break;

        CObject* obj = resolve_object(object_id);
        if (!obj || !is_physics_prop(obj)) continue;

        CPhysicsShellHolder* psh = smart_cast<CGameObject*>(obj)->cast_physics_shell_holder();
        CPhysicsShell* shell = psh->PPhysicsShell();
        if (!shell) continue;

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

        // Drift-correction path.  Both sides run ODE normally; kicks are
        // applied locally + replicated, so most divergence is small ODE
        // non-determinism.  Two independent gates: position (don't fight
        // local push) and orientation (rolling/tumbling barrels evolve into
        // different quats on each side even when positions agree).
        SPHNetState local_st;
        sync->get_State(local_st);

        Fvector error;
        error.sub(host_st.position, local_st.position);
        const float error_sq = error.square_magnitude();

        float qdot = local_st.quaternion.x * host_st.quaternion.x
                   + local_st.quaternion.y * host_st.quaternion.y
                   + local_st.quaternion.z * host_st.quaternion.z
                   + local_st.quaternion.w * host_st.quaternion.w;
        if (qdot < 0.f) qdot = -qdot;

        static constexpr float DEAD_ZONE_SQ   = 0.40f * 0.40f;   // <40 cm: leave alone
        static constexpr float SNAP_SQ        = 1.2f  * 1.2f;    // >1.2 m: soft-snap
        static constexpr float QUAT_DEAD_ZONE = 0.92f;           // qdot >0.92 (~23°): leave quat alone
        static constexpr float QUAT_SNAP      = 0.50f;           // qdot <0.50 (~60°): soft-snap
        static constexpr float SNAP_LERP      = 0.40f;           // snap zone: ~40% per applied step
        static constexpr float DRIFT_SPRING_K = 1.5f;            // mid-range impulse per metre of error
        static constexpr float DRIFT_IMPULSE_CAP = 2.0f;         // hard cap per applied step
        static constexpr u32   DRIFT_INTERVAL_MS = 50;           // 20 Hz cap per object (mid-range)
        static constexpr u32   SNAP_INTERVAL_MS  = 100;          // 10 Hz cap per object (snap)

        const bool pos_drift = error_sq > DEAD_ZONE_SQ;
        const bool pos_snap  = error_sq > SNAP_SQ;
        const bool quat_drift = qdot < QUAT_DEAD_ZONE;
        const bool quat_snap  = qdot < QUAT_SNAP;

        if (!pos_drift && !quat_drift) continue;

        // Time-gate corrections per object.  NEAR-band broadcasts fire at
        // ~75 Hz; applying a correction every broadcast cumulatively pumps
        // far too much force/blend into the body.  Caps the rate to a fixed
        // number of corrections per second regardless of broadcast band.
        static xr_hash_map<u16, u32> s_correction_last_ms;
        const u32 now_ms = Device.dwTimeGlobal;
        u32 last_correction_ms = 0;
        auto cit = s_correction_last_ms.find(object_id);
        if (cit != s_correction_last_ms.end()) last_correction_ms = cit->second;

        const bool snap_zone = pos_snap || quat_snap;
        const u32  min_interval = snap_zone ? SNAP_INTERVAL_MS : DRIFT_INTERVAL_MS;
        if (now_ms - last_correction_ms < min_interval) continue;

        // Local-kick grace window.  When we kick a prop, our local body
        // jumps forward immediately; host hasn't received/applied the kick
        // yet, so the bulk it broadcasts shows the OLD pre-kick position.
        // Applying a drift correction during this window pulls our box
        // backward against the kick that's still integrating — the user
        // sees the box "try to move but tumble".  Suppress drift correction
        // for ~600 ms after our last local kick on this object — long
        // enough for the kick to reach host, host to apply it, and at
        // least one post-kick bulk to come back.  Snap path still fires
        // (catastrophic divergence trumps the race).
        if (XrrNetManager* m = XrrNetManager::get())
        {
            const u32 last_kick = m->phys_broadcast().last_local_kick_ms(object_id);
            if (last_kick != 0 && now_ms - last_kick < 600 && !snap_zone)
                continue;
        }

        // Diagnostic — log when correction actually fires (already gated)
        {
            static xr_hash_map<u16, u32> s_drift_log_ms;
            auto lit = s_drift_log_ms.find(object_id);
            const bool overdue = (lit == s_drift_log_ms.end()) || (now_ms - lit->second > 500);
            if (overdue)
            {
                s_drift_log_ms[object_id] = now_ms;
                Msg("[xrRazom] PHYS-DRIFT id=%u pos_err=%.3fm qdot=%.3f snap=%d",
                    object_id, _sqrt(error_sq), qdot, snap_zone ? 1 : 0);
            }
        }

        s_correction_last_ms[object_id] = now_ms;

        if (snap_zone)
        {
            // Soft snap — partial pose + velocity blend per applied step.
            // Time-gated to 10 Hz, so a 1.5 m divergence reduces by ~40%
            // each 100 ms — three steps and ~300 ms to recover.  Each step
            // is a visible jump but bounded; no teleport feel.
            SPHNetState blended = local_st;
            blended.position.lerp(local_st.position, host_st.position, SNAP_LERP);
            Fquaternion q;
            q.slerp(local_st.quaternion, host_st.quaternion, SNAP_LERP);
            blended.quaternion = q;
            blended.linear_vel.lerp (local_st.linear_vel,  host_st.linear_vel,  SNAP_LERP);
            blended.angular_vel.lerp(local_st.angular_vel, host_st.angular_vel, SNAP_LERP);
            blended.enabled = local_st.enabled;
            sync->set_State(blended);
            Fmatrix m;
            m.mk_xform(blended.quaternion, blended.position);
            psh->XFORM().set(m);
            ++applied;
            continue;
        }

        // Mid-range correction via CPHShell::applyImpulse — adds force at
        // body COM (zero torque, orientation-invariant).  Earlier attempts
        // used shell->applyHit which routes through applyImpulseTrace +
        // dBodyAddForceAtRelPos — that path uses `pos - m_mass_center` as
        // the relative position, but ODE interprets it in the body's
        // rotated local frame.  For a lying barrel, a world-frame offset
        // gets reinterpreted as body-local and produces a torque along
        // the barrel's model-UP axis — exactly the "lying barrel jumps
        // sideways" symptom.  applyImpulse skips that entirely.
        if (pos_drift)
        {
            Fvector to_host = error;        // host - local, computed above
            const float err_mag = _sqrt(error_sq);
            to_host.div(err_mag);
            float impulse_mag = err_mag * DRIFT_SPRING_K;
            if (impulse_mag > DRIFT_IMPULSE_CAP) impulse_mag = DRIFT_IMPULSE_CAP;
            shell->applyImpulse(to_host, impulse_mag);
            ++applied;
        }
        // Quat-only mid-range drift (no position drift): skipped.  Pure
        // orientation divergence without translation is rare and self-
        // corrects once friction couples back into the next contact.
    }

    if (applied > 0)
        Msg("[xrRazom] PHYS BULK applied=%u/%u", applied, count);
}

// ── Handler: PHYS_IMPULSE — apply replicated impulse ─────────────────────
//
// Single path: every inbound impulse (shots, explosions, contact-push kicks)
// goes through shell->applyHit.  When the host receives a kick from a peer,
// it relays the same impulse to all OTHER peers — without the relay, those
// peers would only see the kick's effect via the PHYS_STATE_BULK heartbeat,
// i.e. as a smeared state correction instead of a discrete kick.  With the
// relay, every player in the session applies the same impulse on their own
// ODE, matching the smooth feel of direct host↔peer pushes.

void xrr_handle_phys_impulse(XrrReader& rd, HSteamNetConnection sender)
{
    if (!g_pGameLevel) return;

    const u16 wire_target = rd.r_u16();
    Fvector field_pos, field_dir;
    field_pos.x = rd.r_f32(); field_pos.y = rd.r_f32(); field_pos.z = rd.r_f32();
    field_dir.x = rd.r_f32(); field_dir.y = rd.r_f32(); field_dir.z = rd.r_f32();
    const float impulse = rd.r_f32();
    const u16 bone_id   = rd.r_u16();

    CObject* obj = resolve_object(wire_target);
    if (!obj || !is_physics_prop(obj)) return;

    CPhysicsShellHolder* psh = smart_cast<CGameObject*>(obj)->cast_physics_shell_holder();
    CPhysicsShell* shell = psh->PPhysicsShell();
    if (!shell) return;

    shell->applyHit(field_pos, field_dir, impulse, bone_id, ALife::eHitTypeStrike);

    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr) return;

    mgr->phys_broadcast().mark_interesting(obj->ID());

    // Host relays peer kicks to all other peers — keeps the wire_target as-is
    // (it's the host-canonical id, which peers resolve back to their local id
    // via resolve_object → xrr_host_to_local_item_id).
    if (mgr->is_host() && sender != k_HSteamNetConnection_Invalid)
    {
        XrrWriter w;
        w.w_u16(wire_target);
        w.w_f32(field_pos.x); w.w_f32(field_pos.y); w.w_f32(field_pos.z);
        w.w_f32(field_dir.x); w.w_f32(field_dir.y); w.w_f32(field_dir.z);
        w.w_f32(impulse);
        w.w_u16(bone_id);
        mgr->send_rpc_all_except(sender, XrrMsgType::PHYS_IMPULSE, w.buf);
    }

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
