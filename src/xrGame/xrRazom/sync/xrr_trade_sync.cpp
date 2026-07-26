#include "stdafx.h"
#include "pch_script.h"
#include "xrr_trade_sync.h"
#include "xrr_item_snapshot.h"
#include "xrr_npc_lock.h"
#include "xrr_container_sync.h"
#include "../ai/xrr_ai_broadcast.h"   // XRR_BULK_CHUNK_BYTES
#include "../net/xrr_net_manager.h"
#include "../core/xrr_buf.h"
#include "../core/xrr_lua_call.h"
#include "Level.h"
#include "../../xrEngine/xr_object_list.h"
#include "Inventory_item.h"
#include "InventoryOwner.h"
#include "Inventory.h"
#include "GameObject.h"
#include "ai_space.h"
#include "alife_simulator.h"
#include "alife_object_registry.h"
#include "ai_object_location.h"
#include "UIGameSP.h"
#include "ui/UIActorMenu.h"
#include "Actor.h"
#include "ActorCondition.h"
#include "script_engine.h"
#include "xrr_possession.h"          // xrr_transfer_item / promote / contention telemetry
#include "xrr_mirror_map.h"          // adopt-by-id + fallback record (Wave 2 Stage 4)
#include "xrServer_Objects_ALife.h"  // CSE_Abstract::ID_Parent
#include <algorithm>
#include <unordered_map>

// ── Open-pending flag ───────────────────────────────────────────────────────
static bool s_trade_open_pending = false;
static bool s_stock_pending      = false;
static xr_set<u32> s_synced_traders;

// Peer: when the last TRADER_STOCK request went out; gates re-requests while a
// response is in flight (see xrr_trade_request_stock_if_needed).
static u32 s_stock_request_sent_ms = 0;
static constexpr u32 STOCK_REQUEST_RETRY_MS = 5000;

// Peer: host_id → time of the last full-stock reconcile. A second
// TRADER_STOCK_RESP inside this window is NOT reconciled: the first
// reconcile's spawns are still materializing (alife create lags CInventory by
// frames), so a re-reconcile can't see them and would spawn the whole stock
// again. Deltas keep the stock current; a genuine re-sync is never this close.
static xr_map<u32, u32> s_last_stock_reconcile;
static constexpr u32 STOCK_RECONCILE_COOLDOWN_MS = 3000;

void xrr_trade_set_open_pending(bool v)  { s_trade_open_pending = v; }
bool xrr_trade_is_open_pending()         { return s_trade_open_pending; }
void xrr_trade_set_stock_pending(bool v) { s_stock_pending = v; }
bool xrr_trade_is_stock_pending()        { return s_stock_pending; }
bool xrr_trade_is_synced(u32 host_id)    { return s_synced_traders.count(host_id) > 0; }

// ── Pending trader stock (for mirror NPCs that spawn after stock message) ───

struct PendingTraderStock
{
    u32                        host_id;
    u32                        money;
    xr_string                  cfg;      // trader's trade cfg path ("" = none sent)
    xr_vector<XrrItemSnapshot> items;
};

static xr_vector<PendingTraderStock> s_pending_stocks;

// ── Deferred trade UI open ──────────────────────────────────────────────────
static constexpr u32 TRADE_OPEN_DELAY_MS = 500;
static u16 s_pending_trade_npc   = u16(-1);
static u32 s_pending_trade_time  = 0;

void xrr_schedule_trade_open(u16 local_npc_id)
{
    s_pending_trade_npc  = local_npc_id;
    s_pending_trade_time = Device.dwTimeGlobal + TRADE_OPEN_DELAY_MS;
}

void xrr_tick_trade_open()
{
    if (s_pending_trade_npc == u16(-1)) return;
    if (Device.dwTimeGlobal < s_pending_trade_time) return;

    u16 npc_id = s_pending_trade_npc;
    s_pending_trade_npc = u16(-1);

    if (!g_pGameLevel) return;

    CObject* obj = Level().Objects.net_Find(npc_id);
    if (!obj) return;

    CInventoryOwner* npc_owner = smart_cast<CInventoryOwner*>(obj);
    if (!npc_owner) return;

    CActor* actor = smart_cast<CActor*>(Level().CurrentEntity());
    if (!actor) return;

    CInventoryOwner* actor_owner = smart_cast<CInventoryOwner*>(actor);
    if (!actor_owner) return;

    CUIGameSP* game_sp = smart_cast<CUIGameSP*>(CurrentGameUI());
    if (!game_sp) return;

    Msg("[xrRazom] xrr_tick_trade_open: opening trade UI for npc=%u", npc_id);
    s_trade_open_pending = true;
    game_sp->StartTrade(actor_owner, npc_owner);
    s_trade_open_pending = false;
}

// ── Host: send trader stock ─────────────────────────────────────────────────

// Defined with the restock machinery below (it owns the recipient table).
static void xrr_trade_note_stock_recipient(u16 npc_id, HSteamNetConnection peer);

void xrr_send_trader_stock(HSteamNetConnection peer, u32 npc_host_id, bool corrective)
{
    if (!g_pGameLevel) return;

    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host()) return;

    CObject* obj = Level().Objects.net_Find(static_cast<u16>(npc_host_id));
    if (!obj)
    {
        Msg("![xrRazom] send_trader_stock: NPC not found id=%u", npc_host_id);
        return;
    }

    CInventoryOwner* owner = smart_cast<CInventoryOwner*>(obj);
    if (!owner)
    {
        Msg("![xrRazom] send_trader_stock: not CInventoryOwner id=%u", npc_host_id);
        return;
    }

    // Chunked emit (XRR_BULK_CHUNK_BYTES flush) — a big trader stock in one
    // buffer is the same 16KB class as CONTAINER_CONTENTS. Wire per chunk:
    // [npc_host_id:u32][money:u32][cfg:str][flags:u8 bit0=last bit1=corrective]
    // [count:u16][snapshots].
    // Receiver accumulates until the last-chunk flag (reconcile is destructive
    // and needs the complete set) — see xrr_receive_trader_stock.
    const u32 money = owner->get_money();

    // The trader's live trade cfg path (items\trade\*.ltx, proto 50). The peer
    // applies it to its mirror before pricing: mirrors never run xr_logic, so
    // without this their trade profile falls back to trade_generic.ltx — wrong
    // buy-category gates AND wrong prices (e.g. barman buy discount 0.35 vs
    // generic 0.1). Empty when the host's trade_manager has no entry yet — the
    // peer then keeps its local fallback.
    xr_string cfg;
    if (lua_State* L = mgr->lua_state())
    {
        lua_getglobal(L, "xrr_get_trader_cfg");
        if (lua_isfunction(L, -1))
        {
            lua_pushnumber(L, npc_host_id);
            if (xrr_lua_pcall(L, 1, 1, "xrr_get_trader_cfg"))
            {
                if (lua_isstring(L, -1))
                    cfg = lua_tostring(L, -1);
                lua_pop(L, 1);
            }
        }
        else
            lua_pop(L, 1);
    }

    XrrWriter w;
    u16 chunk_count = 0;
    u32 total = 0;
    u32 chunks = 0;
    size_t flags_pos = 0, count_pos = 0;

    auto begin_chunk = [&]() {
        w.buf.clear();
        w.w_u32(npc_host_id);
        w.w_u32(money);
        w.w_str(cfg.c_str());
        flags_pos = w.buf.size();
        w.w_u8(0);              // flags placeholder (bit0 = last chunk)
        count_pos = w.buf.size();
        w.w_u16(0);             // count placeholder
        chunk_count = 0;
    };
    auto flush_chunk = [&](bool last) {
        if (last)
            w.buf[flags_pos] |= 0x01;
        if (corrective)
            w.buf[flags_pos] |= 0x02;
        memcpy(&w.buf[count_pos], &chunk_count, sizeof(u16));
        mgr->send_rpc_to_conn(peer, XrrMsgType::TRADER_STOCK_RESP, w.buf);
        ++chunks;
    };

    // RUCK only — the trade UI (ui_inventory.script ParseInventory → iterate_ruck)
    // lists exactly the trader's ruck; slotted (equipped/personal) weapons and
    // belt items are not tradeable and must not reach the peer as stock. The
    // mirror's own equipped weapon is managed by the mirror-weapon stream, not
    // by trade sync.
    begin_chunk();
    for (PIItem item : owner->inventory().m_ruck)
    {
        if (!item || item->IsInvalid()) continue;  // skip getDestroy / drop-in-progress
        if (w.buf.size() > XRR_BULK_CHUNK_BYTES - 256)
        {
            flush_chunk(false);
            begin_chunk();
        }
        XrrItemSnapshot::from_item(item).write(w);
        ++chunk_count;
        ++total;
    }
    flush_chunk(true);

    // Remember who holds a mirror of this trader's stock: a restock replaces it
    // wholesale and has to reach exactly these peers (see xrr_tick_restock_diffs).
    xrr_trade_note_stock_recipient(static_cast<u16>(npc_host_id), peer);

    Msg("[xrRazom] send_trader_stock: npc=%u items=%u chunks=%u%s", npc_host_id, total, chunks,
        corrective ? " (corrective)" : "");
}

