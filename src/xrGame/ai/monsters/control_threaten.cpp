#include "stdafx.h"
#include "control_threaten.h"
#include "BaseMonster/base_monster.h"
#include "control_animation_base.h"
#include "control_direction_base.h"
#include "control_movement_base.h"
#include "../../xrRazom/core/xrr_engine_bridge.h"

void CControlThreaten::reinit()
{
	inherited::reinit();
}

void CControlThreaten::activate()
{
	m_man->capture_pure(this);
	m_man->subscribe(this, ControlCom::eventAnimationEnd);

	// xrRazom mirror short-circuit: skip path_stop / move_stop, ctrl_dir
	// EnemyMan deref (mirror has no enemy), and add_anim_event (which would
	// re-fire on_threaten_execute on the mirror — host-only damage/sound
	// side effects).  Also skip eventAnimationSignal subscription.  Just
	// write the per-monster threaten motion through captured eControlAnimation
	// — m_data.animation was populated by mirror_threaten() with the entity's
	// own m_threaten_anim (snork: stand_threaten_0, pseudogigant: stand_kick_0,
	// etc.).  Engine drives termination via eventAnimationEnd → notify_end.
	if (m_data.mirror_entry_flags != 0xFF)
	{
		m_data.mirror_entry_flags = 0xFF;
		IKinematicsAnimated* skel = smart_cast<IKinematicsAnimated*>(m_object->Visual());
		SControlAnimationData* ctrl_anim = (SControlAnimationData*)m_man->data(this, ControlCom::eControlAnimation);
		VERIFY(ctrl_anim);
		ctrl_anim->global.set_motion(skel->ID_Cycle_Safe(m_data.animation));
		ctrl_anim->global.actual = false;
		return;
	}

	m_man->subscribe(this, ControlCom::eventAnimationSignal);
	m_man->path_stop(this);
	m_man->move_stop(this);


	//////////////////////////////////////////////////////////////////////////
	// set direction
	SControlDirectionData* ctrl_dir = (SControlDirectionData*)m_man->data(this, ControlCom::eControlDir);
	VERIFY(ctrl_dir);
	ctrl_dir->heading.target_speed = 1.f;
	ctrl_dir->heading.target_angle = m_man->direction().angle_to_target(m_object->EnemyMan.get_enemy()->Position());

	//////////////////////////////////////////////////////////////////////////
	IKinematicsAnimated* skel = smart_cast<IKinematicsAnimated*>(m_object->Visual());

	SControlAnimationData* ctrl_anim = (SControlAnimationData*)m_man->data(this, ControlCom::eControlAnimation);
	VERIFY(ctrl_anim);
	ctrl_anim->global.set_motion(skel->ID_Cycle_Safe(m_data.animation));
	ctrl_anim->global.actual = false;

	m_man->animation().add_anim_event(skel->LL_MotionID(m_data.animation), m_data.time,
	                                  CControlAnimation::eAnimationCustom);
}

void CControlThreaten::notify_end()
{
	// Host-only broadcast so the mirror exits its threaten cycle via the same
	// eventThreatenEnd → release → on_release chain.  Mirror-gated to avoid
	// loopback when peer's END handler calls notify_end().
	CBaseMonster* bm = smart_cast<CBaseMonster*>(m_object);
	if (!bm || !bm->xrr_mirror_anim)
		xrr_send_monster_threaten_end(u16(m_object->ID()));

	m_man->notify(ControlCom::eventThreatenEnd, 0);
}


void CControlThreaten::update_schedule()
{
	// xrRazom: mirror's shedule_Update is gated by CBaseMonster::shedule_Update
	// upstream, so this normally won't reach update_schedule on a mirror.
	// Defensive belt-and-suspenders for any future code path that might
	// call here on a mirror — EnemyMan deref would null-crash.
	if (m_object->xrr_mirror_anim) return;

	// update direction (face to enemy here)
	if (m_object->EnemyMan.get_enemy())
	{
		SControlDirectionData* ctrl_dir = (SControlDirectionData*)m_man->data(this, ControlCom::eControlDir);
		VERIFY(ctrl_dir);
		ctrl_dir->heading.target_angle = m_man->direction().angle_to_target(m_object->EnemyMan.get_enemy()->Position());
	}
}

void CControlThreaten::on_release()
{
	m_man->release_pure(this);
	m_man->unsubscribe(this, ControlCom::eventAnimationEnd);
	m_man->unsubscribe(this, ControlCom::eventAnimationSignal);
}

bool CControlThreaten::check_start_conditions()
{
	if (is_active()) return false;
	if (m_man->is_captured_pure()) return false;

	const CEntityAlive* enemy = m_object->EnemyMan.get_enemy();
	if (!enemy) return false;
	// check if faced enemy
	if (!m_man->direction().is_face_target(enemy, PI_DIV_6)) return false;

	return true;
}

void CControlThreaten::on_event(ControlCom::EEventType type, ControlCom::IEventData* dat)
{
	switch (type)
	{
	case ControlCom::eventAnimationEnd:
		notify_end();
		break;
	case ControlCom::eventAnimationSignal:
		{
			// Mirror never subscribes to eventAnimationSignal (short-circuit in
			// activate skips that subscribe), so this branch is host-only —
			// on_threaten_execute fires damage/sound side effects (pseudogigant
			// ground stomp area-hit), which propagate to peers via the normal
			// sound/damage channels.
			SAnimationSignalEventData* event_data = (SAnimationSignalEventData *)dat;
			if (event_data->event_id == CControlAnimation::eAnimationCustom)
				m_object->on_threaten_execute();
			break;
		}
	}
}
