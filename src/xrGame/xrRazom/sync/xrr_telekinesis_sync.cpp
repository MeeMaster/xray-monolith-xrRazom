#include "stdafx.h"
#include "pch_script.h"
#include "xrr_telekinesis_sync.h"
#include "xrr_physics_sync.h"
#include "../net/xrr_net_manager.h"
#include "../net/xrr_net_rpc.h"
#include "../core/xrr_buf.h"
#include "Level.h"
#include "../../xrEngine/xr_object_list.h"
#include "PhysicsShellHolder.h"
#include "GameObject.h"
#include "../../xrphysics/PhysicsShell.h"
#include "../../xrServerEntities/PHSynchronize.h"
#include "../../xrphysics/MathUtils.h"
#include "ai/monsters/telekinesis.h"
#include "ai/monsters/basemonster/base_monster.h"
#include "ai/monsters/burer/burer.h"
#include "ParticlesPlayer.h"

// ── Host-side state ───────────────────────────────────────────────────────

static xr_hash_map<u16, TeleGrabEntry>  s_host_grabs;

// ── Peer-side state ───────────────────────────────────────────────────────

static xr_hash_map<u16, TelePeerEntry>  s_peer_grabs;
static xr_hash_map<u16, u32>           s_tele_release_tick;

static constexpr u32 TELE_THROW_GRACE_MS = 1500;

// ── Object resolution (same pattern as xrr_physics_sync.cpp) ─────────────

static CPhysicsShellHolder* resolve_psh(u16 id)
{
    CObject* obj = Level().Objects.net_Find(id);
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
    w.w_u16(object_id);
    w.w_u16(monster_id);
    w.w_u8(monster_type);
    w.w_f32(height);
    mgr->send_rpc_all(XrrMsgType::TELE_GRAB, w.buf);
}

static void send_tele_release_msg(XrrNetManager* mgr, u16 object_id,
                                  u8 fire_mode,
                                  float tx = 0.f, float ty = 0.f, float tz = 0.f,
                                  float fire_time = 0.f)
{
    XrrWriter w;
    w.w_u16(object_id);
    w.w_u8(fire_mode);
    if (fire_mode == 1)
    {
        w.w_f32(tx);
        w.w_f32(ty);
        w.w_f32(tz);
        w.w_f32(fire_time);
    }
    mgr->send_rpc_all(XrrMsgType::TELE_RELEASE, w.buf);
}

static void send_tele_grab_to(XrrNetManager* mgr, HSteamNetConnection conn,
                              u16 object_id, u16 monster_id,
                              u8 monster_type, float height)
{
    XrrWriter w;
    w.w_u16(object_id);
    w.w_u16(monster_id);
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
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host() || !mgr->has_active_peers()) return;

    s_host_grabs.erase(object_id);
    send_tele_release_msg(mgr, object_id, 1, tx, ty, tz, fire_time);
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

bool xrr_tele_is_peer_grabbed(u16 object_id)
{
    return s_peer_grabs.count(object_id) > 0;
}

bool xrr_tele_in_throw_grace(u16 object_id)
{
    auto it = s_tele_release_tick.find(object_id);
    if (it == s_tele_release_tick.end()) return false;
    if (Device.dwTimeGlobal - it->second > TELE_THROW_GRACE_MS)
    {
        s_tele_release_tick.erase(it);
        return false;
    }
    return true;
}

void xrr_tele_mark_grabbed_interesting(XrrNetManager* mgr)
{
    for (const auto& kv : s_host_grabs)
        mgr->phys_broadcast().mark_interesting(kv.first);
}