// "Same item" condition tolerances. Two deliberately DIFFERENT values — kept
// as-is by decision (2026-07-02): unifying would change matching at the
// boundary. MATCH = live-object match for delta/buy (find_tradable_item);
// STOCK = cached peer-side stock bookkeeping (TRADER_DELTA remove).
static constexpr float XRR_TRADE_COND_TOL_MATCH = 0.01f;
static constexpr float XRR_TRADE_COND_TOL_STOCK = 0.02f;

// Defensive slot teardown before destruction — shared by the single-item and
// bulk destroy paths. A freed-but-still-slotted weapon is a UAF for the AI
// best-weapon evaluator (ffGetTheBestWeapon -> ItemFromSlot ->
// GetSuitableAmmoTotal on freed memory); the manual container filters only
// scrub m_all/m_ruck/m_belt, never m_slots. DropItem is the engine's own slot
// teardown (nulls m_slots[CurrSlot()] + removes from m_all + m_pInventory).
static void drop_slot_before_destroy(CInventoryOwner* owner, CObject* obj)
{
    CInventoryItem* inv = smart_cast<CInventoryItem*>(obj);
    if (inv && inv->m_pInventory == &owner->inventory()
            && inv->CurrPlace() == eItemPlaceSlot   // DropItem switch needs this (NODEFAULT)
            && owner->inventory().InSlot(inv))
        owner->inventory().DropItem(&inv->object(), true, true);   // CGameObject*, not raw CObject*
}

// ── Single-item detach + destroy ────────────────────────────────────────────
// Removes one item from the owner's inventory containers + parent BEFORE
// queueing its (async) destruction. Without the synchronous detach the item
// lingers in m_all until the engine processes GE_DESTROY a frame later, so a
// second same-section delta/buy re-selects the same physical object and tears
// it down twice → orphan-path crash. Mirrors reconcile_trader_inventory's
// detach loop for the single-item case.
static void detach_and_destroy_item(CInventoryOwner* owner, PIItem item)
{
    if (!item) return;
    CObject* obj  = &item->object();
    const u16 id  = obj->ID();

    // Never strip the active slot out from under the engine — clear it first.
    if (PIItem active = owner->inventory().ActiveItem())
        if (active->object().ID() == id)
            owner->inventory().SetActiveSlot(NO_ACTIVE_SLOT);

    drop_slot_before_destroy(owner, obj);

    auto filter = [id](TIItemContainer& c) {
        c.erase(std::remove_if(c.begin(), c.end(), [id](PIItem it) {
            return it && it->object().ID() == id;
        }), c.end());
    };
    filter(owner->inventory().m_all);
    filter(owner->inventory().m_ruck);
    filter(owner->inventory().m_belt);

    if (CInventoryItem* inv = smart_cast<CInventoryItem*>(obj))
        inv->m_pInventory = NULL;
    if (obj->H_Parent())
        obj->H_SetParent(NULL, true);

    xrr_force_destroy_object(id);
}

// True when `item_id`'s SERVER entity is still parented to `owner_id`.
//
// Wave 2 Stage 4: a bought item is transferred out of the trader now, not
// destroyed, so `getDestroy()` stops being the "already gone" signal —
// Process_event_reject rewrites ID_Parent inline (xrServer_process_event_reject
// .cpp:76, CLevel::Send → Server->OnMessage, Level_network.cpp:308) while
// CInventory::DropItem only erases m_all when the broadcast event drains, and a
// multi-item buy is handled in ONE dispatch drain. Deferred-state seam #5, the
// same correction find_matching_container_item needed in Stage 3.
// It also covers the legacy destroy arm strictly better than getDestroy() did:
// xrr_force_destroy_object's GE_DESTROY is processed inline, so the CSE is
// already gone and this returns false.
static bool cse_child_of(u16 item_id, u16 owner_id)
{
    const CALifeSimulator* alife = ai().get_alife();
    CSE_Abstract* se = alife ? alife->objects().object(item_id, true) : nullptr;
    return se && se->ID_Parent == owner_id;
}

// Find the first live item still parented to `owner_id` whose section +
// condition match the snapshot. Stage 4 demotes it to the fallback behind an
// item_id of 0xFFFF ("identity not shared for this item"); it is never chained
// behind a named id (Stage 2's rule).
static PIItem find_tradable_item(CInventoryOwner* owner, u16 owner_id,
                                 const XrrItemSnapshot& snap)
{
    for (PIItem item : owner->inventory().m_all)
    {
        if (!item) continue;
        CObject& io = item->object();
        if (io.getDestroy()) continue;
        if (!cse_child_of(static_cast<u16>(io.ID()), owner_id)) continue;
        if (xr_strcmp(io.cNameSect().c_str(), snap.section.c_str()) != 0) continue;
        if (_abs(item->GetCondition() - snap.condition) > XRR_TRADE_COND_TOL_MATCH) continue;
        return item;
    }
    return nullptr;
}

// Stage 4 primary resolve: the item the sender NAMED, inside the trader it
// named. Answered by that id alone — never chained into the section matcher
// (a named id the host cannot honour means "not my entity", not "find something
// similar"). Reports the contention when the entity exists but already moved.
// Mirrors container_item_by_id (xrr_container_sync.cpp) exactly, including the
// section-before-parent order: an unrelated entity wearing this id is an id
// collision, not contention, and counting it as contention would poison the
// number Stage 6 is meant to be built against.
static u16 npc_item_by_id(u16 npc_id, u16 item_id, const char* section,
                          const char* channel, bool report_contention)
{
    if (item_id == u16(-1)) return u16(-1);

    const CALifeSimulator* alife = ai().get_alife();
    CSE_Abstract* se = alife ? alife->objects().object(item_id, true) : nullptr;
    if (!se) return u16(-1);                       // never had this id

    if (section && *section && xr_strcmp(se->s_name.c_str(), section) != 0)
    {
        Msg("![xrRazom][possess] %s: id %u is %s here, sender says %s — id collision, ignored",
            channel, item_id, se->s_name.c_str(), section);
        return u16(-1);
    }

    if (se->ID_Parent != npc_id)
    {
        if (report_contention)
            xrr_note_possession_contended(channel, item_id, se->s_name.c_str(),
                                          npc_id, se->ID_Parent);
        return u16(-1);
    }

    CObject* obj = Level().Objects.net_Find(item_id);
    if (!obj || obj->getDestroy()) return u16(-1);
    return item_id;
}

