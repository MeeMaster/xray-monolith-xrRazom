#pragma once

// Map-spot arrows that stay on past the task manager's per-frame DisableAllPointers,
// optionally tinted. Entries are ids, resolved to locations on every pass: the engine
// frees locations behind any holder. The main thread publishes the set as a snapshot;
// the pass runs right after UpdateTasks, on whichever thread runs that.
struct SStickyPointer
{
	enum EKind : u8 { ePoint, eObject };

	EKind kind = ePoint;
	u8 point_kind = 0;    // ePoint: CPointMapLocation::PointKind()
	u64 point_id = 0;     // ePoint: CPointMapLocation::PointID()
	shared_str spot_type; // eObject
	u16 object_id = 0;    // eObject
	u32 rgb = 0;          // 0 keeps the spot type's own colour
};

namespace sticky_pointers
{
enum ESource { eSourceMarks, eSourcePings, eSourceParty, eSourceCount };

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
