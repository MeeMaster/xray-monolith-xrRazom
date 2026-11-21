#include "stdafx.h"
#include "pch_script.h"
#include "xrr_send_to_peer.h"
#include "xrr_container_sync.h"
#include "xrr_mirror_map.h"
#include "xrr_entity_release.h"
#include "xrr_item_facts_peer.h"
#include "../net/xrr_net_rpc.h"
#include "../core/xrr_id_space.h"
#include "Level.h"
#include "GameObject.h"
#include "Actor.h"
#include "ai_space.h"
#include "alife_simulator.h"
#include "ai_object_location.h"
#include "xrServer_Objects_ALife_Items.h"

static xr_map<u16, u32> s_suppressed_items;  // item_id → timestamp
static constexpr u32 SEND_TO_SUPPRESS_TTL_MS = 2000;

bool xrr_is_send_to_peer_transfer(u16 item_id)
{
    auto it = s_suppressed_items.find(item_id);
    if (it == s_suppressed_items.end()) return false;
    if (Device.dwTimeGlobal - it->second < SEND_TO_SUPPRESS_TTL_MS)
        return true;
    s_suppressed_items.erase(it);
    return false;
}

void xrr_mark_send_to_peer_transfer(u16 item_id)
{
    s_suppressed_items[item_id] = Device.dwTimeGlobal;
}

bool xrr_spawn_gift_into_actor(const XrrItemSnapshot& snap, u16* out_id)
{
    if (snap.section.empty()) return false;
    if (!g_pGameLevel) return false;

    CObject* actor_obj = Level().CurrentEntity();
    if (!actor_obj) return false;
    if (!smart_cast<CActor*>(actor_obj)) return false;  // not in-game actor (spectator etc.)

    CGameObject* go = smart_cast<CGameObject*>(actor_obj);
    if (!go) return false;

    CALifeSimulator* alife = const_cast<CALifeSimulator*>(ai().get_alife());
    if (!alife) return false;

    const Fvector& pos  = actor_obj->Position();
    const u32      lvid = go->ai_location().level_vertex_id();
    const u16      gvid = go->ai_location().game_vertex_id();
    const u16      parent_id = static_cast<u16>(actor_obj->ID());

    // A same-section copy here is the gifted item, under any holder: the ITEM_MOVE
    // ahead of GIVE parks while the copy's own spawn is still queued, and a claim
    // would release the copy under that spawn.
    if (snap.item_id != u16(-1))
        if (CSE_Abstract* held = xrr_server_entity(snap.item_id))
            if (xr_strcmp(held->s_name.c_str(), snap.section.c_str()) == 0)
            {
                const u16 was = held->ID_Parent;
                xrr_apply_host_move(snap.item_id, XRR_ITEM_DEST_SELF, XrrItemPlacement{});
                xrr_defer_item_props(snap.item_id, snap);
                Msg("[xrRazom][send-to] gift %s(%u): linked to the copy here (parent %u) — "
                    "move into our actor stated, refresh only", snap.section.c_str(), snap.item_id,
                    u32(was));
                if (out_id) *out_id = snap.item_id;
                return true;
            }

    // A host id: the host already moved the item into our avatar there, so a gift
    // whose id is still being freed waits instead of being lost. No id: a section
    // spawn the peer owns, at a fresh id.
    if (snap.item_id != u16(-1))
        switch (xrr_claim_host_id(snap.item_id, snap.section.c_str(), "gift", /*spawns_online=*/true))
        {
        case XrrIdClaim::Claimed: break;
        case XrrIdClaim::Wait:
            xrr_park_parented_spawn(snap.item_id, snap, XRR_PARENT_OWN_ACTOR);
            xrr_mark_send_to_peer_transfer(snap.item_id);
            Msg("[xrRazom][send-to] gift %s(%u): id still being freed — parked",
                snap.section.c_str(), snap.item_id);
            if (out_id) *out_id = snap.item_id;
            return true;
        case XrrIdClaim::Refused:
            Msg("![xrRazom][send-to] gift %s(%u): the id is held here — not spawned",
                snap.section.c_str(), snap.item_id);
            return false;
        }

    // Baked into the spawn packet: OnItemTake sends ITEM_INTENT ADD before the
    // deferred apply_to runs, so a plain spawn would report section defaults.
    CSE_Abstract* se = xrr_spawn_item_with_snapshot(alife, snap, pos, lvid, gvid,
                                                    parent_id, snap.item_id);

    if (!se)
    {
        Msg("![xrRazom][send-to] spawn FAILED sec=%s parent=%u",
            snap.section.c_str(), parent_id);
        return false;
    }

    xrr_mark_send_to_peer_transfer(static_cast<u16>(se->ID));
    if (out_id) *out_id = static_cast<u16>(se->ID);

    // Never for section defaults: the empty snapshot would overwrite them with zeros.
    if (!snap.section_defaults)
        xrr_defer_item_props(se->ID, snap);
    return true;
}

int xrr_spawn_section_into_actor(const char* section)
{
    if (!section || !*section)
        return -1;
    XrrItemSnapshot snap;
    snap.section = section;
    snap.section_defaults = true;
    u16 id = u16(-1);
    if (!xrr_spawn_gift_into_actor(snap, &id))
        return -1;
    return int(id);
}
