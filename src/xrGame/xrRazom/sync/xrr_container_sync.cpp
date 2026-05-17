#include "stdafx.h"
#include "pch_script.h"
#include "xrr_container_sync.h"
#include "xrr_pda_sync.h"
#include "../net/xrr_net_manager.h"
#include "../net/xrr_net_rpc.h"
#include "../core/xrr_buf.h"
#include "Level.h"
#include "../../xrEngine/xr_object_list.h"
#include "InventoryBox.h"
#include "Inventory_item.h"
#include "entity_alive.h"
#include "GameObject.h"
#include "ai_space.h"
#include "script_engine.h"
#include "InventoryOwner.h"
#include "Inventory.h"
#include "WeaponAmmo.h"
#include "eatable_item.h"
#include "ai_object_location.h"
#include "alife_simulator.h"
#include "alife_object_registry.h"
#include "inventory_upgrade_manager.h"

// ── Suppression map ─────────────────────────────────────────────────────────
// Items currently in a container transfer. Prevents the engine's OnItemDrop /
// OnItemTake callbacks from broadcasting PLAYER_ITEM_DROP / PLAYER_ITEM_PICKUP.
// Time-based: an item stays suppressed for 2s after registration so that
// both the take AND any subsequent auto-destruction (e.g. item_money converting
// rubles to money balance) are caught.

static xr_map<u16, u32> s_suppressed_items;  // item_id → timestamp

static bool is_container_side(CObject* obj)
{
    if (smart_cast<CInventoryBox*>(obj))
        return true;
    CEntityAlive* ea = smart_cast<CEntityAlive*>(obj);
    return ea && !ea->g_Alive();
}

void xrr_suppress_if_container(u16 from_id, u16 to_id, u16 item_id)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_session_active())
        return;

    CObject* from_obj = Level().Objects.net_Find(from_id);
    CObject* to_obj   = Level().Objects.net_Find(to_id);
    if (!from_obj || !to_obj)
        return;

    if (is_container_side(from_obj) || is_container_side(to_obj))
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

// ── Container delta broadcast ────────────────────────────────────────────────

void xrr_notify_container_move(u16 from_id, u16 to_id, u16 item_id)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_session_active())
        return;

    CObject* from_obj = Level().Objects.net_Find(from_id);
    CObject* to_obj   = Level().Objects.net_Find(to_id);
    if (!from_obj || !to_obj)
        return;

    // Classify sides — one must be a container, the other the actor.
    u8  kind          = 0xFF;
    u32 container_id  = 0;
    u8  action        = 0;   // 0 = TAKE, 1 = PUT

    CInventoryBox* from_box = smart_cast<CInventoryBox*>(from_obj);
    CInventoryBox* to_box   = smart_cast<CInventoryBox*>(to_obj);

    if (from_box)
    {
        kind         = 0;   // inv_box
        container_id = from_id;
        action       = 0;   // TAKE from box
    }
    else if (to_box)
    {
        kind         = 0;
        container_id = to_id;
        action       = 1;   // PUT into box
    }
    else
    {
        // Check for dead NPC (corpse)
        CEntityAlive* from_ea = smart_cast<CEntityAlive*>(from_obj);
        CEntityAlive* to_ea   = smart_cast<CEntityAlive*>(to_obj);

        if (from_ea && !from_ea->g_Alive())
        {
            kind         = 1;   // corpse
            container_id = from_id;
            action       = 0;   // TAKE from corpse
        }
        else if (to_ea && !to_ea->g_Alive())
        {
            kind         = 1;
            container_id = to_id;
            action       = 1;   // PUT into corpse
        }
    }

    if (kind == 0xFF)
        return;

    // Resolve the host-side ID for the container.
    u32 host_id = container_id;

    if (!mgr->is_host())
    {
        if (kind == 1)
        {
            const u32 hid = mgr->mirrors().host_id_including_dead(static_cast<u16>(container_id));
            if (hid != 0)
                host_id = hid;
        }
        else if (kind == 0)
        {
            const u32 hid = XrrPdaSync::stash_host_id(static_cast<u16>(container_id));
            if (hid != 0)
                host_id = hid;
        }
    }

    // Read item section + condition.
    CObject* item_obj = Level().Objects.net_Find(item_id);
    if (!item_obj) return;

    CInventoryItem* itm = smart_cast<CInventoryItem*>(item_obj);
    if (!itm) return;

    const char* section   = itm->object().cNameSect().c_str();
    const float condition = itm->GetCondition();
    CWeaponAmmo* ammo     = smart_cast<CWeaponAmmo*>(item_obj);
    const u16 ammo_count  = ammo ? ammo->m_boxCurr : u16(0);
    CEatableItem* eat     = itm->cast_eatable_item();
    const u8 remaining_uses = eat ? eat->GetRemainingUses() : u8(0);

    // Collect upgrades (only meaningful for PUT — TAKE side just needs section+condition).
    const CInventoryItem::Upgrades_type& upgs = itm->upgardes();
    const u8 upg_count = upgs.size() < 255 ? static_cast<u8>(upgs.size()) : u8(255);

    // Serialise CONTAINER_DELTA.
    XrrWriter w;
    w.w_u8(action);
    w.w_u8(kind);
    w.w_u32(host_id);
    w.w_str(section);
    w.w_f32(condition);
    w.w_u16(ammo_count);
    w.w_u8(remaining_uses);
    w.w_u8(upg_count);
    for (u8 ui = 0; ui < upg_count; ++ui)
        w.w_str(upgs[ui].c_str());

    if (mgr->is_host())
        mgr->send_rpc_all(XrrMsgType::CONTAINER_DELTA, w.buf);
    else
        mgr->send_to_host_reliable(XrrMsgType::CONTAINER_DELTA, w.buf);
}

