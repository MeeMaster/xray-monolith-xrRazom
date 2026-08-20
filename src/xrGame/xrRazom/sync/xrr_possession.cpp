#include "stdafx.h"
#include "pch_script.h"
#include "xrr_possession.h"
#include "xrr_item_snapshot.h"
#include "xrr_item_se_data.h"            // InvFieldMask codec: SE blob field
#include "xrr_container_sync.h"          // xrr_spawn_item_with_snapshot, xrr_defer_item_props
#include "../core/xrr_buf.h"             // InvFieldMask codec: XrrReader / XrrWriter
#include "xrr_entity_release.h"          // xrr_release_entity (online-safe GE_DESTROY)
#include "xrr_pda_sync.h"                // verb: XrrPdaSync::stash_local_id (destination resolve)
#include "xrr_world_items.h"             // xrr_suppress_world_item, verb exemption + fixup hooks
#include "../core/xrr_engine_bridge.h"   // xrr_is_player_dummy, spike declarations
#include "../core/xrr_id_space.h"        // lease owner/consume, possession mint
#include "../mirror/xrr_mirror_registry.h"  // forget_weapon_item / is_torch_item (verb duty 4)
#include "../net/xrr_net_manager.h"
#include "../net/xrr_net_rpc.h"          // InvFieldMask, XrrInvRemoveReason
#include "../player/xrr_peer_data.h"
#include "../player/xrr_peer_db.h"
#include "../player/xrr_player_manager.h"
#include "ai_object_location.h"
#include "Level.h"
#include "../../xrEngine/xr_object_list.h"
#include "GameObject.h"
#include "entity_alive.h"                // g_Alive() gate on the settlement seam
#include "Inventory_item.h"
#include "Missile.h"                     // thrown-missile carve-out in the flCanSave expectation
#include "eatable_item.h"                // party consume: uses, not instances
#include <algorithm>                     // party consume: smallest-instance-first
#include "InventoryOwner.h"              // verb: destination CanTakeItem pre-check
#include "Inventory.h"                   // verb: CInventory::CanTakeItem
#include "game_cl_base.h"                // Game().SendPickUpEvent
#include "xrMessages.h"                  // GE_TRADE_SELL/BUY, GE_OWNERSHIP_REJECT, GE_CHANGE_POS
#include "ai_space.h"
#include "alife_simulator.h"
#include "alife_object_registry.h"
#include "xrServer.h"
#include "xrServer_Objects_ALife.h"
#include "xrServer_Objects_ALife_Items.h"
#include <cmath>                         // spike: sin/cos/sqrt
#include <cstdlib>                       // spike: atoi

// ── State refresh (§4.5) ─────────────────────────────────────────────────────
// The entity already exists, so BOTH representations need the values: the CSE
// (what a host save serializes, what a later net_Spawn reads) and the live
// object. Mirrors the bake lambda in xrr_spawn_item_with_snapshot on the CSE
// side; XrrItemSnapshot::apply_to covers the live side.

