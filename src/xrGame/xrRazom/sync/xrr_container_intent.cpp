#include "stdafx.h"
#include "pch_script.h"
#include "xrr_container_intent.h"
#include "xrr_container_sync.h"     // refresh slot, deferred box/corpse sends, deferred item props
#include "../net/xrr_item_intent_send.h"   // TAKE_GROUND on a picked-up world item
#include "xrr_entity_release.h"
#include "xrr_item_snapshot.h"
#include "xrr_item_facts.h"         // xrr_container_kind
#include "xrr_possession.h"         // transfer / promote / contention telemetry
#include "xrr_trade_sync.h"         // live-NPC take = trade buy
#include "xrr_item_facts_host.h"    // ITEM_STATE emit + container-arrival fact
#include "../net/xrr_net_manager.h"
#include "../net/xrr_net_rpc.h"
#include "../core/xrr_buf.h"
#include "../core/xrr_lua_call.h"
#include "../core/xrr_engine_bridge.h"  // xrr_on_weapon_magazine_unloaded
#include "Level.h"
#include "../../xrEngine/xr_object_list.h"
#include "Inventory_item.h"
#include "WeaponMagazined.h"
#include "entity_alive.h"
#include "GameObject.h"
#include "InventoryOwner.h"
#include "ai_object_location.h"
#include "xrServer_Objects_ALife_Items.h"

// ── Suppression map ─────────────────────────────────────────────────────────
// Items mid container-transfer: the actor's OnItemDrop bridge skips the DROP
// intent for them, and the host's container arrival hooks skip the item the
// PUT arm already moved. The 2 s window also covers a follow-up
// auto-destruction (item_money → money balance).

static xr_map<u16, u32> s_suppressed_items;  // item_id → timestamp

void xrr_suppress_if_container(u16 from_id, u16 to_id, u16 item_id)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_session_active())
        return;

    CObject* from_obj = Level().Objects.net_Find(from_id);
    CObject* to_obj   = Level().Objects.net_Find(to_id);
    if (!from_obj || !to_obj)
        return;

    if (xrr_container_kind(from_obj) != XRR_CONT_NONE || xrr_container_kind(to_obj) != XRR_CONT_NONE)
        s_suppressed_items[item_id] = Device.dwTimeGlobal;
}

bool xrr_is_container_transfer(u16 item_id)
{
    auto it = s_suppressed_items.find(item_id);
    if (it != s_suppressed_items.end())
    {
        if (Device.dwTimeGlobal - it->second < 2000)
            return true;
        s_suppressed_items.erase(it);
    }
    return false;
}

void xrr_tick_container_suppression()
{
    // Drain expired suppression entries
    if (!s_suppressed_items.empty())
    {
        const u32 now = Device.dwTimeGlobal;
        for (auto it = s_suppressed_items.begin(); it != s_suppressed_items.end(); )
        {
            if (now - it->second >= 2000)
                it = s_suppressed_items.erase(it);
            else
                ++it;
        }
    }
}

// ── Container delta broadcast ────────────────────────────────────────────────

void xrr_notify_container_move(u16 from_id, u16 to_id, u16 item_id)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_session_active())
        return;

    // Peer → host intent only: the host's own container moves are already
    // stated as ITEM_MOVE by the ownership seam, so a fanout here would be a
    // second claimant on the same fact.
    if (mgr->is_host())
        return;

    CObject* from_obj = Level().Objects.net_Find(from_id);
    CObject* to_obj   = Level().Objects.net_Find(to_id);
    if (!from_obj || !to_obj)
        return;

    // One side must be a container. Box beats corpse, `from` beats `to`.
    const u8 from_kind = static_cast<u8>(xrr_container_kind(from_obj));
    const u8 to_kind   = static_cast<u8>(xrr_container_kind(to_obj));

    u8  kind          = XRR_CONT_NONE;
    u32 container_id  = 0;
    u8  action        = 0;   // 0 = TAKE, 1 = PUT

    if      (from_kind == XRR_CONT_BOX)    { kind = XRR_CONT_BOX;    container_id = from_id; action = 0; }  // TAKE from box
    else if (to_kind   == XRR_CONT_BOX)    { kind = XRR_CONT_BOX;    container_id = to_id;   action = 1; }  // PUT into box
    else if (from_kind == XRR_CONT_CORPSE) { kind = XRR_CONT_CORPSE; container_id = from_id; action = 0; }  // TAKE from corpse
    else if (to_kind   == XRR_CONT_CORPSE) { kind = XRR_CONT_CORPSE; container_id = to_id;   action = 1; }  // PUT into corpse

    if (kind == XRR_CONT_NONE)
        return;

    const u32 host_id = container_id;   // every container class wears the host's id

    CObject* item_obj = Level().Objects.net_Find(item_id);
    if (!item_obj) return;
    CInventoryItem* itm = smart_cast<CInventoryItem*>(item_obj);
    if (!itm) return;

    // TAKE routes before the local engine events run (xrr_route_transfer_item
    // consumed it), so only PUT reaches this post-event notify.
    if (action == 0)
        return;

    XrrWriter w;
    w.w_u8(XRR_INTENT_PUT);
    w.w_u8(kind);
    w.w_u32(host_id);
    XrrItemSnapshot::from_item(itm).write(w);

    mgr->send_up_or_fanout(XrrMsgType::ITEM_INTENT, w.buf);
}

