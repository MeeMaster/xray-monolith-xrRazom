#include "stdafx.h"
#include "pch_script.h"
#include "xrr_mirror_map.h"
#include "xrr_entity_release.h"
#include "ai_space.h"
#include "alife_simulator.h"
#include "alife_object_registry.h"
#include "xrServer_Objects_ALife.h"
#include "Level.h"
#include "xrServer.h"                    // xrr_id_is_free probe (Wave 1 adopt)
#include "../core/xrr_engine_bridge.h"  // xrr_is_peer_session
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

u16 xrr_adopt_host_id(u32 host_id, const char* what)
{
    if (!xrr_is_peer_session())      return u16(-1);
    if (host_id >= u32(u16(-1)))     return u16(-1);
    xrServer* srv = g_pGameLevel ? Level().Server : nullptr;
    if (!srv)                        return u16(-1);
    if (!srv->xrr_id_is_free(static_cast<u16>(host_id)))
    {
        // §3.4 fallback, loud by design: measures how often shared identity
        // cannot be established (pickup leak, release gaps). Diagnose the
        // occupant: an alife entity (section + spawn id tell which class of
        // squatter), or a bare generator reservation with no entity (lease
        // pool / free-list oddity) — the two need different fixes.
        const CALifeSimulator* alife_c = ai().get_alife();
        CSE_Abstract* occ = alife_c
            ? alife_c->objects().object(static_cast<u16>(host_id), true)
            : nullptr;
        if (occ)
            Msg("![xrRazom][idspace] host_id=%u taken locally (%s) — occupant %s spawn_id=%d — falling back to mapped mirror",
                host_id, what ? what : "?", occ->s_name.c_str(),
                occ->m_tSpawnID == ALife::_SPAWN_ID(-1) ? -1 : int(occ->m_tSpawnID));
        else
            Msg("![xrRazom][idspace] host_id=%u taken locally (%s) — reserved, NO entity (lease pool?) — falling back to mapped mirror",
                host_id, what ? what : "?");
        return u16(-1);
    }
    return static_cast<u16>(host_id);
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
    u32 destroyed = 0;
    for (const auto& kv : s_host_to_local)
    {
        const u16 cid = kv.second;
        if (!alife_c->objects().object(cid, true)) continue;
        xrr_release_entity(cid);   // online → GE_DESTROY, offline → release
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
    // Map-first: host and peer id pools overlap, so a mapped mirror means the
    // host's id refers to that runtime object — an identity net_Find first
    // would hit an unrelated local object at the same id (feeds PHYS_STATE_BULK,
    // DESTROYABLE_DESTROY, EXPLOSIVE_EXPLODE, telekinesis). Same order as
    // artifact_sync's resolve_artifact_id.
    const u16 local_id = xrr_host_to_local_item_id(host_id);
    if (local_id != u16(-1))
        return Level().Objects.net_Find(local_id);
    return Level().Objects.net_Find(host_id);
}

u16 xrr_wire_id_from_local(u16 local_id)
{
    const u32 host_id = xrr_local_to_host_item_id(local_id);
    return (host_id != 0) ? static_cast<u16>(host_id) : local_id;
}
