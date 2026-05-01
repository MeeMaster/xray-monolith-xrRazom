#pragma once

// PDA marker / map-spot sync (host ↔ peers).
//
// Skeleton phase: lifecycle plumbing + Lua-seam observation only. The live
// behaviour today still routes through xrRazom/gamedata/scripts/xrr_pda_sync.script;
// subsequent commits replace the Lua module piece by piece (role / faction /
// sterrain → stash → cleanup) by filling in the bodies declared here.
namespace XrrPdaSync
{
    // Lifecycle — wired from XrrNetManager start_host / connect / end_session.
    void on_session_start(bool as_host);
    void on_session_end();

    // Per-frame tick — called from XrrNetManager::update().
    // Future home of: faction-render decision, retry queues (pending role /
    // faction resolves), host-side per-frame add/remove flush.
    void update();

    // Lua-seam hooks. Called from the four luabind wrappers in level_script.cpp
    // BEFORE the wrapper calls into CMapManager. Re-entrancy is guarded by
    // in_remote_apply() — when we apply a remote delta we set the flag so
    // these hooks short-circuit and don't echo the placement back to the wire.
    void on_lua_spot_added       (u16 id, pcstr spot_type, pcstr hint, bool serializable);
    void on_lua_spot_removed     (u16 id, pcstr spot_type);
    void on_lua_spot_removed_all (u16 id);

    // RAII scope guard — set/clear the per-thread "applying remote delta" flag
    // used by the Lua-seam hooks above. Stack-only; cheap.
    struct RemoteApplyScope
    {
        RemoteApplyScope();
        ~RemoteApplyScope();
        RemoteApplyScope(const RemoteApplyScope&)            = delete;
        RemoteApplyScope& operator=(const RemoteApplyScope&) = delete;
    };
    bool in_remote_apply();
}
