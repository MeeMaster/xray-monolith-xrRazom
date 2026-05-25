#include "stdafx.h"
#include "control_animation_base.h"
#include "control_animation.h"
#include "control_direction_base.h"
#include "control_movement_base.h"
#include "BaseMonster/base_monster.h"
#include "../../CharacterPhysicsSupport.h"
#include "../../PHMovementControl.h"
#include "../../detail_path_manager.h"
#include "monster_velocity_space.h"
#include "control_path_builder_base.h"
#include "../../xrRazom/core/xrr_engine_bridge.h"

// DEBUG purpose only
char* dbg_anim_name_table[] = {
	"eAnimStandIdle",
	"eAnimStandTurnLeft",
	"eAnimStandTurnRight",

	"eAnimSitIdle",
	"eAnimLieIdle",

	"eAnimSitToSleep",
	"eAnimLieToSleep",
	"eAnimStandSitDown",
	"eAnimStandLieDown",
	"eAnimLieStandUp",
	"eAnimSitStandUp",
	"eAnimStandLieDownEat",
	"eAnimSitLieDown",
	"eAnimLieSitUp",
	"eAnimSleepStandUp",

	"eAnimWalkFwd",
	"eAnimWalkBkwd",
	"eAnimWalkTurnLeft",
	"eAnimWalkTurnRight",

	"eAnimRun",
	"eAnimRunTurnLeft",
	"eAnimRunTurnRight",
	"eAnimFastTurn",

	"eAnimAttack",
	"eAnimAttackFromBack",
	"eAnimAttackRun",

	"eAnimEat",
	"eAnimSleep",
	"eAnimDie",

	"eAnimDragCorpse",
	"eAnimCheckCorpse",
	"eAnimScared",
	"eAnimAttackJump",

	"eAnimLookAround",

	"eAnimJump",
	"eAnimSteal",

	"eAnimJumpStart",
	"eAnimJumpGlide",
	"eAnimJumpFinish",

	"eAnimJumpLeft",
	"eAnimJumpRight",

	"eAnimStandDamaged",
	"eAnimWalkDamaged",
	"eAnimRunDamaged",

	"eAnimSniff",
	"eAnimHowling",
	"eAnimThreaten",

	"eAnimMiscAction_00",
	"eAnimMiscAction_01",

	"eAnimUpperStandIdle",
	"eAnimUpperStandTurnLeft",
	"eAnimUpperStandTurnRight",

	"eAnimStandToUpperStand",
	"eAnimUppperStandToStand",

	"eAnimUpperWalkFwd",
	"eAnimUpperThreaten",
	"eAnimUpperAttack",

	"eAnimAttackPsi",

	"eAnimTeleRaise",
	"eAnimTeleFire",
	"eAnimGraviPrepare",
	"eAnimGraviFire",

	"eAnimCount",
	"eAnimUndefined"
};


//////////////////////////////////////////////////////////////////////////
// m_tAction processing
//////////////////////////////////////////////////////////////////////////

void CControlAnimationBase::update_frame()
{
	update();

	// raise event on velocity bounce
	CheckVelocityBounce();
}

// xrRazom diagnostic toggle: skip the peer-side jump FSM entirely so we can
// rule out its interaction with the locomotion sync. With this on, mirrors
// will NOT play the jump anim during attacks — only locomotion+turn anims.
// Used for narrowing down the perma-freeze cause.
static const bool XRR_MIRROR_DISABLE_JUMP_FSM = true;

// xrRazom diagnostic: heartbeat for mirror update_frame to verify it's
// actually being called for monsters that appear frozen. Logs every N ticks
// per monster, plus the relevant state at that moment.
static const bool XRR_TRACE_MIRROR_UPDATE = true;

