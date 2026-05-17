#pragma once
#include "xrCore/_stl_extensions.h"

class MirrorRegistry;

class XrrNpcInventoryQueue
{
public:
    void queue(u32 host_id, xr_vector<u8> payload);
    void drain(const MirrorRegistry& mirrors);
    void clear() { m_entries.clear(); }
    bool empty() const { return m_entries.empty(); }

private:
    struct Entry {
        u32           host_id{ 0 };
        xr_vector<u8> payload;     // raw snapshot list payload
        u32           deadline_ms{ 0 };
    };
    xr_vector<Entry> m_entries;
};
