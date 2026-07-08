#include "stdafx.h"
#include "pch_script.h"
#include "xrr_telekinesis_sync.h"
#include "xrr_physics_sync.h"
#include "xrr_mirror_map.h"
#include "xrr_sync_uid.h"   // xrr_uid_for_host_id — never-recycled monster identity
#include "../net/xrr_net_manager.h"
#include "../net/xrr_net_rpc.h"
#include "../core/xrr_buf.h"
#include "Level.h"
#include "../../xrEngine/xr_object_list.h"
#include "PhysicsShellHolder.h"
#include "GameObject.h"
#include "../../xrphysics/PhysicsShell.h"
#include "../../xrServerEntities/PHSynchronize.h"
#include "ai/monsters/telekinesis.h"
#include "ai/monsters/basemonster/base_monster.h"
#include "ai/monsters/burer/burer.h"
#include "ai/monsters/poltergeist/poltergeist.h"
#include "ParticlesPlayer.h"
#include "../../xrphysics/icolisiondamageinfo.h"

// ── Host-side state ───────────────────────────────────────────────────────

static xr_hash_map<u16, TeleGrabEntry>  s_host_grabs;

// ── Peer-side state ───────────────────────────────────────────────────────

static xr_hash_map<u16, TelePeerEntry>  s_peer_grabs;

// ── Object resolution ─────────────────────────────────────────────────────
// Wire ids on TELE_GRAB / TELE_RELEASE are host-canonical.  Use the shared
// mirror-map resolver so Pass-2 spawned mirrors (host runtime-spawned phys
// props where host_id != peer_local_id) resolve correctly.  Host-side
// callers pass their own local ids, which resolve via the direct net_Find
// branch of xrr_resolve_host_id (identity case).

static CPhysicsShellHolder* resolve_psh(u16 id)
{
    CObject* obj = xrr_resolve_host_id(id);
    if (!obj) return nullptr;
    CGameObject* go = smart_cast<CGameObject*>(obj);
    if (!go) return nullptr;
    CPhysicsShellHolder* psh = go->cast_physics_shell_holder();
    if (!psh || !psh->PPhysicsShell()) return nullptr;
    return psh;
}

// ── Wire helpers ──────────────────────────────────────────────────────────

static void send_tele_grab_msg(XrrNetManager* mgr, u16 object_id, u16 monster_id,
                               u8 monster_type, float height)
{
    XrrWriter w;
    w.w_u16(object_id);                          // grabbed prop (item-map, unchanged)
    w.w_u32(xrr_uid_for_host_id(monster_id));    // never-recycled monster identity (was u16)
    w.w_u8(monster_type);
    w.w_f32(height);
    mgr->send_rpc_all(XrrMsgType::TELE_GRAB, w.buf);
}

// fire_mode: 0 = passive drop (monster gave up), 1 = throw (monster fired).
// Throw trajectory + flight is host-simulated on the real prop and replicated
// via PHYS_STATE_BULK; fire_mode is kept on the wire purely so peer-side audio
// or VFX can later branch on drop-vs-throw without another protocol bump.
static void send_tele_release_msg(XrrNetManager* mgr, u16 object_id, u8 fire_mode)
{
    XrrWriter w;
    w.w_u16(object_id);
    w.w_u8(fire_mode);
    mgr->send_rpc_all(XrrMsgType::TELE_RELEASE, w.buf);
}

static void send_tele_grab_to(XrrNetManager* mgr, HSteamNetConnection conn,
                              u16 object_id, u16 monster_id,
                              u8 monster_type, float height)
{
    XrrWriter w;
    w.w_u16(object_id);                          // grabbed prop (item-map, unchanged)
    w.w_u32(xrr_uid_for_host_id(monster_id));    // never-recycled monster identity (was u16)
    w.w_u8(monster_type);
    w.w_f32(height);
    XrrRpcDispatcher::send_reliable(conn, XrrMsgType::TELE_GRAB, w.buf);
}

// ── Host API ──────────────────────────────────────────────────────────────

void xrr_tele_on_activate(u16 monster_id, u16 object_id, u8 monster_type, float height)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host() || !mgr->has_active_peers()) return;

    s_host_grabs[object_id] = { monster_id, monster_type, height };
    send_tele_grab_msg(mgr, object_id, monster_id, monster_type, height);
    mgr->phys_broadcast().mark_interesting(object_id);
}

void xrr_tele_on_fire_t(u16 monster_id, u16 object_id,
                         float tx, float ty, float tz, float fire_time)
{
    (void)tx; (void)ty; (void)tz; (void)fire_time;

    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host() || !mgr->has_active_peers()) return;

    s_host_grabs.erase(object_id);
    send_tele_release_msg(mgr, object_id, 1);
}

