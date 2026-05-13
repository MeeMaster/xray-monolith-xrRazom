#include "stdafx.h"
#include "pch_script.h"
#include "xrr_net_manager.h"
#include "../core/xrr_buf.h"
#include "../core/xrr_lua_call.h"
#include "../sync/xrr_join_sync.h"
#include "../sync/xrr_container_sync.h"
#include "../sync/xrr_world_items.h"
#include "Level.h"
#include "ai_space.h"
#include "alife_simulator.h"
#include "alife_time_manager.h"
#include "inventory_item.h"
#include "WeaponAmmo.h"
#include "PhysicsShellHolder.h"
#include "ai_object_location.h"
#include <steam/isteamnetworkingsockets.h>
#include "InventoryBox.h"
#include "InventoryOwner.h"
#include "Inventory.h"
#include "eatable_item.h"
#include "../../xrEngine/xr_object_list.h"
#include "../sync/xrr_pda_sync.h"

// ── Internal send helpers ─────────────────────────────────────────────────────

void XrrNetManager::send_rpc_all(XrrMsgType type, const xr_vector<u8>& payload)
{
    if (m_players.peers().empty()) return;
    xr_vector<HSteamNetConnection> conns;
    conns.reserve(m_players.peers().size());
    for (const auto& p : m_players.peers())
        if (m_players.is_ready(p.netid))
            conns.push_back(p.conn);
    if (conns.empty()) return;
    m_rpc.broadcast_reliable(conns, type, payload);
}

void XrrNetManager::send_rpc_all_unreliable(XrrMsgType type, const xr_vector<u8>& payload)
{
    if (m_players.peers().empty()) return;
    xr_vector<HSteamNetConnection> conns;
    conns.reserve(m_players.peers().size());
    for (const auto& p : m_players.peers())
        if (m_players.is_ready(p.netid))
            conns.push_back(p.conn);
    if (conns.empty()) return;
    m_rpc.broadcast_unreliable(conns, type, payload);
}

void XrrNetManager::send_rpc_to(u64 netid, XrrMsgType type, const xr_vector<u8>& payload)
{
    for (const auto& p : m_players.peers())
    {
        if (p.netid == netid)
        {
            m_rpc.send_reliable(p.conn, type, payload);
            return;
        }
    }
}

void XrrNetManager::send_rpc_to_conn(HSteamNetConnection conn, XrrMsgType type, const xr_vector<u8>& payload)
{
    m_rpc.send_reliable(conn, type, payload);
}

// ── NPC_HIT_PEER: host relays NPC hit on player proxy → owning peer ──────────

u64 XrrNetManager::player_dummy_peer_netid(u32 host_id) const
{
    for (const auto& kv : m_netid_to_dummy_host_id)
        if (kv.second == host_id) return kv.first;
    return 0;
}

void XrrNetManager::relay_npc_hit_to_peer(u32 attacker_host_id, u32 proxy_host_id,
                                           float power, Fvector dir,
                                           u16 bone_id, u8 hit_type, float impulse)
{
    u64 peer_netid = player_dummy_peer_netid(proxy_host_id);
    if (peer_netid == 0) return;

    XrrWriter w;
    w.w_u32(attacker_host_id);
    w.w_f32(power);
    w.w_f32(dir.x); w.w_f32(dir.y); w.w_f32(dir.z);
    w.w_u16(bone_id);
    w.w_u8(hit_type);
    w.w_f32(impulse);
    send_rpc_to(peer_netid, XrrMsgType::NPC_HIT_PEER, w.buf);
}

// ── Outbound: game events ─────────────────────────────────────────────────────

void XrrNetManager::send_peer_anim(pcstr motion, u8 flags, float duration, pcstr sound, pcstr item_section)
{
    XrrWriter w;
    w.w_u64(get_my_snetid());
    w.w_str(motion);
    w.w_u8(flags);
    w.w_f32(duration);
    w.w_str(sound ? sound : "");
    w.w_str(item_section ? item_section : "");
    if (m_is_host)
        send_rpc_all(XrrMsgType::PEER_ANIM, w.buf);
    else
        send_to_host_reliable(XrrMsgType::PEER_ANIM, w.buf);
}

void XrrNetManager::rpc_peer_anim(pcstr motion, float duration, pcstr sound)
{
    send_peer_anim(motion, 0x01u | 0x02u, duration, sound, "");
}

