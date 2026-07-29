#include "stdafx.h"
#include "pch_script.h"
#include "xrr_net_rpc.h"
#include "xrr_net_manager.h"
#include "../core/xrr_buf.h"
#include "../mirror/xrr_mirror_helpers.h"
#include "../mirror/xrr_mirror_registry.h"
#include "../player/xrr_peer_avatar.h"
#include "../player/xrr_player_sync.h"  // xrr_player_sync_send_full, xrr_player_inventory_send_now
#include "../core/xrr_lua_call.h"
#include "../sync/xrr_world_items.h"
#include "../sync/xrr_tag_sync.h"
#include "../sync/xrr_chat.h"
#include "../sync/xrr_item_snapshot.h"
#include "../sync/xrr_item_se_data.h"
#include "../sync/xrr_container_sync.h"  // xrr_spawn_item_with_snapshot, xrr_defer_item_props
#include "../sync/xrr_grenade_link.h"
#include "../sync/xrr_entity_release.h"
#include "../sync/xrr_possession.h"      // avatar-held item destroy / mutate (Wave 2 Stage 1)
#include "../sync/xrr_physics_sync.h"
#include "Missile.h"
#include "PhysicsShellHolder.h"
#include "GameObject.h"
#include "../../xrphysics/PhysicsShell.h"
#include "../../xrServerEntities/PHSynchronize.h"
#include "Actor.h"
#include "actor_defs.h"                 // mcClimb
#include "CharacterPhysicsSupport.h"
#include "PHMovementControl.h"
#include "Level.h"
#include "ai_object_location.h"
#include "Inventory.h"
#include "ai_space.h"
#include "alife_simulator.h"
#include "alife_object_registry.h"
#include "level_graph.h"
#include "xrServer_Objects_ALife_Items.h"
#include <steam/isteamnetworkingsockets.h>

// ── Player-sync RPC handlers (PLAYER_STATE, PLAYER_EQUIPPED, etc.) ───────────
// Extracted from xrr_dispatch_player_sync_msg switch cases.

// ── helpers ──────────────────────────────────────────────────────────────────

static void relay_reliable_to_others(XrrNetManager* mgr, HSteamNetConnection sender,
                                     const xr_vector<u8>& raw)
{
    mgr->relay_raw_reliable_except(sender, raw);
}

// One-way lag estimate from the GNS connection ping (round-trip / 2), clamped.
// Used to size the avatar's CrPr prediction steps.
static u32 gns_lag_ms(HSteamNetConnection sender)
{
    SteamNetConnectionRealTimeStatus_t status{};
    if (SteamNetworkingSockets()->GetConnectionRealTimeStatus(sender, &status, 0, nullptr) == k_EResultOK
        && status.m_nPing > 0)
    {
        int ping = status.m_nPing;
        if (ping > 400) ping = 400;
        return u32(ping) / 2u;
    }
    return 0;
}

// Sender netid → this process's live CObject for that player's avatar.
static CObject* resolve_dummy_object(XrrNetManager* mgr, u64 sender_netid, const char* tag)
{
    u16 client_id;
    if (mgr->is_host())
    {
        u32 host_id = mgr->player_dummy_host_id(sender_netid);
        if (host_id == 0)
        {
            Msg("![xrRazom][player-sync] %s: no dummy for peer=%llu", tag, sender_netid);
            return nullptr;
        }
        client_id = mgr->get_local_id_by_server_id(u16(host_id));
        if (client_id == u16(-1))
        {
            Msg("![xrRazom][player-sync] %s: no client_id for host=%u", tag, host_id);
            return nullptr;
        }
    }
    else
    {
        client_id = mgr->player_dummy_client_id(sender_netid);
        if (client_id == u16(-1))
        {
            Msg("![xrRazom][player-sync] %s: no mirror for peer=%llu", tag, sender_netid);
            return nullptr;
        }
    }

    return Level().Objects.net_Find(client_id);
}

// ── PLAYER_STATE ─────────────────────────────────────────────────────────────

// Common PLAYER_STATE epilogue: host relay + PeerDb capture, and the peer's
// one-shot initial full-state reply to the host.
static void finish_player_state(XrrNetManager* mgr, HSteamNetConnection sender,
                                const xr_vector<u8>& raw, u64 sender_netid,
                                u16 mask, const Fvector& pos, float body_yaw,
                                float torso_yaw, float health, float radiation)
{
    if (mgr->is_host())
    {
        mgr->relay_player_state_to_all_except(sender, raw);

        xr_string nick = mgr->get_player_manager()->peer_nickname(sender_netid);
        mgr->peer_db().capture_player_state(nick.c_str(), mask,
            pos, body_yaw, torso_yaw, health, radiation);
    }

    // Peer-side: on first PLAYER_STATE received from host, send our own
    // full state back reliably. Defer while inventory restore is pending —
    // sending now would report empty equipment and wipe the host's PeerDb.
    if (!mgr->is_host() && !mgr->m_player_sync.sent_initial_full_to_host)
    {
        if (!mgr->has_pending_restore())
        {
            mgr->m_player_sync.sent_initial_full_to_host = true;
            xrr_player_sync_send_full(mgr, /*to_netid (unused on peer)*/ 0);
        }
    }
}

static void handle_player_state(XrrReader& rd, HSteamNetConnection sender,
                                const xr_vector<u8>& raw)
{
    u64 sender_netid = rd.r_u64();
    u16 mask = rd.r_u16();

    Fvector pos{ 0, 0, 0 };
    Fvector vel{ 0, 0, 0 };
    float body_yaw = 0, torso_yaw = 0, torso_pitch = 0, torso_roll = 0;
    float health = 0, radiation = 0;
    u8 flags = 0, slot = 0, vtier = 0;
    u32 mstate = 0;
    u8 weapon_state = 0, weapon_substate = 0;
    bool have_vel = false;

    // PLAYER_PHYS slice.
    Fvector     phys_prev_pos{ 0, 0, 0 };
    Fvector     phys_lin_vel { 0, 0, 0 };
    Fquaternion phys_quat;   phys_quat.x = phys_quat.y = phys_quat.z = 0.f; phys_quat.w = 1.f;
    bool        have_phys = false;

    if (mask & AI_POS)
    {
        pos.x = rd.r_f32();
        pos.y = rd.r_f32();
        pos.z = rd.r_f32();
    }
    if (mask & AI_YAW)
        body_yaw = rd.r_f32();
    if (mask & AI_AIM)
    {
        torso_yaw = rd.r_f32();
        torso_pitch = rd.r_f32();
    }
    if (mask & AI_HEALTH)
        health = rd.r_f32();
    if (mask & AI_FLAGS)
    {
        flags  = rd.r_u8();
        slot   = rd.r_u8();
        vtier  = rd.r_u8();
        mstate = rd.r_u32();   // PLAYER_STATE-only slice extension (see AiStateMask::AI_FLAGS)
    }
    if (mask & AI_WEAPON_STATE)
    {
        weapon_state    = rd.r_u8();
        weapon_substate = rd.r_u8();
    }
    if (mask & PLAYER_RADIATION)
        radiation = rd.r_f32();
    if (mask & PLAYER_LEAN)
        torso_roll = rd.r_f32();
    // PLAYER_SHOTS retired from PLAYER_STATE — player fire is on the reliable
    // ACTOR_SHOTS channel now (handle_actor_shots). Nothing to read here.
    if (mask & PLAYER_VEL)
    {
        vel.x = rd.r_f32();
        vel.y = rd.r_f32();
        vel.z = rd.r_f32();
        have_vel = true;
    }
    if (mask & PLAYER_PHYS)
    {
        phys_prev_pos.x = rd.r_f32(); phys_prev_pos.y = rd.r_f32(); phys_prev_pos.z = rd.r_f32();
        phys_lin_vel.x  = rd.r_f32(); phys_lin_vel.y  = rd.r_f32(); phys_lin_vel.z  = rd.r_f32();
        phys_quat.x     = rd.r_f32(); phys_quat.y     = rd.r_f32();
        phys_quat.z     = rd.r_f32(); phys_quat.w     = rd.r_f32();
        have_phys = true;
    }
    (void)phys_prev_pos;  // parsed for wire-format symmetry only — never applied
    (void)vtier;          // parsed for wire-format symmetry only — not read by the avatar
    (void)radiation;      // not yet applied to the avatar — sync wire-format only

    auto* mgr = XrrNetManager::get();
    if (!mgr || !g_pGameLevel) return;

    // CXrrPeerAvatar consumes the delta through the native remote-actor
    // pipeline (NET/NET_A → interpolation → g_SetAnimation). The flags byte
    // drives safemode + zoom natively (m_bSafemode / IsZoomed — the exact
    // inputs g_SetAnimation reads).
    CXrrPeerAvatar* avatar = smart_cast<CXrrPeerAvatar*>(
        resolve_dummy_object(mgr, sender_netid, "PLAYER_STATE"));
    if (!avatar || !avatar->g_Alive()) return;

    avatar->apply_player_state(mask, pos, body_yaw, torso_yaw, torso_pitch,
                               torso_roll, health, mstate, flags, slot,
                               have_vel, vel,
                               have_phys, phys_quat, phys_lin_vel,
                               gns_lag_ms(sender));
    // Reload puppet: hold the sender's eReload + substate so multi-phase
    // reloads match the real reload's length.
    if (mask & AI_WEAPON_STATE)
        avatar->apply_weapon_state(weapon_state, weapon_substate);
    finish_player_state(mgr, sender, raw, sender_netid, mask, pos, body_yaw,
                        torso_yaw, health, radiation);
}