// ── Routing ─────────────────────────────────────────────────────────────────
// On a peer, an action targeting a host-owned item is an INTENT: nothing
// happens locally; the host performs the vanilla op and the answer arrives on
// the fact channel as ITEM_MOVE. The seam is CScriptGameObject::TransferItem;
// the ground-pickup twin lives below.

// Frame-coalesced TAKE intents, one batch per container: a Take-All loops
// Action_Move over every item in one frame, and a large-stash take-all must be
// ONE message. Payload is what the reader uses — id + section.
struct PendingTakeBatch
{
    u8  kind;
    u32 cont_host_id;
    xr_vector<std::pair<u16, xr_string>> items;
};
static xr_vector<PendingTakeBatch> s_pending_take_batches;

static void queue_container_take(u8 kind, u32 cont_host_id, u16 item_id, pcstr section)
{
    for (auto& b : s_pending_take_batches)
        if (b.kind == kind && b.cont_host_id == cont_host_id)
        {
            b.items.emplace_back(item_id, section);
            return;
        }
    PendingTakeBatch b;
    b.kind         = kind;
    b.cont_host_id = cont_host_id;
    b.items.emplace_back(item_id, section);
    s_pending_take_batches.push_back(std::move(b));
}

void xrr_tick_intent_takes()
{
    if (s_pending_take_batches.empty()) return;
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_session_active() || mgr->is_host())
    {
        s_pending_take_batches.clear();
        return;
    }
    for (const auto& b : s_pending_take_batches)
    {
        XrrWriter w;
        w.w_u8(XRR_INTENT_TAKE);
        w.w_u8(b.kind);
        w.w_u32(b.cont_host_id);
        w.w_u16(static_cast<u16>(b.items.size()));
        for (const auto& e : b.items)
        {
            w.w_u16(e.first);
            w.w_str(e.second.c_str());
        }
        mgr->send_up_or_fanout(XrrMsgType::ITEM_INTENT, w.buf);
        Msg("[xrRazom][route] TAKE intent: cont=%u kind=%u items=%u",
            b.cont_host_id, b.kind, static_cast<u32>(b.items.size()));
    }
    s_pending_take_batches.clear();
}

bool xrr_route_transfer_item(u16 from_id, u16 to_id, u16 item_id)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_session_active() || mgr->is_host()) return false;
    if (xrr_verb_applying()) return false;   // a verb-applied fact IS the answer
    if (!g_pGameLevel) return false;

    // Only "into MY OWN actor" routes. PUT / SELL / DROP are the peer's own
    // property leaving it (own-inventory authority), and NPC↔NPC transfers are
    // script logic both machines run for themselves.
    CObject* me = Level().CurrentEntity();
    if (!me || to_id != me->ID() || from_id == to_id) return false;

    CObject* from_obj = Level().Objects.net_Find(from_id);
    CObject* item_obj = Level().Objects.net_Find(item_id);
    CInventoryItem* itm = item_obj ? smart_cast<CInventoryItem*>(item_obj) : nullptr;
    if (!from_obj || !itm) return false;

    const u8 kind = static_cast<u8>(xrr_container_kind(from_obj));
    CEntityAlive*    ea = smart_cast<CEntityAlive*>(from_obj);
    CInventoryOwner* io = smart_cast<CInventoryOwner*>(from_obj);
    const bool live_npc = (kind == XRR_CONT_NONE) && ea && io && ea->g_Alive();
    if (kind == XRR_CONT_NONE && !live_npc) return false;   // not a host-owned source

    // Multiclick on an item already on its way out: consume, send nothing.
    if (item_obj->getDestroy()) return true;

    // In-flight guard: this id's answer has not landed, so a second intent
    // would only contend with ourselves. Consume the click.
    if (xrr_intent_inflight(item_id))
    {
        static u32 s_dup_lines = 0;
        if (s_dup_lines < 20)
        {
            ++s_dup_lines;
            Msg("[xrRazom][route] intent for %s(%u) already in flight — click dropped",
                itm->object().cNameSect().c_str(), item_id);
        }
        return true;
    }

    if (live_npc)
    {
        // Live-NPC source: a trade buy and a companion loot are the same op —
        // the host resolves the id in the NPC's inventory and transfers it into
        // our avatar. The mirror wears the host's id, so from_id IS that id.
        xrr_send_trader_buy(from_id, XrrItemSnapshot::matcher_of(itm));
    }
    else
    {
        queue_container_take(kind, from_id, item_id,
                             itm->object().cNameSect().c_str());
    }
    xrr_intent_mark_inflight(item_id);
    return true;
}

