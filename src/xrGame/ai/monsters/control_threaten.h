#pragma once
#include "control_combase.h"

struct SControlThreatenData : public ControlCom::IComData
{
	LPCSTR animation;
	float time;

	// xrRazom: not 0xFF for a threaten a mirror plays on the host's word.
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

	// xrRazom: every end of the threaten goes through here, so the host can send it.
	void notify_end();

	SControlThreatenData& setup_data() { return m_data; }
};
