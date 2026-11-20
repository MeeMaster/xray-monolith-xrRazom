////////////////////////////////////////////////////////////////////////////
//	Module 		: alife_trader.cpp
//	Created 	: 03.09.2003
//  Modified 	: 03.09.2003
//	Author		: Dmitriy Iassenev
//	Description : ALife trader class
////////////////////////////////////////////////////////////////////////////

#include "stdafx.h"
#include "xrServer_Objects_ALife_Monsters.h"
#include "ai_space.h"
#include "alife_simulator.h"
#include "alife_object_registry.h"
#include "xrRazom/bridge/xrr_bridge_world.h"  // xrRazom

void CSE_ALifeTrader::spawn_supplies()
{
	// xrRazom: as CSE_ALifeObject::spawn_supplies, and for the trader-abstract PDA,
	// which skips that guard. Not on the abstract: the actor keeps its PDA.
	if (xrr_peer_world_build_active())
		return;
	inherited1::spawn_supplies();
	inherited2::spawn_supplies();
}

u32 CSE_ALifeTrader::dwfGetItemCost(CSE_ALifeInventoryItem* tpALifeInventoryItem)
{
#pragma todo("Dima to Dima : correct price for non-artefact objects")
	CSE_ALifeItemArtefact* l_tpALifeItemArtefact = smart_cast<CSE_ALifeItemArtefact*>(tpALifeInventoryItem);
	if (!l_tpALifeItemArtefact)
		return (tpALifeInventoryItem->m_dwCost);

	u32 l_dwPurchasedCount = 0;
#pragma todo("Dima to Dima : optimize this cycle by keeping additional data structure with bought items")
	{
		ALife::OBJECT_IT i = children.begin();
		ALife::OBJECT_IT e = children.end();
		for (; i != e; ++i)
			if (!xr_strcmp(ai().alife().objects().object(*i)->s_name, l_tpALifeItemArtefact->s_name))
				++l_dwPurchasedCount;
	}
	return (tpALifeInventoryItem->m_dwCost);
}

void CSE_ALifeTrader::add_online(const bool& update_registries)
{
	CSE_ALifeTraderAbstract::add_online(update_registries);
}

void CSE_ALifeTrader::add_offline(const xr_vector<ALife::_OBJECT_ID>& saved_children, const bool& update_registries)
{
	CSE_ALifeTraderAbstract::add_offline(saved_children, update_registries);
}
