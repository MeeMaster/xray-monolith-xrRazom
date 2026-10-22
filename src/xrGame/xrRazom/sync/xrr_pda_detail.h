#pragma once

// Per-family hooks the PDA sync coordinator calls; not public API.

namespace XrrPdaSync { namespace detail
{
    // Session cleanup.
    void sterrain_clear();
    void role_clear();
    void stash_clear();

    // Host-side Lua-seam dispatch.
    void sterrain_host_added  (u16 id, pcstr spot_type, pcstr hint);
    void sterrain_host_removed(u16 id, pcstr spot_type);
    void role_host_added      (u16 id, pcstr spot_type);
    void role_host_removed    (u16 id, pcstr spot_type);
    void stash_host_added     (u16 id, pcstr spot_type, pcstr hint);
    void stash_host_removed   (u16 id, pcstr spot_type);
    void stash_peer_removed   (u16 id, pcstr spot_type);

    // Host: resends a hint only for a spot this family sent and only when the text differs.
    void sterrain_host_hint   (u16 id, pcstr spot_type, pcstr hint);
    void stash_host_hint      (u16 id, pcstr spot_type, pcstr hint);

    // Peer: a hint for a stash spot still waiting for its object. False when none waits.
    bool stash_parked_hint(u32 host_id, pcstr spot, pcstr hint);

    // Per-tick hooks.
    void role_tick   (u32 now);
    void stash_tick  ();

    // Entity-death hooks.
    void role_peer_entity_died      (u16 local_id);
}}
