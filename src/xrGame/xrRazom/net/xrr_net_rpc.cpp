#include "stdafx.h"
#include "pch_script.h"
#include "../core/xrr_lua_call.h"
#include "xrr_net_rpc.h"
#include "../core/xrr_buf.h"
#include "../sync/xrr_pda_sync.h"
#include "../sync/xrr_destroyable_sync.h"
#include "../sync/xrr_physics_sync.h"
#include "../sync/xrr_telekinesis_sync.h"
#include "../sync/xrr_artifact_sync.h"
#include "xrr_net_manager.h"
#include "UIGameCustom.h"
#include "string_table.h"
#include "../../../xrEngine/xr_ioconsole.h"
#include "ai_space.h"
#include "alife_simulator.h"
#include "alife_time_manager.h"
#include "Actor.h"
#include "Level.h"
#include "InventoryOwner.h"
#include <steam/isteamnetworkingsockets.h>
#include <unordered_map>

// Domain handlers (defined in xrr_rpc_join.cpp / xrr_rpc_alife.cpp / xrr_rpc_player_sync.cpp / xrr_rpc_npc_hit.cpp)
bool xrr_dispatch_join_msg       (lua_State* L, XrrMsgType type, XrrReader& rd, HSteamNetConnection sender);
bool xrr_dispatch_alife_msg      (lua_State* L, XrrMsgType type, XrrReader& rd);
bool xrr_dispatch_player_sync_msg(lua_State* L, XrrMsgType type, XrrReader& rd,
                                  HSteamNetConnection sender, const xr_vector<u8>& raw);
void xrr_handle_npc_hit_peer     (lua_State* L, XrrReader& rd);  // peer-side: NPC hit on local actor
void xrr_apply_monster_ability_effect(XrrReader& rd);            // peer-side: monster ability effect
void xrr_receive_game_news       (LPCSTR caption, LPCSTR text, LPCSTR texture_name,
                                  int delay, int show_time, int type);

// ── RPC stats logging ─────────────────────────────────────────────────────────
// Set to 1 to enable periodic 5-second RPC stats dump to log (debug only).
#define XRR_RPC_STATS 0
#if XRR_RPC_STATS
#define XRR_RPC_STATS_ONLY(x) x
#else
#define XRR_RPC_STATS_ONLY(x)
#endif

#if XRR_RPC_STATS

static const char* xrr_msg_type_name(u8 t)
{
    switch (static_cast<XrrMsgType>(t))
    {
    case XrrMsgType::HELLO:                 return "HELLO";
    case XrrMsgType::CHAT:                  return "CHAT";
    case XrrMsgType::LOAD_LEVEL:            return "LOAD_LEVEL";
    case XrrMsgType::CLIENT_READY:          return "CLIENT_READY";
    case XrrMsgType::SHOW_START:            return "SHOW_START";
    case XrrMsgType::INTERACT:              return "INTERACT";
    case XrrMsgType::ENTITY_SPAWNED:        return "ENTITY_SPAWNED";
    case XrrMsgType::SOUND:                 return "SOUND";
    case XrrMsgType::PEER_ANIM:             return "PEER_ANIM";
    case XrrMsgType::EMISSION:              return "EMISSION";
    case XrrMsgType::DROP_ITEM:             return "DROP_ITEM";
    case XrrMsgType::QUEST_SPAWN:           return "QUEST_SPAWN";
    case XrrMsgType::DESPAWN_REQUEST:       return "DESPAWN_REQ";
    case XrrMsgType::TIME_SYNC:             return "TIME_SYNC";
    case XrrMsgType::WEATHER_SYNC:          return "WEATHER_SYNC";
    case XrrMsgType::TASK_UPDATE:           return "TASK_UPDATE";
    case XrrMsgType::TASK_SYNC_WITH:        return "TASK_SYNC_W";
    case XrrMsgType::EMISSION_SYNC_WITH:    return "EMISSION_SW";
    case XrrMsgType::FORCED_TASK:           return "FORCED_TASK";
    case XrrMsgType::JOIN_TASK_BULK:        return "JOIN_TASK_B";
    case XrrMsgType::JOIN_MAP_SPOTS:        return "JOIN_MAP_SP";
    case XrrMsgType::JOIN_DIFFICULTY:       return "JOIN_DIFF";
    case XrrMsgType::JOIN_ENTITIES_BULK:    return "JOIN_ENT_B";
    case XrrMsgType::JOIN_ACTOR_PSTOR:      return "JOIN_PSTOR";
    case XrrMsgType::JOIN_INFO_PORTIONS:    return "JOIN_INFOP";
    case XrrMsgType::ALIFE_ONLINE_BULK:     return "AL_ONL_BULK";
    case XrrMsgType::ALIFE_ENTITY_ONLINE:   return "AL_ENT_ONL";
    case XrrMsgType::ENTITY_RELEASED:       return "ENT_RELEASE";
    case XrrMsgType::PEER_NPC_KILLED:       return "PEER_NPC_K";
    case XrrMsgType::ALIFE_NPC_STATE_BULK:  return "AI_STATE_B";
    case XrrMsgType::ALIFE_NPC_SCRIPT_ANIM: return "AI_ANIM";
    case XrrMsgType::ALIFE_NPC_WEAPON_CHANGE: return "AI_WEAP_CH";
    case XrrMsgType::ALIFE_NPC_INVENTORY:   return "AI_NPC_INV";
    case XrrMsgType::GRENADE_THROW:         return "GRENADE";
    case XrrMsgType::NPC_DIED:              return "NPC_DIED";
    case XrrMsgType::PEER_NPC_HIT:          return "PEER_NPC_H";
    case XrrMsgType::NPC_HIT_PEER:          return "NPC_HIT_P";
    case XrrMsgType::PLAYER_STATE:          return "PLAYER_ST";
    case XrrMsgType::PLAYER_EQUIPPED:       return "PLAYER_EQ";
    case XrrMsgType::PLAYER_GRENADE_THROW:  return "PLAYER_GR";
    case XrrMsgType::PLAYER_DIED:           return "PLAYER_DIE";
    case XrrMsgType::PEER_ACTOR_HIT:        return "PEER_ACT_H";
    case XrrMsgType::PLAYER_ITEM_DROP:      return "PL_ITEM_DR";
    case XrrMsgType::PLAYER_ITEM_PICKUP:    return "PL_ITEM_PU";
    case XrrMsgType::MAP_SPOT_DELTA:        return "MAP_SPOT_D";
    case XrrMsgType::JOIN_FACTION_SPOTS:    return "JOIN_FAC_S";
    case XrrMsgType::JOIN_PRE_COMPLETE:     return "JOIN_PRE_C";
    case XrrMsgType::JOIN_STASH_SPOTS:      return "JOIN_STASH";
    case XrrMsgType::PEER_STASH_DEPLOY:     return "PEER_STASH";
    case XrrMsgType::GAME_NEWS:             return "GAME_NEWS";
    case XrrMsgType::MONSTER_ABILITY_EFFECT:return "MONST_ABIL";
    case XrrMsgType::JOIN_INTERACTABLES:    return "JOIN_INTER";
    case XrrMsgType::ANOMALY_ZONES_SYNC:    return "ANOM_ZONES";
    case XrrMsgType::CONTAINER_REQUEST:     return "CONT_REQ";
    case XrrMsgType::CONTAINER_CONTENTS:    return "CONT_CONT";
    case XrrMsgType::CONTAINER_DELTA:       return "CONT_DELTA";
    case XrrMsgType::WORLD_ITEM_SPAWN:      return "W_ITEM_SPW";
    case XrrMsgType::WORLD_ITEM_REMOVE:     return "W_ITEM_REM";
    case XrrMsgType::JOIN_WORLD_ITEMS:      return "JOIN_W_ITM";
    case XrrMsgType::NPC_LOCK:              return "NPC_LOCK";
    case XrrMsgType::NPC_LOCK_RESULT:       return "NPC_LOCK_R";
    case XrrMsgType::NPC_UNLOCK:            return "NPC_UNLCK";
    case XrrMsgType::TRADER_STOCK:          return "TRAD_STOCK";
    case XrrMsgType::TRADER_STOCK_RESP:     return "TRAD_ST_R";
    case XrrMsgType::TRADER_BUY:            return "TRAD_BUY";
    case XrrMsgType::TRADER_SELL:           return "TRAD_SELL";
    case XrrMsgType::TRADER_DELTA:          return "TRAD_DELTA";
    case XrrMsgType::PEER_DESTROYABLE_HIT:  return "DESTR_HIT";
    case XrrMsgType::DESTROYABLE_DESTROY:   return "DESTR_DEST";
    case XrrMsgType::EXPLOSIVE_EXPLODE:     return "EXPL_EXPL";
    case XrrMsgType::JOIN_DESTROYED_OBJECTS: return "JOIN_DESTR";
    case XrrMsgType::PHYS_STATE_BULK:       return "PHYS_BULK";
    case XrrMsgType::PHYS_IMPULSE:          return "PHYS_IMP";
    case XrrMsgType::JOIN_PHYS_OBJECTS:     return "JOIN_PHYS";
    case XrrMsgType::JOIN_ARTIFACT_PATHS:   return "JOIN_ART_P";
    case XrrMsgType::ARTIFACT_POS:          return "ART_POS";
    case XrrMsgType::ARTIFACT_REVEAL:       return "ART_REVEAL";
    case XrrMsgType::DETECTOR_BEEP:         return "DET_BEEP";
    case XrrMsgType::SESSION_RESET:         return "SESS_RESET";
    case XrrMsgType::PLAYER_INVENTORY:      return "PL_INV";
    case XrrMsgType::REQUEST_INVENTORY:     return "REQ_INV";
    case XrrMsgType::INVENTORY_RESTORE:     return "INV_RESTOR";
    case XrrMsgType::PLAYER_QUICKSLOTS:     return "PL_QSLOTS";
    case XrrMsgType::PEER_LEVEL_REQUEST:          return "PEER_LVL_R";
    case XrrMsgType::PEER_QUICKSAVE_REQUEST:      return "PEER_QSAVE";
    case XrrMsgType::PEER_LOAD_LAST_SAVE_REQUEST: return "PEER_LOAD";
    case XrrMsgType::HOST_GAME_SAVED:              return "GAME_SAVED";
    case XrrMsgType::TELE_GRAB:                    return "TELE_GRAB";
    case XrrMsgType::TELE_RELEASE:                 return "TELE_RLSE";
    default:                                       return "UNKNOWN";
    }
}

