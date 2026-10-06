#include "stdafx.h"
#include "pch_script.h"
#include "xrr_mirror_registry.h"
#include "Torch.h"
#include "Inventory.h"
#include "inventory_item.h"
#include "InventoryOwner.h"
#include "GameObject.h"
#include "Level.h"
#include "ai/stalker/ai_stalker.h"

// By section, as sr_light picks it: a headlamp in an NPC's stock or loot is a
// CTorch too, and the host's scan must agree with this one.
static CTorch* head_torch(CInventoryOwner* io)
{
    for (CInventoryItem* item : io->inventory().m_all)
    {
        CTorch* torch = item ? item->cast_torch() : nullptr;
        if (torch && 0 == xr_strcmp(torch->cNameSect().c_str(), "device_torch"))
            return torch;
    }
    return nullptr;
}

// The torch is re-checked, not trusted: it can be replaced while this mirror
// receives no entry, or come back from a peer-side offline.
static bool npc_torch_state_holds(CAI_Stalker* st, const NpcTorchState& state, bool on)
{
    if (state.on != on) return false;
    if (state.item_id == u16(-1)) return !on;

    CObject* obj   = Level().Objects.net_Find(state.item_id);
    CTorch*  torch = obj ? smart_cast<CTorch*>(obj) : nullptr;
    return torch && torch->H_Parent() == st && torch->torch_active() == on;
}

// The light only: ITEM_STATE's INV_F_ATTACHED owns the attach, as for any item.
void MirrorRegistry::apply_npc_torch(CAI_Stalker* st, bool on)
{
    const u16 client_id = static_cast<u16>(st->ID());
    const auto it = m_npc_torches.find(client_id);
    if (it != m_npc_torches.end() && npc_torch_state_holds(st, it->second, on))
        return;

    CTorch* torch = head_torch(st);
    if (!torch)
    {
        if (!on) m_npc_torches[client_id] = NpcTorchState{};
        return;
    }

    torch->Switch(on);
    m_npc_torches[client_id] = NpcTorchState{ static_cast<u16>(torch->ID()), on };
}

void MirrorRegistry::put_out_npc_torch(u16 client_id)
{
    m_npc_torches.erase(client_id);
    if (!g_pGameLevel) return;
    if (CAI_Stalker* st = smart_cast<CAI_Stalker*>(Level().Objects.net_Find(client_id)))
        if (CTorch* torch = head_torch(st))
            torch->Switch(false);
}
