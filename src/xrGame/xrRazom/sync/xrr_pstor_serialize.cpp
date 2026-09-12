#include "stdafx.h"
#include "pch_script.h"
#include "xrr_pstor_serialize.h"
#include "xrr_pstor_types.h"
#include "../core/xrr_lua_call.h"   // xrr_lua_pcall (pstor_apply_actor_var)
#include "../player/xrr_player_manager.h"
#include <cstring>

// ── Writer-side utilities ─────────────────────────────────────────────────────

void pstor_patch_u16(xr_vector<u8>& buf, size_t offset, u16 value)
{
    buf[offset]     = u8(value);
    buf[offset + 1] = u8(value >> 8);
}

void pstor_write_lua_str(XrrWriter& w, const char* s, size_t len)
{
    u16 n = static_cast<u16>(len);
    w.w_u16(n);
    const auto* b = reinterpret_cast<const u8*>(s);
    w.buf.insert(w.buf.end(), b, b + n);
}

// ── Writer: Lua → wire ────────────────────────────────────────────────────────

// NPC-pstor filter for the dialog-lock-grant snapshot (xrr_rpc_npc_trade.cpp).
// The actor-pstor join path no longer calls this — actor keys classify through
// the ESSENTIALS ownership allowlist (xrr_pstor_essentials.h) instead.
bool pstor_strip_key(const char* k, size_t n)
{
    // Machine-local xrRazom namespace: never crosses the wire.
    if (n >= 10 && std::memcmp(k, "xrr_local_", 10) == 0) return true;

    // Own-machine-derived vanilla keys with no meaning on the receiving side.
    static const char* const LOCAL_KEYS[] = {
        "grw_in_water", "heli_enemy_flag", "itm_sleepbag_id",
        "force_all_talk", "s_kill_count",
    };
    for (const char* lk : LOCAL_KEYS)
        if (std::strlen(lk) == n && std::memcmp(k, lk, n) == 0) return true;

    static const char OWNER[] = "_owner_net_id";
    if (n >= sizeof(OWNER)-1 && std::memcmp(k + n - (sizeof(OWNER)-1), OWNER, sizeof(OWNER)-1) == 0)
        return true;
    if (n >= 6  && std::memcmp(k, "debug_", 6) == 0) return true;
    if (n >= 13 && std::memcmp(k, "disable_debug", 13) == 0) return true;
    if (n >= 5 && std::memcmp(k, "drug_", 5) == 0 &&
        n >= 11 && std::memcmp(k + n - 11, "_expiration", 11) == 0) return true;
    if (n >= 10 && std::memcmp(k, "companion_", 10) == 0) return true;
    if (n == 21 && std::memcmp(k, "task_companion_slot_1", 21) == 0) return true;
    return false;
}

void pstor_write_value(XrrWriter& w, lua_State* L, int idx, int depth_left)
{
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
        pstor_write_lua_str(w, s, len);
        break;
    }
    case LUA_TTABLE:
        if (depth_left <= 0)
        {
            w.w_u8(PSTOR_NIL);
            break;
        }
        {
            w.w_u8(PSTOR_TABLE);
            const size_t count_offset = w.buf.size();
            w.w_u16(0);

            u16 count = 0;
            lua_pushnil(L);
            while (lua_next(L, idx) != 0)
            {
                int kt = lua_type(L, -2);
                int vt = lua_type(L, -1);
                if ((kt == LUA_TSTRING || kt == LUA_TNUMBER) &&
                    vt != LUA_TFUNCTION && vt != LUA_TUSERDATA && vt != LUA_TTHREAD)
                {
                    pstor_write_value(w, L, -2, depth_left);
                    pstor_write_value(w, L, -1, depth_left - 1);
                    ++count;
                }
                lua_pop(L, 1);
            }
            pstor_patch_u16(w.buf, count_offset, count);
        }
        break;
    default:
        w.w_u8(PSTOR_NIL);
        break;
    }
}

// ── Writer: the m_data variant (CTime-aware) ─────────────────────────────────

static const char MDATA_CTIME_TAG[] = "__xrr_ctime";

// The CTime class metatable, by identity. A pointer rather than a registry
// ref: the script VM is rebuilt per game start, and releasing a ref into a
// state that is not the one that minted it would free someone else's slot. A
// stale pointer can only miscompare, and every arm re-reads it.
static const void* s_ctime_mt = nullptr;

