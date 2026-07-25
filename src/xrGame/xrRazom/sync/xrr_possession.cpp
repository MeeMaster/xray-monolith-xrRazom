#include "stdafx.h"
#include "pch_script.h"
#include "xrr_possession.h"
#include "xrr_item_snapshot.h"
#include "xrr_container_sync.h"          // xrr_spawn_item_with_snapshot, xrr_defer_item_props
#include "../core/xrr_engine_bridge.h"   // xrr_is_player_dummy, spike declarations
#include "../core/xrr_id_space.h"        // lease owner/consume, possession mint
#include "../net/xrr_net_manager.h"
#include "Level.h"
#include "../../xrEngine/xr_object_list.h"
#include "GameObject.h"
#include "Inventory_item.h"
#include "InventoryOwner.h"
#include "Inventory.h"
#include "game_cl_base.h"                // Game().SendPickUpEvent
#include "xrMessages.h"                  // GE_TRADE_SELL/BUY, GE_OWNERSHIP_REJECT, GE_CHANGE_POS
#include "ai_space.h"
#include "alife_simulator.h"
#include "alife_object_registry.h"
#include "xrServer.h"
#include "xrServer_Objects_ALife.h"
#include "xrServer_Objects_ALife_Items.h"

// ── State refresh (§4.5) ─────────────────────────────────────────────────────
// The entity already exists, so BOTH representations need the values: the CSE
// (what a host save serializes, what a later net_Spawn reads) and the live
// object. Mirrors the bake lambda in xrr_spawn_item_with_snapshot on the CSE
// side; XrrItemSnapshot::apply_to covers the live side.

static void apply_refresh(CSE_Abstract* se, CInventoryItem* itm,
                          const XrrItemSnapshot& snap)
{
    if (CSE_ALifeInventoryItem* ii = se->cast_inventory_item())
    {
        ii->m_fCondition = snap.condition;
        ii->m_upgrades.clear();
        ii->m_upgrades.reserve(snap.upgrades.size());
        for (const xr_string& u : snap.upgrades)
            ii->m_upgrades.push_back(shared_str(u.c_str()));
    }
    if (CSE_ALifeItemAmmo* ammo = se->cast_item_ammo())
        ammo->a_elapsed = static_cast<u16>(snap.ammo_count);
    else if (CSE_ALifeItemWeapon* wpn = se->cast_item_weapon())
    {
        wpn->a_elapsed = static_cast<u16>(snap.ammo_elapsed);
        wpn->ammo_type = snap.ammo_type;
        wpn->m_addon_flags.assign(snap.addon_state);
    }
    snap.apply_se_data_to_cse(se->ID);
    if (itm)
        snap.apply_to(itm);
}

// ── The transfer helper (§1.2) ───────────────────────────────────────────────

