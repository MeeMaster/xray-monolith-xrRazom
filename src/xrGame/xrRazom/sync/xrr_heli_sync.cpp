#include "stdafx.h"
#include "pch_script.h"
#include "xrr_heli_sync.h"
#include "xrr_mirror_map.h"
#include "../net/xrr_net_manager.h"
#include "../net/xrr_net_rpc.h"
#include "../core/xrr_buf.h"
#include "../core/xrr_engine_bridge.h"
#include "Level.h"
#include "GameObject.h"
#include "Hit.h"
#include "helicopter.h"
#include "ai_space.h"
#include "alife_simulator.h"
#include "alife_object_registry.h"
#include "xrServer_Objects_ALife.h"   // CSE_ALifeHelicopter (startup_animation / engine_sound)
#include <cstring>

// ── Tuning ──────────────────────────────────────────────────────────────────

static constexpr u32 EMIT_PERIOD_MS  = 55;   // ~18 Hz host broadcast
static constexpr u32 INTERP_DELAY_MS = 100;  // peer renders this far behind real-time

// HELI_LIFECYCLE event codes (wire == xrr_heli_consume_lifecycle return; 0 = none).
static constexpr u8  HELI_EVT_DEATH   = 1;
static constexpr u8  HELI_EVT_EXPLODE = 2;

// ── Module state ────────────────────────────────────────────────────────────

// id → is_mirror, keyed by PEER-LOCAL id (the id the engine sees in net_Spawn /
// UpdateCL).  On a peer session every heli is a host-authoritative mirror.
static xr_hash_map<u16, bool> s_helis;

// Snapshot + pending-lifecycle maps are keyed by HOST (wire) id — that's what the
// host puts in HELI_STATE / HELI_LIFECYCLE.  For a runtime/warfare heli the peer's
// minted local id differs from the host id, so the two engine-facing getters
// translate local→host via the shared mirror map (identity fallback for static
// all.spawn helis where the ids already agree).
static u16 host_id_for_local(u16 local_id)
{
    const u32 h = xrr_local_to_host_item_id(local_id);
    return (h != 0) ? static_cast<u16>(h) : local_id;
}

// Peer-side snapshot buffer for kinematic interpolation: last two host poses per
// heli, lerp/slerp at (now - INTERP_DELAY_MS).  Mirrors XrrPhysBroadcast's
// kinematic-interp pattern but writes straight to the heli's XFORM (no shell).
struct HeliSnap
{
    u32         prev_ms;
    Fvector     prev_pos;
    Fquaternion prev_quat;
    u32         curr_ms;
    Fvector     curr_pos;
    Fquaternion curr_quat;
    bool        has_prev;
    // Latest combat state (not interpolated — the mirror reads the most recent).
    bool        curr_has_enemy;
    Fvector     curr_enemy_pos;
};
static xr_hash_map<u16, HeliSnap> s_snaps;

// id → pending host-authoritative lifecycle event (consumed by the engine mirror
// branch).
static xr_hash_map<u16, u8> s_pending;

static u32 s_emit_accum = 0;

// ── Pre-ship diagnostics ─────────────────────────────────────────────────────
// Verbose, greppable logging on the [xrRazom][heli] prefix.  Edge-triggered or
// throttled to avoid flooding the 18 Hz stream / full-auto hit path.  TRIM
// BEFORE SHIP: drop XRR_HELI_LOG to 0 (or delete the call sites) once the
// feature is verified in-game.
#define XRR_HELI_LOG 1
#if XRR_HELI_LOG
#  define HELI_MSG(...) Msg(__VA_ARGS__)
#else
#  define HELI_MSG(...) ((void)0)
#endif

static bool s_logged_stream  = false;  // host: stream-start edge (reset per session/level)
static u32  s_last_stream_hb = 0;      // host: 5 s heartbeat throttle
static u32  s_last_hit_send  = 0;      // peer: hit-forward throttle
static u32  s_last_hit_recv  = 0;      // host: hit-apply throttle

// ── Bridge: registry (called from CHelicopter::net_Spawn / net_Destroy) ─────