struct XrrRpcStats
{
    struct Entry { u32 count; u32 bytes; u32 coalesced; u32 deferred; };
    Entry   by_type[256];
    u32     total_frames;
    u32     frames_with_deferrals;
    u32     last_log_time;

    void reset()
    {
        memset(by_type, 0, sizeof(by_type));
        total_frames = 0;
        frames_with_deferrals = 0;
        last_log_time = GetTickCount();
    }

    void log_and_reset()
    {
        string4096 buf;
        int pos = 0;
        pos += xr_sprintf(buf + pos, sizeof(buf) - pos,
                          "[xrRazom][RPC-stats] %u frames (%u deferred) | ",
                          total_frames, frames_with_deferrals);

        for (int t = 0; t < 256; ++t)
        {
            const Entry& e = by_type[t];
            if (e.count == 0) continue;
            int wrote = xr_sprintf(buf + pos, sizeof(buf) - pos,
                                   "%s:%u(%uB", xrr_msg_type_name((u8)t), e.count, e.bytes);
            pos += wrote;
            if (e.coalesced > 0)
            {
                wrote = xr_sprintf(buf + pos, sizeof(buf) - pos, ",-%u", e.coalesced);
                pos += wrote;
            }
            if (e.deferred > 0)
            {
                wrote = xr_sprintf(buf + pos, sizeof(buf) - pos, ",d%u", e.deferred);
                pos += wrote;
            }
            wrote = xr_sprintf(buf + pos, sizeof(buf) - pos, ") ");
            pos += wrote;
            if (pos >= (int)sizeof(buf) - 64) break;
        }
        Msg("%s", buf);
        reset();
    }
};

static XrrRpcStats s_rpc_stats = {};

struct XrrRpcOutStats
{
    struct Entry { u32 count; u32 bytes; };
    Entry by_type[256];
    u32   last_log_time;

    void reset()
    {
        memset(by_type, 0, sizeof(by_type));
        last_log_time = GetTickCount();
    }

    void record(XrrMsgType type, u32 payload_bytes, u32 peer_count)
    {
        u8 t = static_cast<u8>(type);
        by_type[t].count += peer_count;
        by_type[t].bytes += (1 + payload_bytes) * peer_count;
    }

    void maybe_log()
    {
        if (last_log_time == 0) last_log_time = GetTickCount();
        if (GetTickCount() - last_log_time < 5000) return;

        string4096 buf;
        int pos = 0;
        pos += xr_sprintf(buf + pos, sizeof(buf) - pos, "[xrRazom][RPC-out] ");

        bool any = false;
        for (int t = 0; t < 256; ++t)
        {
            const Entry& e = by_type[t];
            if (e.count == 0) continue;
            any = true;
            int wrote = xr_sprintf(buf + pos, sizeof(buf) - pos,
                                   "%s:%u(%uB) ", xrr_msg_type_name((u8)t), e.count, e.bytes);
            pos += wrote;
            if (pos >= (int)sizeof(buf) - 64) break;
        }
        if (any)
            Msg("%s", buf);
        reset();
    }
};

static XrrRpcOutStats s_rpc_out_stats = {};

#endif // XRR_RPC_STATS

// ── Wire helpers ──────────────────────────────────────────────────────────────

static xr_vector<u8> make_packet(XrrMsgType type, const xr_vector<u8>& payload)
{
    xr_vector<u8> buf;
    buf.reserve(1 + payload.size());
    buf.push_back(static_cast<u8>(type));
    buf.insert(buf.end(), payload.begin(), payload.end());
    return buf;
}

// ── Thread-safe inbound queue ─────────────────────────────────────────────────

void XrrRpcDispatcher::enqueue(HSteamNetConnection sender, const void* data, u32 size)
{
    XrrRawMessage msg;
    msg.sender = sender;
    msg.data.assign(static_cast<const u8*>(data),
                    static_cast<const u8*>(data) + size);
    std::lock_guard<std::mutex> lk(m_mutex);
    m_queue.push(std::move(msg));
}

void XrrRpcDispatcher::flush()
{
    std::lock_guard<std::mutex> lk(m_mutex);
    std::queue<XrrRawMessage> empty;
    std::swap(m_queue, empty);
}

// ── Outbound ──────────────────────────────────────────────────────────────────

void XrrRpcDispatcher::send_reliable(HSteamNetConnection conn,
                                     XrrMsgType type,
                                     const xr_vector<u8>& payload)
{
    if (conn == k_HSteamNetConnection_Invalid) return;
#if XRR_RPC_STATS
    s_rpc_out_stats.record(type, (u32)payload.size(), 1);
#endif
    auto pkt = make_packet(type, payload);
    SteamNetworkingSockets()->SendMessageToConnection(
        conn, pkt.data(), static_cast<u32>(pkt.size()),
        k_nSteamNetworkingSend_Reliable, nullptr);
#if XRR_RPC_STATS
    s_rpc_out_stats.maybe_log();
#endif
}

