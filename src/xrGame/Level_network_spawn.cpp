#include "pch_script.h"
#include "xrServer_Objects_ALife_All.h"
#include "level.h"
#include "game_cl_base.h"
#include "net_queue.h"
#include "ai_space.h"
#include "game_level_cross_table.h"
#include "level_graph.h"
#include "client_spawn_manager.h"
#include "../xrEngine/xr_object.h"
#include "../xrEngine/IGame_Persistent.h"
#include "spawn_probe.h"

int g_spawn_probe_us = 0;
SSpawnProbe g_spawn_probe;
SSoundAddProbe g_sound_add_probe;

void CLevel::cl_Process_Spawn(NET_Packet& P)
{
	// Begin analysis
	shared_str s_name;
	P.r_stringZ(s_name);
	PROF_EVENT("CLevel::cl_Process_Spawn", PROF_CAT(GameLogic));

	//Msg("cl_Process_Spawn spawning %s", s_name.c_str());

	// Create DC (xrSE)
	CSE_Abstract* E = F_entity_Create(*s_name);
	R_ASSERT2(E, *s_name);


	E->Spawn_Read(P);
	if (E->s_flags.is(M_SPAWN_UPDATE))
		E->UPDATE_Read(P);

	if (!E->match_configuration())
	{
		F_entity_Destroy(E);
		return;
	}
	//-------------------------------------------------
	//.	Msg ("M_SPAWN - %s[%d][%x] - %d %d", *s_name,  E->ID, E,E->ID_Parent, Device.dwFrame);
	//-------------------------------------------------
	//force object to be local for server client
	if (OnServer())
	{
		E->s_flags.set(M_SPAWN_OBJECT_LOCAL, TRUE);
	};

	/*
	game_spawn_queue.push_back(E);
	if (g_bDebugEvents)		ProcessGameSpawns();
	/*/
	g_sv_Spawn(E);

	F_entity_Destroy(E);
	//*/
};

void CLevel::g_cl_Spawn(LPCSTR name, u8 rp, u16 flags, Fvector pos)
{
	// Create
	CSE_Abstract* E = F_entity_Create(name);
	VERIFY(E);

	// Fill
	E->s_name = name;
	E->set_name_replace("");
	//.	E->s_gameid			=	u8(GameID());
	E->s_RP = rp;
	E->ID = 0xffff;
	E->ID_Parent = 0xffff;
	E->ID_Phantom = 0xffff;
	E->s_flags.assign(flags);
	E->RespawnTime = 0;
	E->o_Position = pos;

	// Send
	NET_Packet P;
	E->Spawn_Write(P,TRUE);
	Send(P, net_flags(TRUE));

	// Destroy
	F_entity_Destroy(E);
}

#ifdef DEBUG
	extern Flags32				psAI_Flags;
	extern float				debug_on_frame_gather_stats_frequency;
#	include "ai_debug.h"
#endif // DEBUG