// ── Deferred UI refresh ─────────────────────────────────────────────────────
// Spawned/released items go through the server pipeline asynchronously.
// We wait for the engine to fully process alife_release/create events before
// refreshing the UI. Time-based (ms) so it's framerate-independent.
static constexpr u32 CONTAINER_REFRESH_DELAY_MS = 400;

static u16 s_pending_refresh    = u16(-1);
static u32 s_pending_deadline   = 0;

void xrr_schedule_container_refresh(u16 box_id)
{
    s_pending_refresh  = box_id;
    s_pending_deadline = Device.dwTimeGlobal + CONTAINER_REFRESH_DELAY_MS;
}

void xrr_tick_container_refresh()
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

    if (s_pending_refresh == u16(-1)) return;
    if (Device.dwTimeGlobal < s_pending_deadline) return;

    u16 box_id = s_pending_refresh;
    s_pending_refresh = u16(-1);

    if (!g_pGameLevel) return;

    luabind::functor<void> fn;
    if (ai().script_engine().functor("xrr_net_client.on_container_ui_refresh", fn))
        fn(box_id);
}

// ── Deferred box send (host-side) ───────────────────────────────────────────
// try_spawn_treasure creates alife entities that need one server update tick
// before they appear in CInventoryBox::m_items. 150ms covers a few frames
// with margin while staying imperceptible to the peer.
static constexpr u32 BOX_SPAWN_DELAY_MS  = 100;
static constexpr u32 CORPSE_SEND_DELAY_MS = 250;

struct DeferredBoxSend
{
    HSteamNetConnection conn;
    u16                 box_id;
    u32                 deadline;
    u8                  kind;
    bool                is_treasure;
    bool                solicited;
};

static xr_vector<DeferredBoxSend> s_deferred_box_sends;

void xrr_schedule_deferred_box_send(HSteamNetConnection peer_conn, u16 box_id, bool is_treasure, bool solicited, u8 kind)
{
    const u32 delay = (kind == 1) ? CORPSE_SEND_DELAY_MS : BOX_SPAWN_DELAY_MS;
    s_deferred_box_sends.push_back({peer_conn, box_id, Device.dwTimeGlobal + delay, kind, is_treasure, solicited});
}

void xrr_tick_deferred_box_send()
{
    if (s_deferred_box_sends.empty()) return;
    const u32 now = Device.dwTimeGlobal;

    for (auto it = s_deferred_box_sends.begin(); it != s_deferred_box_sends.end(); )
    {
        if (now >= it->deadline)
        {
            xrr_send_container_contents(it->conn, it->box_id, it->kind, it->is_treasure, it->solicited);
            it = s_deferred_box_sends.erase(it);
        }
        else
            ++it;
    }
}

void xrr_force_destroy_object(u16 id)
{
    if (!g_pGameLevel) return;
    CObject* obj = Level().Objects.net_Find(id);
    if (!obj) return;

    // If a server entity exists, the normal event pipeline works.
    CSE_Abstract* se = (ai().get_alife())
        ? ai().alife().objects().object(id, true)
        : nullptr;

    if (se)
    {
        CObject* parent = obj->H_Parent();
        if (parent)
        {
            NET_Packet R;
            R.w_begin(M_EVENT);
            R.w_u32(Level().timeServer());
            R.w_u16(GE_OWNERSHIP_REJECT);
            R.w_u16(parent->ID());
            R.w_u16(id);
            Level().Send(R, net_flags(TRUE, TRUE));
        }
        NET_Packet P;
        P.w_begin(M_EVENT);
        P.w_u32(Level().timeServer());
        P.w_u16(GE_DESTROY);
        P.w_u16(id);
        Level().Send(P, net_flags(TRUE, TRUE));
        return;
    }

    // Orphan: game_object exists but has no server entity.
    // The event pipeline can't process GE_DESTROY without one, so detach
    // from parent and queue for deferred destruction.
    Msg("[xrRazom] force_destroy_object: orphan path id=%u", id);

    if (obj->H_Parent())
    {
        // Properly remove from parent's CInventory (all containers + slots)
        // to prevent dangling pointers. DropItem with just_before_destroy=true
        // skips gameplay side effects; dont_create_shell=true skips physics.
        CInventoryOwner* io = smart_cast<CInventoryOwner*>(obj->H_Parent());
        CInventoryItem*  ii = smart_cast<CInventoryItem*>(obj);
        CGameObject*     go = smart_cast<CGameObject*>(obj);
        if (io && ii && go && ii->m_pInventory)
            io->inventory().DropItem(go, true, true);

        obj->H_SetParent(NULL, true);
    }

    obj->setVisible(FALSE);
    obj->setEnabled(FALSE);
    obj->setDestroy(TRUE);
}

