#pragma once
#include <steam/steamnetworkingtypes.h>

struct XrrReader;

// Host → peer replication of NPC info portions under the npcx_ prefix: the
// companion flag and every companion order. Mirrors run no logic, so without it
// a peer's companion UIs and dialog preconditions see nothing.
namespace XrrNpcInfoSync
{
    // Join snapshot, sent behind LOAD_LEVEL with the actor snapshot.
    void send_snapshot(HSteamNetConnection conn, u64 netid);

    // Peer-side; one wire shape for the snapshot and the deltas.
    void handle(XrrReader& rd);

    // The motivator's net_spawn strips npcx_is_companion from a mirror, so a
    // spawned mirror is re-applied a frame later from drain_spawned().
    void on_mirror_net_spawn(u16 id);
    void drain_spawned();

    // Online companion mirrors, for the peer's roster readers.
    u32 companion_count();
    u16 companion_id_at(u32 index);

    void forget(u16 id);
    void reset();
}