// ── PLAYER_EQUIPPED ──────────────────────────────────────────────────────────

static void handle_player_equipped(XrrReader& rd, HSteamNetConnection sender,
                                   const xr_vector<u8>& raw)
{
    u64        sender_netid    = rd.r_u64();
    XrrStrView visual_sv       = rd.r_str();
    XrrStrView armor_sv        = rd.r_str();
    XrrStrView weapon_sv       = rd.r_str();
    u8         active_slot     = rd.r_u8();
    u8         addon_state     = rd.r_u8();
    XrrStrView detector_sv     = rd.r_str();
    u8         fire_mode_index = rd.r_u8();
    u8         gl_mode         = rd.r_u8();
    u8         torch_on        = rd.r_u8();
    XrrStrView torch_sv        = rd.r_str();

    u32 peer_money = 0;
    if (rd.end - rd.p >= 4)
        peer_money = rd.r_u32();

    xr_string helmet;
    if (rd.good())
    {
        XrrStrView helmet_sv = rd.r_str();
        helmet.assign(helmet_sv.ptr, helmet_sv.len);
    }

    // Trailing since stage 5c (§0.2): the sender's id for the equipped item.
    // Absent → 0xFFFF → section binding, exactly as before.
    u16 weapon_item_id = u16(-1);
    if (rd.good() && rd.end - rd.p >= 2)
        weapon_item_id = rd.r_u16();

    xr_string visual  (visual_sv.ptr,    visual_sv.len);
    xr_string armor   (armor_sv.ptr,     armor_sv.len);
    xr_string weapon  (weapon_sv.ptr,    weapon_sv.len);
    xr_string detector(detector_sv.ptr,  detector_sv.len);
    xr_string torch_sec(torch_sv.ptr,    torch_sv.len);

    auto* mgr = XrrNetManager::get();
    if (!mgr || !g_pGameLevel) return;

    // Outfit section retained per netid on every side (host + fan-out
    // receivers) — feeds the party-HUD portrait (GetPeerOutfitAt).
    mgr->set_player_dummy_armor(sender_netid, armor.c_str());

    u16 client_id = mgr->player_dummy_client_id(sender_netid);
    if (client_id != u16(-1))
    {
        if (CObject* obj = Level().Objects.net_Find(client_id))
        {
            // This message supersedes any deferral queued while the avatar was
            // still offline — drop it, or the setup drain (which runs after RPC
            // dispatch in the same tick) replays the older snapshot on top.
            mgr->mirrors().clear_deferred_equipped(sender_netid);

            // Visual + active weapon/addons + fire/GL mode + detector/binoc/PDA
            // (mesh attach + PDA device pose) + mirror head torch.
            if (CXrrPeerAvatar* avatar = smart_cast<CXrrPeerAvatar*>(obj))
                avatar->apply_equipped(visual.c_str(), weapon.c_str(),
                                       active_slot, addon_state,
                                       fire_mode_index, gl_mode,
                                       detector.c_str(),
                                       torch_sec.c_str(), torch_on,
                                       weapon_item_id);
            else
                Msg("![xrRazom] PLAYER_EQUIPPED: id %u (peer %llu) resolved to non-avatar '%s' — dropped",
                    client_id, sender_netid, obj->cNameSect().c_str());
        }
        else
        {
            mgr->mirrors().defer_player_equipped(sender_netid,
                visual.c_str(), weapon.c_str(), active_slot,
                torch_sec.c_str(), torch_on, detector.c_str(),
                addon_state, fire_mode_index, gl_mode, weapon_item_id);
        }
    }
    else if (!mgr->is_host())
    {
        mgr->mirrors().defer_player_equipped(sender_netid,
            visual.c_str(), weapon.c_str(), active_slot,
            torch_sec.c_str(), torch_on, detector.c_str(),
            addon_state, fire_mode_index, gl_mode, weapon_item_id);
    }

    if (mgr->is_host())
    {
        relay_reliable_to_others(mgr, sender, raw);

        xr_string nick = mgr->get_player_manager()->peer_nickname(sender_netid);
        mgr->peer_db().capture_player_equipped(nick.c_str(),
            visual.c_str(), armor.c_str(), helmet.c_str(),
            detector.c_str(), torch_sec.c_str(), weapon.c_str(),
            active_slot, addon_state, static_cast<s8>(fire_mode_index),
            gl_mode, peer_money);
    }
}

// ── PLAYER_GRENADE_THROW ─────────────────────────────────────────────────────
//
// Wire (always): u64 sender_netid + u32 grenade_id + str section +
//                f32×3 origin + f32×3 velocity.
//
// Semantics of grenade_id depends on direction:
//   peer → host         : peer-local id (the thrower's own m_fake_missile).
//   host → other peers  : host-canonical id (host rewrites the field before relay).
//
// Host applies → spawns its own grenade → echoes PLAYER_GRENADE_LINK back to
// the originator (so the originator can record host_id ↔ peer_local_id) →
// broadcasts a re-stamped packet to the other peers (so they record
// host_id ↔ their_local_id after their own mirror spawn).

