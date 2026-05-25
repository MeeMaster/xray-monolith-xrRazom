#pragma once
#include "../control_combase.h"
#include "../../../../Include/xrRender/KinematicsAnimated.h"

class CEntityAlive;
class CPsyHitEffectorCam;
class CPsyHitEffectorPP;

class CControllerPsyHit : public CControl_ComCustom<>
{
	typedef CControl_ComCustom<> inherited;

	MotionID m_stage[4];
	u8 m_current_index;

	CPsyHitEffectorCam* m_effector_cam;
	CPsyHitEffectorPP* m_effector_pp;

	enum ESoundState
	{
		ePrepare,
		eStart,
		ePull,
		eHit,
		eNone
	} m_sound_state;


	float m_min_tube_dist;

	// internal flag if weapon was hidden
	bool m_blocked;

	u32 m_time_last_tube;

	// xrRazom: generalized targeting — Actor or peer proxy
	CEntityAlive* m_target;
	bool          m_target_is_proxy;

	// xrRazom mirror entry sentinel.  When non-0xFF (set by mirror_activate),
	// CControllerPsyHit::activate skips host-only side effects (path_stop,
	// move_stop, ctrl_dir target-angle, set_sound_state) and just seeds the
	// 4-stage anim sequence so eventAnimationEnd drives stage advance on the
	// mirror.  Cleared by activate() after consumed.
	u8 m_xrr_mirror_entry { 0xFF };

public:
	virtual void load(LPCSTR section);
	virtual void reinit();
	virtual void update_frame();
	virtual bool check_start_conditions();
	virtual void activate();
	virtual void deactivate();

	virtual void on_event(ControlCom::EEventType, ControlCom::IEventData*);

	void on_death();
	bool tube_ready() const;
	void on_target_relcase(CObject* O);

	// xrRazom: peer-side activation of CControllerPsyHit on a mirrored
	// controller.  Bypasses check_start_conditions (no target on mirror), sets
	// m_xrr_mirror_entry sentinel, captures eComCustom1 + activates.  Vanilla
	// eventAnimationEnd drives the 4-stage progression internally; mirror
	// short-circuits skip death_glide_*/hit (host-only damage/camera/weapon).
	void mirror_activate();

private:

	void stop();

	void play_anim();
	void death_glide_start();
	void death_glide_end();

	void set_sound_state(ESoundState state);
	void hit();
	bool check_conditions_final();
	bool see_enemy();
};
