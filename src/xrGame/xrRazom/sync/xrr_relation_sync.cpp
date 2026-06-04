#include "stdafx.h"
#include "pch_script.h"
#include "xrr_relation_sync.h"
#include "../net/xrr_net_manager.h"
#include "../net/xrr_net_rpc.h"
#include "../core/xrr_buf.h"
#include "../player/xrr_player_manager.h"
#include "../player/xrr_peer_db.h"
#include "../player/xrr_peer_data.h"
#include "Level.h"
#include "Actor.h"
#include "InventoryOwner.h"
#include "relation_registry.h"
#include "alife_registry_wrappers.h"
#include "relation_registry_defs.h"
#include "character_community.h"
#include "ai_space.h"
#include "alife_simulator.h"
#include "alife_object_registry.h"
#include "alife_graph_registry.h"
#include "alife_graph_registry_inline.h"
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

    mgr->send_rpc_to(peer_netid, XrrMsgType::RELATION_SYNC, w.buf);
}

// ── Peer-side: apply community goodwill to local actor ───────────────────────
// Goodwill only — rank/rep are owned by PEER_PROGRESS (peer-authored), so this
// can no longer clobber the dozen local rank/rep sources the host never sees.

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
}

// ── Host-authoritative goodwill accumulation ─────────────────────────────────

static void apply_goodwill_blob_to_one_proxy(u16 proxy_id, pcstr gw_blob)
{
    // Format mirrors xrr_quest_reward.broadcast: "community:delta,community:delta".
    const char* p = gw_blob;
    while (p && *p)
    {
        const char* comma = strchr(p, ',');
        const char* end   = comma ? comma : (p + xr_strlen(p));

        const char* colon = p;
        while (colon < end && *colon != ':') ++colon;
        if (colon < end)
        {
            string128 comm;
            const size_t name_len = static_cast<size_t>(colon - p);
            if (name_len > 0 && name_len < sizeof(comm))
            {
                memcpy(comm, p, name_len);
                comm[name_len] = 0;

                const s32 delta = atoi(colon + 1);
                if (delta != 0)
                {
                    CHARACTER_COMMUNITY c;
                    c.set(comm);
                    RELATION_REGISTRY().ChangeCommunityGoodwill(c.index(), proxy_id, delta);
                }
            }
        }

        if (!comma) break;
        p = comma + 1;
    }

    xrr_send_relation_sync(proxy_id);
}

void xrr_proxy_apply_quest_goodwill(pcstr gw_blob)
{
    if (!gw_blob || !gw_blob[0]) return;
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host()) return;

    for (u32 proxy_id : mgr->player_dummy_host_ids())
        apply_goodwill_blob_to_one_proxy(static_cast<u16>(proxy_id), gw_blob);
}

// ── Peer-side: keep the alife server-entity actor rank/rep current ───────────
// The PDA ranking leaderboard (pda.script: sim:actor():rank()) and other SE-based
// displays read the server-entity rank/rep, which on a normal player is refreshed
// from the client actor on SAVE. The co-op peer never saves its own game, so its
// SE rank stays frozen at the spawn value while the client climbs — the PDA shows
// a stale rank. Mirror the client values onto the SE so the displays match.
void xrr_sync_actor_se_progress(s32 rank, s32 rep)
{
    const CALifeSimulator* alife = ai().get_alife();
    if (!alife) return;

    // Mirror the client rank/rep onto the canonical actor SE (sim:actor() ==
    // graph().actor()). The peer never saves its own game, so without this its SE
    // rank/rep — read by any se_obj:rank()/reputation() consumer (relations, an
    // un-overridden PDA path) — would stay frozen at the spawn value.
    if (CSE_ALifeCreatureActor* se_actor = alife->graph().actor())
    {
        se_actor->m_rank       = rank;
        se_actor->m_reputation = rep;
    }
}

// ── PEER_PROGRESS: peer-authored rank/rep, host-persisted ────────────────────

void xrr_handle_peer_progress(XrrReader& rd, HSteamNetConnection sender)
{
    const s32 rank = rd.r_s32();
    const s32 rep  = rd.r_s32();

    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr) return;

    if (mgr->is_host())
    {
        // Report from a peer (always absolute): persist into PeerDb (the save sidecar
        // / rejoin seed) and mirror onto the proxy so AI strength + the pre-save
        // snapshot match. PeerDb is written ONLY here — single writer, no race with
        // the host→peer delta forward (which the peer echoes back through this path).
        const u64 netid = mgr->get_player_manager()->netid_by_conn(sender);
        if (netid == 0) return;

        const xr_string nick = mgr->get_player_manager()->peer_nickname(netid);
        if (PeerPlayerData* pd = mgr->peer_db().find(nick.c_str()))
        {
            pd->rank       = rank;
            pd->reputation = rep;
        }

        const u32 proxy_id = mgr->player_dummy_host_id(netid);
        if (proxy_id != 0)
        {
            CObject* obj = Level().Objects.net_Find(static_cast<u16>(proxy_id));
            if (CInventoryOwner* iown = smart_cast<CInventoryOwner*>(obj))
            {
                iown->SetRank(rank);
                iown->SetReputation(rep);
            }
            // Also mirror onto the proxy's SERVER ENTITY — the PDA ranking leaderboard
            // reads se:rank()/reputation() (on_ranking_request), not the client. Spawn
            // seeds it once from pd->rank; without this it freezes at that value while
            // the peer climbs, so the peer sees their own row at a stale rank.
            if (const CALifeSimulator* alife = ai().get_alife())
            {
                CSE_Abstract* se = alife->objects().object(static_cast<u16>(proxy_id), false);
                if (auto* trader = smart_cast<CSE_ALifeTraderAbstract*>(se))
                {
                    trader->m_rank       = rank;
                    trader->m_reputation = rep;
                }
            }
        }
        return;
    }

    // Peer side: spawn restore — write the persisted rank/rep onto the recreated
    // actor and seed the report baseline (arms reporting; the actor-identity guard
    // in poll_peer_progress keeps it disarmed until this lands).
    CInventoryOwner* iown = smart_cast<CInventoryOwner*>(Actor());
    if (!iown) return;

    iown->SetRank(rank);
    iown->SetReputation(rep);
    xrr_sync_actor_se_progress(rank, rep);  // keep PDA leaderboard current
    mgr->seed_peer_progress_baseline(rank, rep);
}