void CControlAnimationBase::update()
{
	enum { XRR_JP_DONE = 0, XRR_JP_PREP_SET = 1, XRR_JP_PREP_WAIT = 2,
	       XRR_JP_GLIDE_SET = 3, XRR_JP_GLIDE_WAIT = 4,
	       XRR_JP_GROUND_SET = 5, XRR_JP_GROUND_WAIT = 6 };

	if (XRR_TRACE_MIRROR_UPDATE && m_object->xrr_mirror_anim)
	{
		// One emission every ~60 ticks per monster to confirm update() is firing.
		// Tagged with current motion + sync so we can see if state is stale.
		static std::unordered_map<u32, u32> s_last_log_tick;
		const u32 oid = (u32)m_object->ID();
		const u32 now = Device.dwFrame;
		const u32 last = s_last_log_tick.count(oid) ? s_last_log_tick[oid] : 0;
		if (now - last >= 60)
		{
			s_last_log_tick[oid] = now;
			Msg("[xrRazom][mirror-upd] id=%u frame=%u motion=%d override=%d "
				"sync=%u mirror_jump=%u m_state_atk=%d",
				oid, now,
				(int)cur_anim_info().get_motion(),
				(int)get_override_animation(),
				(unsigned)m_object->xrr_turn_sync,
				(unsigned)m_object->xrr_mirror_jump,
				(int)m_state_attack);
		}
	}

	if (!XRR_MIRROR_DISABLE_JUMP_FSM && m_object->xrr_mirror_jump)
	{
		auto* jc = m_object->com_man().get_jump_control();
		if (!jc) { m_object->xrr_mirror_jump = XRR_JP_DONE; }
		else
		{
			auto* ctrl_data = (SControlAnimationData*)m_man->data(this, ControlCom::eControlAnimation);
			switch (m_object->xrr_mirror_jump)
			{
			case XRR_JP_PREP_SET:
			{
				MotionID mot = jc->setup_data().state_prepare.motion;
				if (!mot.valid())
					mot = jc->setup_data().state_prepare_in_move.motion;
				if (mot.valid() && ctrl_data)
				{
					ctrl_data->global.set_motion(mot);
					ctrl_data->global.actual = false;
					m_object->xrr_mirror_jump = XRR_JP_PREP_WAIT;
					m_object->xrr_mirror_jump_t = Device.dwTimeGlobal;
				}
				else
					m_object->xrr_mirror_jump = XRR_JP_GLIDE_SET;
				break;
			}
			case XRR_JP_PREP_WAIT:
			{
				bool done = false;
				if (ctrl_data && ctrl_data->global.blend)
				{
					if (!ctrl_data->global.blend->playing)
						done = true;
					else if (ctrl_data->global.blend->timeCurrent >= ctrl_data->global.blend->timeTotal * 0.9f)
						done = true;
				}
				if (!done && Device.dwTimeGlobal - m_object->xrr_mirror_jump_t > 600)
					done = true;
				if (done)
					m_object->xrr_mirror_jump = XRR_JP_GLIDE_SET;
				break;
			}
			case XRR_JP_GLIDE_SET:
			{
				MotionID mot = jc->setup_data().state_glide.motion;
				if (mot.valid() && ctrl_data)
				{
					ctrl_data->global.set_motion(mot);
					ctrl_data->global.actual = false;
				}
				m_object->xrr_mirror_jump = XRR_JP_GLIDE_WAIT;
				m_object->xrr_mirror_jump_t = Device.dwTimeGlobal;
				break;
			}
			case XRR_JP_GLIDE_WAIT:
			{
				u32 glide_elapsed = Device.dwTimeGlobal - m_object->xrr_mirror_jump_t;
				if (m_object->xrr_mirror_jump_ground_seen)
					m_object->xrr_mirror_jump = XRR_JP_GROUND_SET;
				else if (glide_elapsed > 8000)
					m_object->xrr_mirror_jump = XRR_JP_GROUND_SET;
				break;
			}
			case XRR_JP_GROUND_SET:
			{
				MotionID mot = jc->setup_data().state_ground.motion;
				if (mot.valid() && ctrl_data)
				{
					ctrl_data->global.set_motion(mot);
					ctrl_data->global.actual = false;
					m_object->xrr_mirror_jump = XRR_JP_GROUND_WAIT;
					m_object->xrr_mirror_jump_t = Device.dwTimeGlobal;
				}
				else
					m_object->xrr_mirror_jump = XRR_JP_DONE;
				break;
			}
			case XRR_JP_GROUND_WAIT:
			{
				bool done = false;
				if (ctrl_data && ctrl_data->global.blend)
				{
					if (!ctrl_data->global.blend->playing)
						done = true;
					else if (ctrl_data->global.blend->timeCurrent >= ctrl_data->global.blend->timeTotal * 0.9f)
						done = true;
				}
				if (!done && Device.dwTimeGlobal - m_object->xrr_mirror_jump_t > 1500)
					done = true;
				if (done)
					m_object->xrr_mirror_jump = XRR_JP_DONE;
				break;
			}
			}
			if (m_object->xrr_mirror_jump)
			{
				prev_motion = eAnimUndefined;
				return;
			}
		}
	}

	if (m_state_attack && m_override_animation == eAnimUndefined
		&& !m_object->xrr_mirror_anim) return;

	// Установка Yaw
	if (m_object->control().path_builder().is_moving_on_path() && m_object->path().enabled())
	{
		m_object->dir().use_path_direction(((spec_params & ASP_MOVE_BKWD) == ASP_MOVE_BKWD));
	}

	SelectAnimation();
	// xrRazom: mirrors derive position from the NET deque interp, not from
	// vanilla move().set_velocity(anim_vel.linear). Letting SelectVelocities
	// run on mirrors mis-phases the step manager against external position
	// drive — feels like the monster is sliding rather than animating.
	if (m_override_animation == eAnimUndefined && !m_object->xrr_mirror_anim)
		SelectVelocities();

	// применить
	if (prev_motion != cur_anim_info().get_motion())
	{
		prev_motion = cur_anim_info().get_motion();
		select_animation();
	}
}

