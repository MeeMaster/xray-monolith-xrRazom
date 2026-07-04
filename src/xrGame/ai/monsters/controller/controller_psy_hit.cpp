#include "stdafx.h"
#include "controller_psy_hit.h"
#include "../BaseMonster/base_monster.h"
#include "controller.h"
#include "../control_animation_base.h"
#include "../control_direction_base.h"
#include "../control_movement_base.h"
#include "../../../level.h"
#include "../../../actor.h"
#include "../../../ActorEffector.h"
#include "../../../../xrEngine/CameraBase.h"
#include "../../../CharacterPhysicsSupport.h"
#include "../../../level_debug.h"
#include "../../../ActorCondition.h"
#include "../../../HudManager.h"
#include "../../../xrRazom/core/xrr_engine_bridge.h"  // xrRazom

void CControllerPsyHit::load(LPCSTR section)
{
	m_min_tube_dist = pSettings->r_float(section, "tube_condition_min_distance");
}

void CControllerPsyHit::reinit()
{
	inherited::reinit();

	IKinematicsAnimated* skel = smart_cast<IKinematicsAnimated *>(m_object->Visual());
	m_stage[0] = skel->ID_Cycle_Safe("psy_attack_0");
	VERIFY(m_stage[0]);
	m_stage[1] = skel->ID_Cycle_Safe("psy_attack_1");
	VERIFY(m_stage[1]);
	m_stage[2] = skel->ID_Cycle_Safe("psy_attack_2");
	VERIFY(m_stage[2]);
	m_stage[3] = skel->ID_Cycle_Safe("psy_attack_3");
	VERIFY(m_stage[3]);
	m_current_index = 0;

	m_time_last_tube = 0;
	m_sound_state = eNone;

	m_target          = nullptr;
	m_target_is_proxy = false;
}


bool CControllerPsyHit::tube_ready() const
{
	u32 tube_condition_min_delay = 5000;
	if (CController* controller = smart_cast<CController*>(m_object))
		tube_condition_min_delay = controller->m_tube_condition_min_delay;

	return m_time_last_tube + tube_condition_min_delay < time();
}

bool CControllerPsyHit::check_start_conditions()
{
	if (is_active())
		return false;

	if (m_man->is_captured_pure())
		return false;

	if (!tube_ready())
		return false;

	if (Actor() && Actor()->g_Alive()
	    && !Actor()->Cameras().GetCamEffector(eCEControllerPsyHit)
	    && m_object->EnemyMan.see_enemy_now(Actor())
	    && m_object->Position().distance_to(Actor()->Position()) >= m_min_tube_dist)
	{
		m_target          = Actor();
		m_target_is_proxy = false;
		return true;
	}

	// xrRazom: extend the tube-target scan to peer proxies (host side only —
	// on a peer the dummy registry holds the HOST's avatar, which a mirror
	// controller must never target locally).
	if (xrr_is_host())
	{
		u16 dummy_ids[16];
		const u32 dummy_count = xrr_player_dummy_ids(dummy_ids, 16);
		for (u32 i = 0; i < dummy_count; ++i)
		{
			CObject* obj = Level().Objects.net_Find(dummy_ids[i]);
			if (!obj) continue;
			CEntityAlive* ea = smart_cast<CEntityAlive*>(obj);
			if (!ea || !ea->g_Alive()) continue;
			float dist = m_object->Position().distance_to(ea->Position());
			if (dist < m_min_tube_dist) continue;
			if (!m_object->EnemyMan.see_enemy_now(ea)) continue;

			m_target          = ea;
			m_target_is_proxy = true;
			return true;
		}
	}

	return false;
}