void XrrRpcDispatcher::broadcast_reliable(const xr_vector<HSteamNetConnection>& peers,
                                          XrrMsgType type,
                                          const xr_vector<u8>& payload)
{
    for (auto conn : peers)
        send_reliable(conn, type, payload);
}

void XrrRpcDispatcher::broadcast_unreliable(const xr_vector<HSteamNetConnection>& peers,
                                             XrrMsgType type,
                                             const xr_vector<u8>& payload)
{
    if (peers.empty()) return;
#if XRR_RPC_STATS
    s_rpc_out_stats.record(type, (u32)payload.size(), (u32)peers.size());
#endif
    auto pkt = make_packet(type, payload);
    for (auto conn : peers)
    {
        if (conn != k_HSteamNetConnection_Invalid)
            SteamNetworkingSockets()->SendMessageToConnection(
                conn, pkt.data(), static_cast<u32>(pkt.size()),
                k_nSteamNetworkingSend_Unreliable, nullptr);
    }
#if XRR_RPC_STATS
    s_rpc_out_stats.maybe_log();
#endif
}

// ── Message handlers ──────────────────────────────────────────────────────────

static void handle_interact(lua_State* L, XrrReader& rd)
{
    u32  obj_id = rd.r_u32();
    u8   t      = rd.r_u8();
    bool state  = rd.r_bool();

    if (t == 1)
    {
        lua_pushnumber(L, 0);
        lua_pushnumber(L, obj_id);
        lua_pushboolean(L, state);
        xrr_lua_call_safe(L, "OnPlayerOpenDoor", 3);
    }
    else if (t == 2)
    {
        lua_pushnumber(L, 0);
        lua_pushnumber(L, obj_id);
        lua_pushboolean(L, state);
        xrr_lua_call_safe(L, "OnPlayerSwitchButton", 3);
    }
    else
    {
        lua_pushnumber(L, 0);
        lua_pushnumber(L, t);
        lua_pushnumber(L, obj_id);
        lua_pushboolean(L, state);
        xrr_lua_call_safe(L, "OnPlayerInteracted", 4);
    }
}

static void handle_entity_spawned(lua_State* L, XrrReader& rd)
{
    u32 server_id = rd.r_u32();
    lua_pushnumber(L, server_id);
    xrr_lua_call_safe(L, "OnEntitySpawned", 1);
}

static void handle_task_update(lua_State* L, XrrReader& rd)
{
    u64        netid       = rd.r_u64();
    XrrStrView task_id     = rd.r_str();
    u32        giver_id    = rd.r_u32();
    u16        stage       = rd.r_u16();
    u8         state       = rd.r_u8();
    u32        target_id   = rd.r_u32();  // host's current_target; 0 = no target
    XrrStrView shadow_sec  = rd.r_str();   // shadow-spawn metadata (see rpc_get_task)
    float      shadow_x    = rd.r_f32();
    float      shadow_y    = rd.r_f32();
    float      shadow_z    = rd.r_f32();
    u32        shadow_lvid = rd.r_u32();
    u16        shadow_gvid = rd.r_u16();

    lua_pushnumber(L, static_cast<lua_Number>(netid));
    lua_pushlstring(L, task_id.ptr, task_id.len);
    lua_pushnumber(L, giver_id);
    lua_pushnumber(L, target_id);  // formerly task_mid (STogether artifact, hard-zeroed)
    lua_pushnumber(L, state);
    lua_pushnumber(L, stage);
    lua_pushlstring(L, shadow_sec.ptr, shadow_sec.len);
    lua_pushnumber(L, shadow_x);
    lua_pushnumber(L, shadow_y);
    lua_pushnumber(L, shadow_z);
    lua_pushnumber(L, shadow_lvid);
    lua_pushnumber(L, shadow_gvid);
    xrr_lua_call_safe(L, "OnPlayerTask", 12);
}

static void handle_forced_task(lua_State* L, XrrReader& rd)
{
    u64        netid   = rd.r_u64();
    XrrStrView task_id = rd.r_str();
    u8         state   = rd.r_u8();

    lua_pushnumber(L, static_cast<lua_Number>(netid));
    lua_pushlstring(L, task_id.ptr, task_id.len);
    lua_pushnumber(L, state);
    xrr_lua_call_safe(L, "OnForcedTaskState", 3);
}

static void handle_sound(lua_State* L, XrrReader& rd)
{
    XrrStrView name  = rd.r_str();
    float      x     = rd.r_f32();
    float      y     = rd.r_f32();
    float      z     = rd.r_f32();
    u32        se_id = rd.r_u32();

    lua_pushlstring(L, name.ptr, name.len);
    lua_createtable(L, 0, 3);
    lua_pushnumber(L, x); lua_setfield(L, -2, "x");
    lua_pushnumber(L, y); lua_setfield(L, -2, "y");
    lua_pushnumber(L, z); lua_setfield(L, -2, "z");
    lua_pushnumber(L, se_id);
    xrr_lua_call_safe(L, "OnPlaySound", 3);
}

static void handle_emission(lua_State* L, XrrReader& rd)
{
    bool is_psy = rd.r_bool();
    bool active = rd.r_bool();

    lua_pushboolean(L, is_psy);
    lua_pushboolean(L, active);
    xrr_lua_call_safe(L, "OnEmissionPsy", 2);
}

static void handle_drop_item(lua_State* L, XrrReader& rd)
{
    u32 obj_id    = rd.r_u32();
    u32 target_id = rd.r_u32();

    lua_pushnumber(L, obj_id);
    lua_pushnumber(L, target_id);
    xrr_lua_call_safe(L, "OnPlayerDrop", 2);
}

static void handle_chat(lua_State* L, XrrReader& rd)
{
    u64        netid    = rd.r_u64();
    XrrStrView nickname = rd.r_str();
    XrrStrView msg      = rd.r_str();

    lua_pushnumber(L, static_cast<lua_Number>(netid));
    lua_pushlstring(L, nickname.ptr, nickname.len);
    lua_pushlstring(L, msg.ptr, msg.len);
    xrr_lua_call_safe(L, "OnPlayerChatted", 3);
}

static void handle_quest_spawn(lua_State* L, XrrReader& rd)
{
    u32 se_id = rd.r_u32();
    lua_pushnumber(L, se_id);
    xrr_lua_call_safe(L, "OnQuestSpawner", 1);
}

static void handle_despawn_request(lua_State* L, XrrReader& rd)
{
    u32 server_id = rd.r_u32();
    lua_pushnumber(L, server_id);
    xrr_lua_call_safe(L, "OnEntityDespawnRequest", 1);
}

static void handle_time_sync(lua_State* L, XrrReader& rd)
{
    if (rd.end - rd.p >= 12)
    {
        u64   host_time_ms  = rd.r_u64();
        float host_tf       = rd.r_f32();
        u64   local_time_ms = ai().get_alife()
            ? ai().alife().time_manager().game_time() : 0;
        s64 delta_sec = static_cast<s64>(host_time_ms - local_time_ms) / 1000;
        lua_pushnumber(L, static_cast<lua_Number>(delta_sec));
        lua_pushnumber(L, host_tf);
        xrr_lua_call_safe(L, "OnTimeChanged", 2);
    }
    else
    {
        xrr_lua_call_safe(L, "OnTimeChanged", 0);
    }
}

static void handle_weather_sync(lua_State* L, XrrReader& rd)
{
    bool changed = rd.r_bool();
    lua_pushboolean(L, changed);
    if (rd.end - rd.p >= 2)
    {
        XrrStrView name = rd.r_str();
        lua_pushlstring(L, name.ptr, name.len);
        xrr_lua_call_safe(L, "OnWeatherChanged", 2);
    }
    else
    {
        xrr_lua_call_safe(L, "OnWeatherChanged", 1);
    }
}

