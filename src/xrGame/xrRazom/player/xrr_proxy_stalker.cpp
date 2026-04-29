#include "stdafx.h"
#include "pch_script.h"
#include "xrr_proxy_stalker.h"
#include "../core/xrr_engine_bridge.h"
#include "inventory_item.h"
#include "object_handler_planner.h"
#include "stalker_animation_manager.h"

BOOL CProxyStalker::net_Spawn(CSE_Abstract* DC)
{
    if (!inherited::net_Spawn(DC))
        return FALSE;
    // Player-dummy proxies are driven by PLAYER_STATE health;
    // keep them invulnerable to peer-local damage unless FF is on.
    if (!xrr_friendly_fire())
        invulnerable(true);
    DisableTalk();
    DisableTrade();
    return TRUE;
}

void CProxyStalker::Hit(SHit* pHDS)
{
    // Relay to remote actor before the invulnerability gate. CCustomMonster::Hit
    // short-circuits when invulnerable() is true, which would skip the relay.
    // Both directions gate themselves: xrr_relay_npc_hit_to_peer is host→peer,
    // xrr_send_peer_actor_hit is peer→host. Each is no-op on the wrong side.
    // Pass *pHDS (raw, pre-modification) so the receiver runs the full Hit()
    // chain — armor, outfit upgrades, artifacts, bone scale — once on its
    // authoritative actor (Option A: host-side calc).
    xrr_relay_npc_hit_to_peer(ID(), *pHDS);
    xrr_send_peer_actor_hit(ID(), *pHDS);
    inherited::Hit(pHDS);
}

void CProxyStalker::shedule_Update(u32 DT)
{
    VERIFY2(getEnabled() || PPhysicsShell(), *cName());

    // Ensure the object handler planner is initialised so inventory
    // transitions (activate_slot calls from sync code) can proceed.
    if (!CObjectHandler::planner().initialized())
        update_object_handler();

    // Process any pending delayed animation callbacks (e.g. from script queues).
    if (g_Alive())
        animation().play_delayed_callbacks();

    // CCustomMonster trims the NET deque, ticks CEntityAlive, and sets
    // m_dwCurrentTime.  Its xrr_is_mirror_npc guard returns early before any
    // AI or Think() logic — no need to call CAI_Stalker::shedule_Update at all.
    CCustomMonster::shedule_Update(DT);

    // Inventory tick: transitions m_iActiveSlot → m_iNextActiveSlot so weapon
    // slot activations from the sync layer actually show in the proxy's hand.
    if (g_Alive())
    {
        START_PROFILE("stalker/schedule_update/proxy_inventory_owner")
            UpdateInventoryOwner(DT);
        STOP_PROFILE
    }
}

void CProxyStalker::OnItemTake(CInventoryItem* item)
{
    // Proxy planner is suppressed — skip CObjectHandler callbacks that touch it.
    CInventoryOwner::OnItemTake(item);
}

void CProxyStalker::OnItemDrop(CInventoryItem* item, bool just_before_destroy)
{
    // Proxy planner is suppressed — skip CObjectHandler callbacks that touch it.
    CInventoryOwner::OnItemDrop(item, just_before_destroy);
}