void CControllerPsyHit::activate()
{
	m_man->capture_pure(this);
	m_man->subscribe(this, ControlCom::eventAnimationEnd);

	// xrRazom mirror short-circuit: skip path_stop/move_stop, ctrl_dir
	// target-angle (needs m_target — mirror has none), and set_sound_state
	// (host-side sounds replicate via the standard NPC sound-sync channel).
	// Just seed stage 0 and play_anim() — engine drives stages 1..3 via
	// eventAnimationEnd, mirror branch in on_event skips death_glide_*.
	if (m_xrr_mirror_entry != 0xFF)
	{
		m_xrr_mirror_entry = 0xFF;
		m_current_index = 0;
		m_blocked = false;
		m_object->xrr_ability = MA_CONTROLLER_PSY_0;
		play_anim();
		return;
	}

	m_man->path_stop(this);
	m_man->move_stop(this);

	//////////////////////////////////////////////////////////////////////////
	// set direction
	SControlDirectionData* ctrl_dir = (SControlDirectionData*)m_man->data(this, ControlCom::eControlDir);
	VERIFY(ctrl_dir);
	ctrl_dir->heading.target_speed = 3.f;
	ctrl_dir->heading.target_angle = m_man->direction().angle_to_target(m_target->Position());

	//////////////////////////////////////////////////////////////////////////
	m_current_index = 0;
	play_anim();

	m_blocked = false;

	m_object->xrr_ability = MA_CONTROLLER_PSY_0;

	set_sound_state(ePrepare);
}

void CControllerPsyHit::mirror_activate()
{
	// Peer-side activation: bypass check_start_conditions (no target on
	// mirror), seed the sentinel so activate() short-circuits, then route
	// through CControl_Manager so the on_start_control(eComCustom1)
	// subscription chain fires for proper cleanup on deactivate.
	m_xrr_mirror_entry = 1;
	m_man->capture(this, ControlCom::eComCustom1);
	m_man->activate(ControlCom::eComCustom1);
}

void CControllerPsyHit::deactivate()
{
	// xrRazom: deactivate() is the single chokepoint for psy-hit termination —
	// called for both natural 4-stage completion AND every early-exit path
	// (on_event-overflow, on_death, on_target_relcase, check_conditions_final).
	// Host broadcasts MONSTER_PSY_HIT_END so the mirror exits via the same
	// chain.  Mirror-gated to avoid loopback when peer's END handler triggers
	// this deactivate.
	CBaseMonster* bm = smart_cast<CBaseMonster*>(m_object);
	const bool mirror = bm && bm->xrr_mirror_anim;
	if (!mirror)
		xrr_send_monster_psy_hit_end(u16(m_object->ID()));

	m_man->release_pure(this);
	m_man->unsubscribe(this, ControlCom::eventAnimationEnd);

	// Host-only: weapon-unblock / proxy psy-end effect.  Mirror has no
	// Actor()/proxy interaction here — the actor-side damage + camera + weapon
	// block on the *targeted* peer flows via MONSTER_ABILITY_EFFECT (0x32).
	if (m_blocked && !mirror)
	{
		if (m_target_is_proxy)
		{
			xrr_send_monster_ability_effect(
				m_target ? m_target->ID() : 0, m_object->ID(),
				ME_PSY_END, 0, 0.f, 0.f, 0.f, 0.f);
		}
		else
		{
			NET_Packet P;
			Actor()->u_EventGen(P, GEG_PLAYER_WEAPON_HIDE_STATE, Actor()->ID());
			P.w_u16(INV_STATE_BLOCK_ALL);
			P.w_u8(u8(false));
			Actor()->u_EventSend(P);
		}
	}

	m_object->xrr_ability = MA_NONE;
	m_target              = nullptr;
	m_target_is_proxy     = false;

	if (!mirror)
		set_sound_state(eNone);
}

