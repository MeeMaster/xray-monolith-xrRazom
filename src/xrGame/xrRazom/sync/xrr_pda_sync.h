#pragma once
#include <steam/steamnetworkingtypes.h>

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

    // ── Role marker family (mirror-translated story-NPC location spots) ──────
    // ui_pda2_trader_location, ui_pda2_mechanic_location, etc — placed by
    // stalker_generic.reset_show_spot on online stalkers. Peer applies via
    // MirrorClientId translation; deferred until the mirror is online (with
    // a 30 s deadline before giving up).

    bool is_role_spot(pcstr spot_type);
    void recv_delta_role_add   (u32 srv_id, pcstr spot_type);
    void recv_delta_role_remove(u32 srv_id, pcstr spot_type);
    void recv_join_role_marker (pcstr spot_type, u32 srv_id);
    void append_role_to_join_bulk(XrrWriter& w, u16& count);

    // Death hook — called from xrr_alife_send.cpp xrr_on_entity_die for both
    // host and peer. Cleans peer-side role_tracked entries and removes the
    // markers from the local PDA. No-op on host (engine cleans itself up).
    void on_entity_died(u16 local_id);

    // ── Faction spot family (squad-anchored, PDA-tier-gated render) ──────────
    // warfare_<faction>_spot — placed by smart_terrain_warfare.script on the
    // squad's CSE_ALifeOnlineOfflineGroup id. Peer-side rendering filters
    // by PDA tier (tier 2 = friends, tier 3 = friends + neutrals) and
    // faction relations, and suppresses the spot if a role marker already
    // occupies the squad commander.

    bool is_faction_spot(pcstr spot_type);
    void recv_delta_faction_add   (u32 squad_srv, u32 comm_srv, u8 fac_id);
    void recv_delta_faction_remove(u32 squad_srv);
    void recv_join_faction_begin();
    void recv_join_faction_spot   (u32 squad_srv, u32 comm_srv, u8 fac_id);
    void emit_faction_join_bulk   (HSteamNetConnection conn, u64 netid);
}