// Build a HELI_SPAWN payload for host id `hid` from the live SE + object.  Returns
// false if the heli SE/object can't be resolved.  Host-only.
static bool build_heli_spawn(XrrWriter& w, u16 hid)
{
    const CALifeSimulator* alife = ai().get_alife();
    if (!alife) return false;
    CSE_Abstract* se = alife->objects().object(hid, true);
    CSE_ALifeHelicopter* heli_se = smart_cast<CSE_ALifeHelicopter*>(se);
    if (!heli_se) return false;

    CSE_ALifeDynamicObjectVisual* dyn = smart_cast<CSE_ALifeDynamicObjectVisual*>(se);
    const u32 lvid = dyn ? dyn->m_tNodeID  : 0;
    const u16 gvid = dyn ? dyn->m_tGraphID : 0;

    pcstr section = se->s_name.c_str();
    CSE_Visual* vis = smart_cast<CSE_Visual*>(se);
    pcstr visual = vis ? vis->get_visual() : "";

    // Pose from the live object (authoritative XFORM); fall back to o_Position.
    Fvector pos = se->o_Position;
    Fquaternion quat; quat.x = 0.f; quat.y = 0.f; quat.z = 0.f; quat.w = 1.f;
    if (g_pGameLevel)
    {
        if (CObject* obj = Level().Objects.net_Find(hid))
        {
            pos = obj->Position();
            quat.set(obj->XFORM());
        }
    }

    w.w_u16(hid);
    w.w_str(section);
    w.w_str(visual ? visual : "");
    w.w_str(heli_se->startup_animation.c_str());
    w.w_str(heli_se->engine_sound.c_str());
    w.w_f32(pos.x); w.w_f32(pos.y); w.w_f32(pos.z);
    w.w_f32(quat.x); w.w_f32(quat.y); w.w_f32(quat.z); w.w_f32(quat.w);
    w.w_u32(lvid);
    w.w_u16(gvid);
    return true;
}

void xrr_on_heli_spawn(CHelicopter* heli)
{
    if (!heli) return;
    const u16 id = static_cast<u16>(heli->ID());
    XrrNetManager* mgr = XrrNetManager::get();
    const bool is_mirror = mgr && mgr->is_session_active() && !mgr->is_host();
    s_helis[id] = is_mirror;
    HELI_MSG("[xrRazom][heli] register id=%u mirror=%d (session=%d host=%d)",
             static_cast<u32>(id), is_mirror ? 1 : 0,
             (mgr && mgr->is_session_active()) ? 1 : 0, (mgr && mgr->is_host()) ? 1 : 0);

    // Host: tell connected peers to mint a mirror (no-op on the peer side if they
    // already have it).  Late joiners get this via xrr_send_join_helis.
    if (mgr && mgr->is_host() && mgr->has_active_peers())
    {
        XrrWriter w;
        if (build_heli_spawn(w, id))
        {
            mgr->send_rpc_all(XrrMsgType::HELI_SPAWN, w.buf);
            HELI_MSG("[xrRazom][heli] host broadcast SPAWN id=%u", static_cast<u32>(id));
        }
    }
}

void xrr_on_heli_destroy(u16 id)
{
    const bool had = s_helis.count(id) != 0;

    // Broadcast removal to peers before we forget the mapping (host only).
    XrrNetManager* mgr = XrrNetManager::get();
    if (had && mgr && mgr->is_host() && mgr->has_active_peers())
    {
        XrrWriter w;
        w.w_u16(id);   // on host, local id == wire/host id
        mgr->send_rpc_all(XrrMsgType::HELI_REMOVE, w.buf);
        HELI_MSG("[xrRazom][heli] host broadcast REMOVE id=%u", id);
    }

    const u16 host = host_id_for_local(id);
    s_helis.erase(id);
    s_snaps.erase(host);
    s_pending.erase(host);
    if (had) HELI_MSG("[xrRazom][heli] unregister local=%u host=%u", id, host);
}

bool xrr_is_mirror_heli(u16 id)
{
    auto it = s_helis.find(id);
    return it != s_helis.end() && it->second;
}

// ── Bridge: peer mirror pose fetch (called from CHelicopter::UpdateCL) ──────