void CControllerPsyHit::on_event(ControlCom::EEventType type, ControlCom::IEventData* data)
{
	if (type == ControlCom::eventAnimationEnd)
	{
		// xrRazom mirror short-circuit: drive the 4-stage anim sequence locally
		// but skip every side-effecting branch (death_glide_*, hit) — those
		// touch Actor()/camera/weapon-block/damage and only make sense on host.
		// Damage flows separately via MONSTER_ABILITY_EFFECT (0x32).
		CBaseMonster* bm = smart_cast<CBaseMonster*>(m_object);
		const bool mirror = bm && bm->xrr_mirror_anim;

		if (m_current_index < 3)
		{
			m_current_index++;
			play_anim();

			m_object->xrr_ability = u8(MA_CONTROLLER_PSY_0 + m_current_index);

			if (!mirror)
			{
				switch (m_current_index)
				{
				case 1: death_glide_start();
					break;
				case 2: hit();
					break;
				case 3: death_glide_end();
					break;
				}
			}
		}
		else
		{
			m_man->deactivate(this);
			return;
		}
	}
}

void CControllerPsyHit::play_anim()
{
	SControlAnimationData* ctrl_anim = (SControlAnimationData*)m_man->data(this, ControlCom::eControlAnimation);
	VERIFY(ctrl_anim);
	// xrRazom: psy-hit is host-driven (MONSTER_CONTROL_EDGE). A host PSY_HIT_END →
	// deactivate() (releases the capture) can race a queued engine eventAnimationEnd
	// that advances a stage and re-enters play_anim with no captured animation
	// channel → m_man->data() null. Release strips the VERIFY above. Bail safely.
	if (!ctrl_anim) return;
	ctrl_anim->global.set_motion(m_stage[m_current_index]);
	ctrl_anim->global.actual = false;
}

namespace detail
{
	bool check_actor_visibility(const Fvector trace_from,
	                            const Fvector trace_to,
	                            CObject* object)
	{
		const float dist = trace_from.distance_to(trace_to);
		Fvector trace_dir;
		trace_dir.sub(trace_to, trace_from);

		//DBG().level_info(this).add_item	(trace_from,trace_to,D3DCOLOR_XRGB(0,150,150));


		collide::rq_result l_rq;
		l_rq.O = NULL;
		Level().ObjectSpace.RayPick(trace_from,
		                            trace_dir,
		                            dist,
		                            collide::rqtBoth,
		                            l_rq,
		                            object);

		return l_rq.O == Actor() || (l_rq.range >= dist - 0.1f);
	}
} // namespace detail

extern CActor* g_actor;

bool CControllerPsyHit::see_enemy()
{
	if (!m_target) return false;
	return m_object->EnemyMan.see_enemy_now(m_target);
	// 	using namespace detail;
	// 	Fvector const self_head = get_head_position(m_object);
	// 	Fvector actor_center;
	// 	Actor()->Center(actor_center);
	// 	Fvector self_center;
	// 	m_object->Center(self_center);
	// 
	// 	if ( check_actor_visibility(self_head, get_head_position(Actor()), m_object) &&
	// 		 check_actor_visibility(self_head, actor_center, m_object) &&
	// 		 check_actor_visibility(self_center, get_head_position(Actor()), m_object) &&
	// 		 check_actor_visibility(self_center, actor_center, m_object) )
	// 	{
	// 		return true;
	// 	}
	// 
	// 	return false;
}

bool CControllerPsyHit::check_conditions_final()
{
	if (!m_object->g_Alive())
		return false;

	if (!m_target || !m_target->g_Alive())
		return false;

	if (!m_object->EnemyMan.is_enemy(m_target))
		return false;

	if (m_object->Position().distance_to_xz(m_target->Position()) < m_min_tube_dist - 2)
		return false;

	return see_enemy();
}