// ── Deferred item property queue ────────────────────────────────────────────
// Spawned items go through the server pipeline asynchronously — the game_object
// doesn't exist yet when alife().create() returns. This queue retries until the
// object comes online, then applies condition/ammo/remaining_uses.

struct PendingItemProps
{
    u16              item_id;
    float            condition;
    u16              ammo_count;
    u8               remaining_uses;
    u32              deadline;
    xr_vector<xr_string> upgrades;
};

static xr_vector<PendingItemProps> s_pending_props;

void xrr_defer_item_props(u16 item_id, float condition, u16 ammo_count, u8 remaining_uses,
                          const xr_vector<xr_string>& upgrades)
{
    PendingItemProps p;
    p.item_id        = item_id;
    p.condition      = condition;
    p.ammo_count     = ammo_count;
    p.remaining_uses = remaining_uses;
    p.deadline       = Device.dwTimeGlobal + 2000;
    p.upgrades       = upgrades;
    s_pending_props.push_back(std::move(p));
}

void xrr_tick_pending_item_props()
{
    if (s_pending_props.empty()) return;
    const u32 now = Device.dwTimeGlobal;

    auto write = s_pending_props.begin();
    for (auto read = s_pending_props.begin(); read != s_pending_props.end(); ++read)
    {
        CObject* obj = Level().Objects.net_Find(read->item_id);
        if (!obj)
        {
            if (now <= read->deadline)
            {
                if (write != read) *write = std::move(*read);
                ++write;
            }
            continue;
        }

        CInventoryItem* itm = smart_cast<CInventoryItem*>(obj);
        if (itm)
            itm->SetCondition(read->condition);
        if (read->ammo_count > 0)
        {
            CWeaponAmmo* ammo = smart_cast<CWeaponAmmo*>(obj);
            if (ammo) ammo->m_boxCurr = read->ammo_count;
        }
        if (read->remaining_uses > 0)
        {
            CEatableItem* eat = itm ? itm->cast_eatable_item() : nullptr;
            if (eat) eat->SetRemainingUses(read->remaining_uses);
        }
        if (!read->upgrades.empty() && itm && ai().get_alife())
        {
            auto& umgr = ai().alife().inventory_upgrade_manager();
            for (const auto& upg_str : read->upgrades)
            {
                shared_str upg(upg_str.c_str());
                if (!itm->has_upgrade(upg))
                    umgr.upgrade_install(*itm, upg, true);
            }
        }
    }
    s_pending_props.erase(write, s_pending_props.end());
}

// Defined in alife_simulator_script.cpp — the same wrapper Lua's alife():create() calls.
// Handles the online-parent case via Process_spawn instead of raw spawn_item.
extern CSE_Abstract* CALifeSimulator__spawn_item2(
    CALifeSimulator* self, LPCSTR section, const Fvector& position,
    u32 level_vertex_id, GameGraph::_GRAPH_ID game_vertex_id,
    ALife::_OBJECT_ID id_parent);

// ── Container item release ──────────────────────────────────────────────────
// Matches CALifeSimulator__release (the Lua alife():release() binding):
//   online  → GE_DESTROY event through Level().Send() pipeline
//   offline → alife()->release(se, true) direct call
//   orphan  → xrr_force_destroy_object fallback

static void container_release_item(u16 item_id)
{
    if (ai().get_alife())
    {
        CSE_Abstract* se = ai().alife().objects().object(item_id, true);
        if (se)
        {
            CSE_ALifeObject* ao = smart_cast<CSE_ALifeObject*>(se);
            if (ao && ao->m_bOnline)
            {
                NET_Packet P;
                P.w_begin(M_EVENT);
                P.w_u32(Level().timeServer());
                P.w_u16(GE_DESTROY);
                P.w_u16(item_id);
                Level().Send(P, net_flags(TRUE, TRUE));
                return;
            }
            const_cast<CALifeSimulator*>(ai().get_alife())->release(se, true);
            return;
        }
    }
    xrr_force_destroy_object(item_id);
}

