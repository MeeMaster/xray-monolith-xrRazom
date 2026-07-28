#include "stdafx.h"
#include "xrServer.h"
#include "game_sv_single.h"
#include "alife_simulator.h"
#include "xrserver_objects.h"
#include "game_base.h"
#include "game_cl_base.h"
#include "ai_space.h"
#include "alife_object_registry.h"
#include "xrRazom/core/xrr_engine_bridge.h"

xr_string xrServer::ent_name_safe(u16 eid)
{
	string1024 buff;
	CSE_Abstract* e_dest = game->get_entity_from_eid(eid);
	if (e_dest)
		xr_sprintf(buff, "[%d][%s:%s]", eid, e_dest->name(), e_dest->name_replace());
	else
		xr_sprintf(buff, "[%d][%s]", eid, "NOTFOUND");

	return buff;
}

void xrServer::Process_event_destroy(NET_Packet& P, ClientID sender, u32 time, u16 ID, NET_Packet* pEPack)
{
	u32 MODE = net_flags(TRUE,TRUE);
	// Parse message
	u16 id_dest = ID;
#ifdef DEBUG
	if( dbg_net_Draw_Flags.test( dbg_destroy ) )
		Msg								("sv destroy object %s [%d]", ent_name_safe(id_dest).c_str(), Device.dwFrame);
#endif

	CSE_Abstract* e_dest = game->get_entity_from_eid(id_dest); // кто должен быть уничтожен
	if (!e_dest)
	{
#ifndef MASTER_GOLD
		Msg							("!SV:ge_destroy: [%d] not found on server",id_dest);
#endif // #ifndef MASTER_GOLD
		return;
	};

	R_ASSERT(e_dest);
	xrClientData* c_dest = e_dest->owner; // клиент, чей юнит
	R_ASSERT(c_dest);
	xrClientData* c_from = ID_to_client(sender); // клиент, кто прислал
	R_ASSERT(c_dest == c_from); // assure client ownership of event
	u16 parent_id = e_dest->ID_Parent;

#ifdef MP_LOGGING
	Msg("--- SV: Process destroy: parent [%d] item [%d][%s]", 
		parent_id, id_dest, e_dest->name());
#endif //#ifdef MP_LOGGING

	//---------------------------------------------
	NET_Packet P2, *pEventPack = pEPack;
	P2.w_begin(M_EVENT_PACK);
	//---------------------------------------------
	// check if we have children 
	if (!e_dest->children.empty())
	{
		if (!pEventPack) pEventPack = &P2;

		while (!e_dest->children.empty())
			Process_event_destroy(P, sender, time, *e_dest->children.begin(), pEventPack);
	};

	// xrRazom: append an event to the pack, flushing FIRST when it would push
	// the pack past the 16 KB NET_Packet buffer. A destroy cascade over an
	// entity with hundreds of children (700-item stash) used to overrun the
	// buffer via the unchecked w() (VERIFY compiled out in release), corrupting
	// the local queue — surfacing later as a NET_Event::import crash in
	// ClientReceive. Byte-identical whenever the pack never nears the cap;
	// the receiver treats each M_EVENT_PACK independently, so an early flush
	// preserves event order and semantics exactly.
	auto append_packed = [&](NET_Packet& src)
	{
		if (pEventPack->B.count + src.B.count + 1 >= NET_PacketSizeLimit - 8)
		{
			SendBroadcast(BroadcastCID, *pEventPack, MODE);
			pEventPack->w_begin(M_EVENT_PACK);
		}
		pEventPack->w_u8(u8(src.B.count));
		pEventPack->w(&src.B.data, src.B.count);
	};

	if (0xffff == parent_id && NULL == pEventPack)
	{
		SendBroadcast(BroadcastCID, P, MODE);
	}
	else
	{
		NET_Packet tmpP;
		if (0xffff != parent_id && Process_event_reject(P, sender, time, parent_id, ID, false))
		{
			game->u_EventGen(tmpP, GE_OWNERSHIP_REJECT, parent_id);
			tmpP.w_u16(id_dest);
			tmpP.w_u8(1);

			if (!pEventPack) pEventPack = &P2;

			append_packed(tmpP);   // xrRazom (was: raw w_u8 + w, no overflow check)
		};

		game->u_EventGen(tmpP, GE_DESTROY, id_dest);

		append_packed(tmpP);       // xrRazom (was: raw w_u8 + w, no overflow check)
	};

	if (NULL == pEPack && NULL != pEventPack)
	{
		SendBroadcast(BroadcastCID, *pEventPack, MODE);
	}

	// xrRazom: parent_id is the PRE-destroy parent (read at :48, before the
	// reject above cleared the entity's ID_Parent) — the hook keys its arms on
	// it, since the post-reject state reads free-standing for every destroyed
	// inventory item.
	xrr_on_world_item_destroy(id_dest, parent_id);

	// Everything OK, so perform entity-destroy
	if (e_dest->m_bALifeControl && ai().get_alife())
	{
		game_sv_Single* _game = smart_cast<game_sv_Single*>(game);
		VERIFY(_game);
		if (ai().alife().objects().object(id_dest, true))
			_game->alife().release(e_dest, false);
	}

	if (game)
		game->OnDestroyObject(e_dest->ID);

	entity_Destroy(e_dest);
}
