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

// Debris from a broken prop (CPHDestroyable::GenSpawnReplace stamps the
// skeleton's source_id; it is u16(-1) on everything else). The seed excludes it
// so the world-object channel keeps sole ownership of transient physics pieces.
bool xrr_is_break_spawn_debris(CSE_Abstract* se);

// Host-side: walk the a-life registry and send the seed to one peer, chunked
// on the reliable stream. Must be called immediately BEFORE the LOAD_LEVEL
// send on the same connection — ordered delivery is what guarantees the peer
// has the full seed by the time it builds the world.
void xrr_send_world_seed(HSteamNetConnection conn, u64 netid);

// Host-side runtime voice of the same channel: broadcast ONE seed fixture the
// host just created mid-session, applied on arrival instead of stashed. Without
// it a fixture placed while a peer is connected would fall to the world-object
// channel, which carries neither the CSE state packet nor the se_object blob —
// the split docs/plans/xrr_runtime_world_seed.md exists to close.
void xrr_send_world_seed_delta(CSE_Abstract* se);

// Runtime voice for the Lua-side per-object store: mark one id whose
// se_object[] table just changed. Called from the se_save_var wrap
// (xrr_patch_se_store.script) via XrrWorld():MarkSeObjectDirty — the store is a
// plain Lua table the engine never sees, so a script seam is the only trigger
// there is.
//
// It CLASSIFIES the write by the entity's class into the channel that owns it —
// items to the per-item parts resync drain (both roles), parentless eligible
// fixtures to this file's coalesced host broadcast. A no-op off-session, so solo
// play pays one predicate per se_save_var call.
// Design: docs/plans/xrr_parts_ownership.md, docs/plans/xrr_se_object_mutation.md.
void xrr_mark_se_object_dirty(u16 id);

// Host-side bookkeeping for the delta: which fixture ids peers already hold,
// so re-onlining one of the ~1k join-seeded fixtures does not re-broadcast it.
// The online hook is only a proxy for "created" — the engine has no CSE-creation
// hook — and this set is what makes the proxy accurate.
//
// forget() on destroy is mandatory, not hygiene: id pools recycle, and a stale
// entry would silently suppress the delta for whatever entity inherits the
// number (see the deferred-id-keyed-queue hazard notes).
void xrr_world_seed_forget(u16 id);

// Session end only. NOT on level change — ids are global and a peer does not
// forget a fixture just because the host walked through a level changer.
void xrr_world_seed_clear();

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

// Drop a queued retry for this id. Called from the STATIC_RELEASED handler for
// EVERY id it carries, including ones with no local entity: a fixture can be
// waiting in the retry queue precisely because it was never spawned here, and
// without this the host picking that furniture up mid-window leaves the retry
// to resurrect it once the ghost sweep frees the id — a phantom fixture that
// survives until the next rejoin.
void forget_pending_retry(u16 id);

// The mutation queue's half of the same rule: a mutation parked because its
// fixture had not arrived yet must not outlive the host releasing that fixture,
// or it lands on whatever inherits the id. Called from the same STATIC_RELEASED
// loop, for every id it carries.
void forget_pending_mutation(u16 id);

// Per-tick. Peer: flush se_object blobs a world-create apply had to defer (Lua
// and the storage manager are not reliably up at that seam — xrr_se_data_ready
// gates it) and drain queued se_object mutations. Host: coalesced flush of the
// se_save_var dirty set. Idempotent and inert once the queues drain.
void tick();
}
}
