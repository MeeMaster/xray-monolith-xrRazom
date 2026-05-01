#include "stdafx.h"
#include "pch_script.h"
#include "../net/xrr_net_manager.h"
#include "../core/xrr_buf.h"
#include "../core/xrr_lua_call.h"
#include "Level.h"
#include "../../xrEngine/xr_object_list.h"

// ── NPC inventory replication: host → peer ────────────────────────────────────
// Host sends a serialised inventory string per stalker; peer queues it (mirror
// may not be online for several ticks after ALIFE_ONLINE_BULK), then drains to
// Lua OnNpcInventory once Level().Objects.net_Find resolves the mirror.

static constexpr u32 INVENTORY_QUEUE_TIMEOUT_MS = 5000;

void XrrNetManager::send_npc_inventory(u64 peer_netid, u32 host_id, u16 client_id, const char* items_data)
{
    XrrWriter w;
    w.w_u32(host_id);
    w.w_u16(client_id);
    w.w_str(items_data);  // JSON-like string: "section1:count1:cond1,section2:count2:cond2,..."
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

void XrrNetManager::drain_pending_inventories(lua_State* L)
{
    if (m_pending_inventories.empty()) return;
    if (!g_pGameLevel || !L) return;

    auto it = m_pending_inventories.begin();
    while (it != m_pending_inventories.end())
    {
        const u16 client_id = m_mirrors.client_id(it->host_id);
        const bool mirror_online =
            (client_id != u16(-1)) && (Level().Objects.net_Find(client_id) != nullptr);

        if (mirror_online)
        {
            lua_pushnumber (L, it->host_id);
            lua_pushnumber (L, client_id);
            lua_pushlstring(L, it->items_data.c_str(), it->items_data.length());
            xrr_lua_call_safe(L, "OnNpcInventory", 3);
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
