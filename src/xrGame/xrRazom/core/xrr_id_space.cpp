#include "stdafx.h"
#include "pch_script.h"
#include "xrr_id_space.h"
#include "xrr_engine_bridge.h"

#include "Level.h"
#include "xrServer.h"
#include "ai_space.h"
#include "alife_simulator.h"
#include "alife_object_registry.h"
#include "xrServer_Objects_ALife.h"

#include "../net/xrr_net_manager.h"
#include "../net/xrr_net_rpc.h"
#include "../player/xrr_player_manager.h"   // netid_by_conn (refill sender check)
#include "../sync/xrr_entity_release.h"     // xrr_server_entity (occupancy probe)
#include "xrr_buf.h"

#include <algorithm>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

void xrr::idspace::log_high_water(const char* tag)
{
    if (!g_pGameLevel || !Level().Server)
    {
        Msg("[xrRazom][idspace] %s: no server yet — high-water not sampled", tag);
        return;
    }

    const xrServer& srv = *Level().Server;
    const u32 block_size = srv.xrr_id_block_size();
    const u32 block_count = srv.xrr_id_block_count();
    const u32 used = srv.xrr_id_used_count();
    const u32 used_block_top = srv.xrr_id_used_block_top();
    // First ID above the highest block that currently holds a taken ID. Fresh
    // allocation walks untouched blocks low->high, so this is the occupancy
    // frontier the partition point F has to clear. (A block that was fully
    // consumed and fully freed again reads as untouched — this is live
    // occupancy, not an all-time watermark.)
    const u32 virgin_tail_id = used_block_top * block_size;

    u32 live = 0;
    u32 max_live_id = 0;
    if (ai().get_alife())
    {
        const auto& objects = ai().alife().objects().objects();
        for (const auto& kv : objects)
        {
            const CSE_ALifeDynamicObject* se = kv.second;
            if (!se) continue;
            ++live;
            if (u32(se->ID) > max_live_id)
                max_live_id = u32(se->ID);
        }
    }

    Msg("[xrRazom][idspace] %s: alife live=%u max_id=%u | generator used=%u "
        "virgin_tail=%u (block %u of %u, block_size=%u)",
        tag, live, max_live_id, used,
        virgin_tail_id, used_block_top, block_count, block_size);

    // Free-block distribution. Once allocation has wrapped the range,
    // virgin_tail saturates and says nothing more; what decides whether a peer
    // band can exist is where the host holds NOTHING. A band may only be carved
    // from entirely-free blocks: the host can promise not to mint into a range
    // (that is what the ID window is for), but it cannot promise its existing
    // objects away — the peer must be able to reserve any live host ID to
    // mirror it.
    u32 free_blocks = 0;
    u32 run = 0, best_run = 0, best_run_start = 0;
    u32 fill_empty = 0, fill_low = 0, fill_mid = 0, fill_high = 0, fill_full = 0;

    for (u32 b = 0; b < block_count; ++b)
    {
        const u32 b_used = srv.xrr_id_block_used_count(b);

        if (!b_used)
        {
            ++free_blocks;
            if (++run > best_run)
            {
                best_run = run;
                best_run_start = b + 1 - run;
            }
        }
        else
            run = 0;

        // Percent-of-block occupancy buckets. block_size is the nominal 256;
        // the tail block holds one fewer, which only shifts it out of "full".
        const u32 pct = (b_used * 100) / block_size;
        if (!b_used)        ++fill_empty;
        else if (pct <= 25) ++fill_low;
        else if (pct <= 75) ++fill_mid;
        else if (pct < 100) ++fill_high;
        else                ++fill_full;
    }

    Msg("[xrRazom][idspace] %s: free_blocks=%u/%u (%u ids) longest_free_run=%u blocks "
        "@ block %u (ids %u..%u)",
        tag, free_blocks, block_count, free_blocks * block_size, best_run,
        best_run_start, best_run_start * block_size,
        best_run ? (best_run_start + best_run) * block_size - 1 : 0);

    Msg("[xrRazom][idspace] %s: block fill: empty=%u 1-25%%=%u 26-75%%=%u 76-99%%=%u full=%u",
        tag, fill_empty, fill_low, fill_mid, fill_high, fill_full);

    log_static_census(tag);
}

// ── Wave 2 Stage 0.5: static census (dead-statics reconciliation sizing) ─────
// Host and peer each log their live non-creature spawn-registry count; the
// host−peer difference across one session ≈ the ghost-static volume the
// §1.3 reconcile will release. No wire — pure measurement.

void xrr::idspace::log_static_census(const char* tag)
{
    const CALifeSimulator* alife = ai().get_alife();
    if (!alife)
    {
        Msg("[xrRazom][idspace] static census (%s): no alife yet", tag);
        return;
    }
    u32 total = 0, statics = 0, creatures = 0;
    for (const auto& kv : alife->objects().objects())
    {
        CSE_ALifeDynamicObject* o = kv.second;
        if (!o) continue;
        ++total;
        if (o->m_tSpawnID == ALife::_SPAWN_ID(-1)) continue;   // runtime mint, not all.spawn
        if (o->cast_creature_abstract()) { ++creatures; continue; }
        ++statics;
    }
    Msg("[xrRazom][idspace] static census (%s): %u non-creature spawn-registry statics "
        "(spawn-registry creatures %u, alife total %u)",
        tag, statics, creatures, total);
}

