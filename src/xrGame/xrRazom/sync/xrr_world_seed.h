#pragma once
#include <steam/steamnetworkingtypes.h>

struct XrrReader;
class  CSE_Abstract;

// Static world seed — host-authoritative replication of script-created world
// fixtures (mod-seeded stashes / anomaly zones / cars / level changers) into
// the peer's own a-life registry, ahead of LOAD_LEVEL, applied at world-create.
// Design: docs/plans/xrr_static_world_seed.md.

// True for a parentless runtime-minted world fixture: the class of object a
// peer's fresh world build cannot produce (the client-create gate refuses the
// seeder scripts) and therefore receives via the seed.
//
// Dual use: host-side it selects the seed cargo; peer-side, evaluated on the
// peer's OWN SE, it answers "is this seed-owned" — the ownership test the
// world-object channel's release paths consult. Both inputs round-trip through
// the Spawn_Write packet, so the two sides agree by construction.
bool xrr_is_static_world_seed_se(CSE_Abstract* se);

// Host-side: walk the a-life registry and send the seed to one peer, chunked
// on the reliable stream. Must be called immediately BEFORE the LOAD_LEVEL
// send on the same connection — ordered delivery is what guarantees the peer
// has the full seed by the time it builds the world.
void xrr_send_world_seed(HSteamNetConnection conn, u64 netid);

namespace xrr
{
namespace worldseed
{
// Peer-side RPC: accumulate one JOIN_WORLD_SEED chunk (count == 0xFFFF is the
// per-burst reset marker the host always sends first).
void peer_stash_chunk(XrrReader& rd);

// Peer-side: apply the stashed seed into the local a-life registry. Called at
// world-create right after xrr::idspace::peer_apply_stashed_lease — both
// seams, idempotent, first one wins. No-op on an empty stash (solo-inert).
void peer_apply_stashed_seed();

// Session end: drop an un-applied stash so a dead session's seed can never be
// applied by a later (solo) world-create.
void peer_drop_stashed_seed();
}
}
