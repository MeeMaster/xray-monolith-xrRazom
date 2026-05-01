#include "stdafx.h"
#include "pch_script.h"
#include "xrr_pda_sync.h"
#include "../net/xrr_net_manager.h"
#include "../core/xrr_buf.h"
#include "Level.h"
#include "map_manager.h"
#include "map_location.h"
#include <cstring>
#include <unordered_map>
#include <unordered_set>
#include <string>

// Per-family port lands incrementally on top of the skeleton:
//   * sterrain (circle_* / primary_object / fast_travel) — this commit.
//   * role markers, faction spots, render decision, stash family — follow-up
//     commits. Until then the live behaviour for those families still runs
//     through xrRazom/gamedata/scripts/xrr_pda_sync.script.

namespace XrrPdaSync
{
namespace
{
    bool s_session_active = false;
    bool s_as_host        = false;

    // Sterrain spot family — direct-id (peer applies with host's server id
    // directly). Source of truth for is_sterrain_spot() and the host-side
    // dedup table.
    constexpr const char* STERRAIN_SPOTS[] = {
        "circle_stalker",  "circle_bandit",   "circle_csky",   "circle_army",
        "circle_freedom",  "circle_dolg",     "circle_ecolog", "circle_killer",
        "circle_monolith", "circle_renegade", "circle_greh",   "circle_isg",
        "circle_zombied",  "circle_empty",    "circle_target",
        "primary_object",  "fast_travel",
    };

    // Host-side dedup: which sterrain spots have we already broadcast for
    // each alife id. Populated by the Lua-seam hook (on_lua_spot_added)
    // when the spot string matches the sterrain family. Cleared in
    // on_session_end.
    std::unordered_map<u16, std::unordered_set<std::string>> s_host_sterrain_known;

    bool host_sterrain_remember(u16 id, pcstr spot)
    {
        return s_host_sterrain_known[id].insert(spot).second;  // true if newly inserted
    }

    bool host_sterrain_forget(u16 id, pcstr spot)
    {
        auto it = s_host_sterrain_known.find(id);
        if (it == s_host_sterrain_known.end()) return false;
        bool erased = it->second.erase(spot) > 0;
        if (it->second.empty()) s_host_sterrain_known.erase(it);
        return erased;
    }

    // Per-thread: true while we're applying a remote map-spot delta and call
    // the Lua-seam wrappers ourselves. The hooks short-circuit so we don't
    // re-broadcast the placement back to the wire.
    thread_local bool tl_in_remote_apply = false;

    // Cap diagnostic logs so the Lua module's existing broadcasts (which still
    // own the live behaviour) don't drown the log while we observe the seam.
    int s_diag_logs_remaining = 20;

    bool diag_take()
    {
        if (s_diag_logs_remaining <= 0) return false;
        --s_diag_logs_remaining;
        return true;
    }
}

void on_session_start(bool as_host)
{
    s_session_active        = true;
    s_as_host               = as_host;
    s_diag_logs_remaining   = 20;
    Msg("[xrRazom][PDA] session start as_host=%d", as_host ? 1 : 0);
}

void on_session_end()
{
    s_session_active = false;
    s_as_host        = false;
    s_host_sterrain_known.clear();
    Msg("[xrRazom][PDA] session end");
}

bool is_sterrain_spot(pcstr spot_type)
{
    if (!spot_type) return false;
    for (const char* s : STERRAIN_SPOTS)
        if (std::strcmp(s, spot_type) == 0) return true;
    return false;
}

void update()
{
    // No-op skeleton; commit 2 wires faction render + retry queues + flush.
}

void on_lua_spot_added(u16 id, pcstr spot_type, pcstr hint, bool serializable)
{
    if (tl_in_remote_apply) return;
    if (!s_session_active)  return;
    (void)hint;
    (void)serializable;

    if (s_as_host && is_sterrain_spot(spot_type))
    {
        if (host_sterrain_remember(id, spot_type))
        {
            if (XrrNetManager* mgr = XrrNetManager::get())
                mgr->send_map_spot_sterrain_add(id, spot_type);
        }
        return;
    }

    if (diag_take())
        Msg("[xrRazom][PDA][seam] add%s id=%u spot=%s",
            serializable ? "_ser" : "", id, spot_type ? spot_type : "");
}

void on_lua_spot_removed(u16 id, pcstr spot_type)
{
    if (tl_in_remote_apply) return;
    if (!s_session_active)  return;

    if (s_as_host && is_sterrain_spot(spot_type))
    {
        if (host_sterrain_forget(id, spot_type))
        {
            if (XrrNetManager* mgr = XrrNetManager::get())
                mgr->send_map_spot_sterrain_remove(id, spot_type);
        }
        return;
    }

    if (diag_take())
        Msg("[xrRazom][PDA][seam] remove id=%u spot=%s", id, spot_type ? spot_type : "");
}

void on_lua_spot_removed_all(u16 id)
{
    if (tl_in_remote_apply) return;
    if (!s_session_active)  return;
    if (diag_take())
        Msg("[xrRazom][PDA][seam] remove_all id=%u", id);
}

RemoteApplyScope::RemoteApplyScope()  { tl_in_remote_apply = true;  }
RemoteApplyScope::~RemoteApplyScope() { tl_in_remote_apply = false; }
bool in_remote_apply()                { return tl_in_remote_apply;  }

// ── Sterrain receive (peer-side apply) ───────────────────────────────────────

namespace
{
    void apply_sterrain_add_local(u16 id, pcstr spot_type)
    {
        if (!spot_type || !*spot_type) return;
        const shared_str spot_ss(spot_type);
        if (Level().MapManager().HasMapLocation(spot_ss, id)) return;
        RemoteApplyScope scope;  // suppress echo via the level_script.cpp seam hooks
        Level().MapManager().AddMapLocation(spot_ss, id);
    }

    void apply_sterrain_remove_local(u16 id, pcstr spot_type)
    {
        if (!spot_type || !*spot_type) return;
        const shared_str spot_ss(spot_type);
        if (!Level().MapManager().HasMapLocation(spot_ss, id)) return;
        RemoteApplyScope scope;
        Level().MapManager().RemoveMapLocation(spot_ss, id);
    }
}

void recv_delta_sterrain_add(u32 srv_id, pcstr spot_type)
{
    if (s_as_host) return;  // host-originated; we sent it
    apply_sterrain_add_local(static_cast<u16>(srv_id), spot_type);
}

void recv_delta_sterrain_remove(u32 srv_id, pcstr spot_type)
{
    if (s_as_host) return;
    apply_sterrain_remove_local(static_cast<u16>(srv_id), spot_type);
}

void recv_join_sterrain(pcstr spot_type, u32 srv_id)
{
    if (s_as_host) return;
    apply_sterrain_add_local(static_cast<u16>(srv_id), spot_type);
}

// ── Sterrain join-bulk writer (host-side) ────────────────────────────────────

void append_sterrain_to_join_bulk(XrrWriter& w, u16& count)
{
    if (!s_as_host) return;
    for (const auto& kv : s_host_sterrain_known)
    {
        const u16 id = kv.first;
        for (const auto& spot : kv.second)
        {
            w.w_str(spot.c_str());
            w.w_u32(static_cast<u32>(id));
            ++count;
        }
    }
}
}
