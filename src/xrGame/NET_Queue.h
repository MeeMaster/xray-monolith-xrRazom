#pragma once

#include "xrMessages.h"

extern BOOL g_bCheckTime;
extern int g_dwEventDelay;

class NET_Event
{
public:
	u16 ID;
	u32 timestamp;
	u16 type;
	u16 destination;
	xr_vector<u8> data;
public:
	// xrRazom: false for a corrupt packet, which must not be queued.
	bool import(NET_Packet& P)
	{
		data.clear();
		timestamp = 0;
		type = 0;
		destination = 0;
		P.r_begin(ID); //VERIFY(M_EVENT==ID);
		switch (ID)
		{
		case M_SPAWN:
			{
				P.read_start();
				//				timestamp = P->
			}
			break;
		case M_EVENT:
			{
				P.r_u32(timestamp);
				timestamp += u32(g_dwEventDelay);
				P.r_u16(type);
				P.r_u16(destination);
			}
			break;
		case M_MOVE_PLAYERS:
		case M_STATISTIC_UPDATE:
		case M_FILE_TRANSFER:
		case M_GAMEMESSAGE:
			{
			}
			break;
		default:
			{
				// xrRazom: an unknown ID is a mis-framed packet, with garbage type/destination;
				// VERIFY is debug-only, so trace it in release too.
				Msg("! [xrRazom] NET_Event::import UNKNOWN ID=%u B.count=%u", ID, P.B.count);
				VERIFY(0);
				return false;
			}
		}

		// xrRazom: a bad B.count underflows r_elapsed() to ~4G; the resize succeeds on x64 and
		// the copy below reads past the 16 KB buffer, or implication() overruns its packet.
		if (P.B.count > NET_PacketSizeLimit || P.r_pos > P.B.count)
		{
			Msg("! [xrRazom] NET_Event::import DROP corrupt packet: ID=%u type=%u dest=%u B.count=%u r_pos=%u",
				ID, type, destination, P.B.count, P.r_pos);
			return false;
		}

		u32 size = P.r_elapsed();
		if (size)
		{
			data.resize(size);
			P.r(&*data.begin(), size);
		}
		return true;
	}

	void export_(NET_Packet& P)
	{
		u16 ID = M_EVENT;
		P.w_begin(ID);
		P.w_u32(timestamp);
		P.w_u16(type);
		P.w_u16(destination);
		if (data.size()) P.w(&*data.begin(), (u32)data.size());
	}

	void implication(NET_Packet& P) const
	{
		CopyMemory(P.B.data, &*data.begin(), (u32)data.size());
		P.B.count = (u32)data.size();
		P.r_pos = 0;
	}
};

IC bool operator <(const NET_Event& A, const NET_Event& B) { return A.timestamp < B.timestamp; }


class NET_Queue_Event
{
public:
	//	xr_multiset<NET_Event>	queue;	
	xr_vector<NET_Event> queue;
public:
	IC void insert(NET_Packet& P)
	{
		NET_Event E;
		if (!E.import(P))   // xrRazom
			return;
		//		queue.insert	(E);
		queue.push_back(E);
		/*
		//-------------------------------------------
#ifdef DEBUG
		shared_str EventName;
		string16 tmp;
		
		switch (E.type)
		{
		case 1: EventName = "GE_OWNERSHIP_TAKE [1]"; break;
		case 2: EventName = "GE_OWNERSHIP_REJECT [2]"; break;
		case 5: EventName = "GE_DIE [5]"; break;
		case 7: EventName = "GE_DESTROY [7]"; break;
		default: EventName = itoa(E.type, tmp, 10); break;
		}

		Msg("Event %s to %d - at %d", *EventName, E.destination, E.timestamp);		
#endif
		//-------------------------------------------
		//*/
	}

	IC BOOL available(u32 T)
	{
		//		if (queue.empty()/* || (T<queue.begin()->timestamp)*/)	return FALSE;
		//		else												return TRUE;
		if (queue.empty()) return FALSE;
		/**
		else 
		{
			if (!g_bCheckTime) return TRUE;
#ifdef _DEBUG
			if (T<queue.begin()->timestamp) return FALSE;
#endif
			return TRUE;
		}
		/**/
		return TRUE;
	}
};