// ── Wave 0.5: peer fresh-mint census ─────────────────────────────────────────

namespace
{
    // Peer-session fresh mints since the last reset. Main-thread only (all mint
    // sites run on the game tick), so no locking.
    u32 s_mint_total = 0;
    std::unordered_map<std::string, u32> s_mint_by_section;

    // Individually log the first few mints (they show ordering/context), then
    // sample so a busy join drain cannot flood the log.
    constexpr u32 MINT_LOG_EACH_FIRST = 32;
    constexpr u32 MINT_LOG_EVERY      = 100;

    // Pre-grant mints in the current segment. A peer that mints before its
    // lease has arrived draws from its OWN generator, which starts at its
    // bootstrap tail — precisely the block window the host reserves peer-gear
    // and lease IDs from. s_peer_starved_mints cannot see these (it arms only
    // post-grant, by design). Bootstrap is legitimately all pre-grant; what
    // matters is how many land at or above the frontier, which is why the two
    // are counted separately.
    bool s_last_draw_pregrant       = false;
    u32  s_pregrant_mints           = 0;
    u32  s_pregrant_above_frontier  = 0;

    // Wave 6 stage 0 (A5): id-draw attribution window. See the header for the
    // finding this exists to attribute. Read by BOTH allocation paths — the
    // lease draw and the vanilla fresh mint — so an unattributed id inside the
    // window is caught whichever generator produced it.
    const char* s_draw_trace_tag       = nullptr;
    u32         s_draw_trace_count     = 0;
    u32         s_draw_trace_mints     = 0;
    constexpr u32 DRAW_TRACE_MAX_LINES = 8;

    // Defined below the Wave 1 block — needs the pool + frontier state.
    void note_pregrant_mint(u16 id);
}

void xrr::idspace::dump_mint_stats(const char* tag)
{
    if (!s_mint_total)
        return;

    Msg("[xrRazom][idspace][mint] %s: %u fresh mints across %u sections:",
        tag, s_mint_total, (u32)s_mint_by_section.size());

    // Sort by count so the heavy hitters lead regardless of section count.
    std::vector<std::pair<std::string, u32>> rows(s_mint_by_section.begin(),
                                                  s_mint_by_section.end());
    std::sort(rows.begin(), rows.end(),
              [](const auto& a, const auto& b) { return a.second > b.second; });

    // Cap the table: the bootstrap segment spans hundreds of static sections
    // and only the heavy hitters matter for pool sizing.
    constexpr size_t MAX_ROWS = 40;
    for (size_t i = 0; i < rows.size() && i < MAX_ROWS; ++i)
        Msg("[xrRazom][idspace][mint]   %5u  %s", rows[i].second, rows[i].first.c_str());
    if (rows.size() > MAX_ROWS)
    {
        u32 rest = 0;
        for (size_t i = MAX_ROWS; i < rows.size(); ++i)
            rest += rows[i].second;
        Msg("[xrRazom][idspace][mint]   ... and %u more sections (%u mints)",
            (u32)(rows.size() - MAX_ROWS), rest);
    }

    if (s_pregrant_mints)
        Msg("[xrRazom][idspace][mint]   %u of them PRE-GRANT (no lease yet), "
            "%u at/above the frontier block",
            s_pregrant_mints, s_pregrant_above_frontier);
}

void xrr::idspace::reset_mint_stats(const char* reason)
{
    dump_mint_stats(reason);   // close out the previous segment, if any
    s_mint_total = 0;
    s_mint_by_section.clear();
    s_pregrant_mints = 0;
    s_pregrant_above_frontier = 0;
}

void xrr_note_fresh_id_mint(u16 id, const char* section)
{
    if (!xrr_is_peer_session())
        return;

    ++s_mint_total;
    s_mint_by_section[section ? section : "<null>"]++;
    note_pregrant_mint(id);

    // A5: the MINT SITE's view of the id, whichever generator produced it.
    //
    // Deliberately NOT labelled "fresh mint": this also fires for pool draws,
    // not just fresh mints, so that label would misread as lease-pool
    // starvation. Its value is the SECTION — the draw itself carries only a
    // number. Keep the section; do not re-imply a fresh mint.
    if (s_draw_trace_tag)
    {
        if (s_draw_trace_mints < DRAW_TRACE_MAX_LINES)
            Msg("[xrRazom][idspace] draw-trace(%s) MINT-SITE #%u: id=%u section=%s",
                s_draw_trace_tag, s_draw_trace_mints + 1, u32(id),
                section ? section : "<null>");
        ++s_draw_trace_mints;
    }

    if (s_mint_total <= MINT_LOG_EACH_FIRST)
        Msg("[xrRazom][idspace][mint] #%u id=%u section=%s",
            s_mint_total, u32(id), section ? section : "<null>");
    else if (0 == (s_mint_total % MINT_LOG_EVERY))
        Msg("[xrRazom][idspace][mint] running total: %u", s_mint_total);
}

