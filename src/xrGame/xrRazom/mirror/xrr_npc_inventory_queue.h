#pragma once
#include "xrCore/_stl_extensions.h"

class MirrorRegistry;

class XrrNpcInventoryQueue
{
public:
    void queue(u32 sync_uid, xr_vector<u8> payload);
    void drain(const MirrorRegistry& mirrors);
    void clear() { m_entries.clear(); }
    bool empty() const { return m_entries.empty(); }

    // True if an inventory snapshot for this NPC (keyed by never-recycled sync-uid)
    // is still queued (not yet applied). The weapon arm waits on this before
    // fallback-spawning, so a join NPC's weapon comes from the snapshot rather
    // than a duplicate spawn.
    bool has_pending(u32 sync_uid) const
    {
        for (const Entry& e : m_entries)
            if (e.sync_uid == sync_uid) return true;
        return false;
    }

private:
    struct Entry {
        u32           sync_uid{ 0 };
        xr_vector<u8> payload;     // raw snapshot list payload
        u32           deadline_ms{ 0 };
    };
    xr_vector<Entry> m_entries;
};