// ── Corpse reconciliation (C++ fast-path) ───────────────────────────────────
// Called directly from handle_container_contents when kind==1.
// Parses host items from the wire reader, builds peer inventory map from
// CInventoryOwner::inventory(), reconciles by section, applies properties.

void xrr_reconcile_corpse(u16 host_id, u16 item_count, XrrReader& rd, u32 money)
{
    // --- Parse host items from wire ---
    struct HostItem
    {
        xr_string section;
        float     condition;
        u16       ammo_count;
        u8        remaining_uses;
    };

    xr_vector<HostItem> host_items;
    host_items.reserve(item_count);

    for (u16 i = 0; i < item_count; ++i)
    {
        XrrStrView sec = rd.r_str();
        float cnd      = rd.r_f32();
        u16   ammo     = rd.r_u16();
        u8    ruses    = rd.r_u8();
        if (!rd.good()) break;
        if (sec.len == 0 || (sec.len == 9 && memcmp(sec.ptr, "_invalid_", 9) == 0))
            continue;

        HostItem hi;
        hi.section        = xr_string(sec.ptr, sec.len);
        hi.condition      = cnd;
        hi.ammo_count     = ammo;
        hi.remaining_uses = ruses;
        host_items.push_back(hi);
    }

    if (rd.good() && (rd.end - rd.p) >= 4)
        money = rd.r_u32();

    // --- Translate mirror ID ---
    XrrNetManager* mgr = XrrNetManager::get();
    u16 local_id = host_id;
    if (mgr && !mgr->is_host())
    {
        u16 cid = mgr->mirrors().client_id_including_dead(host_id);
        if (cid != u16(-1))
            local_id = cid;
    }

    CObject* cont_obj = Level().Objects.net_Find(local_id);
    if (!cont_obj)
    {
        Msg("![xrRazom] reconcile_corpse: not found id=%u (host=%u)", local_id, host_id);
        return;
    }

    CInventoryOwner* owner = smart_cast<CInventoryOwner*>(cont_obj);
    if (!owner)
    {
        Msg("![xrRazom] reconcile_corpse: not CInventoryOwner id=%u", local_id);
        return;
    }

    // --- Build peer inventory map ---
    struct PeerItem { u16 id; float condition; u16 ammo_count; u8 remaining_uses; };
    typedef xr_vector<PeerItem> PeerItemVec;
    xr_map<xr_string, PeerItemVec> peer_map;

    for (TIItemContainer::iterator it = owner->inventory().m_all.begin();
         it != owner->inventory().m_all.end(); ++it)
    {
        PIItem item = *it;
        if (!item) continue;
        PeerItem pi;
        pi.id             = item->object().ID();
        pi.condition      = item->GetCondition();
        CWeaponAmmo* ammo = smart_cast<CWeaponAmmo*>(&item->object());
        pi.ammo_count     = ammo ? ammo->m_boxCurr : u16(0);
        CEatableItem* eat = item->cast_eatable_item();
        pi.remaining_uses = eat ? eat->GetRemainingUses() : u8(0);
        peer_map[item->object().cNameSect().c_str()].push_back(pi);
    }

    // --- Build host map (section → pointers into host_items) ---
    xr_map<xr_string, xr_vector<HostItem*>> host_map;
    for (size_t i = 0; i < host_items.size(); ++i)
        host_map[host_items[i].section].push_back(&host_items[i]);

    // --- Reconcile ---
    CGameObject* go = smart_cast<CGameObject*>(cont_obj);
    Fvector pos  = cont_obj->Position();
    u32     lvid = go ? go->ai_location().level_vertex_id() : 0;
    u16     gvid = go ? go->ai_location().game_vertex_id() : 0;

    u32 kept = 0, updated = 0, spawned = 0, released = 0;

    for (xr_map<xr_string, xr_vector<HostItem*>>::iterator hm_it = host_map.begin();
         hm_it != host_map.end(); ++hm_it)
    {
        const xr_string& section = hm_it->first;
        xr_vector<HostItem*>& host_entries = hm_it->second;

        xr_map<xr_string, PeerItemVec>::iterator peer_it = peer_map.find(section);
        PeerItemVec* peer_items = (peer_it != peer_map.end()) ? &peer_it->second : nullptr;
        u32 peer_count = peer_items ? static_cast<u32>(peer_items->size()) : 0;
        u32 keep_count = std::min(static_cast<u32>(host_entries.size()), peer_count);

        for (u32 i = 0; i < keep_count; ++i)
        {
            ++kept;
            PeerItem& pe  = (*peer_items)[i];
            HostItem* he  = host_entries[i];

            CObject* obj = Level().Objects.net_Find(pe.id);
            if (!obj) continue;

            CInventoryItem* itm = smart_cast<CInventoryItem*>(obj);
            if (itm && pe.condition != he->condition)
            {
                itm->SetCondition(he->condition);
                ++updated;
            }
            if (he->ammo_count > 0 && pe.ammo_count != he->ammo_count)
            {
                CWeaponAmmo* a = smart_cast<CWeaponAmmo*>(obj);
                if (a) { a->m_boxCurr = he->ammo_count; ++updated; }
            }
            if (he->remaining_uses > 0 && pe.remaining_uses != he->remaining_uses)
            {
                CEatableItem* eat = itm ? itm->cast_eatable_item() : nullptr;
                if (eat) { eat->SetRemainingUses(he->remaining_uses); ++updated; }
            }
        }

        for (u32 i = keep_count; i < static_cast<u32>(host_entries.size()); ++i)
        {
            HostItem* he = host_entries[i];
            CALifeSimulator* alife = const_cast<CALifeSimulator*>(ai().get_alife());
            CSE_Abstract* se = alife
                ? CALifeSimulator__spawn_item2(alife, he->section.c_str(), pos, lvid, gvid, local_id)
                : nullptr;
            if (se)
            {
                ++spawned;
                xrr_defer_item_props(se->ID, he->condition, he->ammo_count, he->remaining_uses);
            }
        }

        if (peer_items)
        {
            for (u32 i = keep_count; i < peer_count; ++i)
            {
                container_release_item((*peer_items)[i].id);
                ++released;
            }
        }

        if (peer_it != peer_map.end())
            peer_map.erase(peer_it);
    }

    for (xr_map<xr_string, PeerItemVec>::iterator rm_it = peer_map.begin();
         rm_it != peer_map.end(); ++rm_it)
    {
        for (size_t i = 0; i < rm_it->second.size(); ++i)
        {
            container_release_item(rm_it->second[i].id);
            ++released;
        }
    }

    // --- Money sync ---
    u32 cur_money = owner->get_money();
    if (cur_money != money)
        owner->set_money(money, false);

    // --- Set death_dropped flag via Lua ---
    if (go)
    {
        luabind::functor<void> fn;
        if (ai().script_engine().functor("se_save_var", fn))
            fn(local_id, go->cName().c_str(), "death_dropped", true);
    }

    // --- Schedule UI refresh ---
    xrr_schedule_container_refresh(local_id);

    Msg("[xrRazom] reconcile_corpse: kept=%u updated=%u spawned=%u released=%u money=%u",
        kept, updated, spawned, released, money);
}