void xrr_apply_item_refresh(CSE_Abstract* se, CInventoryItem* itm,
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
                       const XrrItemSnapshot* refresh,
                       u32 world_lvid, u16 world_gvid,
                       u32 fact_exclude_conn)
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

    // xrr_server_entity: also resolves the engine's non-alife NPC bolt (server
    // entity, no registry entry) so a corpse-bolt take is an ordinary transfer.
    CSE_Abstract* se_abs = xrr_server_entity(item_id);
    CSE_ALifeObject* se = se_abs ? smart_cast<CSE_ALifeObject*>(se_abs) : nullptr;
    if (!se)
    {
        Msg("![xrRazom][possess] transfer: item %u has no server entity", item_id);
        return false;
    }

    // Parentage comes from the SERVER entity, never from the client object.
    // Process_event_ownership / _reject rewrite ID_Parent synchronously
    // (xrServer_process_event_ownership.cpp:88, xrServer_process_event_reject
    // .cpp:76), but the CObject's H_Parent() only catches up when the broadcast
    // event is drained from the game-event queue — a frame later. Two possession
    // messages from one peer arrive in the same dispatch drain, so H_Parent()
    // here would describe the world as it was before the previous one.
    const u16 cur_parent_id = se_abs->ID_Parent;

    if (cur_parent_id == new_parent)
    {
        Msg("![xrRazom][possess] transfer: item %u already parented to %u — no-op", item_id, new_parent);
        return false;
    }

    // §4.5: refresh lands BEFORE the move becomes visible to anyone else.
    if (refresh)
        xrr_apply_item_refresh(se_abs, itm, *refresh);

    // flCanSave discipline (§1.2/§4.6). Expected pre-state mirrors the last
    // transfer's post-state — a mismatch means some path toggled (or should
    // have toggled) the flag outside this helper. A thrown missile is exempt:
    // vanilla mints the flying fake non-savable (CMissile::spawn_fake_missile)
    // and the host twin of a peer throw matches it, so FALSE is legitimate. An
    // armed destroy timer is the engine's own "thrown" state; a bolt that only
    // sat in an inventory never has one.
    const bool from_avatar = cur_parent_id != u16(-1) && xrr_is_player_dummy(cur_parent_id);
    const bool to_avatar   = new_parent    != u16(-1) && xrr_is_player_dummy(new_parent);
    CMissile*  missile     = smart_cast<CMissile*>(obj);
    const bool thrown       = cur_parent_id == u16(-1) && missile
                              && missile->destroy_time() != 0xffffffff;
    const bool expected_pre = !from_avatar;   // held by avatar → FALSE, else TRUE
    const bool actual_pre   = !!se->m_flags.test(CSE_ALifeObject::flCanSave);
    if (actual_pre != expected_pre && !thrown)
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
        if (cur_parent_id == u16(-1))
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

        // Place the SERVER entity too. Both events above are processed
        // synchronously (CLevel::Send → Server->OnMessage, Level_network.cpp:307),
        // so by now the engine's detach has copied the PARENT's placement onto the
        // item (CSE_ALifeDynamicObject::detach, alife_trader_abstract.cpp:138) and
        // GE_CHANGE_POS has moved only the live physics shell
        // (inventory_item.cpp:281). Nothing will ever reconcile the two in this
        // game type: CInventoryItem::net_Export returns immediately under
        // IsGameTypeSingle (inventory_item.cpp:648) and
        // CSE_ALifeInventoryItem::UPDATE_Read bails on the resulting zero item
        // count (xrServer_Objects_ALife_Items.cpp:200) — the o_Position write at
        // :232 is unreachable. The world channel broadcasts exactly these fields
        // (position + lvid/gvid ride every ITEM_SPAWN / ITEM_MOVE and every join
        // bulk entry), and a host save serializes them, so they are ours to set.
        if (CSE_ALifeDynamicObject* dyn = smart_cast<CSE_ALifeDynamicObject*>(se_abs))
        {
            dyn->o_Position = *world_pos;
            if (world_lvid != u32(-1)) dyn->m_tNodeID  = world_lvid;
            if (world_gvid != u16(-1)) dyn->m_tGraphID = world_gvid;
        }
    }
    else
    {
        CObject* dst = Level().Objects.net_Find(new_parent);
        if (!dst || dst->getDestroy())
        {
            Msg("![xrRazom][possess] transfer %u: destination %u not live", item_id, new_parent);
            return false;
        }
        if (cur_parent_id != u16(-1))
        {
            // owner/box → owner (vanilla transfer_item pair).
            //
            // The item is momentarily free-standing between the two events, and
            // Process_event_ownership fires xrr_on_world_item_taken BEFORE it
            // writes the new parent (xrServer_process_event_ownership.cpp:86).
            // Who that seam tells is the caller's decision:
            //   fact_exclude_conn != 0  → the seam broadcasts ITEM_MOVE to all
            //     except that peer (container / trade intents — the sender
            //     predicted locally; everyone else learns from the fact,
            //     exactly the ground-pickup model). Dies with the prediction,
            //     op by op, in stage-6 commit 4b.
            //   fact_exclude_conn == 0  → the seam speaks to EVERYONE.
            //     broadcast_item_move does the per-recipient dest-self rewrite
            //     itself (4a), so a move into a peer avatar confirms to that
            //     peer as XRR_ITEM_DEST_SELF — this is how the gift states its
            //     fact since send_gift_item_move was folded in.
            // Only this branch: a transfer OUT to the world genuinely wants
            // its SPAWN broadcast, and a ground pickup genuinely wants its
            // ITEM_MOVE to reach the peers that were not the picker.
            if (fact_exclude_conn)
                xrr_suppress_world_item(item_id, fact_exclude_conn);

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

    // The host authored this move, so the host records BOTH ends of it. Leaving
    // PeerDb to learn from the peer's own ITEM_INTENT ADD / REMOVE leaves the
    // ledger describing a possession the host itself already changed, and the
    // two ends fail differently: a missing entry makes the peer's next word
    // about the item name an unknown pid (the disagreement the drift-recovery
    // resend answers), while a stale entry survives a peer that never gets to
    // send its REMOVE — a disconnect inside this window — and the next rejoin
    // restores an item that now lives in a box.
    //
    // The peer still reports both, and both stay idempotent: on_item_add
    // overwrites by pid, on_item_remove on an absent pid is a no-op. They become
    // confirmations rather than the source — which is also what settles
    // slot/place, since the engine assigns those when the broadcast event drains
    // on the owner, so the pair read here is provisional.
    //
    // Only this verb: the rejoin GE_DESTROY cascade detaches an avatar's items
    // without passing through here, which is what keeps the §4.1 death
    // settlement's frame-delayed "looted vs teardown" test intact.
    auto peer_nick_of_avatar = [&](u16 avatar_id) -> xr_string
    {
        const u64 netid = mgr->player_dummy_netid(avatar_id);
        return netid ? mgr->get_player_manager()->peer_nickname(netid) : xr_string();
    };

    if (to_avatar)
    {
        const xr_string nick = peer_nick_of_avatar(new_parent);
        if (!nick.empty())
            mgr->peer_db().on_item_add(nick.c_str(), item_id,
                xrr_peer_item_from_snapshot(item_id, XrrItemSnapshot::from_item(itm),
                                            static_cast<u8>(std::min(itm->CurrSlot(), u16(0xFE))),
                                            static_cast<u8>(itm->CurrPlace())));
    }
    if (from_avatar)
    {
        const xr_string nick = peer_nick_of_avatar(cur_parent_id);
        if (!nick.empty())
            mgr->peer_db().on_item_remove(nick.c_str(), item_id);
    }

    Msg("[xrRazom][possess] transfer %s(%u): parent %u -> %u%s flCanSave=%d",
        se->s_name.c_str(), item_id, cur_parent_id, new_parent,
        refresh ? " (refreshed)" : "", to_avatar ? 0 : 1);
    return true;
}

// ── The peer-side move verb (Wave 6 §1) ──────────────────────────────────────
//
// Counterpart of xrr_transfer_item above, NOT a de-gated copy of it. The event
// vocabulary is shared verbatim — the REJECT + CHANGE_POS pair on the world arm,
// the SELL + BUY pair owner→owner, the CSE placement writes, and "parentage
// comes from the SERVER entity, never H_Parent()" — because the peer runs its
// own in-process xrServer (Level_network.cpp:303, psNET_direct_connect →
// Server->OnMessage inline), so those events are processed there the same way.
//
// What is NOT shared is the surrounding policy: seven duties differ per machine
// (see the header), and folding them into one function would mean seven
// is_host() branches inside it. Two functions, one event vocabulary.
//
// Stage 0 builds this with NO call sites. Stage 1 gives it its first one.

// The item the verb is detaching from OUR OWN actor right now, for the length of
// one synchronous event dispatch. Read by the drop bridge — see the note at the
// send below. u16(-1) = nothing in flight.
static u16 s_verb_moving_own = u16(-1);

bool xrr_verb_is_moving_own_item(u16 local_id)
{
    return s_verb_moving_own != u16(-1) && s_verb_moving_own == local_id;
}

// See the header. Set for the whole event-dispatch stretch of xrr_move_item so
// a verb-applied fact reaches the LOCAL engine — the routing seams stand down.
static bool s_verb_applying = false;

bool xrr_verb_applying()
{
    return s_verb_applying;
}

// ── In-flight intent guard (4b, §4.4) — see the header ──────────────────────
static constexpr u32 XRR_INTENT_INFLIGHT_TTL_MS = 5000;
static xr_map<u16, u32> s_intent_inflight;   // item id → send tick

void xrr_intent_mark_inflight(u16 item_id)
{
    s_intent_inflight[item_id] = Device.dwTimeGlobal;
}

bool xrr_intent_inflight(u16 item_id)
{
    auto it = s_intent_inflight.find(item_id);
    if (it == s_intent_inflight.end()) return false;
    if (Device.dwTimeGlobal - it->second >= XRR_INTENT_INFLIGHT_TTL_MS)
    {
        s_intent_inflight.erase(it);
        return false;
    }
    return true;
}

void xrr_intent_clear_inflight(u16 item_id)
{
    s_intent_inflight.erase(item_id);
}

void xrr_intent_clear_all_inflight()
{
    s_intent_inflight.clear();
}

bool xrr_move_item(u32 host_item_id, u32 dest_host_id, const Fvector* world_pos,
                   u32 world_lvid, u16 world_gvid, bool host_stated)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || mgr->is_host() || !mgr->is_session_active()) return false;
    if (!g_pGameLevel || !Level().Server) return false;
    if (host_item_id > 0xFFFFu)
    {
        Msg("![xrRazom][possess] move: host id %u out of range", host_item_id);
        return false;
    }

    const bool to_world = (dest_host_id == 0xFFFFu);
    // "The destination is YOU" — a gift addressed to this peer (stage 5b). The
    // host rewrote the destination per-recipient because we cannot resolve our
    // own avatar's host id; this is the one sanctioned exception to duty 7.
    const bool to_self  = (dest_host_id == XRR_ITEM_DEST_SELF);
    if (to_world && !world_pos)
    {
        Msg("![xrRazom][possess] move %u: world destination needs a position", host_item_id);
        return false;
    }

    // ── Duty 1: resolve through xrr_server_entity, not the alife registry ────
    // The id is the entity (Wave 4), but WHERE we look it up still matters: the
    // engine's non-alife NPC bolt is a real parented server entity with NO
    // registry entry (xrr_entity_release.cpp:49-55), so a registry-only resolve
    // — which is what try_link_existing_world_item does (xrr_world_items.cpp:758)
    // — never sees that class at all. It is ordinary lootable shared loot and
    // the verb must be able to move it.
    const u16 local_id = static_cast<u16>(host_item_id);

    CSE_Abstract* se_abs = xrr_server_entity(local_id);
    CSE_ALifeObject* se  = se_abs ? smart_cast<CSE_ALifeObject*>(se_abs) : nullptr;
    if (!se)
    {
        Msg("![xrRazom][possess] move: host %u -> local %u has no server entity",
            host_item_id, local_id);
        return false;
    }
    if (!smart_cast<CSE_ALifeItem*>(se_abs))
    {
        // Class guard, same one release_ground_item enforces: an unmapped id is
        // a guess at this peer's id space, and a creature / world object / proxy
        // wearing the same number must survive a stray verb call.
        Msg("![xrRazom][possess] move: host %u -> local %u is %s, not an item — refused",
            host_item_id, local_id, se_abs->s_name.c_str());
        return false;
    }

    // Both ends must be ONLINE locally: Process_event_ownership gates the parent
    // write behind is_object_valid_on_svclient for BOTH ids (:43/:51), which
    // needs a live, non-destroyed CGameObject. Mirror NPCs are unpinned and go
    // offline by distance (xrr_mirror_spawn.cpp:221-227), so a distant mirror is
    // not a legal source or destination. Avatars are pinned; a corpse is legal.
    CObject* obj = Level().Objects.net_Find(local_id);
    CInventoryItem* itm = obj ? smart_cast<CInventoryItem*>(obj) : nullptr;
    if (!itm || obj->getDestroy())
    {
        Msg("![xrRazom][possess] move: host %u -> local %u is not a live inventory item",
            host_item_id, local_id);
        return false;
    }

    // Section cross-check. The CSE and the client object are two views of ONE
    // entity, so they can only disagree when `local_id` has resolved to two
    // different things — which is exactly what an unmapped identity guess risks.
    // NOTE for stage 1: this checks self-consistency, not agreement with a wire
    // section, because the primitive takes no section. A caller that HAS the
    // host's section (the try_link_existing_world_item seam does) should still
    // verify it itself before calling.
    if (xr_strcmp(se_abs->s_name.c_str(), itm->object().cNameSect().c_str()) != 0)
    {
        Msg("![xrRazom][possess] move: local %u CSE says %s but the object says %s — id diverged, "
            "refused", local_id, se_abs->s_name.c_str(), itm->object().cNameSect().c_str());
        return false;
    }

    // The mirror torch registry owns its device_torch outright (AI_TORCH drives
    // ensure_torch / release_torch, and release_torch GE_DESTROYs it). It is
    // peer-local furniture, never shared-world loot, so the verb declines rather
    // than inventing a forget-path for it with no caller.
    if (mgr->mirrors().is_torch_item(local_id))
    {
        Msg("![xrRazom][possess] move: local %u is a registry-owned mirror torch — refused",
            local_id);
        return false;
    }

    // Parentage comes from the SERVER entity, never the client object: the
    // ownership/reject handlers rewrite ID_Parent synchronously while H_Parent()
    // only catches up when the broadcast drains from the game-event queue, a
    // frame later. Two moves in one drain would otherwise read a stale world.
    const u16 cur_parent = se_abs->ID_Parent;

    // ── Duty 7: never touch the local actor's own items ──────────────────────
    // Every machine's actor is id 0 locally, so an incoming 0 can only ever mean
    // "my own actor" — the host's avatar rides the wire as a minted stand-in id
    // since wave 5 stage 3 (XrrNetManager::host_actor_wire_id). The refusal
    // below is what enforces it.
    CObject* me = Level().CurrentEntity();
    if (!me)
    {
        // Duty 7 cannot be enforced without knowing our own id, and "no local
        // actor" is not a state any legitimate caller moves items in. Refuse
        // rather than run the checks vacuously.
        Msg("![xrRazom][possess] move %u: no local actor — refused (duty 7 is unenforceable)",
            host_item_id);
        return false;
    }
    const u16 my_id = static_cast<u16>(me->ID());
    if (cur_parent == my_id && !to_self && !host_stated)
    {
        Msg("![xrRazom][possess] move: local %u is held by THIS peer's own actor — refused "
            "(the peer owns its own inventory; ITEM_INTENT reports it)", local_id);
        return false;
    }

    // ── Destination resolve ──────────────────────────────────────────────────
    u16 dest_local = u16(-1);
    if (to_self)
    {
        dest_local = my_id;
    }
    else if (!to_world)
    {
        if (dest_host_id > 0xFFFFu)
        {
            Msg("![xrRazom][possess] move %u: destination id %u out of range",
                host_item_id, dest_host_id);
            return false;
        }
        // The runtime stash anchor is the last destination class with a
        // peer-local id — mirrors, corpses and peer avatars all wear the host's
        // id since wave 5, so their arms collapsed into the identity one. The
        // stash arm mirrors xrr_reconcile_set's own resolve (:747-750).
        const u16 dest_host = static_cast<u16>(dest_host_id);
        dest_local = XrrPdaSync::stash_local_id(dest_host_id);
        if (dest_local == u16(-1))
            dest_local = dest_host;

        if (dest_local == my_id)
        {
            Msg("![xrRazom][possess] move %u: destination %u resolved to THIS peer's own actor "
                "— refused (duty 7)", host_item_id, dest_host_id);
            return false;
        }
    }

    const u16 want_parent = to_world ? u16(-1) : dest_local;
    if (cur_parent == want_parent)
    {
        // THE authoritative "already true" test — after resolution, so a host id
        // that aliases a local one (dest 0 = the host actor there, our own actor
        // here) cannot fool it. xrr_handle_item_move used to pre-empt this with a
        // raw comparison and swallowed every gift-to-host on the giver.
        //
        // Common and benign: an NPC death re-parents each of its items into the
        // corpse on EVERY machine, so the host's honest fact arrives where the
        // work is done. Capped rather than silent — a no-op that is NOT part of
        // such a burst is worth seeing.
        static u32 s_noop_lines = 0;
        if (s_noop_lines < 20)
        {
            ++s_noop_lines;
            Msg("[xrRazom][possess] move: local %u already parented to %u — no-op",
                local_id, want_parent);
        }
        return false;
    }

    CObject* dst = nullptr;
    if (!to_world)
    {
        dst = Level().Objects.net_Find(dest_local);
        if (!dst || dst->getDestroy())
        {
            Msg("![xrRazom][possess] move %u: destination host %u -> local %u not live locally "
                "(offline mirror?) — refused", host_item_id, dest_host_id, dest_local);
            return false;
        }

        // A take into an OWNER can be refused, and the refusal is destructive on
        // a peer: CanTakeItem gates GE_TRADE_BUY on both the actor-class avatar
        // (Actor_Events.cpp:57) and the stalker mirror (ai_stalker_events.cpp:46),
        // and the else-branch fires its own GE_OWNERSHIP_REJECT — which lands in
        // s_pending_peer_destroys and destroys the item a frame later. That
        // refusal arrives on the game-event QUEUE, i.e. after this call returns,
        // so it cannot be verified after the fact. Run the same predicate here
        // instead, before anything has changed: refusing up-front is the only way
        // this function can keep its "changes NOTHING on failure" contract.
        if (CInventoryOwner* dst_io = smart_cast<CInventoryOwner*>(dst))
        {
            if (!dst_io->inventory().CanTakeItem(itm))
            {
                Msg("![xrRazom][possess] move %u (%s): destination %u would refuse the take "
                    "(CanTakeItem) — refused up-front, nothing changed",
                    host_item_id, se_abs->s_name.c_str(), dest_local);
                return false;
            }
        }
    }

    // ── Duty 2: exempt this move from s_pending_peer_destroys ────────────────
    // THE most important mechanical constraint in the stage. A verb-issued
    // detach produces exactly the signature xrr_on_world_item_reject's peer
    // branch selects for — an item detached from a non-actor parent,
    // free-standing next frame — and the drain then releases it precisely
    // BECAUSE it is free-standing. Without this the verb undoes itself one frame
    // later. Both arms detach first (GE_OWNERSHIP_REJECT on the world arm,
    // GE_TRADE_SELL owner→owner) and both land in Process_event_reject, so one
    // arming covers both. Armed before the send because on a peer the event is
    // processed INLINE — the reject fires inside u_EventSend, not next frame.
    if (cur_parent != u16(-1))
        xrr_exempt_peer_destroy(local_id);

    // ── Duty 2's sibling, for the one source duty 7 now lets through ─────────
    // A host-stated move OUT of our own actor detaches the item from the local
    // actor, and CActor::OnItemDrop fires inside the synchronous u_EventSend
    // below. The drop bridge reads an actor detach it does not recognise as a
    // ground drop and would answer with PLAYER_ITEM_DROP — asking the host to
    // put on the ground the very item it just told us it had given to someone
    // else. This case could not exist before: duty 7 refused every move out of
    // our own actor, so nothing host-stated ever reached that bridge.
    // Scoped to the dispatch, cleared unconditionally after it.
    const bool own_source = (cur_parent == my_id);
    if (own_source) s_verb_moving_own = local_id;

    // 4b: the routing seams stand down while the verb dispatches — its
    // ground→owner arm calls SendPickUpEvent, which is itself a routed seam.
    s_verb_applying = true;

    if (to_world)
    {
        NET_Packet P;
        CGameObject::u_EventGen(P, GE_OWNERSHIP_REJECT, cur_parent);
        P.w_u16(local_id);
        CGameObject::u_EventSend(P);

        NET_Packet PP;
        CGameObject::u_EventGen(PP, GE_CHANGE_POS, local_id);
        PP.w_vec3(*world_pos);
        CGameObject::u_EventSend(PP);

        // Place the SERVER entity too, same reasoning as the host twin: the
        // engine's detach copies the PARENT's placement onto the item and
        // GE_CHANGE_POS moves only the live physics shell, and nothing in this
        // game type ever reconciles the two (CInventoryItem::net_Export returns
        // immediately under IsGameTypeSingle).
        if (CSE_ALifeDynamicObject* dyn = smart_cast<CSE_ALifeDynamicObject*>(se_abs))
        {
            dyn->o_Position = *world_pos;
            if (world_lvid != u32(-1)) dyn->m_tNodeID  = world_lvid;
            if (world_gvid != u16(-1)) dyn->m_tGraphID = world_gvid;
        }
    }
    else if (cur_parent != u16(-1))
    {
        // Echo-applied takes restore the container-transfer mark the old
        // local-take path got from CScriptGameObject::TransferItem (which the
        // verb bypasses — it sends the GE pair itself). The mark's original
        // job is exactly the 4c-found money bug: item_money's consumption
        // fires OnItemDrop microseconds after the take, and unmarked, the
        // drop bridge read it as a ground drop and asked the host to put the
        // just-consumed money item on the ground under the avatar.
        // xrr_suppress_if_container classifies the sides itself, so this is a
        // no-op for non-container sources.
        if (to_self)
            xrr_suppress_if_container(cur_parent, my_id, local_id);

        // owner/box → owner. GE_OWNERSHIP_TAKE only works on a free-standing
        // item (Process_event_ownership:59 returns unless ID_Parent == 0xffff),
        // which is why this is the SELL/BUY pair and not a take.
        NET_Packet P;
        CGameObject::u_EventGen(P, GE_TRADE_SELL, cur_parent);
        P.w_u16(local_id);
        CGameObject::u_EventSend(P);

        CGameObject::u_EventGen(P, GE_TRADE_BUY, dest_local);
        P.w_u16(local_id);
        CGameObject::u_EventSend(P);
    }
    else
    {
        // ground → owner (vanilla pickup event).
        Game().SendPickUpEvent(dest_local, local_id);
    }

    s_verb_applying = false;
    if (own_source) s_verb_moving_own = u16(-1);

    // Server-side verify. The events above ran synchronously in the peer's own
    // xrServer, so ID_Parent already reflects everything the SERVER decided —
    // the svclient validity gates, game->OnTouch, the free-standing precondition.
    // (A CLIENT-side CanTakeItem refusal is a frame later and is pre-empted
    // above, not caught here.)
    if (se_abs->ID_Parent != want_parent)
    {
        Msg("![xrRazom][possess] move %s(local %u): asked for parent %u, server left it at %u — "
            "the move did NOT land. The detach half already ran, so the item is free-standing "
            "at its old holder (the destroy exemption kept it alive).",
            se_abs->s_name.c_str(), local_id, want_parent, se_abs->ID_Parent);
        return false;
    }

    // ── Duty 3: force flCanSave = FALSE — except into our own actor ──────────
    // The current value is TRUE: xrr_spawn_item_with_snapshot never touches the
    // flag. Every destination the verb can reach on a peer is host-authoritative
    // — a mirror, an avatar, or the ground — and all of them are re-synced from
    // the host on every world entry, so a serialized copy resurrects untracked
    // and duplicates the host's re-send. Mandatory, not defensive.
    //
    // The self arm is the one destination that premise is FALSE for: our own
    // inventory is peer-authoritative and must persist. The OnItemTake seam
    // that fired inside the move above already repaired the flag to TRUE
    // (xrr_on_actor_item_take), so writing FALSE here would corrupt it.
    //
    // Note the host's policy is the INVERSE (to_avatar ? FALSE : TRUE,
    // xrr_transfer_item above) — deliberately not copied.
    se->m_flags.set(CSE_ALifeObject::flCanSave, to_self ? TRUE : FALSE);

    // ── Duty 4: re-point or erase m_weapons[client] ──────────────────────────
    const u16 forgot = mgr->mirrors().forget_weapon_item(local_id);

    // ── Duty 5: queue the physics fixup on the world arm ─────────────────────
    // The item is ALREADY online, so it takes neither spawn_ground_item's
    // runtime fixup (:694) nor the deferred-online one (:176-178) — its physics
    // shell would keep the pose it had inside its old parent.
    if (to_world)
    {
        // Death settlement places the item, it does not pose it: identity is
        // what this path has always effectively applied.
        xrr_queue_world_item_fixup(local_id, *world_pos, Fvector{0.f, 0.f, 0.f});
    }

    // Duty 6 (the N→N mirror_map row) died with the map in Wave 4 — nothing here
    // needs it.

    Msg("[xrRazom][possess] move %s(host %u/local %u): parent %u -> %u%s%s%s",
        se_abs->s_name.c_str(), host_item_id, local_id, cur_parent, want_parent,
        to_world ? " (world)" : "",
        to_self  ? " (self)"  : "",
        forgot != u16(-1) ? " [dropped tracked-weapon binding]" : "");
    return true;
}