static void handle_player_grenade_throw(XrrReader& rd, HSteamNetConnection sender,
                                        const xr_vector<u8>& raw)
{
    u64        sender_netid = rd.r_u64();
    u32        grenade_id   = rd.r_u32();
    XrrStrView section      = rd.r_str();
    float ox = rd.r_f32(), oy = rd.r_f32(), oz = rd.r_f32();
    float vx = rd.r_f32(), vy = rd.r_f32(), vz = rd.r_f32();

    auto* mgr = XrrNetManager::get();
    if (!mgr || !g_pGameLevel) return;

    CXrrPeerAvatar* avatar = smart_cast<CXrrPeerAvatar*>(
        resolve_dummy_object(mgr, sender_netid, "PLAYER_GRENADE_THROW"));
    if (!avatar) return;

    char sec_buf[128];
    xrr_copy_strview(sec_buf, section);

    const Fvector origin{ox, oy, oz};
    const Fvector velocity{vx, vy, vz};

    if (!mgr->is_host())
    {
        // Peer receiving relayed payload: grenade_id IS the host's canonical id.
        // Drain registers the grenade link (host_id → peer_local_id) after
        // spawn so PHYS_STATE_BULK and TELE_GRAB land correctly.
        avatar->apply_grenade_throw(sec_buf, grenade_id, origin, velocity);
        return;
    }

    // ── Host path ──────────────────────────────────────────────────────────
    // grenade_id is the originator's peer-local id.  Spawn the host-side
    // grenade synchronously so we know its host-canonical id for the LINK
    // echo + relay re-stamp.  Enqueue a Phase-2-only PendingPeerGrenade so
    // the drain activates the physics shell once net_Find resolves the new
    // entity.  Throw animation drives independently via the native
    // missile-state pose.

    avatar->drive_throw_pose(sec_buf);

    CALifeSimulator* a = const_cast<CALifeSimulator*>(ai().get_alife());
    if (!a) return;

    CSE_Abstract* se = a->spawn_item(sec_buf, origin,
                                     avatar->ai_location().level_vertex_id(),
                                     avatar->ai_location().game_vertex_id(),
                                     u16(-1), true);
    if (!se) return;

    const u32 host_grenade_id = se->ID;
    xrr_suppress_world_item(se->ID);

    // Force the alife entity online so the CObject materialises and drain
    // Phase 2 can finish in the next tick instead of waiting on the alife
    // update scheduler.  Same pattern as world-items drop spawn.
    if (CSE_ALifeDynamicObject* dyn = smart_cast<CSE_ALifeDynamicObject*>(se))
        if (!dyn->m_bOnline)
            a->add_online(dyn, true);

    // Phase-2-only drain entry: entity_id pre-filled so drain skips spawn and
    // jumps straight to peer_activate_throw once the CObject comes online.
    // host_grenade_id == 0 because on host the canonical id IS the local id;
    // no grenade-link entry needed.
    PendingPeerGrenade e;
    e.section         = sec_buf;
    e.pos             = origin;
    e.vel             = velocity;
    e.lvid            = avatar->ai_location().level_vertex_id();
    e.gvid            = avatar->ai_location().game_vertex_id();
    e.entity_id       = u16(host_grenade_id);
    e.initiator_id    = avatar->ID();
    e.host_grenade_id = 0;
    e.deadline_ms     = Device.dwTimeGlobal + 500u;
    mgr->mirrors().enqueue_grenade(std::move(e));

    // Echo the host-assigned id back to the originating peer so it records
    // host_id ↔ peer_local_id in xrr_grenade_link.
    {
        XrrWriter link;
        link.w_u32(host_grenade_id);
        link.w_u32(grenade_id);  // peer_local_id from the inbound payload
        XrrRpcDispatcher::send_reliable(sender, XrrMsgType::PLAYER_GRENADE_LINK,
                                        link.buf);
    }

    // Re-stamp the payload's grenade_id field with the host's id, then relay
    // to all peers except the originator.  raw layout:
    //   [type:u8][netid:u64][grenade_id:u32][...]
    {
        xr_vector<u8> relay = raw;
        if (relay.size() >= 1 + 8 + 4)
        {
            u8* p = relay.data() + 1 + 8;
            p[0] = u8((host_grenade_id      ) & 0xFF);
            p[1] = u8((host_grenade_id >>  8) & 0xFF);
            p[2] = u8((host_grenade_id >> 16) & 0xFF);
            p[3] = u8((host_grenade_id >> 24) & 0xFF);
        }
        relay_reliable_to_others(mgr, sender, relay);
    }
    // mark_interesting deferred to drain Phase 2 — at this point spawn_item has
    // created the alife record but the CObject hasn't materialized yet (alife
    // update brings it online on a later tick).  mark_interesting'ing now would
    // immediately get erased by the on_host_tick broadcast loop because
    // net_Find returns nullptr.  Drain Phase 2 runs after the CObject is
    // online + shell active, the correct moment to begin tracking.
}

// ── PLAYER_GRENADE_LINK ──────────────────────────────────────────────────────
// Host echoes this back to the originating peer right after spawning the
// host-side grenade in handle_player_grenade_throw.  Originator records
// host_id ↔ peer_local_id (xrr_grenade_link) so subsequent PHYS_STATE_BULK /
// TELE_GRAB about this grenade resolve to its existing flying entity instead
// of failing the host-id lookup in xrr_resolve_host_id.
//
// **Seed kin_snapshot at LINK time.**  Until this point, the originator's
// local grenade has been running its own ODE simulation (started by the
// standard CMissile::Throw → activate_physic_shell path).  Once the link
// is set, the next inbound PHYS_STATE_BULK will hit push_kinematic_snapshot
// and the body will be Disable()'d — but kinematic interpolation needs *two*
// snapshots before it produces frames.  Seeding here with the body's current
// state means:
//   1. The body is Disable()'d immediately (no more local ODE drift).
//   2. The first inbound PHYS_STATE_BULK becomes the second snapshot,
//      so apply_kinematic_interp starts producing frames after just one
//      network round of host broadcast.
//   3. Interpolation begins at the originator's *local* position rather
//      than snapping back to host's RTT-delayed initial snapshot — which
//      is what produced the "behaves independently" jitter when LINK
//      arrived late.

static void handle_player_grenade_link(XrrReader& rd)
{
    const u32 host_grenade_id  = rd.r_u32();
    const u32 peer_local_id    = rd.r_u32();
    if (!rd.good()) return;

    if (!g_pGameLevel) return;

    // Validate BEFORE recording: peer_local_id must still be our own in-flight
    // grenade (CMissile). It may have exploded (id freed / recycled) before the
    // LINK round-tripped — recording an unvalidated id would feed an arbitrary
    // object into the link table / kinematic pipeline.
    CObject* obj = Level().Objects.net_Find(u16(peer_local_id));
    CMissile* missile = obj ? smart_cast<CMissile*>(obj) : nullptr;
    if (!missile)
    {
        Msg("![xrRazom] PLAYER_GRENADE_LINK: local id %u is not a live grenade — link dropped",
            peer_local_id);
        return;
    }

    // The one translation the shared id space cannot make identity, in the one
    // table that still holds any (Wave 4).
    xrr_grenade_link_record(host_grenade_id, u16(peer_local_id));
    // The success path was invisible: only the failure above ever logged, so a
    // gate could see "link dropped" but never "link made". One line per own
    // throw — the volume this channel can reach is one grenade at a time.
    Msg("[xrRazom][grenade] LINK host=%u local=%u", host_grenade_id, peer_local_id);

    CGameObject* go = smart_cast<CGameObject*>(obj);
    if (!go) return;
    CPhysicsShellHolder* psh = go->cast_physics_shell_holder();
    if (!psh) return;
    CPhysicsShell* shell = psh->PPhysicsShell();
    if (!shell || !shell->isActive()) return;
    CPHSynchronize* sync = psh->PHGetSyncItem(0);
    if (!sync) return;

    SPHNetState st;
    sync->get_State(st);

    auto* mgr = XrrNetManager::get();
    if (!mgr) return;
    mgr->phys_broadcast().push_kinematic_snapshot(
        u16(peer_local_id), st.position, st.quaternion, shell);
}

// ── PLAYER_DIED ──────────────────────────────────────────────────────────────

static void handle_player_died(XrrReader& rd, HSteamNetConnection sender,
                               const xr_vector<u8>& raw)
{
    u64 sender_netid = rd.r_u64();

    auto* mgr = XrrNetManager::get();
    if (!mgr || !g_pGameLevel) return;

    CXrrPeerAvatar* avatar = smart_cast<CXrrPeerAvatar*>(
        resolve_dummy_object(mgr, sender_netid, "PLAYER_DIED"));
    if (!avatar) return;
    avatar->apply_death();

    if (mgr->is_host())
        mgr->relay_player_state_to_all_except(sender, raw);
}