// ── Reconciliation helper ───────────────────────────────────────────────────

static void reconcile_trader_inventory(CInventoryOwner* owner, CObject* cont_obj,
                                       xr_vector<XrrItemSnapshot>& host_items,
                                       u32 trader_money, u16 local_id)
{
    // Wave 2 Stage 4 — id-keyed, three passes, same shape as
    // xrr_reconcile_container. Only destroy excess and spawn shortfall; keep
    // matching items in place, which is what avoids the massive entity churn on
    // a ChangeLevel reconnect where the peer already holds the trader's stock.
    //
    // 1. Build the peer index. MATCHING scans m_all, but the SURPLUS RELEASE is
    //    restricted to m_ruck: the host list is ruck-only (see
    //    xrr_send_trader_stock), and slotted items — the mirror's equipped
    //    weapon, owned by the mirror-weapon stream — are outside trade-sync
    //    scope and must never be destroyed here. Matching has to see them
    //    anyway: the join ALIFE_NPC_INVENTORY spawns the trader's items with the
    //    host's ids and CInventory::Take auto-places them, so a stock item the
    //    host holds in its ruck can legitimately sit in the mirror's slot. A
    //    ruck-only index would miss it, and pass 3 would then try to spawn a
    //    duplicate at an id that is already taken.
    xr_map<u16, xr_string> peer_sec;    // every live inventory item: id → section
    xr_set<u16>            ruck_ids;    // the subset trade sync owns
    for (PIItem item : owner->inventory().m_all)
    {
        if (!item || item->IsInvalid()) continue;   // skip getDestroy / drop-in-progress
        peer_sec[static_cast<u16>(item->object().ID())] = item->object().cNameSect().c_str();
    }
    for (PIItem item : owner->inventory().m_ruck)
    {
        if (!item || item->IsInvalid()) continue;
        ruck_ids.insert(static_cast<u16>(item->object().ID()));
    }

    u32 kept = 0, spawned = 0, spawn_fail = 0, fuzzy = 0, adopt_fail = 0, slotted = 0;

    // 2. Pass 1 — pair by SHARED id (identity, or a fallback mirror the map
    //    translates). This is what makes a stock of twenty identical ammo boxes
    //    trivially correct, and it is the whole point of the stage.
    xr_set<u16>                 matched;
    xr_vector<XrrItemSnapshot*> unmatched;
    unmatched.reserve(host_items.size());

    for (XrrItemSnapshot& s : host_items)
    {
        u16 want = u16(-1);
        if (s.item_id != u16(-1))
        {
            const u16 mapped = xrr_host_to_local_item_id(s.item_id);
            const u16 cand   = (mapped != u16(-1)) ? mapped : s.item_id;
            auto sec_it = peer_sec.find(cand);
            if (sec_it != peer_sec.end() && !matched.count(cand)
                && xr_strcmp(sec_it->second.c_str(), s.section.c_str()) == 0)
                want = cand;
        }
        if (want == u16(-1)) { unmatched.push_back(&s); continue; }

        matched.insert(want);
        ++kept;
        if (!ruck_ids.count(want))
        {
            // Matched outside the ruck (the auto-place divergence above). Keep
            // it — one entity, right identity — but leave it alone: refreshing
            // or moving it would fight the mirror-weapon stream, which owns the
            // mirror's slots. Consequence is cosmetic: this stock item is not
            // listed for sale in the peer's trade window.
            ++slotted;
            continue;
        }
        CObject* obj = Level().Objects.net_Find(want);
        if (CInventoryItem* itm = obj ? smart_cast<CInventoryItem*>(obj) : nullptr)
            s.apply_to(itm);
    }

    // 3. Pass 2 — section fallback, and ONLY for a snapshot the host could not
    //    name (0xFFFF). A named id that we cannot find is a NEW ENTITY, not a
    //    cue to find something similar: Stage 2's no-chaining rule. Letting
    //    named ids reach this arm is what the round-2 gate caught — a restock
    //    re-mints the host's whole stock, so every entry named an id the peer
    //    did not have, and 471 of 515 items were section-paired onto stale
    //    mirrors and permanently demoted to mirror_map fallbacks. Pass 3 spawns
    //    them at the host's ids instead, which is what identity requires.
    //    Every firing here is logged because Stage 5 deletes this at zero.
    for (XrrItemSnapshot* s : unmatched)
    {
        if (s->item_id != u16(-1)) continue;
        u16 want = u16(-1);
        for (u16 id : ruck_ids)
        {
            if (matched.count(id)) continue;
            auto sec_it = peer_sec.find(id);
            if (sec_it == peer_sec.end()) continue;
            if (xr_strcmp(sec_it->second.c_str(), s->section.c_str()) != 0) continue;
            want = id;
            break;
        }
        if (want == u16(-1)) continue;

        matched.insert(want);
        ++kept; ++fuzzy;
        Msg("![xrRazom][possess] reconcile_trader FUZZY: [%s] unnamed host item matched local %u in npc %u",
            s->section.c_str(), want, local_id);
        // No mirror_map record: the host told us identity is not shared for this
        // item (0xFFFF), so there is no host id to translate to. from_item
        // already reports 0xFFFF for it via the same path the host used.
        CObject* obj = Level().Objects.net_Find(want);
        if (CInventoryItem* itm = obj ? smart_cast<CInventoryItem*>(obj) : nullptr)
            s->apply_to(itm);
        s->section.clear();               // consumed — pass 3 skips it
    }

    // 4. Pass 3 — surplus host items: spawn, ADOPTING the host id so the mirror
    //    shares identity from birth. This is the defect Stage 4 exists to close:
    //    a fresh mint with no mirror_map record makes XrrItemSnapshot::from_item
    //    read "no record" as "identity holds", so the peer would name a local id
    //    as shared when it buys the item, and the host would refuse an intent
    //    for an id it has never seen. A failed probe keeps the fresh mint and
    //    records the translation, which is what makes from_item correctly report
    //    0xFFFF for that item instead of lying.
    //
    //    Runs BEFORE the surplus release, exactly as xrr_reconcile_container
    //    does: xrr_force_destroy_object's GE_DESTROY frees the id on the server
    //    inline but the client object only dies a frame later, so releasing
    //    first would let an adoption land on an id whose old object is still
    //    being torn down (the ADOPT-OVER-RELEASED class behind the Stage 3
    //    box-2011 CTD). Adoption onto a still-surplus id simply fails its probe
    //    and falls back — graceful, logged, and safe.
    CGameObject* go = smart_cast<CGameObject*>(cont_obj);
    Fvector pos  = cont_obj->Position();
    u32     lvid = go ? go->ai_location().level_vertex_id() : 0;
    u16     gvid = go ? go->ai_location().game_vertex_id() : 0;

    for (XrrItemSnapshot* s : unmatched)
    {
        if (s->section.empty()) continue;               // consumed by pass 2
        CALifeSimulator* alife = const_cast<CALifeSimulator*>(ai().get_alife());
        const u16 adopt = xrr_adopt_host_id(s->item_id, s->section.c_str());
        if (adopt == u16(-1) && s->item_id != u16(-1)) ++adopt_fail;
        // Baked spawn (unified with the container/corpse path): CSE carries the
        // snapshot fields from birth; the deferred apply is the post-online net.
        CSE_Abstract* se = xrr_spawn_item_with_snapshot(alife, *s, pos, lvid, gvid,
                                                        local_id, adopt);
        if (se)
        {
            if (s->item_id != u16(-1) && se->ID != s->item_id)
                xrr_mirror_map_record(s->item_id, static_cast<u16>(se->ID));
            xrr_defer_item_props(se->ID, *s);
            ++spawned;
        }
        else
        {
            ++spawn_fail;
            Msg("![xrRazom] reconcile_trader: SPAWN FAILED sec=%s", s->section.c_str());
        }
    }

    // 5. Collect excess RUCK items (never slots, never the belt) and destroy
    //    them — detaching from the inventory containers + parent BEFORE queueing
    //    GE_DESTROY, to avoid the O(n²) DropItem → CalcTotalWeight cascade on
    //    large inventories.
    xr_vector<u16> to_destroy;
    for (u16 id : ruck_ids)
        if (!matched.count(id))
            to_destroy.push_back(id);

    if (!to_destroy.empty())
    {
        // Defensive slot teardown: the kill set is built from m_ruck so nothing
        // here should be slotted — but if an item somehow is, it MUST leave its
        // slot before destruction (see drop_slot_before_destroy).
        for (size_t i = 0; i < to_destroy.size(); ++i)
        {
            CObject* obj = Level().Objects.net_Find(to_destroy[i]);
            if (obj) drop_slot_before_destroy(owner, obj);
            // A stale translation must not outlive the entity (Stage 3's rule):
            // left behind, a later WORLD_ITEM_SPAWN for that host id would
            // refresh a dead mirror.
            xrr_mirror_map_erase_local(to_destroy[i]);
        }

        // Build a set for O(1) lookup, then filter each container in one pass.
        xr_set<u16> kill_set;
        for (size_t ki = 0; ki < to_destroy.size(); ++ki)
            kill_set.insert(to_destroy[ki]);
        auto filter = [&kill_set](TIItemContainer& c) {
            c.erase(std::remove_if(c.begin(), c.end(), [&kill_set](PIItem it) {
                return it && kill_set.count(it->object().ID());
            }), c.end());
        };
        filter(owner->inventory().m_all);
        filter(owner->inventory().m_ruck);
        filter(owner->inventory().m_belt);

        for (size_t i = 0; i < to_destroy.size(); ++i)
        {
            CObject* obj = Level().Objects.net_Find(to_destroy[i]);
            if (!obj) continue;
            CInventoryItem* inv = smart_cast<CInventoryItem*>(obj);
            if (inv)  inv->m_pInventory = NULL;
            if (obj->H_Parent()) obj->H_SetParent(NULL, true);
        }
        for (size_t i = 0; i < to_destroy.size(); ++i)
            xrr_force_destroy_object(to_destroy[i]);
    }

    // A restock resync replaces the stock underneath an open trade window, and
    // Tronex's cells cache PIItem pointers — without this the player clicks a
    // freed object. Same debounced refresh the container channel uses; the Lua
    // side dispatches on the window's mode.
    xrr_schedule_container_refresh(local_id);

    Msg("[xrRazom] reconcile_trader: npc=%u kept=%u destroyed=%u spawned=%u spawn_fail=%u "
        "fuzzy=%u adopt_fail=%u slotted=%u",
        local_id, kept, (u32)to_destroy.size(), spawned, spawn_fail, fuzzy, adopt_fail, slotted);

    owner->set_money(trader_money, false);
}

