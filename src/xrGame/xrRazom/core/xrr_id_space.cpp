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

#include <algorithm>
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
}

void xrr::idspace::reset_mint_stats(const char* reason)
{
    dump_mint_stats(reason);   // close out the previous segment, if any
    s_mint_total = 0;
    s_mint_by_section.clear();
}

void xrr_note_fresh_id_mint(u16 id, const char* section)
{
    if (!xrr_is_peer_session())
        return;

    ++s_mint_total;
    s_mint_by_section[section ? section : "<null>"]++;

    if (s_mint_total <= MINT_LOG_EACH_FIRST)
        Msg("[xrRazom][idspace][mint] #%u id=%u section=%s",
            s_mint_total, u32(id), section ? section : "<null>");
    else if (0 == (s_mint_total % MINT_LOG_EVERY))
        Msg("[xrRazom][idspace][mint] running total: %u", s_mint_total);
}