// ── PLAYER_ITEM_DROP ─────────────────────────────────────────────────────────
// Wave 2 Stage 2: a drop is a possession change, not a spawn. The u32 key is
// the SHARED id (§2) and picks one of two arms:
//
//   • the avatar already holds the entity (join gear, or an item this peer
//     picked up off the ground) → refresh it from the snapshot (§4.5, mandatory
//     on every transfer out) and transfer it to the world. The id never changes.
//   • no entity yet — the peer minted this item itself from its lease pool
//     (bolt, craft, and every container/trade acquisition until Stage 3) → the
//     id is a bare host reservation, so promote it into a real entity (§1.4).
//
// The snapshot is unchanged from proto 53 and still carries everything the CSE
// needs (addons/upgrades/ammo/se_object blob) — it is the refresh payload for
// the first arm and the spawn payload for the second.
//
// ITEM_SPAWN to the OTHER peers is not sent from here: the transfer arm
// gets it from the reject hook (xrServer_process_event_reject.cpp:79 →
// xrr_on_world_item_reject → the one-frame-deferred broadcast) and the
// promotion arm from the online hook (xrr_on_world_item_online). Both consume
// the sender-scoped suppression entry registered below to exclude the dropper,
// who already has the item locally.

static void handle_player_item_drop(XrrReader& rd, HSteamNetConnection sender)
{
    float x = rd.r_f32(), y = rd.r_f32(), z = rd.r_f32();
    u32   lvid      = rd.r_u32();
    u16   gvid      = rd.r_u16();
    u32   shared_id = rd.r_u32();
    if (!rd.good()) return;

    XrrItemSnapshot snap;
    if (!snap.read(rd) || snap.section.empty()) return;

    auto* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host() || !ai().get_alife()) return;

    Fvector   pos{x, y, z};
    const u16 item_id = (shared_id <= 0xFFFFu) ? static_cast<u16>(shared_id) : u16(-1);

    const u64 netid     = mgr->get_player_manager()->netid_by_conn(sender);
    const u32 avatar_h  = netid ? mgr->player_dummy_host_id(netid) : 0;
    const u16 avatar_id = avatar_h ? static_cast<u16>(avatar_h) : u16(-1);

    // ── Arm 1: transfer the avatar-held entity out ──────────────────────────
    if (item_id != u16(-1) && avatar_id != u16(-1)
        && xrr_avatar_holds_item(avatar_id, item_id, snap.section.c_str()))
    {
        xrr_suppress_world_item(item_id, static_cast<u32>(sender));
        if (xrr_transfer_item(item_id, u16(-1), &pos, &snap, lvid, gvid))
            return;
        // Nothing was moved, so nothing will consume the suppression entry and
        // no SPAWN goes out. The INV_ITEM_OP REMOVE right behind this message
        // then finds the item still parented to the avatar and destroys it —
        // consistent with the peer (which no longer has it), but the dropper's
        // own local copy is left untracked, exactly like the renumber case below.
        Msg("![xrRazom][possess] drop: %s(%u) is held by avatar %u but the transfer failed — "
            "the paired REMOVE will destroy it and the dropper keeps an untracked copy",
            snap.section.c_str(), item_id, avatar_id);
        return;
    }

    // ── Arm 2: promote the peer's own id into a world entity ────────────────
    // Falls back internally (loud) when the id is neither leased nor free.
    if (item_id == u16(-1)) return;
    CSE_Abstract* se = xrr_promote_leased_id(item_id, snap, pos, lvid, gvid);
    if (!se) return;

    // The deferred apply covers the client-only fields (remaining_uses, GL
    // round) and re-applies the se_object blob (parts/PDA-info/…) to the CSE.
    xrr_defer_item_props(se->ID, snap);

    if (se->ID == item_id)
    {
        // Identity held — the dropper's own item IS this entity, so it must not
        // receive the spawn echo.
        xrr_suppress_world_item(static_cast<u16>(se->ID), static_cast<u32>(sender));
        return;
    }

    // §1.4's "the peer re-learns the id via the transfer echo". The id could not
    // be preserved, so the dropper's local copy is now a phantom nothing can
    // reach: its id is not the host's, and WORLD_ITEM_LINK_LOCAL — which used
    // to teach the dropper the host's new id — is gone precisely because this
    // case is supposed to be extinct. Retire the phantom explicitly and leave
    // the standing ITEM_SPAWN unsuppressed, so the dropper re-adopts the host's
    // id as an ordinary ground mirror. The RETIRE goes out now, the SPAWN when
    // the entity onlines, so they arrive in that order. (Stage 5a: this is
    // ITEM_REMOVE's one targeted cause — the dropper's copy really must die,
    // unlike a pickup, which is now a MOVE.)
    XrrWriter rm;
    rm.w_u16(item_id);
    rm.w_u8(XRR_ITEM_REMOVE_RETIRE);
    XrrRpcDispatcher::send_reliable(sender, XrrMsgType::ITEM_REMOVE, rm.buf);
    Msg("![xrRazom][possess] drop: id %u could not be preserved (now %u) — dropper told to "
        "retire its local %s and re-adopt the host's id", item_id, se->ID, snap.section.c_str());
}

// ── PLAYER_ITEM_PICKUP ───────────────────────────────────────────────────────
// Wave 2 Stage 2: a pickup is a possession change. The u32 key is the SHARED id
// — the peer sends its own object id, which after Wave 1 adoption IS the host's
// id (an item this peer dropped earlier lives on the host at exactly that id).
//
// ⚠ Wave 4: the peer can no longer send 0. That key meant "I know identity is
// not shared for this item", an answer only the mirror_map could give, and the
// map is gone. A fallback-minted item is now picked up under a local id the host
// cannot resolve, so the host does nothing and keeps its own ground copy — a
// visible duplicate instead of a clean destroy. Reachable only when
// xrr_adopt_host_id fails, which measures zero; the alarm names it when it does.
// The 0 branch below is therefore DEAD from this side and stage 5 removes it.
//
// The two keys are answered by two disjoint mechanisms, never chained:
//   shared_id != 0 → that id alone. It either names a free-standing item of the
//                    named section (→ transfer into the avatar, id survives) or
//                    there is nothing for the host to do.
//   shared_id == 0 → section + 4 m position search, and the match is DESTROYED,
//                    never transferred: keying the avatar's inventory by an id
//                    the peer will never send again would leave a phantom copy.
// Chaining them was wrong: a named id that the host doesn't have means "not my
// entity", not "go find something that looks like it" — and the peer names ~640
// such ids per world entry as its restore refills the actor.