void XrrNetManager::rpc_peer_anim_loop(pcstr motion, float duration, pcstr sound)
{
    send_peer_anim(motion, 0x01u | 0x02u | 0x04u, duration, sound, "");
}

void XrrNetManager::rpc_peer_anim_item(pcstr motion, float duration, pcstr sound, pcstr item)
{
    send_peer_anim(motion, 0x01u | 0x02u, duration, sound, item);
}

void XrrNetManager::rpc_peer_anim_loop_item(pcstr motion, float duration, pcstr sound, pcstr item)
{
    send_peer_anim(motion, 0x01u | 0x02u | 0x04u, duration, sound, item);
}

void XrrNetManager::rpc_peer_anim_cancel()
{
    send_peer_anim("", 0x08u, 0.f, "", "");
}

void XrrNetManager::rpc_interact(u16 obj_id, u8 type, bool state)
{
    XrrWriter w;
    w.w_u32(obj_id);
    w.w_u8(type);
    w.w_bool(state);
    if (m_is_host)
        send_rpc_all(XrrMsgType::INTERACT, w.buf);
    else
        send_to_host_reliable(XrrMsgType::INTERACT, w.buf);
}

void XrrNetManager::rpc_get_task(pcstr task, u32 giver_id, u16 stage, u32 target_id)
{
    XrrWriter w;
    w.w_u64(get_my_snetid());
    w.w_str(task);
    w.w_u32(giver_id);
    w.w_u16(stage);
    w.w_u8(0);  // state=0 means "in progress / newly acquired"
    w.w_u32(target_id);  // host's current_target; 0 = no target
    XrrJoinSync::write_task_shadow_meta(w, target_id);
    send_rpc_all(XrrMsgType::TASK_UPDATE, w.buf);
}

void XrrNetManager::rpc_forced_task_state(pcstr task_id, u8 state)
{
    XrrWriter w;
    w.w_u64(get_my_snetid());
    w.w_str(task_id);
    w.w_u8(state);
    send_rpc_all(XrrMsgType::FORCED_TASK, w.buf);
}

void XrrNetManager::rpc_quest_spawner(u16 se_id)
{
    XrrWriter w;
    w.w_u32(se_id);
    if (!m_is_host && m_client.is_connected())
        m_rpc.send_reliable(m_client.connection(), XrrMsgType::QUEST_SPAWN, w.buf);
}

void XrrNetManager::rpc_entity_spawned(u16 se_id, u64 netid)
{
    XrrWriter w;
    w.w_u32(se_id);
    if (netid != 0)
        send_rpc_to(netid, XrrMsgType::ENTITY_SPAWNED, w.buf);
    else
        send_rpc_all(XrrMsgType::ENTITY_SPAWNED, w.buf);
}

void XrrNetManager::rpc_emission_psy(bool is_psy, bool active)
{
    XrrWriter w;
    w.w_bool(is_psy);
    w.w_bool(active);
    send_rpc_all(XrrMsgType::EMISSION, w.buf);
}