bool xrr_heli_get_mirror_state(u16 id, Fmatrix& out_xform,
                               bool& out_has_enemy, Fvector& out_enemy_pos)
{
    auto it = s_snaps.find(host_id_for_local(id));
    if (it == s_snaps.end()) return false;
    HeliSnap& s = it->second;

    // Combat state is the latest (not interpolated).
    out_has_enemy = s.curr_has_enemy;
    out_enemy_pos = s.curr_enemy_pos;

    // Only one snapshot so far → snap to it (converges to host pose immediately
    // instead of freezing at the spawn pose).
    if (!s.has_prev)
    {
        out_xform.mk_xform(s.curr_quat, s.curr_pos);
        return true;
    }

    const u32 now_ms = Device.dwTimeGlobal;
    const u32 render_ms = (now_ms > INTERP_DELAY_MS) ? (now_ms - INTERP_DELAY_MS) : 0;

    float t;
    if (s.curr_ms <= s.prev_ms)        t = 1.f;
    else if (render_ms <= s.prev_ms)   t = 0.f;
    else if (render_ms >= s.curr_ms)   t = 1.f;   // extrapolation cap — hold at latest
    else t = float(render_ms - s.prev_ms) / float(s.curr_ms - s.prev_ms);

    Fvector pos;
    pos.lerp(s.prev_pos, s.curr_pos, t);
    Fquaternion quat;
    quat.slerp(s.prev_quat, s.curr_quat, t);

    out_xform.mk_xform(quat, pos);
    return true;
}

// ── Bridge: peer mirror lifecycle consume (called from CHelicopter::UpdateCL) ──

u8 xrr_heli_consume_lifecycle(u16 id)
{
    auto it = s_pending.find(host_id_for_local(id));
    if (it == s_pending.end()) return 0;
    const u8 evt = it->second;
    s_pending.erase(it);
    return evt;
}

// ── Bridge: peer → host hit forward (called from CHelicopter::Hit) ──────────

void xrr_send_peer_heli_hit(u16 id, const SHit& hit)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || mgr->is_host() || !mgr->is_session_active()) return;

    if (!g_pGameLevel) return;
    CObject* local_actor = Level().CurrentEntity();
    if (!local_actor || hit.who != local_actor) return;  // only the local actor's hits

    XrrWriter w;
    w.w_u64(mgr->get_my_snetid());
    w.w_u16(xrr_wire_id_from_local(id));          // local → host wire id (identity for static)
    w.w_f32(hit.power);
    w.w_f32(hit.dir.x); w.w_f32(hit.dir.y); w.w_f32(hit.dir.z);
    w.w_u16(hit.boneID);
    w.w_u8(static_cast<u8>(hit.hit_type));
    w.w_f32(hit.impulse);

    mgr->send_to_host_reliable(XrrMsgType::PEER_HELI_HIT, w.buf);

    const u32 now = Device.dwTimeGlobal;
    if (now - s_last_hit_send >= 500)  // throttle: full-auto fire hits this ~10/s
    {
        s_last_hit_send = now;
        HELI_MSG("[xrRazom][heli] peer->host HIT id=%u power=%.2f bone=%u (throttled 0.5s)",
                 id, hit.power, hit.boneID);
    }
}

// ── Bridge: host lifecycle broadcast (called from CHelicopter::Die/Explode) ──

void xrr_on_heli_death(CHelicopter* heli, const Fvector& lin_vel, const Fvector& ang_vel)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !heli || !mgr->is_host() || !mgr->has_active_peers()) return;

    XrrWriter w;
    w.w_u16(static_cast<u16>(heli->ID()));
    w.w_u8(HELI_EVT_DEATH);
    w.w_f32(lin_vel.x); w.w_f32(lin_vel.y); w.w_f32(lin_vel.z);
    w.w_f32(ang_vel.x); w.w_f32(ang_vel.y); w.w_f32(ang_vel.z);
    mgr->send_rpc_all(XrrMsgType::HELI_LIFECYCLE, w.buf);
    HELI_MSG("[xrRazom][heli] host broadcast DEATH id=%u lin=(%.1f,%.1f,%.1f)",
             static_cast<u32>(heli->ID()), lin_vel.x, lin_vel.y, lin_vel.z);
}

void xrr_on_heli_explode(CHelicopter* heli)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !heli || !mgr->is_host() || !mgr->has_active_peers()) return;

    XrrWriter w;
    w.w_u16(static_cast<u16>(heli->ID()));
    w.w_u8(HELI_EVT_EXPLODE);
    mgr->send_rpc_all(XrrMsgType::HELI_LIFECYCLE, w.buf);
    HELI_MSG("[xrRazom][heli] host broadcast EXPLODE id=%u", static_cast<u32>(heli->ID()));
}

// ── Host per-tick broadcast ─────────────────────────────────────────────────