// ── Inventory-box reconciliation (C++ fast-path) ────────────────────────────
// Mirrors xrr_reconcile_corpse but iterates CInventoryBox::m_items.
// No money sync, no death_dropped flag.

void xrr_reconcile_box(u16 host_id, u16 item_count, XrrReader& rd)
{
    // --- Parse host items from wire ---
    struct HostItem
    {
        xr_string section;
        float     condition;
        u16       ammo_count;
        u8        remaining_uses;
    };

    xr_vector<HostItem> host_items;
    host_items.reserve(item_count);

    for (u16 i = 0; i < item_count; ++i)
    {
        XrrStrView sec = rd.r_str();
        float cnd      = rd.r_f32();
        u16   ammo     = rd.r_u16();
        u8    ruses    = rd.r_u8();
        if (!rd.good()) break;
        if (sec.len == 0 || (sec.len == 9 && memcmp(sec.ptr, "_invalid_", 9) == 0))
            continue;

        HostItem hi;
        hi.section        = xr_string(sec.ptr, sec.len);
        hi.condition      = cnd;
        hi.ammo_count     = ammo;
        hi.remaining_uses = ruses;
        host_items.push_back(hi);
    }

    // --- Translate host ID → local ID (peer stash map) ---
    XrrNetManager* mgr = XrrNetManager::get();
    u16 local_id = host_id;
    if (mgr && !mgr->is_host())
    {
        u16 sid = XrrPdaSync::stash_local_id(host_id);
        if (sid != u16(-1))
            local_id = sid;
    }

    CObject* cont_obj = Level().Objects.net_Find(local_id);
    if (!cont_obj)
    {
        Msg("![xrRazom] reconcile_box: not found id=%u (host=%u)", local_id, host_id);
        return;
    }

    CInventoryBox* box = smart_cast<CInventoryBox*>(cont_obj);
    if (!box)
    {
        Msg("![xrRazom] reconcile_box: not CInventoryBox id=%u", local_id);
        return;
    }

    // --- Build peer inventory map from box->m_items ---
    struct PeerItem { u16 id; float condition; u16 ammo_count; u8 remaining_uses; };
    typedef xr_vector<PeerItem> PeerItemVec;
    xr_map<xr_string, PeerItemVec> peer_map;

    for (xr_vector<u16>::iterator it = box->m_items.begin(); it != box->m_items.end(); ++it)
    {
        CObject* item_obj = Level().Objects.net_Find(*it);
        if (!item_obj) continue;
        CInventoryItem* itm = smart_cast<CInventoryItem*>(item_obj);
        if (!itm) continue;

        PeerItem pi;
        pi.id             = *it;
        pi.condition      = itm->GetCondition();
        CWeaponAmmo* ammo = smart_cast<CWeaponAmmo*>(item_obj);
        pi.ammo_count     = ammo ? ammo->m_boxCurr : u16(0);
        CEatableItem* eat = itm->cast_eatable_item();
        pi.remaining_uses = eat ? eat->GetRemainingUses() : u8(0);
        peer_map[itm->object().cNameSect().c_str()].push_back(pi);
    }

    // --- Build host map (section → pointers into host_items) ---
    xr_map<xr_string, xr_vector<HostItem*>> host_map;
    for (size_t i = 0; i < host_items.size(); ++i)
        host_map[host_items[i].section].push_back(&host_items[i]);

    // --- Reconcile ---
    CGameObject* go = smart_cast<CGameObject*>(cont_obj);
    Fvector pos  = cont_obj->Position();
    u32     lvid = go ? go->ai_location().level_vertex_id() : 0;
    u16     gvid = go ? go->ai_location().game_vertex_id() : 0;

    u32 kept = 0, updated = 0, spawned = 0, released = 0;

    for (xr_map<xr_string, xr_vector<HostItem*>>::iterator hm_it = host_map.begin();
         hm_it != host_map.end(); ++hm_it)
    {
        const xr_string& section = hm_it->first;
        xr_vector<HostItem*>& host_entries = hm_it->second;

        xr_map<xr_string, PeerItemVec>::iterator peer_it = peer_map.find(section);
        PeerItemVec* peer_items = (peer_it != peer_map.end()) ? &peer_it->second : nullptr;
        u32 peer_count = peer_items ? static_cast<u32>(peer_items->size()) : 0;
        u32 keep_count = std::min(static_cast<u32>(host_entries.size()), peer_count);

        for (u32 i = 0; i < keep_count; ++i)
        {
            ++kept;
            PeerItem& pe  = (*peer_items)[i];
            HostItem* he  = host_entries[i];

            CObject* obj = Level().Objects.net_Find(pe.id);
            if (!obj) continue;

            CInventoryItem* itm = smart_cast<CInventoryItem*>(obj);
            if (itm && pe.condition != he->condition)
            {
                itm->SetCondition(he->condition);
                ++updated;
            }
            if (he->ammo_count > 0 && pe.ammo_count != he->ammo_count)
            {
                CWeaponAmmo* a = smart_cast<CWeaponAmmo*>(obj);
                if (a) { a->m_boxCurr = he->ammo_count; ++updated; }
            }
            if (he->remaining_uses > 0 && pe.remaining_uses != he->remaining_uses)
            {
                CEatableItem* eat = itm ? itm->cast_eatable_item() : nullptr;
                if (eat) { eat->SetRemainingUses(he->remaining_uses); ++updated; }
            }
        }

        for (u32 i = keep_count; i < static_cast<u32>(host_entries.size()); ++i)
        {
            HostItem* he = host_entries[i];
            CALifeSimulator* alife = const_cast<CALifeSimulator*>(ai().get_alife());
            CSE_Abstract* se = alife
                ? CALifeSimulator__spawn_item2(alife, he->section.c_str(), pos, lvid, gvid, local_id)
                : nullptr;
            if (se)
            {
                ++spawned;
                xrr_defer_item_props(se->ID, he->condition, he->ammo_count, he->remaining_uses);
            }
        }

        if (peer_items)
        {
            for (u32 i = keep_count; i < peer_count; ++i)
            {
                container_release_item((*peer_items)[i].id);
                ++released;
            }
        }

        if (peer_it != peer_map.end())
            peer_map.erase(peer_it);
    }

    for (xr_map<xr_string, PeerItemVec>::iterator rm_it = peer_map.begin();
         rm_it != peer_map.end(); ++rm_it)
    {
        for (size_t i = 0; i < rm_it->second.size(); ++i)
        {
            container_release_item(rm_it->second[i].id);
            ++released;
        }
    }

    // --- Schedule UI refresh ---
    xrr_schedule_container_refresh(local_id);

    Msg("[xrRazom] reconcile_box: kept=%u updated=%u spawned=%u released=%u",
        kept, updated, spawned, released);
}