// ── Wave 1: host-leased ID pool (§3.3.4) ─────────────────────────────────────

namespace
{
    // Host: outstanding leases per peer netid. All IDs here are live
    // reservations in the host generator until freed/dropped. frontier is
    // remembered for refills (the peer reports it once per world-entry).
    struct HostLease
    {
        u32 frontier_block = 0;
        std::vector<u16> ids;
    };
    std::unordered_map<u64, HostLease> s_host_leases;

    // Peer: draw pool. Every ID here is already reserved in the local
    // generator (reserve-at-grant). Popped from the back.
    std::vector<u16> s_peer_pool;
    // World-generation stamp: which world's generator the pool's reservations
    // live in. Bumped at every net_start2 (peer_note_world_built); a mismatch
    // at clear time means the world was swapped under the pool and the
    // reservations died with the old generator — forget, never free.
    u32 s_world_gen      = 0;
    u32 s_pool_world_gen = 0;
    // LOAD_LEVEL-carried lease, held until the world it belongs to is built.
    // Deliberately NOT cleared by peer_clear_lease_pool: that runs at the unload
    // of the world we are leaving, and this batch belongs to the next one.
    xr_vector<u16> s_peer_lease_stash;
    u32 s_peer_pool_granted_total = 0;   // across the current world-entry
    u32 s_peer_starved_mints = 0;        // fresh mints that ran with a dry pool
    bool s_peer_refill_in_flight = false;

    // A refill requested DURING the join drain rides the same reliable FIFO as
    // the drain bulk and cannot arrive until the drain ends — the initial grant
    // alone must cover a full drain. Drains run roughly 1.2-1.7k ids (container
    // mirrors can't adopt host IDs yet, so they burn pool). Refills then only
    // serve steady-state.
    constexpr u32 LEASE_INITIAL = 2048;
    constexpr u32 REFILL_AT     = LEASE_INITIAL / 2;

    // Original bootstrap frontier (see header). valid==false -> fall back to
    // the live watermark.
    u32  s_frontier_block   = 0;
    bool s_frontier_valid   = false;
    bool s_frontier_pending = false;

    xrServer* xrr_server()
    {
        return g_pGameLevel ? Level().Server : nullptr;
    }

    // Paired with xrr_lease_draw by construction: PerformIDgen calls the draw,
    // and the engine mint site calls xrr_note_fresh_id_mint on the very next
    // line with the ID it got back, so the flag describes exactly this mint.
    void note_pregrant_mint(u16 id)
    {
        if (!s_last_draw_pregrant)
            return;
        s_last_draw_pregrant = false;
        ++s_pregrant_mints;

        // Only meaningful once the frontier is captured (at game_loaded). During
        // bootstrap it is not, and the live watermark would just track the mints
        // themselves — so the subset stays 0 rather than reporting a moving bar.
        xrServer* srv = xrr_server();
        if (s_frontier_valid && srv
            && u32(id) >= s_frontier_block * srv->xrr_id_block_size())
            ++s_pregrant_above_frontier;
    }
}

// Mint `count` IDs above frontier_block into the peer's lease record and send
// them. Shared by initial grant and refill. Capacity-clamped so the bounded
// overload's R_ASSERT can never fire.
static u32 host_static_frontier_block();   // defined below, cold-start bound

// out_ids != nullptr: fill it and send nothing — the caller embeds the batch in
// a message that reaches the peer earlier than any RPC of ours could.
static void host_mint_into_lease(u64 netid, HostLease& lease, u32 count,
                                 xr_vector<u16>* out_ids = nullptr)
{
    xrServer* srv = xrr_server();
    XrrNetManager* mgr = XrrNetManager::get();
    if (!srv || !mgr) return;

    const u32 block_count = srv->xrr_id_block_count();
    const u32 frontier = lease.frontier_block;
    if (frontier >= block_count)
    {
        Msg("![xrRazom][idspace] lease: peer %llu frontier block %u out of range — no lease",
            netid, frontier);
        return;
    }

    u32 capacity = 0;
    for (u32 b = frontier; b < block_count; ++b)
        capacity += srv->xrr_id_block_size() - srv->xrr_id_block_used_count(b);
    if (capacity) --capacity;   // tail block nominally holds one less
    const u32 n = std::min(count, capacity);
    if (n < count)
        Msg("![xrRazom][idspace] lease: window >=block %u has only %u free — short grant (wanted %u)",
            frontier, capacity, count);
    if (!n) return;

    lease.ids.reserve(lease.ids.size() + n);
    if (out_ids)
        out_ids->reserve(out_ids->size() + n);
    XrrWriter w;
    w.w_u16(static_cast<u16>(n));
    u16 batch_min = u16(-1), batch_max = 0;
    for (u32 i = 0; i < n; ++i)
    {
        const u16 id = srv->xrr_idgen_bounded(frontier, block_count);
        lease.ids.push_back(id);
        if (out_ids) out_ids->push_back(id);
        else         w.w_u16(id);
        if (id < batch_min) batch_min = id;
        if (id > batch_max) batch_max = id;
    }

    if (!out_ids)
        mgr->send_rpc_to(netid, XrrMsgType::ID_LEASE_GRANT, w.buf);
    // Batch bounds: the discriminator for a peer-side "IN LEASE POOL" adopt
    // fallback — whether the colliding id was in THIS grant (the host freed
    // and re-leased it) or predates it.
    Msg("[xrRazom][idspace] lease: %s %u ids [%u..%u] (blocks >= %u) to peer %llu (outstanding %u)",
        out_ids ? "minted inline" : "granted", n, u32(batch_min), u32(batch_max),
        frontier, netid, (u32)lease.ids.size());
}