// ── Spike: xrr_spike_move (Wave 6 stage 0, Part C) ───────────────────────────
//
// The ONLY thing that exercises xrr_move_item in stage 0 — it has no call sites
// by design. Runs on a PEER and moves a mirror-held item to the ground, i.e. the
// detach-to-world arm, which is stage 1's first application.
//
//   xrr_spike_move            pick automatically (see below)
//   xrr_spike_move <host_id>  move exactly this host id
//
// Auto-pick walks the LIVE mirror registry for the nearest mirror within
// SPIKE_RADIUS of the local actor and takes its first movable item, preferring
// the active one. Ids are unreadable in-game, which is why the argument-less
// form exists. A live mirror is deliberately the default target: its
// m_weapons entry is populated, so the auto form exercises duty 4 as well —
// on a corpse move_to_dead has already erased that entry. CORPSES are NOT
// auto-picked (client_ids() holds live mirrors only); name one by host id.
//
// The gate item this spike answers is not "did it log success" but "is the item
// STILL THERE on the next frame" — that is what proves duty 2's exemption. Run
// it, then look at the ground.

namespace
{
    constexpr float SPIKE_RADIUS = 15.f;

    // Where a moved item lands: 1 m in front of the actor, at its feet. Taken
    // from the XFORM's forward basis vector rather than re-deriving it from the
    // heading — no trig, no sign convention to get wrong. Flattened so an actor
    // looking up or down still drops at foot level.
    Fvector spike_ground_pos(CObject* actor)
    {
        Fvector fwd = actor->XFORM().k;
        fwd.y = 0.f;
        if (fwd.magnitude() < EPS_S) fwd.set(0.f, 0.f, 1.f);
        fwd.normalize();
        Fvector pos = actor->Position();
        pos.mad(fwd, 1.f);
        return pos;
    }

    // The item to move off `mirror`: the active one if it has one, else the
    // first inventory entry that is not the registry-owned torch.
    u16 spike_pick_item(XrrNetManager* mgr, CObject* mirror)
    {
        CInventoryOwner* io = smart_cast<CInventoryOwner*>(mirror);
        if (!io) return u16(-1);

        if (CInventoryItem* active = io->inventory().ActiveItem())
        {
            const u16 id = static_cast<u16>(active->object().ID());
            if (!mgr->mirrors().is_torch_item(id)) return id;
        }
        for (CInventoryItem* it : io->inventory().m_all)
        {
            if (!it) continue;
            const u16 id = static_cast<u16>(it->object().ID());
            if (mgr->mirrors().is_torch_item(id)) continue;
            return id;
        }
        return u16(-1);
    }
}

void xrr_spike_move(const char* args)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_session_active())
    {
        Msg("![xrRazom][possess] spike_move: no active session");
        return;
    }
    if (mgr->is_host())
    {
        Msg("![xrRazom][possess] spike_move: PEER-only — xrr_move_item is the peer-side verb "
            "(the host has xrr_transfer_item)");
        return;
    }
    if (!g_pGameLevel)
    {
        Msg("![xrRazom][possess] spike_move: no level");
        return;
    }
    CObject* actor = Level().CurrentEntity();
    if (!actor)
    {
        Msg("![xrRazom][possess] spike_move: no local actor");
        return;
    }

    const Fvector ground = spike_ground_pos(actor);

    // Explicit target: the argument is a HOST id, which is what the verb takes.
    const int want_host = (args && *args) ? std::atoi(args) : 0;
    if (want_host > 0 && want_host <= 0xFFFF)
    {
        Msg("[xrRazom][possess] spike_move: host id %d -> ground (%.2f %.2f %.2f)",
            want_host, ground.x, ground.y, ground.z);
        const bool ok = xrr_move_item(static_cast<u32>(want_host), 0xFFFFu, &ground);
        Msg("[xrRazom][possess] spike_move: %s", ok ? "MOVED" : "refused (see the line above)");
        return;
    }

    // Auto-pick: nearest mirror holding something movable.
    u16   best_mirror = u16(-1);
    u16   best_item   = u16(-1);
    float best_d2     = SPIKE_RADIUS * SPIKE_RADIUS;
    for (u16 cid : mgr->mirrors().client_ids())
    {
        CObject* m = Level().Objects.net_Find(cid);
        if (!m || m->getDestroy()) continue;
        const float d2 = m->Position().distance_to_sqr(actor->Position());
        if (d2 > best_d2) continue;
        const u16 item = spike_pick_item(mgr, m);
        if (item == u16(-1)) continue;
        best_d2     = d2;
        best_mirror = cid;
        best_item   = item;
    }

    if (best_item == u16(-1))
    {
        Msg("![xrRazom][possess] spike_move: no mirror within %.0f m is holding a movable item "
            "(stand next to one, or pass a host id explicitly)", SPIKE_RADIUS);
        return;
    }

    // The verb speaks HOST ids, and since Wave 4 those are our ids: the item's
    // own number IS what the host calls it. The one case this cannot cover is an
    // item whose adoption fell back — it has no host id at all, and the spike
    // will move it under a number the host does not know. That is visible in the
    // log next to the adopt alarm for the same id.
    const u32 arg_id = best_item;

    Msg("[xrRazom][possess] spike_move: mirror local=%u at %.1f m holds local item %u "
        "(host %u) -> ground (%.2f %.2f %.2f)",
        best_mirror, std::sqrt(best_d2), best_item, arg_id, ground.x, ground.y, ground.z);

    const bool ok = xrr_move_item(arg_id, 0xFFFFu, &ground);
    Msg("[xrRazom][possess] spike_move: %s — now look at the ground on the NEXT frame; an item "
        "that vanishes a frame later means the peer-destroy exemption (duty 2) is wrong",
        ok ? "MOVED" : "refused (see the line above)");
}

// ── Lease-id promotion (§1.4) ────────────────────────────────────────────────

