#include "stdafx.h"
#include "pch_script.h"
#include "xrr_net_rpc.h"
#include "xrr_net_manager.h"
#include "../core/xrr_buf.h"
#include "../sync/xrr_mirror_apply.h"
#include "../sync/xrr_mirror_helpers.h"
#include "../sync/xrr_player_sync.h"  // xrr_player_sync_send_full
#include "../sync/xrr_player_lean.h"  // xrr_install_player_lean
#include "Level.h"
#include "ai/stalker/ai_stalker.h"
#include "ai_object_location.h"
#include "stalker_animation_manager.h"
#include "stalker_animation_pair.h"
#include "Missile.h"
#include "Inventory.h"
#include "WeaponMagazined.h"
#include "WeaponMagazinedWGrenade.h"
#include "script_game_object.h"
#include <steam/isteamnetworkingsockets.h>

// ── Player-sync RPC handlers (PLAYER_STATE, PLAYER_EQUIPPED) ──────────────────
// PLAYER_STATE: peer→host→all peers position/state delta stream (every tick).
// PLAYER_EQUIPPED: peer→host→all peers visual/armor/weapon/addon-state event.
// Host applies to its proxy stalker AND relays to other peers; peers apply to
// their local mirror.

bool xrr_dispatch_player_sync_msg(lua_State* L, XrrMsgType type, XrrReader& rd,
                                  HSteamNetConnection sender, const xr_vector<u8>& raw)
{
    switch (type)
    {
    case XrrMsgType::PLAYER_STATE:
    {
        u64 sender_netid = rd.r_u64();
        u16 mask = rd.r_u16();

        // Read masked fields
        Fvector pos{ 0, 0, 0 };
        float body_yaw = 0, torso_yaw = 0, torso_pitch = 0, torso_roll = 0;
        float health = 0, radiation = 0;
        u8 flags = 0, slot = 0, vtier = 0, shot_delta = 0;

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
            flags = rd.r_u8();
            slot  = rd.r_u8();
            vtier = rd.r_u8();
        }
        if (mask & PLAYER_RADIATION)
            radiation = rd.r_f32();
        if (mask & PLAYER_LEAN)
            torso_roll = rd.r_f32();
        if (mask & PLAYER_SHOTS)
            shot_delta = rd.r_u8();
        (void)radiation;  // not yet applied to proxy — sync wire-format only

        auto* mgr = XrrNetManager::get();
        if (!mgr) return true;

        // Resolve client_id (where the proxy stalker lives) on this side.
        u16 client_id;
        u32 host_id_for_apply = 0;
        if (mgr->is_host())
        {
            u32 host_id = mgr->player_dummy_host_id(sender_netid);
            if (host_id == 0)
            {
                Msg("![xrRazom][player-sync] PLAYER_STATE: no dummy for peer=%llu", sender_netid);
                return true;
            }
            client_id = mgr->get_local_id_by_server_id(u16(host_id));
            if (client_id == u16(-1))
            {
                Msg("![xrRazom][player-sync] PLAYER_STATE: no client_id for host=%u", host_id);
                return true;
            }
            host_id_for_apply = host_id;
        }
        else
        {
            client_id = mgr->player_dummy_client_id(sender_netid);
            if (client_id == u16(-1))
            {
                Msg("![xrRazom][player-sync] PLAYER_STATE: no mirror for peer=%llu", sender_netid);
                return true;
            }
        }

        CObject* obj = Level().Objects.net_Find(client_id);
        CCustomMonster* mon = smart_cast<CCustomMonster*>(obj);
        if (!mon)
        {
            Msg("![xrRazom][player-sync] PLAYER_STATE: mirror client=%u not a monster", client_id);
            return true;
        }
        // Drop stale PLAYER_STATE packets that arrive after PLAYER_DIED.
        if (!mon->g_Alive()) return true;

        // Reassert invulnerable for player dummies so the spawn race window
        // doesn't leak (net_Spawn already does this; redundant retry covers the
        // PLAYER_STATE-arrives-before-net_Spawn ordering). Skipped when FF is on.
        if (!mgr->friendly_fire())
            mon->invulnerable(true);

        // Receive-time NET timestamping. Sample spacing matches actual
        // arrival spacing, so engine interp speed matches peer's real ground
        // speed regardless of sender frame-rate variance or network jitter.
        // Discontinuities (peer-join, post-idle, scripted teleports) get
        // caught by the temporal/spatial/fresh_proxy logic in apply_net_update.
        u32 local_ts = Level().timeServer();
        // Strict-monotonic guard for same-frame packet collisions.
        if (!mon->NET.empty() && local_ts <= mon->NET.back().dwTimeStamp)
            local_ts = mon->NET.back().dwTimeStamp + 1;

        apply_net_update(mon, mask, pos, body_yaw, torso_yaw, torso_pitch, torso_roll, health, local_ts);

        // Retry lean callback install — host's spawn_peer_proxy registers the
        // dummy before its visual loads, so the register-time install no-ops.
        // Idempotent + early-return when already installed (one pointer compare).
        xrr_install_player_lean(obj);

        if (mask & (AI_FLAGS | PLAYER_SHOTS))
        {
            if (CAI_Stalker* st = smart_cast<CAI_Stalker*>(mon))
            {
                // When only PLAYER_SHOTS is set (flags unchanged this tick, so AI_FLAGS
                // was suppressed by delta compression), flags=0 was never read from the
                // wire. Pass the last-known flags so edge detection in apply_firing_state
                // stays coherent — otherwise every shot tick with no AI_FLAGS looks like
                // a FLAG_FIRING falling edge, triggering CMD_STOP per shot (the twitching).
                u8 eff_flags = (mask & AI_FLAGS)
                    ? flags
                    : (mgr->m_mirror_last_flags.count(client_id)
                        ? mgr->m_mirror_last_flags.at(client_id) : u8(0));
                Msg("[xrRazom][fire-recv] mask=0x%04x wire_flags=0x%02x eff=0x%02x delta=%u id=%u",
                    (unsigned)mask, (unsigned)flags, (unsigned)eff_flags, (unsigned)shot_delta, client_id);
                apply_stalker_flags(mgr, st, eff_flags, slot, vtier, client_id, host_id_for_apply, shot_delta);
            }
        }

        // Host relays to other peers (peer-only path doesn't relay).
        if (mgr->is_host())
            mgr->relay_player_state_to_all_except(sender, raw);

        // Peer-side: on first PLAYER_STATE received from host, send our own
        // full state back reliably. The fact that we received this packet
        // proves host's mirror for us is registered (host's reliable
        // send_full fires right after register_player_dummy in spawn_peer_proxy),
        // so our reply will land on a ready dispatcher. Eliminates the
        // peer→host TP that was visible until the 2 s heartbeat.
        if (!mgr->is_host() && !mgr->m_player_sync.sent_initial_full_to_host)
        {
            mgr->m_player_sync.sent_initial_full_to_host = true;
            xrr_player_sync_send_full(mgr, /*to_netid (unused on peer)*/ 0);
        }

        return true;
    }
    case XrrMsgType::PLAYER_EQUIPPED:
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

        xr_string visual  (visual_sv.ptr,    visual_sv.len);
        xr_string armor   (armor_sv.ptr,     armor_sv.len);
        xr_string weapon  (weapon_sv.ptr,    weapon_sv.len);
        xr_string detector(detector_sv.ptr,  detector_sv.len);
        xr_string torch_sec(torch_sv.ptr,    torch_sv.len);

        auto* mgr = XrrNetManager::get();
        if (!mgr) return true;

        u16 client_id = mgr->player_dummy_client_id(sender_netid);
        if (client_id == u16(-1))
        {
            Msg("![xrRazom][player-sync] PLAYER_EQUIPPED: no mirror for peer=%llu", sender_netid);
            return true;
        }

        // Always call ensure_mirror_weapon — it handles slot=0 (deactivate),
        // empty section (no-op), grenade swaps, and addon-state changes uniformly.
        mgr->ensure_mirror_weapon(client_id, active_slot, weapon.c_str(), addon_state);
        mgr->ensure_mirror_detector(client_id, detector.c_str());
        mgr->ensure_mirror_torch(client_id, torch_sec.c_str(), torch_on != 0);

        // Sync fire mode so the proxy fires with the same queue size as the peer.
        // Without this, GetCurrentFireMode() on the proxy always returns the weapon's
        // default mode (full-auto for MP5), causing extra shots on the mirror when the
        // peer is in semi-auto.
        // Sync GL mode so the proxy weapon enters underbarrel mode (mag swap, fake
        // grenade attached). With it set, the proxy's natural fire path emits a
        // grenade instead of a regular bullet.
        if (CObject* obj = Level().Objects.net_Find(client_id))
        {
            if (CAI_Stalker* st_proxy = smart_cast<CAI_Stalker*>(obj))
            {
                if (CWeaponMagazined* w = smart_cast<CWeaponMagazined*>(st_proxy->inventory().ActiveItem()))
                {
                    w->SetFireMode(static_cast<int>(fire_mode_index));
                    if (CWeaponMagazinedWGrenade* gl = smart_cast<CWeaponMagazinedWGrenade*>(w))
                        gl->SetGrenadeLauncherMode(gl_mode != 0);
                }
            }
        }

        // Apply visual swap directly to the mirror proxy. Empty visual means
        // "addon-only update" — keep the current skin. Compare before swapping so
        // we don't trigger CChangeVisual when the visual is unchanged.
        if (!visual.empty())
        {
            if (CGameObject* proxy = smart_cast<CGameObject*>(Level().Objects.net_Find(client_id)))
            {
                if (proxy->cNameVisual().c_str() == nullptr ||
                    visual != proxy->cNameVisual().c_str())
                {
                    if (CScriptGameObject* sgo = proxy->lua_game_object())
                    {
                        sgo->set_visual_name(visual.c_str(), false);
                        // Visual swap rebuilds IKinematics — re-install lean callbacks.
                        xrr_install_player_lean(proxy);
                    }
                }
            }
        }

        // Host relays the original packet to other peers — addon_state byte rides along.
        if (mgr->is_host())
        {
            for (const auto& peer : mgr->get_player_manager()->peers())
            {
                if (peer.conn == sender) continue;
                SteamNetworkingSockets()->SendMessageToConnection(
                    peer.conn,
                    raw.data(), raw.size(),
                    k_nSteamNetworkingSend_Reliable,
                    nullptr);
            }
        }
        return true;
    }
    case XrrMsgType::PLAYER_GRENADE_THROW:
    {
        u64        sender_netid = rd.r_u64();
        XrrStrView section      = rd.r_str();
        float ox = rd.r_f32(), oy = rd.r_f32(), oz = rd.r_f32();
        float vx = rd.r_f32(), vy = rd.r_f32(), vz = rd.r_f32();

        auto* mgr = XrrNetManager::get();
        if (!mgr) return true;

        // Resolve dummy client_id (where the proxy stalker lives on this side).
        u16 client_id;
        if (mgr->is_host())
        {
            u32 host_id = mgr->player_dummy_host_id(sender_netid);
            if (host_id == 0)
            {
                Msg("![xrRazom][player-sync] PLAYER_GRENADE_THROW: no dummy for peer=%llu", sender_netid);
                return true;
            }
            client_id = mgr->get_local_id_by_server_id(u16(host_id));
        }
        else
        {
            client_id = mgr->player_dummy_client_id(sender_netid);
        }

        if (client_id == u16(-1))
        {
            Msg("![xrRazom][player-sync] PLAYER_GRENADE_THROW: no mirror client for peer=%llu", sender_netid);
            return true;
        }

        CObject* obj = Level().Objects.net_Find(client_id);
        CAI_Stalker* st = smart_cast<CAI_Stalker*>(obj);
        if (!st)
        {
            Msg("![xrRazom][player-sync] PLAYER_GRENADE_THROW: dummy client=%u not a stalker", client_id);
            return true;
        }

        char sec_buf[128];
        size_t sec_len = std::min(static_cast<size_t>(section.len), size_t(127));
        std::memcpy(sec_buf, section.ptr, sec_len);
        sec_buf[sec_len] = '\0';

        XrrNetManager::PendingPeerGrenade e;
        e.section      = sec_buf;
        e.pos          = Fvector{ox, oy, oz};
        e.vel          = Fvector{vx, vy, vz};
        e.lvid         = st->ai_location().level_vertex_id();
        e.gvid         = st->ai_location().game_vertex_id();
        e.entity_id    = 0;
        e.initiator_id = st->ID();   // proxy stalker — xrr_is_mirror_npc gate in CExplosive::Explode
        e.deadline_ms  = 0;
        mgr->m_pending_peer_grenades.push_back(std::move(e));

        // Drive the proxy's grenade through eThrow so the stalker torso animation
        // pipeline plays the throw motion. The proxy already has the grenade as
        // its active item via PLAYER_EQUIPPED (slot 3). Skip if the active item
        // is not a CMissile of the thrown section (e.g. quickthrow without
        // selecting the grenade slot).
        //
        // Drive the proxy's grenade through eThrow so the stalker torso animation
        // pipeline plays the throw motion. The proxy already has the grenade as
        // its active item via PLAYER_EQUIPPED (slot 3). Skip if the active item
        // is not a CMissile of the thrown section.
        //
        // Bypass SwitchState (network-event roundtrip via GE_WPN_STATE_CHANGE)
        // and call OnStateSwitch directly so the state change is immediate and
        // unconditional. SwitchState gates on Local() && !getDestroy() and the
        // event is processed asynchronously, both of which intermittently leave
        // the proxy missile stuck mid-animation across sequential throws.
        // OnStateSwitch synchronously sets state and runs the State() switch
        // (PlayHUDMotion, sounds, etc.). The torso animation selector picks up
        // the new MotionID on the next stalker animation update.
        //
        // Pre-step through eIdle to guarantee a state delta even when the
        // previous throw left us in eThrow (the proxy missile's HUD timer never
        // fires — player_hud::motion_length returns 0 with no HUD model — so
        // OnAnimationEnd never advances eThrow → eThrowEnd → eShowing → eIdle).
        // Drive the proxy's grenade through eThrow so the stalker torso animation
        // pipeline plays the throw motion. The proxy already has the grenade as
        // its active item via PLAYER_EQUIPPED (slot 3). Skip if the active item
        // is not a CMissile of the thrown section.
        //
        // Bypass SwitchState (network-event roundtrip via GE_WPN_STATE_CHANGE)
        // and call OnStateSwitch directly so the state change is immediate and
        // unconditional. SwitchState gates on Local() && !getDestroy() and the
        // event is processed asynchronously, both of which intermittently leave
        // the proxy missile stuck mid-animation across sequential throws.
        //
        // Pre-step through eIdle to guarantee a state delta and force the torso
        // animation pair inactual — stalker grenade torso animations have
        // esmStopAtEnd, so the blend stays at the end frame and the play
        // callback never fires on its own (the pair never marks itself
        // inactual). Without this, repeat throws skip the replay.
        if (CMissile* proxy_missile = smart_cast<CMissile*>(st->inventory().ActiveItem()))
        {
            pcstr proxy_sec = proxy_missile->cNameSect().c_str();
            if (proxy_sec && std::strcmp(proxy_sec, sec_buf) == 0)
            {
                u32 cur = proxy_missile->GetState();
                if (cur != CMissile::eIdle)
                    proxy_missile->OnStateSwitch(CMissile::eIdle, cur);
                proxy_missile->OnStateSwitch(CMissile::eThrow, CMissile::eIdle);
                st->animation().torso().make_inactual();
            }
        }

        // Host relays to other peers. Reliable — throw events are infrequent.
        if (mgr->is_host())
        {
            for (const auto& peer : mgr->get_player_manager()->peers())
            {
                if (peer.conn == sender) continue;
                SteamNetworkingSockets()->SendMessageToConnection(
                    peer.conn,
                    raw.data(), raw.size(),
                    k_nSteamNetworkingSend_Reliable,
                    nullptr);
            }
        }
        return true;
    }
    case XrrMsgType::PLAYER_DIED:
    {
        u64 sender_netid = rd.r_u64();

        auto* mgr = XrrNetManager::get();
        if (!mgr || !g_pGameLevel) return true;

        u16 client_id;
        if (mgr->is_host())
        {
            u32 host_id = mgr->player_dummy_host_id(sender_netid);
            if (host_id == 0)
            {
                Msg("![xrRazom][player-sync] PLAYER_DIED: no dummy for peer=%llu", sender_netid);
                return true;
            }
            client_id = mgr->get_local_id_by_server_id(u16(host_id));
        }
        else
        {
            client_id = mgr->player_dummy_client_id(sender_netid);
        }

        if (client_id == u16(-1))
        {
            Msg("![xrRazom][player-sync] PLAYER_DIED: no mirror for peer=%llu", sender_netid);
            return true;
        }

        CObject* obj = Level().Objects.net_Find(client_id);
        CCustomMonster* mon = smart_cast<CCustomMonster*>(obj);
        if (mon && mon->g_Alive())
        {
            mon->set_invulnerable_direct(false);  // bypass dummy setter guard so Die() goes through
            mon->Die(mon);
        }

        // Host relays to other peers so all clients see the ragdoll.
        if (mgr->is_host())
            mgr->relay_player_state_to_all_except(sender, raw);

        return true;
    }
    default:
        return false;
    }
}
