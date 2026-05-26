#pragma once
#include "control_combase.h"
#include "../../../Include/xrRender/KinematicsAnimated.h"

// NOTE (xrRazom, 2026-05-26): CControlMeleeJump is allocated by
// CControlManagerCustom at init and check_melee_jump() runs every tick, but
// the com is fully unreachable in vanilla:
//   - No monster calls add_ability(eControlMeleeJump) — only dog.cpp:35 has
//     a (commented-out) registration.
//   - No monster calls add_melee_jump_data(...) — only dog.cpp:219/221 have
//     (commented-out) configurations, so m_data.anim_ls/rs stay invalid.
//   - No EMotionAnim eAnimMeleeJump* exists in the engine.
// The visible "close-range melee lunge" on chimera/bloodsucker actually
// comes through CStateMonsterAttackOnRun → set_override_animation(eAnimAttackOnRunL/R),
// which is synced via MA_ATTACK_ON_RUN_L/R in xrr_ai_flags.h.  Leaving this
// com as-is for now — if future content re-enables the dog config or another
// monster, the vanilla-on-mirror playbook from CControlJump/CControlRotationJump
// applies directly.  Not refactored proactively to avoid bit-rot on dead code.

struct SControlMeleeJumpData : public ControlCom::IComData
{
	MotionID anim_ls;
	MotionID anim_rs;
};

class CControlMeleeJump : public CControl_ComCustom<SControlMeleeJumpData>
{
	typedef CControl_ComCustom<SControlMeleeJumpData> inherited;

	u32 m_time_next_melee_jump;

public:
	virtual void reinit();

	virtual void on_event(ControlCom::EEventType, ControlCom::IEventData*);
	virtual void activate();
	virtual void on_release();
	virtual bool check_start_conditions();
};
