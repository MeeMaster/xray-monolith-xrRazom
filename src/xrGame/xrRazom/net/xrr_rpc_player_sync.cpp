#include "stdafx.h"
#include "pch_script.h"
#include "xrr_net_rpc.h"
#include "xrr_net_manager.h"
#include "../core/xrr_buf.h"
#include "../sync/xrr_mirror_apply.h"
#include "../sync/xrr_mirror_helpers.h"
#include "Level.h"
#include "ai/stalker/ai_stalker.h"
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
        float body_yaw = 0, torso_yaw = 0, torso_pitch = 0;
        float health = 0, radiation = 0;
        u8 flags = 0, slot = 0, vtier = 0;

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

        // Per-mirror logical sample clock with a forward jitter buffer.
        //
        // The engine's NET interpolator renders at (Level().timeServer() -
        // NET_Latency, NET_Latency = 50 ms) and brackets the render pointer
        // between two samples. Stamping each sample at receive-time means
        // arrival jitter directly becomes interpolation jitter — visibly
        // stuttery motion. Instead, advance each new sample's timestamp by
        // exactly the sender's send period (XRR_PLAYER_SYNC_PERIOD_MS) from
        // the previous sample, anchored slightly in the future relative to
        // current receive-time. This:
        //   1. Spaces samples evenly so linear interp produces constant-velocity
        //      motion between updates.
        //   2. Keeps a JITTER_BUFFER_MS-sized window of samples ahead of the
        //      render pointer so brief network hiccups don't starve the
        //      interpolator into extrapolation.
        // Snap-to-target on large drift handles pause/resume and packet bursts.
        static const u32 JITTER_BUFFER_MS = 60;   // future anchor; ≥ NET_Latency works
        static const u32 RESYNC_THRESH_MS = 200;  // re-anchor if drift exceeds this

        const u32 local_now = Level().timeServer();
        const u32 target    = local_now + JITTER_BUFFER_MS;

        u32 local_ts;
        if (mon->NET.empty())
        {
            local_ts = target;
        }
        else
        {
            const u32 prev = mon->NET.back().dwTimeStamp;
            local_ts = prev + XRR_PLAYER_SYNC_PERIOD_MS;
            // Re-anchor if the logical clock has drifted out of the window
            // around target (paused, dropped run of packets, sender burst).
            if (local_ts + RESYNC_THRESH_MS < target ||
                local_ts > target + RESYNC_THRESH_MS)
                local_ts = target;
        }

        apply_net_update(mon, mask, pos, body_yaw, torso_yaw, torso_pitch, health, local_ts);

        if (mask & AI_FLAGS)
        {
            if (CAI_Stalker* st = smart_cast<CAI_Stalker*>(mon))
                apply_stalker_flags(mgr, st, flags, slot, vtier, client_id, host_id_for_apply);
        }

        // Host relays to other peers (peer-only path doesn't relay).
        if (mgr->is_host())
            mgr->relay_player_state_to_all_except(sender, raw);

        return true;
    }
    case XrrMsgType::PLAYER_EQUIPPED:
    {
        u64        sender_netid = rd.r_u64();
        XrrStrView visual_sv    = rd.r_str();
        XrrStrView armor_sv     = rd.r_str();
        XrrStrView weapon_sv    = rd.r_str();
        u8         active_slot  = rd.r_u8();
        u8         addon_state  = rd.r_u8();

        xr_string visual(visual_sv.ptr, visual_sv.len);
        xr_string armor (armor_sv.ptr,  armor_sv.len);
        xr_string weapon(weapon_sv.ptr, weapon_sv.len);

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
                        sgo->set_visual_name(visual.c_str(), false);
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
    default:
        return false;
    }
}