bool xrr_route_ground_pickup(u16 who_id, u16 what_id)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_session_active() || mgr->is_host()) return false;
    if (xrr_verb_applying()) return false;   // the verb's ground→owner arm
    if (!g_pGameLevel) return false;

    // Only the player's OWN pickups route — a mirror receiving a host-stated
    // ground→owner move goes through the verb, which is already exempt above.
    CObject* me = Level().CurrentEntity();
    if (!me || who_id != me->ID()) return false;

    // Free-standing, class-checked, host-shared. The peer-local classes stay
    // local: the actor's own engine-spawned system PDA (the host never had it,
    // so routing would make it unpickable) and a registry-owned mirror torch.
    CSE_Abstract* se = xrr_server_entity(what_id);
    if (!se || se->ID_Parent != u16(-1)) return false;
    if (!smart_cast<CSE_ALifeItem*>(se)) return false;
    if (mgr->mirrors().is_torch_item(what_id)) return false;
    if (CSE_ALifeItemPDA* pda = smart_cast<CSE_ALifeItemPDA*>(se))
        if (pda->m_original_owner == me->ID()) return false;

    if (xrr_intent_inflight(what_id)) return true;   // answer pending — swallow

    CObject* item_obj = Level().Objects.net_Find(what_id);
    if (!item_obj || item_obj->getDestroy()) return true;

    const Fvector& pos = item_obj->Position();
    xrr_item_intent_pickup(mgr, se->s_name.c_str(), pos.x, pos.y, pos.z,
                                static_cast<u32>(what_id));
    xrr_intent_mark_inflight(what_id);
    Msg("[xrRazom][route] TAKE_GROUND intent: %s(%u)", se->s_name.c_str(), what_id);
    return true;
}

// ── Single-item container delta (C++ fast-path) ────────────────────────────
// TAKE: transfer the named item into the taking peer's avatar.
// PUT:  transfer the avatar-held item into the container (fallback: spawn).

// Resolve the item the peer NAMED inside the container it named, by that id
// alone — never chained into a section matcher: an id the host cannot honour
// means "not my entity". Returns u16(-1); reports contention when it moved.
u16 xrr_held_item_by_id(u16 cont_id, u16 item_id, const char* section,
                        const char* channel, bool report_contention,
                        XrrItemResolve* out_cause)
{
    auto fail = [&](XrrItemResolve c) { if (out_cause) *out_cause = c; return u16(-1); };
    if (out_cause) *out_cause = XrrItemResolve::Resolved;

    if (item_id == u16(-1)) return fail(XrrItemResolve::NoEntity);

    // xrr_server_entity, not the alife registry alone: the engine's NPC bolt is a
    // real, lootable corpse item with a server entity but no registry entry, and
    // a registry-only lookup answered "never had this id".
    CSE_Abstract* se = xrr_server_entity(item_id);
    if (!se) return fail(XrrItemResolve::NoEntity);   // never had this id

    // Section first, THEN parent: an unrelated entity wearing this id is an id
    // collision, not contention, and must not be counted as one.
    if (section && *section && xr_strcmp(se->s_name.c_str(), section) != 0)
    {
        Msg("![xrRazom][possess] %s: id %u is %s here, sender says %s — id collision, ignored",
            channel, item_id, se->s_name.c_str(), section);
        return fail(XrrItemResolve::Collision);
    }

    if (se->ID_Parent != cont_id)
    {
        // The right item in the wrong place: another intent already moved it.
        // Count the loser, act on nothing — the CSE parent IS the claim.
        if (report_contention)
            xrr_note_possession_contended(channel, item_id, se->s_name.c_str(),
                                          cont_id, se->ID_Parent);
        return fail(XrrItemResolve::Contended);
    }

    CObject* obj = Level().Objects.net_Find(item_id);
    if (!obj || obj->getDestroy()) return fail(XrrItemResolve::Dead);
    return item_id;
}

