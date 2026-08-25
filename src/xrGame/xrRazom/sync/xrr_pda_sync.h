#pragma once
#include <steam/steamnetworkingtypes.h>

struct XrrWriter;
struct JoinBulkChunker;
struct XrrNewsPart;   // sync/xrr_news_i18n.h — locale-ref parts (stash hints)

// PDA marker / map-spot sync (host ↔ peers).
//
// All four spot families (sterrain, role markers, faction warfare, stash) are
// fully ported to C++. The only Lua dependency remaining is the
// xrr_resolve_task_anchor trampoline for stash shadow-spawn resolution.
namespace XrrPdaSync
{
    // Lifecycle — wired from XrrNetManager start_host / connect / end_session.
    void on_session_start(bool as_host);
    void on_session_end();

    // Host world replaced under a live session (in-game save load). All spot
    // bookkeeping keys alife ids of the world being discarded — stale entries
    // would ride the next join bulk and attach to arbitrary objects in the
    // new world. The loaded world's own spots repopulate via the Lua add seam.
    void on_world_reload();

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
    void recv_delta_sterrain_add   (u32 srv_id, pcstr spot_type, pcstr hint);
    void recv_delta_sterrain_remove(u32 srv_id, pcstr spot_type);

    // Receive: per-entry dispatcher for join bulk JOIN_MAP_SPOTS — same
    // shape as recv_delta_sterrain_add but called from xrr_rpc_join.cpp.
    void recv_join_sterrain        (pcstr spot_type, u32 srv_id, pcstr hint);

    // Host: append the host's currently-tracked sterrain spots to the
    // shared JOIN_MAP_SPOTS chunker. Caller is xrr_join_sync.cpp
    // role_markers() — sterrain entries ride the same wire message as role
    // markers; receiver dispatches per-entry by spot family.
    void append_sterrain_to_join_bulk(JoinBulkChunker& c);

    // ── Role marker family (mirror-translated story-NPC location spots) ──────
    // ui_pda2_trader_location, ui_pda2_mechanic_location, etc — placed by
    // stalker_generic.reset_show_spot on online stalkers. Peer applies via
    // MirrorClientId translation; deferred until the mirror is online (with
    // a 30 s deadline before giving up).

    bool is_role_spot(pcstr spot_type);
    void recv_delta_role_add   (u32 srv_id, pcstr spot_type);
    void recv_delta_role_remove(u32 srv_id, pcstr spot_type);
    void recv_join_role_marker (pcstr spot_type, u32 srv_id);
    void append_role_to_join_bulk(JoinBulkChunker& c);

    // Peer-side query: does the story NPC / squad commander with this server id
    // currently carry a role marker on the peer's map? The squad registry
    // render (xrr_squad_sync) calls it to suppress a squad's faction spot while
    // its commander is a trader/mechanic/etc — matching vanilla
    // sim_squad_scripted:show() show_disabled. Always false on the host.
    bool role_spot_on_srv(u32 srv_id);

    // Death hook — called from xrr_alife_send.cpp xrr_on_entity_die for both
    // host and peer. Cleans peer-side role_tracked entries and removes the
    // markers from the local PDA. No-op on host (engine cleans itself up).
    void on_entity_died(u16 local_id);

    // ── Stash spot family (treasure / tent / sleepbag — shadow-anchored) ────
    // Full mirror→direct→shadow chain on peer side. Anchor resolution stays
    // in Lua (xrr_resolve_task_anchor) via a thin trampoline; everything
    // else (host collect, seam dispatch, wire format, apply) is C++.

    bool is_stash_spot(pcstr spot_type);

    void recv_delta_stash_add   (u32 host_id, pcstr spot, pcstr section,
                                 float x, float y, float z, u32 lvid, u16 gvid,
                                 pcstr hint);
    void recv_delta_stash_remove(u32 host_id, pcstr spot, pcstr item_section);

    void recv_join_stash_spot   (u32 host_id, pcstr spot, pcstr section,
                                 float x, float y, float z, u32 lvid, u16 gvid,
                                 pcstr hint);

    // Host: write all known stash spots into a JOIN_STASH_SPOTS message.
    void emit_stash_join_bulk(HSteamNetConnection conn, u64 netid);

    // Peer: drops anchors whose alife slot was released (shadow released on
    // level transition). Next join bulk re-resolves to a fresh anchor.
    void invalidate_stale_stash_anchors();

    // Is this id a stash anchor this channel materialized? An anchor wears the
    // host's id (resolve_or_spawn_stash_anchor refuses to mint any other way),
    // so callers need membership, never a translation.
    bool is_stash_anchor(u16 id);

    // ── Outbound sends (host → peers, peer → host) ────────────────────────────
    // Moved from XrrNetManager — the PDA domain owns the wire format.

    void send_sterrain_add   (u32 server_id, pcstr spot_type,
                              const xr_vector<XrrNewsPart>& hint_parts);
    void send_sterrain_remove(u32 server_id, pcstr spot_type);
    void send_role_add       (u32 server_id, pcstr spot_type);
    void send_role_remove    (u32 server_id, pcstr spot_type);
    // hint travels as XrrNewsI18n parts (raw IDs / journal refs / literal
    // fallback) so the peer rebuilds the stash label in its own locale.
    void send_stash_add      (u32 server_id, pcstr spot_type, pcstr section,
                              float x, float y, float z, u32 lvid, u16 gvid,
                              const xr_vector<XrrNewsPart>& hint_parts);
    void send_stash_remove   (u32 server_id, pcstr spot_type, pcstr item_section = nullptr);
    void send_peer_stash_remove(u32 host_id, pcstr spot_type);
    void send_peer_stash_deploy(pcstr section, float x, float y, float z,
                                u32 lvid, u16 gvid, pcstr hint,
                                pcstr spot_type, pcstr item_section);

    // Faction/warfare squad marks are no longer a PDA-spot family: they are
    // host-authoritative and live in the squad registry (sync/xrr_squad_sync.*,
    // SQUAD_REGISTRY / JOIN_SQUAD_REGISTRY). The old is_faction_spot /
    // recv_*_faction / emit_faction_join_bulk API was retired with that move.
}
