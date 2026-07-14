////////////////////////////////////////////////////////////////////////////
//	Module 		: saved_game_wrapper.h
//	Created 	: 21.02.2006
//  Modified 	: 21.02.2006
//	Author		: Dmitriy Iassenev
//	Description : saved game wrapper class
////////////////////////////////////////////////////////////////////////////

#pragma once

#include "alife_space.h"
#include "game_graph_space.h"
#include "script_export_space.h"

class CSavedGameWrapper
{
public:
	typedef ALife::_TIME_ID _TIME_ID;
	typedef GameGraph::_LEVEL_ID _LEVEL_ID;

private:
	_TIME_ID m_game_time;
	_LEVEL_ID m_level_id;
	shared_str m_level_name;
	float m_actor_health;
	// xrRazom: actor's saved location — co-op uses it to anchor peer spawns
	// at the host's load-in spot on in-game save load.
	GameGraph::_GRAPH_ID m_actor_graph_id;
	u32 m_actor_node_id;
	Fvector m_actor_position;

public:
	CSavedGameWrapper(LPCSTR saved_game_name);
	static LPCSTR saved_game_full_name(LPCSTR saved_game_name, string_path& result);
	static bool saved_game_exist(LPCSTR saved_game_name);
	static bool valid_saved_game(IReader& stream);
	static bool valid_saved_game(LPCSTR saved_game_name);
	inline const _TIME_ID& game_time() const;
	inline const _LEVEL_ID& level_id() const;
	inline LPCSTR level_name() const;
	inline const float& actor_health() const;
	inline const GameGraph::_GRAPH_ID& actor_graph_id() const;	// xrRazom
	inline const u32& actor_node_id() const;					// xrRazom
	inline const Fvector& actor_position() const;				// xrRazom
DECLARE_SCRIPT_REGISTER_FUNCTION
};

#include "saved_game_wrapper_inline.h"