void XrrNetManager::rpc_anomaly_zones_sync()
{
    if (!m_is_host || !m_L || m_players.peers().empty()) return;

    lua_getglobal(m_L, "xrr_collect_anomaly_zone_states");
    if (!lua_isfunction(m_L, -1)) { lua_pop(m_L, 1); return; }
    if (!xrr_lua_pcall(m_L, 0, 1, "rpc_anomaly_zones_sync: xrr_collect_anomaly_zone_states()"))
        return;
    if (!lua_istable(m_L, -1)) { lua_pop(m_L, 1); return; }

    int idx = 1;

    lua_rawgeti(m_L, -1, idx++);
    const u16 zone_count = static_cast<u16>(lua_tointeger(m_L, -1));
    lua_pop(m_L, 1);

    XrrWriter w;
    w.w_u16(zone_count);

    for (u16 i = 0; i < zone_count; ++i)
    {
        lua_rawgeti(m_L, -1, idx++);
        w.w_u16(static_cast<u16>(lua_tointeger(m_L, -1)));
        lua_pop(m_L, 1);

        lua_rawgeti(m_L, -1, idx++);
        w.w_u8(static_cast<u8>(lua_tointeger(m_L, -1)));
        lua_pop(m_L, 1);
    }

    lua_rawgeti(m_L, -1, idx++);
    const u16 dyn_count = static_cast<u16>(lua_tointeger(m_L, -1));
    lua_pop(m_L, 1);

    w.w_u16(dyn_count);

    for (u16 i = 0; i < dyn_count; ++i)
    {
        lua_rawgeti(m_L, -1, idx++);
        const char* sec = lua_tostring(m_L, -1);
        w.w_str(sec ? sec : "");
        lua_pop(m_L, 1);

        lua_rawgeti(m_L, -1, idx++); w.w_f32(static_cast<float>(lua_tonumber(m_L, -1))); lua_pop(m_L, 1);
        lua_rawgeti(m_L, -1, idx++); w.w_f32(static_cast<float>(lua_tonumber(m_L, -1))); lua_pop(m_L, 1);
        lua_rawgeti(m_L, -1, idx++); w.w_f32(static_cast<float>(lua_tonumber(m_L, -1))); lua_pop(m_L, 1);
        lua_rawgeti(m_L, -1, idx++); w.w_u32(static_cast<u32>(lua_tointeger(m_L, -1))); lua_pop(m_L, 1);
        lua_rawgeti(m_L, -1, idx++); w.w_u16(static_cast<u16>(lua_tointeger(m_L, -1))); lua_pop(m_L, 1);
        lua_rawgeti(m_L, -1, idx++); w.w_u8(static_cast<u8>(lua_tointeger(m_L, -1)));   lua_pop(m_L, 1);
    }

    lua_pop(m_L, 1);  // result table

    send_rpc_all(XrrMsgType::ANOMALY_ZONES_SYNC, w.buf);
    Msg("[xrRazom] AnomalyZonesSync broadcast: %d zones, %d dyn", zone_count, dyn_count);
}

void XrrNetManager::rpc_artifact_paths_sync()
{
    if (!m_is_host || !m_L || m_players.peers().empty()) return;

    lua_getglobal(m_L, "xrr_collect_artifact_paths");
    if (!lua_isfunction(m_L, -1)) { lua_pop(m_L, 1); return; }
    if (!xrr_lua_pcall(m_L, 0, 1, "rpc_artifact_paths_sync: xrr_collect_artifact_paths()"))
        return;
    if (!lua_istable(m_L, -1)) { lua_pop(m_L, 1); return; }

    int idx = 1;

    lua_rawgeti(m_L, -1, idx++);
    const u16 count = static_cast<u16>(lua_tointeger(m_L, -1));
    lua_pop(m_L, 1);

    XrrWriter w;
    w.w_u16(count);

    for (u16 i = 0; i < count; ++i)
    {
        lua_rawgeti(m_L, -1, idx++);
        w.w_u32(static_cast<u32>(lua_tointeger(m_L, -1)));
        lua_pop(m_L, 1);

        lua_rawgeti(m_L, -1, idx++);
        const char* path = lua_tostring(m_L, -1);
        w.w_str(path ? path : "");
        lua_pop(m_L, 1);

        lua_rawgeti(m_L, -1, idx++);
        w.w_u16(static_cast<u16>(lua_tointeger(m_L, -1)));
        lua_pop(m_L, 1);

        lua_rawgeti(m_L, -1, idx++);
        w.w_f32(static_cast<float>(lua_tonumber(m_L, -1)));
        lua_pop(m_L, 1);

        lua_rawgeti(m_L, -1, idx++);
        w.w_f32(static_cast<float>(lua_tonumber(m_L, -1)));
        lua_pop(m_L, 1);
    }

    lua_pop(m_L, 1);  // result table

    send_rpc_all(XrrMsgType::JOIN_ARTIFACT_PATHS, w.buf);
}

void XrrNetManager::rpc_custom_sound(pcstr name, const Fvector& pos, u16 se_id)
{
    XrrWriter w;
    w.w_str(name);
    w.w_f32(pos.x);
    w.w_f32(pos.y);
    w.w_f32(pos.z);
    w.w_u32(se_id);
    send_rpc_all(XrrMsgType::SOUND, w.buf);
}

void XrrNetManager::rpc_time_changed()
{
    const CALifeSimulator* alife = ai().get_alife();
    if (!alife) return;

    XrrWriter w;
    w.w_u64(alife->time_manager().game_time());
    w.w_f32(alife->time_manager().time_factor());
    send_rpc_all(XrrMsgType::TIME_SYNC, w.buf);
}

