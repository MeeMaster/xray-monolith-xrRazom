#include "stdafx.h"
#include "pch_script.h"
#include "xrr_send_to_peer.h"
#include "xrr_container_sync.h"
#include "xrr_mirror_map.h"      // xrr_adopt_host_id
#include "xrr_entity_release.h"  // xrr_server_entity (presence check)
#include "Level.h"
#include "GameObject.h"
#include "Actor.h"
#include "ai_space.h"
#include "alife_simulator.h"
#include "ai_object_location.h"
#include "xrServer_Objects_ALife_Items.h"  // CSE_Abstract full type (presence check)

// ── In-flight transfer suppression ──────────────────────────────────────────
// Mirrors xrr_is_trade_transfer in xrr_trade_sync.cpp.  The actor's
// OnItemDrop bridge fires during local destruction of the gifted item; the
// world-spawn channel (PLAYER_ITEM_DROP) must be skipped because the item
// isn't dropping to the ground.  ITEM_INTENT REMOVE still fires from the
// alife-release bridge so host's PeerDb stays consistent.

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

// ── Spawn helper ────────────────────────────────────────────────────────────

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

    // The gift's ITEM_MOVE (dest-self) rides ahead of this message on the same
    // reliable lane and re-parents our existing copy into the actor — identity
    // preserved end-to-end. When it has, this message is only the refresh +
    // notification; a second claimant spawn would find the id taken by our own
    // entity and mint an identity-less duplicate.
    if (snap.item_id != u16(-1))
        if (CSE_Abstract* held = xrr_server_entity(snap.item_id))
            if (held->ID_Parent == parent_id
                && xr_strcmp(held->s_name.c_str(), snap.section.c_str()) == 0)
            {
                xrr_defer_item_props(snap.item_id, snap);
                Msg("[xrRazom][send-to] gift %s(%u): already re-parented into our actor by "
                    "ITEM_MOVE — refresh only", snap.section.c_str(), snap.item_id);
                if (out_id) *out_id = snap.item_id;
                return true;
            }

    // Bake the snapshot into the spawn packet (condition/ammo/addon_state/GL/
    // upgrades) so the item materialises fully-formed. A plain spawn would come
    // online at the section default, and the actor's OnItemTake fires from_item →
    // ITEM_INTENT ADD *before* the deferred apply_to runs — recording the default
    // into the host's PeerDb. The live weapon still gets corrected by apply_to,
    // but the peer's next rejoin restores the (default) PeerDb entry, so a gifted
    // modified weapon reverts to its section default (attachments + upgrades lost).
    // Same race the container/corpse loot path already bakes around.
    //
    // Adopt the shared id the snapshot carries. The host moves ONE entity from
    // the giver's avatar into ours, and every later ITEM_INTENT we send about
    // this item keys on our local object id — so unless the two agree, the
    // host's copy is a phantom nothing can address. A failed probe is loud
    // (xrr_adopt_host_id logs the occupant) and falls back to an identity-less
    // local item, with the host-side copy untracked until the avatar is torn
    // down at the next transition.
    const u16 adopt = xrr_adopt_host_id(snap.item_id, snap.section.c_str());
    CSE_Abstract* se = xrr_spawn_item_with_snapshot(alife, snap, pos, lvid, gvid,
                                                    parent_id, adopt);

    if (!se)
    {
        Msg("![xrRazom][send-to] spawn FAILED sec=%s parent=%u",
            snap.section.c_str(), parent_id);
        return false;
    }
    if (snap.item_id != u16(-1) && se->ID != snap.item_id)
        Msg("![xrRazom][send-to] gift %s: host id %u could not be adopted (local %u) — "
            "identity not shared for this gift", snap.section.c_str(), snap.item_id, se->ID);

    // Mark the freshly-spawned id so the actor's OnItemTake treats it as an
    // in-flight gift (xrr_on_actor_item_take) — skip the world-item PICKUP channel
    // (there is no ground item to destroy; an unmapped host_id=0 would trip the
    // host's position/section search-and-destroy) and emit only the ITEM_INTENT
    // ADD, which now carries the baked-correct state.
    xrr_mark_send_to_peer_transfer(static_cast<u16>(se->ID));
    if (out_id) *out_id = static_cast<u16>(se->ID);

    // Defer apply: server entity exists now, but the CInventoryItem online object
    // materialises a few ticks later. xrr_tick_pending_item_props polls and calls
    // snap.apply_to when net_Find resolves (post-online safety net on top of the
    // bake). xrr_defer_item_props also applies snap's per-item se_object blob
    // (parts/PDA-info/…) to the CSE immediately, before the item's Lua binder runs.
    // A section-defaults spawn has nothing to apply — deferring it would write
    // the snapshot's zeros over the defaults the spawn just kept.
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