CSE_Abstract* xrr_promote_leased_id(u16 id, const XrrItemSnapshot& snap,
                                    const Fvector& pos, u32 lvid, u16 gvid,
                                    u16 parent_id)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host() || !mgr->is_session_active()) return nullptr;
    if (!g_pGameLevel || !Level().Server) return nullptr;

    CALifeSimulator* alife = const_cast<CALifeSimulator*>(ai().get_alife());
    if (!alife) return nullptr;

    const u64 owner = xrr::idspace::host_lease_owner_of(id);
    if (!owner)
    {
        // The peer named an id we never leased: a lease record dropped by a world
        // reload, or an id the peer minted from its own generator after a starved
        // draw. Identity is still worth keeping — the peer holds the item under
        // this id and keys every later ITEM_INTENT by it — so adopt the id
        // whenever the generator says it is free. Only a taken id is a genuine
        // identity loss; both branches stay loud (telemetry for Stage 5).
        if (Level().Server->xrr_id_is_free(id))
        {
            Msg("![xrRazom][possess] promote: id %u (%s) in no lease record but free — adopted",
                id, snap.section.c_str());
            return xrr_spawn_item_with_snapshot(alife, snap, pos, lvid, gvid, parent_id, id);
        }
        Msg("![xrRazom][possess] promote: id %u (%s) in no lease record and TAKEN on host — "
            "fresh mint, identity lost", id, snap.section.c_str());
        return xrr_spawn_item_with_snapshot(alife, snap, pos, lvid, gvid, parent_id);
    }

    // FreeID + immediate requested-path re-reserve: both run synchronously
    // inside this call on the host main tick — nothing can interleave.
    Level().Server->FreeID(id, 0);
    xrr::idspace::host_lease_consume(owner, id);

    CSE_Abstract* se = xrr_spawn_item_with_snapshot(alife, snap, pos, lvid, gvid, parent_id, id);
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

// ── Stage 6 carry-forward: contention telemetry ──────────────────────────────
// Count the loser, never act on it. Stage 6 builds arbitration against these
// numbers instead of a synthetic double-intent; until then a late or duplicate
// intent is a clean no-op, which is rule 5 of §Stage 6 already satisfied.

namespace
{
    xr_map<xr_string, u32> s_contended;   // channel → count
    u32                    s_contended_total{ 0 };

    // Distinguishes WHO took the id: an occupant that is save-resident
    // (spawn_id != -1, or present the instant the save finishes loading)
    // cannot be avoided by reserving earlier, while a level-start runtime mint
    // can. s_gear_taken_* separate exactly those two.
    u32 s_gear_taken_at_ready{ 0 };   // taken by CLIENT_READY (today's seam)
    u32 s_gear_taken_at_load { 0 };   // already taken the instant alife load returned
    u32 s_gear_probed_at_load{ 0 };
    u32 s_materialize_lost   { 0 };   // items that actually lost identity

    // ── ADD-promotion census (the peer-local creation seam, below) ───────────
    u32 s_promote_made     { 0 };
    u32 s_promote_elsewhere{ 0 };   // id already names an entity another channel owns
    u32 s_promote_bundle   { 0 };   // the join dump reserved it and hasn't spawned it yet
    u32 s_promote_id_taken { 0 };   // id neither leased nor free — identity unrecoverable
    u32 s_promote_failed   { 0 };   // avatar not live, or the spawn itself failed

    // Name whoever holds `id`, for the two collision reports. Mirrors the
    // adopt-fallback probe in xrr_mirror_map.cpp: an alife entity (section +
    // spawn id say which class of squatter) vs. a bare generator reservation.
    void describe_id_occupant(u16 id, char* out, size_t cap)
    {
        const CALifeSimulator* alife = ai().get_alife();
        CSE_Abstract* occ = alife ? alife->objects().object(id, true) : nullptr;
        if (!occ)
        {
            xr_strcpy(out, cap, "reserved, NO entity (runtime mint or lease pool)");
            return;
        }
        xr_sprintf(out, cap, "%s spawn_id=%d parent=%u",
                   occ->s_name.c_str(),
                   occ->m_tSpawnID == ALife::_SPAWN_ID(-1) ? -1 : int(occ->m_tSpawnID),
                   occ->ID_Parent);
    }
}

void xrr_note_possession_contended(const char* channel, u16 item_id, pcstr section,
                                   u16 want_parent, u16 have_parent)
{
    ++s_contended_total;
    ++s_contended[channel ? channel : "?"];
    Msg("![xrRazom][possess] CONTENDED %s: %s(%u) expected parent %u, has %u — intent dropped "
        "(loser #%u this session)", channel ? channel : "?",
        section && *section ? section : "?", item_id, want_parent, have_parent,
        s_contended_total);
}

void xrr_dump_possession_telemetry(const char* tag)
{
    Msg("[xrRazom][possess] contention telemetry (%s): %u contended intents",
        tag, s_contended_total);
    for (const auto& kv : s_contended)
        Msg("[xrRazom][possess]   %-16s %u", kv.first.c_str(), kv.second);
    s_contended.clear();
    s_contended_total = 0;

    // Stage 5 MEASUREMENT. The two "taken" figures are the whole question: if
    // at-load stays 0 while at-ready climbs, every collision is opened by the
    // host's own level-start mints and moving the reservation to the alife-load
    // seam removes the class. If at-load matches at-ready, the occupants are
    // save-resident and only the materialise fallback can help.
    Msg("[xrRazom][possess] gear-id census (%s): reserved_at_load=%u taken_at_load=%u "
        "taken_at_ready=%u not_materialised=%u",
        tag, s_gear_probed_at_load, s_gear_taken_at_load,
        s_gear_taken_at_ready, s_materialize_lost);
    s_gear_taken_at_ready = s_gear_taken_at_load = 0;
    s_gear_probed_at_load = s_materialize_lost = 0;

    // The peer-local creation seam. `made` is the class that used to be lost
    // entirely; `elsewhere` is the healthy majority (an ADD whose entity another
    // channel already parked in the avatar); `id_taken` is the only identity
    // loss and must stay at 0.
    Msg("[xrRazom][possess] avatar-promote census (%s): made=%u already_owned=%u "
        "join_bundle=%u id_taken=%u failed=%u",
        tag, s_promote_made, s_promote_elsewhere, s_promote_bundle,
        s_promote_id_taken, s_promote_failed);
    s_promote_made = s_promote_elsewhere = s_promote_bundle = 0;
    s_promote_id_taken = s_promote_failed = 0;
}

// ── Stage 1: avatar real inventory (§4.4) ────────────────────────────────────

namespace
{
    // THE live possession record for one peer, for one session.
    //
    // Gear ids are session-scoped by design (§4.4: "nothing needs ID
    // persistence across sessions, since the peer world resets anyway") — every
    // join re-mints them. So they live here, in memory, and never on disk: the
    // sidecar carries item CONTENTS, and its map key is an arbitrary index the
    // next join overwrites before the bundle is even written.
    //
    // The two halves have different lifetimes, and conflating them was a bug:
    //   inventory — id ↔ item. Survives the HOST's own world reloads (level
    //               change, quickload), which is exactly what makes the
    //               transition-continuity rule work. Dies with the session or
    //               when the peer leaves.
    //   reserved  — ids marked in the host generator with no entity behind them
    //               yet. A rebuilt generator has no record of these, so they are
    //               FORGOTTEN (never freed) at every alife load; freeing them
    //               into a fresh generator pushes unallocated ids into its block
    //               free lists and corrupts the heap.
    struct PeerPossession
    {
        std::unordered_map<u32, PeerInventoryItem> inventory;
        xr_vector<u16>                             reserved;
        // The peer's own reported bootstrap frontier block for this session
        // (0 = not reported yet). Deliberately NOT persisted: it can only be
        // derived from a live peer, and a stale one outliving the process is
        // what let an inflated value ratchet the lease window shut.
        u32                                        frontier_block{ 0 };
    };
    xr_map<u64, PeerPossession> s_possession;

    // avatar id → deadline while its materialized inventory comes online.
    // 3 s is the same order as MirrorRegistry's ACTIVATE_TIMEOUT_MS: long
    // enough for a 600-item spawn burst to drain, short enough that a genuinely
    // missing weapon still reaches the (now loud) fallback.
    constexpr u32 GEAR_INFLIGHT_MS = 3000;
    xr_map<u16, u32> s_gear_inflight;

    XrrItemSnapshot snapshot_of(const PeerInventoryItem& it)
    {
        XrrItemSnapshot snap;
        snap.section        = it.section;
        snap.condition      = it.condition;
        snap.ammo_count     = it.count;
        snap.ammo_elapsed   = it.ammo_elapsed;
        snap.ammo_type      = it.ammo_type;
        snap.remaining_uses = it.remaining_uses;
        snap.addon_state    = it.addon_state;
        snap.gl_grenades    = it.gl_grenades;
        snap.upgrades.reserve(it.upgrades.size());
        for (const auto& upg : it.upgrades)
            snap.upgrades.emplace_back(upg);
        snap.se_data_blob   = it.se_data_blob;
        return snap;
    }

    // The item's live object, but only when it is still held by `avatar_id`.
    //
    // "Held by" is decided on the SERVER entity. Process_event_reject clears
    // ID_Parent synchronously (xrServer_process_event_reject.cpp:76) while the
    // CObject keeps its H_Parent() until the broadcast event is drained from the
    // game-event queue a frame later — and a peer's PLAYER_ITEM_DROP and the
    // ITEM_INTENT REMOVE behind it are handled in the SAME dispatch drain. Asking
    // the client object made the REMOVE destroy the very entity the drop had just
    // transferred to the ground (the item vanished host-side).
    CInventoryItem* avatar_held_item(u16 avatar_id, u16 item_id)
    {
        if (!g_pGameLevel || avatar_id == u16(-1)) return nullptr;
        // xrr_server_entity: a transferred NPC bolt is avatar-held with no
        // registry entry — the registry-only lookup made its consumed-REMOVE
        // no-op, leaving the avatar a phantom bolt.
        CSE_Abstract* se = xrr_server_entity(item_id);
        if (!se || se->ID_Parent != avatar_id) return nullptr;
        CObject* obj = Level().Objects.net_Find(item_id);
        if (!obj || obj->getDestroy()) return nullptr;
        return smart_cast<CInventoryItem*>(obj);
    }

    // The CLIENT half of the same question — see avatar_held_item for why the
    // two views disagree for a frame.
    bool avatar_client_holds(u16 avatar_id, CInventoryItem* itm)
    {
        CObject* parent = itm->object().H_Parent();
        return parent && parent->ID() == avatar_id;
    }

    void release_avatar_item(u16 avatar_id, CInventoryItem* itm, u16 item_id, u8 reason)
    {
        static const char* kReason[] = { "consumed", "depleted", "transferred" };
        Msg("[xrRazom][possess] avatar %u drops %s(%u) — %s", avatar_id,
            itm->object().cNameSect().c_str(), item_id,
            reason < 3 ? kReason[reason] : "?");
        xrr_release_entity(item_id);
    }

    // Removes parked until the client object catches up. The deadline is a
    // detector, not a timeout to lean on: an avatar that REFUSED the take
    // (CInventory::CanTakeItem false, Actor_Events.cpp:56) never parents the
    // object at all, and that divergence wants a name, not an endless wait.
    struct PendingAvatarDrop { u16 avatar_id; u16 item_id; u8 reason; u32 deadline_frame; };
    xr_vector<PendingAvatarDrop> s_pending_avatar_drops;
    constexpr u32 AVATAR_DROP_WAIT_FRAMES = 4;

    void defer_avatar_drop(u16 avatar_id, u16 item_id, u8 reason)
    {
        for (const PendingAvatarDrop& p : s_pending_avatar_drops)
            if (p.item_id == item_id) return;
        s_pending_avatar_drops.push_back(
            { avatar_id, item_id, reason, Device.dwFrame + AVATAR_DROP_WAIT_FRAMES });
    }

