#pragma once
#include <steam/steamnetworkingtypes.h>

struct XrrWriter;
struct JoinBulkChunker;
struct XrrNewsPart;   // sync/xrr_news_i18n.h — locale-ref parts (stash hints)

// PDA marker / map-spot sync (host ↔ peers).
namespace XrrPdaSync
{
    // Lifecycle — wired from XrrNetManager start_host / connect / end_session.
    void on_session_start(bool as_host);
    void on_session_end();

    // Host world replaced under a live session. Spot bookkeeping keys alife ids
    // of the discarded world; stale entries would ride the next join bulk.
    void on_world_reload();

    // Per-frame tick — called from XrrNetManager::update().
    void update();

    // Lua-seam hooks, called from the level_script.cpp wrappers BEFORE they reach
    // CMapManager. Short-circuit under in_remote_apply() so an incoming delta's
    // placement doesn't echo back to the wire.
    void on_lua_spot_added       (u16 id, pcstr spot_type, pcstr hint, bool serializable);
    void on_lua_spot_removed     (u16 id, pcstr spot_type);

    // RAII guard for the "applying remote delta" flag the seam hooks read.
    struct RemoteApplyScope
    {
        RemoteApplyScope();
        ~RemoteApplyScope();
        RemoteApplyScope(const RemoteApplyScope&)            = delete;
        RemoteApplyScope& operator=(const RemoteApplyScope&) = delete;
    };
    bool in_remote_apply();

    // ── Sterrain spot family (direct-id) ─────────────────────────────────────
    // circle_*, primary_object, fast_travel — anchored on alife slots whose ids
    // are deterministic between host and peer, so the peer applies the host's
    // server id directly.

    bool is_sterrain_spot(pcstr spot_type);

    void recv_delta_sterrain_add   (u32 srv_id, pcstr spot_type, pcstr hint);
    void recv_delta_sterrain_remove(u32 srv_id, pcstr spot_type);

    void recv_join_sterrain        (pcstr spot_type, u32 srv_id, pcstr hint);

    // Host: sterrain spots ride the shared JOIN_MAP_SPOTS chunker alongside role
    // markers; the receiver dispatches per entry by spot family.
    void append_sterrain_to_join_bulk(JoinBulkChunker& c);

    // ── Role marker family (story-NPC location spots) ────────────────────────
    // ui_pda2_trader_location, ui_pda2_mechanic_location, etc. Peer defers the
    // apply until the mirror is online, giving up after 30 s.

    bool is_role_spot(pcstr spot_type);
    void recv_delta_role_add   (u32 srv_id, pcstr spot_type);
    void recv_delta_role_remove(u32 srv_id, pcstr spot_type);
    void recv_join_role_marker (pcstr spot_type, u32 srv_id);
    void append_role_to_join_bulk(JoinBulkChunker& c);

    // Peer-side: xrr_squad_sync suppresses a squad's faction spot while its
    // commander carries a role marker. Always false on the host.
    bool role_spot_on_srv(u32 srv_id);

    // Death hook (xrr_on_entity_die, both sides): removes the peer's role
    // markers; no-op on host, where the engine cleans up itself.
    void on_entity_died(u16 local_id);

    // ── Stash spot family (treasure / tent / sleepbag — shadow-anchored) ────
    // Peer resolves the anchor in Lua (xrr_resolve_task_anchor trampoline);
    // everything else is C++.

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

    // Peer: drops anchors whose alife slot was released (level transition);
    // the next join bulk re-resolves to a fresh one.
    void invalidate_stale_stash_anchors();

    bool is_stash_anchor(u16 id);

    // ── Outbound sends (host → peers, peer → host) ────────────────────────────

    void send_sterrain_add   (u32 server_id, pcstr spot_type,
                              const xr_vector<XrrNewsPart>& hint_parts);
    void send_sterrain_remove(u32 server_id, pcstr spot_type);
    void send_role_add       (u32 server_id, pcstr spot_type);
    void send_role_remove    (u32 server_id, pcstr spot_type);
    // hint travels as XrrNewsI18n parts — the peer rebuilds it in its own locale.
    void send_stash_add      (u32 server_id, pcstr spot_type, pcstr section,
                              float x, float y, float z, u32 lvid, u16 gvid,
                              const xr_vector<XrrNewsPart>& hint_parts);
    void send_stash_remove   (u32 server_id, pcstr spot_type, pcstr item_section = nullptr);
    void send_peer_stash_remove(u32 host_id, pcstr spot_type);
    void send_peer_stash_deploy(pcstr section, float x, float y, float z,
                                u32 lvid, u16 gvid, pcstr hint,
                                pcstr spot_type, pcstr item_section);

    // Faction/warfare squad marks are not a PDA-spot family — see xrr_squad_sync.*.
}