void xrr_apply_container_take(u8 kind, u16 local_cont_id,
                              const xr_vector<std::pair<u16, xr_string>>& items,
                              u16 taker_avatar_id, u32 sender_conn)
{
    XrrNetManager* net = XrrNetManager::get();
    if (!net || !net->is_host())
        return;

    CObject* cont_obj = Level().Objects.net_Find(local_cont_id);
    if (!cont_obj)
    {
        Msg("[xrRazom] container_take: container not found id=%u", local_cont_id);
        return;
    }

    const bool can_move = taker_avatar_id != u16(-1);
    u32 moved = 0, contended = 0, refused = 0, divergent = 0;

    for (const auto& entry : items)
    {
        XrrItemResolve cause = XrrItemResolve::Resolved;
        const u16 id = xrr_held_item_by_id(local_cont_id, entry.first,
                                           entry.second.c_str(), "container-take",
                                           /*report_contention=*/true, &cause);
        if (id != u16(-1))
        {
            // The ownership seam states ITEM_MOVE to everyone, which under
            // routing is the taker's only confirmation. The sender predicted
            // NOTHING, so a failure here must REFUSE, never destroy. A take out
            // of a box or corpse is a take: the peer-take seam fires here too.
            if (can_move && xrr_peer_take_item(id, taker_avatar_id))
            {
                ++moved;
                continue;
            }
            ++refused;
            Msg("![xrRazom][possess] container-take: %s(%u) -> avatar %u REFUSED (%s) "
                "— nothing moved anywhere", entry.second.c_str(), id, taker_avatar_id,
                can_move ? "transfer failed" : "avatar not materialised");
            continue;
        }
        if (cause == XrrItemResolve::Contended)
        {
            ++contended;   // counted by xrr_held_item_by_id; no corrective
            continue;
        }
        ++divergent;       // NoEntity / Collision / Dead — the sender's view is wrong
    }

    // Divergence is the detector: under a reliable, ordered fact stream a peer
    // should never name an id that resolves to nothing — re-sync it once per
    // batch. Contention gets NO corrective; the winner's fact already landed.
    if (divergent && sender_conn)
    {
        Msg("![xrRazom][possess] container-take: %u divergent id(s) in cont %u — "
            "corrective snapshot", divergent, local_cont_id);
        xrr_schedule_deferred_box_send(static_cast<HSteamNetConnection>(sender_conn),
                                       local_cont_id, false, kind, false);
    }
    if (items.size() > 1 || contended || refused || divergent)
        Msg("[xrRazom][possess] container-take batch: cont=%u moved=%u contended=%u "
            "refused=%u divergent=%u", local_cont_id, moved, contended, refused,
            divergent);
    xrr_schedule_container_refresh(local_cont_id);
}

void xrr_apply_container_put(u8 kind, u16 local_cont_id,
                             const XrrItemSnapshot& snap,
                             u16 taker_avatar_id, u32 sender_conn)
{
    // Host-only: peers learn about container moves from the fact channel
    // (ITEM_MOVE / ITEM_SPAWN / ITEM_REMOVE).
    XrrNetManager* net = XrrNetManager::get();
    if (!net || !net->is_host())
        return;

    CObject* cont_obj = Level().Objects.net_Find(local_cont_id);
    if (!cont_obj)
    {
        Msg("[xrRazom] apply_container_put: container not found id=%u", local_cont_id);
        return;
    }

    // The sender's avatar may not have materialised yet: the intent is still
    // id-resolved and honoured, it just degrades to a fresh spawn.
    const bool can_move = taker_avatar_id != u16(-1);

    CGameObject* go = smart_cast<CGameObject*>(cont_obj);
    Fvector pos  = cont_obj->Position();
    u32     lvid = go ? go->ai_location().level_vertex_id() : 0;
    u16     gvid = go ? go->ai_location().game_vertex_id() : 0;

    {
        // Dedupe: a duplicate PUT for an id already in this container must not
        // reach arm 2 — the promote would find the lease consumed and fresh-mint
        // an identity-less copy. Same section + parent: refresh, don't spawn.
        if (snap.item_id != u16(-1))
            if (CSE_Abstract* held = xrr_server_entity(snap.item_id))
                if (held->ID_Parent == local_cont_id
                    && xr_strcmp(held->s_name.c_str(), snap.section.c_str()) == 0)
                {
                    xrr_defer_item_props(snap.item_id, snap, local_cont_id);
                    return;
                }

        if (snap.item_id == u16(-1))
        {
            Msg("![xrRazom][possess] container-put: %s named no id — refused, nothing spawned",
                snap.section.c_str());
            return;
        }

        {
            // Arm 1 (needs the avatar): it holds the entity → transfer it into the
            // container. Mark the id BEFORE the move: the arrival lands in
            // xrr_on_box_item_added, which would double-claim the ITEM_MOVE fact.
            if (can_move && xrr_avatar_holds_item(taker_avatar_id, snap.item_id, snap.section.c_str()))
            {
                s_suppressed_items[snap.item_id] = Device.dwTimeGlobal;
                if (xrr_transfer_item(snap.item_id, local_cont_id, nullptr, &snap,
                                      u32(-1), u16(-1), sender_conn))
                    return;
                Msg("![xrRazom][possess] container-put: %s(%u) avatar %u -> container %u FAILED "
                    "— nothing moved anywhere", snap.section.c_str(), snap.item_id,
                    taker_avatar_id, local_cont_id);
                s_suppressed_items.erase(snap.item_id);
            }
            else
            {
                // The sender's view of the box is wrong too: correct it like a
                // divergent take.
                if (xrr_retire_phantom_intent(snap.item_id, snap.section.c_str(), sender_conn,
                                              "container-put"))
                {
                    if (sender_conn)
                        xrr_schedule_deferred_box_send(static_cast<HSteamNetConnection>(sender_conn),
                                                       local_cont_id, false, kind, false);
                    return;
                }
                // Arm 2: no entity behind the id — the peer minted this item
                // itself from its lease pool (bolt, craft, unload spill). Promote
                // the reservation into a real entity, parented to the container.
                CSE_Abstract* se = xrr_promote_leased_id(snap.item_id, snap, pos, lvid, gvid,
                                                         local_cont_id);
                if (se)
                {
                    xrr_defer_item_props(se->ID, snap, local_cont_id);
                    s_suppressed_items[se->ID] = Device.dwTimeGlobal;
                    return;
                }
                // Refused inside (loud): the sender keeps its copy, the box gets
                // nothing — never a fresh spawn under a number the peer can't reach.
            }
        }
    }
}