void XrrNetManager::rpc_weather_changed(bool changed)
{
    LPCSTR weather_name = *g_pGamePersistent->Environment().GetWeather();
    XrrWriter w;
    w.w_bool(changed);
    w.w_str(weather_name ? weather_name : "");
    send_rpc_all(XrrMsgType::WEATHER_SYNC, w.buf);
}

void XrrNetManager::rpc_info_portion(pcstr name)
{
    if (!m_is_host || m_players.peers().empty()) return;
    if (!name || !*name) return;
    for (const auto& b : m_blocked_info_portions)
        if (b == name) return;
    XrrWriter w;
    w.w_u16(1);
    w.w_str(name);
    send_rpc_all(XrrMsgType::JOIN_INFO_PORTIONS, w.buf);
}

void xrr_on_actor_info_portion(const char* info_id)
{
    if (auto* mgr = XrrNetManager::get())
        mgr->rpc_info_portion(info_id);
}

void XrrNetManager::rpc_player_item_drop(pcstr section, float x, float y, float z,
                                          u32 lvid, u16 gvid, float condition)
{
    XrrWriter w;
    w.w_str(section);
    w.w_f32(x); w.w_f32(y); w.w_f32(z);
    w.w_u32(lvid);
    w.w_u16(gvid);
    w.w_f32(condition);
    if (m_is_host)
        send_rpc_all(XrrMsgType::PLAYER_ITEM_DROP, w.buf);
    else
        send_to_host_reliable(XrrMsgType::PLAYER_ITEM_DROP, w.buf);
}

void XrrNetManager::rpc_player_item_pickup(pcstr section, float x, float y, float z,
                                            u32 host_item_id)
{
    XrrWriter w;
    w.w_str(section);
    w.w_f32(x); w.w_f32(y); w.w_f32(z);
    w.w_u32(host_item_id);
    if (m_is_host)
        send_rpc_all(XrrMsgType::PLAYER_ITEM_PICKUP, w.buf);
    else
        send_to_host_reliable(XrrMsgType::PLAYER_ITEM_PICKUP, w.buf);
}

void XrrNetManager::request_entity_despawn(u16 se_id)
{
    XrrWriter w;
    w.w_u32(se_id);
    if (!m_is_host && m_client.is_connected())
        m_rpc.send_reliable(m_client.connection(), XrrMsgType::DESPAWN_REQUEST, w.buf);
}

// ── MAP_SPOT_DELTA (host → peers) ────────────────────────────────────────────

// Action codes — kept in sync with handle_map_spot_delta in xrr_net_rpc.cpp.
namespace {
    constexpr u8 ACT_ROLE_ADD       = 0x01;
    constexpr u8 ACT_ROLE_REMOVE    = 0x02;
    constexpr u8 ACT_FACTION_ADD     = 0x03;
    constexpr u8 ACT_FACTION_REMOVE  = 0x04;
    constexpr u8 ACT_STERRAIN_ADD    = 0x05;
    constexpr u8 ACT_STERRAIN_REMOVE = 0x06;
    constexpr u8 ACT_STASH_ADD       = 0x07;
    constexpr u8 ACT_STASH_REMOVE    = 0x08;
}

void XrrNetManager::send_map_spot_role_add(u32 server_id, pcstr spot_type)
{
    if (!m_is_host || m_players.peers().empty()) return;
    Msg("[xrRazom][PDA] send ROLE_ADD srv=%u spot=%s", server_id, spot_type ? spot_type : "");
    XrrWriter w;
    w.w_u8(ACT_ROLE_ADD);
    w.w_u32(server_id);
    w.w_str(spot_type ? spot_type : "");
    send_rpc_all(XrrMsgType::MAP_SPOT_DELTA, w.buf);
}

void XrrNetManager::send_map_spot_role_remove(u32 server_id, pcstr spot_type)
{
    if (!m_is_host || m_players.peers().empty()) return;
    Msg("[xrRazom][PDA] send ROLE_REMOVE srv=%u spot=%s", server_id, spot_type ? spot_type : "");
    XrrWriter w;
    w.w_u8(ACT_ROLE_REMOVE);
    w.w_u32(server_id);
    w.w_str(spot_type ? spot_type : "");
    send_rpc_all(XrrMsgType::MAP_SPOT_DELTA, w.buf);
}

