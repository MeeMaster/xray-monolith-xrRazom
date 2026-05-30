#pragma once

#include "xrRazom/core/xrr_engine_bridge.h"  // xrr_is_mirror_npc

IC bool CCustomMonster::angle_lerp_bounds(float& a, float b, float c, float d)
{
	if (c * d >= angle_difference(a, b))
	{
		a = b;
		return (true);
	}

	angle_lerp(a, b, c, d);

	return (false);
};

IC void CCustomMonster::vfNormalizeSafe(Fvector& Vector)
{
	float fMagnitude = Vector.magnitude();
	if (fMagnitude > EPS_L)
	{
		Vector.x /= fMagnitude;
		Vector.y /= fMagnitude;
		Vector.z /= fMagnitude;
	}
	else
	{
		Vector.x = 1.f;
		Vector.y = 0.f;
		Vector.z = 0.f;
	}
}

ICF bool left_angle(float y1, float y2)
{
	return (_sin(y1) * _cos(y2) - _sin(y2) * _cos(y1) <= 0.f);
}

IC CMemoryManager& CCustomMonster::memory() const
{
	VERIFY(m_memory_manager);
	return (*m_memory_manager);
}

IC CMovementManager& CCustomMonster::movement() const
{
	VERIFY(m_movement_manager);
	return (*m_movement_manager);
}

IC CSoundPlayer& CCustomMonster::sound() const
{
	VERIFY(m_sound_player);
	return (*m_sound_player);
}

IC CSound_UserDataVisitor* CCustomMonster::sound_user_data_visitor() const
{
	VERIFY(m_sound_user_data_visitor);
	return (m_sound_user_data_visitor);
}

IC float CCustomMonster::panic_threshold() const
{
	return (m_panic_threshold);
}

IC float CCustomMonster::client_update_fdelta() const
{
	return ((float)m_client_update_delta / 1000.f);
}

IC const u32& CCustomMonster::client_update_delta() const
{
	return (m_client_update_delta);
}

IC const u32& CCustomMonster::last_client_update_time() const
{
	return (m_last_client_update_time);
}

IC const u32& CCustomMonster::critical_wound_type() const
{
	return (m_critical_wound_type);
}

IC bool CCustomMonster::critically_wounded()
{
	return (m_critical_wound_type != u32(-1));
}

IC void CCustomMonster::critical_wounded_state_stop()
{
	m_critical_wound_type = u32(-1);
}

IC void CCustomMonster::invulnerable(const bool& invulnerable)
{
	// xrRazom: block false-writes from local scripts on both player-dummy proxies
	// and NPC mirrors. stalker_generic.update_invulnerability reads the NPC's logic
	// INI every tick and calls invulnerable(false/true) — for mirrors this would
	// override the host-authoritative value synced by the AI broadcast. Only the
	// network apply path may change the flag on mirrors; it uses set_invulnerable_direct.
	if (!invulnerable)
	{
		// Player-dummy proxies are always invulnerable to local damage: their
		// health is peer-authoritative (PLAYER_STATE) and PvP flows through the
		// relay in CProxyStalker::Hit. Block local false-writes unconditionally so
		// the avatar can never start taking — or computing — its own damage.
		if (xrr_is_player_dummy(ID()))
			return;
		if (xrr_is_mirror_npc(ID()))
			return;
	}
	m_invulnerable = invulnerable;
}

IC bool CCustomMonster::invulnerable() const
{
	return (m_invulnerable);
}

IC void CCustomMonster::set_invulnerable_direct(bool v)
{
	m_invulnerable = v;
}

IC moving_object* CCustomMonster::get_moving_object() const
{
	VERIFY2(m_moving_object, make_string("object [%d][%s]",ID(),*cName()));
	return (m_moving_object);
}
