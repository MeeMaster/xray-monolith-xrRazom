#pragma once
#include "xrCore/_stl_extensions.h"
#include "../sync/xrr_item_snapshot.h"
#include <unordered_map>

class MirrorRegistry;

// Pending CONTAINER_SNAPSHOT kind=Npc sets whose target is not online yet
// (join race: the snapshot rides the same reliable stream as the online bulk,
// but the mirror object materialises ticks later). Keyed on the never-recycled
// sync-uid — a host-id key would be the unsound deferred-id-keyed-queue
// pattern: a release + re-mint inside the queue window would apply NPC A's
// inventory to the unrelated NPC B that inherited its id. host_id rides along
// for the static-trader resolve (never mirror-registered → no uid mapping).
class XrrNpcInventoryQueue
{
public:
    void queue(u32 sync_uid, u32 host_id, xr_vector<XrrItemSnapshot> items,
               u32 money, xr_string cfg, bool stock);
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
        u32                        sync_uid{ 0 };
        u32                        host_id{ 0 };
        xr_vector<XrrItemSnapshot> items;
        u32                        money{ 0 };
        xr_string                  cfg;        // trade cfg path ("" = none sent)
        bool                       stock{ false };  // trade-stock semantics on apply
        u32                        deadline_ms{ 0 };
    };
    xr_vector<Entry> m_entries;
    // sync_uid → settle deadline (Device.dwTimeGlobal ms); entries expire by
    // comparison, wholesale cleanup in clear() with the rest of the queue.
    std::unordered_map<u32, u32> m_settling;
};
