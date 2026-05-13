#include "stdafx.h"
#include "pch_script.h"
#include "xrr_net_rpc.h"
#include "xrr_net_manager.h"
#include "../core/xrr_buf.h"
#include "../mirror/xrr_mirror_helpers.h"
#include "../mirror/xrr_mirror_registry.h"
#include "../player/xrr_proxy_stalker.h"
#include "../player/xrr_player_sync.h"  // xrr_player_sync_send_full, xrr_player_inventory_send_now
#include "../core/xrr_lua_call.h"
#include "../player/xrr_player_lean.h"  // xrr_install_player_lean
#include "../sync/xrr_world_items.h"
#include "Level.h"
#include "ai_object_location.h"
#include "Inventory.h"
#include "ai_space.h"
#include "alife_simulator.h"
#include "alife_object_registry.h"
#include "level_graph.h"
#include "xrServer_Objects_ALife_Items.h"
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
        if (!mgr || !g_pGameLevel) return true;

        u16 client_id;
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
        CProxyStalker* proxy = smart_cast<CProxyStalker*>(obj);
        if (!proxy)
        {
            Msg("![xrRazom][player-sync] PLAYER_STATE: mirror client=%u not a CProxyStalker", client_id);
            return true;
        }
        if (!proxy->g_Alive()) return true;

        if (!mgr->friendly_fire())
            proxy->invulnerable(true);

        u32 local_ts = Level().timeServer();
        if (!proxy->NET.empty() && local_ts <= proxy->NET.back().dwTimeStamp)
            local_ts = proxy->NET.back().dwTimeStamp + 1;

        apply_net_update(proxy, mask, pos, body_yaw, torso_yaw, torso_pitch, torso_roll, health, local_ts);

        xrr_install_player_lean(obj);

        if (mask & (AI_FLAGS | PLAYER_SHOTS))
        {
            // When only PLAYER_SHOTS is set (flags unchanged, AI_FLAGS suppressed by
            // delta compression), flags=0 was never read from the wire. Use the proxy's
            // last-known flags so edge detection stays coherent.
            u8 eff_flags = (mask & AI_FLAGS) ? flags : proxy->last_fire_flags();
            Msg("[xrRazom][fire-recv] mask=0x%04x wire_flags=0x%02x eff=0x%02x delta=%u id=%u",
                (unsigned)mask, (unsigned)flags, (unsigned)eff_flags, (unsigned)shot_delta, client_id);
            proxy->apply_flags(eff_flags, slot, vtier, shot_delta);
        }

        // Host relays to other peers (peer-only path doesn't relay).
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

        u32 peer_money = 0;
        if (rd.end - rd.p >= 4)
            peer_money = rd.r_u32();

        xr_string helmet;
        if (rd.good())
        {
            XrrStrView helmet_sv = rd.r_str();
            helmet.assign(helmet_sv.ptr, helmet_sv.len);
        }

        xr_string visual  (visual_sv.ptr,    visual_sv.len);
        xr_string armor   (armor_sv.ptr,     armor_sv.len);
        xr_string weapon  (weapon_sv.ptr,    weapon_sv.len);
        xr_string detector(detector_sv.ptr,  detector_sv.len);
        xr_string torch_sec(torch_sv.ptr,    torch_sv.len);

        auto* mgr = XrrNetManager::get();
        if (!mgr || !g_pGameLevel) return true;

        u16 client_id = mgr->player_dummy_client_id(sender_netid);
        if (client_id != u16(-1))
        {
            if (CObject* obj = Level().Objects.net_Find(client_id))
            {
                if (CProxyStalker* proxy = smart_cast<CProxyStalker*>(obj))
                    proxy->apply_equipped(visual.c_str(), weapon.c_str(), active_slot,
                                          addon_state, fire_mode_index, gl_mode,
                                          detector.c_str(), torch_sec.c_str(), torch_on);
            }
            else
            {
                mgr->mirrors().defer_player_equipped(sender_netid,
                    torch_sec.c_str(), torch_on, detector.c_str(),
                    addon_state, fire_mode_index, gl_mode);
            }
        }
        else if (!mgr->is_host())
        {
            // Player dummy mapping not registered yet (same tick as
            // ALIFE_ONLINE_BULK). Defer by netid for PendingMirrorSetup.
            mgr->mirrors().defer_player_equipped(sender_netid,
                torch_sec.c_str(), torch_on, detector.c_str(),
                addon_state, fire_mode_index, gl_mode);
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

            xr_string nick = mgr->get_player_manager()->peer_nickname(sender_netid);
            mgr->peer_db().capture_player_equipped(nick.c_str(),
                visual.c_str(), armor.c_str(), helmet.c_str(),
                detector.c_str(), torch_sec.c_str(), weapon.c_str(),
                active_slot, addon_state, static_cast<s8>(fire_mode_index),
                gl_mode, peer_money);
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
        if (!mgr || !g_pGameLevel) return true;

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
        CProxyStalker* proxy = smart_cast<CProxyStalker*>(obj);
        if (!proxy)
        {
            Msg("![xrRazom][player-sync] PLAYER_GRENADE_THROW: dummy client=%u not a CProxyStalker", client_id);
            return true;
        }

        char sec_buf[128];
        size_t sec_len = std::min(static_cast<size_t>(section.len), size_t(127));
        std::memcpy(sec_buf, section.ptr, sec_len);
        sec_buf[sec_len] = '\0';

        proxy->apply_grenade_throw(sec_buf, Fvector{ox, oy, oz}, Fvector{vx, vy, vz});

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
        if (CProxyStalker* proxy = smart_cast<CProxyStalker*>(obj))
            proxy->apply_death();

        // Host relays to other peers so all clients see the ragdoll.
        if (mgr->is_host())
            mgr->relay_player_state_to_all_except(sender, raw);

        return true;
    }
    case XrrMsgType::PLAYER_ITEM_DROP:
    {
        XrrStrView section_sv = rd.r_str();
        float x = rd.r_f32(), y = rd.r_f32(), z = rd.r_f32();
        u32   lvid      = rd.r_u32();
        u16   gvid      = rd.r_u16();
        float condition  = rd.r_f32();

        char sec_buf[128];
        size_t sec_len = std::min(static_cast<size_t>(section_sv.len), size_t(127));
        std::memcpy(sec_buf, section_sv.ptr, sec_len);
        sec_buf[sec_len] = '\0';

        CALifeSimulator* alife = const_cast<CALifeSimulator*>(ai().get_alife());
        if (alife)
        {
            Fvector pos{x, y, z};

            CSE_Abstract* se = alife->spawn_item(sec_buf, pos, lvid, gvid, u16(-1));
            if (se)
            {
                CSE_ALifeInventoryItem* inv = smart_cast<CSE_ALifeInventoryItem*>(se);
                if (inv)
                    inv->m_fCondition = condition;

                // Suppress WORLD_ITEM_SPAWN echo to the dropping peer — they
                // already have the item locally. The world-item online hook will
                // broadcast SPAWN to all OTHER peers automatically.
                xrr_suppress_world_item(se->ID, static_cast<u32>(sender));
            }
        }

        if (auto* mgr = XrrNetManager::get())
        {
            xr_string nick = mgr->get_player_manager()->peer_nickname_by_conn(sender);
            if (!nick.empty())
                mgr->peer_db().on_item_dropped(nick.c_str(), sec_buf);
        }
        return true;
    }
    case XrrMsgType::PLAYER_ITEM_PICKUP:
    {
        XrrStrView section_sv = rd.r_str();
        float x = rd.r_f32(), y = rd.r_f32(), z = rd.r_f32();
        u32 host_item_id = rd.r_u32();

        CALifeSimulator* alife = const_cast<CALifeSimulator*>(ai().get_alife());
        if (alife)
        {
            char sec_buf[128];
            size_t sec_len = std::min(static_cast<size_t>(section_sv.len), size_t(127));
            std::memcpy(sec_buf, section_sv.ptr, sec_len);
            sec_buf[sec_len] = '\0';

            CSE_ALifeDynamicObject* best = nullptr;

            // Fast path: peer sent the host-side alife ID from world-item tracking.
            if (host_item_id != 0)
            {
                CSE_Abstract* se = ai().alife().objects().object(host_item_id, true);
                if (se)
                    best = smart_cast<CSE_ALifeDynamicObject*>(se);
            }

            // Fallback: section + position scan (host pickup, or ID not available).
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
            }

            if (best)
            {
                float item_condition = 1.f;
                CSE_ALifeInventoryItem* inv_item = smart_cast<CSE_ALifeInventoryItem*>(best);
                if (inv_item)
                    item_condition = inv_item->m_fCondition;

                if (auto* mgr = XrrNetManager::get())
                {
                    xr_string nick = mgr->get_player_manager()->peer_nickname_by_conn(sender);
                    if (!nick.empty())
                        mgr->peer_db().on_item_picked_up(nick.c_str(), sec_buf, item_condition);
                }

                xrr_suppress_world_item(best->ID, static_cast<u32>(sender));

                if (best->m_bOnline)
                {
                    NET_Packet packet;
                    packet.w_begin(M_EVENT);
                    packet.w_u32(Level().timeServer());
                    packet.w_u16(GE_DESTROY);
                    packet.w_u16(best->ID);
                    Level().Send(packet, net_flags(TRUE, TRUE));
                }
                else
                {
                    alife->release(best, true);
                }
            }
        }
        return true;
    }
    case XrrMsgType::PLAYER_INVENTORY:
    {
        u32 money      = rd.r_u32();
        u16 item_count = rd.r_u16();
        xr_vector<PeerInventoryItem> items;
        items.reserve(item_count);
        for (u16 i = 0; i < item_count && rd.good(); ++i)
        {
            PeerInventoryItem item;
            XrrStrView sec = rd.r_str();
            item.section.assign(sec.ptr, sec.len);
            item.count        = rd.r_u16();
            item.condition    = rd.r_f32();
            item.ammo_elapsed = rd.r_u16();
            item.addon_state  = rd.r_u8();
            item.slot         = rd.r_u8();
            item.place        = rd.r_u8();
            u8 upg_count = rd.good() ? rd.r_u8() : 0;
            for (u8 ui = 0; ui < upg_count && rd.good(); ++ui)
            {
                XrrStrView sv = rd.r_str();
                item.upgrades.emplace_back(sv.ptr, sv.len);
            }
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
        return true;
    }
    case XrrMsgType::REQUEST_INVENTORY:
    {
        if (auto* mgr = XrrNetManager::get())
        {
            if (!mgr->is_host())
                xrr_player_inventory_send_now(mgr);
        }
        return true;
    }
    case XrrMsgType::INVENTORY_RESTORE:
    {
        Msg("[xrRazom] INVENTORY_RESTORE received (deprecated — ignored)");
        return true;
    }
    case XrrMsgType::PLAYER_QUICKSLOTS:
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
        return true;
    }
    case XrrMsgType::PEER_ANIM:
    {
        u64        sender_netid = rd.r_u64();
        XrrStrView motion      = rd.r_str();
        u8         flags        = rd.r_u8();
        float      duration     = rd.r_f32();
        XrrStrView sound        = rd.r_str();
        XrrStrView item_sv     = rd.r_str();

        auto* mgr = XrrNetManager::get();
        if (!mgr || !g_pGameLevel) return true;

        u16 client_id;
        if (mgr->is_host())
        {
            u32 host_id = mgr->player_dummy_host_id(sender_netid);
            if (host_id == 0)
            {
                Msg("![xrRazom][player-sync] PEER_ANIM: no dummy for peer=%llu", sender_netid);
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
            Msg("![xrRazom][player-sync] PEER_ANIM: no mirror client for peer=%llu", sender_netid);
            return true;
        }

        CObject* obj = Level().Objects.net_Find(client_id);
        CProxyStalker* proxy = smart_cast<CProxyStalker*>(obj);
        if (!proxy || !proxy->g_Alive()) return true;

        char motion_buf[128];
        size_t motion_len = std::min(static_cast<size_t>(motion.len), size_t(127));
        std::memcpy(motion_buf, motion.ptr, motion_len);
        motion_buf[motion_len] = '\0';

        char item_buf[128] = {};
        size_t item_len = std::min(static_cast<size_t>(item_sv.len), size_t(127));
        std::memcpy(item_buf, item_sv.ptr, item_len);

        proxy->play_peer_anim(motion_buf, flags, duration, item_buf);

        if (sound.len > 0)
        {
            lua_pushlstring(L, sound.ptr, sound.len);
            Fvector p = proxy->Position();
            lua_createtable(L, 0, 3);
            lua_pushnumber(L, p.x); lua_setfield(L, -2, "x");
            lua_pushnumber(L, p.y); lua_setfield(L, -2, "y");
            lua_pushnumber(L, p.z); lua_setfield(L, -2, "z");
            lua_pushnumber(L, proxy->ID());
            xrr_lua_call_safe(L, "OnPlaySound", 3);
        }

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