void XrrNetManager::send_map_spot_faction_add(u32 squad_srv, u32 commander_srv, u8 faction_id)
{
    if (!m_is_host || m_players.peers().empty()) return;
    Msg("[xrRazom][PDA] send FACTION_ADD squad=%u comm=%u fac=%u", squad_srv, commander_srv, faction_id);
    XrrWriter w;
    w.w_u8(ACT_FACTION_ADD);
    w.w_u32(squad_srv);
    w.w_u32(commander_srv);
    w.w_u8(faction_id);
    send_rpc_all(XrrMsgType::MAP_SPOT_DELTA, w.buf);
}

void XrrNetManager::send_map_spot_faction_remove(u32 squad_srv)
{
    if (!m_is_host || m_players.peers().empty()) return;
    Msg("[xrRazom][PDA] send FACTION_REMOVE squad=%u", squad_srv);
    XrrWriter w;
    w.w_u8(ACT_FACTION_REMOVE);
    w.w_u32(squad_srv);
    send_rpc_all(XrrMsgType::MAP_SPOT_DELTA, w.buf);
}

void XrrNetManager::send_map_spot_sterrain_add(u32 server_id, pcstr spot_type)
{
    if (!m_is_host || m_players.peers().empty()) return;
    Msg("[xrRazom][PDA] send STERRAIN_ADD srv=%u spot=%s", server_id, spot_type ? spot_type : "");
    XrrWriter w;
    w.w_u8(ACT_STERRAIN_ADD);
    w.w_u32(server_id);
    w.w_str(spot_type ? spot_type : "");
    send_rpc_all(XrrMsgType::MAP_SPOT_DELTA, w.buf);
}

void XrrNetManager::send_map_spot_sterrain_remove(u32 server_id, pcstr spot_type)
{
    if (!m_is_host || m_players.peers().empty()) return;
    Msg("[xrRazom][PDA] send STERRAIN_REMOVE srv=%u spot=%s", server_id, spot_type ? spot_type : "");
    XrrWriter w;
    w.w_u8(ACT_STERRAIN_REMOVE);
    w.w_u32(server_id);
    w.w_str(spot_type ? spot_type : "");
    send_rpc_all(XrrMsgType::MAP_SPOT_DELTA, w.buf);
}

// Stash spots — full mirror→direct→shadow chain. ADD carries section + pos
// so peer can spawn an offline shadow when neither mirror nor direct lookup
// resolves on its independent alife (e.g. cross-level stashes).
void XrrNetManager::send_map_spot_stash_add(u32 server_id, pcstr spot_type, pcstr section,
                                            float x, float y, float z, u32 lvid, u16 gvid,
                                            pcstr hint)
{
    if (!m_is_host || m_players.peers().empty()) return;
    Msg("[xrRazom][PDA] send STASH_ADD srv=%u spot=%s section=%s hint=%s",
        server_id, spot_type ? spot_type : "", section ? section : "", hint ? hint : "");
    XrrWriter w;
    w.w_u8(ACT_STASH_ADD);
    w.w_u32(server_id);
    w.w_str(spot_type ? spot_type : "");
    w.w_str(section ? section : "");
    w.w_f32(x);
    w.w_f32(y);
    w.w_f32(z);
    w.w_u32(lvid);
    w.w_u16(gvid);
    w.w_str(hint ? hint : "");
    send_rpc_all(XrrMsgType::MAP_SPOT_DELTA, w.buf);
}

void XrrNetManager::send_map_spot_stash_remove(u32 server_id, pcstr spot_type, pcstr item_section)
{
    if (!m_is_host || m_players.peers().empty()) return;
    Msg("[xrRazom][PDA] send STASH_REMOVE srv=%u spot=%s item=%s",
        server_id, spot_type ? spot_type : "", item_section ? item_section : "");
    XrrWriter w;
    w.w_u8(ACT_STASH_REMOVE);
    w.w_u32(server_id);
    w.w_str(spot_type ? spot_type : "");
    w.w_str(item_section ? item_section : "");
    send_rpc_all(XrrMsgType::MAP_SPOT_DELTA, w.buf);
}

void XrrNetManager::send_peer_stash_remove(u32 host_id, pcstr spot_type)
{
    if (m_is_host) return;
    Msg("[xrRazom][PDA] send PEER_STASH_REMOVE host_id=%u spot=%s", host_id, spot_type ? spot_type : "");
    XrrWriter w;
    w.w_u8(ACT_STASH_REMOVE);
    w.w_u32(host_id);
    w.w_str(spot_type ? spot_type : "");
    w.w_str("");
    send_to_host_reliable(XrrMsgType::MAP_SPOT_DELTA, w.buf);
}

