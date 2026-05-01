#include "stdafx.h"
#include "pch_script.h"
#include "../net/xrr_net_manager.h"
#include "../core/xrr_buf.h"
#include "../core/xrr_engine_bridge.h"
#include "Level.h"
#include "ai/stalker/ai_stalker.h"

// ── Grenade throw send ────────────────────────────────────────────────────────
// NPC path: host → all peers (mirror grenade attached to mirror stalker).
// Player path: peer → host → all peers; host fires immediately on its own
// throw without a round-trip.

void XrrNetManager::send_grenade_throw(u32 thrower_id, pcstr section, Fvector origin, Fvector vel)
{
    XrrWriter w;
    w.w_u32(thrower_id);
    w.w_str(section);
    w.w_f32(origin.x); w.w_f32(origin.y); w.w_f32(origin.z);
    w.w_f32(vel.x);    w.w_f32(vel.y);    w.w_f32(vel.z);
    send_rpc_all(XrrMsgType::GRENADE_THROW, w.buf);
}

void XrrNetManager::send_player_grenade_throw(pcstr section, Fvector origin, Fvector vel)
{
    XrrWriter w;
    w.w_u64(get_my_snetid());
    w.w_str(section);
    w.w_f32(origin.x); w.w_f32(origin.y); w.w_f32(origin.z);
    w.w_f32(vel.x);    w.w_f32(vel.y);    w.w_f32(vel.z);
    if (is_host())
        send_rpc_all(XrrMsgType::PLAYER_GRENADE_THROW, w.buf);
    else
        send_to_host_reliable(XrrMsgType::PLAYER_GRENADE_THROW, w.buf);
}

// Engine-bridge free function — called from CMissile::Throw.
void xrr_send_player_grenade_throw(pcstr section,
                                   float ox, float oy, float oz,
                                   float vx, float vy, float vz)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_session_active()) return;
    if (!section || !section[0]) return;
    mgr->send_player_grenade_throw(section,
                                   Fvector{ox, oy, oz},
                                   Fvector{vx, vy, vz});
}

// Engine-bridge free function — called from Missile.cpp via xrr_engine_bridge.h
void xrr_send_grenade_throw(u32 thrower_id, pcstr section)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr) return;
    if (mgr->mirrors().is_mirror(u16(thrower_id))) return;  // skip mirrors
    CObject* obj = Level().Objects.net_Find(thrower_id);
    CAI_Stalker* st = smart_cast<CAI_Stalker*>(obj);
    if (!st) return;
    // Send computed origin + velocity — already valid from host AI throw decision.
    // Peer uses these directly; no need to recompute throw params on the mirror stalker.
    mgr->send_grenade_throw(thrower_id, section, st->computed_throw_position(), st->throw_velocity());
}