// ── Peer: receive trader stock ──────────────────────────────────────────────

// Hand the host-sent trade cfg to Lua (xrr_apply_trader_profile →
// trade_manager.trade_init + update on the mirror), so the peer's trade UI
// prices and buy-category gates match the host's real trader profile instead
// of the mirror's trade_generic fallback. Empty cfg = host had no profile;
// keep the local fallback.
static void apply_trader_profile(u16 local_id, const char* cfg, size_t len)
{
    if (!cfg || len == 0) return;
    XrrNetManager* mgr = XrrNetManager::get();
    lua_State* L = mgr ? mgr->lua_state() : nullptr;
    if (!L) return;
    lua_pushnumber(L, local_id);
    lua_pushlstring(L, cfg, len);
    xrr_lua_call_safe(L, "xrr_apply_trader_profile", 2);
}

// Chunk reassembly buffer, keyed by npc_host_id (see xrr_send_trader_stock).
static xr_map<u32, xr_vector<XrrItemSnapshot>> s_stock_chunks;

bool xrr_receive_trader_stock(XrrReader& rd, bool open_trade_ui)
{
    if (!g_pGameLevel) return false;

    u32 npc_host_id   = rd.r_u32();
    u32 trader_money  = rd.r_u32();
    XrrStrView cfg    = rd.r_str();   // trade cfg path (proto 50)
    u8  flags         = rd.r_u8();
    u16 item_count    = rd.r_u16();
    if (!rd.good()) return false;

    // Accumulate this chunk; reconcile only on the final one (bit0) — the
    // reconcile below is destructive and needs the complete stock.
    xr_vector<XrrItemSnapshot>& pending = s_stock_chunks[npc_host_id];
    for (u16 i = 0; i < item_count; ++i)
    {
        XrrItemSnapshot s;
        if (!s.read(rd)) break;
        pending.push_back(std::move(s));
    }
    if (!(flags & 0x01))
        return false;

    xr_vector<XrrItemSnapshot> host_items;
    host_items.swap(pending);
    s_stock_chunks.erase(npc_host_id);
    const u16 total = static_cast<u16>(host_items.size());

    // Translate host_id → local_id
    XrrNetManager* mgr = XrrNetManager::get();
    u16 local_id = static_cast<u16>(npc_host_id);
    if (mgr && !mgr->is_host())
    {
        u16 cid = mgr->mirrors().client_id(npc_host_id);
        if (cid != u16(-1))
            local_id = cid;
    }

    CObject* cont_obj = Level().Objects.net_Find(local_id);
    if (!cont_obj)
    {
        // NPC not spawned yet (mirror pending) — queue for deferred application
        PendingTraderStock pending;
        pending.host_id = npc_host_id;
        pending.money   = trader_money;
        pending.cfg.assign(cfg.ptr, cfg.len);
        pending.items   = std::move(host_items);
        s_pending_stocks.push_back(std::move(pending));
        Msg("[xrRazom] receive_trader_stock: NPC %u not found, queued (%u items)",
            npc_host_id, total);
        return true;
    }

    CInventoryOwner* owner = smart_cast<CInventoryOwner*>(cont_obj);
    if (!owner)
    {
        Msg("![xrRazom] receive_trader_stock: not CInventoryOwner id=%u", local_id);
        return true;
    }

    // Apply the host's trade profile before the UI opens (idempotent — a
    // duplicate response re-runs trade_init, which no-ops on the same cfg).
    apply_trader_profile(local_id, cfg.ptr, cfg.len);

    // Duplicate-response guard: skip the destructive reconcile if one just ran
    // for this trader (crossing responses from a request retry / dialog
    // close-reopen race). Money + synced + UI-open still apply.
    //
    // A CORRECTIVE send (flags bit1, Stage 4) always reconciles: it is the
    // host's answer to an id-addressed intent it could not honour, so our mirror
    // is known to be wrong and suppressing it would leave it wrong.
    auto lit = s_last_stock_reconcile.find(npc_host_id);
    const bool reconcile_on_cooldown =
        !(flags & 0x02) &&
        lit != s_last_stock_reconcile.end() &&
        Device.dwTimeGlobal - lit->second < STOCK_RECONCILE_COOLDOWN_MS;

    if (reconcile_on_cooldown)
    {
        owner->set_money(trader_money, false);
        Msg("[xrRazom] receive_trader_stock: npc=%u duplicate response, reconcile skipped",
            local_id);
    }
    else
    {
        s_last_stock_reconcile[npc_host_id] = Device.dwTimeGlobal;
        reconcile_trader_inventory(owner, cont_obj, host_items, trader_money, local_id);
    }
    s_synced_traders.insert(npc_host_id);

    if (open_trade_ui)
        xrr_schedule_trade_open(local_id);

    Msg("[xrRazom] receive_trader_stock: npc=%u items=%u money=%u open_ui=%d",
        local_id, total, trader_money, (int)open_trade_ui);
    return true;
}