// ── Single-item container delta (C++ fast-path) ────────────────────────────
// TAKE: find first item matching section + condition, release it.
// PUT:  spawn item in container, defer property application.

void xrr_apply_container_delta(u8 action, u8 kind, u16 local_cont_id,
                               const char* section, u16 sec_len,
                               float condition, u16 ammo_count, u8 remaining_uses,
                               const xr_vector<xr_string>& upgrades)
{
    CObject* cont_obj = Level().Objects.net_Find(local_cont_id);
    if (!cont_obj)
    {
        Msg("[xrRazom] apply_container_delta: container not found id=%u", local_cont_id);
        return;
    }

    xr_string sec_str(section, sec_len);

    if (action == 0) // TAKE
    {
        u16 found_id = u16(-1);

        if (kind == 0) // inventory box
        {
            CInventoryBox* box = smart_cast<CInventoryBox*>(cont_obj);
            if (!box) return;

            for (xr_vector<u16>::iterator it = box->m_items.begin();
                 it != box->m_items.end(); ++it)
            {
                CObject* item_obj = Level().Objects.net_Find(*it);
                if (!item_obj) continue;
                CInventoryItem* itm = smart_cast<CInventoryItem*>(item_obj);
                if (!itm) continue;
                if (xr_strcmp(itm->object().cNameSect().c_str(), sec_str.c_str()) != 0)
                    continue;
                float diff = itm->GetCondition() - condition;
                if (diff < 0) diff = -diff;
                if (diff < 0.02f)
                {
                    found_id = *it;
                    break;
                }
            }
        }
        else // corpse
        {
            CInventoryOwner* owner = smart_cast<CInventoryOwner*>(cont_obj);
            if (!owner) return;

            for (TIItemContainer::iterator it = owner->inventory().m_all.begin();
                 it != owner->inventory().m_all.end(); ++it)
            {
                PIItem item = *it;
                if (!item) continue;
                if (xr_strcmp(item->object().cNameSect().c_str(), sec_str.c_str()) != 0)
                    continue;
                float diff = item->GetCondition() - condition;
                if (diff < 0) diff = -diff;
                if (diff < 0.02f)
                {
                    found_id = item->object().ID();
                    break;
                }
            }
        }

        if (found_id != u16(-1))
            container_release_item(found_id);
    }
    else if (action == 1) // PUT
    {
        CGameObject* go = smart_cast<CGameObject*>(cont_obj);
        Fvector pos  = cont_obj->Position();
        u32     lvid = go ? go->ai_location().level_vertex_id() : 0;
        u16     gvid = go ? go->ai_location().game_vertex_id() : 0;

        CALifeSimulator* alife = const_cast<CALifeSimulator*>(ai().get_alife());
        CSE_Abstract* se = alife
            ? CALifeSimulator__spawn_item2(alife, sec_str.c_str(), pos, lvid, gvid, local_cont_id)
            : nullptr;
        if (se)
            xrr_defer_item_props(se->ID, condition, ammo_count, remaining_uses, upgrades);
    }
}

