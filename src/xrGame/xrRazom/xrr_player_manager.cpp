#include "stdafx.h"
#include "pch_script.h"
#include "xrr_player_manager.h"
#include "xrr_net_rpc.h"
#include "xrr_buf.h"
#include "xrr_pstor_types.h"
#include "ai_space.h"
#include "alife_simulator.h"
#include "alife_graph_registry.h"
#include "alife_registry_container.h"
#include "xrServer_Objects_ALife_Monsters.h"
#include <algorithm>
#include <cstring>

// ── Peer registry ─────────────────────────────────────────────────────────────

void XrrPlayerManager::add_peer(u64 netid, HSteamNetConnection conn, pcstr nickname)
{
    m_peers.push_back({ netid, conn, nickname ? nickname : "" });
}

void XrrPlayerManager::remove_peer(u64 netid)
{
    auto it = std::find_if(m_peers.begin(), m_peers.end(),
                           [netid](const PeerInfo& p) { return p.netid == netid; });
    if (it != m_peers.end())
        m_peers.erase(it);

    auto rit = std::find(m_ready_peers.begin(), m_ready_peers.end(), netid);
    if (rit != m_ready_peers.end())
        m_ready_peers.erase(rit);
}

xr_string XrrPlayerManager::peer_nickname(u64 netid) const
{
    for (const auto& p : m_peers)
        if (p.netid == netid) return p.nickname;
    return {};
}

// ── ID translation ────────────────────────────────────────────────────────────

void XrrPlayerManager::register_id(u16 server_id, u16 local_id)
{
    m_id_table.push_back({ server_id, local_id });
}

void XrrPlayerManager::unregister_server_id(u16 server_id)
{
    auto it = std::find_if(m_id_table.begin(), m_id_table.end(),
                           [server_id](const IdPair& p) { return p.server_id == server_id; });
    if (it != m_id_table.end())
        m_id_table.erase(it);
}

u16 XrrPlayerManager::local_id(u16 server_id) const
{
    for (const auto& p : m_id_table)
        if (p.server_id == server_id) return p.local_id;
    return 0xFFFF;
}

u16 XrrPlayerManager::server_id(u16 local_id) const
{
    for (const auto& p : m_id_table)
        if (p.local_id == local_id) return p.server_id;
    return 0xFFFF;
}

// ── Targeted sync helpers ─────────────────────────────────────────────────────

static HSteamNetConnection find_conn(const xr_vector<XrrPlayerManager::PeerInfo>& peers, u64 netid)
{
    for (const auto& p : peers)
        if (p.netid == netid) return p.conn;
    return k_HSteamNetConnection_Invalid;
}

void XrrPlayerManager::sync_task_with(u64 netid, pcstr task, u32 giver_id, u16 stage)
{
    HSteamNetConnection conn = find_conn(m_peers, netid);
    if (conn == k_HSteamNetConnection_Invalid) return;
    XrrWriter w;
    w.w_u64(netid);
    w.w_str(task);
    w.w_u32(giver_id);
    w.w_u16(stage);
    XrrRpcDispatcher::send_reliable(conn, XrrMsgType::TASK_SYNC_WITH, w.buf);
}

void XrrPlayerManager::sync_emission_psy(u64 netid, bool is_psy, bool active)
{
    HSteamNetConnection conn = find_conn(m_peers, netid);
    if (conn == k_HSteamNetConnection_Invalid) return;
    XrrWriter w;
    w.w_u64(netid);
    w.w_bool(is_psy);
    w.w_bool(active);
    XrrRpcDispatcher::send_reliable(conn, XrrMsgType::EMISSION_SYNC_WITH, w.buf);
}

bool XrrPlayerManager::has_item(pcstr /*section*/) const
{
    // Phase 3: requires inventory snapshot sync via HELLO payload extension.
    return false;
}

// ── Ready-peer guard ──────────────────────────────────────────────────────────

bool XrrPlayerManager::sync_join_all(u64 netid, lua_State* L)
{
    for (u64 id : m_ready_peers)
        if (id == netid) return false;  // duplicate CLIENT_READY — skip

    m_ready_peers.push_back(netid);
    sync_join_info_portions(netid);       // info portions first — no Lua needed
    sync_join_actor_pstor(netid, L);      // pstor second — give_task init has context
    sync_join_tasks(netid, L);
    sync_join_economy(netid, L);
    sync_join_entities(netid, L);
    sync_join_emission(netid, L);
    return true;
}