static void handle_player_item_pickup(XrrReader& rd, HSteamNetConnection sender)
{
    XrrStrView section_sv = rd.r_str();
    float x = rd.r_f32(), y = rd.r_f32(), z = rd.r_f32();
    u32 shared_id = rd.r_u32();
    if (!rd.good()) return;

    auto* mgr = XrrNetManager::get();
    // objects() is protected on the non-const simulator — every lookup here goes
    // through the const accessor (see the alife-lookup rule in the bridge notes).
    const CALifeSimulator* alife = ai().get_alife();
    if (!mgr || !mgr->is_host() || !alife) return;

    char sec_buf[128];
    xrr_copy_strview(sec_buf, section_sv);

    const u64 netid    = mgr->get_player_manager()->netid_by_conn(sender);
    const u32 avatar_h = netid ? mgr->player_dummy_host_id(netid) : 0;

    CSE_ALifeDynamicObject* best = nullptr;
    bool identity = false;

    if (shared_id != 0 && shared_id <= 0xFFFFu)
    {
        // A named id is answered by that id alone — never by the position
        // search. `CActor::OnItemTake` fires for every item the peer's restore
        // puts back into its inventory, so ~640 of these arrive per world entry
        // naming ids the host either hasn't materialised yet or never had at all
        // (the peer's own bolts sit at its local 3xx ids). Letting those fall
        // through would scan the whole alife object table per item AND let the
        // 4 m matcher destroy a bystander ground item of the same section that
        // the peer happened to spawn next to.
        CSE_Abstract* se = alife->objects().object(static_cast<u16>(shared_id), true);
        if (!se)              return;   // host never had this id — nothing to move
        if (se->ID_Parent != u16(-1)) return;   // already owned (restore sweep, or someone beat us)

        // Same guards the world-item identity link uses
        // (try_link_existing_world_item): item class + section match.
        if (!smart_cast<CSE_ALifeItem*>(se)
            || xr_strcmp(se->s_name.c_str(), sec_buf) != 0)
        {
            Msg("![xrRazom][possess] pickup: shared id %u is %s on the host, peer says %s — "
                "id collision, ignored", shared_id, se->s_name.c_str(), sec_buf);
            return;
        }
        best     = smart_cast<CSE_ALifeDynamicObject*>(se);
        identity = (best != nullptr);

        // Colocation. id + class + section can all agree by ACCIDENT, because a
        // peer wires its LOCAL id always (Wave 4) — and a
        // successful N→N adoption records no entry, so neither does the peer's
        // own bootstrap loadout, whose items sit on numbers the host handed to
        // unrelated entities. The 2026-07-27 session logged that collision 8x
        // (the peer's starting device_pda at local 1008 vs the host's
        // ph_skeleton_object) and it was caught ONLY because the sections
        // differed. A same-section collision reaches the transfer arm below and
        // moves an unrelated host world item into the avatar — or, when it is
        // not transferable, falls through to xrr_release_entity and DESTROYS it.
        //
        // A genuine shared-id pickup is always colocated: the peer is standing
        // on the item and the host's entity is that same item. The restore flood
        // never reaches here (its ids either miss the host entirely or are
        // already parented, both returned above), so this only sees real ground
        // pickups. The radius is deliberately loose — id, class and section
        // already agree, so it has to reject gross mismatches, not adjudicate
        // near-ties.
        if (best)
        {
            constexpr float NAMED_ID_MATCH_DIST_SQ = 16.f * 16.f;
            Fvector host_pos = best->o_Position;
            if (best->m_bOnline)
            {
                if (CObject* eng = Level().Objects.net_Find(best->ID))
                    host_pos = eng->Position();
            }
            const Fvector pickup_pos{x, y, z};
            const float   d2 = pickup_pos.distance_to_sqr(host_pos);
            if (d2 > NAMED_ID_MATCH_DIST_SQ)
            {
                Msg("![xrRazom][possess] pickup: shared id %u (%s) sits %.0f m from the "
                    "peer's pickup point — id collision, ignored",
                    shared_id, sec_buf, _sqrt(d2));
                return;
            }
        }
    }

    // Position matching is reachable ONLY through shared_id == 0, which no peer
    // sends any more (Wave 4 — see the header comment). Left in place because a
    // stale peer build could still send it; stage 5 deletes it with the channel.
    if (!best)
    {
        shared_str target_section(sec_buf);
        Fvector pickup_pos{x, y, z};
        const float MATCH_DIST_SQ = 4.f * 4.f;
        float best_dist_sq = MATCH_DIST_SQ;

        const auto& objects = ai().alife().objects().objects();
        for (const auto& kv : objects)
        {
            CSE_ALifeDynamicObject* obj = kv.second;
            if (!obj || obj->s_name != target_section) continue;
            if (obj->ID_Parent != u16(-1)) continue;

            Fvector obj_pos = obj->o_Position;
            if (obj->m_bOnline)
            {
                if (CObject* eng = Level().Objects.net_Find(obj->ID))
                    obj_pos = eng->Position();
            }

            float d2 = pickup_pos.distance_to_sqr(obj_pos);
            if (d2 < best_dist_sq)
            {
                best_dist_sq = d2;
                best = obj;
            }
        }
        if (best)
            Msg("![xrRazom][possess] pickup FUZZY: %s(%u) matched by position for shared id %u — "
                "identity NOT shared, host destroys its copy", best->s_name.c_str(), best->ID, shared_id);
    }

    if (!best) return;

    // The ownership event (transfer arm) and GE_DESTROY (legacy arm) both reach
    // the same broadcast machinery, and both must skip the picking peer — it
    // already has the item in its hands.
    xrr_suppress_world_item(static_cast<u16>(best->ID), static_cast<u32>(sender));

    if (identity)
    {
        // The transfer runs through GE_OWNERSHIP_TAKE, and
        // Process_event_ownership validates BOTH ends against live client
        // objects (is_object_valid_on_svclient, xrServer_process_event_ownership
        // .cpp:43/51) — an offline item has none, so it can only be destroyed.
        if (avatar_h != 0 && best->m_bOnline
            && xrr_transfer_item(static_cast<u16>(best->ID), static_cast<u16>(avatar_h),
                                 nullptr, nullptr))
            return;

        Msg("![xrRazom][possess] pickup: %s(%u) not transferable (avatar=%u online=%d) — "
            "legacy destroy, identity lost", best->s_name.c_str(), best->ID,
            avatar_h, best->m_bOnline ? 1 : 0);
    }

    xrr_release_entity(best->ID);   // online → GE_DESTROY, offline → release
}

// ── PLAYER_INVENTORY ─────────────────────────────────────────────────────────

static void handle_player_inventory(XrrReader& rd, HSteamNetConnection sender)
{
    u32 money      = rd.r_u32();
    u16 item_count = rd.r_u16();
    xr_vector<PeerInventoryItem> items;
    items.reserve(item_count);
    for (u16 i = 0; i < item_count && rd.good(); ++i)
    {
        PeerInventoryItem item;
        item.peer_item_id = rd.r_u32();   // v4: peer-side CGameObject::ID()
        XrrStrView sec = rd.r_str();
        item.section.assign(sec.ptr, sec.len);
        item.count          = rd.r_u16();
        item.condition      = rd.r_f32();
        item.ammo_elapsed   = rd.r_u16();
        item.ammo_type      = rd.r_u8();
        item.gl_grenades    = rd.r_u8();  // underbarrel GL packed byte
        item.addon_state    = rd.r_u8();
        item.slot           = rd.r_u8();
        item.place          = rd.r_u8();
        item.remaining_uses = rd.r_u8();  // v4
        u8 upg_count = rd.good() ? rd.r_u8() : 0;
        for (u8 ui = 0; ui < upg_count && rd.good(); ++ui)
        {
            XrrStrView sv = rd.r_str();
            item.upgrades.emplace_back(sv.ptr, sv.len);
        }
        xrr_read_se_blob_field(rd, item.se_data_blob);
        items.push_back(std::move(item));
    }
    xr_string qslots[4];
    for (int i = 0; i < 4 && rd.good(); ++i)
    {
        XrrStrView sv = rd.r_str();
        qslots[i].assign(sv.ptr, sv.len);
    }

    if (auto* mgr = XrrNetManager::get())
    {
        if (mgr->is_host())
        {
            xr_string nick = mgr->get_player_manager()->peer_nickname_by_conn(sender);
            if (!nick.empty())
            {
                mgr->peer_db().store_inventory(nick.c_str(), money, items);
                mgr->peer_db().capture_quickslots(nick.c_str(), qslots);
            }
        }
    }
}

// ── REQUEST_INVENTORY ────────────────────────────────────────────────────────