static void handle_task_sync_with(lua_State* L, XrrReader& rd)
{
    u64        netid    = rd.r_u64();
    XrrStrView task_id  = rd.r_str();
    u32        giver_id = rd.r_u32();
    u16        stage    = rd.r_u16();

    lua_pushnumber(L, static_cast<lua_Number>(netid));
    lua_pushlstring(L, task_id.ptr, task_id.len);
    lua_pushnumber(L, giver_id);
    lua_pushnumber(L, stage);
    xrr_lua_call_safe(L, "OnTaskSyncWith", 4);
}

static void handle_emission_sync_with(lua_State* L, XrrReader& rd)
{
    u64  netid   = rd.r_u64();
    bool is_psy  = rd.r_bool();
    bool active  = rd.r_bool();

    lua_pushnumber(L, static_cast<lua_Number>(netid));
    lua_pushboolean(L, is_psy);
    lua_pushboolean(L, active);
    xrr_lua_call_safe(L, "OnEmissionPsyTarget", 3);
}

// MAP_SPOT_DELTA action codes — kept in sync with xrr_pda_sync.script.
enum MapSpotDeltaAction : u8
{
    MAP_SPOT_ROLE_ADD        = 0x01,
    MAP_SPOT_ROLE_REMOVE     = 0x02,
    MAP_SPOT_FACTION_ADD     = 0x03,
    MAP_SPOT_FACTION_REMOVE  = 0x04,
    // Smart-terrain warfare circles. Peer applies with the host's server id
    // directly — assumes alife slots are deterministic for static level
    // entities (smart terrains spawned from level config). See
    // docs/impl_smart_terrain_sync.md for the full-mirror alternative.
    MAP_SPOT_STERRAIN_ADD    = 0x05,
    MAP_SPOT_STERRAIN_REMOVE = 0x06,
    // Stash / treasure spots. Anchor is a dynamic alife item (online when
    // actor near, offline cross-level). Peer resolves via mirror →
    // direct → shadow chain so the marker works even on a level the host
    // isn't on. ADD carries section + position so peer can shadow-spawn an
    // offline placeholder if needed.
    MAP_SPOT_STASH_ADD       = 0x07,
    MAP_SPOT_STASH_REMOVE    = 0x08,
};

static void handle_map_spot_delta(lua_State* L, XrrReader& rd)
{
    u8 action = rd.r_u8();
    switch (action)
    {
    case MAP_SPOT_ROLE_ADD:
    {
        u32        srv_id = rd.r_u32();
        XrrStrView spot   = rd.r_str();
        Msg("[xrRazom][PDA] MAP_SPOT_DELTA ROLE_ADD srv=%u spot=%.*s", srv_id, (int)spot.len, spot.ptr);
        char spot_buf[128];
        const size_t copy_len = (spot.len < sizeof(spot_buf) - 1) ? spot.len : sizeof(spot_buf) - 1;
        std::memcpy(spot_buf, spot.ptr, copy_len);
        spot_buf[copy_len] = '\0';
        XrrPdaSync::recv_delta_role_add(srv_id, spot_buf);
        break;
    }
    case MAP_SPOT_ROLE_REMOVE:
    {
        u32        srv_id = rd.r_u32();
        XrrStrView spot   = rd.r_str();
        Msg("[xrRazom][PDA] MAP_SPOT_DELTA ROLE_REMOVE srv=%u spot=%.*s", srv_id, (int)spot.len, spot.ptr);
        char spot_buf[128];
        const size_t copy_len = (spot.len < sizeof(spot_buf) - 1) ? spot.len : sizeof(spot_buf) - 1;
        std::memcpy(spot_buf, spot.ptr, copy_len);
        spot_buf[copy_len] = '\0';
        XrrPdaSync::recv_delta_role_remove(srv_id, spot_buf);
        break;
    }
    case MAP_SPOT_FACTION_ADD:
    {
        u32 squad_srv = rd.r_u32();
        u32 comm_srv  = rd.r_u32();
        u8  fac_id    = rd.r_u8();
        Msg("[xrRazom][PDA] MAP_SPOT_DELTA FACTION_ADD squad=%u comm=%u fac=%u", squad_srv, comm_srv, fac_id);
        XrrPdaSync::recv_delta_faction_add(squad_srv, comm_srv, fac_id);
        break;
    }
    case MAP_SPOT_FACTION_REMOVE:
    {
        u32 squad_srv = rd.r_u32();
        Msg("[xrRazom][PDA] MAP_SPOT_DELTA FACTION_REMOVE squad=%u", squad_srv);
        XrrPdaSync::recv_delta_faction_remove(squad_srv);
        break;
    }
    case MAP_SPOT_STERRAIN_ADD:
    {
        u32        srv_id = rd.r_u32();
        XrrStrView spot   = rd.r_str();
        Msg("[xrRazom][PDA] MAP_SPOT_DELTA STERRAIN_ADD srv=%u spot=%.*s", srv_id, (int)spot.len, spot.ptr);
        char spot_buf[128];
        const size_t copy_len = (spot.len < sizeof(spot_buf) - 1) ? spot.len : sizeof(spot_buf) - 1;
        std::memcpy(spot_buf, spot.ptr, copy_len);
        spot_buf[copy_len] = '\0';
        XrrPdaSync::recv_delta_sterrain_add(srv_id, spot_buf);
        break;
    }
    case MAP_SPOT_STERRAIN_REMOVE:
    {
        u32        srv_id = rd.r_u32();
        XrrStrView spot   = rd.r_str();
        Msg("[xrRazom][PDA] MAP_SPOT_DELTA STERRAIN_REMOVE srv=%u spot=%.*s", srv_id, (int)spot.len, spot.ptr);
        char spot_buf[128];
        const size_t copy_len = (spot.len < sizeof(spot_buf) - 1) ? spot.len : sizeof(spot_buf) - 1;
        std::memcpy(spot_buf, spot.ptr, copy_len);
        spot_buf[copy_len] = '\0';
        XrrPdaSync::recv_delta_sterrain_remove(srv_id, spot_buf);
        break;
    }
    case MAP_SPOT_STASH_ADD:
    {
        u32        srv_id  = rd.r_u32();
        XrrStrView spot    = rd.r_str();
        XrrStrView section = rd.r_str();
        float      x       = rd.r_f32();
        float      y       = rd.r_f32();
        float      z       = rd.r_f32();
        u32        lvid    = rd.r_u32();
        u16        gvid    = rd.r_u16();
        XrrStrView hint    = rd.r_str();
        Msg("[xrRazom][PDA] MAP_SPOT_DELTA STASH_ADD srv=%u spot=%.*s section=%.*s hint=%.*s",
            srv_id, (int)spot.len, spot.ptr, (int)section.len, section.ptr,
            (int)hint.len, hint.ptr);
        char spot_buf[128], sec_buf[128], hint_buf[256];
        auto copy_sv = [](char* dst, size_t cap, XrrStrView sv) {
            const size_t n = (sv.len < cap - 1) ? sv.len : cap - 1;
            std::memcpy(dst, sv.ptr, n); dst[n] = '\0';
        };
        copy_sv(spot_buf, sizeof(spot_buf), spot);
        copy_sv(sec_buf,  sizeof(sec_buf),  section);
        copy_sv(hint_buf, sizeof(hint_buf), hint);
        XrrPdaSync::recv_delta_stash_add(srv_id, spot_buf, sec_buf, x, y, z, lvid, gvid, hint_buf);
        break;
    }
    case MAP_SPOT_STASH_REMOVE:
    {
        u32        srv_id       = rd.r_u32();
        XrrStrView spot         = rd.r_str();
        XrrStrView item_section = rd.r_str();
        Msg("[xrRazom][PDA] MAP_SPOT_DELTA STASH_REMOVE srv=%u spot=%.*s item=%.*s",
            srv_id, (int)spot.len, spot.ptr, (int)item_section.len, item_section.ptr);
        char spot_buf[128];
        size_t copy_len = (spot.len < sizeof(spot_buf) - 1) ? spot.len : sizeof(spot_buf) - 1;
        std::memcpy(spot_buf, spot.ptr, copy_len);
        spot_buf[copy_len] = '\0';
        char item_buf[128];
        copy_len = (item_section.len < sizeof(item_buf) - 1) ? item_section.len : sizeof(item_buf) - 1;
        std::memcpy(item_buf, item_section.ptr, copy_len);
        item_buf[copy_len] = '\0';
        XrrPdaSync::recv_delta_stash_remove(srv_id, spot_buf, item_buf);
        break;
    }
    default:
        Msg("[xrRazom][PDA] MAP_SPOT_DELTA unknown action=0x%02X", action);
        break;
    }
}

