#pragma once
#include <steam/steamnetworkingtypes.h>

struct XrrReader;
class  CSE_Abstract;
class  CSE_ALifeDynamicObject;

// World fixtures: parentless non-item world objects. The host's world cut
// carries them all; this module replicates the ones the host creates later
// (DELTA) and their se_object state (SE_MUTATE), as WORLD_FIXTURE.

// A parentless runtime-minted fixture: what a creation DELTA carries.
// Peer: the world-object channel's "seed-owned" test.
bool xrr_is_static_world_seed_se(CSE_Abstract* se);

// A parentless world object no other channel owns (not an item, creature, squad,
// heli, bed or debris; not the actor or an avatar). all.spawn statics included.
bool xrr_is_world_fixture_se(CSE_Abstract* se);

bool xrr_is_break_spawn_debris(CSE_Abstract* se);

// Host: a row the cut wrote; a fixture the peer then holds needs no creation delta.
void xrr_world_seed_note_cut(CSE_ALifeDynamicObject* se);

// One fixture the host created mid-session; peers apply it once their world settles.
void xrr_send_world_seed_delta(CSE_Abstract* se);

// Called from the se_save_var wrap: the se_object store is a Lua table the
// engine never sees.
void xrr_mark_se_object_dirty(u16 id);

// Drops the id from the set of fixtures peers already hold. Mandatory on
// destroy: ids recycle, and a stale entry suppresses the next tenant's delta.
void xrr_world_seed_forget(u16 id);

// Session end and host save load, not a level change: ids are global.
void xrr_world_seed_clear();

namespace xrr
{
namespace worldseed
{
// Peer: one WORLD_FIXTURE message, past its type byte.
void peer_handle_fixture(XrrReader& rd);

// Peer: drops the pending blobs, deltas and mutations of an abandoned world.
void peer_drop_pending();

// A blob stored once xrr_se_data_ready(), by the same flush as a delta's.
void defer_blob(u16 id, xr_vector<u8>&& blob);

// Called from STATIC_RELEASED for every id, even ones with no local entity: a
// parked delta would resurrect the fixture once its id frees.
void forget_pending_delta(u16 id);

// Same rule for a parked mutation: it must not land on the id's next tenant.
void forget_pending_mutation(u16 id);

// Peer: applies settled deltas, flushes deferred blobs, drains mutations.
// Host: flushes the se_save_var dirty set.
void tick();
}
}
