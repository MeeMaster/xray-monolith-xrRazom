////////////////////////////////////////////////////////////////////////////
//	Module 		: sound_collection_storage.cpp
//	Created 	: 13.10.2005
//  Modified 	: 13.10.2005
//	Author		: Dmitriy Iassenev
//	Description : sound collection storage
////////////////////////////////////////////////////////////////////////////

#include "stdafx.h"
#include "sound_collection_storage.h"
#include "object_broker.h"
#include "spawn_probe.h"

CSoundCollectionStorage* g_sound_collection_storage = 0;

class collection_predicate
{
private:
	typedef CSoundCollectionStorage::CSoundCollectionParams CSoundCollectionParams;
	typedef CSoundCollectionStorage::SOUND_COLLECTION_PAIR SOUND_COLLECTION_PAIR;

private:
	const CSoundCollectionParams* m_params;

public:
	IC collection_predicate(const CSoundCollectionParams& params)
	{
		m_params = &params;
	}

	IC bool operator()(const SOUND_COLLECTION_PAIR& pair) const
	{
		return (*m_params == pair.first);
	}
};

CSoundCollectionStorage::~CSoundCollectionStorage()
{
	delete_data(m_objects);
}

const CSoundCollectionStorage::SOUND_COLLECTION_PAIR&
CSoundCollectionStorage::object(const CSoundCollectionParams& params)
{
	const bool probe = g_spawn_probe_us > 0;
	u64 t0 = probe ? CPU::QPC() : 0;
	OBJECTS::const_iterator I = std::find_if(m_objects.begin(), m_objects.end(), collection_predicate(params));
	if (probe)
	{
		const u64 t1 = CPU::QPC();
		g_sound_add_probe.find_ticks += t1 - t0;
		t0 = t1;
	}
	if (I != m_objects.end())
		return (*I);

	m_objects.push_back(std::make_pair(params, xr_new<CSoundCollection>(params)));
	if (probe)
	{
		g_sound_add_probe.create_ticks += CPU::QPC() - t0;
		++g_sound_add_probe.created;
		g_sound_add_probe.collections = u32(m_objects.size());
	}
	return (m_objects.back());
}
