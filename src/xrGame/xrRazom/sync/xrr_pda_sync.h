#pragma once

struct XrrWriter;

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

    // ── Sterrain spot family (direct-id) ─────────────────────────────────────
    // circle_*, primary_object, fast_travel — anchored on alife slots whose
    // ids are deterministic between host and peer (smart terrains, story
    // objects spawned from level config). Peer applies with the host's
    // server id directly, no MirrorClientId translation required.

    // True when the spot string belongs to the sterrain family — used by
    // wire-receive dispatchers to route this family into C++ instead of Lua.
    bool is_sterrain_spot(pcstr spot_type);

    // Receive: peer applies a host-originated delta. Re-entrant under
    // RemoteApplyScope so the level_script.cpp wrappers' seam hooks short-
    // circuit and don't echo the placement back to the wire.
    void recv_delta_sterrain_add   (u32 srv_id, pcstr spot_type);
    void recv_delta_sterrain_remove(u32 srv_id, pcstr spot_type);

    // Receive: per-entry dispatcher for join bulk JOIN_MAP_SPOTS — same
    // shape as recv_delta_sterrain_add but called from xrr_rpc_join.cpp.
    void recv_join_sterrain        (pcstr spot_type, u32 srv_id);

    // Host: append the host's currently-tracked sterrain spots to the
    // shared JOIN_MAP_SPOTS writer. Caller is the writer in xrr_join_sync.cpp
    // role_markers() — sterrain entries ride the same wire message as role
    // markers; receiver dispatches per-entry by spot family.
    void append_sterrain_to_join_bulk(XrrWriter& w, u16& count);
}
