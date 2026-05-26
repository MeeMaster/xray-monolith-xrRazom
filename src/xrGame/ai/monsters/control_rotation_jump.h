#pragma once
#include "control_combase.h"
#include "../../../Include/xrRender/KinematicsAnimated.h"

struct SControlRotationJumpData : public ControlCom::IComData
{
	MotionID anim_stop_ls, anim_run_ls;
	MotionID anim_stop_rs, anim_run_rs;
	float turn_angle;

	enum EFlags
	{
		eStopAtOnce = u32(1) << 0,
		// stop at once
		eRotateOnce = u32(1) << 1,
		// use only the first stage
	};

	flags32 flags;

	// xrRazom mirror entry-state override.  When non-0xFF (set by
	// CControlManagerCustom::mirror_rotation_jump), CControlRotationJump::activate
	// short-circuits its host-only side effects (EnemyMan dereference,
	// path_stop, move_stop, build_path_line) and just seeds the captured
	// eControlAnimation slot with anim_stop_rs/ls so engine drives the
	// eStop→eRun stage transition via eventAnimationEnd.
	// Wire byte layout (bits): 0=right_side, 1=eStopAtOnce, 2=eRotateOnce.
	u8 mirror_entry_flags { 0xFF };
};

class CControlRotationJump : public CControl_ComCustom<SControlRotationJumpData>
{
	typedef CControl_ComCustom<SControlRotationJumpData> inherited;
	u32 m_time_next_rotation_jump;

	float m_target_velocity;
	float m_start_velocity;
	float m_accel;
	float m_dist;
	float m_time;

	bool m_right_side;

	enum EStage
	{
		eStop,
		eRun,
		eNone
	} m_stage;

	IKinematicsAnimated* m_skeleton_animated;

public:
	virtual void reinit();

	virtual void on_event(ControlCom::EEventType, ControlCom::IEventData*);
	virtual void activate();
	virtual void on_release();
	virtual bool check_start_conditions();

	// xrRazom: single chokepoint for eventRotationJumpEnd notify.  On host,
	// also broadcasts MONSTER_ROTATION_JUMP_END so the peer mirror exits the
	// rotation cycle cleanly via the same vanilla event chain.  Replaces the
	// 4 inline m_man->notify(eventRotationJumpEnd, 0) call sites that
	// previously gave peer no termination signal.
	void notify_end();

	SControlRotationJumpData& setup_data() { return m_data; }

private:
	void build_line_first();
	void build_line_second();
	void stop_at_once();
};