void CControlAnimationBase::clear_override_animation()
{
	if (m_object->xrr_mirror_anim) return;
	m_override_animation = eAnimUndefined;
	m_override_animation_index = (u32)-1;
}

void CControlAnimationBase::xrr_clear_override_animation_force()
{
	m_override_animation = eAnimUndefined;
	m_override_animation_index = (u32)-1;
}

void xrr_force_clear_override_animation(CBaseMonster* bm)
{
	if (!bm) return;
	bm->anim().xrr_clear_override_animation_force();
}

void CControlAnimationBase::set_override_animation(EMotionAnim anim, u32 index)
{
	if (m_override_animation == anim) return;
	if (!m_anim_storage[anim]) return;

	m_override_animation = anim;
	m_override_animation_index = index;
}

void CControlAnimationBase::set_override_animation_script(EMotionAnim anim, u32 index)
{
	if (m_override_animation == anim) return;

	if (!m_anim_storage[anim])
	{
		Msg("![CControlAnimationBase] wrong animation id.");
		return;
	}

	if (m_anim_storage[anim]->count < index)
	{
		Msg("![CControlAnimationBase] wrong animation index.");
		return;
	}

	m_override_animation = anim;
	m_override_animation_index = index;
}

void CControlAnimationBase::set_override_animation(pcstr name)
{
	for (u32 anim_type = 0;
	     anim_type < m_anim_storage.size();
	     ++anim_type)
	{
		SAnimItem const* const anim_item = m_anim_storage[anim_type];

		if (!anim_item)
			continue;

		pcstr anim_name = anim_item->target_name.c_str();
		if (strstr(name, anim_name ? anim_name : "") == name)
		{
			pcstr const anim_index_string = name + anim_item->target_name.size();

			u32 anim_index = 0;
			sscanf(anim_index_string, "%d", &anim_index);
			set_override_animation((EMotionAnim)anim_type, anim_index);

			return;
		}
	}

	Msg("![CControlAnimationBase] override animation %s not found.", name);
}

//////////////////////////////////////////////////////////////////////////
// SelectAnimation
// In:	path, target_yaw, m_tAction
// Out:	установить анимацию в cur_anim_info().motion
void CControlAnimationBase::SelectAnimation()
{
	// Lain: added
	if (m_override_animation != eAnimUndefined)
	{
		SetCurAnim(m_override_animation);
		return;
	}

	EAction action = m_tAction;

	if (m_object->control().path_builder().is_moving_on_path() &&
		m_object->path().enabled())
	{
		action = GetActionFromPath();
	}

	cur_anim_info().set_motion(m_tMotions[action].anim);

	m_object->CheckSpecParams(spec_params);

	if (prev_motion != cur_anim_info().get_motion())
		if (CheckTransition(prev_motion, cur_anim_info().get_motion())) return;

	CheckReplacedAnim();
	m_object->xrr_turn = 0;
	SetTurnAnimation();
}

