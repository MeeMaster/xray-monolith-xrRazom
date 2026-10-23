#include "stdafx.h"
#include "map_sticky_pointers.h"
#include "Level.h"
#include "map_manager.h"
#include "map_location.h"
#include "GameTaskManager.h"
#include "GameTask.h"
#include "GameTaskDefs.h"
#include <atomic>
#include <memory>

namespace
{
struct SSnapshot
{
	xr_vector<SStickyPointer> entries;
	bool hide_active_task = false;
};

// Main thread only.
xr_vector<SStickyPointer> s_sources[sticky_pointers::eSourceCount];
bool s_hide_active_task[sticky_pointers::eSourceCount] = {};

xrCriticalSection s_lock;
std::shared_ptr<const SSnapshot> s_published;

std::atomic<bool> s_rebase{true};
std::atomic<u32> s_generation{0};

// Pass thread only.
shared_str s_last_active_task;
xr_vector<CMapLocation*> s_handled;
}

CMapLocation* sticky_pointers::resolve(const SStickyPointer& e)
{
	if (e.kind == SStickyPointer::ePoint)
		return Level().MapManager().GetPointLocation(e.point_kind, e.point_id);
	return Level().MapManager().GetMapLocation(e.spot_type, e.object_id);
}

void sticky_pointers::publish(ESource source, xr_vector<SStickyPointer>&& entries, bool hide_active_task)
{
	for (SStickyPointer& e : entries)
		e.source = u8(source);
	s_sources[source] = std::move(entries);
	s_hide_active_task[source] = hide_active_task;

	auto snap = std::make_shared<SSnapshot>();
	for (int i = 0; i < eSourceCount; ++i)
	{
		snap->entries.insert(snap->entries.end(), s_sources[i].begin(), s_sources[i].end());
		snap->hide_active_task |= s_hide_active_task[i];
	}

	xrCriticalSectionGuard guard(&s_lock);
	s_published = std::move(snap);
}

void sticky_pointers::rebase_active_task()
{
	s_rebase = true;
}

u32 sticky_pointers::active_task_generation()
{
	return s_generation;
}

xr_vector<SStickyPointer> sticky_pointers::published()
{
	xrCriticalSectionGuard guard(&s_lock);
	return s_published ? s_published->entries : xr_vector<SStickyPointer>();
}

void sticky_pointers::update()
{
	if (Device.Paused())
		return;

	if (s_rebase.exchange(false))
		s_last_active_task = g_active_task_id;
	else if (s_last_active_task != g_active_task_id)
	{
		s_last_active_task = g_active_task_id;
		++s_generation;
	}

	std::shared_ptr<const SSnapshot> snap;
	{
		xrCriticalSectionGuard guard(&s_lock);
		snap = s_published;
	}

	if (snap && snap->hide_active_task)
	{
		CGameTask* active = Level().GameTaskManager().ActiveTask();
		if (CMapLocation* active_ml = active ? active->LinkedMapLocation() : NULL)
			active_ml->DisablePointer();
	}

	s_handled.clear();
	if (snap)
	{
		for (const SStickyPointer& e : snap->entries)
		{
			CMapLocation* ml = resolve(e);
			if (!ml)
				continue;
			if (std::find(s_handled.begin(), s_handled.end(), ml) != s_handled.end())
				continue;
			s_handled.push_back(ml);

			ml->EnablePointer();
			if (e.rgb)
				ml->SetPointerColor(e.rgb);
		}
	}
}
