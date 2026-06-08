#pragma once

// Internal header — per-family lifecycle hooks called by the coordinator
// (xrr_pda_sync.cpp).  Not part of the public API.

namespace XrrPdaSync { namespace detail
{
    // Session cleanup — each family clears its own module-scoped state.
    void sterrain_clear();
    void role_clear();
    void faction_clear();
    void stash_clear();

    // Host-side Lua-seam dispatch — called from on_lua_spot_added/removed.
    void sterrain_host_added  (u16 id, pcstr spot_type, pcstr hint);
    void sterrain_host_removed(u16 id, pcstr spot_type);
    void role_host_added      (u16 id, pcstr spot_type);
    void role_host_removed    (u16 id, pcstr spot_type);
    void faction_host_added   (u16 id, pcstr spot_type);
    void faction_host_removed (u16 id, pcstr spot_type);
    void stash_host_added     (u16 id, pcstr spot_type, pcstr hint);
    void stash_host_removed   (u16 id, pcstr spot_type);
    void stash_peer_removed   (u16 id, pcstr spot_type);

    // Per-tick hooks — called from update().
    void role_tick   (u32 now);
    void faction_tick(u32 now);

    // Entity-death hooks — called from on_entity_died().
    void role_peer_entity_died      (u16 local_id);
    void faction_host_entity_died   (u16 local_id);
    void faction_peer_entity_died   (u16 local_id);
}}