// ── Join-time bulk sync (C++ reads Lua tables, sends one packet each) ─────────

// Patch a u16 count in-place at the given offset. Used to emit count-prefixed
// payloads without a second pass over the source data.
static void patch_u16_at(xr_vector<u8>& buf, size_t offset, u16 value)
{
    buf[offset]     = u8(value);
    buf[offset + 1] = u8(value >> 8);
}

// Write a Lua string (may contain embedded nulls) as a u16-length-prefixed blob,
// matching XrrWriter::w_str's wire format.
static void write_lua_str(XrrWriter& w, const char* s, size_t len)
{
    u16 n = static_cast<u16>(len);
    w.w_u16(n);
    const auto* b = reinterpret_cast<const u8*>(s);
    w.buf.insert(w.buf.end(), b, b + n);
}

void XrrPlayerManager::sync_join_tasks(u64 netid, lua_State* L)
{
    HSteamNetConnection conn = find_conn(m_peers, netid);
    if (conn == k_HSteamNetConnection_Invalid) return;

    // Walk: task_manager.get_task_manager().task_info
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
    if (lua_pcall(L, 0, 1, 0) != 0)
    {
        Msg("[xrRazom] SyncJoinTasks: get_task_manager() failed: %s", lua_tostring(L, -1));
        lua_pop(L, 2); return;
    }
    // stack: module, tm
    if (lua_isnil(L, -1)) { Msg("[xrRazom] SyncJoinTasks: get_task_manager() returned nil"); lua_pop(L, 2); return; }

    lua_getfield(L, -1, "task_info");
    if (!lua_istable(L, -1)) { Msg("[xrRazom] SyncJoinTasks: task_info not a table (type=%d)", lua_type(L, -1)); lua_pop(L, 3); return; }
    // stack: module, tm, task_info

    XrrWriter w;
    const size_t count_offset = w.buf.size();
    w.w_u16(0);

    u16 count = 0;
    lua_pushnil(L);
    while (lua_next(L, -2) != 0)
    {
        // stack: module, tm, task_info, key, value
        // Values are C++ userdata (CScriptTaskManager entries), not plain tables.
        // lua_getfield still traverses luabind __index on userdata.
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

                write_lua_str(w, task_id, id_len);
                w.w_u32(giver_id);
                w.w_u16(stage);
                ++count;
            }
        }
        lua_pop(L, 1);  // pop value; keep key for next lua_next
    }

    lua_pop(L, 3);  // task_info, tm, module

    if (count == 0) return;

    patch_u16_at(w.buf, count_offset, count);
    XrrRpcDispatcher::send_reliable(conn, XrrMsgType::JOIN_TASK_BULK, w.buf);
    Msg("[xrRazom] SyncJoinTasks: %u tasks → peer %llu", count, netid);
}

// Read <module>.get_<manager>().started — returns false if anything is absent.
static bool lua_read_manager_started(lua_State* L, const char* module, const char* getter)
{
    bool result = false;
    lua_getglobal(L, module);
    if (lua_istable(L, -1))
    {
        lua_getfield(L, -1, getter);
        if (lua_isfunction(L, -1))
        {
            if (lua_pcall(L, 0, 1, 0) == 0)
            {
                if (!lua_isnil(L, -1))
                {
                    lua_getfield(L, -1, "started");
                    result = lua_toboolean(L, -1) != 0;
                    lua_pop(L, 1);
                }
                lua_pop(L, 1);  // result or nil
            }
            else
            {
                lua_pop(L, 1);  // error string
            }
        }
        else
        {
            lua_pop(L, 1);  // non-function field
        }
    }
    lua_pop(L, 1);  // module
    return result;
}

