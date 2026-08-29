#pragma once
#include "xrCore/_stl_extensions.h"
#include "../sync/xrr_item_snapshot.h"
#include <unordered_map>

class MirrorRegistry;

// Pending CONTAINER_SNAPSHOT kind=Npc sets whose target is not online yet
// (join race: the snapshot rides the same reliable stream as the online bulk,
// but the mirror object materialises ticks later).
//
// This is a deferred id-keyed queue, the pattern that is unsound when an id can
// recycle under a waiting entry. What makes it sound here is `drop`: the host's
// ENTITY_RELEASED / ENTITY_OFFLINE rides the same ordered reliable stream and
// always precedes any re-mint of that id, and the teardown calls drop() — so no
// entry can outlive the entity it was addressed to. Entries carry no deadline:
// the host sends each set once, and at join framerates the mirror bulk
// materialises seconds after the snapshots arrive, so any timer can expire a
// loadout that is still deliverable. An entry waits until its mirror resolves
// or a despawn edge / teardown invalidates it; one entry per owner, newest wins.
class XrrNpcInventoryQueue
{
public:
    void queue(u32 host_id, xr_vector<XrrItemSnapshot> items,
               u32 money, xr_string cfg, bool stock);
    // Forget everything addressed to this id — queued sets and the settle window.
    // Called from the host-authoritative despawn edge; see the class comment.
    void drop(u16 id);
    void drain(const MirrorRegistry& mirrors);
    void clear();
    bool empty() const { return m_entries.empty(); }

    // True if an inventory snapshot for this NPC is still queued, OR was applied
    // within the last SETTLE_MS (Wave 6 stage 3). The weapon arm waits on this
    // before fallback-spawning, so a join NPC's weapon comes from the snapshot
    // rather than a duplicate spawn. The settle window exists because the applied
    // items come online several frames after the apply — without it, reconcile
    // finds nothing yet and the drain mints a duplicate. Same mechanism as the
    // avatar side's GEAR_INFLIGHT_MS.
    bool has_pending(u16 id) const;

private:
    struct Entry {
        u32                        host_id{ 0 };
        xr_vector<XrrItemSnapshot> items;
        u32                        money{ 0 };
        xr_string                  cfg;        // trade cfg path ("" = none sent)
        bool                       stock{ false };  // trade-stock semantics on apply
    };
    xr_vector<Entry> m_entries;
    // entity id → settle deadline (Device.dwTimeGlobal ms); entries expire by
    // comparison, wholesale cleanup in clear() with the rest of the queue.
    std::unordered_map<u16, u32> m_settling;
};
