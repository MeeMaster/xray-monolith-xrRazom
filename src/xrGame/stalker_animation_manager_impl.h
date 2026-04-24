////////////////////////////////////////////////////////////////////////////
//	Module 		: stalker_animation_manager_impl.h
//	Created 	: 16.11.2003
//  Modified 	: 16.11.2005
//	Author		: Dmitriy Iassenev
//	Description : Stalker animation manager inline functions
////////////////////////////////////////////////////////////////////////////

#pragma once

#include "CharacterPhysicsSupport.h"
#include "xrRazom/core/xrr_engine_bridge.h"
#include "object_handler_planner.h"

IC CStalkerAnimationManager::EBodyState CStalkerAnimationManager::body_state() const
{
	return (object().movement().body_state());
}

IC void CStalkerAnimationManager::fill_object_info()
{
	CInventoryItem* item = object().inventory().ActiveItem();
	VERIFY(item);
	m_weapon = smart_cast<CWeapon*>(item);
	m_missile = smart_cast<CMissile*>(item);
}

IC bool CStalkerAnimationManager::strapped() const
{
	VERIFY(m_weapon);
	// Peer mirrors: CObjectHandler::weapon_strapped() calls actualize_strap_mode(),
	// which overwrites m_strapped_mode from planner().m_storage.property(...)
	// every frame.  The planner never runs on mirrors, so the property is stuck
	// at its default (false), and our RPC-set strapped_mode gets clobbered.
	// Trust the last value written by the AI-state-stream handler instead.
	if (xrr_is_mirror_npc(object().ID()))
		return (m_weapon->strapped_mode());
	return (object().CObjectHandler::weapon_strapped(m_weapon));
}

IC u32 CStalkerAnimationManager::mirror_planner_state() const
{
	// Non-mirrors: read the real planner (host-owned NPCs run their planner normally).
	if (!xrr_is_mirror_npc(object().ID()))
		return object().CObjectHandler::planner().current_action_state_id();
	// Mirrors: planner never runs; return the network-synced override.
	// u32(-1) = not yet received — falls through the assign_torso_animation switch
	// (no case matches u32(-1)) to the Layer 1 mental-state-based base-pose path.
	return m_mirror_planner_state;
}

IC u32 CStalkerAnimationManager::object_slot() const
{
	if (m_weapon)
		return (m_weapon->animation_slot());

	if (m_missile)
		return (m_missile->animation_slot());

	return (0);
}
