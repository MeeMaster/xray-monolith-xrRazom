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

void xrr_send_trader_stock(HSteamNetConnection peer, u32 npc_host_id)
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
    // [npc_host_id:u32][money:u32][cfg:str][flags:u8 bit0=last][count:u16][snapshots].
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

    Msg("[xrRazom] send_trader_stock: npc=%u items=%u chunks=%u", npc_host_id, total, chunks);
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

// Find the first live (not-yet-destroyed) item in the owner's inventory that
// matches the snapshot's section + condition. Skips items already torn down so
// rapid same-section transactions select distinct physical objects.
static PIItem find_tradable_item(CInventoryOwner* owner, const XrrItemSnapshot& snap)
{
    for (PIItem item : owner->inventory().m_all)
    {
        if (!item) continue;
        CObject& io = item->object();
        if (io.getDestroy()) continue;
        if (xr_strcmp(io.cNameSect().c_str(), snap.section.c_str()) != 0) continue;
        if (_abs(item->GetCondition() - snap.condition) > XRR_TRADE_COND_TOL_MATCH) continue;
        return item;
    }
    return nullptr;
}

// ── Reconciliation helper ───────────────────────────────────────────────────

static void reconcile_trader_inventory(CInventoryOwner* owner, CObject* cont_obj,
                                       const xr_vector<XrrItemSnapshot>& host_items,
                                       u32 trader_money, u16 local_id)
{
    // Diff-based: compare existing peer inventory against host's list by section.
    // Only destroy excess items and spawn shortfall. Keeps matching items
    // in-place — avoids the massive entity churn on ChangeLevel reconnects
    // where the peer already has the trader's full stock from a previous sync.

    // 1. Build section → object-IDs from the existing RUCK. The host list is
    //    ruck-only (see xrr_send_trader_stock) so the local scan must match:
    //    slotted items (the mirror's equipped weapon — owned by the mirror-
    //    weapon stream) and belt items are outside trade-sync scope and are
    //    never counted, kept, or destroyed here. This also removes the old
    //    section-collision hazard between the equipped weapon and same-section
    //    stock items.
    std::unordered_map<std::string, xr_vector<u16>> local_by_sec;
    for (auto it = owner->inventory().m_ruck.begin();
         it != owner->inventory().m_ruck.end(); ++it)
    {
        PIItem item = *it;
        if (!item || item->IsInvalid()) continue;   // skip getDestroy / drop-in-progress
        local_by_sec[item->object().cNameSect().c_str()].push_back(item->object().ID());
    }

    // 2. Walk the host list and decide keep vs. spawn per section.
    //    For each section we consume up to local_count existing items (keep),
    //    then spawn the rest. Track which host items need spawning so we get
    //    their condition / ammo / uses right.
    std::unordered_map<std::string, u32> consumed;  // section → how many local kept
    xr_vector<const XrrItemSnapshot*> to_spawn;
    for (size_t i = 0; i < host_items.size(); ++i)
    {
        const char* sec = host_items[i].section.c_str();
        u32& used = consumed[sec];
        auto lit  = local_by_sec.find(sec);
        u32 have  = lit != local_by_sec.end() ? static_cast<u32>(lit->second.size()) : 0;
        if (used < have)
            ++used;                       // keep an existing local item
        else
            to_spawn.push_back(&host_items[i]);  // need a new entity
    }

    // 3. Collect excess local items (section has more than host wants).
    xr_vector<u16> to_destroy;
    for (auto& kv : local_by_sec)
    {
        u32 keep = 0;
        auto cit = consumed.find(kv.first);
        if (cit != consumed.end())
            keep = cit->second;

        for (u32 i = keep; i < static_cast<u32>(kv.second.size()); ++i)
            to_destroy.push_back(kv.second[i]);
    }

    // 4. Destroy excess — detach from inventory containers + parent BEFORE
    //    queueing GE_DESTROY to avoid the O(n²) DropItem → CalcTotalWeight
    //    cascade on large inventories.
    if (!to_destroy.empty())
    {
        // Defensive slot teardown: the kill set is built from m_ruck so nothing
        // here should be slotted — but if an item somehow is, it MUST leave its
        // slot before destruction (see drop_slot_before_destroy).
        for (size_t i = 0; i < to_destroy.size(); ++i)
        {
            CObject* obj = Level().Objects.net_Find(to_destroy[i]);
            if (obj) drop_slot_before_destroy(owner, obj);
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

    // 5. Spawn shortfall items with correct properties.
    CGameObject* go = smart_cast<CGameObject*>(cont_obj);
    Fvector pos  = cont_obj->Position();
    u32     lvid = go ? go->ai_location().level_vertex_id() : 0;
    u16     gvid = go ? go->ai_location().game_vertex_id() : 0;

    u32 spawned = 0, spawn_fail = 0;
    for (size_t i = 0; i < to_spawn.size(); ++i)
    {
        const XrrItemSnapshot& he = *to_spawn[i];
        CALifeSimulator* alife = const_cast<CALifeSimulator*>(ai().get_alife());
        // Baked spawn (unified with the container/corpse path): CSE carries the
        // snapshot fields from birth; the deferred apply is the post-online net.
        CSE_Abstract* se = xrr_spawn_item_with_snapshot(alife, he, pos, lvid, gvid, local_id);
        if (se)
        {
            xrr_defer_item_props(se->ID, he);
            ++spawned;
        }
        else
        {
            ++spawn_fail;
            Msg("![xrRazom] reconcile_trader: SPAWN FAILED sec=%s", he.section.c_str());
        }
    }

    u32 kept = static_cast<u32>(host_items.size()) - spawned - spawn_fail;
    Msg("[xrRazom] reconcile_trader: npc=%u kept=%u destroyed=%u spawned=%u spawn_fail=%u",
        local_id, kept, (u32)to_destroy.size(), spawned, spawn_fail);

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
    auto lit = s_last_stock_reconcile.find(npc_host_id);
    const bool reconcile_on_cooldown =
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

// ── Host: process peer buy ──────────────────────────────────────────────────

void xrr_host_process_buy(u32 npc_host_id, const XrrItemSnapshot& snap,
                          HSteamNetConnection buyer)
{
    if (!g_pGameLevel) return;

    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host()) return;

    CObject* obj = Level().Objects.net_Find(static_cast<u16>(npc_host_id));
    if (!obj) return;

    CInventoryOwner* owner = smart_cast<CInventoryOwner*>(obj);
    if (!owner) return;

    // Section+condition match is sufficient; ammo_count differs naturally
    // on stackable ammo and shouldn't gate the find. Skips items already
    // mid-teardown so two rapid buys don't double-destroy one object.
    PIItem found_item = find_tradable_item(owner, snap);

    if (!found_item)
    {
        Msg("![xrRazom] host_process_buy: item not found sec=%s npc=%u",
            snap.section.c_str(), npc_host_id);
        return;
    }

    detach_and_destroy_item(owner, found_item);

    broadcast_trade_delta_impl(npc_host_id, true, snap, buyer);
}

// ── Host: process peer sell ─────────────────────────────────────────────────

void xrr_host_process_sell(u32 npc_host_id, const XrrItemSnapshot& snap,
                           HSteamNetConnection seller)
{
    if (!g_pGameLevel) return;

    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host()) return;

    CObject* obj = Level().Objects.net_Find(static_cast<u16>(npc_host_id));
    if (!obj) return;

    CGameObject* go = smart_cast<CGameObject*>(obj);
    if (!go) return;

    Fvector pos  = obj->Position();
    u32     lvid = go->ai_location().level_vertex_id();
    u16     gvid = go->ai_location().game_vertex_id();

    CALifeSimulator* alife = const_cast<CALifeSimulator*>(ai().get_alife());
    // Baked spawn: trader NPC inventories persist in the host save, so the
    // sold item's condition/addons/upgrades must be on the CSE at spawn — the
    // deferred apply_to alone leaves the CSE at section defaults (naked after
    // a save in the apply window / in the CSE-reading stock rebroadcast).
    CSE_Abstract* se = xrr_spawn_item_with_snapshot(alife, snap, pos, lvid, gvid,
                                                    static_cast<u16>(npc_host_id));
    if (!se)
    {
        Msg("![xrRazom] host_process_sell: spawn FAILED sec=%s npc=%u",
            snap.section.c_str(), npc_host_id);
        return;
    }
    xrr_defer_item_props(se->ID, snap);

    broadcast_trade_delta_impl(npc_host_id, false, snap, seller);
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
                for (size_t j = 0; j < ps.items.size(); ++j)
                {
                    if (ps.items[j].section == snap.section &&
                        _abs(ps.items[j].condition - snap.condition) < XRR_TRADE_COND_TOL_STOCK)
                    {
                        ps.items.erase(ps.items.begin() + j);
                        break;
                    }
                }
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
        // Skip items already mid-teardown so a burst of same-section removals
        // (e.g. another player buying several vodkas) destroys distinct objects
        // instead of re-selecting one that's already queued for GE_DESTROY.
        if (PIItem item = find_tradable_item(owner, snap))
            detach_and_destroy_item(owner, item);
    }
    else // added to NPC
    {
        CGameObject* go = smart_cast<CGameObject*>(cont_obj);
        if (!go) return;
        Fvector pos  = cont_obj->Position();
        u32     lvid = go->ai_location().level_vertex_id();
        u16     gvid = go->ai_location().game_vertex_id();

        CALifeSimulator* alife = const_cast<CALifeSimulator*>(ai().get_alife());
        // Baked spawn (unified with the container/corpse path).
        CSE_Abstract* se = xrr_spawn_item_with_snapshot(alife, snap, pos, lvid, gvid, local_id);
        if (se)
            xrr_defer_item_props(se->ID, snap);
    }

    owner->set_money(new_money, false);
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

struct RestockSnapshot
{
    xr_vector<u16> item_ids;
    size_t         se_children_count;
};

static std::unordered_map<u16, RestockSnapshot> s_restock_snapshots;

struct PendingRestockDiff
{
    u16 npc_id;
    u32 deadline;
};

static xr_vector<PendingRestockDiff> s_pending_restocks;
static constexpr u32 RESTOCK_DIFF_DELAY_MS = 800;

// npc_id → peer awaiting a deferred TRADER_STOCK_RESP: its stock request
// triggered (or raced) a buy_supplies restock, so the response waits for the
// restock diff tick where the new items have materialized in CInventory.
static xr_map<u16, HSteamNetConnection> s_deferred_stock_requests;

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

void xrr_host_restock_snapshot(u16 npc_id)
{
    if (!g_pGameLevel) return;
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host() || !mgr->is_session_active()) return;

    CObject* obj = Level().Objects.net_Find(npc_id);
    if (!obj) return;
    CInventoryOwner* owner = smart_cast<CInventoryOwner*>(obj);
    if (!owner) return;

    RestockSnapshot& snap = s_restock_snapshots[npc_id];
    snap.item_ids.clear();
    for (TIItemContainer::iterator it = owner->inventory().m_all.begin();
         it != owner->inventory().m_all.end(); ++it)
    {
        PIItem item = *it;
        if (item) snap.item_ids.push_back(item->object().ID());
    }

    const CALifeSimulator* ca = ai().get_alife();
    CSE_Abstract* se = ca ? ca->objects().object(npc_id, true) : nullptr;
    snap.se_children_count = se ? se->children.size() : 0;
}

