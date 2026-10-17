#pragma once
#include <steam/steamnetworkingtypes.h>

struct XrrReader;
class  CSE_Abstract;

// Static world seed — host-authoritative replication of script-created world
// fixtures (mod-seeded stashes / anomaly zones / cars / level changers) into
// the peer's own a-life registry, ahead of LOAD_LEVEL, applied at world-create.

// A parentless runtime-minted fixture a peer's own world build can't produce.
// Host: selects seed cargo. Peer: the world-object channel's "seed-owned" test.
bool xrr_is_static_world_seed_se(CSE_Abstract* se);

// A parentless world object no other channel owns (not an item, creature, squad,
// heli, bed or debris; not the actor or an avatar). all.spawn statics included.
bool xrr_is_world_fixture_se(CSE_Abstract* se);

bool xrr_is_break_spawn_debris(CSE_Abstract* se);

// Host: an online car's CSE takes its live pose and damage, as a save would;
// a no-op for anything else.
class CSE_ALifeDynamicObject;
void xrr_refresh_car_se(CSE_ALifeDynamicObject* dyn);

// Must be sent immediately before LOAD_LEVEL on the same connection, so the
// peer holds the full seed before it builds the world.
void xrr_send_world_seed(HSteamNetConnection conn, u64 netid);

// One fixture the host created mid-session; peers apply it on arrival.
void xrr_send_world_seed_delta(CSE_Abstract* se);

// Called from the se_save_var wrap: the se_object store is a Lua table the
// engine never sees.
void xrr_mark_se_object_dirty(u16 id);

// Drops the id from the set of fixtures peers already hold. Mandatory on
// destroy: ids recycle, and a stale entry suppresses the next tenant's delta.
void xrr_world_seed_forget(u16 id);

// Session end only, not on level change: ids are global.
void xrr_world_seed_clear();

namespace xrr
{
namespace worldseed
{
// recv_ms: the message's GetTickCount() arrival.
void peer_stash_chunk(XrrReader& rd, u32 recv_ms);

// A message of one world cut (BEGIN, seed entries, rows); DELTA and SE_MUTATE
// are runtime. raw carries the leading type byte.
bool is_cut_message(const xr_vector<u8>& raw);

// Called at world-create right after idspace::peer_apply_stashed_lease; two
// seams call it and the first one wins.
void peer_apply_stashed_seed();

void peer_drop_stashed_seed();

// A blob stored once xrr_se_data_ready(), by the same flush as the seed's own.
void defer_blob(u16 id, xr_vector<u8>&& blob);

// Called from STATIC_RELEASED for every id, even ones with no local entity,
// or the retry resurrects the fixture once the ghost sweep frees the id.
void forget_pending_retry(u16 id);

// Same rule for a parked mutation: it must not land on the id's next tenant.
void forget_pending_mutation(u16 id);

// Peer: flushes deferred se_object blobs and drains queued mutations.
// Host: flushes the se_save_var dirty set.
void tick();
}
}