// Peer → host: forward deploy request. Host's Lua handler creates the alife
// item at the requested coords + places the requested map spot, which goes
// through the host wrapper and rebroadcasts STASH_ADD to all peers.
static void handle_peer_stash_deploy(lua_State* L, XrrReader& rd, HSteamNetConnection sender)
{
    XrrStrView section      = rd.r_str();
    float      x            = rd.r_f32();
    float      y            = rd.r_f32();
    float      z            = rd.r_f32();
    u32        lvid         = rd.r_u32();
    u16        gvid         = rd.r_u16();
    XrrStrView hint         = rd.r_str();
    XrrStrView spot_type    = rd.r_str();
    XrrStrView item_section = rd.r_str();
    Msg("[xrRazom][PDA] PEER_STASH_DEPLOY recv: section=%.*s spot=%.*s item=%.*s pos=(%.1f,%.1f,%.1f)",
        (int)section.len, section.ptr, (int)spot_type.len, spot_type.ptr,
        (int)item_section.len, item_section.ptr, x, y, z);
    lua_pushlstring(L, section.ptr, section.len);
    lua_pushnumber(L, x);
    lua_pushnumber(L, y);
    lua_pushnumber(L, z);
    lua_pushnumber(L, lvid);
    lua_pushnumber(L, gvid);
    lua_pushlstring(L, hint.ptr, hint.len);
    lua_pushlstring(L, spot_type.ptr, spot_type.len);
    lua_pushlstring(L, item_section.ptr, item_section.len);
    xrr_lua_call_safe(L, "OnPeerStashDeploy", 9);
    (void)sender;
}

static void handle_game_news(XrrReader& rd)
{
    XrrStrView caption   = rd.r_str();
    XrrStrView text      = rd.r_str();
    XrrStrView texture   = rd.r_str();
    u32        delay     = rd.r_u32();
    u32        show_time = rd.r_u32();
    u8         type      = rd.r_u8();

    xr_string s_caption(caption.ptr, caption.len);
    xr_string s_text   (text.ptr,    text.len);
    xr_string s_texture(texture.ptr, texture.len);

    xrr_receive_game_news(s_caption.c_str(), s_text.c_str(), s_texture.c_str(),
                          static_cast<int>(delay), static_cast<int>(show_time),
                          static_cast<int>(type));
}

static void handle_anomaly_zones_sync(lua_State* L, XrrReader& rd)
{
    const u16 zone_count = rd.r_u16();
    for (u16 i = 0; i < zone_count; ++i)
    {
        const u16 zone_id  = rd.r_u16();
        const u8  layer    = rd.r_u8();
        if (!rd.good()) break;

        lua_pushnumber(L, zone_id);
        lua_pushnumber(L, layer);
        xrr_lua_call_safe(L, "OnAnomalyZoneLayer", 2);
    }

    const u16 dyn_count = rd.r_u16();
    for (u16 i = 0; i < dyn_count; ++i)
    {
        XrrStrView section = rd.r_str();
        float x   = rd.r_f32();
        float y   = rd.r_f32();
        float z   = rd.r_f32();
        u32   lvid = rd.r_u32();
        u16   gvid = rd.r_u16();
        u8    enabled = rd.r_u8();
        if (!rd.good()) break;

        lua_pushlstring(L, section.ptr, section.len);
        lua_pushnumber(L, x);
        lua_pushnumber(L, y);
        lua_pushnumber(L, z);
        lua_pushnumber(L, lvid);
        lua_pushnumber(L, gvid);
        lua_pushnumber(L, enabled);
        xrr_lua_call_safe(L, "OnDynAnomaly", 7);
    }
}

// ── Container sync handlers ──────────────────────────────────────────────────

#include "../sync/xrr_container_sync.h"

static void handle_container_request(lua_State* L, XrrReader& rd, HSteamNetConnection sender)
{
    const u16 id   = rd.r_u16();
    const u8  kind = rd.r_u8();
    auto* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host()) return;

    if (kind == 1)
    {
        lua_pushnumber(L, id);
        xrr_lua_call_safe(L, "xrr_ensure_corpse_loot", 1);
    }

    mgr->send_container_contents(sender, id, kind);
}

// Peer receives full container contents from host.
// Both kind==0 (box) and kind==1 (corpse) are handled entirely in C++.
static void handle_container_contents(lua_State* /*L*/, XrrReader& rd)
{
    if (!g_pGameLevel) return;

    const u16 id         = rd.r_u16();
    const u8  kind       = rd.r_u8();
    const u16 item_count = rd.r_u16();

    if (kind == 1)
        xrr_reconcile_corpse(id, item_count, rd, 0);
    else
        xrr_reconcile_box(id, item_count, rd);

    auto* mgr = XrrNetManager::get();
    if (mgr) mgr->mark_container_synced(id);
}

static void handle_container_delta(lua_State* /*L*/, XrrReader& rd, HSteamNetConnection sender)
{
    const u8  action     = rd.r_u8();
    const u8  kind       = rd.r_u8();
    const u32 cont_id    = rd.r_u32();
    XrrStrView section   = rd.r_str();
    const float condition = rd.r_f32();
    const u16 ammo_count = rd.r_u16();
    const u8  remaining_uses = rd.r_u8();

    // Read upgrade list (appended after remaining_uses in new format).
    xr_vector<xr_string> upgrades;
    if (rd.good())
    {
        const u8 upg_count = rd.r_u8();
        for (u8 ui = 0; ui < upg_count && rd.good(); ++ui)
        {
            XrrStrView sv = rd.r_str();
            upgrades.emplace_back(sv.ptr, sv.len);
        }
    }

    if (!rd.good()) return;

    // Host: re-broadcast to all other peers (include upgrade list)
    auto* mgr = XrrNetManager::get();
    if (mgr && mgr->is_host())
    {
        XrrWriter w;
        w.w_u8(action);
        w.w_u8(kind);
        w.w_u32(cont_id);
        w.w_str(xr_string(section.ptr, section.len).c_str());
        w.w_f32(condition);
        w.w_u16(ammo_count);
        w.w_u8(remaining_uses);
        u8 upg_count = upgrades.size() < 255 ? static_cast<u8>(upgrades.size()) : u8(255);
        w.w_u8(upg_count);
        for (u8 ui = 0; ui < upg_count; ++ui)
            w.w_str(upgrades[ui].c_str());
        mgr->send_rpc_all_except(sender, XrrMsgType::CONTAINER_DELTA, w.buf);
    }

    // Translate host-side container ID to local ID on peer
    u32 local_cont = cont_id;
    {
        auto* mgr_t = XrrNetManager::get();
        if (mgr_t && !mgr_t->is_host())
        {
            if (kind == 1)
            {
                u16 cid = mgr_t->mirrors().client_id_including_dead(cont_id);
                if (cid != u16(-1)) local_cont = cid;
            }
            else if (kind == 0)
            {
                u16 sid = XrrPdaSync::stash_local_id(cont_id);
                if (sid != u16(-1)) local_cont = sid;
            }
        }
    }

    xrr_apply_container_delta(action, kind, static_cast<u16>(local_cont),
                              section.ptr, section.len,
                              condition, ammo_count, remaining_uses, upgrades);

    xrr_schedule_container_refresh(static_cast<u16>(local_cont));
}