bool xrr_transfer_item(u16 item_id, u16 new_parent, const Fvector* world_pos,
                       const XrrItemSnapshot* refresh)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host() || !mgr->is_session_active()) return false;
    if (!g_pGameLevel) return false;

    CObject* obj = Level().Objects.net_Find(item_id);
    CInventoryItem* itm = obj ? smart_cast<CInventoryItem*>(obj) : nullptr;
    if (!itm || obj->getDestroy())
    {
        Msg("![xrRazom][possess] transfer: item %u not a live inventory item", item_id);
        return false;
    }

    const CALifeSimulator* alife = ai().get_alife();
    CSE_Abstract* se_abs = alife ? alife->objects().object(item_id, true) : nullptr;
    CSE_ALifeObject* se = se_abs ? smart_cast<CSE_ALifeObject*>(se_abs) : nullptr;
    if (!se)
    {
        Msg("![xrRazom][possess] transfer: item %u has no server entity", item_id);
        return false;
    }

    CObject* cur_parent = obj->H_Parent();
    const u16 cur_parent_id = cur_parent ? static_cast<u16>(cur_parent->ID()) : u16(-1);

    if (cur_parent_id == new_parent)
    {
        Msg("![xrRazom][possess] transfer: item %u already parented to %u — no-op", item_id, new_parent);
        return false;
    }

    // §4.5: refresh lands BEFORE the move becomes visible to anyone else.
    if (refresh)
        apply_refresh(se_abs, itm, *refresh);

    // flCanSave discipline (§1.2/§4.6). Expected pre-state mirrors the last
    // transfer's post-state — a mismatch means some path toggled (or should
    // have toggled) the flag outside this helper.
    const bool from_avatar = cur_parent_id != u16(-1) && xrr_is_player_dummy(cur_parent_id);
    const bool to_avatar   = new_parent    != u16(-1) && xrr_is_player_dummy(new_parent);
    const bool expected_pre = !from_avatar;   // held by avatar → FALSE, else TRUE
    const bool actual_pre   = !!se->m_flags.test(CSE_ALifeObject::flCanSave);
    if (actual_pre != expected_pre)
        Msg("![xrRazom][possess] transfer %s(%u): flCanSave pre-state %d, expected %d — missed toggle upstream",
            se->s_name.c_str(), item_id, actual_pre ? 1 : 0, expected_pre ? 1 : 0);

    if (new_parent == u16(-1))
    {
        // → world at world_pos (vanilla drop_item_and_teleport pair).
        if (!world_pos)
        {
            Msg("![xrRazom][possess] transfer %u: world destination needs a position", item_id);
            return false;
        }
        if (!cur_parent)
        {
            Msg("![xrRazom][possess] transfer %u: already a world item — no-op", item_id);
            return false;
        }
        NET_Packet P;
        CGameObject::u_EventGen(P, GE_OWNERSHIP_REJECT, cur_parent_id);
        P.w_u16(item_id);
        CGameObject::u_EventSend(P);

        NET_Packet PP;
        CGameObject::u_EventGen(PP, GE_CHANGE_POS, item_id);
        PP.w_vec3(*world_pos);
        CGameObject::u_EventSend(PP);
    }
    else
    {
        CObject* dst = Level().Objects.net_Find(new_parent);
        if (!dst || dst->getDestroy())
        {
            Msg("![xrRazom][possess] transfer %u: destination %u not live", item_id, new_parent);
            return false;
        }
        if (cur_parent)
        {
            // owner/box → owner (vanilla transfer_item pair).
            NET_Packet P;
            CGameObject::u_EventGen(P, GE_TRADE_SELL, cur_parent_id);
            P.w_u16(item_id);
            CGameObject::u_EventSend(P);

            CGameObject::u_EventGen(P, GE_TRADE_BUY, new_parent);
            P.w_u16(item_id);
            CGameObject::u_EventSend(P);
        }
        else
        {
            // ground → owner (vanilla pickup event).
            Game().SendPickUpEvent(new_parent, item_id);
        }
    }

    se->m_flags.set(CSE_ALifeObject::flCanSave, to_avatar ? FALSE : TRUE);

    Msg("[xrRazom][possess] transfer %s(%u): parent %u -> %u%s flCanSave=%d",
        se->s_name.c_str(), item_id, cur_parent_id, new_parent,
        refresh ? " (refreshed)" : "", to_avatar ? 0 : 1);
    return true;
}

// ── Lease-id promotion (§1.4) ────────────────────────────────────────────────

CSE_Abstract* xrr_promote_leased_id(u16 id, const XrrItemSnapshot& snap,
                                    const Fvector& pos, u32 lvid, u16 gvid)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host() || !mgr->is_session_active()) return nullptr;
    if (!g_pGameLevel || !Level().Server) return nullptr;

    CALifeSimulator* alife = const_cast<CALifeSimulator*>(ai().get_alife());
    if (!alife) return nullptr;

    const u64 owner = xrr::idspace::host_lease_owner_of(id);
    if (!owner)
    {
        // Desync: the peer named an id we never leased (or a stale record).
        // Fresh possession mint keeps the item real; the id divergence lands
        // in the peer's probe+fallback exactly like today — telemetry only.
        Msg("![xrRazom][possess] promote: id %u in no lease record — fresh mint instead", id);
        return xrr_spawn_item_with_snapshot(alife, snap, pos, lvid, gvid, u16(-1));
    }

    // FreeID + immediate requested-path re-reserve: both run synchronously
    // inside this call on the host main tick — nothing can interleave.
    Level().Server->FreeID(id, 0);
    xrr::idspace::host_lease_consume(owner, id);

    CSE_Abstract* se = xrr_spawn_item_with_snapshot(alife, snap, pos, lvid, gvid, u16(-1), id);
    if (!se)
    {
        Msg("![xrRazom][possess] promote: spawn(%s) at id %u FAILED — id leaked from lease of %llu",
            snap.section.c_str(), id, owner);
        return nullptr;
    }
    Msg("[xrRazom][possess] promoted leased id %u (%s) of peer %llu into a world entity",
        id, snap.section.c_str(), owner);
    return se;
}