// Peer-only: forward a deploy request to the host. The vanilla deploy flow
// on peer can't create the alife item (alife():create is blocked), so we
// redirect. Host's OnPeerStashDeploy creates the alife item + places
// `spot_type` on it; host wrapper broadcasts STASH_ADD back to all peers.
// Used for backpack stashes ("treasure"), tents/sleepbags
// ("ui_pda2_actor_sleep_location"), and any future placeable.
void XrrNetManager::send_peer_stash_deploy(pcstr section, float x, float y, float z,
                                           u32 lvid, u16 gvid, pcstr hint,
                                           pcstr spot_type, pcstr item_section)
{
    if (m_is_host) return;
    Msg("[xrRazom][PDA] send PEER_STASH_DEPLOY section=%s spot=%s item=%s pos=(%.1f,%.1f,%.1f) lvid=%u",
        section ? section : "", spot_type ? spot_type : "",
        item_section ? item_section : "", x, y, z, lvid);
    XrrWriter w;
    w.w_str(section ? section : "");
    w.w_f32(x);
    w.w_f32(y);
    w.w_f32(z);
    w.w_u32(lvid);
    w.w_u16(gvid);
    w.w_str(hint ? hint : "");
    w.w_str(spot_type ? spot_type : "treasure");
    w.w_str(item_section ? item_section : "");
    send_to_host_reliable(XrrMsgType::PEER_STASH_DEPLOY, w.buf);
}

// ── Engine-bridge: item drop/pickup ──────────────────────────────────────────

void xrr_on_actor_item_drop(CInventoryItem* item)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_session_active()) return;

    // Host: world item hooks (Process_event_reject) handle broadcast.
    if (mgr->is_host()) return;

    if (xrr_is_container_transfer(item->object().ID()))
        return;

    // Consumed eatable (medkit, food, drink) — the engine ejects the empty
    // husk via SetDropManual, but this is a destruction side-effect, not a
    // real player drop.  Without this guard the host spawns a lootable ghost.
    if (CEatableItem* eat = item->cast_eatable_item())
        if (eat->Empty())
            return;

    CObject* actor = Level().CurrentEntity();
    if (!actor) return;

    pcstr section = item->object().cNameSect().c_str();
    if (!section || !section[0]) return;

    const Fvector& pos = actor->Position();
    CGameObject* go = smart_cast<CGameObject*>(actor);
    u32 lvid = go ? go->ai_location().level_vertex_id() : 0;
    u16 gvid = go ? go->ai_location().game_vertex_id() : 0;
    float condition = item->GetCondition();

    mgr->rpc_player_item_drop(section, pos.x, pos.y, pos.z, lvid, gvid, condition);
}

void xrr_on_actor_item_take(CInventoryItem* item)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_session_active()) return;

    // Host: world item hooks (Process_event_ownership) handle broadcast.
    if (mgr->is_host()) return;

    if (xrr_is_container_transfer(item->object().ID()))
        return;

    CObject* actor = Level().CurrentEntity();
    if (!actor) return;

    pcstr section = item->object().cNameSect().c_str();
    if (!section || !section[0]) return;

    const Fvector& pos = item->object().Position();
    u32 host_id = xrr_local_to_host_item_id(item->object().ID());
    mgr->rpc_player_item_pickup(section, pos.x, pos.y, pos.z, host_id);
}

// ── PDA notification broadcast ───────────────────────────────────────────────

void XrrNetManager::rpc_game_news(pcstr caption, pcstr text, pcstr texture,
                                  u32 delay, u32 show_time, u8 type)
{
    XrrWriter w;
    w.w_str(caption);
    w.w_str(text);
    w.w_str(texture);
    w.w_u32(delay);
    w.w_u32(show_time);
    w.w_u8(type);
    send_rpc_all(XrrMsgType::GAME_NEWS, w.buf);
}

// ── Container sync ──────────────────────────────────────────────────────────