void xrr::idspace::host_grant_lease(u64 netid, u32 frontier_block, u32 count)
{
    // Per-world-entry lifecycle: a re-sent CLIENT_READY (transition/rejoin)
    // supersedes the old lease.
    host_free_lease(netid);

    HostLease& lease = s_host_leases[netid];
    lease.frontier_block = frontier_block;
    host_mint_into_lease(netid, lease, count);
    if (lease.ids.empty())
        s_host_leases.erase(netid);
}

u32 xrr::idspace::host_mint_lease_inline(u64 netid, u32 frontier_hint, u32 count,
                                         xr_vector<u16>& out_ids)
{
    // Same window resolution as host_mint_possession_id: the peer's recorded
    // frontier, never below any outstanding lease's, and the host's own static
    // watermark on a cold start. Minting the lease and the gear bundle from one
    // window in one breath is what makes them disjoint — both are ordinary
    // bounded reservations on this generator.
    u32 frontier = frontier_hint;
    for (const auto& kv : s_host_leases)
        frontier = std::max(frontier, kv.second.frontier_block);
    if (frontier == 0)
        frontier = host_static_frontier_block();

    host_free_lease(netid);   // per-world-entry lifecycle, as host_grant_lease

    HostLease& lease = s_host_leases[netid];
    lease.frontier_block = frontier;
    host_mint_into_lease(netid, lease, count, &out_ids);
    if (lease.ids.empty())
        s_host_leases.erase(netid);
    return (u32)out_ids.size();
}

bool xrr::idspace::host_has_lease(u64 netid)
{
    auto it = s_host_leases.find(netid);
    return it != s_host_leases.end() && !it->second.ids.empty();
}

void xrr::idspace::host_refill_lease(u64 netid, u32 count)
{
    auto it = s_host_leases.find(netid);
    if (it == s_host_leases.end())
    {
        // No record: peer state raced a host-side drop (alife load) — the peer
        // will rejoin and re-grant through the normal flow. Ignore.
        Msg("![xrRazom][idspace] lease refill from peer %llu with no lease record — ignored", netid);
        return;
    }
    host_mint_into_lease(netid, it->second, count);
}

void xrr::idspace::host_free_lease(u64 netid)
{
    auto it = s_host_leases.find(netid);
    if (it == s_host_leases.end()) return;
    xrServer* srv = xrr_server();
    if (srv)
        for (u16 id : it->second.ids)
            srv->FreeID(id, 0);
    Msg("[xrRazom][idspace] lease: freed %u ids of peer %llu", (u32)it->second.ids.size(), netid);
    s_host_leases.erase(it);
}

void xrr::idspace::host_free_all_leases()
{
    while (!s_host_leases.empty())
        host_free_lease(s_host_leases.begin()->first);
}

// ── Wave 2 Stage 0: possession primitives ────────────────────────────────────

u64 xrr::idspace::host_lease_owner_of(u16 id)
{
    for (const auto& kv : s_host_leases)
        for (u16 lid : kv.second.ids)
            if (lid == id)
                return kv.first;
    return 0;
}

void xrr::idspace::host_lease_consume(u64 netid, u16 id)
{
    auto it = s_host_leases.find(netid);
    if (it == s_host_leases.end()) return;
    auto& v = it->second.ids;
    v.erase(std::remove(v.begin(), v.end(), id), v.end());
}

// Cold-start bound for the gear mint: the host's own bootstrap watermark. Both
// worlds allocate their spawn-registry statics from the SAME all.spawn in the
// same order, so the block just above the host's highest live static is the
// peer's virgin frontier to within the handful of top-range statics the
// campaign may have destroyed. Only consulted when nothing better is known —
// i.e. the first join of a peer whose sidecar predates the v11 frontier field.
// Cached: the walk is O(alife) and the answer can't move within a world.
static u32 s_static_watermark_cache = 0;

void xrr::idspace::host_reset_static_watermark()
{
    s_static_watermark_cache = 0;
}

static u32 host_static_frontier_block()
{
    u32& s_cached = s_static_watermark_cache;
    if (s_cached) return s_cached;

    const CALifeSimulator* alife = ai().get_alife();
    xrServer* srv = g_pGameLevel ? Level().Server : nullptr;
    if (!alife || !srv) return 0;

    u16 top = 0;
    for (const auto& kv : alife->objects().objects())
    {
        CSE_ALifeDynamicObject* o = kv.second;
        if (!o || o->m_tSpawnID == ALife::_SPAWN_ID(-1)) continue;
        if (o->ID > top) top = o->ID;
    }
    if (!top) return 0;

    // +1 block of margin: a static destroyed at the very top of the bootstrap
    // range would otherwise pull the bound down INTO the peer's static range,
    // which is exactly the collision this bound exists to avoid.
    s_cached = (top / srv->xrr_id_block_size()) + 2;
    Msg("[xrRazom][idspace] host static watermark: top spawn-registry id %u -> frontier block %u "
        "(cold-start bound for peer-gear mints)", top, s_cached);
    return s_cached;
}

