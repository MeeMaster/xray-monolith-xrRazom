#pragma once
#include "xrCore/_stl_extensions.h"   // xr_vector (host_mint_lease_inline out-param)

// xrRazom — shared ID space (Wave 0 / 0.5: telemetry only).
//
// The design (docs/plans/xrr_shared_id_space.md §3.3) needs two measurements
// before any allocation policy changes: the host's ID-space occupancy shape
// (Wave 0 — answered: mature hosts wrap the whole range, no free blocks), and
// the peer's session-time fresh-mint volume (Wave 0.5 — sizes the host-leased
// ID pool that replaced the disproven fixed partition).

namespace xrr
{
namespace idspace
{
    // Log the host's ID-space occupancy: live alife object count + highest live
    // ID, the generator's used-count / virgin-tail frontier, and the free-block
    // distribution (count, longest contiguous run, fill histogram). `tag`
    // identifies the call site in the log line.
    void log_high_water(const char* tag);

    // Wave 2 Stage 0.5: live non-creature spawn-registry static count — the
    // dead-statics reconcile sizing (host−peer difference ≈ ghost volume).
    // Host half rides log_high_water; peer half fires in
    // peer_capture_frontier. No wire.
    void log_static_census(const char* tag);

    // ── Wave 0.5: peer fresh-mint census ────────────────────────────────────
    // The lease design assumes the peer's session-time fresh mints are few and
    // funneled. Every fresh (0xffff) PerformIDgen on a peer during a live
    // session is counted here, attributed by section, via the
    // xrr_note_fresh_id_mint bridge call in the engine mint sites.

    // Reset counters; if any mints were recorded since the last reset, dump
    // them first (as a closed segment) so transitions don't lose data.
    void reset_mint_stats(const char* reason);

    // Log total mint count + per-section breakdown accumulated since the last
    // reset. No-op when nothing was counted.
    void dump_mint_stats(const char* tag);

    // ── Wave 1: host-leased ID pool (§3.3.4) ────────────────────────────────
    // Host side: mint `count` IDs from the host generator restricted to blocks
    // >= frontier_block, record them against `netid`, and send ID_LEASE_GRANT.
    // Frees any previous lease for the same netid first (per-world-entry
    // lifecycle). Count is clamped to the free capacity in the window.
    void host_grant_lease(u64 netid, u32 frontier_block, u32 count);

    // Host side: same mint, but RETURNED instead of sent — LOAD_LEVEL carries
    // it inline (see send_load_level). Resolves the frontier the way
    // host_mint_possession_id does, so the lease and the gear bundle minted in
    // the same breath come out of one window and are disjoint by construction.
    // Returns the number of IDs written to out_ids.
    //
    // Why not CLIENT_READY: the grant has to be in the peer's hands before its
    // world goes live, and no send ordering can guarantee that — a grant sent
    // before the world goes live can still arrive after it, letting the peer
    // mint pool-less IDs into the host's own window in the gap.
    u32 host_mint_lease_inline(u64 netid, u32 frontier_hint, u32 count,
                               xr_vector<u16>& out_ids);

    // Host side: does this peer already hold a lease for this world entry?
    // CLIENT_READY uses it to skip re-granting over a LOAD_LEVEL lease — a
    // re-grant would host_free_lease the very IDs the peer is already holding.
    bool host_has_lease(u64 netid);

    // Host side: mint another batch into an existing lease (same frontier).
    // Ignored when no lease record exists (peer will re-grant via rejoin).
    void host_refill_lease(u64 netid, u32 count);

    // Host side: FreeID every outstanding leased ID for one peer / all peers.
    void host_free_lease(u64 netid);
    void host_free_all_leases();

    // Host side: the generator was rebuilt from a save — the reservations
    // behind the lease records died with it. Re-take every leased id in the
    // NEW generator (probe-guarded; ids a save-resident entity re-took are
    // dropped from the record, logged). Same treatment, same seam, same
    // reasoning as the gear ids (xrr_reserve_gear_ids_at_alife_load): the
    // host PROMISED these ids to the peer, and a save load must not
    // un-promise them silently — the old drop-only handling left the peer's
    // pool squatting a band the reloaded world's first mints (the NPC-bolt
    // online wave) immediately re-used, blocking every adopt in it
    // (IN LEASE POOL fallbacks). See xrr_on_alife_load.
    void host_reserve_lease_records_after_load();

    // Host side: invalidate the cached bootstrap-static watermark (the cold-start
    // bound for possession mints). It describes ONE world, and a save load
    // replaces the world — same seam as host_drop_lease_records.
    void host_reset_static_watermark();

    // ── Wave 2 Stage 0: possession primitives (xrr_track_b_possession.md) ──
    // Host side: which peer's lease holds `id`? 0 when no lease contains it.
    u64 host_lease_owner_of(u16 id);

    // Host side: remove `id` from `netid`'s lease record WITHOUT FreeID — the
    // caller is converting the reservation into a real entity (promotion).
    void host_lease_consume(u64 netid, u16 id);

    // Host side: fresh-mint one id destined for peer possession (avatar gear,
    // adoptable stock). Bounded above the session frontier (max across
    // outstanding leases, and `frontier_hint` — the peer's own reported
    // frontier for this session, since the Stage 1 gear mint runs before this
    // join's lease exists) so the peer's adopt probe ~always succeeds; falls
    // back to the host's bootstrap watermark, then to an unbounded fresh mint
    // (loud log), when no frontier is known. Always returns a live reservation.
    u16 host_mint_possession_id(u32 frontier_hint = 0);