// ── Host: broadcast trade delta ─────────────────────────────────────────────

static void broadcast_trade_delta_impl(u32 npc_host_id, bool removed,
                                       const XrrItemSnapshot& snap,
                                       HSteamNetConnection exclude)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host()) return;

    CObject* obj = Level().Objects.net_Find(static_cast<u16>(npc_host_id));
    CInventoryOwner* owner = obj ? smart_cast<CInventoryOwner*>(obj) : nullptr;
    u32 new_money = owner ? owner->get_money() : 0;

    XrrWriter w;
    w.w_u32(npc_host_id);
    w.w_u8(removed ? 0 : 1);
    snap.write(w);
    w.w_u32(new_money);

    if (exclude != k_HSteamNetConnection_Invalid)
        mgr->send_rpc_all_except(exclude, XrrMsgType::TRADER_DELTA, w.buf);
    else
        mgr->send_rpc_all(XrrMsgType::TRADER_DELTA, w.buf);
}

void xrr_host_broadcast_trade_delta(u32 npc_host_id, bool removed,
                                    const XrrItemSnapshot& snap)
{
    broadcast_trade_delta_impl(npc_host_id, removed, snap, k_HSteamNetConnection_Invalid);
}

// Re-stamp the id a delta announces. The host is the only machine whose id is
// authoritative, so a third peer must adopt what the host actually used — not
// what the sender proposed (which a promotion renumber can invalidate). This is
// the container channel's residual #1, closed here for free because the trade
// broadcasts are built rather than relayed verbatim.
static void broadcast_trade_delta_id(u32 npc_host_id, bool removed,
                                     const XrrItemSnapshot& snap, u16 real_id,
                                     HSteamNetConnection exclude)
{
    if (snap.item_id == real_id)
    {
        broadcast_trade_delta_impl(npc_host_id, removed, snap, exclude);
        return;
    }
    XrrItemSnapshot fixed = snap;
    fixed.item_id = real_id;
    broadcast_trade_delta_impl(npc_host_id, removed, fixed, exclude);
}

// ── Host: process peer buy ──────────────────────────────────────────────────

void xrr_host_process_buy(u32 npc_host_id, const XrrItemSnapshot& snap,
                          HSteamNetConnection buyer, u16 buyer_avatar_id)
{
    if (!g_pGameLevel) return;

    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host()) return;

    const u16 npc_id = static_cast<u16>(npc_host_id);
    CObject* obj = Level().Objects.net_Find(npc_id);
    if (!obj) return;

    CInventoryOwner* owner = smart_cast<CInventoryOwner*>(obj);
    if (!owner) return;

    // Two questions, kept separate (Stage 3's lesson): we always own the entity
    // here, but the buyer's avatar may not have materialised yet — that peer
    // still gets its buy honoured, it just degrades to the pre-Stage-4 destroy.
    const bool can_move = buyer_avatar_id != u16(-1);

    const u16 id = npc_item_by_id(npc_id, snap.item_id, snap.section.c_str(),
                                  "trade-buy", /*report_contention=*/true);
    if (id != u16(-1))
    {
        // Possession change: the trader's own entity moves into the buyer's
        // avatar. §2.1's channel collapse — a trade buy, a container take and a
        // ground pickup are now literally the same call.
        if (can_move && xrr_transfer_item(id, buyer_avatar_id, nullptr, nullptr))
        {
            broadcast_trade_delta_id(npc_host_id, true, snap, id, buyer);
            return;
        }
        if (can_move)
            Msg("![xrRazom][possess] trade-buy: %s(%u) -> avatar %u FAILED — "
                "legacy destroy, identity lost", snap.section.c_str(), id, buyer_avatar_id);

        if (CObject* io = Level().Objects.net_Find(id))
            if (CInventoryItem* itm = smart_cast<CInventoryItem*>(io))
                detach_and_destroy_item(owner, itm);
        broadcast_trade_delta_id(npc_host_id, true, snap, id, buyer);
        return;
    }

    if (snap.item_id != u16(-1))
    {
        // A named id we could not honour. Never fall through to the section
        // matcher — send the peer the trader's real stock instead. It already
        // took the item locally, so a silent no-op here is a dupe; the
        // corrective send bypasses the peer's reconcile cooldown (flags bit1).
        Msg("![xrRazom][possess] trade-buy: id %u (%s) unresolved in npc %u — corrective send",
            snap.item_id, snap.section.c_str(), npc_id);
        xrr_send_trader_stock(buyer, npc_host_id, /*corrective=*/true);
        return;
    }

    // The sender told us identity is not shared for this item (0xFFFF).
    // Pre-Stage-4 semantics, logged because Stage 5 deletes this at zero.
    Msg("![xrRazom][possess] trade-buy FUZZY: [%s] npc=%u", snap.section.c_str(), npc_id);
    PIItem found_item = find_tradable_item(owner, npc_id, snap);
    if (!found_item)
    {
        Msg("![xrRazom] host_process_buy: item not found sec=%s npc=%u",
            snap.section.c_str(), npc_host_id);
        xrr_send_trader_stock(buyer, npc_host_id, /*corrective=*/true);
        return;
    }

    const u16 found_id = static_cast<u16>(found_item->object().ID());
    detach_and_destroy_item(owner, found_item);
    broadcast_trade_delta_id(npc_host_id, true, snap, found_id, buyer);
}

// ── Host: process peer sell ─────────────────────────────────────────────────

