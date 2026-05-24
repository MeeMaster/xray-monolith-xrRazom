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
#include "../../xrphysics/PHObject.h"  // CPHObject::activate/is_active for contact-wake
#include "../../xrphysics/ExtendedGeom.h"
#include "../../xrphysics/Geometry.h"  // CODEGeom::geom() — needed by xrr_mirror_cushion_suppress
#include "../../xrphysics/IPhysicsShellHolder.h"
#include "../../xrphysics/PHCharacter.h"
#include "../../3rd party/ode/include/ode/objects.h"
#include "../../3rd party/ode/include/ode/mass.h"
#include "PHMovementControl.h"
#include "CharacterPhysicsSupport.h"  // ea->character_physics_support()->movement() chain for cushion body lookup
#include "alife_simulator.h"
#include "alife_object_registry.h"
#include "xrServer_Objects_ALife.h"
#include "ai_space.h"

// ── Wire format constants ──────────────────────────────────────────────────

static constexpr u8  FLAG_ENABLED     = 0x01;
static constexpr u8  FLAG_HAS_LINVEL  = 0x02;
static constexpr u8  FLAG_HAS_ANGVEL  = 0x04;
static constexpr u8  FLAG_SETTLED     = 0x08;  // host-authoritative settled keep-alive — peer must hard-snap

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

// ── Character-on-prop detection ──────────────────────────────────────────────
//
// Drift correction + settled snap must not move a prop while a character is
// standing on it — otherwise the prop shifts under their feet and they fall /
// ragdoll.  Same bbox-based "above + within xz footprint" check the kick path
// uses to suppress self-pushes (journey doc §9.7), but applied across ALL
// known characters on this side (own actor + every peer/host proxy).

static bool character_above_bbox(CObject* prop, const Fvector& char_pos)
{
    ICollisionForm* cform = prop->CFORM();
    if (!cform) return false;
    const Fbox& bb = cform->getBBox();
    Fvector half_extent;
    bb.getradius(half_extent);
    const float xz_half  = (half_extent.x > half_extent.z) ? half_extent.x : half_extent.z;
    const float xz_thr   = xz_half * 0.7f;
    const Fvector& prop_pos = prop->Position();
    const float dx = char_pos.x - prop_pos.x;
    const float dz = char_pos.z - prop_pos.z;
    if (dx*dx + dz*dz > xz_thr * xz_thr) return false;
    return char_pos.y > prop_pos.y;
}

static bool is_character_on_top(CObject* prop, XrrNetManager* mgr)
{
    if (!prop || !mgr) return false;
    if (CObject* actor = Level().CurrentEntity())
        if (character_above_bbox(prop, actor->Position()))
            return true;
    for (u32 hid : mgr->player_dummy_host_ids())
    {
        CObject* dummy = Level().Objects.net_Find(static_cast<u16>(hid));
        if (dummy && character_above_bbox(prop, dummy->Position()))
            return true;
    }
    return false;
}

static bool is_character_near(CObject* prop, float range, XrrNetManager* mgr)
{
    if (!prop || !mgr) return false;
    const Fvector& prop_pos = prop->Position();
    const float range_sq = range * range;
    if (CObject* actor = Level().CurrentEntity())
        if (prop_pos.distance_to_sqr(actor->Position()) < range_sq)
            return true;
    for (u32 hid : mgr->player_dummy_host_ids())
    {
        CObject* dummy = Level().Objects.net_Find(static_cast<u16>(hid));
        if (dummy && prop_pos.distance_to_sqr(dummy->Position()) < range_sq)
            return true;
    }
    return false;
}

// ── Wire write / read helpers ──────────────────────────────────────────────

