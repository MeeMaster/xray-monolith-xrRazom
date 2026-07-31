#include "stdafx.h"
#include "pch_script.h"
#include "xrr_npc_inventory_queue.h"
#include "xrr_mirror_registry.h"
#include "../net/xrr_net_manager.h"
#include "../sync/xrr_trade_sync.h"   // xrr_apply_npc_snapshot — the one Npc-set applier
#include "Level.h"
#include "../../xrEngine/xr_object_list.h"
#include "InventoryOwner.h"
#include <algorithm>

static constexpr u32 INVENTORY_QUEUE_TIMEOUT_MS = 5000;

// Post-apply settle window (Wave 6 stage 3): how long an applied snapshot still
// counts as "pending" while its spawned items come online. Same value and
// rationale as the avatar side's GEAR_INFLIGHT_MS (xrr_possession.cpp), and
// safely below the arm's ACTIVATE_TIMEOUT_MS (6000): rearm refreshes the arm
// deadline at apply time, so the deadline cannot lapse inside this window.
static constexpr u32 SETTLE_MS = 3000u;

void XrrNpcInventoryQueue::queue(u32 host_id,
                                 xr_vector<XrrItemSnapshot> items,
                                 u32 money, xr_string cfg, bool stock)
{
    Entry e;
    e.host_id     = host_id;
    e.items       = std::move(items);
    e.money       = money;
    e.cfg         = std::move(cfg);
    e.stock       = stock;
    e.deadline_ms = Device.dwTimeGlobal + INVENTORY_QUEUE_TIMEOUT_MS;
    m_entries.push_back(std::move(e));
}

bool XrrNpcInventoryQueue::has_pending(u16 id) const
{
    for (const Entry& e : m_entries)
        if (e.host_id == id) return true;
    auto it = m_settling.find(id);
    return it != m_settling.end() && Device.dwTimeGlobal < it->second;
}

void XrrNpcInventoryQueue::drop(u16 id)
{
    m_entries.erase(
        std::remove_if(m_entries.begin(), m_entries.end(),
            [id](const Entry& e) { return e.host_id == id; }),
        m_entries.end());
    m_settling.erase(id);
}

void XrrNpcInventoryQueue::drain(const MirrorRegistry& mirrors)
{
    if (m_entries.empty()) return;
    if (!g_pGameLevel) return;

    // Per-frame apply budget. The unified reconcile spawns every item in the
    // NPC's inventory (5-15 items typical); an unthrottled dense join (dozens
    // of stalkers at once) can exhaust the heap mid-spawn. A few NPCs per
    // frame lets the allocator catch up at the cost of a fraction of a second
    // before the full join-bulk materializes.
    static constexpr u32 MAX_APPLIES_PER_FRAME = 2;
    u32 applied = 0;

    auto it = m_entries.begin();
    while (it != m_entries.end())
    {
        // resolve_obj covers live AND corpse-on-join mirrors (the set transition
        // keeps the id). Static all.spawn traders are never mirror-registered:
        // their shared entity id IS the local id, so they take the second arm.
        const u16 local_id = static_cast<u16>(it->host_id);
        CObject*  obj      = mirrors.resolve_obj(local_id);
        // local_id 0 would be THIS peer's own actor — never a snapshot target.
        if (!obj && local_id != 0)
        {
            CObject* o = Level().Objects.net_Find(local_id);
            if (o && smart_cast<CInventoryOwner*>(o))
                obj = o;
        }

        if (obj)
        {
            if (applied >= MAX_APPLIES_PER_FRAME)
            {
                ++it;             // defer the rest to the next frame
                continue;
            }
            xrr_apply_npc_snapshot(local_id, it->host_id, it->items, it->money,
                                   it->cfg.c_str(), it->cfg.size(), it->stock);
            // Wave 6 stage 3: the applied items come online frames from now.
            // Keep has_pending() true through that window so the weapon arm
            // waits for them instead of minting a duplicate (see the header).
            m_settling[local_id] = Device.dwTimeGlobal + SETTLE_MS;
            ++applied;
            it = m_entries.erase(it);
            continue;
        }

        if (Device.dwTimeGlobal >= it->deadline_ms)
        {
            Msg("![xrRazom][Client] inventory queue timeout: id=%u (mirror never came online)",
                it->host_id);
            it = m_entries.erase(it);
            continue;
        }

        ++it;
    }
}
