#include "stdafx.h"
#include "pch_script.h"
#include "xrr_mirror_map.h"
#include "ai_space.h"
#include "alife_simulator.h"
#include "alife_object_registry.h"
#include "xrServer_Objects_ALife.h"
#include "Level.h"
#include "../../xrEngine/xr_object_list.h"

static xr_map<u32, u16> s_host_to_local;
static xr_map<u16, u32> s_local_to_host;

u16 xrr_host_to_local_item_id(u32 host_id)
{
    auto it = s_host_to_local.find(host_id);
    return (it != s_host_to_local.end()) ? it->second : u16(-1);
}

u32 xrr_local_to_host_item_id(u16 local_id)
{
    auto it = s_local_to_host.find(local_id);
    return (it != s_local_to_host.end()) ? it->second : 0;
}

void xrr_mirror_map_record(u32 host_id, u16 local_id)
{
    s_host_to_local[host_id] = local_id;
    s_local_to_host[local_id] = host_id;
}

void xrr_mirror_map_erase_host(u32 host_id)
{
    auto it = s_host_to_local.find(host_id);
    if (it == s_host_to_local.end()) return;
    const u16 local_id = it->second;
    s_host_to_local.erase(it);
    s_local_to_host.erase(local_id);
}

void xrr_mirror_map_erase_local(u16 local_id)
{
    auto it = s_local_to_host.find(local_id);
    if (it == s_local_to_host.end()) return;
    const u32 host_id = it->second;
    s_local_to_host.erase(it);
    s_host_to_local.erase(host_id);
}

bool xrr_mirror_map_has_host(u32 host_id)
{
    return s_host_to_local.find(host_id) != s_host_to_local.end();
}

void xrr_mirror_map_clear()
{
    s_host_to_local.clear();
    s_local_to_host.clear();
}

void xrr_mirror_map_release_all()
{
    if (s_host_to_local.empty()) return;

    const CALifeSimulator* alife_c = ai().get_alife();
    if (!alife_c)
    {
        xrr_mirror_map_clear();
        return;
    }
    CALifeSimulator* alife = const_cast<CALifeSimulator*>(alife_c);

    u32 destroyed = 0;
    for (const auto& kv : s_host_to_local)
    {
        const u16 cid = kv.second;
        CSE_Abstract* se = alife_c->objects().object(cid, true);
        if (!se) continue;

        CSE_ALifeObject* ao = smart_cast<CSE_ALifeObject*>(se);
        if (ao && ao->m_bOnline && g_pGameLevel)
        {
            NET_Packet P;
            P.w_begin(M_EVENT);
            P.w_u32(Level().timeServer());
            P.w_u16(GE_DESTROY);
            P.w_u16(cid);
            Level().Send(P, net_flags(TRUE, TRUE));
        }
        else
        {
            alife->release(se, true);
        }
        ++destroyed;
    }

    if (destroyed)
        Msg("[xrRazom] mirror_map_release_all: released %u entries", destroyed);

    xrr_mirror_map_clear();
}

// ── ID translation ───────────────────────────────────────────────────────

CObject* xrr_resolve_host_id(u16 host_id)
{
    if (!g_pGameLevel) return nullptr;
    CObject* obj = Level().Objects.net_Find(host_id);
    if (obj) return obj;
    const u16 local_id = xrr_host_to_local_item_id(host_id);
    if (local_id == u16(-1)) return nullptr;
    return Level().Objects.net_Find(local_id);
}

u16 xrr_wire_id_from_local(u16 local_id)
{
    const u32 host_id = xrr_local_to_host_item_id(local_id);
    return (host_id != 0) ? static_cast<u16>(host_id) : local_id;
}
