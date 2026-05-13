#include "stdafx.h"
#include "pch_script.h"
#include "../net/xrr_net_manager.h"
#include "../core/xrr_buf.h"
#include "../sync/xrr_container_sync.h"
#include "Level.h"
#include "../../xrEngine/xr_object_list.h"
#include "InventoryOwner.h"
#include "Inventory.h"
#include "Inventory_item.h"
#include "PhysicsShellHolder.h"
#include "GameObject.h"
#include "ai_space.h"
#include "ai_object_location.h"
#include "alife_simulator.h"
#include "alife_object_registry.h"

// ── NPC inventory replication: host → peer ────────────────────────────────────
// Host sends a serialised inventory string per stalker; peer queues it (mirror
// may not be online for several ticks after ALIFE_ONLINE_BULK), then applies
// the inventory directly in C++ once Level().Objects.net_Find resolves the mirror.

static constexpr u32 INVENTORY_QUEUE_TIMEOUT_MS = 5000;

extern CSE_Abstract* CALifeSimulator__spawn_item2(
    CALifeSimulator* self, LPCSTR section, const Fvector& position,
    u32 level_vertex_id, GameGraph::_GRAPH_ID game_vertex_id,
    ALife::_OBJECT_ID id_parent);

void XrrNetManager::send_npc_inventory(u64 peer_netid, u32 host_id, u16 client_id, const char* items_data)
{
    XrrWriter w;
    w.w_u32(host_id);
    w.w_u16(client_id);
    w.w_str(items_data);
    send_rpc_to(peer_netid, XrrMsgType::ALIFE_NPC_INVENTORY, w.buf);
}

void XrrNetManager::queue_npc_inventory(u32 host_id, pcstr items_data)
{
    PendingInventory e;
    e.host_id     = host_id;
    e.items_data  = items_data ? items_data : "";
    e.deadline_ms = Device.dwTimeGlobal + INVENTORY_QUEUE_TIMEOUT_MS;
    m_pending_inventories.push_back(std::move(e));
}

// Parse "section1:count1:cond1,section2:count2:cond2,..." and apply to mirror NPC.
static void apply_inventory_from_string(CObject* obj, u16 client_id, const xr_string& items_data)
{
    if (items_data.empty()) return;

    CInventoryOwner* io = smart_cast<CInventoryOwner*>(obj);
    if (!io) return;

    // --- Clear non-outfit/non-helmet items (same pattern as drain_pending_mirror_setups) ---
    xr_vector<u16> to_release;
    for (TIItemContainer::iterator it_item = io->inventory().m_all.begin();
         it_item != io->inventory().m_all.end(); ++it_item)
    {
        CInventoryItem* item = *it_item;
        if (!item) continue;
        pcstr sec = item->object().cNameSect().c_str();
        if (std::strncmp(sec, "outfit_", 7) != 0 && std::strncmp(sec, "helm_", 5) != 0)
            to_release.push_back(item->object().ID());
    }

    const CALifeSimulator* ca = ai().get_alife();
    CALifeSimulator* alife = const_cast<CALifeSimulator*>(ca);
    if (alife)
    {
        for (size_t i = 0; i < to_release.size(); ++i)
        {
            CSE_Abstract* item_se = ca->objects().object(to_release[i], true);
            if (item_se)
                alife->release(item_se, true);
        }
    }

    // --- Parse items and spawn ---
    CGameObject* go = smart_cast<CGameObject*>(obj);
    Fvector pos  = obj->Position();
    u32     lvid = go ? go->ai_location().level_vertex_id() : 0;
    u16     gvid = go ? go->ai_location().game_vertex_id() : 0;

    const char* p = items_data.c_str();
    while (*p)
    {
        // section (until ':' or ',' or '\0')
        const char* sec_start = p;
        while (*p && *p != ':' && *p != ',') ++p;
        if (p == sec_start) { if (*p) ++p; continue; }
        xr_string section(sec_start, static_cast<size_t>(p - sec_start));

        // count (skip — display-only, always spawn one)
        if (*p == ':')
        {
            ++p;
            while (*p && *p != ':' && *p != ',') ++p;
        }

        // condition
        float cond = 1.0f;
        if (*p == ':')
        {
            ++p;
            const char* cond_start = p;
            while (*p && *p != ',' && *p != ':') ++p;
            if (p > cond_start)
                cond = static_cast<float>(atof(cond_start));
        }

        // upgrades (optional 4th field: "upg1|upg2|...")
        xr_vector<xr_string> upgrades;
        if (*p == ':')
        {
            ++p;
            while (*p && *p != ',')
            {
                const char* upg_start = p;
                while (*p && *p != '|' && *p != ',') ++p;
                if (p > upg_start)
                    upgrades.emplace_back(upg_start, static_cast<size_t>(p - upg_start));
                if (*p == '|') ++p;
            }
        }

        // advance past comma
        if (*p == ',') ++p;

        // Spawn item in mirror's inventory
        if (!alife) continue;
        CSE_Abstract* se = CALifeSimulator__spawn_item2(
            alife, section.c_str(), pos, lvid, gvid, client_id);
        if (se)
        {
            xrr_defer_item_props(se->ID, cond, 0, 0, upgrades);
        }
    }
}

void XrrNetManager::drain_pending_inventories()
{
    if (m_pending_inventories.empty()) return;
    if (!g_pGameLevel) return;

    auto it = m_pending_inventories.begin();
    while (it != m_pending_inventories.end())
    {
        const u16 client_id = m_mirrors.client_id(it->host_id);
        CObject* obj = (client_id != u16(-1))
            ? Level().Objects.net_Find(client_id)
            : nullptr;

        if (obj)
        {
            apply_inventory_from_string(obj, client_id, it->items_data);
            it = m_pending_inventories.erase(it);
            continue;
        }

        if (Device.dwTimeGlobal >= it->deadline_ms)
        {
            Msg("![xrRazom][Client] inventory queue timeout: host_id=%u (mirror never came online)",
                it->host_id);
            it = m_pending_inventories.erase(it);
            continue;
        }

        ++it;
    }
}