void pstor_mdata_arm_ctime(lua_State* L)
{
    s_ctime_mt = nullptr;
    if (!L) return;

    lua_getglobal(L, "game");
    if (!lua_istable(L, -1)) { lua_pop(L, 1); return; }
    lua_getfield(L, -1, "CTime");
    lua_remove(L, -2);
    if (!lua_isfunction(L, -1)) { lua_pop(L, 1); return; }
    if (!xrr_lua_pcall(L, 0, 1, "PStor: game.CTime")) return;
    if (lua_getmetatable(L, -1))
    {
        s_ctime_mt = lua_topointer(L, -1);
        lua_pop(L, 1);
    }
    lua_pop(L, 1);
}

void pstor_mdata_reset_ctime()
{
    s_ctime_mt = nullptr;
}

static bool value_is_ctime(lua_State* L, int idx)
{
    if (!s_ctime_mt) return false;
    if (!lua_getmetatable(L, idx)) return false;
    const bool eq = lua_topointer(L, -1) == s_ctime_mt;
    lua_pop(L, 1);
    return eq;
}

// Lua does the component split: CTime's seven fields are reachable through
// ct:get() alone, and the codec has no luabind cast to reach it from here.
static void write_ctime_tag(XrrWriter& w, lua_State* L, int idx, int depth_left)
{
    lua_getglobal(L, "utils_data");
    if (!lua_istable(L, -1)) { lua_pop(L, 1); w.w_u8(PSTOR_NIL); return; }
    lua_getfield(L, -1, "CTime_to_table");
    lua_remove(L, -2);
    if (!lua_isfunction(L, -1)) { lua_pop(L, 1); w.w_u8(PSTOR_NIL); return; }
    lua_pushvalue(L, idx);
    if (!xrr_lua_pcall(L, 1, 1, "PStor: CTime_to_table")) { w.w_u8(PSTOR_NIL); return; }
    if (!lua_istable(L, -1)) { lua_pop(L, 1); w.w_u8(PSTOR_NIL); return; }

    w.w_u8(PSTOR_TABLE);
    w.w_u16(1);
    w.w_u8(PSTOR_STRING);
    pstor_write_lua_str(w, MDATA_CTIME_TAG, sizeof(MDATA_CTIME_TAG) - 1);
    pstor_write_value(w, L, -1, depth_left - 1);
    lua_pop(L, 1);
}

void pstor_write_mdata_value(XrrWriter& w, lua_State* L, int idx, int depth_left)
{
    if (idx < 0) idx = lua_gettop(L) + 1 + idx;

    if (lua_type(L, idx) == LUA_TUSERDATA)
    {
        if (depth_left <= 0 || !value_is_ctime(L, idx)) w.w_u8(PSTOR_NIL);
        else                                            write_ctime_tag(w, L, idx, depth_left);
        return;
    }
    if (lua_type(L, idx) != LUA_TTABLE || depth_left <= 0)
    {
        pstor_write_value(w, L, idx, depth_left);
        return;
    }

    w.w_u8(PSTOR_TABLE);
    const size_t count_offset = w.buf.size();
    w.w_u16(0);

    u16 count = 0;
    lua_pushnil(L);
    while (lua_next(L, idx) != 0)
    {
        const int kt = lua_type(L, -2);
        const int vt = lua_type(L, -1);
        // The userdata drop sits in this loop, not in the value switch, so a
        // CTime has to be let through HERE as well to reach the tag writer.
        if ((kt == LUA_TSTRING || kt == LUA_TNUMBER) &&
            vt != LUA_TFUNCTION && vt != LUA_TTHREAD &&
            (vt != LUA_TUSERDATA || value_is_ctime(L, lua_gettop(L))))
        {
            pstor_write_value(w, L, -2, depth_left);
            pstor_write_mdata_value(w, L, -1, depth_left - 1);
            ++count;
        }
        lua_pop(L, 1);
    }
    pstor_patch_u16(w.buf, count_offset, count);
}

// ── Reader: wire → Lua ────────────────────────────────────────────────────────

bool pstor_skip_value(XrrReader& rd)
{
    switch (rd.r_u8())
    {
    case PSTOR_NIL:    return rd.good();
    case PSTOR_BOOL:   rd.r_u8();  return rd.good();
    case PSTOR_NUMBER: rd.r_u64(); return rd.good();
    case PSTOR_STRING: rd.r_str(); return rd.good();
    case PSTOR_TABLE:
    {
        const u16 n = rd.r_u16();
        for (u16 i = 0; i < n && rd.good(); ++i)
            if (!pstor_skip_value(rd) || !pstor_skip_value(rd)) return false;
        return rd.good();
    }
    default: return false;
    }
}

