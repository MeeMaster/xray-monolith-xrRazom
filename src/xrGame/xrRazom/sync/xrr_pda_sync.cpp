#include "stdafx.h"
#include "xrr_pda_sync.h"
#include "xrr_pda_detail.h"
#include "../net/xrr_net_manager.h"
#include "../core/xrr_buf.h"

// Coordinator — lifecycle, Lua-seam dispatch, per-tick routing.
// The four spot families (sterrain, role, faction, stash) live in their own
// translation units; this file calls into them via XrrPdaSync::detail::.

namespace XrrPdaSync
{
namespace
{
    // Per-thread flag: true while we're applying a remote map-spot delta.
    // The Lua-seam hooks (on_lua_spot_added/removed) short-circuit when set
    // so we don't echo placements back to the wire.
    thread_local bool tl_in_remote_apply = false;
}

// ── RemoteApplyScope (defined in xrr_pda_sync.h) ────────────────────────────

RemoteApplyScope::RemoteApplyScope()  { tl_in_remote_apply = true;  }
RemoteApplyScope::~RemoteApplyScope() { tl_in_remote_apply = false; }
bool in_remote_apply()                { return tl_in_remote_apply;  }

// ── Lifecycle ───────────────────────────────────────────────────────────────

void on_session_start(bool as_host)
{
    Msg("[xrRazom][PDA] session start as_host=%d", as_host ? 1 : 0);
}

void on_session_end()
{
    detail::sterrain_clear();
    detail::role_clear();
    detail::faction_clear();
    detail::stash_clear();
    Msg("[xrRazom][PDA] session end");
}

// ── Per-tick ────────────────────────────────────────────────────────────────

void update()
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || mgr->is_host() || !mgr->is_session_active()) return;

    const u32 now = Device.dwTimeGlobal;
    detail::role_tick(now);
    detail::faction_tick(now);
}

// ── Lua-seam hooks ──────────────────────────────────────────────────────────

void on_lua_spot_added(u16 id, pcstr spot_type, pcstr hint, bool serializable)
{
    if (tl_in_remote_apply) return;

    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_session_active()) return;

    if (mgr->is_host())
    {
        if (is_sterrain_spot(spot_type)) { detail::sterrain_host_added(id, spot_type, hint); return; }
        if (is_role_spot(spot_type))     { detail::role_host_added(id, spot_type);     return; }
        if (is_faction_spot(spot_type))  { detail::faction_host_added(id, spot_type);  return; }
        if (is_stash_spot(spot_type))    { detail::stash_host_added(id, spot_type, hint); return; }
    }
}

void on_lua_spot_removed(u16 id, pcstr spot_type)
{
    if (tl_in_remote_apply) return;

    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_session_active()) return;

    if (mgr->is_host())
    {
        if (is_sterrain_spot(spot_type)) { detail::sterrain_host_removed(id, spot_type); return; }
        if (is_role_spot(spot_type))     { detail::role_host_removed(id, spot_type);     return; }
        if (is_faction_spot(spot_type))  { detail::faction_host_removed(id, spot_type);  return; }
        if (is_stash_spot(spot_type))    { detail::stash_host_removed(id, spot_type);    return; }
    }

    if (!mgr->is_host() && is_stash_spot(spot_type))
    {
        detail::stash_peer_removed(id, spot_type);
    }
}

void on_lua_spot_removed_all(u16 id)
{
    if (tl_in_remote_apply) return;
}

// ── Entity death ────────────────────────────────────────────────────────────

void on_entity_died(u16 local_id)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_session_active()) return;

    if (mgr->is_host())
    {
        detail::faction_host_entity_died(local_id);
        return;
    }

    detail::role_peer_entity_died(local_id);
    detail::faction_peer_entity_died(local_id);
}

// ── Outbound sends ─────────────────────────────────────────────────────────
// Wire format: MAP_SPOT_DELTA = action byte + per-action fields.
// Action codes kept in sync with handle_map_spot_delta in xrr_net_rpc.cpp.

namespace {
    constexpr u8 ACT_ROLE_ADD        = 0x01;
    constexpr u8 ACT_ROLE_REMOVE     = 0x02;
    constexpr u8 ACT_FACTION_ADD     = 0x03;
    constexpr u8 ACT_FACTION_REMOVE  = 0x04;
    constexpr u8 ACT_STERRAIN_ADD    = 0x05;
    constexpr u8 ACT_STERRAIN_REMOVE = 0x06;
    constexpr u8 ACT_STASH_ADD       = 0x07;
    constexpr u8 ACT_STASH_REMOVE    = 0x08;
}

void send_sterrain_add(u32 server_id, pcstr spot_type, pcstr hint)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host() || !mgr->has_active_peers()) return;
    Msg("[xrRazom][PDA] send STERRAIN_ADD srv=%u spot=%s hint=%s",
        server_id, spot_type ? spot_type : "", hint ? hint : "");
    XrrWriter w;
    w.w_u8(ACT_STERRAIN_ADD);
    w.w_u32(server_id);
    w.w_str(spot_type ? spot_type : "");
    w.w_str(hint ? hint : "");
    mgr->send_rpc_all(XrrMsgType::MAP_SPOT_DELTA, w.buf);
}

void send_sterrain_remove(u32 server_id, pcstr spot_type)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host() || !mgr->has_active_peers()) return;
    Msg("[xrRazom][PDA] send STERRAIN_REMOVE srv=%u spot=%s", server_id, spot_type ? spot_type : "");
    XrrWriter w;
    w.w_u8(ACT_STERRAIN_REMOVE);
    w.w_u32(server_id);
    w.w_str(spot_type ? spot_type : "");
    mgr->send_rpc_all(XrrMsgType::MAP_SPOT_DELTA, w.buf);
}

