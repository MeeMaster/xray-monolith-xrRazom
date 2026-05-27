#include "stdafx.h"
#include "pch_script.h"
#include "xrr_stale_entity_cleanup.h"
#include "ai_space.h"
#include "alife_simulator.h"
#include "alife_object_registry.h"
#include "xrServer_Objects_ALife.h"
#include "Level.h"
#include "NET_Queue.h"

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
}