#define MOVE_TURN_ANGLE		deg(30)

void CControlAnimationBase::SetTurnAnimation()
{
	// xrRazom: mirrors have no synced direction().yaw_target, so vanilla's
	// delta_yaw would be unreliable and fire spurious turns. Turn intent comes
	// from the host via m_object->xrr_turn_sync, written by
	// apply_monster_locomotion. This branch re-asserts the stand-turn each
	// SelectAnimation pass — same persistence model as m_bRunTurnLeft/Right —
	// so vanilla's per-tick SelectAnimation→set_motion(StandIdle) reset doesn't
	// stomp the turn anim.
	if (m_object->xrr_mirror_anim)
	{
		const u8 cur_ts = m_object->xrr_turn_sync;
		const int motion_before = (int)cur_anim_info().get_motion();
		if (cur_ts == 1)
			m_object->SetTurnAnimation(true);
		else if (cur_ts == 2)
			m_object->SetTurnAnimation(false);
		const int motion_after = (int)cur_anim_info().get_motion();

		// Diagnostic: log when our SetCurAnim *should* have flipped motion
		// (sync set) but didn't. Edge-throttled per monster to avoid spam.
		if (cur_ts != 0 && motion_before == motion_after)
		{
			static std::unordered_map<u32, u32> s_last_log;
			const u32 oid = (u32)m_object->ID();
			const u32 now = Device.dwFrame;
			const u32 last = s_last_log.count(oid) ? s_last_log[oid] : 0;
			if (now - last >= 30)
			{
				s_last_log[oid] = now;
				Msg("[xrRazom][turn-NOOP] id=%u frame=%u sync=%u motion=%d "
					"override=%d (SetCurAnim didn't change motion)",
					oid, now, (unsigned)cur_ts,
					motion_before, (int)get_override_animation());
			}
		}
		return;
	}

	float yaw_current, yaw_target;
	m_man->direction().get_heading(yaw_current, yaw_target);
	float delta_yaw = angle_difference(yaw_target, yaw_current);

	bool turn_left = true;
	if (from_right(yaw_target, yaw_current)) turn_left = false;

	EPState anim_state = GetState(cur_anim_info().get_motion());
	if (IsStandCurAnim() && (anim_state == PS_STAND) && (!fis_zero(delta_yaw)))
	{
		m_object->SetTurnAnimation(turn_left);
		return;
	}

	if (m_object->control().path_builder().is_moving_on_path() && m_object->path().enabled() && (delta_yaw >
		MOVE_TURN_ANGLE))
	{
		m_object->SetTurnAnimation(turn_left);
		return;
	}
}