void xrr_heli_host_tick(u32 dt_ms, XrrNetManager* mgr)
{
    if (!mgr || !mgr->is_host() || !mgr->has_active_peers()) return;

    s_emit_accum += dt_ms;
    if (s_emit_accum < EMIT_PERIOD_MS) return;
    s_emit_accum -= EMIT_PERIOD_MS;

    if (!g_pGameLevel || s_helis.empty()) return;

    XrrWriter w;
    u16 count = 0;
    const size_t count_off = w.buf.size();
    w.w_u16(0);  // placeholder

    for (auto& kv : s_helis)
    {
        if (kv.second) continue;  // mirror — host owns none, defensive
        CObject* obj = Level().Objects.net_Find(kv.first);
        CHelicopter* h = smart_cast<CHelicopter*>(obj);
        if (!h) continue;

        const Fmatrix& xf = h->XFORM();
        Fquaternion q;
        q.set(xf);
        const bool dead      = (h->state() == CHelicopter::eDead);
        const bool has_enemy = !dead && h->isOnAttack();
        const u8   flags      = (dead ? 0x1u : 0u) | (has_enemy ? 0x2u : 0u);

        w.w_u16(kv.first);
        w.w_f32(xf.c.x); w.w_f32(xf.c.y); w.w_f32(xf.c.z);
        w.w_f32(q.x); w.w_f32(q.y); w.w_f32(q.z); w.w_f32(q.w);
        w.w_u8(flags);
        if (has_enemy)
        {
            const Fvector& ep = h->GetEnemyPos();
            w.w_f32(ep.x); w.w_f32(ep.y); w.w_f32(ep.z);
        }
        ++count;
    }

    if (count == 0) return;
    memcpy(w.buf.data() + count_off, &count, 2);
    mgr->send_rpc_all_unreliable(XrrMsgType::HELI_STATE, w.buf);

    if (!s_logged_stream)
    {
        s_logged_stream = true;
        HELI_MSG("[xrRazom][heli] host streaming %u heli(s) -> peers", count);
    }
    const u32 now = Device.dwTimeGlobal;
    if (now - s_last_stream_hb >= 5000)  // 5 s heartbeat: confirm active streaming
    {
        s_last_stream_hb = now;
        if (CObject* lead = Level().Objects.net_Find(s_helis.begin()->first))
            HELI_MSG("[xrRazom][heli] host stream hb: %u heli(s), lead id=%u pos=(%.1f,%.1f,%.1f)",
                     count, static_cast<u32>(lead->ID()),
                     lead->Position().x, lead->Position().y, lead->Position().z);
    }
}

// ── Peer handlers ───────────────────────────────────────────────────────────

void xrr_handle_heli_state(XrrReader& rd)
{
    const u16 count = rd.r_u16();
    if (!rd.good()) return;

    const u32 now = Device.dwTimeGlobal;
    for (u16 i = 0; i < count && rd.good(); ++i)
    {
        const u16 id = rd.r_u16();
        Fvector pos;
        pos.x = rd.r_f32(); pos.y = rd.r_f32(); pos.z = rd.r_f32();
        Fquaternion quat;
        quat.x = rd.r_f32(); quat.y = rd.r_f32(); quat.z = rd.r_f32(); quat.w = rd.r_f32();
        const u8 flags = rd.r_u8();  // bit0 = dead (informational), bit1 = has_enemy
        const bool has_enemy = (flags & 0x2) != 0;
        Fvector epos; epos.set(0.f, 0.f, 0.f);
        if (has_enemy)
        {
            epos.x = rd.r_f32(); epos.y = rd.r_f32(); epos.z = rd.r_f32();
        }
        if (!rd.good()) break;

        HeliSnap& s = s_snaps[id];
        const bool first_state    = (s.curr_ms == 0 && s.prev_ms == 0);
        const bool was_has_prev   = s.has_prev;
        const bool was_has_enemy  = s.curr_has_enemy;
        s.prev_ms   = s.curr_ms;
        s.prev_pos  = s.curr_pos;
        s.prev_quat = s.curr_quat;
        s.curr_ms   = now;
        s.curr_pos  = pos;
        s.curr_quat = quat;
        s.curr_has_enemy = has_enemy;
        s.curr_enemy_pos = epos;
        if (!s.has_prev && s.prev_ms != 0)
            s.has_prev = true;

        if (first_state)
            HELI_MSG("[xrRazom][heli] peer first HELI_STATE id=%u pos=(%.1f,%.1f,%.1f) dead=%d enemy=%d",
                     id, pos.x, pos.y, pos.z, (flags & 1) ? 1 : 0, has_enemy ? 1 : 0);
        else if (!was_has_prev && s.has_prev)
            HELI_MSG("[xrRazom][heli] peer interp ready id=%u (2nd snapshot landed)", id);

        if (has_enemy != was_has_enemy)
            HELI_MSG("[xrRazom][heli] peer combat edge id=%u has_enemy=%d enemy=(%.1f,%.1f,%.1f)",
                     id, has_enemy ? 1 : 0, epos.x, epos.y, epos.z);
    }
}