// ── Stage 0 spikes (TEMPORARY — console: xrr_spike_take / xrr_spike_drop) ────
// Prove the two transfer directions on a live CXrrPeerAvatar before Stage 1
// commits to the model (plan §Stage 0, §7 risk 1). Removed once Stage 2's
// real flows exist.

static u16 s_spiked_item = u16(-1);

// First connected peer's avatar (host-side id), or 0xffff. Source of truth
// is the player-dummy registry — PeerDb's proxy_host_id field is never
// written non-zero anywhere (dead field, found by this spike).
static u16 spike_find_avatar(XrrNetManager* mgr)
{
    XrrPlayerManager* pm = mgr->get_player_manager();
    if (!pm) return u16(-1);
    for (const auto& p : pm->peers())
    {
        const u32 hid = mgr->player_dummy_host_id(p.netid);
        if (hid != 0)
            return static_cast<u16>(hid);
    }
    return u16(-1);
}

void xrr_spike_possess_take()
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host() || !mgr->is_session_active())
    {
        Msg("![xrRazom][possess] spike_take: host session only");
        return;
    }
    const u16 avatar_id = spike_find_avatar(mgr);
    CObject* av = (avatar_id != u16(-1)) ? Level().Objects.net_Find(avatar_id) : nullptr;
    if (!av)
    {
        Msg("![xrRazom][possess] spike_take: no online peer avatar");
        return;
    }

    // Nearest free online ground item within 10 m of the avatar.
    const CALifeSimulator* alife = ai().get_alife();
    if (!alife) return;
    const Fvector av_pos = av->Position();
    CSE_ALifeDynamicObject* best = nullptr;
    float best_d2 = 10.f * 10.f;
    for (const auto& kv : alife->objects().objects())
    {
        CSE_ALifeDynamicObject* o = kv.second;
        if (!o || !o->m_bOnline) continue;
        if (o->ID_Parent != u16(-1)) continue;
        if (!smart_cast<CSE_ALifeItem*>(o)) continue;
        CObject* live = Level().Objects.net_Find(o->ID);
        if (!live || live->getDestroy()) continue;
        const float d2 = av_pos.distance_to_sqr(live->Position());
        if (d2 < best_d2) { best_d2 = d2; best = o; }
    }
    if (!best)
    {
        Msg("![xrRazom][possess] spike_take: no free online item within 10m of avatar %u", avatar_id);
        return;
    }

    Msg("[xrRazom][possess] spike_take: %s(%u) -> avatar %u", best->s_name.c_str(), best->ID, avatar_id);
    if (xrr_transfer_item(best->ID, avatar_id, nullptr, nullptr))
        s_spiked_item = best->ID;
}

void xrr_spike_possess_drop()
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host() || !mgr->is_session_active())
    {
        Msg("![xrRazom][possess] spike_drop: host session only");
        return;
    }
    const u16 avatar_id = spike_find_avatar(mgr);
    CObject* av = (avatar_id != u16(-1)) ? Level().Objects.net_Find(avatar_id) : nullptr;
    if (!av)
    {
        Msg("![xrRazom][possess] spike_drop: no online peer avatar");
        return;
    }

    // Prefer the item spike_take moved; otherwise any ruck item of the avatar.
    u16 item_id = u16(-1);
    if (s_spiked_item != u16(-1))
    {
        CObject* o = Level().Objects.net_Find(s_spiked_item);
        if (o && o->H_Parent() == av)
            item_id = s_spiked_item;
    }
    if (item_id == u16(-1))
    {
        if (CInventoryOwner* io = smart_cast<CInventoryOwner*>(av))
            for (CInventoryItem* it : io->inventory().m_ruck)
                if (it) { item_id = static_cast<u16>(it->object().ID()); break; }
    }
    if (item_id == u16(-1))
    {
        Msg("![xrRazom][possess] spike_drop: avatar %u holds nothing droppable", avatar_id);
        return;
    }

    Fvector pos = av->Position();
    pos.mad(av->Direction(), 1.0f);
    pos.y += 0.3f;

    Msg("[xrRazom][possess] spike_drop: %u <- avatar %u", item_id, avatar_id);
    if (xrr_transfer_item(item_id, u16(-1), &pos, nullptr))
        s_spiked_item = u16(-1);
}