    // Peer side: apply an ID_LEASE_GRANT — reserve every granted ID in the
    // local generator (probe-guarded) and add it to the draw pool.
    void peer_apply_lease_grant(const u16* ids, u32 count);

    // Peer side: hold a LOAD_LEVEL-carried lease until the world it belongs to
    // exists. Reserving on receipt is wrong twice over — the generator still
    // belongs to the world being torn down, and peer_clear_lease_pool wipes the
    // pool at that unload. The stash survives both and is applied from
    // xrr_inject_peer_gear (CLevel::net_start2), the same seam the gear bundle
    // uses, which is before the peer's first update and therefore before
    // anything can mint pool-less.
    void peer_stash_lease(const u16* ids, u32 count);
    void peer_apply_stashed_lease();
    void peer_drop_stashed_lease();   // session end — see the .cpp for why solo cares

    // Peer side: drop the pool (world unload / session end). Reservations die
    // with the generator; this only clears the bookkeeping. Undrawn ids are
    // FreeID'd back ONLY when the pool was granted against the CURRENT world's
    // generator (world-generation stamp) — freeing them into a rebuilt one is
    // the unchecked-vfFreeID heap corruption (CTD 2026-07-27: a rogue local
    // transition swapped the world under a live pool; session end then freed
    // 1711 stale ids into the new generator).
    void peer_clear_lease_pool(const char* reason);

    // Bump the world generation. Called from xrr_inject_peer_gear — i.e. every
    // CLevel::net_start2, which every rebuilt world passes through and a
    // kept-alive world does not.
    void peer_note_world_built();

    // Diagnostic: is `id` an undrawn entry of the current lease pool? Names
    // the reservation class in the adopt-fallback line — bolt-band fallbacks
    // (host ids re-leased after the host freed its previous visit's transient
    // NPC bolts) hinge on exactly this bit.
    bool peer_pool_holds(u16 id);

    // Peer's virgin frontier block for the CLIENT_READY report. This is the
    // ORIGINAL bootstrap frontier, captured once per world lineage — NOT the
    // live used_block_top, which ratchets upward as leased-id items enter the
    // peer's autosaves and would otherwise squeeze the lease window.
    u32 peer_virgin_frontier_block();

    // World-lineage hooks for the frontier capture: a FRESH new-game load
    // (loaded_from_save == false) marks capture-pending; the next
    // world-ready (set_game_loaded true) captures. Save reloads (transitions)
    // keep the previously captured value — same world lineage.
    void peer_on_world_created(bool loaded_from_save);
    // tag names the capture site in the log. MUST be called before any adopted
    // host id enters the generator — the Wave 2 Stage 1 gear injection reserves
    // 640 host-band ids at world-create, and capturing after that counted them
    // as peer-local allocation, ratcheting the reported frontier upward every
    // session until the host's lease window collapsed into starvation.
    void peer_capture_frontier(const char* tag = "peer world-ready");

    // ── Wave 6 stage 0 (A5): id-draw attribution window ─────────────────────
    // While armed, every xrr_lease_draw() logs the id it handed out under `tag` —
    // used to attribute an extra, otherwise-silent lease draw to its call site
    // somewhere in the avatar spawn path (the pool pops from the back, so the
    // extra id is always the very next draw after the expected one).
    //
    // Nesting is not supported and not needed — the arm sites are single
    // statements on the main tick. Line-capped; the count is always reported.
    void peer_begin_draw_trace(const char* tag);
    void peer_end_draw_trace();

    // ── Wave 5 stage 0: creature-mirror occupancy probe ─────────────────────
    // Measurement only. Never adopts, never touches the generator, changes no
    // behaviour — it answers the one question
    // docs/plans/xrr_wave5_creature_adoption.md §1 could not settle by reading:
    // at the instant the peer is about to mint a mirror for host creature H, is
    // H free in the peer's own generator, and if not, what holds it?
    //
    // The occupant TAXONOMY is the finding, not the free/taken bit. A
    // same-section creature is the peer's own copy of that very NPC — the
    // systematic collision a roster reconcile (stage 1) would clear. A
    // different-section creature means the two worlds' rosters diverge, which
    // is a far larger problem than numbering. A bare reservation is the lease
    // pool or a destroy in flight. Host id 0 is counted apart because it is the
    // peer's own actor by construction (§3A) and would otherwise inflate the
    // divergence bucket with a case already known to be structural.
    //
    // Call immediately before the mirror mint, for the avatar branch too.
    void peer_probe_mirror_occupancy(u32 host_id, const char* section, bool is_avatar);

    // Report the census and clear it. The only public census entry point on
    // purpose: dump-without-clear at one seam and dump-with-clear at another
    // can report one segment twice if the seams fire in the unexpected order.
    void reset_mirror_occupancy(const char* tag);
}
}

// Bridge for xrServer::PerformIDgen (declared engine-visible in
// xrr_engine_bridge.h as well): pop one leased ID on a peer during a live
// session. Returns 0xffff when inactive/empty — caller falls through to the
// vanilla fresh mint.
u16 xrr_lease_draw();

// RPC readers (wired in xrr_net_rpc.cpp's dispatch switch).
struct XrrReader;
void xrr_handle_id_lease_grant(XrrReader& rd);    // peer
// sender_conn is the HSteamNetConnection (u32) the message arrived on — the
// authenticated identity; the payload netid is only a claim.
void xrr_handle_id_lease_refill(XrrReader& rd, u32 sender_conn);   // host
