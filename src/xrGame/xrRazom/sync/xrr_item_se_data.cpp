#include "stdafx.h"
#include "pch_script.h"
#include "xrr_item_se_data.h"
#include "xrr_pstor_serialize.h"
#include "../core/xrr_buf.h"
#include "../core/xrr_lua_call.h"
#include "ai_space.h"
#include "script_engine.h"
#include "Level.h"   // g_pGameLevel
#include <cstring>

// Keys on se_object[id] that must NOT follow an item to another machine.
// "name" is se_save_var's own per-id metadata (the SOURCE object's name); the
// receiver re-derives it from its own freshly-spawned entity. Everything else
// (parts/info/unpatched/charges/…) is item-bound state that should travel.
static bool item_se_strip_key(const char* k, size_t n)
{
    return (n == 4 && std::strncmp(k, "name", 4) == 0);
}

static lua_State* xrr_game_lua()
{
    if (!g_pGameLevel) return nullptr;
    return ai().script_engine().lua();
}

// Push alife_storage_manager.get_state().se_object[id] onto the stack.
// On success leaves exactly that table on top and returns true; on any failure
// leaves the stack as it found it and returns false.
static bool push_se_object_for_id(lua_State* L, u16 id)
{
    const int base = lua_gettop(L);

    lua_getglobal(L, "alife_storage_manager");          // [asm]
    if (!lua_istable(L, -1)) { lua_settop(L, base); return false; }

    lua_getfield(L, -1, "get_state");                   // [asm, get_state]
    if (!lua_isfunction(L, -1)) { lua_settop(L, base); return false; }
    if (lua_pcall(L, 0, 1, 0) != 0)                     // [asm, state]
    {
        Msg("![xrRazom][se-data] get_state: %s", lua_tostring(L, -1));
        lua_settop(L, base);
        return false;
    }
    if (!lua_istable(L, -1)) { lua_settop(L, base); return false; }

    lua_getfield(L, -1, "se_object");                   // [asm, state, se_object]
    if (!lua_istable(L, -1)) { lua_settop(L, base); return false; }

    lua_pushnumber(L, static_cast<lua_Number>(id));     // [asm, state, se_object, id]
    lua_gettable(L, -2);                                // [asm, state, se_object, se_object[id]]
    if (!lua_istable(L, -1)) { lua_settop(L, base); return false; }

    // Collapse the scratch: keep only se_object[id].
    lua_insert(L, base + 1);                            // [se_object[id], asm, state, se_object]
    lua_settop(L, base + 1);                            // [se_object[id]]
    return true;
}

// File-static: xrr_capture_item_se_blob is the only caller now that no channel
// writes a blob inline mid-stream.
static void xrr_write_item_se_data(XrrWriter& w, u16 item_id)
{
    const size_t count_off = w.buf.size();
    w.w_u16(0);

    lua_State* L = xrr_game_lua();
    if (!L) return;

    if (!push_se_object_for_id(L, item_id)) return;     // [se_object[id]]

    u16 count = 0;
    lua_pushnil(L);
    while (lua_next(L, -2) != 0)                         // key @ -2, value @ -1
    {
        // Only string keys (info/parts/unpatched/…). lua_tolstring on a number
        // key would mutate it in place and corrupt lua_next; se_object item keys
        // are all strings, so guard on type first and never convert.
        if (lua_type(L, -2) == LUA_TSTRING)
        {
            size_t klen = 0;
            const char* key = lua_tolstring(L, -2, &klen);
            const int vt = lua_type(L, -1);
            if (!item_se_strip_key(key, klen)
                && vt != LUA_TFUNCTION && vt != LUA_TUSERDATA && vt != LUA_TTHREAD)
            {
                pstor_write_lua_str(w, key, klen);
                pstor_write_value(w, L, -1, 6);          // depth 6: nested PDA "info"
                ++count;
            }
        }
        lua_pop(L, 1);                                   // pop value, keep key for lua_next
    }
    lua_pop(L, 1);                                       // pop se_object[id]

    pstor_patch_u16(w.buf, count_off, count);
}