// ── Container addon detach (ITEM_INTENT DETACH_ADDON) ───────────────────────

void xrr_send_container_detach_addon(u16 cont_local_id, u16 wpn_local_id, u8 typ)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_session_active() || mgr->is_host())
        return;

    CObject* cont_obj = Level().Objects.net_Find(cont_local_id);
    const u8 kind = cont_obj ? static_cast<u8>(xrr_container_kind(cont_obj)) : u8(XRR_CONT_NONE);
    if (kind == XRR_CONT_NONE)
    {
        Msg("[xrRazom] container_detach: id=%u is not a container", cont_local_id);
        return;
    }

    CObject* wpn_obj = Level().Objects.net_Find(wpn_local_id);
    CInventoryItem* itm = wpn_obj ? smart_cast<CInventoryItem*>(wpn_obj) : nullptr;
    if (!itm)
        return;

    // Multiclick guard: drop repeats on an object already on its way out.
    if (wpn_obj->getDestroy())
        return;

    XrrWriter w;
    w.w_u8(XRR_INTENT_DETACH_ADDON);
    w.w_u8(kind);
    w.w_u32(cont_local_id);
    w.w_u8(typ);
    XrrItemSnapshot::matcher_of(itm).write(w);
    mgr->send_up_or_fanout(XrrMsgType::ITEM_INTENT, w.buf);

    // No optimistic local removal: the host answers per item —
    // ITEM_STATE(ADDON_STATE) in place, or ITEM_REMOVE + ITEM_SPAWN for a section
    // swap — so destroying here would destroy the entity the answer is about.
    xrr_schedule_container_refresh(cont_local_id);
}

// ── Container-held field report (ITEM_INTENT CONTAINER_MUTATE) ──────────────

void xrr_send_container_mutate(u16 cont_id, u16 item_id, u16 mask)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_session_active() || mgr->is_host())
        return;

    CObject* cont_obj = Level().Objects.net_Find(cont_id);
    const u8 kind = cont_obj ? static_cast<u8>(xrr_container_kind(cont_obj)) : u8(XRR_CONT_NONE);
    if (kind == XRR_CONT_NONE)
    {
        Msg("[xrRazom] container_mutate: id=%u is not a container", cont_id);
        return;
    }

    CObject* obj = Level().Objects.net_Find(item_id);
    CInventoryItem* itm = obj ? smart_cast<CInventoryItem*>(obj) : nullptr;
    if (!itm || obj->getDestroy())
        return;

    XrrWriter w;
    w.w_u8(XRR_INTENT_CONTAINER_MUTATE);
    w.w_u8(kind);
    w.w_u32(cont_id);
    w.w_u16(item_id);
    w.w_u16(mask);
    // se_object capture runs Lua — gated on the mask naming it.
    xrr_write_inv_fields(w, mask,
        XrrItemSnapshot::from_item(itm, /*with_se_data=*/(mask & INV_F_SE_DATA) != 0));
    mgr->send_up_or_fanout(XrrMsgType::ITEM_INTENT, w.buf);
}