static void handle_request_inventory()
{
    if (auto* mgr = XrrNetManager::get())
    {
        if (!mgr->is_host())
            xrr_player_inventory_send_now(mgr);
    }
}

// ── INV_ITEM_OP (delta inventory) ────────────────────────────────────────────
// Peer-originated per-item ADD / REMOVE / MUTATE.  Replaces the
// PLAYER_ITEM_DROP/PICKUP pair (still alive in Commit 3 — retired in Commit 4)
// and lets host track magazine / addon / upgrade / condition / uses mutations
// the snapshot heartbeat can't reach in time.
//
// Wire layout:
//   u8  op                          // 0=ADD, 1=REMOVE, 2=MUTATE
//   u32 item_id                     // Wave 2 Stage 1: the SHARED id
//   ADD:    XrrItemSnapshot + u8 slot + u8 place
//   REMOVE: u8 reason (XrrInvRemoveReason)
//   MUTATE: u16 field_mask + per-bit fields in InvFieldMask order

// Line cap for the REMOVE no-op diagnostic below — the same shape as the
// creation/state drop caps in xrr_world_items.cpp. Session-scoped: this is a
// question about one investigation, not a running counter.
static u32 s_inv_remove_noop_lines = 0;
static constexpr u32 XRR_INV_REMOVE_MAX_LINES = 40;

static void handle_inv_item_op(XrrReader& rd, HSteamNetConnection sender)
{
    const u8  op  = rd.r_u8();
    const u32 pid = rd.r_u32();
    if (!rd.good()) return;

    auto* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host()) return;

    xr_string nick = mgr->get_player_manager()->peer_nickname_by_conn(sender);
    if (nick.empty()) return;

    // Wave 2 Stage 1: the key is now a shared id, so it resolves against the
    // sender's avatar inventory. u16(-1) when the peer has no live avatar
    // (pre-CLIENT_READY) — the entity half is then simply skipped.
    const u64 sender_netid = mgr->get_player_manager()->netid_by_conn(sender);
    const u32 avatar_host  = sender_netid ? mgr->player_dummy_host_id(sender_netid) : 0;
    const u16 avatar_id    = avatar_host ? static_cast<u16>(avatar_host) : u16(-1);
    const u16 item_id      = (pid <= 0xFFFFu) ? static_cast<u16>(pid) : u16(-1);

    switch (op)
    {
    case 0:  // ADD
    {
        XrrItemSnapshot snap;
        if (!snap.read(rd)) return;
        const u8 slot  = rd.r_u8();
        const u8 place = rd.r_u8();
        if (!rd.good()) return;

        PeerInventoryItem it;
        it.peer_item_id   = pid;
        it.section        = snap.section;
        it.condition      = snap.condition;
        it.count          = snap.ammo_count;       // CWeaponAmmo box stack
        it.ammo_elapsed   = snap.ammo_elapsed;     // CWeaponMagazined mag
        it.ammo_type      = snap.ammo_type;        // loaded ammo index
        it.gl_grenades    = snap.gl_grenades;      // underbarrel GL packed byte
        it.addon_state    = snap.addon_state;
        it.remaining_uses = snap.remaining_uses;
        it.upgrades       = snap.upgrades;
        it.se_data_blob   = snap.se_data_blob;   // per-item Lua se_object data
        it.slot           = slot;
        it.place          = place;
        mgr->peer_db().on_item_add(nick.c_str(), pid, it);
        if (item_id != u16(-1) && avatar_id != u16(-1))
        {
            // Two dispositions, and which one applies is decided by whether the
            // ENTITY is already here.
            //
            // Held — a ground pickup moved it into the avatar already
            // (PLAYER_ITEM_PICKUP rides just ahead of this on the same reliable
            // stream), as did the container / trade / gift channels. This is
            // then the record half alone, without which the item dies with the
            // avatar at the next level transition and the equip channel
            // fallback-spawns a duplicate of it.
            //
            // Not held — the peer made this item inside its own inventory and
            // nothing on the host ever would. Promote it, or the avatar's real
            // inventory silently falls behind the peer's. The promotion writes
            // the record itself: its entity is still queued, so the held-guard
            // xrr_record_avatar_item applies would drop the entry.
            if (xrr_avatar_holds_item(avatar_id, item_id))
                xrr_record_avatar_item(sender_netid, avatar_id, item_id, it);
            else
                xrr_promote_peer_item_into_avatar(sender_netid, avatar_id, item_id, snap, it);
        }
        break;
    }
    case 1:  // REMOVE
    {
        const u8 reason = rd.good() ? rd.r_u8() : u8(XRR_INV_RM_TRANSFERRED);
        // §1.5: the avatar's copy dies iff it is still parented to the avatar.
        // A channel that already re-homed the entity leaves it elsewhere, and
        // this becomes a no-op — which is what Stages 2-4 rely on.
        if (item_id != u16(-1))
        {
            // The no-op leg is diagnosed, not silent. It is the expected outcome
            // when a preceding intent already re-homed the entity (a drop
            // transfer, a container put) — but it is ALSO what a stale id looks
            // like, and the 2026-07-29 detach investigation could not tell the
            // two apart because nothing on this path logs unless it acts. The
            // pre-5c weapon-swap ghost (a released clone-source still sitting
            // inside the avatar) is exactly this question.
            if (!xrr_destroy_avatar_item(avatar_id, item_id, reason)
                && avatar_id != u16(-1)
                && s_inv_remove_noop_lines < XRR_INV_REMOVE_MAX_LINES)
            {
                ++s_inv_remove_noop_lines;
                CSE_Abstract* se = xrr_server_entity(item_id);
                Msg("[xrRazom][diag] InvRemove no-op: '%s' id=%u reason=%u — avatar %u does not "
                    "hold it (entity %s, parent %d)", nick.c_str(), item_id, (u32)reason,
                    avatar_id, se ? se->s_name.c_str() : "<none>", se ? int(se->ID_Parent) : -1);
            }
            // Out of the peer's hands either way — destroyed above, or moved
            // elsewhere by the intent that preceded this (a drop transfer). The
            // record must not re-materialise it into the next avatar.
            xrr_forget_avatar_item(sender_netid, item_id);
        }
        mgr->peer_db().on_item_remove(nick.c_str(), pid);
        break;
    }
    case 2:  // MUTATE
    {
        const u16 mask = rd.r_u16();
        if (!rd.good()) return;

        // Shared codec: ONE definition of the InvFieldMask field order, used by
        // this message and by ITEM_STATE going the other way (§2.2).
        PeerInventoryItem diff{};
        if (!xrr_read_inv_fields(rd, mask, diff)) return;

        // Drift recovery: MUTATE for an unknown id means peer and host disagree
        // on which items exist. Demand a fresh snapshot, but rate-limit so a
        // burst of stale MUTATEs (e.g. just after a remove race) doesn't storm.
        PeerPlayerData* pd = mgr->peer_db().find(nick.c_str());
        const bool unknown = pd && pd->inventory.find(pid) == pd->inventory.end();
        if (unknown)
        {
            // …except that an item ENTERING the inventory is always placed
            // before its owner is told about it: CInventory::Take runs
            // Ruck()/Slot()/Belt() — each firing xrr_on_actor_item_place_changed
            // → MUTATE(SLOT|PLACE) (Inventory.cpp:443/484/548) — and only then
            // calls m_pOwner->OnItemTake, which is where the ADD that registers
            // the item is sent. So a SLOT|PLACE-only mutate for an unknown id is
            // never drift: the ADD is one message behind it on the same reliable
            // stream and carries slot + place itself, so dropping this loses
            // nothing at all. Every recovery firing measured so far was this
            // false positive (two pickups + two restore-sweep items in one
            // session), each costing a full ~640-item inventory dump — with them
            // gone, a surviving line below is real evidence worth acting on.
            if (0 == (mask & ~u16(INV_F_SLOT | INV_F_PLACE)))
                return;

            static std::unordered_map<HSteamNetConnection, u32> s_last_recover_ms;
            const u32 now = Device.dwTimeGlobal;
            u32& last = s_last_recover_ms[sender];
            if (last == 0 || (now - last) >= 5000)
            {
                last = now;
                mgr->send_rpc_to_conn(sender, XrrMsgType::REQUEST_INVENTORY, xr_vector<u8>{});
                Msg("[xrRazom][INV] MUTATE for unknown pid=%u from '%s' — REQUEST_INVENTORY (drift recovery)",
                    pid, nick.c_str());
            }
            return;
        }

        mgr->peer_db().on_item_mutate(nick.c_str(), pid, mask, diff);
        // §4.5 (first half): the avatar-held entity is a state MIRROR of the
        // peer's item — refresh it here so the host's copy (corpse loot, host
        // save) tracks the real one instead of freezing at join state.
        if (item_id != u16(-1))
        {
            xrr_mutate_avatar_item(avatar_id, item_id, mask, diff);

            // …and stage 5c's other half: every OTHER machine mirrors this same
            // entity inside its copy of the sender's avatar, and nothing used to
            // tell them it changed. The sender is excluded — it owns the item and
            // is where the diff came from.
            xrr_broadcast_item_state(item_id, mask, static_cast<u32>(sender));
        }

        // …and the possession record, which is what re-materialises the avatar
        // after a CROSS-LEVEL transition — the one path that reuses the record
        // instead of rebuilding it (send_load_level passes `same_level ? pd :
        // nullptr`, xrr_net_level_change.cpp:345, so no gear re-mint happens
        // there). Drift therefore accumulates across every transition until the
        // next fresh join or same-level rejoin; without this the re-materialised
        // entities come back at their state as of the last mint.
        //
        // PeerDb is the merge engine — it has just applied `diff` under the same
        // shared id, so copying its entry avoids a third transcription of the
        // field list. It cannot serve this role at materialise time instead:
        // PeerDb's lifetime is the WORLD, not the session (xrr_peer_db.h), so a
        // host level change clears it and rebuilds it from the sidecar, whose
        // per-item keys are arbitrary indices — which is why Stage 1 made the
        // record the id authority in the first place.
        //
        // Gated on the same "no applicable field" test xrr_mutate_avatar_item
        // uses: snapshot_of() carries neither SLOT nor PLACE, and the peer's
        // post-restore equip sweep is 476 of 492 mutates in a measured join.
        if (item_id != u16(-1) && avatar_id != u16(-1) && pd
            && (mask & ~u16(INV_F_SLOT | INV_F_PLACE)))
        {
            auto pit = pd->inventory.find(pid);
            if (pit != pd->inventory.end())
                xrr_record_avatar_item(sender_netid, avatar_id, item_id, pit->second);
        }
        break;
    }
    default:
        Msg("! [xrRazom][INV] INV_ITEM_OP from '%s' with unknown op=%u pid=%u",
            nick.c_str(), (u32)op, pid);
        break;
    }
}

