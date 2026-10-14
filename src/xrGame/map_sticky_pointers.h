#pragma once

// Map-spot arrows that stay on past the task manager's per-frame DisableAllPointers,
// optionally tinted. Entries are ids, resolved to locations on every pass: the engine
// frees locations behind any holder. The main thread publishes the set as a snapshot;
// the pass runs right after UpdateTasks, on whichever thread runs that.
struct SStickyPointer
{
	enum EKind : u8 { eTask, ePoint };

	EKind kind = eTask;
	shared_str task_id; // eTask
	u8 point_kind = 0;  // ePoint: CPointMapLocation::PointKind()
	u64 point_id = 0;   // ePoint: CPointMapLocation::PointID()
	u32 rgb = 0;        // 0 keeps the spot type's own colour

	bool same_target(const SStickyPointer& o) const
	{
		return kind == o.kind && (kind == eTask ? task_id == o.task_id
		                                        : point_kind == o.point_kind && point_id == o.point_id);
	}
};

namespace sticky_pointers
{
enum ESource { eSourceMarks, eSourceCount };

// Main thread. On a target named twice the earlier source wins. hide_active_task turns
// the active task's own arrow off, as when the player follows something else.
void publish(ESource source, xr_vector<SStickyPointer>&& entries, bool hide_active_task);

// Main thread, after a world load: the next pass takes the loaded active task as its
// baseline instead of counting it as a change.
void rebase_active_task();

// Counts changes of the active task id seen by the pass.
u32 active_task_generation();

void update();
}
