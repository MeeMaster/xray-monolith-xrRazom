#include "stdafx.h"
#include "pch_script.h"
#include "xrr_mirror_map.h"
#include "ai_space.h"
#include "alife_simulator.h"
#include "alife_object_registry.h"
#include "xrServer_Objects_ALife.h"
#include "Level.h"
#include "xrServer.h"
#include "xrr_entity_release.h"
#include "../core/xrr_id_space.h"
#include "../core/xrr_engine_bridge.h"
#include "../../xrEngine/xr_object_list.h"

u16 xrr_adopt_host_id(u32 host_id)
{
    if (!xrr_is_peer_session())      return u16(-1);
    if (host_id >= u32(u16(-1)))     return u16(-1);
    xrServer* srv = g_pGameLevel ? Level().Server : nullptr;
    if (!srv)                        return u16(-1);
    if (!srv->xrr_id_is_free(static_cast<u16>(host_id))) return u16(-1);

    // An ONLINE release frees the id but only queues the old CObject's GE_DESTROY;
    // left exportable, it would be read as the adopted class (Process_update
    // size-mismatch fatal).
    xrr_destroy_client_object(static_cast<u16>(host_id));

    return static_cast<u16>(host_id);
}

XrrIdClaim xrr_claim_host_id(u16 id, pcstr section, pcstr site, bool spawns_online)
{
    if (id == u16(-1)) return XrrIdClaim::Refused;
    xrServer* srv = g_pGameLevel ? Level().Server : nullptr;
    if (!srv) return XrrIdClaim::Wait;

    if (!srv->xrr_id_is_free(id))
    {
        // Not the alife registry: a non-alife occupant (the NPC bolt) has a server entity.
        if (xrr_server_entity(id))
        {
            if (!xrr_release_squatter(id, section, site)) return XrrIdClaim::Refused;
        }
        else if (xrr::idspace::peer_pool_holds(id))
        {
            Msg("![xrRazom][idspace] %s: id=%u sec=%s — withdrawn from this peer's lease pool",
                site, u32(id), section);
            xrr::idspace::peer_pool_withdraw(id);
        }
    }
    // Adopting first destroys an orphan client object, which the slot test would wait on.
    if (xrr_adopt_host_id(id) != id) return XrrIdClaim::Wait;
    if (spawns_online && !xrr_client_slots_clear(id)) return XrrIdClaim::Wait;
    return XrrIdClaim::Claimed;
}

CObject* xrr_resolve_host_id(u16 host_id)
{
    if (!g_pGameLevel) return nullptr;
    return Level().Objects.net_Find(host_id);
}