void xrr_host_restock_schedule(u16 npc_id)
{
    if (!g_pGameLevel) return;
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host() || !mgr->is_session_active()) return;

    auto snap_it = s_restock_snapshots.find(npc_id);
    if (snap_it == s_restock_snapshots.end()) return;

    // Fast check: if se->children count hasn't grown, buy_supplies didn't spawn.
    // se->children updates synchronously from alife():create, unlike CInventory
    // which lags by a frame.
    const CALifeSimulator* ca = ai().get_alife();
    if (ca)
    {
        CSE_Abstract* se = ca->objects().object(npc_id, true);
        if (se && se->children.size() <= snap_it->second.se_children_count)
        {
            s_restock_snapshots.erase(snap_it);
            return;
        }
    }

    for (size_t i = 0; i < s_pending_restocks.size(); ++i)
        if (s_pending_restocks[i].npc_id == npc_id) return;

    PendingRestockDiff prd;
    prd.npc_id  = npc_id;
    prd.deadline = Device.dwTimeGlobal + RESTOCK_DIFF_DELAY_MS;
    s_pending_restocks.push_back(prd);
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

        // A peer's stock request may be parked on this diff (see
        // handle_trader_stock) — flush it on EVERY exit path so the peer's
        // trade UI never hangs on stock_pending.
        HSteamNetConnection requester = k_HSteamNetConnection_Invalid;
        auto rq = s_deferred_stock_requests.find(npc_id);
        if (rq != s_deferred_stock_requests.end())
        {
            requester = rq->second;
            s_deferred_stock_requests.erase(rq);
        }
        auto flush_deferred_stock = [&]() {
            if (requester != k_HSteamNetConnection_Invalid)
                xrr_send_trader_stock(requester, npc_id);
        };

        auto snap_it = s_restock_snapshots.find(npc_id);
        if (snap_it == s_restock_snapshots.end()) { flush_deferred_stock(); continue; }

        CObject* obj = Level().Objects.net_Find(npc_id);
        if (!obj) { s_restock_snapshots.erase(snap_it); flush_deferred_stock(); continue; }
        CInventoryOwner* owner = smart_cast<CInventoryOwner*>(obj);
        if (!owner) { s_restock_snapshots.erase(snap_it); flush_deferred_stock(); continue; }

        xr_set<u16> old_ids;
        for (size_t j = 0; j < snap_it->second.item_ids.size(); ++j)
            old_ids.insert(snap_it->second.item_ids[j]);

        u32 deltas = 0;
        for (PIItem item : owner->inventory().m_all)
        {
            if (!item) continue;
            if (old_ids.count(item->object().ID())) continue;

            // Exclude the deferred-stock requester: it gets the complete
            // stock below, and a delta on top would double-spawn on its side.
            broadcast_trade_delta_impl(npc_id, false,
                                       XrrItemSnapshot::from_item(item),
                                       requester);
            ++deltas;
        }

        s_restock_snapshots.erase(snap_it);
        flush_deferred_stock();
        if (deltas)
            Msg("[xrRazom] restock_diff: npc=%u new_items=%u", npc_id, deltas);
    }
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
    s_restock_snapshots.clear();
    s_pending_restocks.clear();
    s_deferred_stock_requests.clear();
}