// ── PLAYER_QUICKSLOTS ────────────────────────────────────────────────────────

static void handle_player_quickslots(XrrReader& rd, HSteamNetConnection sender)
{
    xr_string slots[4];
    for (int i = 0; i < 4 && rd.good(); ++i)
    {
        XrrStrView sv = rd.r_str();
        slots[i].assign(sv.ptr, sv.len);
    }
    if (auto* mgr = XrrNetManager::get())
    {
        if (mgr->is_host())
        {
            xr_string nick = mgr->get_player_manager()->peer_nickname_by_conn(sender);
            if (!nick.empty())
            {
                mgr->peer_db().capture_quickslots(nick.c_str(), slots);
                Msg("[xrRazom] PLAYER_QUICKSLOTS from %s: [%s] [%s] [%s] [%s]",
                    nick.c_str(), slots[0].c_str(), slots[1].c_str(),
                    slots[2].c_str(), slots[3].c_str());
            }
        }
    }
}

// ── PEER_ANIM ────────────────────────────────────────────────────────────────

static void handle_peer_anim(lua_State* L, XrrReader& rd, HSteamNetConnection sender,
                             const xr_vector<u8>& raw)
{
    u64        sender_netid = rd.r_u64();
    XrrStrView motion      = rd.r_str();
    u8         flags        = rd.r_u8();
    float      duration     = rd.r_f32();
    XrrStrView sound        = rd.r_str();
    XrrStrView item_sv     = rd.r_str();

    auto* mgr = XrrNetManager::get();
    if (!mgr || !g_pGameLevel) return;

    // The avatar plays the motion as its native one-shot torso/full-body
    // overlay — clips the actor OMF set lacks are silently skipped (sound
    // still plays below).
    CXrrPeerAvatar* avatar = smart_cast<CXrrPeerAvatar*>(
        resolve_dummy_object(mgr, sender_netid, "PEER_ANIM"));
    if (!avatar || !avatar->g_Alive()) return;

    char motion_buf[128];
    xrr_copy_strview(motion_buf, motion);

    char item_buf[128];
    xrr_copy_strview(item_buf, item_sv);

    avatar->play_use_anim(motion_buf, flags, duration, item_buf);

    if (sound.len > 0)
    {
        lua_pushlstring(L, sound.ptr, sound.len);
        Fvector p = avatar->Position();
        lua_createtable(L, 0, 3);
        lua_pushnumber(L, p.x); lua_setfield(L, -2, "x");
        lua_pushnumber(L, p.y); lua_setfield(L, -2, "y");
        lua_pushnumber(L, p.z); lua_setfield(L, -2, "z");
        lua_pushnumber(L, avatar->ID());
        xrr_lua_call_safe(L, "OnPlaySound", 3);
    }

    if (mgr->is_host())
        relay_reliable_to_others(mgr, sender, raw);
}

// ── PEER_PUSH ────────────────────────────────────────────────────────────────
// Host consumes locally if target == my snetid, otherwise relays to the target
// peer's connection (same routing pattern as PEER_GIVE_ITEM).  Target applies
// the push to its local actor only when AFK; the next PLAYER_STATE broadcasts
// the displacement.

static void handle_peer_push(XrrReader& rd)
{
    const u64   target_netid = rd.r_u64();
    const float dx           = rd.r_f32();
    const float dz           = rd.r_f32();

    auto* mgr = XrrNetManager::get();
    if (!mgr || !g_pGameLevel) return;

    if (target_netid != mgr->get_my_snetid())
    {
        // Relay only on the host — peers shouldn't forward.
        if (mgr->is_host())
        {
            XrrWriter w;
            w.w_u64(target_netid);
            w.w_f32(dx);
            w.w_f32(dz);
            mgr->send_rpc_to(target_netid, XrrMsgType::PEER_PUSH, w.buf);
        }
        return;
    }

    if (!xrr_player_sync_is_afk()) return;

    CActor* actor = smart_cast<CActor*>(Level().CurrentViewEntity());
    if (!actor || !actor->g_Alive()) return;
    if (actor->Holder()) return;                                // in vehicle
    if (actor->MovingState() & (mcClimb | mcJump | mcFall)) return;

    // Wire is supposed to be a unit horizontal vector — clamp out anything wild.
    const float mag = std::sqrtf(dx * dx + dz * dz);
    if (mag < 0.01f || mag > 2.0f) return;

    // PHSimpleCharacter::ApplyAcceleration normalises AddControlVel's magnitude
    // into one frame of standard walking force, so a single call only shoves
    // the actor ~1 cm.  xrr_player_sync_tick re-feeds the direction every tick
    // for PUSH_RESIDUAL_MS to produce a sustained nudge.
    constexpr u32 PUSH_RESIDUAL_MS = 250;

    auto& st = mgr->m_player_sync;
    const float inv = 1.0f / mag;
    st.push_residual_dir.set(dx * inv, 0.f, dz * inv);
    st.push_residual_ms = PUSH_RESIDUAL_MS;
}