    void drain_avatar_drops()
    {
        if (s_pending_avatar_drops.empty()) return;

        auto done = std::remove_if(s_pending_avatar_drops.begin(), s_pending_avatar_drops.end(),
            [](const PendingAvatarDrop& p)
            {
                CInventoryItem* itm = avatar_held_item(p.avatar_id, p.item_id);
                if (!itm) return true;   // re-homed or destroyed by another channel
                if (!avatar_client_holds(p.avatar_id, itm))
                {
                    if (Device.dwFrame < p.deadline_frame) return false;
                    Msg("![xrRazom][possess] avatar %u never took %s(%u) on the client — "
                        "releasing against a parent it does not have",
                        p.avatar_id, itm->object().cNameSect().c_str(), p.item_id);
                }
                release_avatar_item(p.avatar_id, itm, p.item_id, p.reason);
                return true;
            });
        s_pending_avatar_drops.erase(done, s_pending_avatar_drops.end());
    }
}

u32 xrr_peer_frontier_block(u64 netid)
{
    auto it = s_possession.find(netid);
    return it != s_possession.end() ? it->second.frontier_block : 0;
}

void xrr_note_peer_frontier(u64 netid, u32 frontier_block)
{
    if (frontier_block) s_possession[netid].frontier_block = frontier_block;
}

u32 xrr_mint_peer_gear_ids(u64 netid, PeerPlayerData& pd)
{
    // A previous LOAD_LEVEL to this peer may still hold reservations (the peer
    // bounced before CLIENT_READY, or the host re-sent). They are superseded —
    // dropped BEFORE the guards below, so a mint that bails can't strand them.
    xrr_drop_gear_reservations(netid);

    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host()) return 0;
    if (!g_pGameLevel || !Level().Server) return 0;

    PeerPossession& rec = s_possession[netid];
    rec.inventory.clear();
    rec.inventory.reserve(pd.inventory.size());
    rec.reserved.reserve(pd.inventory.size());

    for (auto& kv : pd.inventory)
    {
        const u16 id = xrr::idspace::host_mint_possession_id(rec.frontier_block);
        if (id == u16(-1))
        {
            Msg("![xrRazom][possess] gear mint: generator gave no id for %s — entry dropped",
                kv.second.section.c_str());
            continue;
        }
        PeerInventoryItem it = kv.second;
        it.peer_item_id = id;
        rec.inventory.emplace(static_cast<u32>(id), std::move(it));
        rec.reserved.push_back(id);
    }

    pd.inventory = rec.inventory;
    Msg("[xrRazom][possess] gear mint: %u shared ids for '%s' (frontier block %u)",
        (u32)rec.reserved.size(), pd.nickname.c_str(), rec.frontier_block);
    return static_cast<u32>(rec.reserved.size());
}

u32 xrr_reserve_recorded_gear_ids(u64 netid)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host()) return 0;
    if (!g_pGameLevel || !Level().Server) return 0;

    auto it_rec = s_possession.find(netid);
    if (it_rec == s_possession.end()) return 0;
    PeerPossession& rec = it_rec->second;
    if (rec.inventory.empty()) return 0;
    // This join already minted a bundle — those ids are reserved already.
    if (!rec.reserved.empty()) return 0;

    u32 taken = 0;
    rec.reserved.reserve(rec.inventory.size());
    for (const auto& kv : rec.inventory)
    {
        if (kv.first > 0xFFFFu) continue;
        const u16 id = static_cast<u16>(kv.first);
        if (!Level().Server->xrr_id_is_free(id))
        {
            // Stage 5 MEASUREMENT: name the squatter. Compare against the
            // at-alife-load probe — anything taken here but free there was
            // minted by the host's own level start, i.e. avoidable.
            char who[192];
            describe_id_occupant(id, who, sizeof(who));
            Msg("![xrRazom][possess] gear id %u (%s) already taken at CLIENT_READY — occupant %s",
                id, kv.second.section.c_str(), who);
            ++taken;
            ++s_gear_taken_at_ready;
            continue;
        }
        Level().Server->PerformIDgen(id);
        rec.reserved.push_back(id);
    }

    const u32 n = static_cast<u32>(rec.reserved.size());
    Msg("[xrRazom][possess] re-reserved %u recorded gear id(s) for peer %llu before the lease "
        "grant (%u already taken by the reloaded world)", n, netid, taken);
    return n;
}

u32 xrr_materialize_avatar_inventory(u64 netid, u16 avatar_id, PeerPlayerData& pd)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host() || !g_pGameLevel || !Level().Server) return 0;

    CALifeSimulator* alife = const_cast<CALifeSimulator*>(ai().get_alife());
    if (!alife) return 0;

    auto rec_it = s_possession.find(netid);
    if (rec_it == s_possession.end() || rec_it->second.inventory.empty()) return 0;
    PeerPossession& rec = rec_it->second;

    CObject* avatar = Level().Objects.net_Find(avatar_id);
    CGameObject* av_go = avatar ? smart_cast<CGameObject*>(avatar) : nullptr;
    if (!av_go)
    {
        Msg("![xrRazom][possess] materialize: avatar %u not online — peer '%s' keeps a cosmetic avatar",
            avatar_id, pd.nickname.c_str());
        return 0;
    }

    // The record is the authority for ids, not PeerDb — PeerDb is rebuilt from
    // the sidecar by every world load and its keys carry no meaning.
    pd.inventory = rec.inventory;
    xr_vector<u16> reserved;
    reserved.swap(rec.reserved);
    auto is_reserved = [&reserved](u16 id)
    {
        return std::find(reserved.begin(), reserved.end(), id) != reserved.end();
    };

    const Fvector& pos  = av_go->Position();
    const u32      lvid = av_go->ai_location().level_vertex_id();
    const u16      gvid = av_go->ai_location().game_vertex_id();

    u32 made = 0, fallback = 0;
    std::unordered_map<u32, PeerInventoryItem> rekeyed;
    rekeyed.reserve(pd.inventory.size());
    // Entries we deliberately do NOT create (their id is owned by the loaded
    // world). They stay in PeerDb at the peer's own id — see the loop below.
    std::unordered_map<u32, PeerInventoryItem> unaddressable;

    for (auto& kv : pd.inventory)
    {
        const u16 want = (kv.first <= 0xFFFFu) ? static_cast<u16>(kv.first) : u16(-1);
        XrrItemSnapshot snap = snapshot_of(kv.second);
        u16 request = want;

        if (want != u16(-1) && is_reserved(want))
        {
            // Our own reservation: hand it back to the generator so the
            // requested-id spawn below can re-reserve it. Both halves run
            // synchronously on the host main tick (§1.4).
            Level().Server->FreeID(want, 0);
        }
        else if (want != u16(-1) && !Level().Server->xrr_id_is_free(want))
        {
            // The recorded id is owned by the world we just loaded. A fresh mint
            // here used to be the answer, and it was the worst of both worlds:
            // the host re-keyed its own record to the new id and the peer was
            // never told (the mirror map is peer-side and empty here), so the
            // pair desynchronised PERMANENTLY — every later ITEM_INTENT from the
            // peer resolved to nothing, so the avatar's copy never updated and
            // was never destroyed, the entry re-materialised and could collide
            // again on every subsequent load, and corpse-looting that avatar
            // handed a real duplicate of a stale item back into the world (a
            // surface that only exists because Stage 3 opened corpse looting).
            //
            // So don't create it. The avatar simply lacks the item, which loses
            // nothing that was not already lost: the peer still holds it, the
            // PeerDb entry below still carries it at the id the peer keys by, and
            // a rejoin re-mints it into a fresh bundle. §4.1 softcore semantics
            // are unaffected.
            char who[192];
            describe_id_occupant(want, who, sizeof(who));
            Msg("![xrRazom][possess] materialize: id %u (%s) is owned by the loaded world "
                "(occupant %s) — NOT materialised; the peer keeps it, the avatar does not",
                want, snap.section.c_str(), who);
            ++fallback;
            ++s_materialize_lost;
            unaddressable.emplace(kv.first, kv.second);
            continue;
        }

        CSE_Abstract* se = xrr_spawn_item_with_snapshot(alife, snap, pos, lvid, gvid,
                                                        avatar_id, request);
        if (!se)
        {
            Msg("![xrRazom][possess] materialize: spawn(%s) into avatar %u FAILED",
                snap.section.c_str(), avatar_id);
            continue;
        }

        // §4.6: avatar-held items are never serialized — the avatar itself is
        // flCanSave=FALSE, so a saved child would dangle. PeerDb (sidecar) is
        // the cross-session record for these.
        if (CSE_ALifeObject* ao = smart_cast<CSE_ALifeObject*>(se))
            ao->m_flags.set(CSE_ALifeObject::flCanSave, FALSE);

        xrr_defer_item_props(se->ID, snap);

        PeerInventoryItem it = kv.second;
        it.peer_item_id = se->ID;
        rekeyed.emplace(static_cast<u32>(se->ID), std::move(it));
        ++made;
    }

    // Free anything reserved but not consumed above (an entry that vanished
    // from the record between LOAD_LEVEL and now — e.g. death settlement).
    for (u16 id : reserved)
        if (rec.inventory.find(static_cast<u32>(id)) == rec.inventory.end())
            Level().Server->FreeID(id, 0);

    // The RECORD follows the entities — an entry we could not create must not be
    // re-materialised (or re-collide) on the next load. PeerDb keeps it, at the
    // peer's own id: the peer still holds the item and still keys every
    // ITEM_INTENT by that id, so on_item_add / on_item_remove stay addressable
    // and a rejoin's xrr_mint_peer_gear_ids re-mints it into a fresh bundle.
    // A fresh mint can never land on `want` (it was taken), so no key collides.
    rec.inventory = rekeyed;
    for (auto& kv : unaddressable)
        rekeyed.emplace(kv.first, std::move(kv.second));
    pd.inventory.swap(rekeyed);
    if (made)
        s_gear_inflight[avatar_id] = Device.dwTimeGlobal + GEAR_INFLIGHT_MS;
    Msg("[xrRazom][possess] avatar %u ('%s') given a real inventory: %u item(s), "
        "%u not materialised (id owned by the loaded world, kept in PeerDb)",
        avatar_id, pd.nickname.c_str(), made, fallback);
    return made;
}

bool xrr_avatar_gear_pending(u16 avatar_id)
{
    auto it = s_gear_inflight.find(avatar_id);
    if (it == s_gear_inflight.end()) return false;
    if (Device.dwTimeGlobal >= it->second)
    {
        s_gear_inflight.erase(it);
        return false;
    }
    return true;
}

void xrr_drop_gear_reservations(u64 netid)
{
    auto it = s_possession.find(netid);
    if (it == s_possession.end()) return;
    PeerPossession& rec = it->second;
    if (!rec.reserved.empty())
    {
        if (g_pGameLevel && Level().Server)
            for (u16 id : rec.reserved)
                Level().Server->FreeID(id, 0);
        Msg("[xrRazom][possess] released %u un-materialized gear reservation(s) of peer %llu",
            (u32)rec.reserved.size(), netid);
        rec.reserved.clear();
    }
    // The id↔item record goes with them: whatever replaces it is minted fresh.
    // The peer's reported frontier survives — it describes the peer's world,
    // not this bundle, and re-deriving it would cost a whole session.
    rec.inventory.clear();
}

void xrr_drop_all_gear_reservations()
{
    for (auto& kv : s_possession)
        xrr_drop_gear_reservations(kv.first);
    s_possession.clear();   // session over — the frontier goes too
}

void xrr_forget_gear_reservations()
{
    u32 n = 0;
    for (auto& kv : s_possession)
    {
        n += static_cast<u32>(kv.second.reserved.size());
        kv.second.reserved.clear();   // forget ONLY the generator marks
    }
    if (n)
        Msg("[xrRazom][possess] forgetting %u gear reservation(s) after alife load — the rebuilt "
            "generator never allocated them (id records kept for continuity)", n);
}