//////////////////////////////////////////////////////////////////////////
// SelectVelocities
// In:	path, target_yaw, анимация
// Out:	установить linear и angular velocities,
//		по скорости движения выбрать финальную анимацию из Velocity_Chain
//		установить скорость анимации в соответствие с физ скоростью
void CControlAnimationBase::SelectVelocities()
{
	// получить скорости движения по пути
	bool b_moving = m_object->control().path_builder().is_moving_on_path();
	SMotionVel path_vel;
	path_vel.set(0.f, 0.f);
	SMotionVel anim_vel;
	anim_vel.set(0.f, 0.f);

	if (b_moving)
	{
		u32 cur_point_velocity_index = m_object->movement().detail().path()[m_object
		                                                                    ->movement().detail().
		                                                                    curr_travel_point_index()].velocity;

		u32 next_point_velocity_index = u32(-1);
		if (m_object->movement().detail().path().size() > m_object->movement().detail().curr_travel_point_index() + 1)
			next_point_velocity_index = m_object->movement().detail().path()[m_object
			                                                                 ->movement().detail().
			                                                                 curr_travel_point_index() + 1].velocity;

		// если сейчас стоит на месте и есть след точка (т.е. должен быть в движении),
		// то реализовать поворот на месте, а дальше форсировать скорость со следующей точки
		if ((cur_point_velocity_index == MonsterMovement::eVelocityParameterStand) && (next_point_velocity_index !=
			u32(-1)))
		{
			if (!m_object->control().direction().is_turning())
				cur_point_velocity_index = next_point_velocity_index;
		}

		const CDetailPathManager::STravelParams& current_velocity = m_object
		                                                            ->movement().detail().velocity(
			                                                            cur_point_velocity_index);
		path_vel.set(_abs(current_velocity.linear_velocity), current_velocity.real_angular_velocity);
	}

	SAnimItem* item_it = m_anim_storage[cur_anim_info().get_motion()];
	VERIFY(item_it);

	// получить скорости движения по анимации
	anim_vel.set(item_it->velocity.velocity.linear, item_it->velocity.velocity.angular_real);

	//	// проверить на совпадение
	//	R_ASSERT(fsimilar(path_vel.linear,	anim_vel.linear));
	//	R_ASSERT(fsimilar(path_vel.angular,	anim_vel.angular));

	// установка линейной скорости
	if (m_object->state_invisible)
	{
		// если невидимый, то установить скорость из пути
		m_object->move().set_velocity(_abs(path_vel.linear));
	}
	else
	{
		if (fis_zero(_abs(anim_vel.linear))) stop_now();
		else
		{
			// - проверить на возможность торможения
			if (!accel_check_braking(-2.f, _abs(anim_vel.linear)))
			{
				m_object->move().set_velocity(_abs(anim_vel.linear));
				//no braking mode
			}
			else
			{
				m_object->move().stop_accel();
				//braking mode
			}
		}
	}

	// финальная корректировка скорости анимации по физической скорости


	if (!m_object->state_invisible && !fis_zero(anim_vel.linear))
	{
		EMotionAnim new_anim;
		float a_speed;

		if (accel_chain_get(m_man->movement().real_velocity(), cur_anim_info().get_motion(), new_anim, a_speed))
		{
			cur_anim_info().set_motion(new_anim);

			if (a_speed < 0.5f) a_speed += 0.5f;

			cur_anim_info().speed._set_target(a_speed);
		}
		else
			cur_anim_info().speed._set_target(-1.f);
	}
	else
		cur_anim_info().speed._set_target(-1.f);

	set_animation_speed();

	// установка угловой скорости
	if (m_object->state_invisible)
		m_object->dir().set_heading_speed(path_vel.angular);
	else
	{
		item_it = m_anim_storage[cur_anim_info().get_motion()];
		VERIFY(item_it);

		// Melee?
		if (m_tAction == ACT_ATTACK)
		{
			float vel = item_it->velocity.velocity.angular_real;
			m_object->dir().set_heading_speed(vel * m_object->m_melee_rotation_factor);
			// todo: make as an external factor
		}
		else
			m_object->dir().set_heading_speed(item_it->velocity.velocity.angular_real);
	}
}

#define VELOCITY_BOUNCE_THRESHOLD 1.5f

void CControlAnimationBase::CheckVelocityBounce()
{
	Fvector temp_vec;
	m_object->character_physics_support()->movement()->GetCharacterVelocity(temp_vec);
	float prev_speed = m_prev_character_velocity;
	float cur_speed = temp_vec.magnitude();

	// prepare
	if (fis_zero(prev_speed)) prev_speed = 0.01f;
	if (fis_zero(cur_speed)) cur_speed = 0.01f;

	float ratio = ((prev_speed > cur_speed) ? (prev_speed / cur_speed) : (cur_speed / prev_speed));

	if (ratio > VELOCITY_BOUNCE_THRESHOLD)
	{
		if (prev_speed > cur_speed) ratio = -ratio;

		// prepare event
		SEventVelocityBounce event(ratio);
		m_man->notify(ControlCom::eventVelocityBounce, &event);
	}
	m_prev_character_velocity = cur_speed;
}


void CControlAnimationBase::ScheduledInit()
{
	spec_params = 0;
	accel_deactivate();
}
