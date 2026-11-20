////////////////////////////////////////////////////////////////////////////
//	Module 		: stalker_animation_manager_impl.h
//	Created 	: 16.11.2003
//  Modified 	: 16.11.2005
//	Author		: Dmitriy Iassenev
//	Description : Stalker animation manager inline functions
////////////////////////////////////////////////////////////////////////////

#pragma once

#include "CharacterPhysicsSupport.h"
#include "object_handler_planner.h"

// xrRazom: a bare declaration keeps this header free of xrRazom includes.
class CEntity;
bool xrr_peer_world_live(const CEntity* entity);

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
	// xrRazom: weapon_strapped() rewrites strapped_mode from the planner's property,
	// which a mirror's idle planner leaves at its default; the stream sets it.
	if (xrr_peer_world_live(&object()))
		return (m_weapon->strapped_mode());
	return (object().CObjectHandler::weapon_strapped(m_weapon));
}

IC u32 CStalkerAnimationManager::mirror_planner_state() const
{
	if (!xrr_peer_world_live(&object()))
		return object().CObjectHandler::planner().current_action_state_id();
	// xrRazom: a mirror's planner never runs. u32(-1) (nothing received yet) matches
	// no assign_torso_animation case, so it takes the mental-state base pose.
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
