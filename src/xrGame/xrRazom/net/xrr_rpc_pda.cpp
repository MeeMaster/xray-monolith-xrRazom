#include "stdafx.h"
#include "pch_script.h"
#include "../core/xrr_lua_call.h"
#include "xrr_net_rpc.h"
#include "xrr_net_manager.h"
#include "../core/xrr_buf.h"
#include "../sync/xrr_pda_sync.h"
#include "../player/xrr_player_manager.h"

// ── PDA / task message handlers ──────────────────────────────────────────────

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

    xrr_lua_push_u64_str(L, netid);   // steam64 → string (precision)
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

    xrr_lua_push_u64_str(L, netid);   // steam64 → string (precision)
    lua_pushlstring(L, task_id.ptr, task_id.len);
    lua_pushnumber(L, state);
    xrr_lua_call_safe(L, "OnForcedTaskState", 3);
}

static void handle_task_sync_with(lua_State* L, XrrReader& rd)
{
    u64        netid    = rd.r_u64();
    XrrStrView task_id  = rd.r_str();
    u32        giver_id = rd.r_u32();
    u16        stage    = rd.r_u16();

    xrr_lua_push_u64_str(L, netid);   // steam64 → string (precision)
    lua_pushlstring(L, task_id.ptr, task_id.len);
    lua_pushnumber(L, giver_id);
    lua_pushnumber(L, stage);
    xrr_lua_call_safe(L, "OnTaskSyncWith", 4);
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
        XrrStrView hint   = rd.r_str();
        Msg("[xrRazom][PDA] MAP_SPOT_DELTA STERRAIN_ADD srv=%u spot=%.*s", srv_id, (int)spot.len, spot.ptr);
        char spot_buf[128];
        const size_t copy_len = (spot.len < sizeof(spot_buf) - 1) ? spot.len : sizeof(spot_buf) - 1;
        std::memcpy(spot_buf, spot.ptr, copy_len);
        spot_buf[copy_len] = '\0';
        char hint_buf[512];
        const size_t hint_len = (hint.len < sizeof(hint_buf) - 1) ? hint.len : sizeof(hint_buf) - 1;
        std::memcpy(hint_buf, hint.ptr, hint_len);
        hint_buf[hint_len] = '\0';
        XrrPdaSync::recv_delta_sterrain_add(srv_id, spot_buf, hint_buf);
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

// ── Quest sync handlers ─────────────────────────────────────────────────────

static void handle_quest_list_request(lua_State* L, XrrReader& rd, HSteamNetConnection sender)
{
    u32 npc_host_id = rd.r_u32();
    Msg("[xrRazom][Quest] QUEST_LIST_REQUEST npc=%u", npc_host_id);
    lua_pushnumber(L, static_cast<lua_Number>(sender));
    lua_pushnumber(L, npc_host_id);
    xrr_lua_call_safe(L, "OnQuestListRequest", 2);
}

static void handle_quest_list_response(lua_State* L, XrrReader& rd)
{
    u32 npc_host_id = rd.r_u32();
    size_t blob_len = rd.end - rd.p;
    const char* blob = reinterpret_cast<const char*>(rd.p);
    rd.p = rd.end;

    lua_pushnumber(L, npc_host_id);
    lua_pushlstring(L, blob, blob_len);

    Msg("[xrRazom][Quest] QUEST_LIST_RESPONSE npc=%u blob=%u",
        npc_host_id, (u32)blob_len);
    xrr_lua_call_safe(L, "OnQuestListResponse", 2);
}

static void handle_quest_accept(lua_State* L, XrrReader& rd, HSteamNetConnection sender)
{
    XrrStrView task_id     = rd.r_str();
    u32        npc_host_id  = rd.r_u32();
    XrrStrView fetch_sec    = rd.r_str();   // peer-chosen fetch item, "" for non-fetch tasks
    u32        fetch_count  = rd.r_u32();
    Msg("[xrRazom][Quest] QUEST_ACCEPT task=%.*s npc=%u fetch=%.*s x%u",
        (int)task_id.len, task_id.ptr, npc_host_id,
        (int)fetch_sec.len, fetch_sec.ptr, fetch_count);
    lua_pushnumber(L, static_cast<lua_Number>(sender));
    lua_pushlstring(L, task_id.ptr, task_id.len);
    lua_pushnumber(L, npc_host_id);
    lua_pushlstring(L, fetch_sec.ptr, fetch_sec.len);
    lua_pushnumber(L, fetch_count);
    xrr_lua_call_safe(L, "OnQuestAccept", 5);
}

static void handle_quest_skip(lua_State* L, XrrReader& rd, HSteamNetConnection sender)
{
    u32 npc_host_id = rd.r_u32();
    Msg("[xrRazom][Quest] QUEST_SKIP npc=%u", npc_host_id);
    lua_pushnumber(L, static_cast<lua_Number>(sender));
    lua_pushnumber(L, npc_host_id);
    xrr_lua_call_safe(L, "OnQuestSkip", 2);
}

static void handle_quest_reward(lua_State* L, XrrReader& rd)
{
    XrrStrView task_id    = rd.r_str();
    s32        money      = rd.r_s32();
    XrrStrView items_blob = rd.r_str();
    XrrStrView gw_blob    = rd.r_str();

    lua_pushlstring(L, task_id.ptr, task_id.len);
    lua_pushnumber(L, money);
    lua_pushlstring(L, items_blob.ptr, items_blob.len);
    lua_pushlstring(L, gw_blob.ptr, gw_blob.len);

    Msg("[xrRazom][Quest] QUEST_REWARD task=%.*s money=%d items_len=%u gw_len=%u",
        (int)task_id.len, task_id.ptr, money, items_blob.len, gw_blob.len);
    xrr_lua_call_safe(L, "OnQuestReward", 4);
}

static void handle_quest_fetch_update(lua_State* L, XrrReader& rd, HSteamNetConnection sender)
{
    XrrStrView task_id = rd.r_str();
    XrrStrView section = rd.r_str();
    u16        count   = rd.r_u16();
    // Resolve sender conn → peer netid so Lua can key per-peer holdings with the
    // same id OnPlayerDisconnected receives (per-sender cleanup on disconnect).
    u64 netid = 0;
    if (auto* mgr = XrrNetManager::get())
        netid = mgr->get_player_manager()->netid_by_conn(sender);
    Msg("[xrRazom][Quest] QUEST_FETCH_UPDATE task=%.*s section=%.*s count=%u netid=%llu",
        (int)task_id.len, task_id.ptr, (int)section.len, section.ptr, count,
        static_cast<unsigned long long>(netid));
    xrr_lua_push_u64_str(L, netid);   // steam64 → string (precision)
    lua_pushlstring(L, task_id.ptr, task_id.len);
    lua_pushlstring(L, section.ptr, section.len);
    lua_pushnumber(L, count);
    xrr_lua_call_safe(L, "OnQuestFetchUpdate", 4);
}

// ── PDA statistics / rankings / NPC messages ────────────────────────────────

static void handle_stat_increment(lua_State* L, XrrReader& rd)
{
    XrrStrView key = rd.r_str();
    u8  count      = rd.r_u8();
    s16 rank_delta = rd.r_i16();
    s16 rep_delta  = rd.r_i16();
    lua_pushlstring(L, key.ptr, key.len);
    lua_pushnumber(L, count);
    lua_pushnumber(L, rank_delta);
    lua_pushnumber(L, rep_delta);
    xrr_lua_call_safe(L, "OnStatIncrement", 4);
}

static void handle_ranking_request(lua_State* L, XrrReader& rd,
                                   HSteamNetConnection sender)
{
    u32 actor_rank = rd.r_u32();
    lua_pushnumber(L, static_cast<lua_Number>(sender));
    lua_pushnumber(L, actor_rank);
    xrr_lua_call_safe(L, "OnRankingRequest", 2);
}

static void handle_ranking_response(lua_State* L, XrrReader& rd)
{
    size_t blob_len = rd.end - rd.p;
    const char* blob = reinterpret_cast<const char*>(rd.p);
    rd.p = rd.end;
    lua_pushlstring(L, blob, blob_len);
    xrr_lua_call_safe(L, "OnRankingResponse", 1);
}

static void handle_pda_info(lua_State* L, XrrReader& rd)
{
    size_t blob_len = rd.end - rd.p;
    const char* blob = reinterpret_cast<const char*>(rd.p);
    rd.p = rd.end;
    lua_pushlstring(L, blob, blob_len);
    xrr_lua_call_safe(L, "OnPdaInfo", 1);
}

static void handle_pda_action(lua_State* L, XrrReader& rd,
                              HSteamNetConnection sender)
{
    u32 host_item_id = rd.r_u32();
    u8  msg_index    = rd.r_u8();
    u8  action_type  = rd.r_u8();
    lua_pushnumber(L, static_cast<lua_Number>(sender));
    lua_pushnumber(L, host_item_id);
    lua_pushnumber(L, msg_index);
    lua_pushnumber(L, action_type);
    xrr_lua_call_safe(L, "OnPdaAction", 4);
}

// host → peer: RF-receiver frequency table. Opaque blob — xrr_patch_radio unpacks
// it (host→local id resolution + table fill); C++ just hands the bytes to Lua.
static void handle_rf_bind(lua_State* L, XrrReader& rd)
{
    size_t blob_len = rd.end - rd.p;
    const char* blob = reinterpret_cast<const char*>(rd.p);
    rd.p = rd.end;
    lua_pushlstring(L, blob, blob_len);
    xrr_lua_call_safe(L, "OnRfBind", 1);
}

// ── Dispatcher ───────────────────────────────────────────────────────────────

bool xrr_dispatch_pda_msg(lua_State* L, XrrMsgType type, XrrReader& rd,
                          HSteamNetConnection sender)
{
    switch (type)
    {
    case XrrMsgType::TASK_UPDATE:          handle_task_update(L, rd); return true;
    case XrrMsgType::FORCED_TASK:          handle_forced_task(L, rd); return true;
    case XrrMsgType::TASK_SYNC_WITH:       handle_task_sync_with(L, rd); return true;
    case XrrMsgType::MAP_SPOT_DELTA:       handle_map_spot_delta(L, rd); return true;
    case XrrMsgType::PEER_STASH_DEPLOY:    handle_peer_stash_deploy(L, rd, sender); return true;
    case XrrMsgType::QUEST_LIST_REQUEST:   handle_quest_list_request(L, rd, sender); return true;
    case XrrMsgType::QUEST_LIST_RESPONSE:  handle_quest_list_response(L, rd); return true;
    case XrrMsgType::QUEST_ACCEPT:         handle_quest_accept(L, rd, sender); return true;
    case XrrMsgType::QUEST_SKIP:           handle_quest_skip(L, rd, sender); return true;
    case XrrMsgType::QUEST_REWARD:         handle_quest_reward(L, rd); return true;
    case XrrMsgType::QUEST_FETCH_UPDATE:   handle_quest_fetch_update(L, rd, sender); return true;
    case XrrMsgType::STAT_INCREMENT:       handle_stat_increment(L, rd); return true;
    case XrrMsgType::RANKING_REQUEST:      handle_ranking_request(L, rd, sender); return true;
    case XrrMsgType::RANKING_RESPONSE:     handle_ranking_response(L, rd); return true;
    case XrrMsgType::PDA_INFO:             handle_pda_info(L, rd); return true;
    case XrrMsgType::PDA_ACTION:           handle_pda_action(L, rd, sender); return true;
    case XrrMsgType::RF_BIND:              handle_rf_bind(L, rd); return true;
    default: return false;
    }
}