// ── Deferred corpse broadcast (host-side) ───────────────────────────────────
// After xrr_ensure_corpse_loot spawns items via alife():create(), we need a
// server update tick for them to materialize before broadcasting to all peers.

struct DeferredCorpseBroadcast
{
    u16 npc_id;
    u32 deadline;
};

static xr_vector<DeferredCorpseBroadcast> s_deferred_corpse_broadcasts;

void xrr_schedule_corpse_broadcast(u16 npc_id)
{
    for (const auto& e : s_deferred_corpse_broadcasts)
        if (e.npc_id == npc_id) return;
    s_deferred_corpse_broadcasts.push_back({npc_id, Device.dwTimeGlobal + CORPSE_SEND_DELAY_MS});
}

void xrr_tick_deferred_corpse_broadcast()
{
    if (s_deferred_corpse_broadcasts.empty()) return;
    const u32 now = Device.dwTimeGlobal;

    for (auto it = s_deferred_corpse_broadcasts.begin(); it != s_deferred_corpse_broadcasts.end(); )
    {
        if (now >= it->deadline)
        {
            xrr_broadcast_container_contents(it->npc_id, 1);
            it = s_deferred_corpse_broadcasts.erase(it);
        }
        else
            ++it;
    }
}

// ── Synced-container tracking (peer-side) ───────────────────────────────────

static xr_set<u16> s_synced_containers;

void xrr_mark_container_synced(u16 box_id)    { s_synced_containers.insert(box_id); }
bool xrr_is_container_synced(u16 box_id)      { return s_synced_containers.count(box_id) > 0; }
void xrr_clear_synced_containers()            { s_synced_containers.clear(); s_deferred_box_sends.clear(); s_deferred_corpse_broadcasts.clear(); }

// ── Outbound sends ──────────────────────────────────────────────────────────

