#pragma once
#include <steam/steamnetworkingtypes.h>
// xrr_section_placement.h pulls xrr_buf.h, which is not self-contained — it
// needs xrCore.h already in the TU — so this header inherits that requirement.
// Every includer is behind stdafx.h.
#include "../core/xrr_section_placement.h"

struct lua_State;

// Host-side join-time bulk sync.
// Called by XrrPlayerManager::sync_join_all after the connection is resolved.
// Each function reads current host game state and sends one packet to conn.
namespace XrrJoinSync
{
    // The shadow-spawn tail on TASK_UPDATE, TASK_ENEMY_SPOT and every JOIN_TASKS
    // entry: where a peer may anchor an off-level story target it cannot mirror
    // (smart-terrain respawns are suppressed there). The form itself is
    // XrrSectionPlacement, shared with the stash spots; this is the one
    // task-specific half — resolving a target id to one. target_id 0, no alife,
    // or an id with no CSE all yield the empty placement rather than failing.
    // Handing one to Lua is xrr_lua_push_section_placement (core/xrr_lua_call.h).
    XrrSectionPlacement task_shadow_of(u32 target_id);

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