u16 xrr::idspace::host_mint_possession_id(u32 frontier_hint)
{
    xrServer* srv = xrr_server();
    if (!srv) return u16(-1);

    // Session frontier = max across outstanding leases (peers' bootstrap
    // frontiers only vary within noise, §7 risk 7 — max is the safe bound).
    // frontier_hint carries a peer's PERSISTED frontier for the one caller that
    // runs before this join's lease exists (the Stage 1 gear mint at LOAD_LEVEL
    // time): the frontier is a property of the world lineage, so a value learned
    // on a previous join is still the right window.
    u32 frontier = frontier_hint;
    for (const auto& kv : s_host_leases)
        frontier = std::max(frontier, kv.second.frontier_block);
    if (frontier == 0)
        frontier = host_static_frontier_block();   // cold start (pre-v11 sidecar)

    const u32 block_count = srv->xrr_id_block_count();
    if (frontier > 0 && frontier < block_count)
    {
        // Same capacity clamp as host_mint_into_lease — the bounded overload's
        // R_ASSERT must never fire on a full window.
        u32 capacity = 0;
        for (u32 b = frontier; b < block_count; ++b)
            capacity += srv->xrr_id_block_size() - srv->xrr_id_block_used_count(b);
        if (capacity > 1)
            return srv->xrr_idgen_bounded(frontier, block_count);
        Msg("![xrRazom][possess] possession mint: window >=block %u full — unbounded fresh", frontier);
    }
    else if (frontier == 0)
    {
        // Rate-limited: the Stage 1 gear mint calls this once per bundle item,
        // so an un-frontiered first join would otherwise print hundreds of lines.
        static u32 s_last_warn_frame = 0;
        if (s_last_warn_frame != Device.dwFrame)
        {
            s_last_warn_frame = Device.dwFrame;
            Msg("![xrRazom][possess] possession mint with no frontier on record — unbounded fresh (peer adopt may fall back)");
        }
    }

    return srv->PerformIDgen(u16(-1));
}

void xrr::idspace::host_reserve_lease_records_after_load()
{
    if (s_host_leases.empty()) return;
    xrServer* srv = xrr_server();
    if (!srv)
    {
        s_host_leases.clear();
        return;
    }

    // Never FreeID here — the old reservations lived in the generator that
    // just died (vfFreeID is unchecked; see the gear twin above this seam).
    // Re-take each id in the rebuilt generator instead, so the lease the peer
    // is still drawing from stays a real reservation. An id the loaded save's
    // own entities occupy is lost to the peer: drop it from the record — its
    // pool copy degrades to the §1.4 renumber-echo path on first draw,
    // bounded and loud.
    u32 kept = 0, lost = 0;
    for (auto& kv : s_host_leases)
    {
        auto& ids = kv.second.ids;
        for (size_t i = 0; i < ids.size(); )
        {
            if (srv->xrr_id_is_free(ids[i]))
            {
                srv->PerformIDgen(ids[i]);
                ++kept;
                ++i;
            }
            else
            {
                ids.erase(ids.begin() + i);
                ++lost;
            }
        }
    }
    Msg("[xrRazom][idspace] lease: re-reserved %u leased id(s) after alife load "
        "(%u lost to the loaded world)", kept, lost);
}

void xrr::idspace::peer_apply_lease_grant(const u16* ids, u32 count)
{
    xrServer* srv = xrr_server();
    if (!srv)
    {
        Msg("![xrRazom][idspace] lease grant with no local server — dropped");
        return;
    }

    u32 accepted = 0;
    s_peer_pool.reserve(s_peer_pool.size() + count);
    for (u32 i = 0; i < count; ++i)
    {
        const u16 id = ids[i];
        // Reserve-at-grant (probe-guarded). A taken ID means the grant raced
        // something local — drop that ID, never assert.
        if (!srv->xrr_id_is_free(id))
        {
            Msg("![xrRazom][idspace] lease grant: id %u already taken locally — dropped", u32(id));
            continue;
        }
        srv->PerformIDgen(id);
        s_peer_pool.push_back(id);
        ++accepted;
    }
    s_pool_world_gen = s_world_gen;   // reservations live in THIS generator
    s_peer_pool_granted_total += accepted;
    s_peer_refill_in_flight = false;
    Msg("[xrRazom][idspace] lease grant: %u/%u ids accepted, pool=%u",
        accepted, count, (u32)s_peer_pool.size());
}

void xrr::idspace::peer_stash_lease(const u16* ids, u32 count)
{
    s_peer_lease_stash.assign(ids, ids + count);
    Msg("[xrRazom][idspace] lease: %u ids stashed from LOAD_LEVEL — applied at world-create",
        count);
}

