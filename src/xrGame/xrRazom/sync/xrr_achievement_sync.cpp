#include "stdafx.h"
#include "pch_script.h"
#include "xrr_achievement_sync.h"
#include "../net/xrr_net_manager.h"
#include "../net/xrr_net_rpc.h"
#include "../core/xrr_buf.h"
#include "../core/xrr_lua_call.h"

namespace
{
    // RAII guard mirroring InfoPortionApplyScope in xrr_rpc_join.cpp.  Set
    // around the Lua apply call so the actor_on_achievement_earned hook
    // fired from inside the apply path doesn't re-send back onto the wire.
    struct AchievementApplyScope
    {
        XrrNetManager* mgr;
        explicit AchievementApplyScope(XrrNetManager* m) : mgr(m)
        {
            if (mgr) mgr->m_applying_remote_achievement = true;
        }
        ~AchievementApplyScope()
        {
            if (mgr) mgr->m_applying_remote_achievement = false;
        }
    };
}

namespace XrrAchievementSync
{

void emit_join_bulk(HSteamNetConnection conn, u64 netid, lua_State* L)
{
    lua_getglobal(L, "xrr_collect_achievements_unlocked");
    if (!lua_isfunction(L, -1)) { lua_pop(L, 1); return; }
    if (!xrr_lua_pcall(L, 0, 1, "JoinAchievements: collector")) return;
    if (!lua_istable(L, -1)) { lua_pop(L, 1); return; }

    const int n = static_cast<int>(lua_objlen(L, -1));
    if (n <= 0) { lua_pop(L, 1); return; }

    XrrWriter w;
    w.w_u16(static_cast<u16>(n));
    for (int i = 1; i <= n; ++i)
    {
        lua_rawgeti(L, -1, i);
        size_t len = 0;
        const char* s = lua_tolstring(L, -1, &len);
        // w_str expects pcstr (null-terminated) — but lua_tolstring is NUL-terminated
        // by Lua's own contract.  Use raw writer to keep the actual byte length.
        const u16 wlen = static_cast<u16>(len);
        w.w_u16(wlen);
        if (wlen) w.w_raw(s, wlen);
        lua_pop(L, 1);
    }
    lua_pop(L, 1);  // result table

    XrrRpcDispatcher::send_reliable(conn, XrrMsgType::JOIN_ACHIEVEMENTS, w.buf);
    Msg("[xrRazom] SyncJoinAchievements: %d names → peer %llu", n, netid);
}

void handle_join_bulk(XrrReader& rd, lua_State* L)
{
    const u16 count = rd.r_u16();
    if (count == 0) return;

    lua_createtable(L, count, 0);
    for (u16 i = 0; i < count && rd.good(); ++i)
    {
        XrrStrView name = rd.r_str();
        lua_pushlstring(L, name.ptr, name.len);
        lua_rawseti(L, -2, i + 1);
    }
    // stack: array

    // Apply silently — bit-flip only, no news / rank / Bucket 2.
    if (!xrr_lua_call_safe(L, "OnAchievementBulk", 1))
        Msg("![xrRazom] OnAchievementBulk Lua call failed (handler missing?)");
    else
        Msg("[xrRazom] OnAchievementBulk: applied %u names", count);
}

void handle_earned(XrrReader& rd, lua_State* L, HSteamNetConnection sender)
{
    auto* mgr = XrrNetManager::get();
    const u16 count = rd.r_u16();
    if (count == 0) return;

    // Collect names up front so we can re-broadcast on host after the apply
    // scope ends.  XrrStrView points into the inbound packet buffer; valid
    // for the lifetime of this dispatch frame.
    xr_vector<XrrStrView> names;
    names.reserve(count);

    {
        AchievementApplyScope scope(mgr);
        for (u16 i = 0; i < count && rd.good(); ++i)
        {
            XrrStrView name = rd.r_str();
            names.push_back(name);

            // Pick the Lua handler by recipient role.  Host applies its own
            // local rewards (incl. Bucket 3 world-spawn) inside the helper.
            const char* fn = (mgr && mgr->is_host()) ? "OnPeerAchievementEarned"
                                                     : "OnAchievementEarned";
            lua_pushlstring(L, name.ptr, name.len);
            if (!xrr_lua_call_safe(L, fn, 1))
                Msg("![xrRazom] %s: Lua call failed (handler missing?)", fn);
        }
    }

    // Host fan-out: re-broadcast each name to every peer except the
    // originator.  Peer side has no fan-out (only one connection — host).
    if (mgr && mgr->is_host() && sender != k_HSteamNetConnection_Invalid)
    {
        for (const auto& n : names)
        {
            char buf[256];
            const size_t copy_len = (n.len < sizeof(buf) - 1) ? n.len : (sizeof(buf) - 1);
            std::memcpy(buf, n.ptr, copy_len);
            buf[copy_len] = '\0';
            mgr->rpc_achievement_earned(buf, sender);
        }
    }

    Msg("[xrRazom] AchievementEarned: applied %u name(s) (host=%d sender=%u)",
        count, mgr && mgr->is_host() ? 1 : 0,
        static_cast<unsigned>(sender));
}

}  // namespace XrrAchievementSync
