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

u16 xrr_adopt_host_id(u32 host_id, const char* what)
{
    if (!xrr_is_peer_session())      return u16(-1);
    if (host_id >= u32(u16(-1)))     return u16(-1);
    xrServer* srv = g_pGameLevel ? Level().Server : nullptr;
    if (!srv)                        return u16(-1);
    if (!srv->xrr_id_is_free(static_cast<u16>(host_id)))
    {
        // Loud: the only trace of the identity-less mint. Not the alife registry:
        // a non-alife occupant (NPC bolt) would read as "reserved, NO entity".
        CSE_Abstract* occ = xrr_server_entity(static_cast<u16>(host_id));
        if (occ)
            Msg("![xrRazom][idspace] host_id=%u taken locally (%s) — occupant %s spawn_id=%d parent=%u — minting identity-less",
                host_id, what ? what : "?", occ->s_name.c_str(),
                occ->m_tSpawnID == ALife::_SPAWN_ID(-1) ? -1 : int(occ->m_tSpawnID),
                u32(occ->ID_Parent));
        else
            // IN LEASE POOL: the host leased this id to us, yet a channel still names it.
            Msg("![xrRazom][idspace] host_id=%u taken locally (%s) — reserved, NO entity (%s) — minting identity-less",
                host_id, what ? what : "?",
                xrr::idspace::peer_pool_holds(static_cast<u16>(host_id))
                    ? "IN LEASE POOL" : "not pool — mid-destroy?");
        return u16(-1);
    }

    // An ONLINE release frees the id but only queues the old CObject's GE_DESTROY;
    // left exportable, it would be read as the adopted class (Process_update
    // size-mismatch fatal).
    xrr_destroy_client_object(static_cast<u16>(host_id));

    return static_cast<u16>(host_id);
}

CObject* xrr_resolve_host_id(u16 host_id)
{
    if (!g_pGameLevel) return nullptr;
    return Level().Objects.net_Find(host_id);
}