void xrr_host_process_sell(u32 npc_host_id, const XrrItemSnapshot& snap,
                           HSteamNetConnection seller, u16 seller_avatar_id)
{
    if (!g_pGameLevel) return;

    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host()) return;

    const u16 npc_id = static_cast<u16>(npc_host_id);
    CObject* obj = Level().Objects.net_Find(npc_id);
    if (!obj) return;

    CGameObject* go = smart_cast<CGameObject*>(obj);
    if (!go) return;

    Fvector pos  = obj->Position();
    u32     lvid = go->ai_location().level_vertex_id();
    u16     gvid = go->ai_location().game_vertex_id();

    // `can_move` gates only ARM 1: transferring needs the avatar to exist,
    // promotion does not — it just needs the id and a parent. So a seller whose
    // avatar has not materialised still keeps its identity through arm 2 (there
    // is by definition no avatar holding the entity in that case, which is
    // exactly arm 2's precondition). Routing it to the fresh-mint fallback
    // instead would orphan a shared id with no mirror_map record, i.e. the very
    // "mint without recording" defect this stage exists to remove.
    const bool can_move = seller_avatar_id != u16(-1);

    if (snap.item_id != u16(-1))
    {
        // Arm 1: the avatar holds the entity (join gear, a pickup, an earlier
        // container take or trade buy) → transfer it into the trader with the
        // mandatory §4.5 refresh. GE_TRADE_BUY runs the trader's own
        // CanTakeItem, exactly as the host's own vanilla transfer_item does.
        if (can_move && xrr_avatar_holds_item(seller_avatar_id, snap.item_id, snap.section.c_str()))
        {
            if (xrr_transfer_item(snap.item_id, npc_id, nullptr, &snap))
            {
                broadcast_trade_delta_id(npc_host_id, false, snap, snap.item_id, seller);
                return;
            }
            Msg("![xrRazom][possess] trade-sell: %s(%u) avatar %u -> npc %u FAILED — "
                "falling back to a fresh spawn", snap.section.c_str(), snap.item_id,
                seller_avatar_id, npc_id);
        }
        else
        {
            // Arm 2: no entity behind the id — the peer minted this item itself
            // (bolt, craft, unload spill, or anything bought before Stage 4's
            // transfer existed). Promote the reservation into a real entity
            // parented to the trader.
            CSE_Abstract* pse = xrr_promote_leased_id(snap.item_id, snap, pos, lvid, gvid, npc_id);
            if (pse)
            {
                xrr_defer_item_props(pse->ID, snap);
                broadcast_trade_delta_id(npc_host_id, false, snap,
                                         static_cast<u16>(pse->ID), seller);
                return;
            }
            Msg("![xrRazom][possess] trade-sell: promote of id %u (%s) FAILED — "
                "falling back to a fresh spawn", snap.item_id, snap.section.c_str());
        }
    }

    CALifeSimulator* alife = const_cast<CALifeSimulator*>(ai().get_alife());
    // Baked spawn: trader NPC inventories persist in the host save, so the
    // sold item's condition/addons/upgrades must be on the CSE at spawn — the
    // deferred apply_to alone leaves the CSE at section defaults (naked after
    // a save in the apply window / in the CSE-reading stock rebroadcast).
    CSE_Abstract* se = xrr_spawn_item_with_snapshot(alife, snap, pos, lvid, gvid, npc_id);
    if (!se)
    {
        Msg("![xrRazom] host_process_sell: spawn FAILED sec=%s npc=%u",
            snap.section.c_str(), npc_host_id);
        return;
    }
    xrr_defer_item_props(se->ID, snap);

    broadcast_trade_delta_id(npc_host_id, false, snap, static_cast<u16>(se->ID), seller);
}

// ── Peer: apply trader delta ────────────────────────────────────────────────

void xrr_apply_trader_delta(u32 npc_host_id, u8 action, const XrrItemSnapshot& snap,
                            u32 new_money)
{
    if (!g_pGameLevel) return;

    XrrNetManager* mgr = XrrNetManager::get();
    u16 local_id = static_cast<u16>(npc_host_id);
    if (mgr && !mgr->is_host())
    {
        u16 cid = mgr->mirrors().client_id(npc_host_id);
        if (cid != u16(-1))
            local_id = cid;
    }

    CObject* cont_obj = Level().Objects.net_Find(local_id);
    if (!cont_obj)
    {
        // NPC not spawned yet — apply delta to pending stock if queued
        for (size_t pi = 0; pi < s_pending_stocks.size(); ++pi)
        {
            if (s_pending_stocks[pi].host_id != npc_host_id) continue;
            PendingTraderStock& ps = s_pending_stocks[pi];
            ps.money = new_money;
            if (action == 0)
            {
                // Stage 4: patch the queued stock by id. Both sides of this
                // comparison are host-canonical (the queue holds what the host
                // sent), so no mirror-map translation is involved. The
                // section+condition surgery survives only for 0xFFFF.
                size_t hit = ps.items.size();
                for (size_t j = 0; j < ps.items.size(); ++j)
                {
                    const bool by_id = snap.item_id != u16(-1) &&
                                       ps.items[j].item_id == snap.item_id;
                    const bool by_sec = snap.item_id == u16(-1) &&
                        ps.items[j].section == snap.section &&
                        _abs(ps.items[j].condition - snap.condition) < XRR_TRADE_COND_TOL_STOCK;
                    if (by_id || by_sec) { hit = j; break; }
                }
                if (hit < ps.items.size())
                    ps.items.erase(ps.items.begin() + hit);
            }
            else
            {
                ps.items.push_back(snap);
            }
            return;
        }
        return;
    }

    CInventoryOwner* owner = smart_cast<CInventoryOwner*>(cont_obj);
    if (!owner) return;

    if (action == 0) // removed from NPC
    {
        // Stage 4: resolve the id the host named, inside the trader it named.
        // A peer translates through the mirror map first, for the items whose
        // adoption fell back. Contention is not reported here — only the host's
        // parent is authoritative, and this is a mirror.
        u16 wire = snap.item_id;
        if (mgr && !mgr->is_host() && wire != u16(-1))
        {
            const u16 mapped = xrr_host_to_local_item_id(wire);
            if (mapped != u16(-1)) wire = mapped;
        }
        u16 id = npc_item_by_id(local_id, wire, snap.section.c_str(),
                                "trade-delta-remove", /*report_contention=*/false);
        if (id == u16(-1) && snap.item_id == u16(-1))
        {
            // Identity not shared for this item — pre-Stage-4 semantics.
            // Never chained behind a named id.
            if (PIItem item = find_tradable_item(owner, local_id, snap))
                id = static_cast<u16>(item->object().ID());
        }
        if (id != u16(-1))
        {
            if (CObject* io = Level().Objects.net_Find(id))
                if (CInventoryItem* itm = smart_cast<CInventoryItem*>(io))
                {
                    xrr_mirror_map_erase_local(id);
                    detach_and_destroy_item(owner, itm);
                }
        }
        else
        {
            Msg("![xrRazom][possess] trade-delta-remove: id %u (%s) unresolved in npc %u — "
                "the next stock reconcile corrects it",
                snap.item_id, snap.section.c_str(), local_id);
        }
    }
    else // added to NPC
    {
        CGameObject* go = smart_cast<CGameObject*>(cont_obj);
        if (!go) return;
        Fvector pos  = cont_obj->Position();
        u32     lvid = go->ai_location().level_vertex_id();
        u16     gvid = go->ai_location().game_vertex_id();

        CALifeSimulator* alife = const_cast<CALifeSimulator*>(ai().get_alife());
        // Baked spawn (unified with the container/corpse path), adopting the
        // host id — see the pass-3 comment in reconcile_trader_inventory for why
        // minting without recording makes from_item lie.
        const u16 adopt = xrr_adopt_host_id(snap.item_id, snap.section.c_str());
        CSE_Abstract* se = xrr_spawn_item_with_snapshot(alife, snap, pos, lvid, gvid,
                                                        local_id, adopt);
        if (se)
        {
            if (snap.item_id != u16(-1) && se->ID != snap.item_id)
                xrr_mirror_map_record(snap.item_id, static_cast<u16>(se->ID));
            xrr_defer_item_props(se->ID, snap);
        }
    }

    owner->set_money(new_money, false);
    // Same reason as the reconcile: a delta destroys or spawns a mirror item
    // that an open trade window may be holding a cell pointer to.
    xrr_schedule_container_refresh(local_id);
    Msg("[xrRazom] apply_trader_delta: npc=%u action=%u sec=%s",
        local_id, action, snap.section.c_str());
}

// ── Tick pending trader stocks ──────────────────────────────────────────────

