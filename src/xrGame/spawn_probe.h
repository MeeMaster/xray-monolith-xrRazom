#pragma once

// Client spawn timing. CLevel::g_sv_Spawn times each spawn; CGameObject::net_Spawn
// fills in the parts it runs. Logs any spawn of at least g_spawn_probe_us
// microseconds; 0 = off. Console: spawn_probe_us. Main thread only.
extern int g_spawn_probe_us;

struct SSpawnProbe
{
	bool active = false; // set by g_sv_Spawn for the object it is spawning
	u16 id = 0xffff;
	u32 visual = 0;
	u32 setup = 0;
	u32 reload = 0;
	u32 binder_reload = 0;
	u32 reinit = 0;
	u32 binder_reinit = 0;
	u32 base = 0;
	u32 supplies = 0;
	u32 hooks = 0;
	u32 binder_net_spawn = 0;
	u32 game_object = 0;
};
extern SSpawnProbe g_spawn_probe;

class CSpawnProbeLap
{
	CTimer m_timer;
	bool m_on;
	u32 m_last = 0;

public:
	explicit CSpawnProbeLap(bool on) : m_on(on)
	{
		if (m_on)
			m_timer.Start();
	}

	bool on() const { return m_on; }
	u32 total() const { return m_on ? u32(m_timer.GetElapsed_sec() * 1000000.f) : 0; }

	// Microseconds since the previous lap (or the start).
	u32 lap()
	{
		if (!m_on)
			return 0;
		const u32 now = total();
		const u32 delta = now - m_last;
		m_last = now;
		return delta;
	}
};

// CSoundPlayer::add cost (sound_player.cpp, sound_collection_storage.cpp), in QPC ticks.
// Running totals, never reset: g_sv_Spawn prints the difference across one net_Spawn,
// so nested spawns cannot clear them. Counted only while spawn_probe_us > 0.
struct SSoundAddProbe
{
	u32 calls = 0;        // CSoundPlayer::add calls that reached the storage
	u64 add_ticks = 0;    // whole CSoundPlayer::add
	u64 find_ticks = 0;   // the linear find_if in CSoundCollectionStorage::object
	u32 created = 0;      // collections built (cold: one per new voice x theme)
	u64 create_ticks = 0; // building them (existence checks + ref_sound creates)
	u32 collections = 0;  // storage size now
};
extern SSoundAddProbe g_sound_add_probe;

inline u32 spawn_probe_ticks_us(u64 ticks) { return u32(ticks * 1000000 / CPU::qpc_freq); }
