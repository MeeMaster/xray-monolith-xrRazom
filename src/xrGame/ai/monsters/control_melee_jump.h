#pragma once
#include "control_combase.h"
#include "../../../Include/xrRender/KinematicsAnimated.h"

// xrRazom: not mirrored. It stays idle until a script arms it (set_monster_melee_strike);
// a host strike reaches the peer only as FLAG_MONSTER_MELEE, so the mirror plays a plain attack.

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
