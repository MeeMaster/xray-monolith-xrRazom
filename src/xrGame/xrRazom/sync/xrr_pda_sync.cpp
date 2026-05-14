#include "stdafx.h"
#include "xrr_pda_sync.h"
#include "xrr_pda_detail.h"
#include "../net/xrr_net_manager.h"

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
        if (is_sterrain_spot(spot_type)) { detail::sterrain_host_added(id, spot_type); return; }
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

}  // namespace XrrPdaSync
