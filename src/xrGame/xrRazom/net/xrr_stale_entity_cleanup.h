#pragma once
#include "xrCore/_stl_extensions.h"

// Deferred release of stale peer-proxy alife entities across a level transition.
// (Mirror NPCs are no longer tracked here — they spawn with flCanSave=FALSE in
// xrr_mirror_spawn, so they're never serialized and never resurrected by the
// cross-level autosave reload. See [[mirror-teardown-model]].)
class XrrStaleEntityCleanup
{
public:
    void add_proxy(u32 host_id)   { m_proxy_ids.push_back(host_id); }
    void release_all();
    void clear()          { m_proxy_ids.clear(); }
    void clear_proxies()  { m_proxy_ids.clear(); }

private:
    xr_vector<u32> m_proxy_ids;
};