void XrrNetManager::request_container_contents(u16 id, u8 kind)
{
    u16 wire_id = id;

    if (kind == 1 && !m_is_host)
    {
        const u32 hid = m_mirrors.host_id_including_dead(id);
        if (hid != 0)
            wire_id = static_cast<u16>(hid);
    }

    if (kind == 0 && !m_is_host)
    {
        const u32 hid = XrrPdaSync::stash_host_id(id);
        if (hid != 0)
            wire_id = static_cast<u16>(hid);
    }

    if (m_synced_containers.count(wire_id))
        return;

    XrrWriter w;
    w.w_u16(wire_id);
    w.w_u8(kind);
    send_to_host_reliable(XrrMsgType::CONTAINER_REQUEST, w.buf);
}

void XrrNetManager::send_container_contents(HSteamNetConnection peer_conn, u16 id, u8 kind)
{
    if (!g_pGameLevel) return;

    CObject* obj = Level().Objects.net_Find(id);
    if (!obj)
    {
        Msg("![xrRazom] send_container_contents: object not found id=%u kind=%u", id, kind);
        return;
    }

    XrrWriter w;
    w.w_u16(id);
    w.w_u8(kind);

    if (kind == 0)
    {
        CInventoryBox* box = smart_cast<CInventoryBox*>(obj);
        if (!box)
        {
            Msg("![xrRazom] send_container_contents: not a box id=%u", id);
            return;
        }
        w.w_u16(static_cast<u16>(box->m_items.size()));
        for (u16 item_id : box->m_items)
        {
            CObject* itm_obj = Level().Objects.net_Find(item_id);
            CInventoryItem* itm = itm_obj ? smart_cast<CInventoryItem*>(itm_obj) : nullptr;
            if (itm)
            {
                w.w_str(itm->object().cNameSect().c_str());
                w.w_f32(itm->GetCondition());
                CWeaponAmmo* ammo = smart_cast<CWeaponAmmo*>(itm_obj);
                w.w_u16(ammo ? ammo->m_boxCurr : u16(0));
                CEatableItem* eat = itm->cast_eatable_item();
                w.w_u8(eat ? eat->GetRemainingUses() : u8(0));
            }
            else
            {
                w.w_str("_invalid_");
                w.w_f32(1.0f);
                w.w_u16(0);
                w.w_u8(0);
            }
        }
    }
    else
    {
        CInventoryOwner* owner = smart_cast<CInventoryOwner*>(obj);
        if (!owner)
        {
            Msg("![xrRazom] send_container_contents: not an inventory owner id=%u", id);
            return;
        }
        u16 count = 0;
        for (PIItem item : owner->inventory().m_all)
            if (item) ++count;

        w.w_u16(count);
        for (PIItem item : owner->inventory().m_all)
        {
            if (!item) continue;
            w.w_str(item->object().cNameSect().c_str());
            w.w_f32(item->GetCondition());
            CWeaponAmmo* ammo = smart_cast<CWeaponAmmo*>(&item->object());
            w.w_u16(ammo ? ammo->m_boxCurr : u16(0));
            CEatableItem* eat = item->cast_eatable_item();
            w.w_u8(eat ? eat->GetRemainingUses() : u8(0));
        }
        w.w_u32(static_cast<u32>(owner->get_money()));
    }

    XrrRpcDispatcher::send_reliable(peer_conn, XrrMsgType::CONTAINER_CONTENTS, w.buf);
}

void XrrNetManager::broadcast_container_contents(u16 id, u8 kind)
{
    if (!m_is_host || m_players.peers().empty()) return;
    for (const auto& p : m_players.peers())
        send_container_contents(p.conn, id, kind);
}

// ── NPC lock ────────────────────────────────────────────────────────────────

void XrrNetManager::request_npc_lock(u16 local_npc_id)
{
    if (m_is_host) return;

    u32 host_id = static_cast<u32>(local_npc_id);

    // Try mirror translation first (for mirrored stalker NPCs)
    u32 hid = m_mirrors.host_id(local_npc_id);
    if (hid != 0)
        host_id = hid;

    Msg("[xrRazom] request_npc_lock: local_id=%u host_id=%u (mirror_translated=%s)",
        local_npc_id, host_id, (hid != 0) ? "yes" : "no");

    m_pending_npc_lock_host_id  = host_id;
    m_pending_npc_lock_local_id = local_npc_id;

    XrrWriter w;
    w.w_u32(host_id);
    send_to_host_reliable(XrrMsgType::NPC_LOCK, w.buf);
}

void XrrNetManager::send_npc_unlock(u32 npc_host_id)
{
    XrrWriter w;
    w.w_u32(npc_host_id);

    if (m_is_host)
        send_rpc_all(XrrMsgType::NPC_UNLOCK, w.buf);
    else
        send_to_host_reliable(XrrMsgType::NPC_UNLOCK, w.buf);
}

