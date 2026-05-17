#include "stdafx.h"
#include "pch_script.h"
#include "xrr_relation_sync.h"
#include "../net/xrr_net_manager.h"
#include "../net/xrr_net_rpc.h"
#include "../core/xrr_buf.h"
#include "Level.h"
#include "Actor.h"
#include "InventoryOwner.h"
#include "relation_registry.h"
#include "alife_registry_wrappers.h"
#include "relation_registry_defs.h"
#include "ai_space.h"
#include "alife_simulator.h"
#include "alife_object_registry.h"
#include "xrServer_Objects_ALife_Monsters.h"

// ── Host-side: send relation state to the owning peer ────────────────────────

void xrr_send_relation_sync(u16 proxy_id)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host()) return;

    u64 peer_netid = mgr->player_dummy_peer_netid(proxy_id);
    if (peer_netid == 0) return;

    // Collect community goodwill entries toward this proxy.
    const RELATION_DATA* proxy_rel =
        RELATION_REGISTRY::relation_registry().registry().objects_ptr(proxy_id);

    XrrWriter w;

    u8 comm_count = 0;
    u8 count_pos = static_cast<u8>(w.buf.size());
    w.w_u8(0); // placeholder

    if (proxy_rel)
    {
        for (auto it = proxy_rel->communities.begin();
             it != proxy_rel->communities.end() && comm_count < 255; ++it)
        {
            if (it->second.Goodwill() != 0)
            {
                w.w_u8(static_cast<u8>(it->first));
                w.w_s32(it->second.Goodwill());
                ++comm_count;
            }
        }
    }
    w.buf[count_pos] = comm_count;

    // Append reputation and rank. The CObject may not exist yet if called
    // immediately after switch_online (deferred spawn). Fall back to SE entity.
    s32 rep  = 0;
    s32 rank = 0;
    CObject* proxy_obj = Level().Objects.net_Find(proxy_id);
    CInventoryOwner* iown = smart_cast<CInventoryOwner*>(proxy_obj);
    if (iown)
    {
        rep  = iown->Reputation();
        rank = iown->Rank();
    }
    else if (const CALifeSimulator* alife = ai().get_alife())
    {
        CSE_Abstract* se = alife->objects().object(proxy_id, false);
        if (auto* trader = smart_cast<CSE_ALifeTraderAbstract*>(se))
        {
            rep  = trader->m_reputation;
            rank = trader->m_rank;
        }
    }
    w.w_s32(rep);
    w.w_s32(rank);

    mgr->send_rpc_to(peer_netid, XrrMsgType::RELATION_SYNC, w.buf);
}

// ── Peer-side: apply community goodwill + rep/rank to local actor ────────────

void xrr_handle_relation_sync(XrrReader& rd)
{
    u8 comm_count = rd.r_u8();

    CActor* actor = Actor();
    u16 actor_id = actor ? actor->ID() : u16(-1);

    for (u8 i = 0; i < comm_count; ++i)
    {
        u8  cidx = rd.r_u8();
        s32 gw   = rd.r_s32();
        if (actor)
        {
            RELATION_REGISTRY().SetCommunityGoodwill(
                static_cast<CHARACTER_COMMUNITY_INDEX>(cidx), actor_id, gw);
        }
    }

    s32 rep  = rd.r_s32();
    s32 rank = rd.r_s32();

    if (actor)
    {
        CInventoryOwner* iown = smart_cast<CInventoryOwner*>(actor);
        if (iown)
        {
            if (rep != 0) iown->SetReputation(rep);
            if (rank != 0) iown->SetRank(rank);
        }
    }
}