void CControllerPsyHit::death_glide_start()
{
	if (!check_conditions_final())
	{
		m_man->deactivate(this);
		return;
	}

	smart_cast<CController *>(m_object)->draw_fire_particles();

	if (m_target_is_proxy)
	{
		Fvector ctrl_pos = m_object->Position();
		ctrl_pos.y += 1.2f;

		float duration = m_man->animation().motion_time(m_stage[1], m_object->Visual());

		xrr_send_monster_ability_effect(
			m_target->ID(), m_object->ID(),
			ME_PSY_START, 0, duration,
			ctrl_pos.x, ctrl_pos.y, ctrl_pos.z);
	}
	else
	{
		HUD().SetRenderable(false);

		if (CController* controller = smart_cast<CController*>(m_object))
		{
			controller->CControlledActor::install();
			controller->CControlledActor::dont_need_turn();
		}

		// Start effector
		CEffectorCam* ce = Actor()->Cameras().GetCamEffector(eCEControllerPsyHit);
		VERIFY(!ce);

		// demonized: replace m_object->Position() with position of eye bone
		Fvector src_pos = Actor()->cam_Active()->vPosition;
		IKinematics* k = m_object->Visual() ? m_object->Visual()->dcast_PKinematics() : nullptr;
		u16 bone_id = BI_NONE;
		if (k)
		{
			bone_id = k->LL_BoneID("eye_left");
			if (bone_id == BI_NONE)
				bone_id = k->LL_BoneID("eye_right");
			if (bone_id == BI_NONE)
				bone_id = k->LL_BoneID("bip01_head");
			if (bone_id == BI_NONE)
				k = nullptr; // Use m_object position
		}

		Fmatrix m;
		Fvector target_pos = k ? m.mul_43(m_object->XFORM(), k->LL_GetTransform_safed(bone_id)).c : m_object->Position();
		target_pos.y += k ? 0.f : 1.4f;

		Fvector dir;
		dir.sub(target_pos, src_pos);

		float dist = dir.magnitude();
		dir.normalize();

		// demonized: disable actor_psy_immunity affecting camera behaviour of controller attack, very buggy
		// Finetune target_pos a bit
		//float const actor_psy_immunity = Actor()->conditions().GetHitImmunity(ALife::eHitTypeTelepatic);
		//target_pos.mad(src_pos, dir, 0.01f + actor_psy_immunity * (dist - 4.8f));
		//float const base_fov = g_fov;
		//float const dest_fov = g_fov - (g_fov - 10.f) * actor_psy_immunity;

		target_pos.mad(target_pos, dir, -_min(3.5f, dist * 0.75f));
		float const base_fov = g_fov;
		float const dest_fov = 10.f;

		Actor()->Cameras().AddCamEffector(xr_new<CControllerPsyHitCamEffector>(eCEControllerPsyHit, src_pos, target_pos,
		                                                                       m_man->animation().motion_time(
			                                                                       m_stage[1], m_object->Visual()),
		                                                                       base_fov, dest_fov));

		dir.sub(src_pos, target_pos);
		dir.normalize();
		float h, p;
		dir.getHP(h, p);
		dir.setHP(h, p + PI_DIV_3);
		Actor()->character_physics_support()->movement()->ApplyImpulse(dir, Actor()->GetMass() * 530.f);

		NET_Packet P;
		Actor()->u_EventGen(P, GEG_PLAYER_WEAPON_HIDE_STATE, Actor()->ID());
		P.w_u16(INV_STATE_BLOCK_ALL);
		P.w_u8(u8(true));
		Actor()->u_EventSend(P);
	}

	m_blocked = true;

	set_sound_state(eStart);

	SControlDirectionData* ctrl_dir = (SControlDirectionData*)m_man->data(this, ControlCom::eControlDir);
	VERIFY(ctrl_dir);
	ctrl_dir->heading.target_speed = 3.f;
	ctrl_dir->heading.target_angle = m_man->direction().angle_to_target(m_target->Position());
}

void CControllerPsyHit::death_glide_end()
{
	CController* monster = smart_cast<CController *>(m_object);
	monster->draw_fire_particles();

	if (m_target_is_proxy)
	{
		m_object->Hit_Psy(m_target, monster->m_tube_damage);

		xrr_send_monster_ability_effect(
			m_target->ID(), m_object->ID(),
			ME_PSY_END, 0, 0.f, 0.f, 0.f, 0.f);

		m_blocked = false;
	}
	else
	{
		monster->m_sound_tube_hit_left.play_at_pos(Actor(), Fvector().set(-1.f, 0.f, 1.f), sm_2D);
		monster->m_sound_tube_hit_right.play_at_pos(Actor(), Fvector().set(1.f, 0.f, 1.f), sm_2D);

		m_object->Hit_Psy(Actor(), monster->m_tube_damage);
	}

	m_time_last_tube = Device.dwTimeGlobal;
	stop();
}

