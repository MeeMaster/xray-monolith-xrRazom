#include "stdafx.h"
#include "pch_script.h"
#include "xrr_stale_entity_cleanup.h"
#include "ai_space.h"
#include "alife_simulator.h"
#include "alife_object_registry.h"
#include "xrServer_Objects_ALife.h"
#include "Level.h"
#include "NET_Queue.h"

void XrrStaleEntityCleanup::collect_mirrors(const std::unordered_set<u16>& mirror_client_ids)
{
    m_mirror_ids.reserve(m_mirror_ids.size() + mirror_client_ids.size());
    for (u16 id : mirror_client_ids)
        m_mirror_ids.push_back(id);
}

void XrrStaleEntityCleanup::release_all()
{
    if (!m_proxy_ids.empty())
    {
        if (const CALifeSimulator* ca = ai().get_alife())
        {
            CALifeSimulator* a = const_cast<CALifeSimulator*>(ca);
            for (u32 hid : m_proxy_ids)
            {
                CSE_Abstract* se = ca->objects().object(static_cast<u16>(hid), true);
                if (!se) continue;
                CSE_ALifeObject* ao = smart_cast<CSE_ALifeObject*>(se);
                if (ao && ao->m_bOnline && g_pGameLevel)
                {
                    NET_Packet P;
                    P.w_begin(M_EVENT);
                    P.w_u32(Level().timeServer());
                    P.w_u16(GE_DESTROY);
                    P.w_u16(static_cast<u16>(hid));
                    Level().Send(P, net_flags(TRUE, TRUE));
                    Msg("[xrRazom] GE_DESTROY stale online proxy id=%u", hid);
                }
                else
                {
                    a->release(se, true);
                    Msg("[xrRazom] Released stale proxy id=%u", hid);
                }
            }
        }
        m_proxy_ids.clear();
    }

    if (!m_mirror_ids.empty())
    {
        if (const CALifeSimulator* ca = ai().get_alife())
        {
            CALifeSimulator* a = const_cast<CALifeSimulator*>(ca);
            for (u16 cid : m_mirror_ids)
            {
                CSE_Abstract* se = ca->objects().object(cid, true);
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
                    Msg("[xrRazom] GE_DESTROY stale online mirror id=%u", cid);
                }
                else
                {
                    const xr_vector<u16> children_copy = se->children;
                    for (u16 child_id : children_copy)
                    {
                        CSE_Abstract* child_se = ca->objects().object(child_id, true);
                        if (child_se) a->release(child_se, true);
                    }
                    a->release(se, true);
                    Msg("[xrRazom] Released stale mirror id=%u children=%u",
                        cid, (u32)children_copy.size());
                }
            }
        }
        m_mirror_ids.clear();
    }
}
