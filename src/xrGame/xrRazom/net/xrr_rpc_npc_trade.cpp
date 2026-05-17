#include "stdafx.h"
#include "pch_script.h"
#include "../core/xrr_lua_call.h"
#include "xrr_net_rpc.h"
#include "xrr_net_manager.h"
#include "../core/xrr_buf.h"
#include "../sync/xrr_npc_lock.h"
#include "../sync/xrr_trade_sync.h"
#include "../sync/xrr_container_sync.h"
#include "../sync/xrr_pda_sync.h"
#include "Level.h"
#include "Actor.h"
#include "InventoryOwner.h"

// ── Container sync handlers ──────────────────────────────────────────────────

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
        // Defer: create_release_item spawns items via alife():create()
        // which needs a server update tick to materialize in inventory.
        xrr_schedule_deferred_box_send(sender, id, false, true, /*kind=*/1);
        return;
    }

    // Box (kind==0): world stashes generate contents lazily via
    // treasure_manager.try_spawn_treasure. Ask Lua whether fresh items
    // were spawned — if so, defer the send so alife can materialize them.
    bool freshly_spawned = false;
    lua_getglobal(L, "xrr_ensure_box_loot");
    if (lua_isfunction(L, -1))
    {
        lua_pushnumber(L, id);
        if (lua_pcall(L, 1, 1, 0) == 0)
        {
            freshly_spawned = lua_toboolean(L, -1) != 0;
            lua_pop(L, 1);
        }
        else
        {
            Msg("[xrRazom] Lua error in xrr_ensure_box_loot: %s", lua_tostring(L, -1));
            lua_pop(L, 1);
        }
    }
    else
        lua_pop(L, 1);

    if (freshly_spawned)
        xrr_schedule_deferred_box_send(sender, id, true, true);
    else
        xrr_send_container_contents(sender, id, 0, false, true);
}

// Peer receives full container contents from host.
// Both kind==0 (box) and kind==1 (corpse) are handled entirely in C++.
static void handle_container_contents(lua_State* L, XrrReader& rd)
{
    if (!g_pGameLevel) return;

    const u16 id         = rd.r_u16();
    const u8  raw_kind   = rd.r_u8();
    const u8  kind       = raw_kind & 0x01;
    const bool is_treasure = (raw_kind & 0x02) != 0;
    const bool solicited   = (raw_kind & 0x04) != 0;
    const u16 item_count = rd.r_u16();

    Msg("[xrRazom] handle_container_contents: id=%u kind=%u items=%u solicited=%d",
        id, kind, item_count, solicited ? 1 : 0);

    if (kind == 1)
        xrr_reconcile_corpse(id, item_count, rd, 0);
    else
        xrr_reconcile_box(id, item_count, rd);

    if (solicited)
        xrr_mark_container_synced(id);

    if (is_treasure && item_count > 0)
    {
        lua_pushnumber(L, id);
        xrr_lua_call_safe(L, "xrr_on_treasure_box_received", 1);
    }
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

// ── NPC lock handlers ────────────────────────────────────────────────────────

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
        xrr_clear_pending_npc_lock();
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

// ── Trader sync handlers ─────────────────────────────────────────────────────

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

// ── Dispatcher ───────────────────────────────────────────────────────────────

bool xrr_dispatch_npc_trade_msg(lua_State* L, XrrMsgType type, XrrReader& rd,
                                HSteamNetConnection sender)
{
    switch (type)
    {
    case XrrMsgType::CONTAINER_REQUEST:  handle_container_request(L, rd, sender); return true;
    case XrrMsgType::CONTAINER_CONTENTS: handle_container_contents(L, rd); return true;
    case XrrMsgType::CONTAINER_DELTA:    handle_container_delta(L, rd, sender); return true;
    case XrrMsgType::NPC_LOCK:           handle_npc_lock(L, rd, sender); return true;
    case XrrMsgType::NPC_LOCK_RESULT:    handle_npc_lock_result(L, rd); return true;
    case XrrMsgType::NPC_UNLOCK:         handle_npc_unlock(L, rd, sender); return true;
    case XrrMsgType::TRADER_STOCK:       handle_trader_stock(L, rd, sender); return true;
    case XrrMsgType::TRADER_STOCK_RESP:  handle_trader_stock_resp(L, rd); return true;
    case XrrMsgType::TRADER_BUY:         handle_trader_buy(L, rd, sender); return true;
    case XrrMsgType::TRADER_SELL:        handle_trader_sell(L, rd, sender); return true;
    case XrrMsgType::TRADER_DELTA:       handle_trader_delta(L, rd); return true;
    default: return false;
    }
}
