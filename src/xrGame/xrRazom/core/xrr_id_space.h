#pragma once
#include "xrCore/_stl_extensions.h"

// Shared ID space: the host leases batches of its own generator's ids to each
// peer, so a peer-side fresh mint can never collide with a host id. Plus
// occupancy and fresh-mint telemetry.

namespace xrr
{
namespace idspace
{
    void log_high_water(const char* tag);

    // Live non-creature spawn-registry statics; host minus peer ≈ ghost statics.
    void log_static_census(const char* tag);

    // Peer fresh-mint census

    // Dumps anything counted since the last reset before clearing.
    void reset_mint_stats(const char* reason);

    void dump_mint_stats(const char* tag);

    // Host-leased ID pool

    // The initial grant alone must cover a join drain: a refill requested
    // during it rides the same reliable FIFO and lands only after the drain.
    constexpr u32 LEASE_INITIAL = 512;

    // Frees netid's previous lease first; count is clamped to the free capacity
    // at or above frontier_block.
    void host_grant_lease(u64 netid, u32 frontier_block, u32 count);

    // Returned for LOAD_LEVEL to carry instead of sent: the grant must reach the
    // peer before its world goes live, which no separately sent RPC guarantees.
    u32 host_mint_lease_inline(u64 netid, u32 frontier_hint, u32 count,
                               xr_vector<u16>& out_ids);

    bool host_has_lease(u64 netid);

    void host_refill_lease(u64 netid, u32 count);

    void host_free_lease(u64 netid);
    void host_free_all_leases();

    // Before the loaded world's first fresh mint. An id a saved entity already
    // owns is dropped from the record.
    void host_reserve_lease_records_after_load();

    // Silent while every leased id is still reserved in the generator.
    void host_audit_lease_records(pcstr when);

    // The generator can mint up to 65534, i.e. onto the wire's per-receiver
    // sentinels. Call at session start and for each rebuilt generator.
    void host_reserve_wire_sentinels(pcstr when);

    // Call on every save load: the watermark describes one world.
    void host_reset_static_watermark();

    // Possession primitives

    // 0 when no lease contains id.
    u64 host_lease_owner_of(u16 id);

    // Removes id WITHOUT FreeID: the caller is turning the reservation into a real entity.
    void host_lease_consume(u64 netid, u16 id);

    // Minted above max(outstanding leases, frontier_hint) so the peer's adopt
    // probe succeeds; frontier_hint covers mints made before this join's lease
    // exists. u16(-1) only when there is no server.
    u16 host_mint_possession_id(u32 frontier_hint = 0);

    void peer_apply_lease_grant(const u16* ids, u32 count);

    // Held until the world it belongs to exists: on receipt the generator still
    // belongs to the world being torn down. Apply before the peer's first update.
    // Refused when the await step already took this boot's lease out of the queue:
    // the build applied it, and a second stash would grant the same ids twice.
    void peer_stash_lease(const u16* ids, u32 count);
    // The await step's copy, from the WORLD_CREATE still queued.
    void peer_stash_queued_lease(const u16* ids, u32 count);
    void peer_apply_stashed_lease();
    void peer_drop_stashed_lease();   // session end

    // Undrawn ids are FreeID'd back only into the generator the pool was granted
    // against: vfFreeID is unchecked, and freeing into a rebuilt one corrupts the heap.
    void peer_clear_lease_pool(const char* reason);

    // Once per world, through peer_prepare_world_ids; a kept-alive world must not bump it.
    void peer_note_world_built();

    bool peer_pool_holds(u16 id);

    // The host minted an id it had leased to us: drop it from the pool so the
    // unload's pool FreeID cannot free it a second time under its new owner.
    void peer_pool_withdraw(u16 id);

    // The bootstrap frontier captured once per world lineage, not the live
    // used_block_top, which ratchets upward as leased ids enter the peer's saves.
    u32 peer_virgin_frontier_block();

    // A fresh new game marks the capture pending; a save reload keeps the lineage's value.
    // A no-op once peer_prepare_world_ids latched: the build already captured.
    void peer_on_world_created(bool loaded_from_save);

    // Capture the frontier, bump the generation, apply the stashed lease, in that
    // order and once per world. fresh_build forces the capture: a build runs before
    // peer_on_world_created marks it pending.
    void peer_prepare_world_ids(bool fresh_build, const char* tag);
    void peer_reset_world_ids_latch();
    // Must run before any adopted host id enters the generator, or those count
    // as peer-local allocation and push the reported frontier upward.
    void peer_capture_frontier(const char* tag = "peer world-ready");

}
}

// Peer, live session: pop one leased id. 0xffff when inactive or empty; the
// caller then falls through to the vanilla fresh mint.
u16 xrr_lease_draw();

struct XrrReader;
void xrr_handle_id_lease_grant(XrrReader& rd);    // peer
// sender_conn is the authenticated identity; the payload netid is only a claim.
void xrr_handle_id_lease_refill(XrrReader& rd, u32 sender_conn);   // host