void XrrPlayerManager::sync_join_economy(u64 netid, lua_State* L)
{
    HSteamNetConnection conn = find_conn(m_peers, netid);
    if (conn == k_HSteamNetConnection_Invalid) return;

    lua_getglobal(L, "alife_storage_manager");
    if (!lua_istable(L, -1)) { lua_pop(L, 1); return; }
    lua_getfield(L, -1, "get_state");
    if (!lua_isfunction(L, -1)) { lua_pop(L, 2); return; }
    if (lua_pcall(L, 0, 1, 0) != 0) { lua_pop(L, 2); return; }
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

void XrrPlayerManager::sync_join_emission(u64 netid, lua_State* L)
{
    const bool surge_active = lua_read_manager_started(L, "surge_manager",     "get_surge_manager");
    const bool psi_active   = lua_read_manager_started(L, "psi_storm_manager", "get_psi_storm_manager");
    sync_emission_psy(netid, false, surge_active);
    sync_emission_psy(netid, true,  psi_active);
}

void XrrPlayerManager::sync_join_entities(u64 netid, lua_State* L)
{
    HSteamNetConnection conn = find_conn(m_peers, netid);
    if (conn == k_HSteamNetConnection_Invalid) return;

    // Walk: alife_storage_manager.get_state().se_save_var
    lua_getglobal(L, "alife_storage_manager");
    if (!lua_istable(L, -1)) { lua_pop(L, 1); return; }

    lua_getfield(L, -1, "get_state");
    if (!lua_isfunction(L, -1)) { lua_pop(L, 2); return; }
    if (lua_pcall(L, 0, 1, 0) != 0)
    {
        Msg("[xrRazom] SyncJoinEntities: get_state failed: %s", lua_tostring(L, -1));
        lua_pop(L, 2);
        return;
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
            constexpr size_t LOOT_N  = sizeof(LOOT)  - 1;  // 13
            constexpr size_t DEATH_N = sizeof(DEATH) - 1;  // 14

            if (key_len >= LOOT_N && std::memcmp(key + key_len - LOOT_N, LOOT, LOOT_N) == 0)
                kind = 0;
            else if (key_len >= DEATH_N && std::memcmp(key + key_len - DEATH_N, DEATH, DEATH_N) == 0)
                kind = 1;

            if (kind != 0xFF)
            {
                // Parse leading digits as server-id.
                u32 id = 0;
                size_t i = 0;
                while (i < key_len && key[i] >= '0' && key[i] <= '9')
                {
                    id = id * 10 + u32(key[i] - '0');
                    ++i;
                }
                if (i > 0)  // at least one digit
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

    patch_u16_at(w.buf, count_offset, count);
    XrrRpcDispatcher::send_reliable(conn, XrrMsgType::JOIN_ENTITIES_BULK, w.buf);
    Msg("[xrRazom] SyncJoinEntities: %u entities → peer %llu", count, netid);
}

// ── Info-portion sync (JOIN_INFO_PORTIONS 0x18) ──────────────────────────────

void XrrPlayerManager::sync_join_info_portions(u64 netid)
{
    HSteamNetConnection conn = find_conn(m_peers, netid);
    if (conn == k_HSteamNetConnection_Invalid) return;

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

// ── Actor pstor sync (JOIN_ACTOR_PSTOR 0x17) ──────────────────────────────────

// Returns true if this top-level pstor key should be excluded from the sync.
static bool pstor_strip_key(const char* k, size_t n)
{
    // STogether-only artifact.
    static const char OWNER[] = "_owner_net_id";
    if (n >= sizeof(OWNER)-1 && std::memcmp(k + n - (sizeof(OWNER)-1), OWNER, sizeof(OWNER)-1) == 0)
        return true;
    // Debug flags.
    if (n >= 6  && std::memcmp(k, "debug_", 6) == 0) return true;
    if (n >= 13 && std::memcmp(k, "disable_debug", 13) == 0) return true;
    // Drug expiration timestamps (host time ≠ peer context).
    if (n >= 5 && std::memcmp(k, "drug_", 5) == 0 &&
        n >= 11 && std::memcmp(k + n - 11, "_expiration", 11) == 0) return true;
    // Companion NPC server IDs — entities not yet in peer scene.
    if (n >= 10 && std::memcmp(k, "companion_", 10) == 0) return true;
    if (n == 21 && std::memcmp(k, "task_companion_slot_1", 21) == 0) return true;
    return false;
}

// Recursively write a Lua value at stack index `idx` into the writer.
// depth_left prevents runaway on pathological tables.
static void write_typed_value(XrrWriter& w, lua_State* L, int idx, int depth_left)
{
    // Normalise index so it stays valid after pushing/popping below.
    if (idx < 0) idx = lua_gettop(L) + 1 + idx;

    switch (lua_type(L, idx))
    {
    case LUA_TBOOLEAN:
        w.w_u8(PSTOR_BOOL);
        w.w_bool(lua_toboolean(L, idx) != 0);
        break;
    case LUA_TNUMBER:
    {
        w.w_u8(PSTOR_NUMBER);
        double v = lua_tonumber(L, idx);
        // Write as u64 bits (little-endian) to preserve exact double representation.
        u64 bits;
        std::memcpy(&bits, &v, 8);
        w.w_u64(bits);
        break;
    }
    case LUA_TSTRING:
    {
        size_t len = 0;
        const char* s = lua_tolstring(L, idx, &len);
        w.w_u8(PSTOR_STRING);
        write_lua_str(w, s, len);
        break;
    }
    case LUA_TTABLE:
        if (depth_left <= 0)
        {
            w.w_u8(PSTOR_NIL);  // too deep — skip
            break;
        }
        {
            w.w_u8(PSTOR_TABLE);
            const size_t count_offset = w.buf.size();
            w.w_u16(0);  // placeholder — patched after the single pass below

            u16 count = 0;
            lua_pushnil(L);
            while (lua_next(L, idx) != 0)
            {
                int kt = lua_type(L, -2);
                int vt = lua_type(L, -1);
                if ((kt == LUA_TSTRING || kt == LUA_TNUMBER) &&
                    vt != LUA_TFUNCTION && vt != LUA_TUSERDATA && vt != LUA_TTHREAD)
                {
                    write_typed_value(w, L, -2, depth_left);      // key
                    write_typed_value(w, L, -1, depth_left - 1);  // value
                    ++count;
                }
                lua_pop(L, 1);
            }
            patch_u16_at(w.buf, count_offset, count);
        }
        break;
    default:
        w.w_u8(PSTOR_NIL);
        break;
    }
}

void XrrPlayerManager::sync_join_actor_pstor(u64 netid, lua_State* L)
{
    HSteamNetConnection conn = find_conn(m_peers, netid);
    if (conn == k_HSteamNetConnection_Invalid) return;

    // Call _G.xrr_get_actor_pstor() — returns db.storage[db.actor:id()].pstor or nil.
    lua_getglobal(L, "xrr_get_actor_pstor");
    if (!lua_isfunction(L, -1)) { lua_pop(L, 1); return; }
    if (lua_pcall(L, 0, 1, 0) != 0)
    {
        Msg("[xrRazom] SyncJoinActorPstor: xrr_get_actor_pstor failed: %s", lua_tostring(L, -1));
        lua_pop(L, 1); return;
    }
    if (!lua_istable(L, -1)) { lua_pop(L, 1); return; }
    // stack: pstor_table

    XrrWriter w;
    const size_t count_offset = w.buf.size();
    w.w_u16(0);  // placeholder

    u16 count = 0;
    lua_pushnil(L);
    while (lua_next(L, -2) != 0)
    {
        // key=-2, value=-1
        if (lua_isstring(L, -2))
        {
            size_t klen = 0;
            const char* key = lua_tolstring(L, -2, &klen);
            int vt = lua_type(L, -1);

            if (!pstor_strip_key(key, klen) &&
                vt != LUA_TFUNCTION && vt != LUA_TUSERDATA && vt != LUA_TTHREAD)
            {
                write_lua_str(w, key, klen);      // entry key
                write_typed_value(w, L, -1, 3);  // value, max depth 3
                ++count;
            }
        }
        lua_pop(L, 1);
    }

    lua_pop(L, 1);  // pstor_table

    if (count == 0) return;

    patch_u16_at(w.buf, count_offset, count);
    XrrRpcDispatcher::send_reliable(conn, XrrMsgType::JOIN_ACTOR_PSTOR, w.buf);
    Msg("[xrRazom] SyncJoinActorPstor: %u entries → peer %llu", count, netid);
}