bool pstor_apply_actor_var(lua_State* L, const char* key, size_t klen, XrrReader& rd)
{
    lua_getglobal(L, "save_var");
    lua_getglobal(L, "db");
    if (!lua_isfunction(L, -2) || !lua_istable(L, -1))
    {
        lua_pop(L, 2);
        pstor_read_value(rd, L);
        lua_pop(L, 1);
        return false;
    }
    lua_getfield(L, -1, "actor");
    lua_remove(L, -2);                  // stack: save_var, db.actor
    lua_pushlstring(L, key, klen);
    pstor_read_value(rd, L);            // stack: save_var, db.actor, key, value
    if (lua_isnil(L, -3) || lua_isnil(L, -1))
    {
        lua_pop(L, 4);
        return false;
    }
    return xrr_lua_pcall(L, 3, 0, nullptr);
}

void pstor_read_value(XrrReader& rd, lua_State* L)
{
    if (!rd.good()) { lua_pushnil(L); return; }

    const u8 tag = rd.r_u8();
    switch (tag)
    {
    case PSTOR_BOOL:
        lua_pushboolean(L, rd.r_u8() != 0);
        break;
    case PSTOR_NUMBER:
    {
        u64 bits = rd.r_u64();
        double v; std::memcpy(&v, &bits, 8);
        lua_pushnumber(L, v);
        break;
    }
    case PSTOR_STRING:
    {
        XrrStrView s = rd.r_str();
        lua_pushlstring(L, s.ptr, s.len);
        break;
    }
    case PSTOR_TABLE:
    {
        const u16 count = rd.r_u16();
        lua_createtable(L, 0, count);
        for (u16 i = 0; i < count && rd.good(); ++i)
        {
            const u8 kt = rd.r_u8();
            if (kt == PSTOR_STRING)
            {
                XrrStrView ks = rd.r_str();
                lua_pushlstring(L, ks.ptr, ks.len);
            }
            else if (kt == PSTOR_NUMBER)
            {
                u64 bits = rd.r_u64(); double n; std::memcpy(&n, &bits, 8);
                lua_pushnumber(L, n);
            }
            else
            {
                lua_pushnil(L);
                pstor_read_value(rd, L);
                lua_pop(L, 2);
                break;
            }
            pstor_read_value(rd, L);
            if (!lua_isnil(L, -2))
                lua_rawset(L, -3);
            else
                lua_pop(L, 2);
        }
        break;
    }
    default:
        lua_pushnil(L);
        break;
    }
}

// ── Reader: wire → shape ──────────────────────────────────────────────────────

static void shape_put_u16(xr_vector<u8>& out, u16 v)
{
    out.push_back(u8(v));
    out.push_back(u8(v >> 8));
}

// Above every depth pstor_write_value can emit (6 for an se_object value, 9 for
// the m_data rider): a bound, not a tight one. Three input bytes of table header
// per level is what an unbounded walk costs on a blob this side did not write.
static constexpr int PSTOR_SHAPE_MAX_DEPTH = 16;

// is_key mirrors pstor_write_value's own table loop: it writes a full value for
// the key too, restricted to string/number by its filter. depth_left is spent
// the same way that writer spends it — a level per table, keys at the parent's.
static bool copy_value_shape(XrrReader& rd, xr_vector<u8>& out, bool is_key, int depth_left)
{
    const u8 tag = rd.r_u8();
    if (!rd.good()) return false;
    out.push_back(tag);

    switch (tag)
    {
    case PSTOR_NIL:
        return true;
    case PSTOR_BOOL:
        out.push_back(rd.r_u8());
        return rd.good();
    case PSTOR_NUMBER:
    {
        const u64 bits = rd.r_u64();
        if (!rd.good()) return false;
        if (is_key)
            for (int i = 0; i < 8; ++i) out.push_back(u8(bits >> (i * 8)));
        return true;
    }
    case PSTOR_STRING:
    {
        const XrrStrView s = rd.r_str();
        if (!rd.good()) return false;
        shape_put_u16(out, s.len);
        const auto* b = reinterpret_cast<const u8*>(s.ptr);
        out.insert(out.end(), b, b + s.len);
        return true;
    }
    case PSTOR_TABLE:
    {
        if (depth_left <= 0) return false;
        const u16 count = rd.r_u16();
        if (!rd.good()) return false;
        shape_put_u16(out, count);
        for (u16 i = 0; i < count; ++i)
            if (!copy_value_shape(rd, out, true, depth_left)
                || !copy_value_shape(rd, out, false, depth_left - 1))
                return false;
        return true;
    }
    default:
        return false;
    }
}

bool pstor_copy_value_shape(XrrReader& rd, xr_vector<u8>& out)
{
    return copy_value_shape(rd, out, false, PSTOR_SHAPE_MAX_DEPTH);
}
