#include "pch_script.h"
#include "map_manager.h"
#include "map_location.h"
#include "map_marks.h"
#include "map_sticky_pointers.h"
#include "Level.h"
#include "ai_space.h"
#include "script_engine.h"

using namespace luabind;

namespace
{
LPCSTR source_name(u8 source)
{
	switch (source)
	{
	case sticky_pointers::eSourceMarks: return "mark";
	case sticky_pointers::eSourcePings: return "ping";
	case sticky_pointers::eSourceParty: return "party";
	default: return "";
	}
}

// Ids are decimal strings: a party id is a Steam id, past a double's 53 bits. gvid is
// absent when the target's level has no game vertex.
object script_sticky_list()
{
	lua_State* L = ai().script_engine().lua();
	object list = newtable(L);
	if (!g_pGameLevel)
		return list;

	xr_vector<CMapLocation*> seen;
	int i = 0;
	for (const SStickyPointer& e : sticky_pointers::published())
	{
		CMapLocation* ml = sticky_pointers::resolve(e);
		if (!ml || !ml->GetLevelName().size() || std::find(seen.begin(), seen.end(), ml) != seen.end())
			continue;
		seen.push_back(ml);

		string32 id;
		xr_sprintf(id, "%llu", e.kind == SStickyPointer::ePoint ? e.point_id : u64(e.object_id));
		object entry = newtable(L);
		entry["source"] = source_name(e.source);
		entry["id"] = (LPCSTR)id;
		entry["rgb"] = e.rgb;
		entry["level"] = ml->GetLevelName().c_str();
		entry["pos"] = ml->GetLastPosition();
		const GameGraph::_GRAPH_ID gvid = ml->RouteVertex();
		if (gvid != GameGraph::_GRAPH_ID(-1))
			entry["gvid"] = u32(gvid);
		list[++i] = entry;
	}
	return list;
}
}

void sticky_pointers::script_register(lua_State* L)
{
	module(L, "sticky_pointers")
	[
		def("list", &script_sticky_list)
	];
}

#pragma optimize("s",on)
void CMapManager::script_register(lua_State* L)
{
	module(L)
	[
		class_<CMapManager>("CMapManager")
			.def(constructor<>())
			//.def("AddMapLocation", &CMapManager::AddMapLocation_script)
			//.def("AddUserLocation", &CMapManager::AddUserLocation_script)
			//.def("RemoveMapLocation", &CMapManager::RemoveMapLocation_script)
			//.def("HasMapLocation", &CMapManager::HasMapLocation_script)
			//.def("GetMapLocation", &CMapManager::GetMapLocation_script)
			.def("RemoveMapLocationByObjectID", &CMapManager::RemoveMapLocationByObjectID)
			.def("RemoveMapLocation", (void (CMapManager::*)(CMapLocation*)) & CMapManager::RemoveMapLocation)
			//.def("RemoveMapLocation", &CMapManager::RemoveMapLocation_script)
			.def("DisableAllPointers", &CMapManager::DisableAllPointers),
			//.def("MapLocationsForEach", &CMapManager::MapLocationsForEach)
			//.def("AllLocationsForEach", &CMapManager::AllLocationsForEach),

		class_<CMapLocation>("CMapLocation")
			//.def(constructor<>())
			.def("HintEnabled", &CMapLocation::HintEnabled)
			.def("GetHint", &CMapLocation::GetHint)
			.def("SetHint", &CMapLocation::SetHint)
			.def("PointerEnabled", &CMapLocation::PointerEnabled)
			.def("EnablePointer", &CMapLocation::EnablePointer)
			.def("DisablePointer", &CMapLocation::DisablePointer)
			//.def("GetType", &CMapLocation::GetType)
			//.def("SpotSize", &CMapLocation::SpotSize)
			//.def("IsUserDefined", &CMapLocation::IsUserDefined)
			//.def("SetUserDefinedFlag", &CMapLocation::SetUserDefinedFlag)
			//.def("HighlightSpot", &CMapLocation::HighlightSpot)
			.def("Collidable", &CMapLocation::Collidable)
			.def("SpotEnabled", &CMapLocation::SpotEnabled)
			.def("EnableSpot", &CMapLocation::EnableSpot)
			.def("DisableSpot", &CMapLocation::DisableSpot)
			.def("GetLevelName", &CMapLocation::GetLevelName)
			.def("GetPosition", &CMapLocation::GetPosition)
			.def("ObjectID", &CMapLocation::ObjectID)
			.def("GetLastPosition", &CMapLocation::GetLastPosition)
			//.def("GetOwnerTaskID", &CMapLocation::GetOwnerTaskID)
	];

	CMapMarkManager::script_register(L);
	sticky_pointers::script_register(L);
}
