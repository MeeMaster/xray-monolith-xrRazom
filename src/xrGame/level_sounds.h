//---------------------------------------------------------------------------
#ifndef LevelSoundsH
#define LevelSoundsH
#pragma once

struct SStaticSound
{
	ref_sound m_Source;
	Ivector2 m_ActiveTime;
	Ivector2 m_PlayTime;
	Ivector2 m_PauseTime;
	u32 m_NextTime;
	u32 m_StopTime;
	Fvector m_Position;
	float m_Volume;
	float m_Freq;
public:
	void Load(IReader& F);
	void Update(u32 gt, u32 rt);
};

// music interface
struct SMusicTrack
{
#ifdef DEBUG
	shared_str		m_DbgName;
#endif
	ref_sound m_SourceStereo;
	Ivector2 m_ActiveTime;
	Ivector2 m_PauseTime;
	float m_Volume;
public:
	void Load(LPCSTR fn, LPCSTR params);
	BOOL in(u32 game_time);
	BOOL IsPlaying();
	void Play(u32 start_offset_ms = 0);
	void Stop();
	void SetVolume(float volume);
	LPCSTR FileName();
	u32 LengthMs();
	u32 PlayTimeMs();
};

class CLevelSoundManager
{
	DEFINE_VECTOR(SStaticSound, StaticSoundsVec, StaticSoundsVecIt);
	StaticSoundsVec m_StaticSounds;
	DEFINE_VECTOR(SMusicTrack, MusicTrackVec, MusicTrackVecIt);
	MusicTrackVec m_MusicTracks;
	U32Vec m_PlayedMusicIndices; //Already played music array
	u32 m_NextTrackTime;
	int m_CurrentTrack;
	xr_atomic_bool m_SkipMusicTrack{false};

	// xrRazom: the host publishes the track it plays; a peer plays the host's
	// instead of picking its own. Locked because Update may run on a worker thread.
	xrCriticalSection m_HostMusicLock;
	string_path m_PlayingFile;
	u32 m_PlayingElapsedMs;
	u32 m_PlayingSerial;
	string_path m_QueuedFile;
	u32 m_QueuedOffsetMs;
	bool m_HasQueued;

	void PublishPlaying(SMusicTrack* T);
	void PlayHostTrack(LPCSTR file, u32 offset_ms);
public:
	CLevelSoundManager();
	void Load();
	void Unload();
	void SkipMusicTrack() { m_SkipMusicTrack.store(true, std::memory_order_relaxed); }
	void __stdcall Update();

	// false = no track playing.
	bool PlayingTrack(string_path& file, u32& elapsed_ms, u32& serial);
	void QueueHostTrack(LPCSTR file, u32 offset_ms);
};

#endif
