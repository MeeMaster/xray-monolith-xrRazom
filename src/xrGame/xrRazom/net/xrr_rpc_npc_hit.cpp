#include "stdafx.h"
#include "pch_script.h"
#include "xrr_net_manager.h"
#include "xrr_net_rpc.h"
#include "../core/xrr_buf.h"
#include "../core/xrr_engine_bridge.h"   // xrr_friendly_fire — PvP gate on PEER_ACTOR_HIT receive
#include "Level.h"
#include "entity_alive.h"
#include "Hit.h"
#include "relation_registry.h"

// ── PEER_NPC_HIT host-side handler ───────────────────────────────────────────
// Called from xrr_dispatch_alife_msg when the host receives a PEER_NPC_HIT from
// a peer. Resolves the peer's proxy as the attacker, builds SHit, and calls
// target->Hit() on the host's authoritative NPC so damage, wound state, and the
// faction goodwill cascade (RELATION_REGISTRY::ATTACK) run on the host.
//
// Wire layout (peer → host, reliable):
//   u64  sender_netid   — peer's own Steam netid (resolves to proxy host_id)
//   u16  target_host_id — host's authoritative object id for the NPC
//   f32  power          — hit damage (post eHitTypeWound_2 fix, pre bone-scale)
//   f32  dir.x/y/z      — world-space hit direction
//   u16  bone_id        — hit bone (BI_NONE = 0xFFFF if unknown)
//   u8   hit_type       — ALife::EHitType ordinal
//   f32  impulse        — physics impulse for ragdoll

void xrr_handle_peer_npc_hit(XrrReader& rd)
{
    if (!g_pGameLevel) return;

    const u64 sender_netid   = rd.r_u64();
    const u16 target_host_id = rd.r_u16();
    const float power        = rd.r_f32();
    Fvector dir;
    dir.x = rd.r_f32(); dir.y = rd.r_f32(); dir.z = rd.r_f32();
    const u16 bone_id        = rd.r_u16();
    const u8  hit_type_raw   = rd.r_u8();
    const float impulse      = rd.r_f32();

    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr) return;

    // Resolve attacker: peer's host-side proxy stalker.
    const u32 attacker_host_id = mgr->player_dummy_host_id(sender_netid);
    if (attacker_host_id == 0)
    {
        Msg("![xrRazom] PEER_NPC_HIT: no proxy for peer %llu (pre-CLIENT_READY?)", sender_netid);
        return;
    }

    // Resolve target NPC.
    CObject* target_raw = Level().Objects.net_Find(target_host_id);
    CEntityAlive* target = smart_cast<CEntityAlive*>(target_raw);
    if (!target || !target->g_Alive()) return;

    // Resolve attacker game object.
    CObject* attacker = Level().Objects.net_Find(static_cast<u16>(attacker_host_id));
    if (!attacker) return;

    // Build SHit. p_in_bone_space is not synced — zero is safe: it is used for
    // wound-placement rendering on the hit entity, not for damage calculation.
    Fvector bone_pos; bone_pos.set(0.f, 0.f, 0.f);
    SHit hit(power, dir, attacker, bone_id, bone_pos,
             impulse, static_cast<ALife::EHitType>(hit_type_raw),
             /*armor_piercing=*/0.f, /*aim_bullet=*/false);

    target->Hit(&hit);

    // Force immediate combat: bypass Anomaly's IsActor(who) check in npc_on_hit_callback.
    // -10000 personal goodwill overrides any positive community_to_community base.
    RELATION_REGISTRY().ForceSetGoodwill(target->ID(), static_cast<u16>(attacker_host_id), -10000);
}

// ── NPC_HIT_PEER peer-side handler ───────────────────────────────────────────
// Called on the peer when the host relays a hit on the peer's player-dummy proxy.
// Applies the hit to the local actor so the peer takes actual damage from NPCs.
//
// Wire layout (host → peer, reliable):
//   u32  attacker_host_id   — host's NPC object id (peer resolves to mirror client_id)
//   f32  power              — raw hit power (from original SHit, before invulnerability zeroing)
//   f32  dir.x/y/z          — world-space hit direction
//   u16  bone_id            — hit bone (BI_NONE = 0xFFFF if unknown)
//   u8   hit_type           — ALife::EHitType ordinal
//   f32  impulse            — physics impulse

// ── PEER_ACTOR_HIT host-side handler (PvP) ────────────────────────────────────
// Receives the peer's actor → host's player_dummy hit (relayed from the peer's
// machine). Applies authoritative damage to the host's local actor. No goodwill
// cascade between players (per design — PvP is intentional friendly fire).
//
// Wire layout (peer → host, reliable):
//   u64  sender_netid   — peer's Steam netid (informational; host already trusts the relay)
//   f32  power
//   f32  dir.x/y/z
//   u16  bone_id
//   u8   hit_type
//   f32  impulse

void xrr_handle_peer_actor_hit(XrrReader& rd)
{
    if (!g_pGameLevel) return;

    /* sender_netid */ (void)rd.r_u64();
    const float power      = rd.r_f32();
    Fvector dir;
    dir.x = rd.r_f32(); dir.y = rd.r_f32(); dir.z = rd.r_f32();
    const u16 bone_id      = rd.r_u16();
    const u8  hit_type_raw = rd.r_u8();
    const float impulse    = rd.r_f32();

    // FF gate also on the receive side: paranoid double-check in case the
    // toggle flipped between send and arrival.
    if (!xrr_friendly_fire()) return;

    CObject* actor = Level().CurrentEntity();
    CEntityAlive* ea = smart_cast<CEntityAlive*>(actor);
    if (!ea || !ea->g_Alive()) return;

    // Self-attack semantics: pass the local actor as attacker. Skips faction
    // goodwill cascade (Hit short-circuits goodwill when whoID == ID()).
    Fvector bone_pos; bone_pos.set(0.f, 0.f, 0.f);
    SHit hit(power, dir, ea, bone_id, bone_pos,
             impulse, static_cast<ALife::EHitType>(hit_type_raw),
             /*armor_piercing=*/0.f, /*aim_bullet=*/false);
    ea->Hit(&hit);
}

void xrr_handle_npc_hit_peer(lua_State* /*L*/, XrrReader& rd)
{
    const u32   attacker_host_id = rd.r_u32();
    const float power            = rd.r_f32();
    Fvector dir;
    dir.x = rd.r_f32(); dir.y = rd.r_f32(); dir.z = rd.r_f32();
    const u16   bone_id          = rd.r_u16();
    const u8    hit_type_raw     = rd.r_u8();
    const float impulse          = rd.r_f32();

    if (!g_pGameLevel) return;

    CObject* actor = Level().CurrentEntity();
    CEntityAlive* ea = smart_cast<CEntityAlive*>(actor);
    if (!ea || !ea->g_Alive()) return;

    // Resolve mirror NPC as attacker so RELATION_REGISTRY cascade fires correctly.
    CObject* attacker = nullptr;
    XrrNetManager* mgr = XrrNetManager::get();
    if (mgr && attacker_host_id != 0)
    {
        u16 mirror_id = mgr->mirror_client_id(attacker_host_id);
        if (mirror_id != u16(-1))
            attacker = Level().Objects.net_Find(mirror_id);
    }
    if (!attacker) attacker = ea;  // self fallback: damage applies, no cascade

    Fvector bone_pos; bone_pos.set(0.f, 0.f, 0.f);
    SHit hit(power, dir, attacker, bone_id, bone_pos,
             impulse, static_cast<ALife::EHitType>(hit_type_raw), 0.f, false);
    ea->Hit(&hit);
}