// ── NPC lock + trader sync handlers ─────────────────────────────────────────

#include "../sync/xrr_npc_lock.h"
#include "../sync/xrr_trade_sync.h"

static void handle_npc_lock(lua_State* /*L*/, XrrReader& rd, HSteamNetConnection sender)
{
    u32 npc_host_id = rd.r_u32();
    auto* mgr = XrrNetManager::get();
    if (!mgr) return;

    // Host path: process the lock request.
    if (mgr->is_host())
    {
        bool granted = xrr_npc_lock_try(npc_host_id, sender);

        Msg("[xrRazom] handle_npc_lock HOST: npc_host_id=%u granted=%s", npc_host_id, granted ? "yes" : "no");

        XrrWriter wr;
        wr.w_u32(npc_host_id);
        wr.w_u8(granted ? 1 : 0);
        mgr->send_rpc_to_conn(sender, XrrMsgType::NPC_LOCK_RESULT, wr.buf);

        if (granted)
        {
            // Mark busy locally (host).
            xrr_npc_busy_add(static_cast<u16>(npc_host_id));

            // Disable talk on host's NPC.
            CObject* obj = Level().Objects.net_Find(static_cast<u16>(npc_host_id));
            if (obj)
            {
                CInventoryOwner* owner = smart_cast<CInventoryOwner*>(obj);
                if (owner)
                {
                    owner->DisableTalk();
                    owner->DisableTrade();
                }
            }

            // Broadcast to OTHER peers so they disable talk on their local copy.
            XrrWriter bcast;
            bcast.w_u32(npc_host_id);
            mgr->send_rpc_all_except(sender, XrrMsgType::NPC_LOCK, bcast.buf);
        }
        return;
    }

    // Peer path: received broadcast from host — another peer/host locked this NPC.
    // Translate host_id to local_id and mark busy.
    u16 local_id = static_cast<u16>(npc_host_id);
    u16 cid = mgr->mirrors().client_id(npc_host_id);
    if (cid != u16(-1))
        local_id = cid;

    xrr_npc_busy_add(local_id);

    CObject* obj = Level().Objects.net_Find(local_id);
    if (obj)
    {
        CInventoryOwner* owner = smart_cast<CInventoryOwner*>(obj);
        if (owner)
        {
            owner->DisableTalk();
            owner->DisableTrade();
            Msg("[xrRazom] handle_npc_lock PEER: disabled talk on local_id=%u (host_id=%u)", local_id, npc_host_id);
        }
    }
}

static void handle_npc_lock_result(lua_State* L, XrrReader& rd)
{
    u32 npc_host_id = rd.r_u32();
    u8  result      = rd.r_u8();
    auto* mgr = XrrNetManager::get();
    if (!mgr) return;

    Msg("[xrRazom] handle_npc_lock_result PEER: npc_host_id=%u result=%s",
        npc_host_id, (result == 1) ? "GRANTED" : "DENIED");

    if (result == 1)
    {
        // Lock granted — resume the pending dialog.
        if (g_pGameLevel)
        {
            CActor* actor = smart_cast<CActor*>(Level().CurrentEntity());
            if (actor)
                actor->ResumeTalkDialog();
        }
    }
    else
    {
        mgr->clear_pending_npc_lock();
        // Show "NPC is busy" via Lua tip.
        xrr_lua_call_safe(L, "xrr_on_npc_lock_denied", 0);
    }
}

static void xrr_enable_npc_talk(u32 npc_host_id, XrrNetManager* mgr)
{
    u16 local_id = static_cast<u16>(npc_host_id);
    if (!mgr->is_host())
    {
        u16 cid = mgr->mirrors().client_id(npc_host_id);
        if (cid != u16(-1))
            local_id = cid;
    }

    xrr_npc_busy_remove(local_id);

    CObject* obj = Level().Objects.net_Find(local_id);
    if (obj)
    {
        CInventoryOwner* owner = smart_cast<CInventoryOwner*>(obj);
        if (owner)
        {
            owner->EnableTalk();
            owner->EnableTrade();
            Msg("[xrRazom] NPC_UNLOCK: re-enabled talk on local_id=%u (host_id=%u)", local_id, npc_host_id);
        }
    }
}

static void handle_npc_unlock(lua_State* /*L*/, XrrReader& rd, HSteamNetConnection sender)
{
    u32 npc_host_id = rd.r_u32();
    auto* mgr = XrrNetManager::get();
    if (!mgr) return;

    if (mgr->is_host())
    {
        xrr_npc_lock_release(npc_host_id);
        xrr_enable_npc_talk(npc_host_id, mgr);

        XrrWriter w;
        w.w_u32(npc_host_id);
        mgr->send_rpc_all_except(sender, XrrMsgType::NPC_UNLOCK, w.buf);
    }
    else
    {
        // Peer received broadcast — re-enable talk on local copy.
        xrr_enable_npc_talk(npc_host_id, mgr);
    }
}

static void handle_trader_stock(lua_State* /*L*/, XrrReader& rd, HSteamNetConnection sender)
{
    u32 npc_host_id = rd.r_u32();
    auto* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host()) return;

    if (!xrr_npc_lock_is_held_by(npc_host_id, sender))
    {
        Msg("![xrRazom] handle_trader_stock: peer does not hold lock for npc=%u", npc_host_id);
        return;
    }

    xrr_send_trader_stock(sender, npc_host_id);
}

static void handle_trader_stock_resp(lua_State* /*L*/, XrrReader& rd)
{
    bool open_ui = xrr_trade_is_stock_pending();
    if (open_ui)
        xrr_trade_set_stock_pending(false);
    xrr_receive_trader_stock(rd, open_ui);
}

static void handle_trader_buy(lua_State* /*L*/, XrrReader& rd, HSteamNetConnection sender)
{
    u32 npc_host_id      = rd.r_u32();
    XrrStrView section   = rd.r_str();
    float condition      = rd.r_f32();
    u16 ammo_count       = rd.r_u16();
    u8 remaining_uses    = rd.r_u8();
    if (!rd.good()) return;

    xr_string sec_str(section.ptr, section.len);
    xrr_host_process_buy(npc_host_id, sec_str.c_str(), condition, ammo_count, remaining_uses, sender);

    if (auto* mgr = XrrNetManager::get())
    {
        xr_string nick = mgr->get_player_manager()->peer_nickname_by_conn(sender);
        if (!nick.empty())
            mgr->peer_db().on_trader_buy(nick.c_str(), sec_str.c_str(), condition);
    }
}

static void handle_trader_sell(lua_State* /*L*/, XrrReader& rd, HSteamNetConnection sender)
{
    u32 npc_host_id      = rd.r_u32();
    XrrStrView section   = rd.r_str();
    float condition      = rd.r_f32();
    u16 ammo_count       = rd.r_u16();
    u8 remaining_uses    = rd.r_u8();
    if (!rd.good()) return;

    xr_string sec_str(section.ptr, section.len);
    xrr_host_process_sell(npc_host_id, sec_str.c_str(), condition, ammo_count, remaining_uses, sender);

    if (auto* mgr = XrrNetManager::get())
    {
        xr_string nick = mgr->get_player_manager()->peer_nickname_by_conn(sender);
        if (!nick.empty())
            mgr->peer_db().on_trader_sell(nick.c_str(), sec_str.c_str());
    }
}