void xrr_tick_pending_trader_stock()
{
    if (s_pending_stocks.empty()) return;
    if (!g_pGameLevel) return;

    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr) return;

    for (size_t i = 0; i < s_pending_stocks.size(); )
    {
        PendingTraderStock& ps = s_pending_stocks[i];

        u16 local_id = static_cast<u16>(ps.host_id);
        if (!mgr->is_host())
        {
            u16 cid = mgr->mirrors().client_id(ps.host_id);
            if (cid != u16(-1))
                local_id = cid;
        }

        CObject* obj = Level().Objects.net_Find(local_id);
        if (!obj) { ++i; continue; }

        CInventoryOwner* owner = smart_cast<CInventoryOwner*>(obj);
        if (!owner) { ++i; continue; }

        apply_trader_profile(local_id, ps.cfg.c_str(), ps.cfg.size());
        s_last_stock_reconcile[ps.host_id] = Device.dwTimeGlobal;
        reconcile_trader_inventory(owner, obj, ps.items, ps.money, local_id);
        s_synced_traders.insert(ps.host_id);
        Msg("[xrRazom] pending_trader_stock: applied host=%u local=%u items=%u",
            ps.host_id, local_id, static_cast<u32>(ps.items.size()));

        s_pending_stocks.erase(s_pending_stocks.begin() + i);
    }
}

// ── Trade transfer suppression ──────────────────────────────────────────────
// Tracks items currently moving through a trade so CActor::OnItemDrop/Take
// doesn't fire PLAYER_ITEM_DROP/PICKUP for them (those would spawn a world
// ghost under the seller and/or destroy a stray nearby world item).

static xr_map<u16, u32> s_trade_suppressed_items;  // item_id → timestamp
static constexpr u32 TRADE_SUPPRESS_TTL_MS = 2000;

bool xrr_is_trade_transfer(u16 item_id)
{
    auto it = s_trade_suppressed_items.find(item_id);
    if (it == s_trade_suppressed_items.end()) return false;
    if (Device.dwTimeGlobal - it->second < TRADE_SUPPRESS_TTL_MS)
        return true;
    s_trade_suppressed_items.erase(it);
    return false;
}

// ── Trade transfer notification (called from TransferItem) ──────────────────

void xrr_notify_trade_transfer(u16 from_id, u16 to_id, u16 item_id)
{
    if (!g_pGameLevel) return;
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_session_active()) return;

    CObject* from_obj = Level().Objects.net_Find(from_id);
    CObject* to_obj   = Level().Objects.net_Find(to_id);
    CObject* item_obj = Level().Objects.net_Find(item_id);
    if (!from_obj || !to_obj || !item_obj) return;

    // One side must be the actor, the other a LIVE NPC.
    CActor* actor_from = smart_cast<CActor*>(from_obj);
    CActor* actor_to   = smart_cast<CActor*>(to_obj);

    CInventoryOwner* npc_owner = nullptr;
    u16 npc_id = 0;
    bool item_removed_from_npc = false;

    if (actor_from && !actor_to)
    {
        // Actor → NPC (player sells): item ADDED to NPC
        CEntityAlive* ea = smart_cast<CEntityAlive*>(to_obj);
        if (!ea || !ea->g_Alive()) return;
        npc_owner = smart_cast<CInventoryOwner*>(to_obj);
        npc_id = to_id;
        item_removed_from_npc = false;
    }
    else if (!actor_from && actor_to)
    {
        // NPC → Actor (player buys): item REMOVED from NPC
        CEntityAlive* ea = smart_cast<CEntityAlive*>(from_obj);
        if (!ea || !ea->g_Alive()) return;
        npc_owner = smart_cast<CInventoryOwner*>(from_obj);
        npc_id = from_id;
        item_removed_from_npc = true;
    }
    else
    {
        return;
    }

    if (!npc_owner) return;

    CInventoryItem* itm = smart_cast<CInventoryItem*>(item_obj);
    if (!itm) return;

    // Mark item as in-trade so the upcoming OnItemDrop/Take fired by the
    // engine's GE_TRADE_SELL/BUY events skip PLAYER_ITEM_DROP/PICKUP.
    s_trade_suppressed_items[item_id] = Device.dwTimeGlobal;

    XrrItemSnapshot snap = XrrItemSnapshot::from_item(itm);

    // Resolve host-side NPC id
    u32 npc_host_id = npc_id;
    if (!mgr->is_host())
    {
        u32 hid = mgr->mirrors().host_id(npc_id);
        if (hid != 0)
            npc_host_id = hid;
    }

    if (mgr->is_host())
    {
        xrr_host_broadcast_trade_delta(npc_host_id, item_removed_from_npc, snap);
    }
    else
    {
        if (item_removed_from_npc)
            xrr_send_trader_buy(npc_host_id, snap);
        else
            xrr_send_trader_sell(npc_host_id, snap);
    }
}

// ── Host: restock detection (buy_supplies hook) ────────────────────────────

// A restock is a WHOLESALE REPLACEMENT, not an addition. `buy_supplies` →
// CPurchaseList::process begins with owner.sell_useless_items(), which
// DestroyObject()s the trader's existing ruck (purchase_list.cpp:20), and only
// then spawns the new stock (:68). A stream of "item added" deltas therefore
// cannot bring a peer up to date — it would keep every destroyed item forever,
// which is exactly what the Stage 4 gate observed ("peer retained old stock
// while host got new entries"). The honest answer to a wholesale replacement is
// a full resync: the id-keyed reconcile then pairs the survivors, adopts the new
// items and releases the surplus, in the spawn-before-destroy order that a delta
// batch could not guarantee (a re-minted id would otherwise be adopted while its
// old object was still being torn down).
//
// Who to resync: exactly the peers this trader's stock was ever sent to.
static xr_map<u16, xr_set<u32>> s_stock_recipients;   // npc_id → connections

struct PendingRestock
{
    u16 npc_id;
    u32 deadline;
};

static xr_vector<PendingRestock> s_pending_restocks;
// buy_supplies' spawns reach CInventory (what the stock serializer walks) a few
// frames later, and its DestroyObject()s drain on the same schedule — the resync
// has to wait for both, or it ships a mix of dying and not-yet-present items.
static constexpr u32 RESTOCK_RESYNC_DELAY_MS = 800;

// npc_id → peer awaiting a deferred TRADER_STOCK_RESP: its stock request
// triggered (or raced) a buy_supplies restock, so the response waits for the
// resync tick where the new items have materialized in CInventory.
static xr_map<u16, HSteamNetConnection> s_deferred_stock_requests;

static void xrr_trade_note_stock_recipient(u16 npc_id, HSteamNetConnection peer)
{
    if (peer == k_HSteamNetConnection_Invalid) return;
    s_stock_recipients[npc_id].insert(static_cast<u32>(peer));
}

bool xrr_host_restock_pending(u16 npc_id)
{
    for (size_t i = 0; i < s_pending_restocks.size(); ++i)
        if (s_pending_restocks[i].npc_id == npc_id) return true;
    return false;
}

void xrr_host_defer_stock_send(u16 npc_id, HSteamNetConnection requester)
{
    s_deferred_stock_requests[npc_id] = requester;
}

// Engine-bridge (UIActorMenuTrade.cpp): two-phase traded-item capture.
// The UI loop snapshots each item BEFORE TransferItems mutates it, then
// commit routes the set after the transfer. Capture is gated by
// xrr_trade_sync_active() so solo trades do no extra work.

static xr_vector<XrrItemSnapshot> s_trade_capture;

