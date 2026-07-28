#pragma once
#include "xrCore/_stl_extensions.h"
#include <unordered_map>

class MirrorRegistry;

class XrrNpcInventoryQueue
{
public:
    void queue(u32 sync_uid, xr_vector<u8> payload);
    void drain(const MirrorRegistry& mirrors);
    void clear() { m_entries.clear(); m_settling.clear(); }
    bool empty() const { return m_entries.empty(); }

    // True if an inventory snapshot for this NPC (keyed by never-recycled
    // sync-uid) is still queued, OR was applied within the last SETTLE_MS
    // (Wave 6 stage 3). The weapon arm waits on this before fallback-spawning,
    // so a join NPC's weapon comes from the snapshot rather than a duplicate
    // spawn. The settle window exists because apply's items come online frames
    // AFTER the apply — measured 2 ms between `inventory apply: adopted=3` and
    // the duplicate `mirror weapon fallback spawned` for the same mirror: the
    // queue entry was consumed, reconcile couldn't see the offline items, and
    // the drain minted. Same mechanism as the avatar side's GEAR_INFLIGHT_MS.
    bool has_pending(u32 sync_uid) const;

private:
    struct Entry {
        u32           sync_uid{ 0 };
        xr_vector<u8> payload;     // raw snapshot list payload
        u32           deadline_ms{ 0 };
    };
    xr_vector<Entry> m_entries;
    // sync_uid → settle deadline (Device.dwTimeGlobal ms); entries expire by
    // comparison, wholesale cleanup in clear() with the rest of the queue.
    std::unordered_map<u32, u32> m_settling;
};
