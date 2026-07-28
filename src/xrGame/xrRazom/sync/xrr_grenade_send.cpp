#include "stdafx.h"
#include "pch_script.h"
#include "../net/xrr_net_manager.h"
#include "../sync/xrr_physics_sync.h"
#include "../sync/xrr_mirror_map.h"
#include "../sync/xrr_grenade_link.h"
#include "../sync/xrr_sync_uid.h"   // xrr_uid_for_host_id — never-recycled thrower identity
#include "../core/xrr_buf.h"
#include "../core/xrr_engine_bridge.h"
#include "Level.h"
#include "ai/stalker/ai_stalker.h"

// ── Grenade throw send ────────────────────────────────────────────────────────
// NPC path: host → all peers (mirror grenade attached to mirror stalker).
// Player path: peer → host → all peers; host fires immediately on its own
// throw without a round-trip.
//
// Wire carries the local flying-CGrenade id so peers can register
// host_id ↔ peer_local_id in xrr_mirror_map.  Once mapped, the grenade is
// admitted to physics-sync (PHYS_STATE_BULK) and host-authoritative
// trajectories — including telekinesis lift/release — replicate via the
// standard kinematic-prop pipeline.

void XrrNetManager::send_grenade_throw(u32 thrower_id, u32 grenade_id, pcstr section,
                                       Fvector origin, Fvector vel)
{
    XrrWriter w;
    w.w_u32(xrr_uid_for_host_id(thrower_id));   // never-recycled thrower identity
    w.w_u32(grenade_id);                          // grenade entity id (item-map, unchanged)
    w.w_str(section);
    w.w_f32(origin.x); w.w_f32(origin.y); w.w_f32(origin.z);
    w.w_f32(vel.x);    w.w_f32(vel.y);    w.w_f32(vel.z);
    send_rpc_all(XrrMsgType::GRENADE_THROW, w.buf);

    // Kick PHYS_STATE_BULK immediately — without this the 1 Hz proximity scan
    // would miss the entire ~3.5 s grenade flight on the broadcast side.
    if (grenade_id != 0)
        phys_broadcast().mark_interesting(u16(grenade_id));
}

void XrrNetManager::send_player_grenade_throw(pcstr section, u32 grenade_id,
                                              Fvector origin, Fvector vel)
{
    XrrWriter w;
    w.w_u64(get_my_snetid());
    w.w_u32(grenade_id);
    w.w_str(section);
    w.w_f32(origin.x); w.w_f32(origin.y); w.w_f32(origin.z);
    w.w_f32(vel.x);    w.w_f32(vel.y);    w.w_f32(vel.z);
    if (is_host())
    {
        // Host's own actor-throw: grenade_id is already host-canonical, no
        // LINK echo or relay rewrite needed.  Peers register the mapping
        // directly from this payload.
        send_rpc_all(XrrMsgType::PLAYER_GRENADE_THROW, w.buf);
        if (grenade_id != 0)
            phys_broadcast().mark_interesting(u16(grenade_id));
    }
    else
    {
        // Peer's own throw: the grenade_id we ship is peer-local.  Host will
        // spawn its own grenade, echo PLAYER_GRENADE_LINK back, and broadcast
        // a re-stamped PLAYER_GRENADE_THROW to other peers.  Record our own
        // local entry as an identity self-link so further wire references to
        // (eventual) host_id resolve to our existing flying grenade after the
        // LINK arrives — that record is written in the LINK handler.
        send_to_host_reliable(XrrMsgType::PLAYER_GRENADE_THROW, w.buf);
    }
}

// Engine-bridge free function — called from CMissile::Throw.
void xrr_send_player_grenade_throw(pcstr section, u32 grenade_id,
                                   float ox, float oy, float oz,
                                   float vx, float vy, float vz)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_session_active()) return;
    if (!section || !section[0]) return;
    mgr->send_player_grenade_throw(section, grenade_id,
                                   Fvector{ox, oy, oz},
                                   Fvector{vx, vy, vz});
}

// Engine-bridge free function — called from CMissile::Throw via xrr_engine_bridge.h
void xrr_send_grenade_throw(u32 thrower_id, u32 grenade_id, pcstr section)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_session_active()) return;  // session gate — no solo work
    if (mgr->mirrors().is_mirror(u16(thrower_id))) return;  // skip mirrors
    CObject* obj = Level().Objects.net_Find(thrower_id);
    CAI_Stalker* st = smart_cast<CAI_Stalker*>(obj);
    if (!st) return;
    // Send computed origin + velocity — already valid from host AI throw decision.
    // Peer uses these directly; no need to recompute throw params on the mirror stalker.
    mgr->send_grenade_throw(thrower_id, grenade_id, section,
                            st->computed_throw_position(), st->throw_velocity());
}

// Engine-bridge free function — called from CMissile::net_Destroy.  Erase the
// xrr_mirror_map entry for this flying missile (if any) so a future grenade
// inheriting the same local id can't be misrouted by a stale mapping.
// Also drops phys_broadcast tracking entries so the broadcast loop stops
// trying to read the now-destroyed object's SPHNetState.
void xrr_on_missile_destroy(u16 local_id)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr) return;
    xrr_grenade_link_erase_local(local_id);
    xrr_mirror_map_erase_local(local_id);
    mgr->phys_broadcast().on_object_destroyed(local_id);
}