void xrr_host_container_detach_addon(lua_State* L, HSteamNetConnection sender,
                                     u8 kind, u16 cont_id,
                                     u8 typ, const XrrItemSnapshot& snap)
{
    CObject* cont_obj = Level().Objects.net_Find(cont_id);
    if (!cont_obj)
    {
        Msg("[xrRazom] container_detach: container not found id=%u", cont_id);
        return;
    }

    // The peer mutates nothing locally, so a resolve failure splits: contention
    // gets nothing (the mover's fact converges the peer), a genuinely
    // unresolvable id is divergence and earns a deferred corrective snapshot.
    XrrItemResolve cause = XrrItemResolve::Resolved;
    const u16 wpn_id = xrr_held_item_by_id(cont_id, snap.item_id, snap.section.c_str(),
                                           "container-detach",
                                           /*report_contention=*/true, &cause);
    static const char* const typ_names[] = { "scope", "sil", "gl" };

    if (wpn_id == u16(-1) || typ > 2)
    {
        if (cause == XrrItemResolve::Contended && typ <= 2)
        {
            Msg("[xrRazom] container_detach: [%s] id=%u already moved — contention, "
                "no corrective", snap.section.c_str(), snap.item_id);
            return;
        }
        Msg("![xrRazom] container_detach: no match for [%s] typ=%u in id=%u — divergence, "
            "corrective send", snap.section.c_str(), typ, cont_id);
        xrr_schedule_deferred_box_send(sender, cont_id, false, kind, false);
        return;
    }

    lua_pushnumber(L, wpn_id);
    lua_pushstring(L, typ_names[typ]);
    if (!xrr_lua_call_safe(L, "xrr_host_on_container_detach", 2))
    {
        Msg("[xrRazom] container_detach: xrr_host_on_container_detach missing/failed");
        xrr_schedule_deferred_box_send(sender, cont_id, false, kind, false);
        return;
    }

    // The detach is told as facts: an in-place detach keeps the weapon's id →
    // ITEM_STATE here; a section swap (menu_scope) rides the creation seam as a
    // clone + addon. KNOWN DEFECT: the swap's destroy of the OLD weapon emits
    // nothing, so a third machine keeps it until it reopens the container.
    xrr_broadcast_item_state(wpn_id, INV_F_ADDON_STATE | INV_F_CONDITION);

    // Still the only thing covering the swap-destroy on a corpse, which has no
    // ITEM_REMOVE of its own.
    if (kind != 0)
        xrr_schedule_corpse_broadcast(cont_id);

    // The host's own open container UI: this mutation never crossed it, so
    // without a refresh it keeps showing the stale scoped weapon until reopen.
    xrr_schedule_container_refresh(cont_id);
}

// ── Container weapon unload (ITEM_INTENT UNLOAD) ────────────────────────────

void xrr_send_container_unload(u16 cont_local_id, u16 wpn_local_id)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_session_active() || mgr->is_host())
        return;

    CObject* cont_obj = Level().Objects.net_Find(cont_local_id);
    const u8 kind = cont_obj ? static_cast<u8>(xrr_container_kind(cont_obj)) : u8(XRR_CONT_NONE);
    if (kind == XRR_CONT_NONE)
    {
        Msg("[xrRazom] container_unload: id=%u is not a container", cont_local_id);
        return;
    }

    CObject* wpn_obj = Level().Objects.net_Find(wpn_local_id);
    CInventoryItem*   itm = wpn_obj ? smart_cast<CInventoryItem*>(wpn_obj) : nullptr;
    CWeaponMagazined* wm  = wpn_obj ? smart_cast<CWeaponMagazined*>(wpn_obj) : nullptr;
    if (!itm || !wm)
        return;
    if (wpn_obj->getDestroy())
        return;
    if (wm->GetAmmoElapsed() <= 0)
        return;   // already empty — nothing to forward

    XrrWriter w;
    w.w_u8(XRR_INTENT_UNLOAD);
    w.w_u8(kind);
    w.w_u32(cont_local_id);
    XrrItemSnapshot::matcher_of(itm).write(w);   // pre-unload snapshot for matching
    mgr->send_up_or_fanout(XrrMsgType::ITEM_INTENT, w.buf);

    // No optimistic local unload: the host runs the authoritative one, and the
    // emptied magazine arrives as ITEM_STATE (whose apply refreshes the open
    // panel) with the spilled ammo as creation facts.
}

// The script-thunk twin of xrr_route_transfer_item. The thunk is the one place
// every unload passes: the inventory UI's Action_Unload, and the mods that call
// CScriptGameObject::UnloadMagazine directly — seventeen sites in the GAMMA
// merge, Autolooter and WPO among them.
//
// True even when nothing was sent: a weapon in a live NPC's inventory is
// host-owned but has no container channel, and the peer must not unload it
// locally either way.
//
// ⚠ This routes the unload, not whatever the caller wanted it for. WPO's
// field-strip unloads and THEN mints the stripped parts into the peer's own
// actor, which the create gate passes because the parent is id 0 — a dupe this
// seam cannot see. That operation is routed separately, in xrr_patch_wpo.script.
// A caller that pairs the unload with any other host-owned mutation needs the
// same treatment: routing a sub-step never makes the operation around it safe.
// A weapon on the ground: a free-standing item's rounds have no peer voice, so
// the host empties its copy and states the count. The rounds are the requester's
// to mint, as Dot Marks' unload-and-take does before the unload.
static void send_ground_unload(CGameObject* wpn)
{
    XrrNetManager* mgr = XrrNetManager::get();
    CInventoryItem*   itm = smart_cast<CInventoryItem*>(wpn);
    CWeaponMagazined* wm  = smart_cast<CWeaponMagazined*>(wpn);
    if (!mgr || !itm || !wm || wpn->getDestroy() || wm->GetAmmoElapsed() <= 0) return;

    XrrWriter w;
    w.w_u8(XRR_INTENT_UNLOAD);
    w.w_u8(XRR_CONT_GROUND);
    w.w_u32(wpn->ID());
    XrrItemSnapshot::matcher_of(itm).write(w);
    mgr->send_up_or_fanout(XrrMsgType::ITEM_INTENT, w.buf);
}

