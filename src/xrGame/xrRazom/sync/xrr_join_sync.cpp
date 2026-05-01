#include "stdafx.h"
#include "pch_script.h"
#include "xrr_join_sync.h"
#include "../net/xrr_net_rpc.h"
#include "../core/xrr_buf.h"
#include "../core/xrr_lua_call.h"
#include "xrr_pstor_serialize.h"
#include "xrr_pda_sync.h"
#include "ai_space.h"
#include "alife_simulator.h"
#include "alife_graph_registry.h"
#include "alife_registry_container.h"
#include "alife_object_registry.h"
#include "xrServer_Objects_ALife_Monsters.h"
#include <cstring>

namespace XrrJoinSync
{

// ── Info portions ─────────────────────────────────────────────────────────────

void info_portions(HSteamNetConnection conn, u64 netid)
{
    const CALifeSimulator* alife = ai().get_alife();
    if (!alife) return;

    const CSE_ALifeCreatureActor* actor = alife->graph().actor();
    if (!actor) return;

    const KNOWN_INFO_VECTOR* portions =
        alife->registry().get<CInfoPortionRegistry>().object(actor->ID);
    if (!portions || portions->empty()) return;

    XrrWriter w;
    w.w_u16(static_cast<u16>(portions->size()));
    for (const auto& p : *portions)
        w.w_str(p.c_str());

    XrrRpcDispatcher::send_reliable(conn, XrrMsgType::JOIN_INFO_PORTIONS, w.buf);
    Msg("[xrRazom] SyncJoinInfoPortions: %u portions → peer %llu",
        static_cast<unsigned>(portions->size()), netid);
}

// ── Actor pstor ───────────────────────────────────────────────────────────────

void actor_pstor(HSteamNetConnection conn, u64 netid, lua_State* L)
{
    lua_getglobal(L, "xrr_get_actor_pstor");
    if (!lua_isfunction(L, -1)) { lua_pop(L, 1); return; }
    if (!xrr_lua_pcall(L, 0, 1, "SyncJoinActorPstor: xrr_get_actor_pstor()"))
        return;
    if (!lua_istable(L, -1)) { lua_pop(L, 1); return; }
    // stack: pstor_table

    XrrWriter w;
    const size_t count_offset = w.buf.size();
    w.w_u16(0);

    u16 count = 0;
    lua_pushnil(L);
    while (lua_next(L, -2) != 0)
    {
        if (lua_isstring(L, -2))
        {
            size_t klen = 0;
            const char* key = lua_tolstring(L, -2, &klen);
            int vt = lua_type(L, -1);

            if (!pstor_strip_key(key, klen) &&
                vt != LUA_TFUNCTION && vt != LUA_TUSERDATA && vt != LUA_TTHREAD)
            {
                pstor_write_lua_str(w, key, klen);
                pstor_write_value(w, L, -1, 3);
                ++count;
            }
        }
        lua_pop(L, 1);
    }

    lua_pop(L, 1);  // pstor_table

    if (count == 0) return;

    pstor_patch_u16(w.buf, count_offset, count);
    XrrRpcDispatcher::send_reliable(conn, XrrMsgType::JOIN_ACTOR_PSTOR, w.buf);
    Msg("[xrRazom] SyncJoinActorPstor: %u entries → peer %llu", count, netid);
}

// ── Tasks ─────────────────────────────────────────────────────────────────────

void tasks(HSteamNetConnection conn, u64 netid, lua_State* L)
{
    lua_getglobal(L, "task_manager");
    if (!lua_istable(L, -1))
    {
        Msg("[xrRazom] SyncJoinTasks: task_manager global is type %d (not table)", lua_type(L, -1));
        lua_pop(L, 1); return;
    }

    lua_getfield(L, -1, "get_task_manager");
    if (!lua_isfunction(L, -1))
    {
        Msg("[xrRazom] SyncJoinTasks: get_task_manager field is type %d (not function)", lua_type(L, -1));
        lua_pop(L, 2); return;
    }
    if (!xrr_lua_pcall(L, 0, 1, "SyncJoinTasks: get_task_manager()"))
    {
        lua_pop(L, 1); return;  // module
    }
    if (lua_isnil(L, -1))
    {
        Msg("[xrRazom] SyncJoinTasks: get_task_manager() returned nil");
        lua_pop(L, 2); return;
    }

    lua_getfield(L, -1, "task_info");
    if (!lua_istable(L, -1))
    {
        Msg("[xrRazom] SyncJoinTasks: task_info not a table (type=%d)", lua_type(L, -1));
        lua_pop(L, 3); return;
    }
    // stack: module, tm, task_info

    XrrWriter w;
    const size_t count_offset = w.buf.size();
    w.w_u16(0);

    u16 count = 0;
    lua_pushnil(L);
    while (lua_next(L, -2) != 0)
    {
        // Values are C++ userdata (CScriptTaskManager entries).
        // lua_getfield traverses luabind __index on userdata.
        if (lua_isstring(L, -2) && (lua_istable(L, -1) || lua_isuserdata(L, -1)))
        {
            // Only sync tasks with .t set (mirrors the Lua-side `if tma.t then` filter).
            lua_getfield(L, -1, "t");
            const bool has_t = !lua_isnil(L, -1);
            lua_pop(L, 1);

            if (has_t)
            {
                size_t id_len = 0;
                const char* task_id = lua_tolstring(L, -2, &id_len);

                lua_getfield(L, -1, "task_giver_id");
                u32 giver_id = lua_isnil(L, -1) ? 65535u
                                                 : static_cast<u32>(lua_tointeger(L, -1));
                lua_pop(L, 1);

                lua_getfield(L, -1, "stage");
                u16 stage = lua_isnil(L, -1) ? u16(0)
                                              : static_cast<u16>(lua_tointeger(L, -1));
                lua_pop(L, 1);

                // Host-authoritative target. Peer locks against target_functor
                // re-resolution; see xrr_patch_tasks.script for the wrap and
                // xrr_net_client.script OnJoinTask for the shadow-spawn fallback.
                lua_getfield(L, -1, "current_target");
                u32 target_id = lua_isnil(L, -1) ? 0u
                                                  : static_cast<u32>(lua_tointeger(L, -1));
                lua_pop(L, 1);

                pstor_write_lua_str(w, task_id, id_len);
                w.w_u32(giver_id);
                w.w_u16(stage);
                w.w_u32(target_id);
                write_task_shadow_meta(w, target_id);
                Msg("[xrRazom] SyncJoinTasks: task=%.*s giver=%u stage=%u target=%u",
                    static_cast<int>(id_len), task_id, giver_id, stage, target_id);
                ++count;
            }
        }
        lua_pop(L, 1);  // pop value; keep key for next lua_next
    }

    lua_pop(L, 3);  // task_info, tm, module

    if (count == 0) return;

    pstor_patch_u16(w.buf, count_offset, count);
    XrrRpcDispatcher::send_reliable(conn, XrrMsgType::JOIN_TASK_BULK, w.buf);
    Msg("[xrRazom] SyncJoinTasks: %u tasks → peer %llu", count, netid);
}

// ── Economy ───────────────────────────────────────────────────────────────────

void economy(HSteamNetConnection conn, u64 netid, lua_State* L)
{
    lua_getglobal(L, "alife_storage_manager");
    if (!lua_istable(L, -1)) { lua_pop(L, 1); return; }
    lua_getfield(L, -1, "get_state");
    if (!lua_isfunction(L, -1)) { lua_pop(L, 2); return; }
    if (!xrr_lua_pcall(L, 0, 1, nullptr)) { lua_pop(L, 1); return; }
    if (lua_isnil(L, -1)) { lua_pop(L, 2); return; }

    lua_getfield(L, -1, "diff_game");
    const float diff_game = lua_isnumber(L, -1) ? static_cast<float>(lua_tonumber(L, -1)) : 1.0f;
    lua_pop(L, 1);

    lua_getfield(L, -1, "diff_eco");
    const float diff_eco = lua_isnumber(L, -1) ? static_cast<float>(lua_tonumber(L, -1)) : 1.0f;
    lua_pop(L, 1);

    lua_pop(L, 2);  // state, module

    XrrWriter w;
    w.w_f32(diff_game);
    w.w_f32(diff_eco);
    XrrRpcDispatcher::send_reliable(conn, XrrMsgType::JOIN_ECONOMY, w.buf);
    Msg("[xrRazom] SyncJoinEconomy: diff_game=%.2f diff_eco=%.2f → peer %llu",
        diff_game, diff_eco, netid);
}

// ── Entities ──────────────────────────────────────────────────────────────────

void entities(HSteamNetConnection conn, u64 netid, lua_State* L)
{
    lua_getglobal(L, "alife_storage_manager");
    if (!lua_istable(L, -1)) { lua_pop(L, 1); return; }

    lua_getfield(L, -1, "get_state");
    if (!lua_isfunction(L, -1)) { lua_pop(L, 2); return; }
    if (!xrr_lua_pcall(L, 0, 1, "SyncJoinEntities: get_state()"))
    {
        lua_pop(L, 1); return;  // module
    }
    if (lua_isnil(L, -1)) { lua_pop(L, 2); return; }

    lua_getfield(L, -1, "se_save_var");
    if (!lua_istable(L, -1)) { lua_pop(L, 3); return; }
    // stack: module, state, se_save_var

    XrrWriter w;
    const size_t count_offset = w.buf.size();
    w.w_u16(0);

    u16 count = 0;
    lua_pushnil(L);
    while (lua_next(L, -2) != 0)
    {
        if (lua_isstring(L, -2) && lua_toboolean(L, -1))
        {
            size_t key_len = 0;
            const char* key = lua_tolstring(L, -2, &key_len);

            u8 kind = 0xFF;
            static const char LOOT[]  = "_loot_dropped";
            static const char DEATH[] = "_death_dropped";
            constexpr size_t LOOT_N  = sizeof(LOOT)  - 1;
            constexpr size_t DEATH_N = sizeof(DEATH) - 1;

            if (key_len >= LOOT_N && std::memcmp(key + key_len - LOOT_N, LOOT, LOOT_N) == 0)
                kind = 0;
            else if (key_len >= DEATH_N && std::memcmp(key + key_len - DEATH_N, DEATH, DEATH_N) == 0)
                kind = 1;

            if (kind != 0xFF)
            {
                u32 id = 0;
                size_t i = 0;
                while (i < key_len && key[i] >= '0' && key[i] <= '9')
                {
                    id = id * 10 + u32(key[i] - '0');
                    ++i;
                }
                if (i > 0)
                {
                    w.w_u32(id);
                    w.w_u8(kind);
                    w.w_u8(1);  // flags bit 0 = looted
                    ++count;
                }
            }
        }
        lua_pop(L, 1);
    }

    lua_pop(L, 3);  // se_save_var, state, module

    if (count == 0) return;

    pstor_patch_u16(w.buf, count_offset, count);
    XrrRpcDispatcher::send_reliable(conn, XrrMsgType::JOIN_ENTITIES_BULK, w.buf);
    Msg("[xrRazom] SyncJoinEntities: %u entities → peer %llu", count, netid);
}

// ── Emission ──────────────────────────────────────────────────────────────────

static bool lua_read_manager_started(lua_State* L, const char* module, const char* getter)
{
    bool result = false;
    lua_getglobal(L, module);
    if (lua_istable(L, -1))
    {
        lua_getfield(L, -1, getter);
        if (lua_isfunction(L, -1))
        {
            if (xrr_lua_pcall(L, 0, 1, nullptr))
            {
                if (!lua_isnil(L, -1))
                {
                    lua_getfield(L, -1, "started");
                    result = lua_toboolean(L, -1) != 0;
                    lua_pop(L, 1);
                }
                lua_pop(L, 1);
            }
        }
        else lua_pop(L, 1);
    }
    lua_pop(L, 1);
    return result;
}

void emission(HSteamNetConnection conn, u64 netid, lua_State* L)
{
    const bool surge_active = lua_read_manager_started(L, "surge_manager",     "get_surge_manager");
    const bool psi_active   = lua_read_manager_started(L, "psi_storm_manager", "get_psi_storm_manager");

    auto send = [&](bool is_psy, bool active) {
        XrrWriter w;
        w.w_u64(netid);
        w.w_bool(is_psy);
        w.w_bool(active);
        XrrRpcDispatcher::send_reliable(conn, XrrMsgType::EMISSION_SYNC_WITH, w.buf);
    };
    send(false, surge_active);
    send(true,  psi_active);
}

// ── Role markers (PDA story-NPC location spots) ──────────────────────────────

// Pulls from Lua xrr_pda_sync.collect_role_markers() → array of {spot_type, srv_id}.
// Wire payload matches the existing JOIN_MAP_SPOTS reader at xrr_rpc_join.cpp.
void role_markers(HSteamNetConnection conn, u64 netid, lua_State* L)
{
    Msg("[xrRazom][PDA] SyncJoinRoleMarkers: enter peer=%llu", netid);
    lua_getglobal(L, "xrr_pda_sync");
    if (!lua_istable(L, -1))
    { Msg("[xrRazom][PDA] SyncJoinRoleMarkers: xrr_pda_sync global not a table"); lua_pop(L, 1); return; }

    lua_getfield(L, -1, "collect_role_markers");
    if (!lua_isfunction(L, -1))
    { Msg("[xrRazom][PDA] SyncJoinRoleMarkers: collect_role_markers not a function"); lua_pop(L, 2); return; }
    if (!xrr_lua_pcall(L, 0, 1, "SyncJoinRoleMarkers: collect_role_markers()"))
    { Msg("[xrRazom][PDA] SyncJoinRoleMarkers: pcall failed"); lua_pop(L, 1); return; }
    if (!lua_istable(L, -1))
    { Msg("[xrRazom][PDA] SyncJoinRoleMarkers: collector returned non-table"); lua_pop(L, 2); return; }
    // stack: module, list

    XrrWriter w;
    const size_t count_offset = w.buf.size();
    w.w_u16(0);

    u16 count = 0;
    const int n = static_cast<int>(lua_objlen(L, -1));
    for (int i = 1; i <= n; ++i)
    {
        lua_rawgeti(L, -1, i);
        if (lua_istable(L, -1))
        {
            lua_rawgeti(L, -1, 1);
            size_t slen = 0;
            const char* spot = lua_isstring(L, -1) ? lua_tolstring(L, -1, &slen) : nullptr;
            lua_rawgeti(L, -2, 2);
            const u32 srv_id = lua_isnumber(L, -1) ? static_cast<u32>(lua_tointeger(L, -1)) : 0u;
            lua_pop(L, 2);

            if (spot && slen > 0 && srv_id != 0)
            {
                pstor_write_lua_str(w, spot, slen);
                w.w_u32(srv_id);
                ++count;
            }
        }
        lua_pop(L, 1);
    }

    lua_pop(L, 2);  // list, module

    // Sterrain spots ride the same JOIN_MAP_SPOTS bulk — the receiver
    // (xrr_rpc_join.cpp handle_join_map_spots) dispatches per entry by
    // spot family. Append from the C++ host tracker so we can ship a
    // single message regardless of who owns each family.
    const u16 role_count = count;
    XrrPdaSync::append_sterrain_to_join_bulk(w, count);
    const u16 sterrain_count = static_cast<u16>(count - role_count);

    if (count == 0)
    { Msg("[xrRazom][PDA] SyncJoinRoleMarkers: 0 markers / 0 sterrain → peer %llu", netid); return; }

    pstor_patch_u16(w.buf, count_offset, count);
    XrrRpcDispatcher::send_reliable(conn, XrrMsgType::JOIN_MAP_SPOTS, w.buf);
    Msg("[xrRazom][PDA] SyncJoinRoleMarkers: roles=%u sterrain=%u → peer %llu",
        role_count, sterrain_count, netid);
}

// ── Faction-squad spots (warfare friendly squads on host's level) ────────────

// Pulls from Lua xrr_pda_sync.collect_faction_spots() → array of
// {squad_srv_id, commander_srv_id, faction_id}.
void faction_spots(HSteamNetConnection conn, u64 netid, lua_State* L)
{
    Msg("[xrRazom][PDA] SyncJoinFactionSpots: enter peer=%llu", netid);
    lua_getglobal(L, "xrr_pda_sync");
    if (!lua_istable(L, -1))
    { Msg("[xrRazom][PDA] SyncJoinFactionSpots: xrr_pda_sync global not a table"); lua_pop(L, 1); return; }

    lua_getfield(L, -1, "collect_faction_spots");
    if (!lua_isfunction(L, -1))
    { Msg("[xrRazom][PDA] SyncJoinFactionSpots: collect_faction_spots not a function"); lua_pop(L, 2); return; }
    if (!xrr_lua_pcall(L, 0, 1, "SyncJoinFactionSpots: collect_faction_spots()"))
    { Msg("[xrRazom][PDA] SyncJoinFactionSpots: pcall failed"); lua_pop(L, 1); return; }
    if (!lua_istable(L, -1))
    { Msg("[xrRazom][PDA] SyncJoinFactionSpots: collector returned non-table"); lua_pop(L, 2); return; }
    // stack: module, list

    XrrWriter w;
    const size_t count_offset = w.buf.size();
    w.w_u16(0);

    u16 count = 0;
    const int n = static_cast<int>(lua_objlen(L, -1));
    for (int i = 1; i <= n; ++i)
    {
        lua_rawgeti(L, -1, i);
        if (lua_istable(L, -1))
        {
            lua_rawgeti(L, -1, 1);
            const u32 squad_srv = lua_isnumber(L, -1) ? static_cast<u32>(lua_tointeger(L, -1)) : 0u;
            lua_rawgeti(L, -2, 2);
            const u32 comm_srv  = lua_isnumber(L, -1) ? static_cast<u32>(lua_tointeger(L, -1)) : 0u;
            lua_rawgeti(L, -3, 3);
            const u8  fac_id    = lua_isnumber(L, -1) ? static_cast<u8>(lua_tointeger(L, -1))  : u8(1);
            lua_pop(L, 3);

            if (squad_srv != 0)
            {
                w.w_u32(squad_srv);
                w.w_u32(comm_srv);
                w.w_u8(fac_id);
                ++count;
            }
        }
        lua_pop(L, 1);
    }

    lua_pop(L, 2);  // list, module

    if (count == 0)
    { Msg("[xrRazom][PDA] SyncJoinFactionSpots: 0 squads (no friendlies on host level) → peer %llu", netid); return; }

    pstor_patch_u16(w.buf, count_offset, count);
    XrrRpcDispatcher::send_reliable(conn, XrrMsgType::JOIN_FACTION_SPOTS, w.buf);
    Msg("[xrRazom][PDA] SyncJoinFactionSpots: %u squads → peer %llu", count, netid);
}

// ── Stash spots ──────────────────────────────────────────────────────────────

// Pulls from xrr_pda_sync.collect_stash_spots() → array of
// { host_id, spot_type, section, x, y, z, lvid, gvid }. Same wire shape as
// the per-entry payload of MAP_SPOT_DELTA STASH_ADD so peer's join handler
// can reuse the same Lua-side application path.
void stash_spots(HSteamNetConnection conn, u64 netid, lua_State* L)
{
    Msg("[xrRazom][PDA] SyncJoinStashSpots: enter peer=%llu", netid);
    lua_getglobal(L, "xrr_pda_sync");
    if (!lua_istable(L, -1))
    { Msg("[xrRazom][PDA] SyncJoinStashSpots: xrr_pda_sync global not a table"); lua_pop(L, 1); return; }

    lua_getfield(L, -1, "collect_stash_spots");
    if (!lua_isfunction(L, -1))
    { Msg("[xrRazom][PDA] SyncJoinStashSpots: collect_stash_spots not a function"); lua_pop(L, 2); return; }
    if (!xrr_lua_pcall(L, 0, 1, "SyncJoinStashSpots: collect_stash_spots()"))
    { Msg("[xrRazom][PDA] SyncJoinStashSpots: pcall failed"); lua_pop(L, 1); return; }
    if (!lua_istable(L, -1))
    { Msg("[xrRazom][PDA] SyncJoinStashSpots: collector returned non-table"); lua_pop(L, 2); return; }
    // stack: module, list

    XrrWriter w;
    const size_t count_offset = w.buf.size();
    w.w_u16(0);

    u16 count = 0;
    const int n = static_cast<int>(lua_objlen(L, -1));
    for (int i = 1; i <= n; ++i)
    {
        lua_rawgeti(L, -1, i);
        if (lua_istable(L, -1))
        {
            lua_rawgeti(L, -1, 1);
            const u32 host_id = lua_isnumber(L, -1) ? static_cast<u32>(lua_tointeger(L, -1)) : 0u;
            lua_rawgeti(L, -2, 2);
            size_t spot_len = 0;
            const char* spot = lua_isstring(L, -1) ? lua_tolstring(L, -1, &spot_len) : nullptr;
            lua_rawgeti(L, -3, 3);
            size_t section_len = 0;
            const char* section = lua_isstring(L, -1) ? lua_tolstring(L, -1, &section_len) : nullptr;
            lua_rawgeti(L, -4, 4);
            const float x = lua_isnumber(L, -1) ? static_cast<float>(lua_tonumber(L, -1)) : 0.f;
            lua_rawgeti(L, -5, 5);
            const float y = lua_isnumber(L, -1) ? static_cast<float>(lua_tonumber(L, -1)) : 0.f;
            lua_rawgeti(L, -6, 6);
            const float z = lua_isnumber(L, -1) ? static_cast<float>(lua_tonumber(L, -1)) : 0.f;
            lua_rawgeti(L, -7, 7);
            const u32 lvid = lua_isnumber(L, -1) ? static_cast<u32>(lua_tointeger(L, -1)) : 0u;
            lua_rawgeti(L, -8, 8);
            const u16 gvid = lua_isnumber(L, -1) ? static_cast<u16>(lua_tointeger(L, -1)) : u16(0);
            lua_rawgeti(L, -9, 9);
            size_t hint_len = 0;
            const char* hint = lua_isstring(L, -1) ? lua_tolstring(L, -1, &hint_len) : nullptr;
            lua_pop(L, 9);

            if (host_id != 0 && spot && spot_len > 0)
            {
                w.w_u32(host_id);
                pstor_write_lua_str(w, spot, spot_len);
                pstor_write_lua_str(w, section ? section : "", section_len);
                w.w_f32(x);
                w.w_f32(y);
                w.w_f32(z);
                w.w_u32(lvid);
                w.w_u16(gvid);
                pstor_write_lua_str(w, hint ? hint : "", hint_len);
                ++count;
            }
        }
        lua_pop(L, 1);
    }

    lua_pop(L, 2);  // list, module

    if (count == 0)
    { Msg("[xrRazom][PDA] SyncJoinStashSpots: 0 stashes → peer %llu", netid); return; }

    pstor_patch_u16(w.buf, count_offset, count);
    XrrRpcDispatcher::send_reliable(conn, XrrMsgType::JOIN_STASH_SPOTS, w.buf);
    Msg("[xrRazom][PDA] SyncJoinStashSpots: %u stashes → peer %llu", count, netid);
}

// ── Task shadow-spawn metadata (shared by JOIN_TASK_BULK + TASK_UPDATE) ──────

void write_task_shadow_meta(XrrWriter& w, u32 target_id)
{
    pcstr   section     = "";
    size_t  section_len = 0;
    Fvector pos         = {0.f, 0.f, 0.f};
    u32     lvid        = 0;
    u16     gvid        = 0;

    if (target_id != 0)
    {
        const CALifeSimulator* alife_sim = ai().get_alife();
        if (alife_sim)
        {
            const CSE_ALifeDynamicObject* se = alife_sim->objects().object(
                static_cast<u16>(target_id), true);
            if (se)
            {
                section     = se->s_name.c_str();
                section_len = section ? std::strlen(section) : 0;
                pos         = se->o_Position;
                lvid        = se->m_tNodeID;
                gvid        = se->m_tGraphID;
            }
        }
    }

    pstor_write_lua_str(w, section, section_len);
    w.w_f32(pos.x);
    w.w_f32(pos.y);
    w.w_f32(pos.z);
    w.w_u32(lvid);
    w.w_u16(gvid);
}

}  // namespace XrrJoinSync