void xrr::idspace::peer_drop_stashed_lease()
{
    // Session end. Without this a stash left by a LOAD_LEVEL the peer never
    // acted on would be applied by the next world-create — and xrr_inject_peer_gear
    // runs in SOLO too (it only skips the host), so a dead session's lease would
    // reserve 2048 ids in a single-player world.
    if (!s_peer_lease_stash.empty())
        Msg("[xrRazom][idspace] lease: dropping %u stashed ids (session end)",
            (u32)s_peer_lease_stash.size());
    s_peer_lease_stash.clear();
}

void xrr::idspace::peer_apply_stashed_lease()
{
    if (s_peer_lease_stash.empty()) return;
    // Move out first: peer_apply_lease_grant is the same code the RPC path uses
    // and must not see a stash that is still "pending" if it ever re-enters.
    xr_vector<u16> ids;
    ids.swap(s_peer_lease_stash);
    peer_apply_lease_grant(ids.data(), (u32)ids.size());
}

void xrr::idspace::peer_clear_lease_pool(const char* reason)
{
    if (!s_peer_pool.empty() || s_peer_starved_mints)
        Msg("[xrRazom][idspace] lease pool cleared (%s): %u undrawn, %u granted total, %u starved mints",
            reason, (u32)s_peer_pool.size(), s_peer_pool_granted_total, s_peer_starved_mints);
    // Same-level rejoin keeps the world (and generator) alive: return undrawn
    // reservations so they don't linger as dead weight and spam
    // "already taken locally" drops on the next grant. On a world unload the
    // server is already gone and this loop naturally skips.
    //
    // Generation guard: only free into the generator the grant reserved in.
    // A world swapped under a live pool (rogue local transition) leaves the
    // server PRESENT but REBUILT — freeing stale ids into it overruns the
    // block free-lists (vfFreeID is unchecked) and corrupts the heap.
    // Mismatch → the reservations died with the old generator; forget.
    if (s_pool_world_gen == s_world_gen)
    {
        if (xrServer* srv = xrr_server())
            for (u16 id : s_peer_pool)
                srv->FreeID(id, 0);
    }
    else if (!s_peer_pool.empty())
        Msg("![xrRazom][idspace] lease pool: %u undrawn ids belong to a PREVIOUS world "
            "(gen %u != %u) — forgotten, not freed",
            (u32)s_peer_pool.size(), s_pool_world_gen, s_world_gen);
    s_peer_pool.clear();
    s_peer_pool_granted_total = 0;
    s_peer_starved_mints = 0;
    s_peer_refill_in_flight = false;
}

void xrr::idspace::peer_note_world_built()
{
    ++s_world_gen;
}

bool xrr::idspace::peer_pool_holds(u16 id)
{
    return std::find(s_peer_pool.begin(), s_peer_pool.end(), id) != s_peer_pool.end();
}

u32 xrr::idspace::peer_virgin_frontier_block()
{
    if (s_frontier_valid)
        return s_frontier_block;
    xrServer* srv = xrr_server();
    return srv ? srv->xrr_id_used_block_top() : 0;
}

void xrr::idspace::peer_on_world_created(bool loaded_from_save)
{
    if (loaded_from_save) return;   // transition/QuickLoad reload — same lineage, keep capture
    s_frontier_pending = true;
    s_frontier_valid   = false;
}

void xrr::idspace::peer_capture_frontier(const char* tag)
{
    if (!s_frontier_pending) return;
    // Peer half of the Stage 0.5 static census (host half rides
    // log_high_water) — fires once per world lineage, the fresh-join case
    // the reconcile sizing needs.
    log_static_census(tag);
    xrServer* srv = xrr_server();
    if (!srv) return;
    s_frontier_block   = srv->xrr_id_used_block_top();
    s_frontier_valid   = true;
    s_frontier_pending = false;
    Msg("[xrRazom][idspace] bootstrap frontier captured at %s: block %u (id %u)",
        tag, s_frontier_block, s_frontier_block * srv->xrr_id_block_size());
}

// ── Wave 6 stage 0 (A5): id-draw attribution window ──────────────────────────

void xrr::idspace::peer_begin_draw_trace(const char* tag)
{
    s_draw_trace_tag   = tag;
    s_draw_trace_count = 0;
    s_draw_trace_mints = 0;
}

void xrr::idspace::peer_end_draw_trace()
{
    // Report even when the window drew NOTHING: "the avatar spawn drew 0 ids"
    // is a real answer (it would mean the neighbouring id is drawn somewhere
    // else entirely), and a silent window is exactly the failure mode this whole
    // stage exists to remove.
    if (s_draw_trace_tag)
        Msg("[xrRazom][idspace] draw-trace(%s): %u lease draw(s), %u mint-site id(s) in this window",
            s_draw_trace_tag, s_draw_trace_count, s_draw_trace_mints);
    s_draw_trace_tag   = nullptr;
    s_draw_trace_count = 0;
    s_draw_trace_mints = 0;
}

// ── Wave 5 stage 0: creature-mirror occupancy probe ──────────────────────────
// See the header for what this measures and why the taxonomy — not the
// free/taken bit — is the finding.