bool xrr_route_weapon_unload(CGameObject* wpn)
{
    if (!wpn) return false;
    const u16 id = u16(wpn->ID());

    CObject* parent = wpn->H_Parent();
    if (!parent)
    {
        XrrNetManager* mgr = XrrNetManager::get();
        if (!mgr || !mgr->is_session_active() || mgr->is_host()) return false;
        if (!xrr_item_rides_world_channel(xrr_server_entity(id))) return false;
        send_ground_unload(wpn);
        Msg("[xrRazom][route] UNLOAD intent: weapon=%u on the ground", id);
        return true;
    }

    if (!xrr_is_host_owned_entity(id)) return false;   // host, solo, own inventory

    // Only a box or corpse has an unload channel; a live NPC's weapon is
    // refused here, silently, rather than sent for the sender to refuse.
    if (xrr_container_kind(parent) != XRR_CONT_NONE)
        xrr_send_container_unload(u16(parent->ID()), id);

    static u32 s_last_ms = 0;
    if (Device.dwTimeGlobal - s_last_ms >= 1000)
    {
        s_last_ms = Device.dwTimeGlobal;
        Msg("[xrRazom][route] UNLOAD intent: weapon=%u (script thunk)", id);
    }
    return true;
}

void xrr_host_container_unload(HSteamNetConnection sender, u8 kind, u16 cont_id,
                               const XrrItemSnapshot& snap)
{
    if (kind == XRR_CONT_GROUND)
    {
        CObject* o = Level().Objects.net_Find(cont_id);
        CWeaponMagazined* wm = smart_cast<CWeaponMagazined*>(o);
        if (!wm || wm->H_Parent())
        {
            Msg("[xrRazom] ground_unload: id=%u is not a weapon on the ground here", cont_id);
            return;
        }
        Msg("[xrRazom] ground_unload: [%s] id=%u ammo=%d", snap.section.c_str(), cont_id,
            wm->GetAmmoElapsed());
        // Discard, never spawn: SpawnAmmo parents the rounds to a holder this
        // weapon has not got.
        wm->UnloadMagazine(false);
        xrr_on_weapon_magazine_unloaded(wm);
        return;
    }

    CObject* cont_obj = Level().Objects.net_Find(cont_id);
    if (!cont_obj)
    {
        Msg("[xrRazom] container_unload: container not found id=%u", cont_id);
        return;
    }

    // Id only (see the detach path). The peer mutates nothing locally, so:
    // contention → nothing, divergence → corrective.
    XrrItemResolve cause = XrrItemResolve::Resolved;
    const u16 wpn_id = xrr_held_item_by_id(cont_id, snap.item_id, snap.section.c_str(),
                                           "container-unload",
                                           /*report_contention=*/true, &cause);
    CObject* wpn_obj = (wpn_id != u16(-1)) ? Level().Objects.net_Find(wpn_id) : nullptr;
    CWeaponMagazined* wm = wpn_obj ? smart_cast<CWeaponMagazined*>(wpn_obj) : nullptr;
    if (!wm)
    {
        if (wpn_id == u16(-1) && cause == XrrItemResolve::Contended)
        {
            Msg("[xrRazom] container_unload: [%s] id=%u already moved — contention, "
                "no corrective", snap.section.c_str(), snap.item_id);
            return;
        }
        Msg("![xrRazom] container_unload: no match for [%s] in id=%u — divergence, "
            "corrective send", snap.section.c_str(), cont_id);
        xrr_schedule_deferred_box_send(sender, cont_id, false, kind, false);
        return;
    }

    Msg("[xrRazom] container_unload: [%s] id=%u ammo=%d in cont=%u",
        snap.section.c_str(), wpn_id, wm->GetAmmoElapsed(), cont_id);
    wm->UnloadMagazine(true);   // ammo lands in the container

    // Same seam as a host-UI unload: the spilled rounds either create a new box
    // (creation seam) or MERGE into an existing one, which fires no engine event
    // at all — hence the blanket ITEM_STATE over the container's ammo.
    xrr_on_weapon_magazine_unloaded(wm);

    // Refresh the host's own open container UI (same as the detach path).
    xrr_schedule_container_refresh(cont_id);
}

// ── Container-item disassembly — see the header ─────────────────────────────

