#include "stdafx.h"
#include "xrr_grenade_link.h"

// See the header. Two tiny maps, peer-side only, one entry per in-flight
// originator grenade.
static xr_map<u32, u16> s_host_to_local;
static xr_map<u16, u32> s_local_to_host;

void xrr_grenade_link_record(u32 host_id, u16 local_id)
{
    s_host_to_local[host_id]  = local_id;
    s_local_to_host[local_id] = host_id;
}

void xrr_grenade_link_erase_local(u16 local_id)
{
    auto it = s_local_to_host.find(local_id);
    if (it == s_local_to_host.end()) return;
    s_host_to_local.erase(it->second);
    s_local_to_host.erase(it);
}

u16 xrr_grenade_link_to_local(u32 host_id)
{
    auto it = s_host_to_local.find(host_id);
    return (it != s_host_to_local.end()) ? it->second : u16(-1);
}

u16 xrr_grenade_link_to_host(u16 local_id)
{
    auto it = s_local_to_host.find(local_id);
    return (it != s_local_to_host.end()) ? static_cast<u16>(it->second) : u16(-1);
}

void xrr_grenade_link_clear()
{
    s_host_to_local.clear();
    s_local_to_host.clear();
}