bool xrr_trade_sync_active()
{
    XrrNetManager* mgr = XrrNetManager::get();
    return mgr && mgr->is_session_active();
}

void xrr_trade_capture_item(CInventoryItem* item)
{
    if (!item || !xrr_trade_sync_active()) return;
    s_trade_capture.push_back(XrrItemSnapshot::from_item(item));
}

void xrr_trade_commit(bool buying, u16 partner_npc_local_id)
{
    if (s_trade_capture.empty()) return;

    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_session_active())
    {
        s_trade_capture.clear();
        return;
    }

    if (mgr->is_host())
    {
        const u32 npc_host_id = partner_npc_local_id;   // host: local id == host id
        for (const auto& snap : s_trade_capture)
            xrr_host_broadcast_trade_delta(npc_host_id, buying, snap);
    }
    else
    {
        const u32 npc_host_id = xrr_pending_npc_lock_host_id();
        for (const auto& snap : s_trade_capture)
        {
            if (buying) xrr_send_trader_buy(npc_host_id, snap);
            else        xrr_send_trader_sell(npc_host_id, snap);
        }
    }
    s_trade_capture.clear();
}

// Engine-bridge (CUIGameSP::StartTrade): self-gating peer-side first-trade
// stock request so the UI file carries no session logic. Returns true when a
// request was just sent — the caller defers opening the trade UI (the stock
// response reopens it via the open-pending flag).
bool xrr_trade_request_stock_if_needed(u16 npc_local_id)
{
    if (xrr_trade_is_open_pending()) return false;   // response-driven reopen in flight

    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_session_active() || mgr->is_host()) return false;

    u32 host_id = mgr->mirrors().host_id(npc_local_id);
    if (host_id == 0)
        host_id = npc_local_id;
    if (xrr_trade_is_synced(host_id)) return false;  // deltas keep it current

    // In-flight gate: the response can lag (host may defer it behind a
    // buy_supplies restock), and trade-button spam must not send duplicate
    // requests — two responses crossing the spawn-materialization window
    // double-spawn the entire stock (see the reconcile cooldown in
    // xrr_receive_trader_stock). Keep the UI deferred; re-request only if the
    // response looks lost.
    if (xrr_trade_is_stock_pending() &&
        Device.dwTimeGlobal - s_stock_request_sent_ms < STOCK_REQUEST_RETRY_MS)
        return true;

    xrr_trade_set_stock_pending(true);
    s_stock_request_sent_ms = Device.dwTimeGlobal;
    xrr_request_trader_stock(npc_local_id);
    return true;
}

void xrr_host_restock_schedule(u16 npc_id)
{
    if (!g_pGameLevel) return;
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host() || !mgr->is_session_active()) return;

    // No "did it actually restock?" pre-check: trade_manager.update already
    // gates on resupply_time and returns BEFORE npc:buy_supplies
    // (trade_manager.script:137-154), so reaching this hook means a real restock
    // ran. The old check compared se->children counts and assumed growth, which
    // a destroy-then-respawn restock does not guarantee — that is what silently
    // swallowed the whole resync in the Stage 4 gate.
    for (size_t i = 0; i < s_pending_restocks.size(); ++i)
        if (s_pending_restocks[i].npc_id == npc_id) return;

    PendingRestock pr;
    pr.npc_id   = npc_id;
    pr.deadline = Device.dwTimeGlobal + RESTOCK_RESYNC_DELAY_MS;
    s_pending_restocks.push_back(pr);
}

void xrr_tick_restock_diffs()
{
    if (s_pending_restocks.empty()) return;
    if (!g_pGameLevel) return;
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host()) return;

    u32 now = Device.dwTimeGlobal;

    for (size_t i = 0; i < s_pending_restocks.size(); )
    {
        if (now < s_pending_restocks[i].deadline) { ++i; continue; }

        u16 npc_id = s_pending_restocks[i].npc_id;
        s_pending_restocks.erase(s_pending_restocks.begin() + i);

        // Everyone who ever received this trader's stock needs the replacement,
        // plus any peer whose request was parked on this restock (see
        // handle_trader_stock) — flushed unconditionally so its trade UI never
        // hangs on stock_pending.
        xr_set<u32> targets;
        auto rec = s_stock_recipients.find(npc_id);
        if (rec != s_stock_recipients.end())
            targets = rec->second;

        auto rq = s_deferred_stock_requests.find(npc_id);
        if (rq != s_deferred_stock_requests.end())
        {
            targets.insert(static_cast<u32>(rq->second));
            s_deferred_stock_requests.erase(rq);
        }

        if (targets.empty()) continue;   // nobody is looking at this trader

        // Corrective: the peer's mirror is known stale, so this must reconcile
        // even inside STOCK_RECONCILE_COOLDOWN_MS.
        for (u32 conn : targets)
            xrr_send_trader_stock(static_cast<HSteamNetConnection>(conn), npc_id,
                                  /*corrective=*/true);

        Msg("[xrRazom] restock_resync: npc=%u -> %u peer(s)", npc_id,
            static_cast<u32>(targets.size()));
    }
}

void xrr_trade_forget_peer(HSteamNetConnection conn)
{
    const u32 c = static_cast<u32>(conn);
    for (auto it = s_stock_recipients.begin(); it != s_stock_recipients.end(); )
    {
        it->second.erase(c);
        it = it->second.empty() ? s_stock_recipients.erase(it) : std::next(it);
    }
    for (auto it = s_deferred_stock_requests.begin(); it != s_deferred_stock_requests.end(); )
        it = (it->second == conn) ? s_deferred_stock_requests.erase(it) : std::next(it);
}

// ── Outbound sends (peer → host) ────────────────────────────────────────────

void xrr_request_trader_stock(u16 local_npc_id)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || mgr->is_host()) return;

    u32 host_id = xrr_pending_npc_lock_host_id();
    if (host_id == 0)
    {
        host_id = static_cast<u32>(local_npc_id);
        u32 hid = mgr->mirrors().host_id(local_npc_id);
        if (hid != 0)
            host_id = hid;
    }

    Msg("[xrRazom] request_trader_stock: local_id=%u host_id=%u pending_lock_host_id=%u",
        local_npc_id, host_id, xrr_pending_npc_lock_host_id());

    XrrWriter w;
    w.w_u32(host_id);
    mgr->send_to_host_reliable(XrrMsgType::TRADER_STOCK, w.buf);
}

void xrr_send_trader_buy(u32 npc_host_id, const XrrItemSnapshot& snap)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr) return;

    XrrWriter w;
    w.w_u32(npc_host_id);
    snap.write(w);
    mgr->send_to_host_reliable(XrrMsgType::TRADER_BUY, w.buf);
}

void xrr_send_trader_sell(u32 npc_host_id, const XrrItemSnapshot& snap)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr) return;

    XrrWriter w;
    w.w_u32(npc_host_id);
    snap.write(w);
    mgr->send_to_host_reliable(XrrMsgType::TRADER_SELL, w.buf);
}

// ── Cleanup ─────────────────────────────────────────────────────────────────

void xrr_trade_sync_clear()
{
    s_pending_trade_npc  = u16(-1);
    s_pending_trade_time = 0;
    s_trade_open_pending       = false;
    s_stock_pending      = false;
    s_stock_request_sent_ms = 0;
    s_pending_stocks.clear();
    s_synced_traders.clear();
    s_last_stock_reconcile.clear();
    s_stock_chunks.clear();
    s_stock_recipients.clear();
    s_pending_restocks.clear();
    s_deferred_stock_requests.clear();
}