void xrr_handle_heli_lifecycle(XrrReader& rd)
{
    const u16 id  = rd.r_u16();
    const u8  evt = rd.r_u8();
    if (evt == HELI_EVT_DEATH)
    {
        // Ragdoll velocity seed — informational; peer keeps using the streamed
        // transform (host streams its ragdoll pose).  Read to keep the cursor
        // aligned; discard.
        for (int k = 0; k < 6; ++k) rd.r_f32();
    }
    if (!rd.good()) return;
    s_pending[id] = evt;
    HELI_MSG("[xrRazom][heli] peer recv HELI_LIFECYCLE id=%u evt=%u (%s)", id, evt,
             evt == HELI_EVT_DEATH ? "DEATH" : evt == HELI_EVT_EXPLODE ? "EXPLODE" : "?");
}

void xrr_handle_peer_heli_hit(XrrReader& rd)
{
    if (!g_pGameLevel) return;

    const u64 sender_netid = rd.r_u64();
    const u16 target_id    = rd.r_u16();
    const float power      = rd.r_f32();
    Fvector dir;
    dir.x = rd.r_f32(); dir.y = rd.r_f32(); dir.z = rd.r_f32();
    const u16 bone_id      = rd.r_u16();
    const u8  hit_type_raw = rd.r_u8();
    const float impulse    = rd.r_f32();
    if (!rd.good()) return;

    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr) return;

    const u32 attacker_host_id = mgr->player_dummy_host_id(sender_netid);
    if (attacker_host_id == 0)
    {
        Msg("![xrRazom] PEER_HELI_HIT: no proxy for peer %llu", sender_netid);
        return;
    }

    CHelicopter* target = smart_cast<CHelicopter*>(Level().Objects.net_Find(target_id));
    if (!target) return;

    CObject* attacker = Level().Objects.net_Find(static_cast<u16>(attacker_host_id));
    if (!attacker) attacker = Level().CurrentEntity();
    if (!attacker) return;

    Fvector bone_pos; bone_pos.set(0.f, 0.f, 0.f);
    SHit hit(power, dir, attacker, bone_id, bone_pos,
             impulse, static_cast<ALife::EHitType>(hit_type_raw),
             0.f, false);
    target->Hit(&hit);

    const u32 now = Device.dwTimeGlobal;
    if (now - s_last_hit_recv >= 500)  // throttle: full-auto fire hits this ~10/s
    {
        s_last_hit_recv = now;
        HELI_MSG("[xrRazom][heli] host applied PEER_HELI_HIT id=%u from %llu power=%.2f -> health=%.1f (throttled 0.5s)",
                 target_id, sender_netid, power, target->GetHeliHealth());
    }
}

// ── Peer mint / release (host-only helis) ───────────────────────────────────