void send_role_add(u32 server_id, pcstr spot_type)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host() || !mgr->has_active_peers()) return;
    Msg("[xrRazom][PDA] send ROLE_ADD srv=%u spot=%s", server_id, spot_type ? spot_type : "");
    XrrWriter w;
    w.w_u8(ACT_ROLE_ADD);
    w.w_u32(server_id);
    w.w_str(spot_type ? spot_type : "");
    mgr->send_rpc_all(XrrMsgType::MAP_SPOT_DELTA, w.buf);
}

void send_role_remove(u32 server_id, pcstr spot_type)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host() || !mgr->has_active_peers()) return;
    Msg("[xrRazom][PDA] send ROLE_REMOVE srv=%u spot=%s", server_id, spot_type ? spot_type : "");
    XrrWriter w;
    w.w_u8(ACT_ROLE_REMOVE);
    w.w_u32(server_id);
    w.w_str(spot_type ? spot_type : "");
    mgr->send_rpc_all(XrrMsgType::MAP_SPOT_DELTA, w.buf);
}

void send_faction_add(u32 squad_srv, u32 commander_srv, u8 faction_id)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host() || !mgr->has_active_peers()) return;
    Msg("[xrRazom][PDA] send FACTION_ADD squad=%u comm=%u fac=%u", squad_srv, commander_srv, faction_id);
    XrrWriter w;
    w.w_u8(ACT_FACTION_ADD);
    w.w_u32(squad_srv);
    w.w_u32(commander_srv);
    w.w_u8(faction_id);
    mgr->send_rpc_all(XrrMsgType::MAP_SPOT_DELTA, w.buf);
}

void send_faction_remove(u32 squad_srv)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host() || !mgr->has_active_peers()) return;
    Msg("[xrRazom][PDA] send FACTION_REMOVE squad=%u", squad_srv);
    XrrWriter w;
    w.w_u8(ACT_FACTION_REMOVE);
    w.w_u32(squad_srv);
    mgr->send_rpc_all(XrrMsgType::MAP_SPOT_DELTA, w.buf);
}

void send_stash_add(u32 server_id, pcstr spot_type, pcstr section,
                    float x, float y, float z, u32 lvid, u16 gvid,
                    pcstr hint)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host() || !mgr->has_active_peers()) return;
    Msg("[xrRazom][PDA] send STASH_ADD srv=%u spot=%s section=%s hint=%s",
        server_id, spot_type ? spot_type : "", section ? section : "", hint ? hint : "");
    XrrWriter w;
    w.w_u8(ACT_STASH_ADD);
    w.w_u32(server_id);
    w.w_str(spot_type ? spot_type : "");
    w.w_str(section ? section : "");
    w.w_f32(x);
    w.w_f32(y);
    w.w_f32(z);
    w.w_u32(lvid);
    w.w_u16(gvid);
    w.w_str(hint ? hint : "");
    mgr->send_rpc_all(XrrMsgType::MAP_SPOT_DELTA, w.buf);
}

void send_stash_remove(u32 server_id, pcstr spot_type, pcstr item_section)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host() || !mgr->has_active_peers()) return;
    Msg("[xrRazom][PDA] send STASH_REMOVE srv=%u spot=%s item=%s",
        server_id, spot_type ? spot_type : "", item_section ? item_section : "");
    XrrWriter w;
    w.w_u8(ACT_STASH_REMOVE);
    w.w_u32(server_id);
    w.w_str(spot_type ? spot_type : "");
    w.w_str(item_section ? item_section : "");
    mgr->send_rpc_all(XrrMsgType::MAP_SPOT_DELTA, w.buf);
}

void send_peer_stash_remove(u32 host_id, pcstr spot_type)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || mgr->is_host()) return;
    Msg("[xrRazom][PDA] send PEER_STASH_REMOVE host_id=%u spot=%s", host_id, spot_type ? spot_type : "");
    XrrWriter w;
    w.w_u8(ACT_STASH_REMOVE);
    w.w_u32(host_id);
    w.w_str(spot_type ? spot_type : "");
    w.w_str("");
    mgr->send_to_host_reliable(XrrMsgType::MAP_SPOT_DELTA, w.buf);
}

void send_peer_stash_deploy(pcstr section, float x, float y, float z,
                            u32 lvid, u16 gvid, pcstr hint,
                            pcstr spot_type, pcstr item_section)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || mgr->is_host()) return;
    Msg("[xrRazom][PDA] send PEER_STASH_DEPLOY section=%s spot=%s item=%s pos=(%.1f,%.1f,%.1f) lvid=%u",
        section ? section : "", spot_type ? spot_type : "",
        item_section ? item_section : "", x, y, z, lvid);
    XrrWriter w;
    w.w_str(section ? section : "");
    w.w_f32(x);
    w.w_f32(y);
    w.w_f32(z);
    w.w_u32(lvid);
    w.w_u16(gvid);
    w.w_str(hint ? hint : "");
    w.w_str(spot_type ? spot_type : "treasure");
    w.w_str(item_section ? item_section : "");
    mgr->send_to_host_reliable(XrrMsgType::PEER_STASH_DEPLOY, w.buf);
}

}  // namespace XrrPdaSync

// ── Engine-bridge shims (level_script.cpp map-spot Lua seams) ────────────────

void xrr_on_lua_spot_added(u16 id, pcstr spot_type, pcstr hint, bool serializable)
{ XrrPdaSync::on_lua_spot_added(id, spot_type, hint, serializable); }

void xrr_on_lua_spot_removed(u16 id, pcstr spot_type)
{ XrrPdaSync::on_lua_spot_removed(id, spot_type); }

void xrr_on_lua_spot_removed_all(u16 id)
{ XrrPdaSync::on_lua_spot_removed_all(id); }