void xrr_request_container_contents(u16 id, u8 kind)
{
    Msg("[xrRazom] request_container_contents ENTER: id=%u kind=%u", id, kind);

    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr) return;

    u16 wire_id = id;

    if (kind == 1 && !mgr->is_host())
    {
        const u32 hid = mgr->mirrors().host_id_including_dead(id);
        if (hid != 0)
            wire_id = static_cast<u16>(hid);
    }

    if (kind == 0 && !mgr->is_host())
    {
        const u32 hid = XrrPdaSync::stash_host_id(id);
        if (hid != 0)
            wire_id = static_cast<u16>(hid);
    }

    if (xrr_is_container_synced(wire_id))
    {
        Msg("[xrRazom] request_container_contents: BLOCKED by synced flag id=%u wire_id=%u kind=%u",
            id, wire_id, kind);
        return;
    }

    Msg("[xrRazom] request_container_contents: sending id=%u wire_id=%u kind=%u",
        id, wire_id, kind);
    XrrWriter w;
    w.w_u16(wire_id);
    w.w_u8(kind);
    mgr->send_to_host_reliable(XrrMsgType::CONTAINER_REQUEST, w.buf);
}

void xrr_send_container_contents(HSteamNetConnection peer_conn, u16 id, u8 kind, bool is_treasure, bool solicited)
{
    if (!g_pGameLevel) return;

    CObject* obj = Level().Objects.net_Find(id);
    if (!obj)
    {
        Msg("![xrRazom] send_container_contents: object not found id=%u kind=%u", id, kind);
        return;
    }

    // Bit 1 of the kind byte carries the treasure flag so the peer can fire
    // the "Stash found" notification on first take.
    const u8 wire_kind = kind | (is_treasure ? 0x02 : 0x00) | (solicited ? 0x04 : 0x00);

    XrrWriter w;
    w.w_u16(id);
    w.w_u8(wire_kind);

    u16 sent_count = 0;

    if (kind == 0)
    {
        CInventoryBox* box = smart_cast<CInventoryBox*>(obj);
        if (!box)
        {
            Msg("![xrRazom] send_container_contents: not a box id=%u", id);
            return;
        }
        sent_count = static_cast<u16>(box->m_items.size());
        w.w_u16(sent_count);
        for (u16 item_id : box->m_items)
        {
            CObject* itm_obj = Level().Objects.net_Find(item_id);
            CInventoryItem* itm = itm_obj ? smart_cast<CInventoryItem*>(itm_obj) : nullptr;
            if (itm)
            {
                w.w_str(itm->object().cNameSect().c_str());
                w.w_f32(itm->GetCondition());
                CWeaponAmmo* ammo = smart_cast<CWeaponAmmo*>(itm_obj);
                w.w_u16(ammo ? ammo->m_boxCurr : u16(0));
                CEatableItem* eat = itm->cast_eatable_item();
                w.w_u8(eat ? eat->GetRemainingUses() : u8(0));
            }
            else
            {
                w.w_str("_invalid_");
                w.w_f32(1.0f);
                w.w_u16(0);
                w.w_u8(0);
            }
        }
    }
    else
    {
        CInventoryOwner* owner = smart_cast<CInventoryOwner*>(obj);
        if (!owner)
        {
            Msg("![xrRazom] send_container_contents: not an inventory owner id=%u", id);
            return;
        }
        for (PIItem item : owner->inventory().m_all)
            if (item && !item->IsInvalid()) ++sent_count;

        w.w_u16(sent_count);
        for (PIItem item : owner->inventory().m_all)
        {
            if (!item || item->IsInvalid()) continue;
            w.w_str(item->object().cNameSect().c_str());
            w.w_f32(item->GetCondition());
            CWeaponAmmo* ammo = smart_cast<CWeaponAmmo*>(&item->object());
            w.w_u16(ammo ? ammo->m_boxCurr : u16(0));
            CEatableItem* eat = item->cast_eatable_item();
            w.w_u8(eat ? eat->GetRemainingUses() : u8(0));
        }
        w.w_u32(static_cast<u32>(owner->get_money()));
    }

    Msg("[xrRazom] send_container_contents: id=%u kind=%u solicited=%d items=%u",
        id, kind, solicited ? 1 : 0, static_cast<u32>(sent_count));

    XrrRpcDispatcher::send_reliable(peer_conn, XrrMsgType::CONTAINER_CONTENTS, w.buf);
}

void xrr_broadcast_container_contents(u16 id, u8 kind)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host()) return;
    XrrPlayerManager* pm = mgr->get_player_manager();
    if (!pm || pm->peers().empty()) return;
    Msg("[xrRazom] broadcast_container_contents: id=%u kind=%u peers=%u",
        id, kind, static_cast<u32>(pm->peers().size()));
    for (const auto& p : pm->peers())
        xrr_send_container_contents(p.conn, id, kind);
}
