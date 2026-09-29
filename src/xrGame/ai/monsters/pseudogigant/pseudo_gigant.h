#pragma once
#include "../BaseMonster/base_monster.h"
#include "../controlled_entity.h"
#include "../../../../xrServerEntities/script_export_space.h"

class CActor;

class CPseudoGigant : public CBaseMonster,
                      public CControlledEntity<CPseudoGigant>
{
	typedef CBaseMonster inherited;
	typedef CControlledEntity<CPseudoGigant> CControlled;

private:
	xr_vector<CObject*> m_nearest;

	// step_effector
	struct
	{
		float time;
		float amplitude;
		float period_number;
	} step_effector;

	SAttackEffector m_threaten_effector;
	ref_sound m_sound_threaten_hit; // звук, который играется в голове у актера
	ref_sound m_sound_start_threaten; // звук, который играется в голове у актера

	u32 m_time_next_threaten;

	u32 m_threaten_delay_min;
	u32 m_threaten_delay_max;
	float m_threaten_dist_min;
	float m_threaten_dist_max;

	float m_kick_damage;

	u32 m_time_kick_actor_slow_down;

	SVelocityParam m_fsVelocityJumpPrepare;
	SVelocityParam m_fsVelocityJumpGround;

	LPCSTR m_kick_particles;


public:
	// The player's half of the stomp: jump dodge, effectors, slowdown, hit.
	// on_threaten_execute runs it for the local player with hit_value scaled for
	// distance; xrRazom runs the same block on a peer's machine against this
	// monster's mirror, with the value the host computed (ME_STOMP_HIT).
	void stomp_player(CActor* pA, float hit_value);
	// Jump, or fall when pseudogiant_dodge_stomp_while_falling is on; read per machine.
	static bool actor_dodges_stomp(const CActor* pA);
	// xrRazom: the impact sound plays for everyone, player or not, so it sits
	// outside stomp_player; the peer plays it off its mirror.
	ref_sound& xrr_threaten_hit_sound() { return m_sound_threaten_hit; }

public:
	CPseudoGigant();
	virtual ~CPseudoGigant();

	virtual void Load(LPCSTR section);
	virtual void reinit();

	virtual bool ability_earthquake() { return true; }
	virtual void event_on_step();

	virtual bool check_start_conditions(ControlCom::EControlType type);
	virtual void on_activate_control(ControlCom::EControlType);

	virtual void on_threaten_execute();

	virtual void HitEntityInJump(const CEntity* pEntity);
	virtual void TranslateActionToPathParams();
	virtual char* get_monster_class_name() { return "pseudogigant"; }

DECLARE_SCRIPT_REGISTER_FUNCTION
};