void xrr_read_item_se_data(XrrReader& rd, u16 new_item_id)
{
    const u16 count = rd.r_u16();
    if (count == 0) return;

    lua_State* L = xrr_game_lua();
    if (!L)
    {
        // Can't deserialise without Lua. This path always runs in-game (spawn
        // handlers), so this is defensive only — bail rather than misread.
        Msg("![xrRazom][se-data] apply for id=%u skipped: no lua_State", new_item_id);
        return;
    }

    // id == u16(-1) means "consume but don't apply" — see the header: no caller
    // uses it since the join bulk stopped carrying blobs inline, but a reader
    // that cannot skip its own field is a trap, so the mode stays.
    const bool apply = (new_item_id != u16(-1));

    for (u16 i = 0; i < count; ++i)
    {
        XrrStrView key = rd.r_str();
        pstor_read_value(rd, L);                         // pushes value @ -1 — always, to drain

        if (apply)
        {
            lua_getglobal(L, "se_save_var");             // [value, se_save_var]
            if (lua_isfunction(L, -1))
            {
                lua_pushnumber(L, static_cast<lua_Number>(new_item_id));
                lua_pushnil(L);                          // name (se_save_var re-derives)
                lua_pushlstring(L, key.ptr, key.len);
                lua_pushvalue(L, -5);                    // the value (copy)
                xrr_lua_pcall(L, 4, 0, "se_save_var apply");
            }
            else
            {
                lua_pop(L, 1);                           // se_save_var (not a fn)
            }
        }
        lua_pop(L, 1);                                   // value
    }
}

// Clear the data keys of se_object[id] — the table itself and its "name" key
// survive. Nil-ing the whole entry instead would manufacture a state the host
// never has: vanilla's own delete (se_save_var(id,…,nil)) leaves the table
// alive with its name and only drops the data key, and mod binders index
// se_load_var's table with no nil guard (Hideout Furniture's
// bind_light_furniture reads get_data(id).is_on every tick), so an absent table
// on the peer is a crash the host never sees. "name" is exactly what the
// capture strips, which makes this the writer's inverse.
static void clear_se_object_for_id(lua_State* L, u16 id)
{
    const int base = lua_gettop(L);
    if (!push_se_object_for_id(L, id)) return;   // no table — nothing to clear

    lua_pushnil(L);
    while (lua_next(L, -2) != 0)                 // [tbl, key, value]
    {
        lua_pop(L, 1);                           // [tbl, key] — key drives lua_next
        // Type-check before converting: lua_tolstring on a number key would
        // mutate it in place and corrupt the traversal (same rule as the writer).
        if (lua_type(L, -1) != LUA_TSTRING) continue;

        size_t klen = 0;
        const char* key = lua_tolstring(L, -1, &klen);
        if (item_se_strip_key(key, klen)) continue;

        lua_pushvalue(L, -1);                    // [tbl, key, key]
        lua_pushnil(L);                          // [tbl, key, key, nil]
        lua_settable(L, -4);                     // tbl[key] = nil — clearing an
                                                 // existing field mid-next is defined
    }

    lua_settop(L, base);
}

void xrr_apply_se_blob_replace(XrrReader& rd, u16 id)
{
    if (lua_State* L = xrr_game_lua())
        clear_se_object_for_id(L, id);
    xrr_read_item_se_data(rd, id);
}

bool xrr_se_data_ready()
{
    lua_State* L = xrr_game_lua();
    if (!L) return false;
    if (!Level().CurrentEntity()) return false;   // world built, save load done

    const int base = lua_gettop(L);
    bool ok = false;

    lua_getglobal(L, "se_save_var");
    const bool has_setter = lua_isfunction(L, -1);
    lua_pop(L, 1);

    if (has_setter)
    {
        lua_getglobal(L, "alife_storage_manager");
        if (lua_istable(L, -1))
        {
            lua_getfield(L, -1, "get_state");
            if (lua_isfunction(L, -1) && lua_pcall(L, 0, 1, 0) == 0 && lua_istable(L, -1))
            {
                lua_getfield(L, -1, "se_object");
                ok = lua_istable(L, -1) != 0;
            }
        }
    }

    lua_settop(L, base);
    return ok;
}

xr_vector<u8> xrr_capture_item_se_blob(u16 item_id)
{
    XrrWriter w;
    xrr_write_item_se_data(w, item_id);
    // Writer always emits the 2-byte count; >2 bytes means real entries follow.
    if (w.buf.size() > 2)
        return std::move(w.buf);
    return {};
}

void xrr_write_se_blob_field(XrrWriter& w, const xr_vector<u8>& blob)
{
    if (blob.empty())
    {
        w.w_u8(0);
        return;
    }
    w.w_u8(1);
    w.w_u16(static_cast<u16>(blob.size()));
    w.buf.insert(w.buf.end(), blob.begin(), blob.end());
}

bool xrr_read_se_blob_field(XrrReader& rd, xr_vector<u8>& out)
{
    out.clear();
    const u8 has = rd.r_u8();
    if (!rd.good()) return false;
    if (!has) return true;
    const u16 len = rd.r_u16();
    if (!rd.good()) return false;
    XrrStrView raw = rd.r_str_raw(len);
    if (!rd.good()) return false;
    const u8* b = reinterpret_cast<const u8*>(raw.ptr);
    out.assign(b, b + raw.len);
    return true;
}