void CControllerPsyHit::update_frame()
{
	//if (m_sound_state == eStart) {
	//	CController *monster = smart_cast<CController *>(m_object);
	//	if (!monster->m_sound_tube_start._feedback()) {
	//		m_sound_state = ePull;
	//		monster->m_sound_tube_pull.play_at_pos(Actor(), Fvector().set(0.f, 0.f, 0.f), sm_2D);
	//	}
	//}
}

void CControllerPsyHit::set_sound_state(ESoundState state)
{
	CController* monster = smart_cast<CController *>(m_object);

	if (m_target_is_proxy)
	{
		if (state == eNone || state == eHit || state == eStart)
		{
			if (monster->m_sound_tube_start._feedback())   monster->m_sound_tube_start.stop();
			if (monster->m_sound_tube_pull._feedback())    monster->m_sound_tube_pull.stop();
			if (monster->m_sound_tube_prepare._feedback()) monster->m_sound_tube_prepare.stop();
		}
		m_sound_state = state;
		return;
	}

	if (state == ePrepare)
	{
		monster->m_sound_tube_prepare.play_at_pos(Actor(), Fvector().set(0.f, 0.f, 0.f), sm_2D);
	}
	else if (state == eStart)
	{
		if (monster->m_sound_tube_prepare._feedback()) monster->m_sound_tube_prepare.stop();

		monster->m_sound_tube_start.play_at_pos(Actor(), Fvector().set(0.f, 0.f, 0.f), sm_2D);
		monster->m_sound_tube_pull.play_at_pos(Actor(), Fvector().set(0.f, 0.f, 0.f), sm_2D);
	}
	else if (state == eHit)
	{
		if (monster->m_sound_tube_start._feedback()) monster->m_sound_tube_start.stop();
		if (monster->m_sound_tube_pull._feedback()) monster->m_sound_tube_pull.stop();
	}
	else if (state == eNone)
	{
		if (monster->m_sound_tube_start._feedback()) monster->m_sound_tube_start.stop();
		if (monster->m_sound_tube_pull._feedback()) monster->m_sound_tube_pull.stop();
		if (monster->m_sound_tube_prepare._feedback()) monster->m_sound_tube_prepare.stop();
	}

	m_sound_state = state;
}

void CControllerPsyHit::hit()
{
	//CController *monster	= smart_cast<CController *>(m_object);

	set_sound_state(eHit);
	//m_object->Hit_Psy		(Actor(), monster->m_tube_damage);
}

void CControllerPsyHit::stop()
{
	if (!m_target_is_proxy)
	{
		HUD().SetRenderable(true);

		if (CController* controller = smart_cast<CController*>(m_object))
			if (controller->CControlledActor::is_controlling())
				controller->CControlledActor::release();

		CEffectorCam* ce = Actor()->Cameras().GetCamEffector(eCEControllerPsyHit);
		if (ce)
			Actor()->Cameras().RemoveCamEffector(eCEControllerPsyHit);
	}
}

void CControllerPsyHit::on_death()
{
	if (!is_active())
		return;

	if (m_target_is_proxy && m_blocked && m_target)
	{
		xrr_send_monster_ability_effect(
			m_target->ID(), m_object->ID(),
			ME_PSY_END, 0, 0.f, 0.f, 0.f, 0.f);
	}

	stop();

	m_man->deactivate(this);
}

void CControllerPsyHit::on_target_relcase(CObject* O)
{
	if (!is_active()) return;
	if (!m_target) return;

	CEntityAlive* ea = smart_cast<CEntityAlive*>(O);
	if (ea && ea == m_target)
	{
		m_target = nullptr;
		m_man->deactivate(this);
	}
}