// ── Trader sync ─────────────────────────────────────────────────────────────

void XrrNetManager::request_trader_stock(u16 local_npc_id)
{
    if (m_is_host) return;

    // Use the same host_id that was used for the NPC lock — ensures lock check passes on host.
    u32 host_id = m_pending_npc_lock_host_id;
    if (host_id == 0)
    {
        // Fallback: translate ourselves (shouldn't happen if lock was acquired first).
        host_id = static_cast<u32>(local_npc_id);
        u32 hid = m_mirrors.host_id(local_npc_id);
        if (hid != 0)
            host_id = hid;
    }

    Msg("[xrRazom] request_trader_stock: local_id=%u host_id=%u pending_lock_host_id=%u",
        local_npc_id, host_id, m_pending_npc_lock_host_id);

    XrrWriter w;
    w.w_u32(host_id);
    send_to_host_reliable(XrrMsgType::TRADER_STOCK, w.buf);
}

void XrrNetManager::send_trader_buy(u32 npc_host_id, pcstr section, float condition, u16 ammo_count, u8 remaining_uses)
{
    XrrWriter w;
    w.w_u32(npc_host_id);
    w.w_str(section);
    w.w_f32(condition);
    w.w_u16(ammo_count);
    w.w_u8(remaining_uses);
    send_to_host_reliable(XrrMsgType::TRADER_BUY, w.buf);
}

void XrrNetManager::send_trader_sell(u32 npc_host_id, pcstr section, float condition, u16 ammo_count, u8 remaining_uses)
{
    XrrWriter w;
    w.w_u32(npc_host_id);
    w.w_str(section);
    w.w_f32(condition);
    w.w_u16(ammo_count);
    w.w_u8(remaining_uses);
    send_to_host_reliable(XrrMsgType::TRADER_SELL, w.buf);
}

// ── Peer inventory persistence ──────────────────────────────────────────────

void XrrNetManager::send_request_inventory_all()
{
    if (!m_is_host || m_players.peers().empty()) return;
    send_rpc_all(XrrMsgType::REQUEST_INVENTORY, xr_vector<u8>{});
    Msg("[xrRazom] Sent REQUEST_INVENTORY to %u peers", (u32)m_players.peers().size());
}

void XrrNetManager::send_inventory_restore(u64 peer_netid, const PeerPlayerData& pd)
{
    XrrWriter w;
    w.w_u32(pd.money);
    w.w_u16(static_cast<u16>(pd.inventory.size()));
    for (const auto& item : pd.inventory)
    {
        w.w_str(item.section.c_str());
        w.w_u16(item.count);
        w.w_f32(item.condition);
        w.w_u16(item.ammo_elapsed);
        w.w_u8(item.addon_state);
        w.w_u8(item.slot);
    }
    send_rpc_to(peer_netid, XrrMsgType::INVENTORY_RESTORE, w.buf);
    Msg("[xrRazom] Sent INVENTORY_RESTORE to peer %llu: %u items, %u money",
        peer_netid, (u32)pd.inventory.size(), pd.money);
}

// ── Peer-delegated save/load ────────────────────────────────────────────────

static constexpr u32 PEER_SAVE_LOAD_COOLDOWN_MS = 3000;

bool XrrNetManager::check_peer_save_load_cooldown()
{
    const u32 now = Device.dwTimeGlobal;
    if (m_peer_save_load_cooldown_ms != 0 &&
        (now - m_peer_save_load_cooldown_ms) < PEER_SAVE_LOAD_COOLDOWN_MS)
        return false;
    m_peer_save_load_cooldown_ms = now;
    return true;
}

void XrrNetManager::send_peer_quicksave_request()
{
    send_to_host_reliable(XrrMsgType::PEER_QUICKSAVE_REQUEST, xr_vector<u8>{});
}

void XrrNetManager::send_peer_load_last_save_request()
{
    send_to_host_reliable(XrrMsgType::PEER_LOAD_LAST_SAVE_REQUEST, xr_vector<u8>{});
}

void XrrNetManager::broadcast_game_saved(pcstr save_name)
{
    if (!m_is_host) return;
    XrrWriter w;
    w.w_str(save_name);
    send_rpc_all(XrrMsgType::HOST_GAME_SAVED, w.buf);
}

