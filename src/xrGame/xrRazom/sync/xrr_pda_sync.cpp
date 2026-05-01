#include "stdafx.h"
#include "pch_script.h"
#include "xrr_pda_sync.h"

// Skeleton implementation — lifecycle + Lua-seam observation. Bodies stay
// minimal until commits 2 (role/faction/sterrain) and 3 (stash) fill them in.

namespace XrrPdaSync
{
namespace
{
    bool s_session_active = false;
    bool s_as_host        = false;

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
    Msg("[xrRazom][PDA] session end");
}

void update()
{
    // No-op skeleton; commit 2 wires faction render + retry queues + flush.
}

void on_lua_spot_added(u16 id, pcstr spot_type, pcstr hint, bool serializable)
{
    if (tl_in_remote_apply) return;
    if (!s_session_active)  return;
    if (diag_take())
        Msg("[xrRazom][PDA][seam] add%s id=%u spot=%s",
            serializable ? "_ser" : "", id, spot_type ? spot_type : "");
    (void)hint;
}

void on_lua_spot_removed(u16 id, pcstr spot_type)
{
    if (tl_in_remote_apply) return;
    if (!s_session_active)  return;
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
}
