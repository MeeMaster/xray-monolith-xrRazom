#pragma once
#include <steam/steamnetworkingtypes.h>

struct XrrReader;
class  CGameObject;

// Host → peer replication of NPC info portions under the npcx_ prefix: the
// companion flag and every companion order. Mirrors run no logic, so without it
// a peer's companion UIs and dialog preconditions see nothing.
namespace XrrNpcInfoSync
{
    // Join snapshot, sent behind LOAD_LEVEL with the actor snapshot.
    void send_snapshot(HSteamNetConnection conn, u64 netid);

    // Peer-side; one wire shape for the snapshot and the deltas.
    void handle(XrrReader& rd);

    // Applies a set that arrived while the mirror was offline.
    void on_mirror_net_spawn(CGameObject* obj);

    // Online companion mirrors, for the peer's roster readers.
    u32 companion_count();
    u16 companion_id_at(u32 index);

    // Every host companion, online or not, for the companion cap: the host counts
    // its offline ones too. A corpse keeps the flag, so a dead record held here is
    // left out; one never held counts.
    u32 companion_known_count();

    void forget(u16 id);
    void reset();
}
