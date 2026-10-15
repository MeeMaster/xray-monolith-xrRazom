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
xr_vector<SStickyPointer> s_tinted_prev;
xr_vector<SStickyPointer> s_tinted_now;
xr_vector<CMapLocation*> s_handled;

CMapLocation* resolve(const SStickyPointer& e)
{
	if (e.kind == SStickyPointer::ePoint)
		return Level().MapManager().GetPointLocation(e.point_kind, e.point_id);
	if (e.kind == SStickyPointer::eObject)
		return Level().MapManager().GetMapLocation(e.spot_type, e.object_id);
	CGameTask* t = Level().GameTaskManager().HasGameTask(e.task_id, true);
	return t ? t->LinkedMapLocation() : NULL;
}

bool contains(const xr_vector<SStickyPointer>& v, const SStickyPointer& e)
{
	return std::any_of(v.begin(), v.end(), [&e](const SStickyPointer& o) { return o.same_target(e); });
}
}

void sticky_pointers::publish(ESource source, xr_vector<SStickyPointer>&& entries, bool hide_active_task)
{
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

	CGameTask* active = Level().GameTaskManager().ActiveTask();
	CMapLocation* active_ml = active ? active->LinkedMapLocation() : NULL;
	const bool hide_active = snap && snap->hide_active_task;
	if (hide_active && active_ml)
		active_ml->DisablePointer();

	s_tinted_now.clear();
	s_handled.clear();
	if (snap)
	{
		for (const SStickyPointer& e : snap->entries)
		{
			CMapLocation* ml = resolve(e);
			// The player's own active-task arrow keeps its vanilla colour.
			if (!ml || (ml == active_ml && !hide_active))
				continue;
			if (std::find(s_handled.begin(), s_handled.end(), ml) != s_handled.end())
				continue;
			s_handled.push_back(ml);

			ml->EnablePointer();
			if (e.rgb)
			{
				ml->SetPointerColor(e.rgb);
				s_tinted_now.push_back(e);
			}
		}
	}

	for (const SStickyPointer& e : s_tinted_prev)
	{
		if (contains(s_tinted_now, e))
			continue;
		if (CMapLocation* ml = resolve(e))
			ml->RestorePointerColor();
	}
	s_tinted_prev.swap(s_tinted_now);
}