void xrr_tele_on_deactivate(u16 monster_id)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host() || !mgr->has_active_peers()) return;

    xr_vector<u16> to_release;
    for (const auto& kv : s_host_grabs)
    {
        if (kv.second.monster_id == monster_id)
            to_release.push_back(kv.first);
    }
    for (u16 oid : to_release)
    {
        send_tele_release_msg(mgr, oid, 0);
        s_host_grabs.erase(oid);
    }
}

// ── Host tick safety net ──────────────────────────────────────────────────

void xrr_tele_host_tick(XrrNetManager* mgr)
{
    if (s_host_grabs.empty()) return;

    xr_vector<u16> stale;
    for (const auto& kv : s_host_grabs)
    {
        u16 oid = kv.first;
        u16 mid = kv.second.monster_id;

        CObject* obj = Level().Objects.net_Find(oid);
        if (!obj || obj->getDestroy())
        {
            stale.push_back(oid);
            continue;
        }

        CPhysicsShellHolder* psh = resolve_psh(oid);
        if (!psh)
        {
            stale.push_back(oid);
            continue;
        }

        CObject* mon = Level().Objects.net_Find(mid);
        if (!mon || mon->getDestroy())
        {
            stale.push_back(oid);
            continue;
        }

        CTelekinesis* tk = smart_cast<CTelekinesis*>(mon);
        if (!tk || !tk->is_active_object(psh))
            stale.push_back(oid);
    }

    for (u16 oid : stale)
    {
        send_tele_release_msg(mgr, oid, 0);
        s_host_grabs.erase(oid);
    }
}

bool xrr_tele_is_grabbed(u16 object_id)
{
    return s_host_grabs.count(object_id) > 0;
}

void xrr_tele_mark_grabbed_interesting(XrrNetManager* mgr)
{
    for (const auto& kv : s_host_grabs)
        mgr->phys_broadcast().mark_interesting(kv.first);
}

// ── Peer handlers ─────────────────────────────────────────────────────────

// Both mirror their respective monster's own file-local SCollisionHitCallback
// (poltergeist_telekinesis.cpp / burer_state_attack_tele.h). Host attaches its
// own copy on the real prop right before firing it; on the peer the object is
// never grabbed/fired through the real AI (mirror schedule is cut — see
// CPoltergeist::shedule_Update / base_monster.cpp), so the real attach site
// never runs there and set_collision_hit_callback() is never called on the
// peer's copy of the item. The peer's own local physics still detects a
// genuine contact against the peer's own actor (Local()-gated
// CActor::g_Physics) — attach the same overrides here, using data already
// sent at grab time (TelePeerEntry), so no protocol change is needed.

// Poltergeist: overrides both the health-loss fraction and the initiator.
// Without it, damage falls through to the generic velocity-threshold
// fallback, which is near-zero for the slow arc a poltergeist throws with —
// net effect: no damage on peer.
struct PeerPoltergeistCollisionCallback : public ICollisionHitCallback
{
    CObject* m_initiator;
    float    m_damage_fraction;
    bool     m_done = false;

    PeerPoltergeistCollisionCallback(CObject* initiator, float damage_fraction)
        : m_initiator(initiator), m_damage_fraction(damage_fraction)
    {}

    void call(CObject*& obj, float min_cs, float max_cs, float& cs, float& hl,
              ICollisionDamageInfo* di) override
    {
        (void)max_cs;
        if (m_done) return;
        m_done = true;

        obj = nullptr;
        if (cs > min_cs * 0.5f)
        {
            hl  = m_damage_fraction;
            obj = m_initiator;
        }
        di->SetInitiated();
    }
};

// Burer: attribution only — it never overrides hl, so damage itself already
// flows through the generic velocity-threshold fallback on peer today. Without
// this, a burer-thrown prop that lands on a peer deals damage but is not
// attributed to the burer (wrong/no initiator).
struct PeerBurerCollisionCallback : public ICollisionHitCallback
{
    CObject* m_initiator;
    bool     m_done = false;

    PeerBurerCollisionCallback(CObject* initiator) : m_initiator(initiator) {}

    void call(CObject*& obj, float min_cs, float /*max_cs*/, float& cs, float& /*hl*/,
              ICollisionDamageInfo* di) override
    {
        if (m_done) return;
        m_done = true;

        obj = nullptr;
        if (cs > min_cs * 0.5f)
            obj = m_initiator;

        di->SetInitiated();
    }
};