// Host: re-take every recorded gear id the instant the new generator exists.
//
// This runs from xrr_on_alife_load, i.e. the moment CALifeStorageManager::load
// returns (alife_update_manager.cpp:318). That is the earliest point at which a
// reservation can mean anything, and the only point at which it is guaranteed to
// succeed: every saved object was just re-run through PerformIDgen
// (alife_storage_manager.cpp:157), so the generator's allocated set is EXACTLY
// the save's ids, and nothing else has minted yet — Level().OnAlifeSimulatorLoaded()
// is the next statement. Avatar-held gear is flCanSave=FALSE, so it is never in
// the save; every recorded id is therefore free here by construction.
//
// It used to run at CLIENT_READY instead (xrr_reserve_recorded_gear_ids, still
// called there as a no-op second chance) — but the host's own level-start
// mints can take a recorded id before CLIENT_READY runs, costing that item's
// identity silently (the host re-keyed its record and the peer was never
// told). Deferred-state seam #2: a reservation belongs to one generator
// instance, so it has to be re-made the instant that instance appears, not a
// join later.
void xrr_reserve_gear_ids_at_alife_load()
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host() || !g_pGameLevel || !Level().Server) return;

    for (auto& rec_kv : s_possession)
    {
        PeerPossession& rec = rec_kv.second;
        if (rec.inventory.empty()) continue;
        // xrr_forget_gear_reservations() runs immediately before us at this same
        // seam, so `reserved` is empty and nothing here can double-reserve.
        if (!rec.reserved.empty()) continue;

        // A save load is about to re-mint this peer's whole bundle from the
        // world being loaded (flush_pending_save_load_notify, a few statements
        // later at this same seam). The ids in the record describe the world we
        // just LEFT, so re-reserving them is work we immediately undo — and,
        // worse, every one the loaded save happens to own would be counted as an
        // id collision, making a perfectly healthy save load look like a wall
        // of them.
        if (mgr->save_load_notify_pending(rec_kv.first))
        {
            Msg("[xrRazom][possess] gear ids: peer %llu is re-minting its bundle for the loaded "
                "save — %u recorded id(s) left alone", rec_kv.first, (u32)rec.inventory.size());
            continue;
        }

        u32 taken = 0;
        rec.reserved.reserve(rec.inventory.size());
        for (const auto& kv : rec.inventory)
        {
            if (kv.first > 0xFFFFu) continue;
            const u16 id = static_cast<u16>(kv.first);
            if (!Level().Server->xrr_id_is_free(id))
            {
                // Save-resident: the loaded world legitimately owns this id.
                // Unavoidable by ordering — the materialise fallback handles it.
                ++taken;
                ++s_gear_taken_at_load;
                if (taken <= 8)
                {
                    char who[192];
                    describe_id_occupant(id, who, sizeof(who));
                    Msg("![xrRazom][possess] gear id %u (%s) already taken AT ALIFE LOAD — occupant %s",
                        id, kv.second.section.c_str(), who);
                }
                continue;
            }
            Level().Server->PerformIDgen(id);
            rec.reserved.push_back(id);
            ++s_gear_probed_at_load;
        }
        Msg("[xrRazom][possess] gear ids re-taken at alife load: peer %llu — %u reserved, "
            "%u already owned by the loaded save", rec_kv.first,
            (u32)rec.reserved.size(), taken);
    }
}

// Named, not silent: a refusal is the difference between a clean sidecar and a
// phantom, so the first few say which item and which seam refused it.
static u32 s_anim_prop_lines = 0;
static constexpr u32 XRR_ANIM_PROP_MAX_LINES = 8;

static void note_anim_prop(pcstr seam, pcstr section, u16 id)
{
    if (s_anim_prop_lines >= XRR_ANIM_PROP_MAX_LINES) return;
    ++s_anim_prop_lines;
    Msg("[xrRazom][possess] %s: %s(%u) is a use-animation prop — not tracked", seam, section, id);
}

void xrr_record_avatar_item(u64 netid, u16 avatar_id, u16 item_id,
                            const PeerInventoryItem& item)
{
    if (xrr_section_is_anim_prop(item.section.c_str()))
    {
        note_anim_prop("record", item.section.c_str(), item_id);
        return;
    }

    // Only what the avatar physically holds: a container/trade/gift ADD names an
    // id with no host entity behind it (Stage 3), and recording those would make
    // the next materialise spawn items the peer got through a channel that hasn't
    // been migrated yet.
    if (!avatar_held_item(avatar_id, item_id)) return;

    auto rec_it = s_possession.find(netid);
    if (rec_it == s_possession.end()) return;

    PeerInventoryItem copy = item;
    copy.peer_item_id = item_id;
    rec_it->second.inventory[static_cast<u32>(item_id)] = std::move(copy);
}

// ── The peer-local creation seam (ITEM_INTENT ADD) ──────────────────────────
//
// Stage 5b made the avatar's real inventory the ONLY source the equip channel
// arms from (xrr_mirror_weapon.cpp refuses to mint for an avatar). Stage 5c
// gave the host's own creations a fact channel. Neither covers the third case:
// the PEER creating an item inside its OWN inventory. A `menu_scope` detach is
// exactly that — item_weapon.detach_scope clones the weapon at a NEW id and
// releases the old one — and so are crafting, disassembly, an unload spill and
// a quest reward. Those ids reach the host as ITEM_INTENT ADD and used to land
// in PeerDb alone, so the avatar never held the item and the peer's freshly
// de-scoped weapon could not be shown on any other machine: the avatar kept
// whatever it was holding before.
//
// The join already spawns the peer's WHOLE inventory into the avatar
// (xrr_materialize_avatar_inventory), so this is not a new model — it is the
// same invariant applied to what the peer acquires afterwards. §1.4's promotion
// primitive does the work; the only thing added here is the seam.
//
// ITEM_SPAWN to the other peers is NOT sent from here: the stage 5c creation
// seam fires inside the spawn below and broadcasts it, and avatar_owner_conn
// already excludes the peer that owns the avatar (which has the item locally).
// Suppressing the id here would silence that fact instead of de-duplicating it.
bool xrr_promote_peer_item_into_avatar(u64 netid, u16 avatar_id, u16 item_id,
                                       const XrrItemSnapshot& snap,
                                       const PeerInventoryItem& item)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host() || !g_pGameLevel || !Level().Server) return false;
    if (avatar_id == u16(-1) || item_id == u16(-1) || snap.section.empty()) return false;
    if (!ai().get_alife()) return false;

    // The prop lives and dies inside the peer's own animation; the avatar has no
    // business holding a copy the host would then have to consume or tear down.
    if (xrr_section_is_anim_prop(snap.section.c_str()))
    {
        note_anim_prop("avatar-promote", snap.section.c_str(), item_id);
        return false;
    }

    // The id already names an entity, so this ADD is the record half of a
    // channel that owns the entity half — a container take or trade whose
    // transfer is one message ahead of us, a gift materialisation. Promoting
    // would ask for a taken id and mint a second copy at a fresh one.
    if (xrr_server_entity(item_id))
    {
        ++s_promote_elsewhere;
        return false;
    }

    // The join / transition dump owns this id. xrr_mint_peer_gear_ids reserves
    // the bundle at LOAD_LEVEL and xrr_materialize_avatar_inventory consumes it
    // at CLIENT_READY, so in between the id is a bare generator reservation with
    // no entity — indistinguishable, to the test below, from a squatted id.
    // The peer's restore sweep fires an ADD for every item it puts back and the
    // avatar object exists before the dump runs, so those ADDs land squarely in
    // that gap. Each one is created correctly a moment later, so this is not
    // identity loss and must not raise the alarm that means it.
    //
    // Keyed on the RESERVATION, not on xrr_avatar_gear_pending: that window is
    // armed by a successful promotion too, so gating on it would refuse the
    // SECOND of a back-to-back pair — a `menu_scope` detach creates the addon
    // and the weapon clone one after the other, which is exactly the item this
    // seam exists for. A reservation is per-id and says nothing about timing.
    {
        auto rec = s_possession.find(netid);
        if (rec != s_possession.end())
        {
            const xr_vector<u16>& rsv = rec->second.reserved;
            if (std::find(rsv.begin(), rsv.end(), item_id) != rsv.end())
            {
                ++s_promote_bundle;
                return false;
            }
        }
    }

    // No gate on xrr_avatar_gear_pending here, deliberately. The join /
    // transition dump is already covered by the two checks around this one —
    // its entities exist the moment it returns (caught above) and its
    // un-materialised reservations read as not-free (caught below) — while
    // gating on the window would refuse the SECOND of a back-to-back pair,
    // since a successful promotion arms that very window: a `menu_scope` detach
    // creates the addon and the weapon clone one after the other, so the gate
    // would drop exactly the item this seam exists for.
    //
    // Identity or nothing. xrr_promote_leased_id falls back to a fresh mint when
    // the id is neither leased nor free, and a fresh mint is useless here: the
    // peer keys every later ITEM_INTENT by ITS id, so an entity at a different
    // one is unreachable for the rest of the session. Refusing leaves the
    // pre-5c state (PeerDb only), which is strictly better than an
    // unaddressable entity inside the avatar.
    if (!xrr::idspace::host_lease_owner_of(item_id)
        && !Level().Server->xrr_id_is_free(item_id))
    {
        ++s_promote_id_taken;
        Msg("![xrRazom][possess] avatar-promote: id %u (%s) is neither leased nor free — "
            "not promoted; the peer keeps it, the avatar does not",
            item_id, snap.section.c_str());
        return false;
    }

    CObject*     avatar = Level().Objects.net_Find(avatar_id);
    CGameObject* av_go  = avatar ? smart_cast<CGameObject*>(avatar) : nullptr;
    if (!av_go || av_go->getDestroy())
    {
        ++s_promote_failed;
        return false;
    }

    CSE_Abstract* se = xrr_promote_leased_id(item_id, snap, av_go->Position(),
                                             av_go->ai_location().level_vertex_id(),
                                             av_go->ai_location().game_vertex_id(),
                                             avatar_id);
    if (!se)
    {
        ++s_promote_failed;
        return false;
    }

    // §4.6: avatar-held items are never serialized — the avatar itself is
    // flCanSave=FALSE, so a saved child would dangle. Same rule the materialise
    // applies to the join bundle.
    if (CSE_ALifeObject* ao = smart_cast<CSE_ALifeObject*>(se))
        ao->m_flags.set(CSE_ALifeObject::flCanSave, FALSE);

    xrr_defer_item_props(se->ID, snap);

    // The possession record is written HERE, not through xrr_record_avatar_item:
    // Process_spawn only QUEUES the client object, so net_Find — and therefore
    // that function's avatar_held_item guard — reads false for at least one more
    // tick and the entry would be silently dropped. The materialise does the
    // same direct write for the same reason. Guarded on an existing record: no
    // record means no live possession for this peer (pre-CLIENT_READY), and the
    // entity we just made belongs to a bundle that does not exist yet.
    if (auto rec_it = s_possession.find(netid); rec_it != s_possession.end())
    {
        PeerInventoryItem& slot = rec_it->second.inventory[static_cast<u32>(item_id)];
        slot                = item;
        slot.peer_item_id   = item_id;
    }

    // Same window the materialise arms: until the queued client object exists,
    // the weapon-arm drain must not read the avatar as empty-handed and report
    // a miss for an item that is on its way in.
    s_gear_inflight[avatar_id] = Device.dwTimeGlobal + GEAR_INFLIGHT_MS;

    ++s_promote_made;
    Msg("[xrRazom][possess] avatar-promote: %s(%u) created by the peer in its own inventory "
        "-> real entity inside avatar %u", snap.section.c_str(), item_id, avatar_id);
    return true;
}

void xrr_forget_avatar_item(u64 netid, u16 item_id)
{
    auto rec_it = s_possession.find(netid);
    if (rec_it == s_possession.end()) return;
    rec_it->second.inventory.erase(static_cast<u32>(item_id));
}