void xrr_send_container_disassemble(u16 cont_local_id, u16 item_local_id,
                                    pcstr tool_section)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_session_active() || mgr->is_host())
        return;

    CObject* cont_obj = Level().Objects.net_Find(cont_local_id);
    const u8 kind = cont_obj ? static_cast<u8>(xrr_container_kind(cont_obj)) : u8(XRR_CONT_NONE);
    if (kind == XRR_CONT_NONE)
    {
        Msg("[xrRazom] container_disassemble: id=%u is not a container", cont_local_id);
        return;
    }

    CObject* item_obj = Level().Objects.net_Find(item_local_id);
    CInventoryItem* itm = item_obj ? smart_cast<CInventoryItem*>(item_obj) : nullptr;
    if (!itm || item_obj->getDestroy())
        return;
    if (xrr_intent_inflight(item_local_id))
        return;   // answer pending (a take, or a previous disassemble) — swallow

    XrrWriter w;
    w.w_u8(XRR_INTENT_DISASSEMBLE);
    w.w_u8(kind);
    w.w_u32(cont_local_id);
    w.w_u16(item_local_id);
    w.w_str(itm->object().cNameSect().c_str());
    w.w_str(tool_section ? tool_section : "");
    mgr->send_up_or_fanout(XrrMsgType::ITEM_INTENT, w.buf);

    xrr_intent_mark_inflight(item_local_id);
    Msg("[xrRazom][route] DISASSEMBLE intent: %s(%u) in cont=%u tool=%s",
        itm->object().cNameSect().c_str(), item_local_id, cont_local_id,
        tool_section ? tool_section : "<none>");
}

void xrr_host_container_disassemble(lua_State* L, HSteamNetConnection sender,
                                    u8 kind, u16 cont_id, u16 item_id,
                                    pcstr section, pcstr tool_section,
                                    u16 avatar_id)
{
    CObject* cont_obj = Level().Objects.net_Find(cont_id);
    if (!cont_obj)
    {
        Msg("[xrRazom] container_disassemble: container not found id=%u", cont_id);
        return;
    }

    // The peer mutated only its OWN tool (deliberately optimistic), so:
    // contention → nothing (it lost one tool-use), divergence → corrective.
    XrrItemResolve cause = XrrItemResolve::Resolved;
    const u16 obj_id = xrr_held_item_by_id(cont_id, item_id, section,
                                           "container-disassemble",
                                           /*report_contention=*/true, &cause);
    if (obj_id == u16(-1))
    {
        if (cause == XrrItemResolve::Contended)
        {
            Msg("[xrRazom] container_disassemble: [%s] id=%u already moved — contention, "
                "no corrective (the sender spent a tool use)", section, item_id);
            return;
        }
        Msg("![xrRazom] container_disassemble: no match for [%s] id=%u in cont=%u — "
            "divergence, corrective send", section, item_id, cont_id);
        xrr_schedule_deferred_box_send(sender, cont_id, false, kind, false);
        return;
    }

    // The Lua executor bypasses func_disassembly (its Alt-warning gate would
    // silently veto a remote request on the HOST's own MCM), resolves the tool
    // in the avatar and suppresses the host-side news / fx / statistic.
    lua_pushnumber(L, obj_id);
    lua_pushstring(L, tool_section ? tool_section : "");
    lua_pushnumber(L, avatar_id);
    if (!xrr_lua_call_safe(L, "xrr_host_on_container_disassemble", 3))
    {
        Msg("![xrRazom] container_disassemble: xrr_host_on_container_disassemble "
            "missing/failed — corrective send");
        xrr_schedule_deferred_box_send(sender, cont_id, false, kind, false);
        return;
    }

    // Parts spawn into the container on vanilla's part timer, forced to delay 0
    // for remote runs. 1000 ms covers that time event plus materialisation — a
    // refresh firing before the parts exist makes the host reopen the panel.
    xrr_schedule_container_refresh(cont_id, 1000);
}

// ── Host-side container ARRIVAL hooks ───────────────────────────────────────

void xrr_on_box_item_added(u16 box_id, u16 item_id)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host() || !mgr->is_session_active()) return;

    // Not channel arbitration: the container PUT arm both performs the
    // transfer/spawn AND receives this hook, so without it arrivals double.
    if (xrr_is_container_transfer(item_id)) return;

    xrr_on_container_item_arrived(box_id, item_id);
}

// The box hook's twin on CAI_Stalker::OnEvent GE_OWNERSHIP_TAKE. Corpses only:
// a LIVE stalker's inventory is CONTAINER_SNAPSHOT(kind=Npc)'s business, and
// per-item facts for every NPC pickup would be noise no mirror can use.
void xrr_on_npc_item_added(u16 npc_id, u16 item_id)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host() || !mgr->is_session_active()) return;
    if (!g_pGameLevel) return;

    CObject* owner = Level().Objects.net_Find(npc_id);
    if (!owner || xrr_container_kind(owner) != XRR_CONT_CORPSE) return;   // corpses only

    if (xrr_is_container_transfer(item_id)) return;         // same guard as the box

    xrr_on_container_item_arrived(npc_id, item_id);
}
