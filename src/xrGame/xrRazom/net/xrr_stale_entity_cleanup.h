#pragma once
#include "xrCore/_stl_extensions.h"
#include <unordered_set>

class XrrStaleEntityCleanup
{
public:
    void add_proxy(u32 host_id)   { m_proxy_ids.push_back(host_id); }
    void collect_mirrors(const std::unordered_set<u16>& mirror_client_ids);
    void release_all();
    void clear()          { m_proxy_ids.clear(); m_mirror_ids.clear(); }
    void clear_proxies()  { m_proxy_ids.clear(); }

private:
    xr_vector<u32> m_proxy_ids;
    xr_vector<u16> m_mirror_ids;
};