// ── ACTOR_SHOTS ──────────────────────────────────────────────────────────────
// Reliable per-shell fire for a player's dummy — the player counterpart to NPC
// mirror NPC_SHOTS. Routed like PLAYER_STATE: a peer's shells reach the host,
// which relays them to the other peers; the host's own shells fan out via
// send_rpc_all. Each receiver resolves the sender's dummy (fire_mirror_shells
// is CInventoryOwner-level) and replays the exact count. The whole chain is
// native: inventory Action → FireStart → state_Fire (muzzle flash / sound /
// shells / tracers), bullets damage-free via SendHitAllowed's non-control-
// actor gate, fire torso pose via g_SetAnimation's eFire case.
static void handle_actor_shots(XrrReader& rd, HSteamNetConnection sender,
                               const xr_vector<u8>& raw)
{
    u64 sender_netid = rd.r_u64();
    u8  shells       = rd.r_u8();
    if (!rd.good()) return;

    auto* mgr = XrrNetManager::get();
    if (!mgr || !g_pGameLevel) return;

    // Host fans the originating peer's shells out to the other peers (so their
    // dummy of that player fires too), then applies to its own dummy below.
    if (mgr->is_host())
        relay_reliable_to_others(mgr, sender, raw);

    CObject* dummy_obj = resolve_dummy_object(mgr, sender_netid, "ACTOR_SHOTS");
    CEntityAlive* ea = smart_cast<CEntityAlive*>(dummy_obj);
    if (!ea || !ea->g_Alive()) return;
    CInventoryOwner* io = smart_cast<CInventoryOwner*>(dummy_obj);
    if (!io) return;

    fire_mirror_shells(mgr, io, shells);
}

// ── WPN_STATE_EDGE ───────────────────────────────────────────────────────────
// The consolidated state edge for the player's held item: one reliable, ordered
// SwitchState transition — CWeapon (reload / GL-toggle / bore / leave-reload) or
// CMissile (eThrowStart / eThrow, sub_state = XRR_WSE_SUB_MISSILE sentinel) —
// carrying vanilla's GE_WPN_STATE_CHANGE 5-byte payload. Replaces
// the per-tick AI_WEAPON_STATE reload delta (PLAYER_STATE) and the per-equip
// gl_mode absolute (PLAYER_EQUIPPED) for LIVE play; both survive as join-seed
// absolutes. Routing mirrors ACTOR_SHOTS: peer→host (host relays to the other
// peers), host→all. The receiver applies via OnStateSwitch on the sender's avatar
// (apply_weapon_edge) — the same receive machinery the reload/gl_mode receive
// fixes installed; only the trigger moved here. ammo_type/ammo_elapsed/set_next
// are carried for vanilla-shape fidelity but not applied (the avatar's mag/ammo
// is synced on the inventory channel; the third-person reload anim needs neither).
static void handle_weapon_state_edge(XrrReader& rd, HSteamNetConnection sender,
                                     const xr_vector<u8>& raw)
{
    u64 sender_netid = rd.r_u64();
    u8  S            = rd.r_u8();
    u8  sub_state    = rd.r_u8();
    u8  ammo_type    = rd.r_u8();   // repurposed per-state: eSwitch = post-flip GL mode absolute
    u8  ammo_elapsed = rd.r_u8();
    u8  set_next     = rd.r_u8();
    if (!rd.good()) return;
    (void)ammo_elapsed; (void)set_next;

    auto* mgr = XrrNetManager::get();
    if (!mgr || !g_pGameLevel) return;

    // Host fans the originating peer's edge out to the other peers (so their
    // avatar of that player follows too), then applies to its own avatar below.
    if (mgr->is_host())
        relay_reliable_to_others(mgr, sender, raw);

    CXrrPeerAvatar* avatar = smart_cast<CXrrPeerAvatar*>(
        resolve_dummy_object(mgr, sender_netid, "WPN_STATE_EDGE"));
    if (!avatar || !avatar->g_Alive()) return;

    avatar->apply_weapon_edge(S, sub_state, ammo_type);
}

// Co-op ping/tag.  Parse + apply lives in xrr_tag_sync.cpp (one file owns the
// wire format for both directions); host relays the raw message to the other
// peers — same any↔any fan-out as PULSE_ANOMALY.
static void handle_player_tag(XrrReader& rd, HSteamNetConnection sender,
                              const xr_vector<u8>& raw)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr) return;
    if (!xrr_tag_apply_wire(rd)) return;   // malformed — don't relay
    if (mgr->is_host() && sender != k_HSteamNetConnection_Invalid)
        relay_reliable_to_others(mgr, sender, raw);
}

// Co-op text chat.  Parse + push lives in xrr_chat.cpp (one file owns the wire
// format for both directions); host relays the raw message to the other peers
// — same any↔any fan-out as PLAYER_TAG.
static void handle_player_chat(XrrReader& rd, HSteamNetConnection sender,
                               const xr_vector<u8>& raw)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr) return;
    if (!xrr_chat_apply_wire(rd)) return;  // malformed — don't relay
    if (mgr->is_host() && sender != k_HSteamNetConnection_Invalid)
        relay_reliable_to_others(mgr, sender, raw);
}

// ── Dispatch ─────────────────────────────────────────────────────────────────

bool xrr_dispatch_player_sync_msg(lua_State* L, XrrMsgType type, XrrReader& rd,
                                  HSteamNetConnection sender, const xr_vector<u8>& raw)
{
    switch (type)
    {
    case XrrMsgType::PLAYER_STATE:          handle_player_state(rd, sender, raw);    return true;
    case XrrMsgType::PLAYER_EQUIPPED:       handle_player_equipped(rd, sender, raw); return true;
    case XrrMsgType::PLAYER_GRENADE_THROW:  handle_player_grenade_throw(rd, sender, raw); return true;
    case XrrMsgType::PLAYER_GRENADE_LINK:   handle_player_grenade_link(rd);          return true;
    case XrrMsgType::PLAYER_DIED:           handle_player_died(rd, sender, raw);     return true;
    case XrrMsgType::PLAYER_ITEM_DROP:      handle_player_item_drop(rd, sender);     return true;
    case XrrMsgType::PLAYER_ITEM_PICKUP:    handle_player_item_pickup(rd, sender);   return true;
    case XrrMsgType::PLAYER_INVENTORY:      handle_player_inventory(rd, sender);     return true;
    case XrrMsgType::REQUEST_INVENTORY:     handle_request_inventory();              return true;
    case XrrMsgType::INV_ITEM_OP:           handle_inv_item_op(rd, sender);          return true;
    case XrrMsgType::PLAYER_QUICKSLOTS:     handle_player_quickslots(rd, sender);    return true;
    case XrrMsgType::PEER_ANIM:             handle_peer_anim(L, rd, sender, raw);    return true;
    case XrrMsgType::PEER_PUSH:             handle_peer_push(rd);                    return true;
    case XrrMsgType::ACTOR_SHOTS:           handle_actor_shots(rd, sender, raw);     return true;
    case XrrMsgType::WPN_STATE_EDGE:        handle_weapon_state_edge(rd, sender, raw); return true;
    case XrrMsgType::PLAYER_TAG:            handle_player_tag(rd, sender, raw);      return true;
    case XrrMsgType::PLAYER_CHAT:           handle_player_chat(rd, sender, raw);     return true;
    default:                                return false;
    }
}
