#include "stdafx.h"
#include "pch_script.h"
#include "xrr_entity_release.h"
#include "xrr_container_sync.h"   // xrr_force_destroy_object (no-CSE orphan fallback)
#include "xrr_mirror_map.h"       // xrr_diag_note_released_id (XRR_DIAG tap)
#include "ai_space.h"
#include "alife_simulator.h"
#include "alife_object_registry.h"
#include "xrServer_Objects_ALife.h"
#include "Level.h"
#include "../../xrEngine/xr_object_list.h"   // Level().Objects.net_Find (was_online probe)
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

// ── Cause discriminator (Wave 6 stage 0) ─────────────────────────────────────
// See the header. Two rolling frame buckets rather than a map with timestamps:
// the answer is only ever needed for this frame and the last, and a bulk release
// pass must not be able to grow the storage.
namespace
{
    u32          s_rel_frame = 0;
    xr_set<u16>  s_rel_now;    // ids xrRazom released on s_rel_frame
    xr_set<u16>  s_rel_prev;   // ... on the frame before that

    void rel_roll()
    {
        const u32 f = Device.dwFrame;
        if (s_rel_frame == f) return;
        if (s_rel_frame + 1 == f)
        {
            s_rel_prev.swap(s_rel_now);   // last frame becomes the previous one
            s_rel_now.clear();
        }
        else
        {
            s_rel_prev.clear();           // a gap: nothing is in flight any more
            s_rel_now.clear();
        }
        s_rel_frame = f;
    }
}

bool xrr_release_in_flight(u16 id)
{
    rel_roll();
    return s_rel_now.count(id) != 0 || s_rel_prev.count(id) != 0;
}

void xrr_release_entity(u16 id)
{
    // Recorded BEFORE anything is sent: on a peer Level().Send dispatches into
    // the in-process xrServer inline, so Process_event_destroy -- and the
    // GE_OWNERSHIP_REJECT it fires at the item's parent -- runs inside the calls
    // below. Noting the id afterwards would mark it too late to be seen by the
    // very reject it caused.
    rel_roll();
    s_rel_now.insert(id);

    // XRR_DIAG (Wave 6 stage 0, A4): arm the adopt-side ADOPT-OVER-RELEASED tap
    // HERE rather than at the two ghost-static drain sites that used to be its
    // only arming points. Those cover statics and nothing else, so the detector
    // was structurally blind to the three paths this wave is about — the
    // container surplus loop, the NPC-inventory clear, and every delta release —
    // which is why all 202 hits in the last peer log were statics.
    //
    // `was_online` is derived from the live client object, the same test the
    // ghost drain used: an ONLINE release goes out as GE_DESTROY, which frees the
    // id server-side NOW and destroys the CObject a frame later, so an adoption
    // in between can land on an id whose destroy is still in flight. Purely
    // observational — every branch below is unchanged.
    xrr_diag_note_released_id(id, g_pGameLevel && Level().Objects.net_Find(id) != nullptr);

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