bool xrr_avatar_holds_item(u16 avatar_id, u16 item_id, pcstr section)
{
    CInventoryItem* itm = avatar_held_item(avatar_id, item_id);
    if (!itm) return false;
    if (section && *section && xr_strcmp(itm->object().cNameSect().c_str(), section) != 0)
    {
        Msg("![xrRazom][possess] avatar %u holds %s at id %u, not the %s the peer named — "
            "id diverged, treating as not held", avatar_id,
            itm->object().cNameSect().c_str(), item_id, section);
        return false;
    }
    return true;
}

bool xrr_destroy_avatar_item(u16 avatar_id, u16 item_id, u8 reason)
{
    CInventoryItem* itm = avatar_held_item(avatar_id, item_id);
    if (!itm) return false;   // already re-homed by another channel, or never ours

    // The release detaches through the CLIENT object: Process_event_destroy
    // rejects the item from ID_Parent and CActor::OnEvent answers by reading
    // H_Parent() (Actor_Events.cpp:117). A pickup earlier in this same dispatch
    // drain has already written the server parent, so a removal issued now is
    // refused with "tries to reject item that has no parent".
    if (!avatar_client_holds(avatar_id, itm))
    {
        defer_avatar_drop(avatar_id, item_id, reason);
        return true;   // the avatar does hold it — this is not the caller's no-op
    }

    release_avatar_item(avatar_id, itm, item_id, reason);
    return true;
}

// ── Host-side party consume (Wave 6 stage 8b) ───────────────────────────────

static bool section_is_anim_prop_uncached(pcstr section)
{
    if (!pSettings->section_exist(section)) return false;
    // Vanilla means something narrower by `anim_item`: "an NPC's prop, keep it
    // off corpses" (defines.ltx:121). That coincides with "transient" for every
    // section carrying it except the bolt, which is held during the throw
    // animation yet is real persistent gear. Left in, the flag deleted every
    // peer bolt from PeerDb — a peer's only bolt persistence, since
    // CSE_ALifeItemBolt::can_save() is false and vanilla's m_data substitute
    // (itms_manager) never runs on a peer.
    if (xrr_section_is_bolt(section)) return false;
    return pSettings->line_exist(section, "anim_item")
        && pSettings->r_bool(section, "anim_item");
}

bool xrr_section_is_anim_prop(pcstr section)
{
    if (!section || !section[0]) return false;
    // Memoised — every item channel asks this, and the uncached form is three
    // lookups over every section the modlist defines. Keyed to the pSettings
    // instance, not to startup: reload_system_ini() rebuilds it from Lua, and
    // GAMMA reaches that mid-level from the options screen (language change).
    static std::unordered_map<xr_string, bool> s_verdict;
    static const CInifile* s_parsed_from = nullptr;
    if (s_parsed_from != pSettings)
    {
        s_verdict.clear();
        s_parsed_from = pSettings;
    }
    auto it = s_verdict.find(section);
    if (it == s_verdict.end())
        it = s_verdict.emplace(section, section_is_anim_prop_uncached(section)).first;
    return it->second;
}

bool xrr_section_is_bolt(pcstr section)
{
    if (!section || !section[0]) return false;
    return xr_strcmp(section, "bolt") == 0 || xr_strcmp(section, "bolt_bullet") == 0;
}

bool xrr_section_is_multiuse(pcstr section)
{
    if (!section || !section[0] || !pSettings->section_exist(section)) return false;
    if (!pSettings->line_exist(section, "class")
        || xr_strcmp(pSettings->r_string(section, "class"), "II_FOOD") != 0) return false;
    if (!pSettings->line_exist(section, "use_condition")
        || !pSettings->r_bool(section, "use_condition")) return false;
    return pSettings->line_exist(section, "max_uses")
        && pSettings->r_float(section, "max_uses") > 1.f;
}

void xrr_forget_avatar_item_by_avatar(u16 avatar_id, u16 item_id)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host()) return;

    const u64 netid = mgr->player_dummy_netid(avatar_id);
    if (netid == 0) return;

    xrr_forget_avatar_item(netid, item_id);

    XrrPlayerManager* pm = mgr->get_player_manager();
    if (!pm) return;
    const xr_string nick = pm->peer_nickname(netid);
    if (!nick.empty())
        mgr->peer_db().on_item_remove(nick.c_str(), static_cast<u32>(item_id));
}

// What one entity is worth in the unit `multiuse` selects. The LIVE object wins
// over the record: the record is only as fresh as the peer's last MUTATE, and
// the avatar's entity is what we are about to destroy.
static u16 consume_units_of(CInventoryItem* itm, const PeerInventoryItem& rec, bool multiuse)
{
    if (!multiuse) return 1;
    if (CEatableItem* eat = itm->cast_eatable_item())
    {
        const int uses = eat->GetRemainingUses();
        if (uses > 0) return static_cast<u16>(uses);
    }
    return rec.remaining_uses > 0 ? rec.remaining_uses : 1;
}

u16 xrr_consume_party_section(pcstr section, u16 want)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host() || !g_pGameLevel || !section || !section[0] || want == 0)
        return 0;

    const bool multiuse = xrr_section_is_multiuse(section);
    u16 taken           = 0;
    u32 unreachable     = 0;
    u32 candidates_seen = 0;
    u32 overshoot       = 0;

    // Collect from EVERY connected peer BEFORE taking anything, for two
    // reasons. The first is safety: releasing re-enters this machinery — the
    // destroy hook broadcasts and edits PeerDb — so no mutation may happen while
    // any peer_db iteration is live. The second is that the choice of which
    // instance to take is a decision across the whole party, not per peer: with
    // a 1-use item on peer A and a 5-use on peer B against a remainder of 1, a
    // per-peer walk would take whichever peer came first in map order and
    // overshoot by 4 half the time. It also keeps the counters honest — stopping
    // the scan early once `want` was satisfied made `candidates`/`unreachable`
    // describe only the peers that happened to be visited.
    struct Cand
    {
        u16       id;
        u16       units;
        u64       netid;
        xr_string nick;   // copied, not referenced: the take loop mutates PeerDb
    };
    xr_vector<Cand> cands;

    for (auto& kv : mgr->peer_db())
    {
        PeerPlayerData& pd = kv.second;
        if (!pd.connected) continue;

        const u32 avatar32 = mgr->player_dummy_host_id(pd.netid);
        if (avatar32 == 0 || avatar32 == u32(u16(-1))) continue;
        const u16 avatar_id = static_cast<u16>(avatar32);

        for (const auto& item_kv : pd.inventory)
        {
            const PeerInventoryItem& rec = item_kv.second;
            if (xr_strcmp(rec.section.c_str(), section) != 0) continue;
            const u16 id = static_cast<u16>(item_kv.first);
            CInventoryItem* itm = avatar_held_item(avatar_id, id);
            if (!itm)
            {
                // Recorded but not inside the avatar — the materialise refuses
                // any id the loaded world already owns and leaves it in the
                // record only. There is no host entity to destroy, so the host
                // simply cannot reach this copy.
                ++unreachable;
                continue;
            }
            cands.push_back({ id, consume_units_of(itm, rec, multiuse),
                              pd.netid, kv.first });
            ++candidates_seen;   // what the party HOLDS, party-wide
        }
    }

    // Smallest first, across the whole party, so the instance that overshoots is
    // the smallest one that can: [5,5] against a remainder of 2 loses 3, [1,5]
    // loses nothing. Also friendlier — a nearly-spent item goes before a fresh
    // one.
    std::sort(cands.begin(), cands.end(),
              [](const Cand& a, const Cand& b) { return a.units < b.units; });

    for (const Cand& c : cands)
    {
        if (taken >= want) break;

        // A partially-used instance is never SPLIT — that needs a host→peer
        // STATE fact aimed at an item in the peer's own hands, i.e. a second
        // duty-7 relaxation (§7.22.4/1). So the last instance OVERSHOOTS rather
        // than being skipped.
        //
        // Skipping was the original rule and it was wrong: an instance bigger
        // than the remainder then fits nowhere, so NOTHING is taken and the task
        // completes while the peer keeps the item — a free completion.
        // Over-consuming costs the player at most one instance's spare charges;
        // under-consuming costs the quest its item. Vanilla itself over-collects
        // and then hands back change (tasks_fetch.script:217-227); the change
        // half is what needs the STATE relaxation, not this half.
        if (taken + c.units > want)
            overshoot += (taken + c.units) - want;

        // Normally already open — the host arms it around the on_complete replay
        // and this runs just after. Re-armed anyway so the executor is correct
        // when called from a dialog effect (the agr_u handover) or an on_cancel,
        // rather than from a task completion.
        xrr_arm_quest_consume_window();
        xrr_release_entity(c.id);

        // The peer's own echo (its alife-release hook → ITEM_INTENT REMOVE)
        // would clean these too, but a round trip later. Drop them now so a
        // second consume in the same frame cannot count an entity that no longer
        // exists.
        xrr_forget_avatar_item(c.netid, c.id);
        mgr->peer_db().on_item_remove(c.nick.c_str(), c.id);

        taken = static_cast<u16>(taken + c.units);
    }

    const pcstr unit = multiuse ? "uses" : "items";
    Msg("[xrRazom][possess] party consume %s: asked=%u took=%u unit=%s candidates=%u "
        "unreachable=%u overshoot=%u", section, want, taken, unit, candidates_seen,
        unreachable, overshoot);

    // Distinguish the three outcomes. The middle one used to be reported as the
    // first, which read as "nothing was there" while the peer was holding two —
    // a log line that hid the very defect it was printed for.
    if (candidates_seen == 0 && unreachable == 0)
    {
        // The by-id schema backstop asks for every quest section on every
        // completion, so "vanilla's removal already took it, or no peer carried
        // one" is the ordinary outcome, not a fault.
        Msg("[xrRazom][possess] party consume %s: no peer holds one (already "
            "removed, or none carried)", section);
    }
    else if (taken < want)
    {
        Msg("![xrRazom][possess] party consume %s: SHORT by %u %s — %s", section,
            want - taken, unit,
            unreachable ? "some copies have no host entity (the materialise skipped them)"
                        : "the party did not hold enough");
    }
    else if (overshoot)
    {
        // Expected whenever an instance is larger than the remainder. Vanilla
        // would hand back the difference; we cannot yet (§7.22.4/1).
        Msg("[xrRazom][possess] party consume %s: took %u extra %s — the last "
            "instance could not be split, no change given", section, overshoot, unit);
    }
    return taken;
}

void xrr_mutate_avatar_item(u16 avatar_id, u16 item_id, u16 field_mask,
                            const PeerInventoryItem& diff)
{
    // SLOT / PLACE are the avatar's ONLY un-applied fields (see below) and they
    // are also the bulk of the traffic: the peer's post-restore equip sweep
    // sends one per item. Skipping them here avoids a from_item + apply_to round
    // trip per item at the heaviest moment of the join.
    if (0 == (field_mask & ~u16(INV_F_SLOT | INV_F_PLACE))) return;

    CInventoryItem* itm = avatar_held_item(avatar_id, item_id);
    if (!itm) return;

    const CALifeSimulator* alife = ai().get_alife();
    CSE_Abstract* se = alife ? alife->objects().object(item_id, true) : nullptr;
    if (!se) return;

    // Merge the diff onto the item's current state, then reuse the transfer
    // helper's refresh: it writes BOTH representations (CSE — what a host save
    // serializes — and the live object).
    XrrItemSnapshot snap = XrrItemSnapshot::from_item(itm);
    xrr_merge_inv_fields(field_mask, diff, snap);

    // SLOT / PLACE are deliberately NOT applied: the avatar's visible loadout is
    // owned by the equip channel (PLAYER_EQUIPPED → ensure_weapon →
    // reconcile_active_weapon), which slots the active item itself.
    xrr_apply_item_refresh(se, itm, snap);
}