static void handle_trader_delta(lua_State* /*L*/, XrrReader& rd)
{
    u32 npc_host_id     = rd.r_u32();
    u8  action          = rd.r_u8();
    XrrStrView section  = rd.r_str();
    float condition     = rd.r_f32();
    u16 ammo_count      = rd.r_u16();
    u8 remaining_uses   = rd.r_u8();
    u32 new_money       = rd.r_u32();
    if (!rd.good()) return;

    xrr_apply_trader_delta(npc_host_id, action, section, condition,
                           ammo_count, remaining_uses, new_money);
}

// ── Peer-delegated save/load handlers ─────────────────────────────────────────

static bool check_peer_save_load_allowed(lua_State* L, XrrNetManager* mgr, const char* tag)
{
    if (!mgr || !mgr->is_host()) return false;

    lua_getglobal(L, "AllowPeerSaveLoad");
    bool allowed = lua_isnil(L, -1) || lua_toboolean(L, -1);
    lua_pop(L, 1);
    if (!allowed) {
        Msg("[xrRazom] %s denied by MCM", tag);
        return false;
    }

    if (!mgr->check_peer_save_load_cooldown()) {
        Msg("[xrRazom] %s throttled (cooldown)", tag);
        return false;
    }

    return true;
}

static void handle_peer_quicksave_request(lua_State* L)
{
    auto* mgr = XrrNetManager::get();
    if (!check_peer_save_load_allowed(L, mgr, "PEER_QUICKSAVE_REQUEST")) return;
    if (!xrr_lua_call_safe(L, "OnPeerQuicksaveRequest", 0))
        Msg("![xrRazom] PEER_QUICKSAVE_REQUEST: Lua call failed (function missing or error)");
}

static void handle_peer_load_last_save_request(lua_State* L)
{
    auto* mgr = XrrNetManager::get();
    if (!check_peer_save_load_allowed(L, mgr, "PEER_LOAD_LAST_SAVE_REQUEST")) return;
    Msg("[xrRazom] PEER_LOAD_LAST_SAVE_REQUEST accepted — executing load_last_save");
    Console->Execute("load_last_save");
}

static void handle_host_game_saved(XrrReader& rd)
{
    XrrStrView name = rd.r_str();
    xr_string s_name(name.ptr, name.len);

    if (CurrentGameUI())
    {
        StaticDrawableWrapper* s = CurrentGameUI()->AddCustomStatic("game_saved", true);
        if (s && s->wnd())
        {
            xr_string text = CStringTable().translate("st_game_saved").c_str();
            text += ": ";
            text += s_name;
            s->wnd()->TextItemControl()->SetText(text.c_str());
        }
    }
    Msg("[xrRazom] HOST_GAME_SAVED: %s", s_name.c_str());
}

// ── Inbound typed dispatch (main-thread only) ─────────────────────────────────

static void dispatch_typed(lua_State* L, XrrMsgType type, XrrReader& rd, HSteamNetConnection sender, const xr_vector<u8>& raw)
{
    if (type == XrrMsgType::HELLO) return;
    if (xrr_dispatch_join_msg(L, type, rd, sender)) return;
    if (xrr_dispatch_alife_msg(L, type, rd)) return;
    if (xrr_dispatch_player_sync_msg(L, type, rd, sender, raw)) return;

    switch (type)
    {
    case XrrMsgType::INTERACT:
        handle_interact(L, rd);
        {
            auto* mgr = XrrNetManager::get();
            if (mgr && mgr->is_host())
            {
                for (const auto& peer : mgr->get_player_manager()->peers())
                {
                    if (peer.conn == sender) continue;
                    SteamNetworkingSockets()->SendMessageToConnection(
                        peer.conn, raw.data(), static_cast<u32>(raw.size()),
                        k_nSteamNetworkingSend_Reliable, nullptr);
                }
            }
        }
        break;
    case XrrMsgType::ENTITY_SPAWNED: handle_entity_spawned(L, rd); break;
    case XrrMsgType::TASK_UPDATE:    handle_task_update(L, rd); break;
    case XrrMsgType::FORCED_TASK:    handle_forced_task(L, rd); break;
    case XrrMsgType::SOUND:          handle_sound(L, rd); break;
    // PEER_ANIM (0x05) dispatched via xrr_dispatch_player_sync_msg
    case XrrMsgType::EMISSION:       handle_emission(L, rd); break;
    case XrrMsgType::DROP_ITEM:      handle_drop_item(L, rd); break;
    case XrrMsgType::CHAT:           handle_chat(L, rd); break;
    case XrrMsgType::QUEST_SPAWN:    handle_quest_spawn(L, rd); break;
    case XrrMsgType::DESPAWN_REQUEST: handle_despawn_request(L, rd); break;
    case XrrMsgType::TIME_SYNC:      handle_time_sync(L, rd); break;
    case XrrMsgType::WEATHER_SYNC:   handle_weather_sync(L, rd); break;
    case XrrMsgType::TASK_SYNC_WITH: handle_task_sync_with(L, rd); break;
    case XrrMsgType::EMISSION_SYNC_WITH: handle_emission_sync_with(L, rd); break;
    case XrrMsgType::MAP_SPOT_DELTA:    handle_map_spot_delta(L, rd); break;
    case XrrMsgType::PEER_STASH_DEPLOY: handle_peer_stash_deploy(L, rd, sender); break;
    case XrrMsgType::NPC_HIT_PEER:      xrr_handle_npc_hit_peer(L, rd); break;
    case XrrMsgType::GAME_NEWS:         handle_game_news(rd); break;
    case XrrMsgType::MONSTER_ABILITY_EFFECT: xrr_apply_monster_ability_effect(rd); break;
    case XrrMsgType::ANOMALY_ZONES_SYNC:    handle_anomaly_zones_sync(L, rd); break;
    case XrrMsgType::CONTAINER_REQUEST:     handle_container_request(L, rd, sender); break;
    case XrrMsgType::CONTAINER_CONTENTS:    handle_container_contents(L, rd); break;
    case XrrMsgType::CONTAINER_DELTA:       handle_container_delta(L, rd, sender); break;
    case XrrMsgType::NPC_LOCK:              handle_npc_lock(L, rd, sender); break;
    case XrrMsgType::NPC_LOCK_RESULT:       handle_npc_lock_result(L, rd); break;
    case XrrMsgType::NPC_UNLOCK:            handle_npc_unlock(L, rd, sender); break;
    case XrrMsgType::TRADER_STOCK:          handle_trader_stock(L, rd, sender); break;
    case XrrMsgType::TRADER_STOCK_RESP:     handle_trader_stock_resp(L, rd); break;
    case XrrMsgType::TRADER_BUY:            handle_trader_buy(L, rd, sender); break;
    case XrrMsgType::TRADER_SELL:           handle_trader_sell(L, rd, sender); break;
    case XrrMsgType::TRADER_DELTA:          handle_trader_delta(L, rd); break;
    case XrrMsgType::PEER_DESTROYABLE_HIT: xrr_handle_peer_destroyable_hit(rd); break;
    case XrrMsgType::DESTROYABLE_DESTROY:  xrr_handle_destroyable_destroy(rd); break;
    case XrrMsgType::EXPLOSIVE_EXPLODE:    xrr_handle_explosive_explode(rd); break;
    case XrrMsgType::PHYS_STATE_BULK:      xrr_handle_phys_state_bulk(rd); break;
    case XrrMsgType::PHYS_IMPULSE:          xrr_handle_phys_impulse(rd); break;
    case XrrMsgType::TELE_GRAB:            xrr_handle_tele_grab(rd); break;
    case XrrMsgType::TELE_RELEASE:         xrr_handle_tele_release(rd); break;
    case XrrMsgType::ARTIFACT_POS:         xrr_handle_artifact_pos(rd); break;
    case XrrMsgType::ARTIFACT_REVEAL:      xrr_handle_artifact_reveal(rd); break;
    case XrrMsgType::DETECTOR_BEEP:        xrr_handle_detector_beep(rd); break;
    case XrrMsgType::SESSION_RESET:
    {
        u8 reason = rd.good() ? rd.r_u8() : 0;
        Msg("[xrRazom] SESSION_RESET received — reason=%u", reason);
        if (L) {
            lua_pushnumber(L, reason);
            xrr_lua_call_safe(L, "OnSessionReset", 1);
        }
        break;
    }
    case XrrMsgType::PEER_QUICKSAVE_REQUEST:      handle_peer_quicksave_request(L); break;
    case XrrMsgType::PEER_LOAD_LAST_SAVE_REQUEST: handle_peer_load_last_save_request(L); break;
    case XrrMsgType::HOST_GAME_SAVED:             handle_host_game_saved(rd); break;
    default:
        Msg("[xrRazom][RPC] Unhandled message type 0x%02X", static_cast<u8>(type));
        break;
    }
}