static void peer_stop_effects(u16 local_id, const TelePeerEntry& entry)
{
    if (!entry.effects_active) return;

    CPhysicsShellHolder* psh = resolve_psh(local_id);
    if (!psh) return;

    if (entry.monster_type == 0)
    {
        CParticlesPlayer* PP = smart_cast<CParticlesPlayer*>(psh);
        if (PP)
        {
            CObject* mon = Level().Objects.net_Find(entry.monster_mirror_id);
            CBurer* burer = mon ? smart_cast<CBurer*>(mon) : nullptr;
            if (burer && burer->particle_tele_object)
                PP->StopParticles(burer->particle_tele_object, BI_NONE, true);
        }
    }
}

void xrr_handle_tele_grab(XrrReader& rd)
{
    u16 object_id    = rd.r_u16();
    u32 monster_uid  = rd.r_u32();   // was u16 host id; now never-recycled uid
    u8  monster_type = rd.r_u8();
    float height     = rd.r_f32();
    (void)height;

    if (!rd.good()) return;

    // No body-state writes here: the prop's motion (lift, hover, throw flight)
    // is driven host-side and replicated via PHYS_STATE_BULK → push_kinematic_
    // snapshot / apply_kinematic_interp.  Touching gravity / Enable / velocity
    // would un-Disable the body and let peer-side ODE fight the kinematic
    // playback, producing duplicated collision audio.

    CPhysicsShellHolder* psh = resolve_psh(object_id);
    if (!psh) return;

    XrrNetManager* mgr = XrrNetManager::get();
    u16 monster_mirror = u16(-1);
    if (mgr)
        monster_mirror = mgr->mirrors().client_id_by_uid(monster_uid);

    TelePeerEntry entry = {};
    entry.monster_mirror_id = monster_mirror;
    entry.monster_type      = monster_type;
    entry.effects_active    = false;

    if (monster_type == 0 && monster_mirror != u16(-1))
    {
        CObject* mon = Level().Objects.net_Find(monster_mirror);
        CBurer* burer = mon ? smart_cast<CBurer*>(mon) : nullptr;
        if (burer && burer->particle_tele_object)
        {
            CParticlesPlayer* PP = smart_cast<CParticlesPlayer*>(psh);
            if (PP)
            {
                PP->StartParticles(burer->particle_tele_object,
                                   Fvector().set(0.f, 0.1f, 0.f), psh->ID());
                entry.effects_active = true;
            }
        }
    }

    s_peer_grabs[object_id] = entry;
}

void xrr_handle_tele_release(XrrReader& rd)
{
    u16 object_id = rd.r_u16();
    u8  fire_mode = rd.r_u8();

    if (!rd.good()) return;

    // Body-state restore is unnecessary: under host-authoritative kinematic
    // playback the body stays Disabled on peer regardless of grab state, and
    // host simulates both the throw trajectory and the post-release fall on
    // its real prop.  Peer plays the result back through apply_kinematic_interp.

    auto it = s_peer_grabs.find(object_id);
    if (it != s_peer_grabs.end())
    {
        // Real throw (not a passive drop): attach the same collision-hit
        // callback override the host attaches at its own fire site — see
        // PeerPoltergeistCollisionCallback / PeerBurerCollisionCallback above.
        if (fire_mode == 1)
        {
            CObject* mon = Level().Objects.net_Find(it->second.monster_mirror_id);
            CPhysicsShellHolder* psh = resolve_psh(object_id);

            if (it->second.monster_type == 1)   // poltergeist
            {
                CPoltergeist* polter = mon ? smart_cast<CPoltergeist*>(mon) : nullptr;
                CPolterTele* tele = polter ? smart_cast<CPolterTele*>(polter->ability()) : nullptr;
                if (tele && psh)
                {
                    psh->set_collision_hit_callback(
                        xr_new<PeerPoltergeistCollisionCallback>(polter, tele->collision_damage_fraction()));
                }
            }
            else if (it->second.monster_type == 0)   // burer
            {
                if (mon && psh)
                    psh->set_collision_hit_callback(xr_new<PeerBurerCollisionCallback>(mon));
            }
        }

        peer_stop_effects(object_id, it->second);
        s_peer_grabs.erase(it);
    }
}

// ── Lifecycle ─────────────────────────────────────────────────────────────

void xrr_tele_reset()
{
    xrr_tele_cleanup_peer_effects();
    s_host_grabs.clear();
}

void xrr_tele_cleanup_peer_effects()
{
    for (const auto& kv : s_peer_grabs)
        peer_stop_effects(kv.first, kv.second);
    s_peer_grabs.clear();
}

// ── Join-time bulk ────────────────────────────────────────────────────────

void xrr_send_join_tele_objects(HSteamNetConnection conn, u64 netid)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr) return;

    for (const auto& kv : s_host_grabs)
    {
        send_tele_grab_to(mgr, conn, kv.first,
                          kv.second.monster_id, kv.second.monster_type,
                          kv.second.target_height);
    }
}
