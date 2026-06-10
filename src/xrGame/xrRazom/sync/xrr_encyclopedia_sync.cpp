#include "stdafx.h"
#include "pch_script.h"
#include "xrr_encyclopedia_sync.h"
#include "../net/xrr_net_manager.h"
#include "../net/xrr_net_rpc.h"
#include "../core/xrr_buf.h"
#include "../core/xrr_lua_call.h"

// State (unlocked_notes/unlocked_articles) lives entirely in Lua as
// ui_pda_encyclopedia_tab module-locals, so this module is a thin transport:
// a Lua collector feeds the join bulk and Lua callbacks apply incoming
// sections through the saved vanilla unlock fns.  Loop-freedom is structural
// — the Lua apply callbacks call the SAVED originals, never the wrapped
// ones, so an applied section never re-enters the outbound wrapper.  Host
// fan-out for peer-originated unlocks is done explicitly below
// (rpc_encyclopedia_unlocked with sender).

namespace XrrEncyclopediaSync
{

void emit_join_bulk(HSteamNetConnection conn, u64 netid, lua_State* L)
{
    lua_getglobal(L, "xrr_collect_encyclopedia");
    if (!lua_isfunction(L, -1)) { lua_pop(L, 1); return; }
    if (!xrr_lua_pcall(L, 0, 1, "JoinEncyclopedia: collector")) return;
    if (!lua_istable(L, -1)) { lua_pop(L, 1); return; }
    // stack: result array of section strings

    const int n = static_cast<int>(lua_objlen(L, -1));
    if (n <= 0) { lua_pop(L, 1); return; }  // nothing to send

    XrrWriter w;
    w.w_u16(static_cast<u16>(n));
    for (int i = 1; i <= n; ++i)
    {
        lua_rawgeti(L, -1, i);                     // stack: result, section
        size_t len = 0;
        const char* s = lua_tolstring(L, -1, &len);
        const u16 wlen = s ? static_cast<u16>(len) : 0;
        w.w_u16(wlen);
        if (wlen) w.w_raw(s, wlen);
        lua_pop(L, 1);                             // pop section
    }
    lua_pop(L, 1);                                 // pop result table

    XrrRpcDispatcher::send_reliable(conn, XrrMsgType::JOIN_ENCYCLOPEDIA, w.buf);
    Msg("[xrRazom] SyncJoinEncyclopedia: %d section(s) -> peer %llu", n, netid);
}

void handle_join_bulk(XrrReader& rd, lua_State* L)
{
    const u16 count = rd.r_u16();

    lua_createtable(L, count, 0);                  // arg1: sections array
    for (u16 i = 0; i < count && rd.good(); ++i)
    {
        XrrStrView s = rd.r_str();
        lua_pushlstring(L, s.ptr, s.len);
        lua_rawseti(L, -2, i + 1);
    }
    // stack: sections — arg for OnEncyclopediaBulk(sections)

    if (!xrr_lua_call_safe(L, "OnEncyclopediaBulk", 1))
        Msg("![xrRazom] OnEncyclopediaBulk Lua call failed (handler missing?)");
    else
        Msg("[xrRazom] OnEncyclopediaBulk: applied %u section(s)", count);
}

void handle_unlocked(XrrReader& rd, lua_State* L, HSteamNetConnection sender)
{
    auto* mgr = XrrNetManager::get();
    const u16 count = rd.r_u16();
    if (count == 0) return;

    for (u16 i = 0; i < count && rd.good(); ++i)
    {
        XrrStrView s = rd.r_str();

        lua_pushlstring(L, s.ptr, s.len);
        if (!xrr_lua_call_safe(L, "OnEncyclopediaUnlocked", 1))
            Msg("![xrRazom] OnEncyclopediaUnlocked: Lua call failed (handler missing?)");

        // Host fan-out: re-broadcast to every peer except the originator.
        // Peer side has no fan-out (only one connection — host).
        // XrrStrView points into the inbound packet buffer — copy to a
        // NUL-terminated local before re-sending.
        if (mgr && mgr->is_host() && sender != k_HSteamNetConnection_Invalid)
        {
            char sec[128];
            const size_t ls = (s.len < sizeof(sec) - 1) ? s.len : sizeof(sec) - 1;
            std::memcpy(sec, s.ptr, ls); sec[ls] = '\0';
            mgr->rpc_encyclopedia_unlocked(sec, sender);
        }
    }

    Msg("[xrRazom] EncyclopediaUnlocked: applied %u section(s) (host=%d sender=%u)",
        count, mgr && mgr->is_host() ? 1 : 0, static_cast<unsigned>(sender));
}

}  // namespace XrrEncyclopediaSync