// ── Queue drain (main-thread only) ────────────────────────────────────────────

static bool is_join_flow_msg(u8 type_byte)
{
    switch (static_cast<XrrMsgType>(type_byte))
    {
    case XrrMsgType::SHOW_START:
    case XrrMsgType::LOAD_LEVEL:
    case XrrMsgType::SESSION_RESET:
    case XrrMsgType::JOIN_PRE_COMPLETE:
        return true;
    default:
        return false;
    }
}

void XrrRpcDispatcher::dispatch_pending_join(lua_State* L)
{
    std::queue<XrrRawMessage> local;
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        std::swap(m_queue, local);
    }
    std::queue<XrrRawMessage> keep;
    while (!local.empty())
    {
        auto& msg = local.front();
        if (!msg.data.empty() && is_join_flow_msg(msg.data[0]))
            dispatch_one(L, msg.sender, msg.data);
        else
            keep.push(std::move(msg));
        local.pop();
    }
    if (!keep.empty())
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        while (!keep.empty())
        {
            m_queue.push(std::move(keep.front()));
            keep.pop();
        }
    }
}

// Budget: max ms spent in dispatch_pending per frame. Prevents the feedback
// loop where slow processing → lower FPS → more messages pile up → even slower.
static const u32 DISPATCH_BUDGET_MS = 4;

void XrrRpcDispatcher::dispatch_pending(lua_State* L)
{
    std::queue<XrrRawMessage> local;
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        std::swap(m_queue, local);
    }

    // Merge deferred messages from previous frame (budget overflow) in front.
    xr_vector<XrrRawMessage> msgs;
    msgs.reserve(m_deferred.size() + local.size());
    for (auto& d : m_deferred)
        msgs.push_back(std::move(d));
    m_deferred.clear();
    while (!local.empty())
    {
        msgs.push_back(std::move(local.front()));
        local.pop();
    }

    if (msgs.empty()) return;

#if XRR_RPC_STATS
    for (const auto& m : msgs)
        if (!m.data.empty())
        {
            s_rpc_stats.by_type[m.data[0]].count++;
            s_rpc_stats.by_type[m.data[0]].bytes += (u32)m.data.size();
        }
#endif

    static const u8 PS_TYPE = static_cast<u8>(XrrMsgType::PLAYER_STATE);
    static const u8 AI_BULK = static_cast<u8>(XrrMsgType::ALIFE_NPC_STATE_BULK);

    // Pass 1: coalesce PLAYER_STATE — keep only last per sender.
    std::unordered_map<HSteamNetConnection, size_t> last_ps;
    for (size_t i = 0; i < msgs.size(); ++i)
        if (!msgs[i].data.empty() && msgs[i].data[0] == PS_TYPE)
            last_ps[msgs[i].sender] = i;

    // Pass 2: coalesce AI_BULK — keep only last per sender.
    std::unordered_map<HSteamNetConnection, size_t> last_ai;
    for (size_t i = 0; i < msgs.size(); ++i)
        if (!msgs[i].data.empty() && msgs[i].data[0] == AI_BULK)
            last_ai[msgs[i].sender] = i;

#if XRR_RPC_STATS
    for (size_t i = 0; i < msgs.size(); ++i)
    {
        if (msgs[i].data.empty()) continue;
        if (msgs[i].data[0] == PS_TYPE)
        {
            auto it = last_ps.find(msgs[i].sender);
            if (it != last_ps.end() && it->second != i)
                s_rpc_stats.by_type[PS_TYPE].coalesced++;
        }
        else if (msgs[i].data[0] == AI_BULK)
        {
            auto it = last_ai.find(msgs[i].sender);
            if (it != last_ai.end() && it->second != i)
                s_rpc_stats.by_type[AI_BULK].coalesced++;
        }
    }
#endif

    // Pass 3: dispatch — PLAYER_STATE first (always), then everything else
    // within a time budget.

    // 3a. PLAYER_STATE — always processed, never deferred.
    for (size_t i = 0; i < msgs.size(); ++i)
    {
        auto& msg = msgs[i];
        if (msg.data.empty()) continue;
        if (msg.data[0] != PS_TYPE) continue;
        auto it = last_ps.find(msg.sender);
        if (it != last_ps.end() && it->second != i) continue;
        dispatch_one(L, msg.sender, msg.data);
        msg.data.clear();
    }

    // 3a½. Critical join sentinels — budget-exempt so they can't be starved
    //       by a continuous PLAYER_STATE stream.
    static constexpr u8 JPC_TYPE = static_cast<u8>(XrrMsgType::JOIN_PRE_COMPLETE);
    for (size_t i = 0; i < msgs.size(); ++i)
    {
        auto& msg = msgs[i];
        if (msg.data.empty()) continue;
        if (msg.data[0] != JPC_TYPE) continue;
        dispatch_one(L, msg.sender, msg.data);
        msg.data.clear();
    }

    // 3b. Everything else — time-budgeted.
    // NOTE: Device.dwTimeGlobal is updated once per frame — useless for
    // intra-frame budgeting.  GetTickCount() gives real wall-clock ms.
    XRR_RPC_STATS_ONLY(bool did_defer = false);
    const DWORD t0 = GetTickCount();
    for (size_t i = 0; i < msgs.size(); ++i)
    {
        auto& msg = msgs[i];
        if (msg.data.empty()) continue;

        if (msg.data[0] == AI_BULK)
        {
            auto it = last_ai.find(msg.sender);
            if (it != last_ai.end() && it->second != i)
                continue;
        }

        if (GetTickCount() - t0 >= DISPATCH_BUDGET_MS)
        {
            for (size_t j = i; j < msgs.size(); ++j)
            {
                if (!msgs[j].data.empty())
                {
#if XRR_RPC_STATS
                    s_rpc_stats.by_type[msgs[j].data[0]].deferred++;
#endif
                    m_deferred.push_back(std::move(msgs[j]));
                }
            }
            XRR_RPC_STATS_ONLY(did_defer = true);
            break;
        }

        dispatch_one(L, msg.sender, msg.data);
    }

#if XRR_RPC_STATS
    s_rpc_stats.total_frames++;
    if (did_defer) s_rpc_stats.frames_with_deferrals++;
    if (s_rpc_stats.last_log_time == 0)
        s_rpc_stats.last_log_time = GetTickCount();
    if (GetTickCount() - s_rpc_stats.last_log_time >= 5000)
        s_rpc_stats.log_and_reset();
#endif
}

void XrrRpcDispatcher::dispatch_one(lua_State* L, HSteamNetConnection sender,
                                    const xr_vector<u8>& raw)
{
    if (raw.empty()) return;
    const u8 type_byte = raw[0];
    XrrReader rd(raw.data() + 1, raw.size() - 1);
    dispatch_typed(L, static_cast<XrrMsgType>(type_byte), rd, sender, raw);
    if (!rd.good())
        Msg("[xrRazom][RPC] Malformed message type=0x%02X (truncated payload)", type_byte);
}