// ── Peer handlers ─────────────────────────────────────────────────────────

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
    u16 monster_hid  = rd.r_u16();
    u8  monster_type = rd.r_u8();
    float height     = rd.r_f32();

    if (!rd.good()) return;

    CPhysicsShellHolder* psh = resolve_psh(object_id);
    if (!psh) return;

    CPhysicsShell* shell = psh->PPhysicsShell();
    shell->set_ApplyByGravity(FALSE);
    shell->Enable();

    // Zero all velocities so the shell sits still until our frame update moves it.
    shell->set_LinearVel(Fvector().set(0.f, 0.f, 0.f));
    shell->set_AngularVel(Fvector().set(0.f, 0.f, 0.f));

    XrrNetManager* mgr = XrrNetManager::get();
    u16 monster_mirror = u16(-1);
    if (mgr)
        monster_mirror = mgr->mirrors().client_id(u32(monster_hid));

    TelePeerEntry entry = {};
    entry.monster_mirror_id = monster_mirror;
    entry.monster_type      = monster_type;
    entry.effects_active    = false;
    entry.target_pos        = psh->Position();
    entry.target_rot.set(0.f, 0.f, 0.f, 1.f);
    entry.has_target        = false;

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

    float tx = 0.f, ty = 0.f, tz = 0.f, fire_time = 0.f;
    if (fire_mode == 1)
    {
        tx        = rd.r_f32();
        ty        = rd.r_f32();
        tz        = rd.r_f32();
        fire_time = rd.r_f32();
    }

    if (!rd.good()) return;

    auto it = s_peer_grabs.find(object_id);
    if (it != s_peer_grabs.end())
    {
        peer_stop_effects(object_id, it->second);
        s_peer_grabs.erase(it);
    }

    if (fire_mode == 1)
        s_tele_release_tick[object_id] = Device.dwTimeGlobal;

    CPhysicsShellHolder* psh = resolve_psh(object_id);
    if (!psh) return;

    CPhysicsShell* shell = psh->PPhysicsShell();
    shell->set_ApplyByGravity(TRUE);

    if (fire_mode == 1 && fire_time > 0.001f)
    {
        Fvector transference;
        transference.set(tx, ty, tz);
        transference.sub(psh->Position());
        TransferenceToThrowVel(transference, fire_time, psh->EffectiveGravity());
        shell->set_LinearVel(transference);
    }
}

// ── Per-frame interpolation ───────────────────────────────────────────────

static constexpr float TELE_LERP_SPEED = 12.f;

void xrr_tele_peer_set_target(u16 local_id, const Fvector& pos, const Fquaternion& rot)
{
    auto it = s_peer_grabs.find(local_id);
    if (it == s_peer_grabs.end()) return;
    it->second.target_pos = pos;
    it->second.target_rot = rot;
    it->second.has_target = true;
}

void xrr_tele_peer_frame_update(float dt)
{
    if (s_peer_grabs.empty()) return;
    if (dt < 0.0001f) return;

    for (auto& kv : s_peer_grabs)
    {
        if (!kv.second.has_target) continue;

        CPhysicsShellHolder* psh = resolve_psh(kv.first);
        if (!psh) continue;

        CPhysicsShell* shell = psh->PPhysicsShell();

        // Wake up the body — ODE auto-disables resting bodies and they ignore
        // velocity changes while sleeping.
        shell->Enable();
        shell->set_ApplyByGravity(FALSE);

        // Steer toward target via velocity — physics moves the body naturally
        // and respects collisions (no teleporting into geometry).
        Fvector error;
        error.sub(kv.second.target_pos, psh->Position());
        Fvector vel;
        vel.set(error).mul(TELE_LERP_SPEED);
        shell->set_LinearVel(vel);
        shell->set_AngularVel(Fvector().set(0.f, 0.f, 0.f));
    }
}

// ── Lifecycle ─────────────────────────────────────────────────────────────

void xrr_tele_reset()
{
    xrr_tele_cleanup_peer_effects();
    s_host_grabs.clear();
    s_tele_release_tick.clear();
}

void xrr_tele_cleanup_peer_effects()
{
    for (const auto& kv : s_peer_grabs)
    {
        peer_stop_effects(kv.first, kv.second);

        CPhysicsShellHolder* psh = resolve_psh(kv.first);
        if (psh && psh->PPhysicsShell())
            psh->PPhysicsShell()->set_ApplyByGravity(TRUE);
    }
    s_peer_grabs.clear();
    s_tele_release_tick.clear();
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
