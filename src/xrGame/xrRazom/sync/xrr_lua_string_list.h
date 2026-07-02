#pragma once
// Shared "Lua string-array ↔ wire bulk" scaffold used by the achievement and
// encyclopedia join bulks (route sync ships PAIRS of strings plus a flag, so
// it keeps its own emit/apply but shares the same wire primitives).
//
// Wire shape: [u16 count][count × (u16 len + bytes)] — identical to a run of
// XrrWriter::w_str entries.
#include "../core/xrr_buf.h"
#include "../core/xrr_lua_call.h"
#include "../net/xrr_net_rpc.h"

// Emit: call `collector` (zero-arg global returning a flat array of strings)
// and send its contents via `type` to `conn`. Returns the number of entries
// sent; 0 = nothing sent (missing collector, error, or empty list).
inline int xrr_emit_lua_string_list(HSteamNetConnection conn, XrrMsgType type,
                                    lua_State* L, const char* collector,
                                    const char* err_tag)
{
    if (!xrr_lua_collect_table(L, collector, err_tag)) return 0;

    const int n = static_cast<int>(lua_objlen(L, -1));
    if (n <= 0) { lua_pop(L, 1); return 0; }

    XrrWriter w;
    w.w_u16(static_cast<u16>(n));
    for (int i = 1; i <= n; ++i)
    {
        lua_rawgeti(L, -1, i);
        size_t len = 0;
        const char* s = lua_tolstring(L, -1, &len);
        // Raw length-prefixed write keeps the actual byte length (w_str would
        // strlen; lua_tolstring is NUL-terminated by Lua's contract anyway).
        const u16 wlen = s ? static_cast<u16>(len) : 0;
        w.w_u16(wlen);
        if (wlen) w.w_raw(s, wlen);
        lua_pop(L, 1);
    }
    lua_pop(L, 1);  // result table

    XrrRpcDispatcher::send_reliable(conn, type, w.buf);
    return n;
}

// Apply: read the bulk, rebuild a Lua array, hand it to global `handler(array)`.
// Returns the wire count. When `skip_when_empty`, a zero count is a no-op
// (no table, no Lua call).
inline u16 xrr_apply_lua_string_list(XrrReader& rd, lua_State* L,
                                     const char* handler, bool skip_when_empty)
{
    const u16 count = rd.r_u16();
    if (skip_when_empty && count == 0) return 0;

    lua_createtable(L, count, 0);
    for (u16 i = 0; i < count && rd.good(); ++i)
    {
        XrrStrView s = rd.r_str();
        lua_pushlstring(L, s.ptr, s.len);
        lua_rawseti(L, -2, i + 1);
    }
    // stack: array — sole arg for the handler

    if (!xrr_lua_call_safe(L, handler, 1))
        Msg("![xrRazom] %s Lua call failed (handler missing?)", handler);
    return count;
}