namespace
{
    enum OccBucket : u8
    {
        OCC_FREE = 0,         // adoption would have succeeded
        OCC_SAME_CREATURE,    // the peer's own copy of this very NPC
        OCC_OTHER_CREATURE,   // a different creature — roster divergence
        OCC_NON_CREATURE,     // item / static squatting the id
        OCC_NO_ENTITY,        // bare generator reservation, no CSE behind it
        OCC_HOST_ACTOR,       // host id 0 — the peer's own actor, structural (§3A)
        OCC_COUNT
    };

    const char* const OCC_NAME[OCC_COUNT] = {
        "FREE", "SAME-CREATURE", "OTHER-CREATURE", "NON-CREATURE", "NO-ENTITY", "HOST-ACTOR"
    };

    u32 s_occ_npc[OCC_COUNT]     = { 0 };
    u32 s_occ_avatar[OCC_COUNT]  = { 0 };
    u32 s_occ_probes             = 0;
    // Occupants carrying m_tSpawnID != -1 — the ones a spawn-registry roster
    // reconcile could free. Splits "the peer's world is in the way" from "the
    // peer's runtime allocation is in the way", which need different fixes.
    u32 s_occ_registry_occupants = 0;

    // Only TAKEN probes print a line. FREE is both the expected answer and the
    // high-volume one (a join drain runs hundreds of mirror spawns), and a
    // diagnostic whose cost scales with the bulk operation it observes is a
    // performance defect in that operation — the Wave 6 stage 0 lesson. The
    // census below always reports, so an all-FREE run is still visible.
    u32 s_occ_logged = 0;
    constexpr u32 OCC_MAX_LINES = 16;

    void dump_occupancy_census(const char* tag);
}

void xrr::idspace::peer_probe_mirror_occupancy(u32 host_id, const char* section, bool is_avatar)
{
    if (!xrr_is_peer_session())  return;
    if (host_id >= u32(u16(-1))) return;
    xrServer* srv = xrr_server();
    if (!srv)                    return;

    ++s_occ_probes;
    const u16 id = static_cast<u16>(host_id);

    CSE_Abstract* occ = nullptr;
    OccBucket     bucket;
    if (host_id == 0)
        bucket = OCC_HOST_ACTOR;          // known-structural; never a roster finding
    else if (srv->xrr_id_is_free(id))
        bucket = OCC_FREE;
    else if ((occ = xrr_server_entity(id)) == nullptr)
        bucket = OCC_NO_ENTITY;
    else if (!occ->cast_creature_abstract())
        bucket = OCC_NON_CREATURE;
    else
    {
        // shared_str::c_str() is null on an unset name — strcmp would be UB.
        // A nameless occupant falls to OTHER-CREATURE, the conservative side:
        // it never invents a same-NPC match the census would read as proof.
        const char* occ_sec = occ->s_name.c_str();
        bucket = (occ_sec && section && 0 == std::strcmp(occ_sec, section))
                     ? OCC_SAME_CREATURE : OCC_OTHER_CREATURE;
    }

    u32* tally = is_avatar ? s_occ_avatar : s_occ_npc;
    ++tally[bucket];
    if (occ && occ->m_tSpawnID != ALife::_SPAWN_ID(-1))
        ++s_occ_registry_occupants;

    if (bucket == OCC_FREE)
        return;

    if (s_occ_logged > OCC_MAX_LINES)
        return;
    if (s_occ_logged == OCC_MAX_LINES)
    {
        ++s_occ_logged;   // print the cap notice exactly once
        Msg("![xrRazom][idspace][w5] occupancy: capped at %u lines this segment — "
            "the rest are counted only (census on dump)", OCC_MAX_LINES);
        return;
    }
    ++s_occ_logged;

    if (occ)
        // spawn_id + parent are the discriminators xrr_adopt_host_id already
        // relies on: they say WHICH world-creation path minted the squatter,
        // which is what decides whether a roster reconcile can clear it.
        Msg("![xrRazom][idspace][w5] mirror host=%u (%s%s) %s — occupant %s spawn_id=%d parent=%u",
            host_id, section ? section : "?", is_avatar ? ", avatar" : "",
            OCC_NAME[bucket], occ->s_name.c_str(),
            occ->m_tSpawnID == ALife::_SPAWN_ID(-1) ? -1 : int(occ->m_tSpawnID),
            u32(occ->ID_Parent));
    else
        Msg("![xrRazom][idspace][w5] mirror host=%u (%s%s) %s — %s",
            host_id, section ? section : "?", is_avatar ? ", avatar" : "",
            OCC_NAME[bucket],
            bucket == OCC_HOST_ACTOR
                ? "id 0 is this peer's own actor — structural, see plan §3A"
                : (peer_pool_holds(id) ? "IN LEASE POOL" : "not pool — mid-destroy?"));
}

