#pragma once

// Server-side spawn timing. Logs any switch-online or scripted-create step that takes
// at least g_alife_switch_probe_us microseconds; 0 = off. Console: alife_switch_probe_us.
extern int g_alife_switch_probe_us;

class CAlifeProbeTimer
{
	CTimer m_timer;
	bool m_on;

public:
	CAlifeProbeTimer() : m_on(g_alife_switch_probe_us > 0)
	{
		if (m_on)
			m_timer.Start();
	}

	bool on() const { return m_on; }
	u32 us() const { return m_on ? u32(m_timer.GetElapsed_sec() * 1000000.f) : 0; }
	bool over() const { return m_on && us() >= u32(g_alife_switch_probe_us); }

	// Microseconds since the previous lap (or the start).
	u32 lap()
	{
		const u32 now = us();
		const u32 delta = now - m_last;
		m_last = now;
		return delta;
	}

private:
	u32 m_last = 0;
};