void xrr_handle_heli_spawn(XrrReader& rd)
{
    const u16 host_id = rd.r_u16();
    XrrStrView section_v = rd.r_str();
    XrrStrView visual_v  = rd.r_str();
    XrrStrView anim_v    = rd.r_str();
    XrrStrView snd_v     = rd.r_str();
    Fvector pos; pos.x = rd.r_f32(); pos.y = rd.r_f32(); pos.z = rd.r_f32();
    Fquaternion quat;
    quat.x = rd.r_f32(); quat.y = rd.r_f32(); quat.z = rd.r_f32(); quat.w = rd.r_f32();
    const u32 lvid = rd.r_u32();
    const u16 gvid = rd.r_u16();
    if (!rd.good() || !g_pGameLevel) return;

    // Already present? Static all.spawn heli is identity-resident; a previously
    // minted mirror is in the map.  Either way, nothing to do.
    if (xrr_mirror_map_has_host(host_id)) return;
    if (Level().Objects.net_Find(host_id)) return;

    auto copy_sv = [](const XrrStrView& sv, char* buf, size_t cap) {
        const size_t n = sv.len < cap - 1 ? sv.len : cap - 1;
        std::memcpy(buf, sv.ptr, n); buf[n] = '\0';
    };
    char section[128], visual[256], anim[128], snd[128];
    copy_sv(section_v, section, sizeof(section));
    copy_sv(visual_v,  visual,  sizeof(visual));
    copy_sv(anim_v,    anim,    sizeof(anim));
    copy_sv(snd_v,     snd,     sizeof(snd));

    CALifeSimulator* alife = const_cast<CALifeSimulator*>(ai().get_alife());
    if (!alife) return;

    CSE_Abstract* se = alife->spawn_item(section, pos, lvid, gvid, u16(-1));
    if (!se) { Msg("![xrRazom][heli] mint failed: spawn_item(%s) returned null", section); return; }

    if (CSE_Visual* v = smart_cast<CSE_Visual*>(se))
        if (visual[0]) v->set_visual(visual);

    // Set the runtime fields a bare section spawn leaves empty — the exact reason
    // the world-objects auth gate skips helis.  Sourced from the host's SE so the
    // mirror's net_Spawn (PlayCycle(startup_animation), engine sound) matches host.
    if (CSE_ALifeHelicopter* h = smart_cast<CSE_ALifeHelicopter*>(se))
    {
        h->startup_animation = anim;
        h->engine_sound      = snd;
    }

    xrr_mirror_map_record(host_id, se->ID);

    // Seed an initial snapshot (host-keyed) so the mirror renders at the right
    // pose on its first UpdateCL, before the HELI_STATE stream catches up.
    HeliSnap& s = s_snaps[host_id];
    s.curr_ms = Device.dwTimeGlobal;
    s.curr_pos = pos; s.curr_quat = quat;
    s.curr_has_enemy = false;
    s.curr_enemy_pos.set(0.f, 0.f, 0.f);
    s.has_prev = false;

    CSE_ALifeDynamicObject* dyn = smart_cast<CSE_ALifeDynamicObject*>(se);
    if (dyn && !dyn->m_bOnline)
        alife->add_online(dyn, true);

    HELI_MSG("[xrRazom][heli] peer mint host=%u -> local=%u section=%s anim='%s' snd='%s' pos=(%.1f,%.1f,%.1f)",
             host_id, static_cast<u32>(se->ID), section, anim, snd, pos.x, pos.y, pos.z);
}

void xrr_handle_heli_remove(XrrReader& rd)
{
    const u16 host_id = rd.r_u16();
    if (!rd.good() || !g_pGameLevel) return;

    u16 local = xrr_host_to_local_item_id(host_id);
    if (local == u16(-1)) local = host_id;  // identity (static all.spawn heli)

    const CALifeSimulator* alife = ai().get_alife();
    if (alife)
    {
        if (CSE_Abstract* se = alife->objects().object(local, true))
        {
            CSE_ALifeObject* ao = smart_cast<CSE_ALifeObject*>(se);
            if (ao && ao->m_bOnline)
            {
                NET_Packet P;
                P.w_begin(M_EVENT);
                P.w_u32(Level().timeServer());
                P.w_u16(GE_DESTROY);
                P.w_u16(local);
                Level().Send(P, net_flags(TRUE, TRUE));
            }
            else
            {
                const_cast<CALifeSimulator*>(alife)->release(se, true);
            }
        }
    }

    // Drop host-keyed state here (the GE_DESTROY-driven net_Destroy fires later,
    // after the map is erased, so xrr_on_heli_destroy can no longer translate
    // local→host to find these entries).  s_helis[local] is cleaned by that
    // net_Destroy.
    s_snaps.erase(host_id);
    s_pending.erase(host_id);
    xrr_mirror_map_erase_host(host_id);
    HELI_MSG("[xrRazom][heli] peer release host=%u local=%u", host_id, local);
}

// ── Join-bulk (host → joining peer) ──────────────────────────────────────────

void xrr_send_join_helis(HSteamNetConnection conn, u64 netid)
{
    u32 sent = 0;
    for (auto& kv : s_helis)
    {
        if (kv.second) continue;  // mirror entry — host owns none
        XrrWriter w;
        if (build_heli_spawn(w, kv.first))
        {
            XrrRpcDispatcher::send_reliable(conn, XrrMsgType::HELI_SPAWN, w.buf);
            ++sent;
        }
    }
    if (sent) HELI_MSG("[xrRazom][heli] join: sent %u HELI_SPAWN -> peer %llu", sent, netid);
}

// ── Teardown ────────────────────────────────────────────────────────────────

void xrr_heli_sync_reset()
{
    s_helis.clear();
    s_snaps.clear();
    s_pending.clear();
    s_emit_accum = 0;
    s_logged_stream  = false;
    s_last_stream_hb = 0;
    s_last_hit_send  = 0;
    s_last_hit_recv  = 0;
}