namespace
{
void dump_occupancy_census(const char* tag)
{
    if (!s_occ_probes)
        return;

    Msg("[xrRazom][idspace][w5] mirror-occupancy census (%s): %u probe(s)", tag, s_occ_probes);
    Msg("[xrRazom][idspace][w5]   NPC/monster: free=%u same-creature=%u other-creature=%u "
        "non-creature=%u no-entity=%u host-actor=%u",
        s_occ_npc[OCC_FREE], s_occ_npc[OCC_SAME_CREATURE], s_occ_npc[OCC_OTHER_CREATURE],
        s_occ_npc[OCC_NON_CREATURE], s_occ_npc[OCC_NO_ENTITY], s_occ_npc[OCC_HOST_ACTOR]);
    Msg("[xrRazom][idspace][w5]   avatar:      free=%u same-creature=%u other-creature=%u "
        "non-creature=%u no-entity=%u host-actor=%u",
        s_occ_avatar[OCC_FREE], s_occ_avatar[OCC_SAME_CREATURE], s_occ_avatar[OCC_OTHER_CREATURE],
        s_occ_avatar[OCC_NON_CREATURE], s_occ_avatar[OCC_NO_ENTITY], s_occ_avatar[OCC_HOST_ACTOR]);
    if (s_occ_registry_occupants)
        Msg("[xrRazom][idspace][w5]   %u occupant(s) are spawn-registry objects (spawn_id != -1) — "
            "a roster reconcile would free those ids", s_occ_registry_occupants);
}
}   // namespace

void xrr::idspace::reset_mirror_occupancy(const char* tag)
{
    dump_occupancy_census(tag);   // no-op when nothing was probed
    for (u32 i = 0; i < u32(OCC_COUNT); ++i)
    {
        s_occ_npc[i]    = 0;
        s_occ_avatar[i] = 0;
    }
    s_occ_probes             = 0;
    s_occ_registry_occupants = 0;
    s_occ_logged             = 0;
}

u16 xrr_lease_draw()
{
    if (!xrr_is_peer_session())
        return 0xffff;

    XrrNetManager* mgr = XrrNetManager::get();

    if (s_peer_pool.empty())
    {
        // Starvation: only meaningful once a lease was actually granted this
        // world-entry (the bootstrap and the pre-grant window run vanilla
        // fresh mints by design — those are not starvation).
        if (s_peer_pool_granted_total)
        {
            ++s_peer_starved_mints;
            Msg("![xrRazom][idspace] lease pool DRY — falling back to local fresh mint (starved %u)",
                s_peer_starved_mints);
        }
        else
        {
            // No lease yet this world-entry. Not starvation, but not free
            // either: note_pregrant_mint tallies it against the frontier so the
            // census can say how much of the window the peer minted through.
            s_last_draw_pregrant = true;
        }
        return 0xffff;
    }

    s_last_draw_pregrant = false;
    const u16 id = s_peer_pool.back();
    s_peer_pool.pop_back();

    if (s_draw_trace_tag && s_draw_trace_count < DRAW_TRACE_MAX_LINES)
        Msg("[xrRazom][idspace] draw-trace(%s) #%u: id=%u (pool now %u)",
            s_draw_trace_tag, s_draw_trace_count + 1, u32(id), (u32)s_peer_pool.size());
    if (s_draw_trace_tag)
        ++s_draw_trace_count;

    if (!s_peer_refill_in_flight && s_peer_pool.size() < REFILL_AT && mgr)
    {
        s_peer_refill_in_flight = true;
        const u16 wanted = static_cast<u16>(LEASE_INITIAL - s_peer_pool.size());
        XrrWriter w;
        w.w_u64(mgr->get_my_snetid());
        w.w_u16(wanted);
        mgr->send_to_host_reliable(XrrMsgType::ID_LEASE_REFILL, w.buf);
        Msg("[xrRazom][idspace] lease pool low (%u) — refill of %u requested",
            (u32)s_peer_pool.size(), u32(wanted));
    }
    return id;
}

// ── RPC readers (dispatched from xrr_net_rpc.cpp) ────────────────────────────

void xrr_handle_id_lease_grant(XrrReader& rd)
{
    const u16 count = rd.r_u16();
    xr_vector<u16> ids;
    ids.reserve(count);
    for (u16 i = 0; i < count && rd.good(); ++i)
        ids.push_back(rd.r_u16());
    if (!ids.empty())
        xrr::idspace::peer_apply_lease_grant(ids.data(), (u32)ids.size());
}

void xrr_handle_id_lease_refill(XrrReader& rd, u32 sender_conn)
{
    const u64 claimed = rd.r_u64();
    const u16 wanted  = rd.r_u16();
    if (!rd.good()) return;

    // The payload netid is a claim; the connection is the identity. A stale or
    // confused peer naming another peer's netid here would refill — and via the
    // per-entry free-first lifecycle, could free — someone else's lease.
    XrrNetManager* mgr = XrrNetManager::get();
    XrrPlayerManager* pm = mgr ? mgr->get_player_manager() : nullptr;
    const u64 sender_netid = pm ? pm->netid_by_conn(sender_conn) : 0;
    if (!sender_netid)
    {
        Msg("![xrRazom][idspace] lease refill from an unregistered connection — ignored");
        return;
    }
    if (sender_netid != claimed)
        Msg("![xrRazom][idspace] lease refill claims netid %llu but the sender is %llu — using the sender",
            claimed, sender_netid);
    xrr::idspace::host_refill_lease(sender_netid, wanted);
}