void CLevel::g_sv_Spawn(CSE_Abstract* E)
{
#ifdef DEBUG_MEMORY_MANAGER
	size_t							E_mem = 0;
	if (g_bMEMO)	{
		lua_gc					(ai().script_engine().lua(),LUA_GCCOLLECT,0);
		lua_gc					(ai().script_engine().lua(),LUA_GCCOLLECT,0);
		E_mem					= Memory.mem_usage();	
		Memory.stat_calls		= 0;
	}
#endif // DEBUG_MEMORY_MANAGER
	//-----------------------------------------------------------------
	//	CTimer		T(false);

#ifdef DEBUG
	//	Msg					("* CLIENT: Spawn: %s, ID=%d", *E->s_name, E->ID);
#endif

	// Optimization for single-player only	- minimize traffic between client and server
	if (GameID() == eGameIDSingle) psNET_Flags.set(NETFLAG_MINIMIZEUPDATES,TRUE);
	else psNET_Flags.set(NETFLAG_MINIMIZEUPDATES,FALSE);

	// Client spawn
	CSpawnProbeLap probe(g_spawn_probe_us > 0);
	if (probe.on())
	{
		g_spawn_probe = SSpawnProbe();
		g_spawn_probe.active = true;
		g_spawn_probe.id = E->ID;
	}
	//	T.Start		();
	CObject* O = Objects.Create(*E->s_name);
	const u32 create_us = probe.lap();
	// Msg				("--spawn--CREATE: %f ms",1000.f*T.GetAsync());

	//	T.Start		();
#ifdef DEBUG_MEMORY_MANAGER
	mem_alloc_gather_stats		(false);
#endif // DEBUG_MEMORY_MANAGER

    if (0 == O)
    {
        g_spawn_probe.active = false;
        Msg("! Failed to spawn entity '%s', O is nullptr", *E->s_name);
        return;
    }

	const SSoundAddProbe snd_before = g_sound_add_probe;
	const BOOL spawned = O->net_Spawn(E);
	const u32 net_spawn_us = probe.lap();
	g_spawn_probe.active = false;
	if (!spawned)
	{
        Msg("! Failed to spawn entity '%s', net_Spawn failed", *E->s_name);
		O->net_Destroy();
		if (!g_dedicated_server)
			client_spawn_manager().clear(O->ID());
		Objects.Destroy(O);
		Msg("! Failed to spawn entity '%s'", *E->s_name);

#ifdef DEBUG_MEMORY_MANAGER
		mem_alloc_gather_stats	(!!psAI_Flags.test(aiDebugOnFrameAllocs));
#endif // DEBUG_MEMORY_MANAGER

	}
	else
	{

#ifdef DEBUG_MEMORY_MANAGER
		mem_alloc_gather_stats	(!!psAI_Flags.test(aiDebugOnFrameAllocs));
#endif // DEBUG_MEMORY_MANAGER

		if (!g_dedicated_server)
			client_spawn_manager().callback(O);
		//Msg			("--spawn--SPAWN: %f ms",1000.f*T.GetAsync());

		if ((E->s_flags.is(M_SPAWN_OBJECT_LOCAL)) &&
			(E->s_flags.is(M_SPAWN_OBJECT_ASPLAYER)))
		{
			if (IsDemoPlayStarted())
			{
				if (E->s_flags.is(M_SPAWN_OBJECT_PHANTOM))
				{
					SetControlEntity(O);
					SetEntity(O); //do not switch !!!
					SetDemoSpectator(O);
				}
			}
			else
			{
				if (CurrentEntity() != NULL)
				{
					CGameObject* pGO = smart_cast<CGameObject*>(CurrentEntity());
					if (pGO) pGO->On_B_NotCurrentEntity();
				}
				SetControlEntity(O);
				SetEntity(O); //do not switch !!!
			}
		}

		if (0xffff != E->ID_Parent)
		{
			/*
			// Generate ownership-event
			NET_Packet			GEN;
			GEN.w_begin			(M_EVENT);
			GEN.w_u32			(E->m_dwSpawnTime);//-NET_Latency);
			GEN.w_u16			(GE_OWNERSHIP_TAKE);
			GEN.w_u16			(E->ID_Parent);
			GEN.w_u16			(u16(O->ID()));
			game_events->insert	(GEN);
			/*/
			NET_Packet GEN;
			GEN.write_start();
			GEN.read_start();
			GEN.w_u16(u16(O->ID()));
			cl_Process_Event(E->ID_Parent, GE_OWNERSHIP_TAKE, GEN);
			//*/
		}

#ifdef NET_SPAWN_AFTER_CALLBACKS
        if (smart_cast<CGameObject*>(O))
        {
            smart_cast<CGameObject*>(O)->callback(GameObject::eNetSpawnAfter)();
        }
#endif
	}

	/*if (E->s_flags.is(M_SPAWN_UPDATE)) {
		NET_Packet				temp;
		temp.B.count			= 0;
		E->UPDATE_Write			(temp);
		if (temp.B.count > 0)
		{
			temp.r_seek				(0);
			O->net_Import			(temp);
		}
		}*/ //:(

	//---------------------------------------------------------
	Game().OnSpawn(O);
	//---------------------------------------------------------

	if (probe.on() && probe.total() >= u32(g_spawn_probe_us))
	{
		const SSpawnProbe& p = g_spawn_probe;
		const u32 after_us = probe.lap();
		Msg("[spawn-probe] [%s] id=%u parent=%u: %u us = create %u + net_Spawn %u + after %u | net_Spawn: visual %u, setup %u, reload %u, binder reload %u, reinit %u, binder reinit %u, base %u, supplies %u, net_spawn hooks %u, binder net_spawn %u, class-specific %u",
			*E->s_name, u32(E->ID), u32(E->ID_Parent), probe.total(), create_us, net_spawn_us, after_us,
			p.visual, p.setup, p.reload, p.binder_reload, p.reinit, p.binder_reinit, p.base, p.supplies, p.hooks, p.binder_net_spawn,
			net_spawn_us > p.game_object ? net_spawn_us - p.game_object : 0);
		const SSoundAddProbe& s = g_sound_add_probe;
		if (s.calls != snd_before.calls)
			Msg("[spawn-probe]   sound add [%s] id=%u: %u calls = %u us | find_if %u us over %u collections, %u built = %u us, rest %u us",
				*E->s_name, u32(E->ID), s.calls - snd_before.calls, spawn_probe_ticks_us(s.add_ticks - snd_before.add_ticks),
				spawn_probe_ticks_us(s.find_ticks - snd_before.find_ticks), s.collections, s.created - snd_before.created,
				spawn_probe_ticks_us(s.create_ticks - snd_before.create_ticks),
				spawn_probe_ticks_us((s.add_ticks - snd_before.add_ticks) - (s.find_ticks - snd_before.find_ticks) - (s.create_ticks - snd_before.create_ticks)));
	}

#ifdef DEBUG_MEMORY_MANAGER
	if (g_bMEMO) {
		lua_gc					(ai().script_engine().lua(),LUA_GCCOLLECT,0);
		lua_gc					(ai().script_engine().lua(),LUA_GCCOLLECT,0);
		Msg						("* %20s : %lld bytes, %d ops", *E->s_name,Memory.mem_usage()-E_mem, Memory.stat_calls );
	}
#endif // DEBUG_MEMORY_MANAGER

}