static void write_phys_entry(XrrWriter& w, u16 object_id, const SPHNetState& st,
                              bool is_settled)
{
    u8 flags = 0;
    if (st.enabled)                                         flags |= FLAG_ENABLED;
    bool has_lv = st.linear_vel.square_magnitude()  > LINVEL_ZERO_SQ;
    bool has_av = st.angular_vel.square_magnitude() > ANGVEL_ZERO_SQ;
    if (has_lv)                                             flags |= FLAG_HAS_LINVEL;
    if (has_av)                                             flags |= FLAG_HAS_ANGVEL;
    if (is_settled)                                         flags |= FLAG_SETTLED;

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

static bool read_phys_entry(XrrReader& rd, u16& out_id, SPHNetState& st, bool& out_settled)
{
    out_id = rd.r_u16();
    u8 flags = rd.r_u8();
    out_settled = !!(flags & FLAG_SETTLED);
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
    //
    // NOTE: shell->Disable is essentially a no-op in xRay's bundled ODE —
    // dxProcessIslands clears every body's dxBodyDisabled flag at every
    // step (util.cpp:314-319).  Two compensating measures:
    //
    //   1. Heavy mass on each element.  Peer's actor contacts the mirror
    //      box → contact constraint: m_eff = m_actor × m_box / (m_actor +
    //      m_box).  With m_box = 1e6 kg, m_eff ≈ m_actor (100 kg).  Actor
    //      gets full stop impulse (actor blocked, no walk-through), box
    //      gets impulse ≈ J/1e6 ≈ 0 → no local push, no visual jitter from
    //      apply_kinematic_interp snapping the box back each tick.
    //
    //   2. Local collision damage suppression in
    //      CPHCollisionDamageReceiver::CollisionHit, which checks
    //      xrr_is_peer_kinematic_prop and returns early.  This prevents
    //      the GE_HIT path from accumulating fracture damage on peer's
    //      mirror — host is authoritative for destruction.
    //
    // Result: peer's actor is solidly blocked at the box (correct visual),
    // box stays at host's reported position (no local jitter), box never
    // breaks locally (no desync from peer destroying a box host has not).
    if (shell && m_body_disabled.insert(id).second)
    {
        shell->Disable();
        // Set each element's mass to effectively infinite for peer-side
        // contact resolution.  Host never calls push_kinematic_snapshot —
        // only peer receives PHYS_STATE_BULK / join_phys_objects — so
        // host's real prop masses are unaffected.
        //
        // Also disable gravity: with a 1e6 kg body, gravity force is 9.8e6 N
        // which adds ~10 cm/s of fall velocity per ODE step.  Without gravity
        // off, the body would drift downward between apply_kinematic_interp
        // resets, producing visible Y-jitter as the interp snaps it back.
        const u16 ne = shell->get_ElementsNumber();
        for (u16 e = 0; e < ne; ++e)
        {
            if (CPhysicsElement* elem = shell->get_ElementByStoreOrder(e))
            {
                elem->setMass(1.0e6f);
                elem->set_ApplyByGravity(false);
            }
        }
    }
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

        CPHSynchronize* sync = psh->PHGetSyncItem(0);
        if (!sync) continue;

        // Diagnostic: sample body position pre-stomp so we can see what ODE
        // moved it to since the last stomp.  Throttled ~1 Hz per object.
        SPHNetState pre_st;
        sync->get_State(pre_st);
        const Fvector pre_body_pos = pre_st.position;

        // Apply via sync->set_State, NOT shell->SetGlTransformDynamic.
        // Why: host's broadcast uses sync->get_State which returns COM-space
        // position (raw dBodyGetPosition, no mass-center offset applied).
        // shell->SetGlTransformDynamic interprets its input matrix as bone-
        // space — it compares to GetGlobalTransformDynamic which DOES apply
        // MulB43InverceLocalForm — so feeding a COM-space matrix produces a
        // delta offset by m_mass_center.  Result: peer's body ends up at
        // (TRUE_COM + m_mass_center) → visible float of ~mass_center.y above
        // host's authoritative position (typically 15-20 cm for a box with
        // bone at base + visual extending up).  sync->set_State routes
        // through SetGlobalPositionDynamic which writes dBodySetPosition
        // directly with COM-space input — matches what we transmit.
        SPHNetState state;
        state.position           = pos;
        state.previous_position  = pos;
        state.quaternion         = quat;
        state.previous_quaternion= quat;
        state.linear_vel .set(0, 0, 0);
        state.angular_vel.set(0, 0, 0);
        state.force      .set(0, 0, 0);
        state.torque     .set(0, 0, 0);
        state.enabled            = false;  // keep disabled — no-op after first
        sync->set_State(state);

        // Derive XFORM via InterpolateGlobalTransform (bone-space, applies
        // MulB43InverceLocalForm) so rendering matches the body+mesh layout.
        // This is what CPhysicObject::UpdateCL does in the normal ODE-driven
        // path; doing it here ensures XFORM is current even if Update doesn't
        // fire this frame.
        Fmatrix bone_xform;
        shell->InterpolateGlobalTransform(&bone_xform);
        psh->XFORM().set(bone_xform);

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

// Tracks props that have already had ODE auto-disable cleared by
// proxy_contact_log_cb, so the dBodySetAutoDisableFlag call is one-shot
// per prop.  Cleared on reset / on_object_destroyed so level transitions
// don't leave stale IDs blocking the one-shot.
static xr_set<u16> g_proxy_autodisable_off;

// Proxy character dBodyID → (intent velocity from PLAYER_VEL, ts of last
// non-trivial intent).  CProxyStalker::apply_remote_velocity updates this.
//
// We track ts_active_ms separately from ts_ms because peer's PLAYER_VEL
// stream legitimately includes low values (~0.04 m/s) interleaved with
// high ones (~1.5) — the override on the peer side fires *most* but not
// *every* frame while the player holds a walk key.  If we gate the push
// on the current frame's magnitude, those gap frames kill the force and
// the box gets nudged in fits and starts.  ts_active_ms is updated only
// when |vel_xz| > INTENT_ACTIVE_THRESH, giving us a "peer wants to walk
// right now" signal that survives the low-value gaps.
struct ProxyIntent
{
    Fvector vel;
    u32     ts_ms;          // last update from PLAYER_VEL (any magnitude)
    u32     ts_active_ms;   // last update with |vel_xz| > INTENT_ACTIVE_THRESH
};
static xr_hash_map<void*, ProxyIntent> g_proxy_intent_vel;
static constexpr float INTENT_ACTIVE_THRESH = 0.5f;  // m/s

// Proxy character dBodyID → timestamp of last contact with a physics prop.
// Updated in proxy_contact_log_cb every contact; queried by ai_stalker.cpp
// UpdateCL to decide whether to skip the per-frame mc->SetPosition teleport.
// While the mirror is pressing on a prop, the teleport slams it back to
// peer's stuck position each frame, preventing host-side advancement → box
// can't be pushed (sticking).  When jumping, the teleport causes large
// penetration impulses → wooden boxes fracture.  Skipping the teleport
// during recent prop contact lets ODE drive the mirror naturally.
static xr_hash_map<void*, u32> g_proxy_last_prop_contact_ts;

u32 xrr_proxy_ms_since_prop_contact(void* body)
{
    if (!body) return u32(-1);
    auto it = g_proxy_last_prop_contact_ts.find(body);
    if (it == g_proxy_last_prop_contact_ts.end()) return u32(-1);
    return Device.dwTimeGlobal - it->second;
}

void xrr_set_proxy_intent_velocity(void* body, const Fvector& vel)
{
    if (!body) return;
    ProxyIntent& pi = g_proxy_intent_vel[body];
    pi.vel = vel;
    pi.ts_ms = Device.dwTimeGlobal;
    const float mag_xz_sq = vel.x*vel.x + vel.z*vel.z;
    if (mag_xz_sq > INTENT_ACTIVE_THRESH * INTENT_ACTIVE_THRESH)
        pi.ts_active_ms = pi.ts_ms;
    // Diagnostic: log every accepted intent so we can correlate peer-sent
    // magnitudes with what the contact callback actually reads.  Throttled
    // 1 Hz per body.
    static xr_hash_map<void*, u32> s_apply_log_ms;
    auto lit = s_apply_log_ms.find(body);
    if (lit == s_apply_log_ms.end() || pi.ts_ms - lit->second > 1000)
    {
        s_apply_log_ms[body] = pi.ts_ms;
        const float mag = std::sqrtf(mag_xz_sq);
        Msg("[xrRazom] PROXY-INTENT-RX body=%p vel=(%.2f,%.2f,%.2f) mag_xz=%.2f",
            body, vel.x, vel.y, vel.z, mag);
    }
}

void XrrPhysBroadcast::on_object_destroyed(u16 id)
{
    m_tracked.erase(id);
    m_settled.erase(id);
    m_frozen_items.erase(id);
    m_push_debounce.erase(id);
    m_freeze_candidates.erase(id);
    g_proxy_autodisable_off.erase(id);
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
    g_proxy_autodisable_off.clear();
    g_proxy_intent_vel.clear();
    g_proxy_last_prop_contact_ts.clear();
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

// PHASE-1: when the proxy's character body contacts a physics prop:
//   1. Wake the prop's ODE body (CPHDisablingFull puts it to sleep after
//      L2frames=64 steps ≈ 0.85s of low motion).  Without waking, contacts
//      keep firing but the body doesn't integrate.
//   2. Add a continuous push force in the proxy's XZ velocity direction.
//      This serves two purposes:
//        a) Clears m_disabled each step (PHDisabling line 108:
//           "if (dDOT(force,force) > 0.f) m_disabled = false;").  Without
//           a continuous force, the body re-disables next step.
//        b) Drives the prop forward against static friction — ODE contact
//           constraint alone produces ~mass-equalizing impulse but static
//           friction can absorb most of it, especially after the prop
//           initially settles.
//   3. Log contact ~1 Hz per prop for diagnosis.
//
// Magnitude: force = prop_mass * push_accel where push_accel = 10 m/s².
// For a 50kg box: 500N/step.  Net acceleration after ~5 m/s² ground
// friction = 5 m/s² forward = walking-speed equilibrium.
static void proxy_contact_log_cb(bool& /*do_colide*/, bool bo1, dContact& c,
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

    dGeomID our_geom   = bo1 ? c.geom.g1 : c.geom.g2;
    dGeomID other_geom = bo1 ? c.geom.g2 : c.geom.g1;
    dBodyID our_body   = dGeomGetBody(our_geom);
    dBodyID other_body = dGeomGetBody(other_geom);
    if (!our_body || !other_body) return;

    // (1) Wake the prop — full multi-layer attack on the engine's three
    // independent disable layers, because each "one is enough" attempt has
    // failed in practice:
    //   - dBodySetAutoDisableFlag(0) defeats ODE's own velocity-based sleep
    //     (one-shot per prop; cleared on session reset).
    //   - shell->Enable() calls each element's Enable (→ shell EnableObject
    //     + dBodyEnable) AND the splitter Activate, which the engine's
    //     NearCallback uses when it auto-wakes a settled prop via
    //     obj2->EnableObject(obj1).  More thorough than our manual
    //     activate+enable pair.
    // (CPHIsland.variable_active is also a possible disable layer — if Merge
    // leaves it FALSE and Unmerge doesn't restore it for some reason,
    // dWorldStep is skipped for the body entirely.  We log isl_act below to
    // diagnose this; if it's FALSE here, we'll need to add an IslandReinit
    // call — but that's risky inside dCollide because it could disrupt
    // other contact pairs being processed, so we instrument first.)
    const u16 prop_id = static_cast<u16>(other->ID());
    // Record this contact for ai_stalker's "skip SetPosition while pushing"
    // gate.  Keyed by the proxy character body, not the prop, since the
    // gate question is "is THIS proxy currently in contact with ANY prop?"
    g_proxy_last_prop_contact_ts[static_cast<void*>(our_body)] = Device.dwTimeGlobal;

    // ── CUSHION-AS-DRIVER ─────────────────────────────────────────────────
    //
    // Mirror's body has no intent-driven momentum (see ai_stalker.cpp).
    // Push of host's crate is produced by the J_pen term of the contact
    // constraint: TryPosition advances the body into the crate each frame,
    // depth grows, ODE's penetration correction shoves the crate forward.
    //
    // J_pen = ERP × depth / dt  ⇒  Δv_step = ERP × depth / dt.
    //
    // Constant ERP made Δv proportional to depth — fine at 1 cm walking
    // contact (Δv ≈ 0.15 m/s), catastrophic at 25 cm desync wedge (Δv
    // ≈ 2.5 m/s, crate ejected, log 4459-4465 on 2026-05-24).
    //
    // Depth-bounded ERP:  erp = K / max(d_min, depth), clamped.
    // K is chosen so K/dt = target Δv per step.  Result: at any depth the
    // crate gains the same ~constant Δv per step — gentle walking-speed
    // push at low depth, no ejection spike at large depth.  Mirror still
    // visually overlaps the crate at large depth for a frame or two until
    // intent moves it out, which we accept (host-side cosmetic, peer
    // sees only the kinematic-interp playback of crate motion).
    constexpr float K_PUSH   = 0.0015f;   // target Δv per step ≈ 0.15 m/s
    constexpr float ERP_MAX  = 0.2f;
    constexpr float ERP_MIN  = 0.001f;
    const float depth_clamped = std::max(0.005f, float(c.geom.depth));
    float erp_dyn = K_PUSH / depth_clamped;
    if (erp_dyn > ERP_MAX) erp_dyn = ERP_MAX;
    if (erp_dyn < ERP_MIN) erp_dyn = ERP_MIN;

    // Velocity-gated CFM: when the OTHER body (crate) is already moving
    // fast — poltergeist throw, explosion debris, prior kick — make the
    // constraint very compliant so the contact barely fights the crate's
    // trajectory.  Impulse-suppression factor 1/(1 + cfm·m_eff/dt) ≈ 1/2500
    // at cfm=0.5, so the launched crate retains its velocity.  The contact
    // STILL fires — DamageReceiverCollisionCallback runs, the existing
    // CollisionHit cushion gates damage based on v_rel from peer-intent +
    // prop velocity.  So mirror takes the hit (peer's damage path) when
    // crate is genuinely fast; we just don't waste energy on a stiff
    // bounce-back that would also slow the crate.
    const dReal* v_other = dBodyGetLinearVel(other_body);
    const float other_speed_sq =
        float(v_other[0]) * float(v_other[0]) +
        float(v_other[1]) * float(v_other[1]) +
        float(v_other[2]) * float(v_other[2]);
    constexpr float LAUNCHED_SPEED_SQ = 4.0f * 4.0f;   // 4 m/s — between sprint and explosion
    const float cfm_dyn = (other_speed_sq > LAUNCHED_SPEED_SQ) ? 0.5f : 0.003f;

    c.surface.mode    |= dContactSoftERP | dContactSoftCFM;
    c.surface.soft_erp = erp_dyn;
    c.surface.soft_cfm = cfm_dyn;
    if (g_proxy_autodisable_off.find(prop_id) == g_proxy_autodisable_off.end())
    {
        dBodySetAutoDisableFlag(other_body, 0);
        g_proxy_autodisable_off.insert(prop_id);
    }
    CPhysicsShell* shell = nullptr;
    if (CGameObject* go = smart_cast<CGameObject*>(other))
    {
        if (CPhysicsShellHolder* psh = go->cast_physics_shell_holder())
            shell = psh->PPhysicsShell();
    }
    if (shell)
        shell->Enable();
    if (CPHObject* obj = other_gd->ph_object)
    {
        if (!obj->is_active())
            obj->activate();
    }
    if (!dBodyIsEnabled(other_body))
        dBodyEnable(other_body);

    // (2) Push via continuous FORCE, not velocity-set.  This is the engine's
    // own pattern (CPHElement::applyImpulseVsMC → dBodyAddForceAtRelPos) and
    // it solves the "live but frozen" bug we hit with dBodySetLinearVel:
    //
    //   - dBodySetLinearVel writes the velocity field with NO force on the
    //     body.  CPHDisablingFull's L1/L2 sleep check (PHDisabling.cpp:106-108)
    //     keeps m_disabled=false only when |force|>0; with zero force and a
    //     low time-integrated velocity (the body settled before our last
    //     contact), it flips m_disabled=true and calls dBodyDisable.  ODE
    //     stops integrating the body, but dBodyGetLinearVel still reports the
    //     last value we wrote — hence the host log showing box_v=(5.52,
    //     -0.00, -4.34) frozen for 3+ seconds.
    //
    //   - dBodyAddForce keeps |force|>0 each contact step, which the disable
    //     check explicitly observes ("m_disabled = false").  Body stays
    //     awake; ODE integrates the force into velocity each step; friction
    //     equilibrium settles around walking pace.
    //
    // Force magnitude: prop_mass × PUSH_ACCEL.  PUSH_ACCEL=20 m/s² produces
    // ~F=1000N on a 50kg box — high enough to overcome STALKER's mtl static
    // friction (μ_s up to ~2.0 on metal-on-concrete), so a stalled box can
    // be re-started even when the pusher is pressed against it at near-zero
    // ODE-reported velocity.
    //
    // Direction: prefer INTENT velocity (g_proxy_intent_vel — the peer's
    // PLAYER_VEL, what the player WANTS to walk at) over dBodyGetLinearVel
    // (the contact-pinned actual velocity).  When proxy is pressed against
    // a box, ODE's character physics clamps the body's actual velocity to
    // ~0.2 m/s in whatever direction the contact resolved, so direction
    // becomes jittery and points sideways or even into the box.  The intent
    // vector is the player's input direction transformed to world space,
    // which is what we actually want to push along.  Fall back to actual
    // velocity if no recent intent is recorded (host's own actor doesn't
    // populate this — host pushes via ODE contact constraint alone).
    //
    // dBodySetForce (not Add) is critical: when the box's CPHIsland goes
    // inactive (which happens routinely after a settle — character-body
    // contacts seem to leave the prop's island in an unsteppable state),
    // dWorldStep is skipped and AddForce stockpiles each frame without
    // clearing.  Logs showed 800+ kN of accumulated force after a few
    // seconds, which then released as a single fracture-inducing impulse
    // when the island re-activated, destroying the prop.  SetForce caps
    // the body's force vector at exactly this frame's intent each call,
    // so even if the island is stuck, the force never spikes.
    // Decoupled "is peer trying to push?" from "what magnitude this frame?":
    //
    // Gate ON intent ACTIVITY (was vel_xz > 0.5 m/s within last 200 ms),
    // NOT on this frame's magnitude.  Logs proved peer's PLAYER_VEL stream
    // legitimately oscillates 1.5 ⇆ 0.04 every few frames when actor is
    // blocked — using current-frame magnitude as a gate produces a sparse,
    // sputtering push that the prop's friction immediately defeats.
    //
    // Direction comes from the contact NORMAL, not the intent vector:
    // - Contact normal is always physically valid (ODE just resolved it).
    // - Peer-intent direction can be off-axis vs the actual contact face
    //   (player walks toward NE corner of box, contact is on N face), so
    //   normal-based push slides the box along the face the player is
    //   actually pressing — which feels right and matches what host's
    //   actor push does via vanilla ODE contact resolution.
    //
    // dContact convention: c.geom.normal points INTO body 1.  If we are
    // body 1 (bo1=true), normal points from box toward us; push box AWAY
    // from us = -normal.  If we are body 2, normal points from us toward
    // box; push direction = +normal.  Either way the formula gives "from
    // proxy through contact, into box."
    static constexpr u32 INTENT_ACTIVE_WINDOW_MS = 200;
    const u32 now_g = Device.dwTimeGlobal;
    auto iv = g_proxy_intent_vel.find(static_cast<void*>(our_body));
    const bool intent_recent = (iv != g_proxy_intent_vel.end()
        && iv->second.ts_active_ms != 0
        && now_g - iv->second.ts_active_ms < INTENT_ACTIVE_WINDOW_MS);
    const u32 intent_active_age_ms = (iv != g_proxy_intent_vel.end()
        && iv->second.ts_active_ms != 0)
        ? (now_g - iv->second.ts_active_ms) : 0xFFFFu;

    // No supplemental SetForce — rely on ODE's contact constraint alone.
    //
    // History: we used to apply ~1000N (50kg × 20 m/s²) along the contact
    // normal to "help" the prop move.  That was needed back when the proxy
    // had no real ODE velocity (the SetPosition-every-frame slamback meant
    // dBodyGetLinearVel(proxy_body) was ~0, so the contact constraint
    // couldn't transfer any momentum to the prop).  Now that the proxy
    // is driven by SetAcceleration + TryPosition (vanilla stalker pattern),
    // its body has true ODE velocity at intent magnitude, and the contact
    // constraint between proxy and prop transfers momentum exactly like
    // actor-push does — verified in logs where box_v_mag = proxy_v with
    // our force at zero (deficit-clamp branch hit).
    //
    // The 1000N continuous force is now actively harmful — combined with
    // penetration-resolution impulses (e.g. when the mirror lands or
    // brushes a stack of boxes from a fast vertical drop), it pushes total
    // impulse into the wooden-box fracture regime, destroying props.
    // Removing it eliminates that failure mode without losing push
    // functionality (ODE alone handles ~1.5 m/s walking push cleanly).
    //
    // We still zero the force on every contact frame so any residual from
    // an earlier code path doesn't linger if ODE doesn't step this body.
    dBodySetForce(other_body, 0.f, 0.f, 0.f);

    // (3) Throttled log including box POSITION — confirms whether ODE is
    // actually integrating motion, not just reporting cached velocity.
    static xr_hash_map<u16, u32> s_contact_log_ms;
    const u32 now_ms = Device.dwTimeGlobal;
    auto lit = s_contact_log_ms.find(prop_id);
    if (lit != s_contact_log_ms.end() && now_ms - lit->second < 500) return;
    s_contact_log_ms[prop_id] = now_ms;
    const float* n = c.geom.normal;
    const dReal* box_p = dBodyGetPosition(other_body);
    const dReal* box_v = dBodyGetLinearVel(other_body);
    const dReal* box_f = dBodyGetForce(other_body);
    const dReal* proxy_v_log = dBodyGetLinearVel(our_body);
    const float proxy_speed_xz = std::sqrtf(
        float(proxy_v_log[0]) * float(proxy_v_log[0])
      + float(proxy_v_log[2]) * float(proxy_v_log[2]));
    const float box_speed_xz = std::sqrtf(
        float(box_v[0]) * float(box_v[0])
      + float(box_v[2]) * float(box_v[2]));
    const int enabled = dBodyIsEnabled(other_body);
    CPHObject* dbg_obj = other_gd->ph_object;
    const int has_obj = dbg_obj ? 1 : 0;
    const int obj_active = (dbg_obj && dbg_obj->is_active()) ? 1 : 0;
    const int isl_active = (dbg_obj && dbg_obj->Island().IsActive()) ? 1 : 0;
    Msg("[xrRazom] PROXY-CONTACT prop=%u depth=%.3f normal=(%.2f,%.2f,%.2f) "
        "active=%d age_active=%ums proxy_v=%.2f box_v_mag=%.2f box_p=(%.2f,%.2f,%.2f) "
        "box_v=(%.2f,%.2f,%.2f) box_f=(%.0f,%.0f,%.0f) "
        "en=%d has_obj=%d obj_act=%d isl_act=%d",
        prop_id, c.geom.depth, n[0], n[1], n[2],
        intent_recent ? 1 : 0, intent_active_age_ms,
        proxy_speed_xz, box_speed_xz,
        (float)box_p[0], (float)box_p[1], (float)box_p[2],
        (float)box_v[0], (float)box_v[1], (float)box_v[2],
        (float)box_f[0], (float)box_f[1], (float)box_f[2], enabled,
        has_obj, obj_active, isl_active);
}

void xrr_install_proxy_contact_logger(CPHMovementControl* mc)
{
    if (mc) mc->SetOjectContactCallback(&proxy_contact_log_cb);
}

// READ-ONLY diagnostic: log the same fields as proxy_contact_log_cb but
// without ANY body modification.  Installed on host's actor so we can
// compare how the engine reports box state during a known-working push
// (actor → vanilla ODE → box moves) vs the broken proxy push.  Frame-
// for-frame field comparison will reveal what's different about ph_object
// / island / enable state in each scenario.
static void actor_contact_diag_cb(bool& /*do_colide*/, bool bo1, dContact& c,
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

    dGeomID our_geom   = bo1 ? c.geom.g1 : c.geom.g2;
    dGeomID other_geom = bo1 ? c.geom.g2 : c.geom.g1;
    dBodyID our_body   = dGeomGetBody(our_geom);
    dBodyID other_body = dGeomGetBody(other_geom);
    if (!our_body || !other_body) return;

    // Throttled log only — no wake, no force, no anything.
    static xr_hash_map<u16, u32> s_actor_log_ms;
    const u16 prop_id = static_cast<u16>(other->ID());
    const u32 now_ms = Device.dwTimeGlobal;
    auto lit = s_actor_log_ms.find(prop_id);
    if (lit != s_actor_log_ms.end() && now_ms - lit->second < 500) return;
    s_actor_log_ms[prop_id] = now_ms;

    const dReal* avel = dBodyGetLinearVel(our_body);
    const float actor_speed = std::sqrtf(float(avel[0]) * float(avel[0])
                                       + float(avel[2]) * float(avel[2]));
    const float* n = c.geom.normal;
    const dReal* box_p = dBodyGetPosition(other_body);
    const dReal* box_v = dBodyGetLinearVel(other_body);
    const dReal* box_f = dBodyGetForce(other_body);
    const int enabled = dBodyIsEnabled(other_body);
    CPHObject* dbg_obj = other_gd->ph_object;
    const int has_obj = dbg_obj ? 1 : 0;
    const int obj_active = (dbg_obj && dbg_obj->is_active()) ? 1 : 0;
    const int isl_active = (dbg_obj && dbg_obj->Island().IsActive()) ? 1 : 0;
    Msg("[xrRazom] ACTOR-CONTACT prop=%u depth=%.3f normal=(%.2f,%.2f,%.2f) "
        "actor_speed=%.2f box_p=(%.2f,%.2f,%.2f) box_v=(%.2f,%.2f,%.2f) "
        "box_f=(%.0f,%.0f,%.0f) en=%d has_obj=%d obj_act=%d isl_act=%d",
        prop_id, c.geom.depth, n[0], n[1], n[2], actor_speed,
        (float)box_p[0], (float)box_p[1], (float)box_p[2],
        (float)box_v[0], (float)box_v[1], (float)box_v[2],
        (float)box_f[0], (float)box_f[1], (float)box_f[2], enabled,
        has_obj, obj_active, isl_active);
}

void xrr_install_actor_contact_diag(CPHMovementControl* mc)
{
    if (mc) mc->SetOjectContactCallback(&actor_contact_diag_cb);
}

bool xrr_is_peer_kinematic_prop(u16 id)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr) return false;
    return mgr->phys_broadcast().is_body_disabled(id);
}

bool xrr_mirror_cushion_suppress(u16 damager_id, u16 our_id, u16 our_bone_id)
{
    // Only applies to player-dummy mirror damagers.  Everything else (host
    // actor, NPCs, prop-vs-prop chains, poltergeist-thrown box hitting the
    // mirror) flows through unchanged — for those, source_id is not a
    // player-dummy and we early-return false.
    if (!xrr_is_player_dummy(damager_id)) return false;
    if (!g_pGameLevel) return false;

    // Resolve mirror's character body — needed as the KEY into the intent
    // map, not to read dBodyGetLinearVel.  See the long comment below for
    // why we don't trust the body's stored velocity.
    CObject* dmgr = Level().Objects.net_Find(damager_id);
    if (!dmgr) return false;
    CEntityAlive* ea = smart_cast<CEntityAlive*>(dmgr);
    if (!ea) return false;
    CCharacterPhysicsSupport* cps = ea->character_physics_support();
    if (!cps) return false;
    CPHMovementControl* mc = cps->movement();
    if (!mc) return false;
    CPHCharacter* ch = mc->PHCharacter();
    if (!ch) return false;
    dBodyID body_dmgr = ch->get_body();
    if (!body_dmgr) return false;

    // Resolve our prop body for the contacted bone.
    CObject* self = Level().Objects.net_Find(our_id);
    if (!self) return false;
    CGameObject* go_self = smart_cast<CGameObject*>(self);
    if (!go_self) return false;
    CPhysicsShellHolder* psh = go_self->cast_physics_shell_holder();
    if (!psh) return false;
    CPhysicsShell* shell = psh->PPhysicsShell();
    if (!shell) return false;
    CODEGeom* og = shell->get_GeomByID(our_bone_id);
    if (!og) return false;
    dBodyID body_self = dGeomGetBody(og->geom());
    if (!body_self) return false;

    // ── Velocity gating ───────────────────────────────────────────────────
    // First version of this gate trusted dBodyGetLinearVel on the mirror,
    // on the assumption that SetMaximumVelocity bounded the body to walk/
    // sprint speed regardless of TryPosition substep math.  Logs from
    // 2026-05-24 (xray_riabk.log:5065) disproved that: a TryPosition
    // catch-up substep wrote proxy_v=15.30 m/s into dBodyGetLinearVel,
    // sailed past the cushion (15.3 > 3.5), and the box broke.
    //
    // Two sources are immune to substep phantoms:
    //   • peer's PLAYER_VEL (g_proxy_intent_vel) — peer's input direction
    //     magnitude, never spiked by host-side substep math.
    //   • the PROP's body velocity — the box's real momentum (only nonzero
    //     when something has actually transferred energy to it).
    //
    // Take the MAX of those.  If both are below the cushion, no real
    // momentum exists on either side → suppress.  If either is above,
    // there is legitimate momentum somewhere (peer sprinting, prop
    // launched at mirror, explosion fragment) → allow.
    float intent_mag_xz = 0.f;
    auto iv_it = g_proxy_intent_vel.find(static_cast<void*>(body_dmgr));
    if (iv_it != g_proxy_intent_vel.end())
    {
        const Fvector& iv = iv_it->second.vel;
        intent_mag_xz = _sqrt(iv.x*iv.x + iv.z*iv.z);
    }

    const dReal* v_s = dBodyGetLinearVel(body_self);
    const float prop_speed = _sqrt(
        float(v_s[0])*float(v_s[0])
      + float(v_s[1])*float(v_s[1])
      + float(v_s[2])*float(v_s[2]));

    const float vel_gate = (intent_mag_xz > prop_speed) ? intent_mag_xz : prop_speed;

    // Threshold sits between run (3.0 m/s) and sprint (5.0 m/s) so that
    // walking, post-stop coast, TryPosition catch-up, and sustained wedged
    // push (all peer-intent ≤ 1.5, prop velocity ≤ 1.5) are filtered;
    // sprint impact and thrown-prop hits (≥ 5.0) pass through.
    constexpr float CUSHION_M_PER_S = 3.5f;
    const bool suppress = vel_gate < CUSHION_M_PER_S;

    // Per-prop throttled log on EVERY call (suppress and allow both) — the
    // previous suppress-only log left us blind to whether the function was
    // even being entered when boxes broke.  200 ms keeps the trail visible
    // without flooding.
    static xr_hash_map<u16, u32> s_cushion_log_ms;
    const u32 now_ms = Device.dwTimeGlobal;
    auto lit = s_cushion_log_ms.find(our_id);
    if (lit == s_cushion_log_ms.end() || now_ms - lit->second > 200)
    {
        s_cushion_log_ms[our_id] = now_ms;
        const dReal* v_d = dBodyGetLinearVel(body_dmgr);
        const float body_mag_xz = _sqrt(
            float(v_d[0])*float(v_d[0])
          + float(v_d[2])*float(v_d[2]));
        Msg("[xrRazom] CUSHION %s prop=%u dmgr=%u intent=%.2f prop_v=%.2f "
            "body_v_xz=%.2f gate=%.2f",
            suppress ? "suppress" : "allow",
            our_id, damager_id, intent_mag_xz, prop_speed,
            body_mag_xz, vel_gate);
    }

    return suppress;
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

    // PHASE-1 PIVOT (host-authoritative kinematic): peer plays back host's
    // state stream via apply_kinematic_interp; no symmetric ODE → no kick
    // replication needed.  Host's actor and proxies push host's prop via
    // natural ODE contact (filters disabled in Actor.cpp / xrr_proxy_stalker
    // .cpp), and the state propagates to peers through PHYS_STATE_BULK.
    // detect_contact_push(mgr, dt_ms);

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

    struct Eligible { u16 id; PhysSyncEntry* entry; SPHNetState st; bool settled; };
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
                m_settled[id] = obj->Position();  // record but keep in m_tracked for keep-alive
        }

        // "Settled" = host's barrel hasn't moved > 3 cm for SETTLE_MS.  Don't
        // erase from m_tracked: peer's barrel may still be displaced (ODE
        // non-determinism), and drift correction needs a live signal to
        // converge against.  Emit at SETTLED_REBROADCAST_MS (low) rate,
        // bypassing the delta gate so the unchanged state still ships.
        const bool is_settled = !tele_grabbed
            && now - entry.last_changed_ms > SETTLE_MS;

        // Distance-band skip: is this object due to emit this frame?
        const u32 skip = phys_skip_for_dist_sq(d_sq);
        if (skip > 1 && entry.last_sent_frame != 0
            && m_tick - entry.last_sent_frame < skip)
            continue;

        if (is_settled)
        {
            // Keep-alive throttle — drop everything but the periodic re-send.
            // Tighter cadence when a character is near (≤3 m): the prop could
            // be the target of an imminent push/jump, so we want it sub-cm
            // aligned at the moment of interaction.  Far-away settled props
            // tick at the cheap 3 s cadence.
            static constexpr u32 SETTLED_REBROADCAST_FAR_MS  = 3000;
            static constexpr u32 SETTLED_REBROADCAST_NEAR_MS = 500;
            const u32 interval = is_character_near(obj, 3.f, mgr)
                ? SETTLED_REBROADCAST_NEAR_MS
                : SETTLED_REBROADCAST_FAR_MS;
            if (entry.last_settled_emit_ms != 0
                && now - entry.last_settled_emit_ms < interval)
                continue;
            entry.last_settled_emit_ms = now;
            // Fall through and emit the (unchanged) state; skip delta gate.
        }
        else
        {
            // Delta check — nothing to say if state hasn't moved enough.
            float pos_d_sq = entry.last_sent_pos.distance_to_sqr(st.position);
            float qdot = entry.last_sent_qx * st.quaternion.x
                       + entry.last_sent_qy * st.quaternion.y
                       + entry.last_sent_qz * st.quaternion.z
                       + entry.last_sent_qw * st.quaternion.w;
            if (qdot < 0.f) qdot = -qdot;

            if (pos_d_sq < POS_DELTA_SQ && qdot > QUAT_DOT_THRESHOLD)
                continue;

            // Object is active again — clear the settled emit timestamp so
            // a future re-settle starts the keep-alive cycle fresh.
            entry.last_settled_emit_ms = 0;
        }

        eligible.push_back({ id, &entry, st, is_settled });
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

        write_phys_entry(w, e.id, e.st, e.settled);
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

    // PHASE-1 PIVOT (host-authoritative kinematic):
    //   • Kicks disabled (see on_host_tick).
    //   • apply_kinematic_interp drives all prop bodies on peer from the
    //     host-broadcast snapshot stream in m_kin_snapshots.  Bodies are
    //     one-shot-Disabled by push_kinematic_snapshot so local ODE never
    //     fights the playback; the geom transform is stomped every frame
    //     from the lerp between prev/curr snapshots at (now - INTERP_DELAY_MS).
    // detect_contact_push(mgr, dt_ms);
    apply_kinematic_interp();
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
        bool host_settled = false;
        if (!read_phys_entry(rd, object_id, host_st, host_settled)) break;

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

        // PHASE-1 PIVOT (host-authoritative kinematic): hand the host-
        // broadcast state to push_kinematic_snapshot.  It records prev/curr
        // for apply_kinematic_interp (called per peer tick) and one-shot
        // Disable()s the prop's body so peer-side ODE never fights the
        // playback.  No more drift-correction spring, FLAG_SETTLED snap,
        // on-top guard, kick grace window — the entire correction
        // machinery is bypassed because divergence cannot exist (only one
        // simulation is authoritative; peer just plays it back).
        //
        // host_settled is still parsed from the wire but is informational —
        // the kinematic interp behaves identically for active vs settled
        // broadcasts.  Phase 2 will remove the FLAG_SETTLED bit and the
        // remaining unused machinery.
        (void)host_settled;
        XrrNetManager* mgr = XrrNetManager::get();
        if (!mgr) continue;
        mgr->phys_broadcast().push_kinematic_snapshot(
            object_id, host_st.position, host_st.quaternion, shell);
        ++applied;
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

        write_phys_entry(w, obj->ID(), st, /*is_settled=*/false);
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
        bool unused_settled = false;
        if (!read_phys_entry(rd, object_id, st, unused_settled)) break;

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

        // PHASE-1 PIVOT: seed the kinematic-interp pipeline so the body
        // gets Disable()d immediately (preventing peer ODE from drifting
        // the prop before the first PHYS_STATE_BULK arrives) and a first
        // snapshot exists in m_kin_snapshots for apply_kinematic_interp
        // to lerp toward once the second broadcast lands.
        if (XrrNetManager* mgr = XrrNetManager::get())
            mgr->phys_broadcast().push_kinematic_snapshot(
                object_id, st.position, st.quaternion, psh->PPhysicsShell());

        ++applied;
    }

    Msg("[xrRazom] JOIN_PHYS_OBJECTS: %u/%u applied", applied, count);
}
