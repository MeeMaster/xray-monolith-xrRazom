#include "stdafx.h"
#include "pch_script.h"
#include "xrr_npc_inventory_queue.h"
#include "xrr_mirror_registry.h"
#include "../net/xrr_net_manager.h"
#include "../sync/xrr_trade_sync.h"   // xrr_apply_npc_snapshot — the one Npc-set applier
#include "Level.h"
#include "../../xrEngine/xr_object_list.h"
#include "InventoryOwner.h"

static constexpr u32 INVENTORY_QUEUE_TIMEOUT_MS = 5000;

// Post-apply settle window (Wave 6 stage 3): how long an applied snapshot still
// counts as "pending" while its spawned items come online. Same value and
// rationale as the avatar side's GEAR_INFLIGHT_MS (xrr_possession.cpp), and
// safely below the arm's ACTIVATE_TIMEOUT_MS (6000): rearm refreshes the arm
// deadline at apply time, so the deadline cannot lapse inside this window.
static constexpr u32 SETTLE_MS = 3000u;

void XrrNpcInventoryQueue::queue(u32 sync_uid, u32 host_id,
                                 xr_vector<XrrItemSnapshot> items,
                                 u32 money, xr_string cfg, bool stock)
{
    Entry e;
    e.sync_uid    = sync_uid;
    e.host_id     = host_id;
    e.items       = std::move(items);
    e.money       = money;
    e.cfg         = std::move(cfg);
    e.stock       = stock;
    e.deadline_ms = Device.dwTimeGlobal + INVENTORY_QUEUE_TIMEOUT_MS;
    m_entries.push_back(std::move(e));
}

bool XrrNpcInventoryQueue::has_pending(u32 sync_uid) const
{
    for (const Entry& e : m_entries)
        if (e.sync_uid == sync_uid) return true;
    auto it = m_settling.find(sync_uid);
    return it != m_settling.end() && Device.dwTimeGlobal < it->second;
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
        // The sync-uid map persists across death (move_to_dead keeps it), so a
        // single uid lookup resolves both live and corpse-on-join mirrors — no
        // separate dead-table path needed. Static all.spawn traders are never
        // mirror-registered: their shared entity id IS the local id.
        u16      local_id = mirrors.client_id_by_uid(it->sync_uid);
        CObject* obj      = (local_id != u16(-1))
            ? Level().Objects.net_Find(local_id)
            : nullptr;
        if (!obj && it->host_id)
        {
            CObject* o = Level().Objects.net_Find(static_cast<u16>(it->host_id));
            if (o && smart_cast<CInventoryOwner*>(o))
            {
                local_id = static_cast<u16>(it->host_id);
                obj = o;
            }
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
            m_settling[it->sync_uid] = Device.dwTimeGlobal + SETTLE_MS;
            ++applied;
            it = m_entries.erase(it);
            continue;
        }

        if (Device.dwTimeGlobal >= it->deadline_ms)
        {
            Msg("![xrRazom][Client] inventory queue timeout: uid=%u (mirror never came online)",
                it->sync_uid);
            it = m_entries.erase(it);
            continue;
        }

        ++it;
    }
}