CSE_Abstract* CLevel::spawn_item(LPCSTR section, const Fvector& position, u32 level_vertex_id, u16 parent_id,
                                 bool return_item)
{
	CSE_Abstract* abstract = F_entity_Create(section);
	R_ASSERT3(abstract, "Cannot find item with section", section);
	CSE_ALifeDynamicObject* dynamic_object = smart_cast<CSE_ALifeDynamicObject*>(abstract);
	if (dynamic_object && ai().get_level_graph())
	{
		dynamic_object->m_tNodeID = level_vertex_id;
		if (ai().level_graph().valid_vertex_id(level_vertex_id) && ai().get_game_graph() && ai().get_cross_table())
			dynamic_object->m_tGraphID = ai().cross_table().vertex(level_vertex_id).game_vertex_id();
	}

	//оружие спавним с полным магазинои
	CSE_ALifeItemWeapon* weapon = smart_cast<CSE_ALifeItemWeapon*>(abstract);
	if (weapon)
		weapon->a_elapsed = weapon->get_ammo_magsize();

	// Fill
	abstract->s_name = section;
	abstract->set_name_replace(section);
	//.	abstract->s_gameid		= u8(GameID());
	abstract->o_Position = position;
	abstract->s_RP = 0xff;
	abstract->ID = 0xffff;
	abstract->ID_Parent = parent_id;
	abstract->ID_Phantom = 0xffff;
	abstract->s_flags.assign(M_SPAWN_OBJECT_LOCAL);
	abstract->RespawnTime = 0;

	if (!return_item)
	{
		NET_Packet P;
		abstract->Spawn_Write(P,TRUE);
		Send(P, net_flags(TRUE));
		F_entity_Destroy(abstract);
		return (0);
	}
	else
		return (abstract);
}

void CLevel::ProcessGameSpawns()
{
	while (!game_spawn_queue.empty())
	{
		CSE_Abstract* E = game_spawn_queue.front();

		g_sv_Spawn(E);

		F_entity_Destroy(E);

		game_spawn_queue.pop_front();
	}
}
