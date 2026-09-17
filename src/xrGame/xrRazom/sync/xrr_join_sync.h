#pragma once
#include <steam/steamnetworkingtypes.h>
// xrr_buf.h is not self-contained — it needs xrCore.h already in the TU — so
// this header inherits that requirement. Every includer is behind stdafx.h.
#include "../core/xrr_buf.h"       // XrrStrView — the borrowed section below

struct lua_State;

// Host-side join-time bulk sync.
// Called by XrrPlayerManager::sync_join_all after the connection is resolved.
// Each function reads current host game state and sends one packet to conn.
namespace XrrJoinSync
{
    // The 6-field tail that TASK_UPDATE, TASK_ENEMY_SPOT and every JOIN_TASKS
    // entry carry: where a peer may shadow-spawn an anchor for an off-level
    // story target it cannot otherwise mirror (smart-terrain respawns are
    // suppressed there). Empty section + zeros means "no shadow possible".
    // This was one shared writer and three hand-written readers, each of which
    // then pushed the same six values to Lua in the same order.
    //
    // section is BORROWED, never owned: the resolved CSE's name when sending,
    // the message buffer when receiving. Both outlive the write/push that
    // consumes it, and nothing keeps one of these past its handler.
    struct TaskShadowMeta
    {
        XrrStrView section{ "", 0 };
        Fvector    pos    { 0.f, 0.f, 0.f };
        u32        lvid   { 0 };
        u16        gvid   { 0 };

        // Resolves the target's server entity. target_id 0, no alife, or an id
        // with no CSE all yield the empty form rather than failing.
        static TaskShadowMeta of_target(u32 target_id);

        void write(XrrWriter& w) const;
        bool read(XrrReader& rd);
        void push(lua_State* L) const;   // the same six values, in wire order
    };

    // Dead-statics reconciliation — MUST run before every sweep whose adopts
    // need the freed ids (entities, containers, stash, world items/objects):
    // first Phase B emit.
    void static_live_set(HSteamNetConnection conn, u64 netid);

    void info_portions(HSteamNetConnection conn, u64 netid);
    void actor_pstor  (HSteamNetConnection conn, u64 netid, lua_State* L);
    void tasks        (HSteamNetConnection conn, u64 netid, lua_State* L);
    void difficulty    (HSteamNetConnection conn, u64 netid, lua_State* L);
    void emission     (HSteamNetConnection conn, u64 netid, lua_State* L);
    void time_sync    (HSteamNetConnection conn, u64 netid);
    void weather_sync (HSteamNetConnection conn, u64 netid);
    void role_markers (HSteamNetConnection conn, u64 netid, lua_State* L);
    void stash_spots  (HSteamNetConnection conn, u64 netid, lua_State* L);
    void interactables(HSteamNetConnection conn, u64 netid, lua_State* L);
    void anomaly_zones(HSteamNetConnection conn, u64 netid, lua_State* L);
    void containers         (HSteamNetConnection conn, u64 netid);
    void traders            (HSteamNetConnection conn, u64 netid);
    void world_items        (HSteamNetConnection conn, u64 netid);
    void explosives_auth    (HSteamNetConnection conn, u64 netid);
    void helis              (HSteamNetConnection conn, u64 netid);
    void artifact_paths     (HSteamNetConnection conn, u64 netid, lua_State* L);
    void destroyed_objects  (HSteamNetConnection conn, u64 netid);
    void physics_objects    (HSteamNetConnection conn, u64 netid);
    void telekinesis_objects(HSteamNetConnection conn, u64 netid);
    void torrid_zones       (HSteamNetConnection conn, u64 netid);
    void zone_states        (HSteamNetConnection conn, u64 netid);
    void achievements       (HSteamNetConnection conn, u64 netid, lua_State* L);
    void routes             (HSteamNetConnection conn, u64 netid, lua_State* L);
    void encyclopedia       (HSteamNetConnection conn, u64 netid, lua_State* L);

    // Maps a task target id to a peer-mirrorable anchor id. A target that is an
    // online_offline_group (squad) can't anchor a peer map spot: the mirror
    // registry indexes individual NPCs, never group ids, so the squad id never
    // resolves to a mirror and the marker falls back to shadow-spawning the
    // whole squad section (wrong granularity, stale). Resolve the squad to its
    // commander (lowest-id live member — the same anchor warfare faction spots
    // use) so the peer binds the marker to the already-mirrored member when the
    // squad is online, or shadow-spawns a single creature when offline. Non-
    // squad targets (NPCs, items) pass through unchanged. Host-side only.
    u32 resolve_task_marker_anchor(u32 target_id);

    // True when the task id is listed in the Lua _G.xrr_local_tasks registry — a
    // personal task that must never leave the machine that gave it (a map
    // annotation implemented as a task; see xrr_patch_paw.script). Consulted by
    // the wire senders themselves rather than by their callers, so no current or
    // future egress can forget it. Safe before the registry exists.
    bool xrr_task_is_local(pcstr task_id);
}

// Host: the actor-scoped snapshot group — info portions, host-owned pstor
// essentials, the peer's own bucket, then the SNAPSHOT_END sentinel (the m_data
// blob rides the gear bundle inside LOAD_LEVEL itself). Sent immediately behind
// LOAD_LEVEL so it reaches the peer while it
// is still building its world, where the peer holds it and replays it at the
// gate flip, ahead of every actor_on_first_update reader
// (docs/plans/xrr_actor_state_before_first_update.md). Requires a live host
// actor: actor_pstor collects through Lua db.actor and ships nothing without it,
// so the one caller that has none (the save-load bundle, flushed from the
// alife-load seam) marks the group owed and handle_client_ready pays it instead.
void xrr_send_actor_snapshot(HSteamNetConnection conn, u64 netid, lua_State* L);
