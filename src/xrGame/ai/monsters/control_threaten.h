#pragma once
#include "control_combase.h"

struct SControlThreatenData : public ControlCom::IComData
{
	LPCSTR animation;
	float time;

	// xrRazom mirror entry sentinel.  When non-0xFF (set by
	// CControlManagerCustom::mirror_threaten), CControlThreaten::activate
	// short-circuits host-only side effects (path_stop, move_stop, ctrl_dir
	// EnemyMan deref, add_anim_event for on_threaten_execute) and just writes
	// the threaten motion through captured eControlAnimation so the engine's
	// eventAnimationEnd plumbing terminates the cycle on its own.
	u8 mirror_entry_flags { 0xFF };
};

class CControlThreaten : public CControl_ComCustom<SControlThreatenData>
{
	typedef CControl_ComCustom<SControlThreatenData> inherited;

public:
	virtual void reinit();
	virtual void update_schedule();
	virtual void on_event(ControlCom::EEventType, ControlCom::IEventData*);
	virtual void activate();
	virtual void on_release();
	virtual bool check_start_conditions();

	// xrRazom: single chokepoint for eventThreatenEnd notify.  On host, also
	// broadcasts MONSTER_THREATEN_END so the peer mirror exits the threaten
	// cycle via the same engine event chain.  Replaces the inline
	// m_man->notify(eventThreatenEnd, 0) call.
	void notify_end();

	SControlThreatenData& setup_data() { return m_data; }
};
