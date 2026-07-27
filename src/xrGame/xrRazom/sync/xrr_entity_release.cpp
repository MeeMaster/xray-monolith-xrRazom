#include "stdafx.h"
#include "pch_script.h"
#include "xrr_entity_release.h"
#include "xrr_container_sync.h"   // xrr_force_destroy_object (no-CSE orphan fallback)
#include "ai_space.h"
#include "alife_simulator.h"
#include "alife_object_registry.h"
#include "xrServer_Objects_ALife.h"
#include "Level.h"
#include "xrServer.h"

CSE_Abstract* xrr_server_entity(u16 id)
{
    if (ai().get_alife())
        if (CSE_Abstract* se = ai().alife().objects().object(id, true))
            return se;
    if (g_pGameLevel && Level().Server)
        return Level().Server->ID_to_entity(id);
    return nullptr;
}

void xrr_release_entity(u16 id)
{
    if (ai().get_alife())
    {
        CSE_Abstract* se = ai().alife().objects().object(id, true);
        if (se)
        {
            CSE_ALifeObject* ao = smart_cast<CSE_ALifeObject*>(se);
            if (ao && ao->m_bOnline && g_pGameLevel)
            {
                // Online: route through the engine event pipeline so the CObject
                // is destroyed too (children-first via GE_OWNERSHIP_REJECT), and
                // the id is freed only once nothing references it.
                NET_Packet P;
                P.w_begin(M_EVENT);
                P.w_u32(Level().timeServer());
                P.w_u16(GE_DESTROY);
                P.w_u16(id);
                Level().Send(P, net_flags(TRUE, TRUE));
                return;
            }
            // Offline: no client CObject exists; release() recursively frees the
            // server entity + children.
            const_cast<CALifeSimulator*>(ai().get_alife())->release(se, true);
            return;
        }
    }
    // Live non-alife entity (the CInventoryOwner::spawn_supplies NPC bolt
    // class): the registry misses but the server entity is real and its client
    // object is live by construction. GE_DESTROY handles it end-to-end —
    // Process_event_destroy's alife release is registry-guarded
    // (xrServer_process_event_destroy.cpp:122) and entity_Destroy frees the id.
    // The old path fell through to the orphan destroy, which killed the client
    // object and leaked the server entity + id.
    if (g_pGameLevel && Level().Server && Level().Server->ID_to_entity(id))
    {
        NET_Packet P;
        P.w_begin(M_EVENT);
        P.w_u32(Level().timeServer());
        P.w_u16(GE_DESTROY);
        P.w_u16(id);
        Level().Send(P, net_flags(TRUE, TRUE));
        return;
    }
    // Orphan: a client CObject with no server entity (e.g. id already freed).
    xrr_force_destroy_object(id);
}