// ── InvFieldMask wire codec + the ITEM_STATE apply (stage 5c) ───────────────
// One field order, two directions. Any edit here changes BOTH ITEM_INTENT
// MUTATE and ITEM_STATE, which is the point: they are the same operation.

void xrr_merge_inv_fields(u16 field_mask, const PeerInventoryItem& diff,
                          XrrItemSnapshot& snap)
{
    if (field_mask & INV_F_CONDITION)      snap.condition      = diff.condition;
    if (field_mask & INV_F_COUNT)          snap.ammo_count     = diff.count;
    if (field_mask & INV_F_AMMO_ELAPSED)   snap.ammo_elapsed   = diff.ammo_elapsed;
    if (field_mask & INV_F_AMMO_TYPE)      snap.ammo_type      = diff.ammo_type;
    if (field_mask & INV_F_GL_GRENADES)    snap.gl_grenades    = diff.gl_grenades;
    if (field_mask & INV_F_ADDON_STATE)    snap.addon_state    = diff.addon_state;
    if (field_mask & INV_F_REMAINING_USES) snap.remaining_uses = diff.remaining_uses;
    if (field_mask & INV_F_UPGRADES)
    {
        snap.upgrades.clear();
        snap.upgrades.reserve(diff.upgrades.size());
        for (const auto& upg : diff.upgrades)
            snap.upgrades.emplace_back(upg);
    }
    if (field_mask & INV_F_SE_DATA)        snap.se_data_blob   = diff.se_data_blob;
}

bool xrr_read_inv_fields(XrrReader& rd, u16 field_mask, PeerInventoryItem& out)
{
    if (field_mask & INV_F_CONDITION)      out.condition      = rd.r_f32();
    if (field_mask & INV_F_COUNT)          out.count          = rd.r_u16();
    if (field_mask & INV_F_AMMO_ELAPSED)   out.ammo_elapsed   = rd.r_u16();
    if (field_mask & INV_F_ADDON_STATE)    out.addon_state    = rd.r_u8();
    if (field_mask & INV_F_SLOT)           out.slot           = rd.r_u8();
    if (field_mask & INV_F_PLACE)          out.place          = rd.r_u8();
    if (field_mask & INV_F_REMAINING_USES) out.remaining_uses = rd.r_u8();
    if (field_mask & INV_F_UPGRADES)
    {
        const u8 n = rd.r_u8();
        out.upgrades.reserve(n);
        for (u8 i = 0; i < n && rd.good(); ++i)
        {
            XrrStrView sv = rd.r_str();
            out.upgrades.emplace_back(sv.ptr, sv.len);
        }
    }
    if (field_mask & INV_F_AMMO_TYPE)      out.ammo_type      = rd.r_u8();
    // GL_GRENADES after AMMO_TYPE, before the variable-length blob, despite its
    // higher bit (0x400 vs SE_DATA's 0x200) — no message combines the two.
    if (field_mask & INV_F_GL_GRENADES)    out.gl_grenades    = rd.r_u8();
    if (field_mask & INV_F_SE_DATA)
    {
        if (!xrr_read_se_blob_field(rd, out.se_data_blob)) return false;
    }
    return rd.good();
}

void xrr_write_inv_fields(XrrWriter& w, u16 field_mask, const XrrItemSnapshot& src)
{
    if (field_mask & INV_F_CONDITION)      w.w_f32(src.condition);
    if (field_mask & INV_F_COUNT)          w.w_u16(static_cast<u16>(src.ammo_count));
    if (field_mask & INV_F_AMMO_ELAPSED)   w.w_u16(static_cast<u16>(src.ammo_elapsed));
    if (field_mask & INV_F_ADDON_STATE)    w.w_u8(src.addon_state);
    // SLOT / PLACE are never written by ITEM_STATE (the equip channel owns the
    // loadout) — the reader still knows them, because ITEM_INTENT sends them.
    if (field_mask & INV_F_REMAINING_USES) w.w_u8(src.remaining_uses);
    if (field_mask & INV_F_UPGRADES)
    {
        const u8 n = src.upgrades.size() < 255 ? static_cast<u8>(src.upgrades.size()) : u8(255);
        w.w_u8(n);
        for (u8 i = 0; i < n; ++i)
            w.w_str(src.upgrades[i].c_str());
    }
    if (field_mask & INV_F_AMMO_TYPE)      w.w_u8(src.ammo_type);
    if (field_mask & INV_F_GL_GRENADES)    w.w_u8(src.gl_grenades);
    if (field_mask & INV_F_SE_DATA)        xrr_write_se_blob_field(w, src.se_data_blob);
}

bool xrr_apply_item_state(u16 item_id, u16 field_mask, const PeerInventoryItem& diff)
{
    // SLOT / PLACE never cross this way — same rule as xrr_mutate_avatar_item.
    field_mask &= ~u16(INV_F_SLOT | INV_F_PLACE);
    if (!field_mask || !g_pGameLevel) return false;

    // xrr_server_entity, not the registry: the engine's non-alife NPC bolt is a
    // real parented server entity with no registry entry (the same class the
    // verb resolves for).
    CSE_Abstract* se = xrr_server_entity(item_id);
    if (!se || !smart_cast<CSE_ALifeItem*>(se))
        return false;   // class guard — a creature/world object at this id survives

    // Duty 7: the local actor's own items are peer-authoritative; ITEM_INTENT
    // reports them upward and a host fact about them would fight that report.
    if (CObject* me = Level().CurrentEntity())
        if (se->ID_Parent == me->ID())
            return false;

    CObject* obj = Level().Objects.net_Find(item_id);
    CInventoryItem* itm = (obj && !obj->getDestroy()) ? smart_cast<CInventoryItem*>(obj) : nullptr;

    // Live object when there is one (richer: remaining_uses, canonical GL),
    // otherwise the CSE — an item inside an offline container has no CObject and
    // still has to end up with the right serialized state.
    XrrItemSnapshot snap = itm ? XrrItemSnapshot::from_item(itm)
                               : xrr_item_snapshot_of_se(se);
    xrr_merge_inv_fields(field_mask, diff, snap);
    xrr_apply_item_refresh(se, itm, snap);
    return true;
}

// ── Deferred materialisation + §4.1 death settlement ────────────────────────

namespace
{
    struct PendingSettle { u16 item_id; u64 netid; u32 frame; };
    xr_vector<PendingSettle> s_pending_settles;

    // Avatars whose inventory is waiting for their client object to exist.
    struct PendingMaterialize { u64 netid; u16 avatar_id; u32 deadline; };
    xr_vector<PendingMaterialize> s_pending_materialize;

    // Generous: the avatar's spawn event is processed within a frame or two,
    // but a join drain can be busy. A miss is loud, not silent.
    constexpr u32 MATERIALIZE_TIMEOUT_MS = 15000;
}

void xrr_queue_avatar_materialize(u64 netid, u16 avatar_id)
{
    for (auto& e : s_pending_materialize)
        if (e.netid == netid) { e.avatar_id = avatar_id; e.deadline = Device.dwTimeGlobal + MATERIALIZE_TIMEOUT_MS; return; }
    s_pending_materialize.push_back({ netid, avatar_id, Device.dwTimeGlobal + MATERIALIZE_TIMEOUT_MS });
    // Arm the fallback-suppression window NOW, not at materialise time: the
    // weapon-arm drain runs every tick from here on and would otherwise
    // fallback-spawn the active weapon while we are still waiting.
    s_gear_inflight[avatar_id] = Device.dwTimeGlobal + MATERIALIZE_TIMEOUT_MS + GEAR_INFLIGHT_MS;
}

void xrr_note_avatar_item_reject(u16 item_id, u16 parent_id)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host() || !mgr->is_session_active()) return;
    if (!xrr_is_player_dummy(parent_id)) return;

    // Only a DEAD avatar settles: a live peer moving its own gear is ordinary
    // possession churn, reported over ITEM_INTENT by the peer itself.
    CObject* av = g_pGameLevel ? Level().Objects.net_Find(parent_id) : nullptr;
    CEntityAlive* alive = av ? smart_cast<CEntityAlive*>(av) : nullptr;
    if (!alive || alive->g_Alive()) return;

    const u64 netid = mgr->player_dummy_netid(parent_id);
    if (!netid) return;

    s_pending_settles.push_back({ item_id, netid, Device.dwFrame });
}

void xrr_tick_possession()
{
    XrrNetManager* mgr = XrrNetManager::get();

    // ── Removes waiting on the client object's parent ───────────────────────
    drain_avatar_drops();

    // ── Deferred avatar materialisation ─────────────────────────────────────
    if (!s_pending_materialize.empty() && mgr && g_pGameLevel)
    {
        auto done = std::remove_if(s_pending_materialize.begin(), s_pending_materialize.end(),
            [mgr](const PendingMaterialize& p)
            {
                CObject* av = Level().Objects.net_Find(p.avatar_id);
                if (!av || av->getDestroy())
                {
                    if (Device.dwTimeGlobal < p.deadline) return false;   // keep waiting
                    Msg("![xrRazom][possess] materialize: avatar %u never came online — "
                        "peer keeps a cosmetic avatar this session", p.avatar_id);
                    return true;
                }
                xr_string nick = mgr->get_player_manager()->peer_nickname(p.netid);
                PeerPlayerData* pd = nick.empty() ? nullptr : mgr->peer_db().find(nick.c_str());
                if (!pd)
                {
                    Msg("![xrRazom][possess] materialize: no PeerDb entry for peer %llu — skipped", p.netid);
                    return true;
                }
                // Stage 5b's follow-up broadcast is gone (5c): every gear entity
                // is created through the two creation seams, so each one
                // announces itself as ITEM_SPAWN(parent=avatar) with the owner
                // excluded. A second bulk here would only re-tell it.
                xrr_materialize_avatar_inventory(p.netid, p.avatar_id, *pd);
                return true;
            });
        s_pending_materialize.erase(done, s_pending_materialize.end());
    }

    // ── Death settlement ────────────────────────────────────────────────────
    if (s_pending_settles.empty()) return;

    const CALifeSimulator* alife = ai().get_alife();

    auto dead = std::remove_if(s_pending_settles.begin(), s_pending_settles.end(),
        [&](const PendingSettle& p)
        {
            if (p.frame >= Device.dwFrame) return false;   // decide next frame
            if (!mgr || !alife) return true;

            // Survived the frame → genuinely looted off the corpse. Gone →
            // this was the rejoin GE_DESTROY cascade tearing the avatar down;
            // the record stays and the restore re-mints it (§4.1 case 2).
            if (!alife->objects().object(p.item_id, true))
                return true;

            xr_string nick = mgr->get_player_manager()->peer_nickname(p.netid);
            if (nick.empty()) return true;
            PeerPlayerData* pd = mgr->peer_db().find(nick.c_str());
            if (!pd) return true;

            auto it = pd->inventory.find(static_cast<u32>(p.item_id));
            if (it == pd->inventory.end()) return true;
            Msg("[xrRazom][possess] settlement: %s(%u) looted off '%s' corpse — PeerDb entry erased",
                it->second.section.c_str(), p.item_id, nick.c_str());
            pd->inventory.erase(it);
            return true;
        });
    s_pending_settles.erase(dead, s_pending_settles.end());
}

// Session ids against Device deadlines that keep advancing past it: a survivor
// is already expired next session and acts on whatever now answers to those
// recycled ids — releasing that item, or materialising an inventory into it.
void xrr_possession_clear_pending()
{
    s_pending_avatar_drops.clear();
    s_pending_materialize.clear();
    s_pending_settles.clear();
    s_gear_inflight.clear();
}
