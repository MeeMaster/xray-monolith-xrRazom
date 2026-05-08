#include "pch_script.h"
#include "actor.h"
#include "UIGameSP.h"
#include "PDA.h"
#include "level.h"
#include "string_table.h"
#include "PhraseDialog.h"
#include "character_info.h"
#include "relation_registry.h"
#include "ai_space.h"
#include "alife_simulator.h"
#include "alife_registry_container.h"
#include "script_game_object.h"
#include "game_cl_base.h"
#include "xrServer.h"
#include "xrServer_Objects_ALife_Monsters.h"
#include "alife_registry_wrappers.h"
#include "map_manager.h"
#include "ui/UIMainIngameWnd.h"
#include "ui/UIPdaWnd.h"
#include "ui/UITalkWnd.h"
#include "game_object_space.h"
#include "script_callback_ex.h"
#include "encyclopedia_article.h"
#include "GameTaskManager.h"
#include "GameTaskdefs.h"
#include "infoportion.h"
#include "inventory.h"
#include "CustomDetector.h"
#include "ai/monsters/basemonster/base_monster.h"
#include "ai/trader/ai_trader.h"
#include "Flashlight.h"
#include "xrRazom/net/xrr_net_manager.h"
#include "xrRazom/net/xrr_net_rpc.h"
#include "xrRazom/core/xrr_buf.h"
#include "xrRazom/sync/xrr_npc_lock.h"

void CActor::AddGameNews(GAME_NEWS_DATA& news_data)
{
	GAME_NEWS_VECTOR& news_vector = game_news_registry->registry().objects();
	news_data.receive_time = Level().GetGameTime();
	news_vector.push_back(news_data);

	if (CurrentGameUI())
	{
		CurrentGameUI()->UIMainIngameWnd->ReceiveNews(&news_data);
	}
}


bool CActor::OnReceiveInfo(shared_str info_id) const
{
	if (!CInventoryOwner::OnReceiveInfo(info_id))
		return false;

	CInfoPortion info_portion;
	info_portion.Load(info_id);

	callback(GameObject::eInventoryInfo)(lua_game_object(), *info_id);

	if (!CurrentGameUI())
		return false;
	//только если находимся в режиме single
	CUIGameSP* pGameSP = smart_cast<CUIGameSP*>(CurrentGameUI());
	if (!pGameSP) return false;

	if (pGameSP->TalkMenu->IsShown())
	{
		pGameSP->TalkMenu->NeedUpdateQuestions();
	}


	return true;
}


void CActor::OnDisableInfo(shared_str info_id) const
{
	CInventoryOwner::OnDisableInfo(info_id);

	if (!CurrentGameUI())
		return;

	//только если находимся в режиме single
	CUIGameSP* pGameSP = smart_cast<CUIGameSP*>(CurrentGameUI());
	if (!pGameSP) return;

	if (pGameSP->TalkMenu->IsShown())
		pGameSP->TalkMenu->NeedUpdateQuestions();
}

void CActor::ReceivePhrase(DIALOG_SHARED_PTR& phrase_dialog)
{
	//только если находимся в режиме single
	CUIGameSP* pGameSP = smart_cast<CUIGameSP*>(CurrentGameUI());
	if (!pGameSP) return;

	if (pGameSP->TalkMenu->IsShown())
		pGameSP->TalkMenu->NeedUpdateQuestions();

	CPhraseDialogManager::ReceivePhrase(phrase_dialog);
}

void CActor::UpdateAvailableDialogs(CPhraseDialogManager* partner)
{
	m_AvailableDialogs.clear();
	m_CheckedDialogs.clear();

	//добавить актерский диалог собеседника
	CInventoryOwner* pInvOwnerPartner = smart_cast<CInventoryOwner*>(partner);
	VERIFY(pInvOwnerPartner);

	for (u32 i = 0; i < pInvOwnerPartner->CharacterInfo().ActorDialogs().size(); i++)
		AddAvailableDialog(pInvOwnerPartner->CharacterInfo().ActorDialogs()[i], partner);

	CPhraseDialogManager::UpdateAvailableDialogs(partner);
}

void CActor::TryToTalk()
{
	if (!IsTalking() && m_pPersonWeLookingAt)
	{
		CGameObject* GO = smart_cast<CGameObject*>(m_pPersonWeLookingAt);
		if (GO && xrr_npc_is_busy(GO->ID()))
			return;
		RunTalkDialog(m_pPersonWeLookingAt, false);
	}
}

void CActor::RunTalkDialog(CInventoryOwner* talk_partner, bool disable_break)
{
	auto* mgr = XrrNetManager::get();

	// xrRazom: peer must request NPC lock from host before opening dialog.
	if (mgr && mgr->is_session_active() && !mgr->is_host())
	{
		CGameObject* GO = smart_cast<CGameObject*>(talk_partner);
		if (GO)
		{
			u16 lid = mgr->pending_npc_lock_local_id();
			if (lid == u16(-1) || lid != GO->ID())
			{
				// New request (or switching to different NPC — cancel old).
				if (lid != u16(-1) && lid != GO->ID())
				{
					mgr->send_npc_unlock(mgr->pending_npc_lock_host_id());
					mgr->clear_pending_npc_lock();
				}
				Msg("[xrRazom] RunTalkDialog PEER: requesting NPC lock for local_id=%u", GO->ID());
				mgr->request_npc_lock(GO->ID());
				m_pending_talk_partner       = talk_partner;
				m_pending_talk_disable_break = disable_break;
			}
			return; // Always block — either just sent request or still waiting.
		}
	}

	// xrRazom: host checks if NPC is already locked by a peer.
	if (mgr && mgr->is_session_active() && mgr->is_host())
	{
		CGameObject* GO = smart_cast<CGameObject*>(talk_partner);
		if (GO && xrr_npc_lock_is_held(GO->ID()))
		{
			Msg("[xrRazom] RunTalkDialog HOST: NPC %u is locked, blocking dialog", GO->ID());
			return;
		}
	}

	//предложить поговорить с нами
	if (talk_partner->OfferTalk(this))
	{
		// xrRazom: host self-lock — prevents peers from locking the same NPC.
		if (mgr && mgr->is_session_active() && mgr->is_host())
		{
			CGameObject* GO = smart_cast<CGameObject*>(talk_partner);
			if (GO)
			{
				xrr_npc_lock_try(GO->ID(), k_HSteamNetConnection_Invalid);
				xrr_npc_busy_add(GO->ID());
				// Broadcast to all peers so they disable talk on their copy.
				XrrWriter bcast;
				bcast.w_u32(static_cast<u32>(GO->ID()));
				mgr->send_rpc_all(XrrMsgType::NPC_LOCK, bcast.buf);
				Msg("[xrRazom] RunTalkDialog HOST: self-locked NPC %u, broadcast to peers", GO->ID());
			}
		}

		StartTalk(talk_partner);

		if (CurrentGameUI()->TopInputReceiver())
			CurrentGameUI()->TopInputReceiver()->HideDialog();

		//		smart_cast<CUIGameSP*>(CurrentGameUI())->StartTalk(disable_break);
		smart_cast<CUIGameSP*>(CurrentGameUI())->StartTalk(talk_partner->bDisableBreakDialog);
	}
}

void CActor::ResumeTalkDialog()
{
	if (!m_pending_talk_partner) return;

	CInventoryOwner* partner = m_pending_talk_partner;
	m_pending_talk_partner = nullptr;

	// The host already granted the lock — skip OfferTalk() checks (IsTalkEnabled, distance, etc.)
	// and force the dialog open. Use StartTalk directly.
	CEntityAlive* ea = smart_cast<CEntityAlive*>(partner);
	if (!ea || !ea->g_Alive())
	{
		// NPC died between request and grant — release lock.
		auto* mgr = XrrNetManager::get();
		if (mgr && mgr->pending_npc_lock_host_id() != 0)
		{
			mgr->send_npc_unlock(mgr->pending_npc_lock_host_id());
			mgr->clear_pending_npc_lock();
		}
		Msg("[xrRazom] ResumeTalkDialog: NPC dead, released lock");
		return;
	}

	partner->StartTalk(this);
	StartTalk(partner);

	if (CurrentGameUI()->TopInputReceiver())
		CurrentGameUI()->TopInputReceiver()->HideDialog();

	smart_cast<CUIGameSP*>(CurrentGameUI())->StartTalk(partner->bDisableBreakDialog);
	Msg("[xrRazom] ResumeTalkDialog: dialog opened successfully");
}

void CActor::StartTalk(CInventoryOwner* talk_partner)
{
	CGameObject* GO = smart_cast<CGameObject*>(talk_partner);
	VERIFY(GO);
	CInventoryOwner::StartTalk(talk_partner);

	if (cam_freelook == eflEnabled || cam_freelook == eflEnabling)
		cam_UnsetFreelook();
}

void CActor::NewPdaContact(CInventoryOwner* pInvOwner)
{
	if (!IsGameTypeSingle()) return;

	bool b_alive = !!(smart_cast<CEntityAlive*>(pInvOwner))->g_Alive();
	CurrentGameUI()->UIMainIngameWnd->AnimateContacts(b_alive);

	Level().MapManager().AddRelationLocation(pInvOwner);
}

void CActor::LostPdaContact(CInventoryOwner* pInvOwner)
{
	CGameObject* GO = smart_cast<CGameObject*>(pInvOwner);
	if (GO)
	{
		for (int t = ALife::eRelationTypeFriend; t < ALife::eRelationTypeLast; ++t)
		{
			ALife::ERelationType tt = (ALife::ERelationType)t;
			Level().MapManager().RemoveMapLocation(RELATION_REGISTRY().GetSpotName(tt), GO->ID());
		}
		Level().MapManager().RemoveMapLocation("deadbody_location", GO->ID());
	};
}

void CActor::AddGameNews_deffered(GAME_NEWS_DATA& news_data, u32 delay)
{
	GAME_NEWS_DATA* d = xr_new<GAME_NEWS_DATA>(news_data);
	//*d = news_data;
	m_defferedMessages.push_back(SDefNewsMsg());
	m_defferedMessages.back().news_data = d;
	m_defferedMessages.back().time = Device.dwTimeGlobal + delay;
	std::sort(m_defferedMessages.begin(), m_defferedMessages.end());
}

void CActor::UpdateDefferedMessages()
{
	while (m_defferedMessages.size())
	{
		SDefNewsMsg& M = m_defferedMessages.back();
		if (M.time <= Device.dwTimeGlobal)
		{
			AddGameNews(*M.news_data);
			xr_delete(M.news_data);
			m_defferedMessages.pop_back();
		}
		else
			break;
	}
}

bool CActor::OnDialogSoundHandlerStart(CInventoryOwner* inv_owner, LPCSTR phrase)
{
	CAI_Trader* trader = smart_cast<CAI_Trader*>(inv_owner);
	if (!trader) return false;

	trader->dialog_sound_start(phrase);
	return true;
}

bool CActor::OnDialogSoundHandlerStop(CInventoryOwner* inv_owner)
{
	CAI_Trader* trader = smart_cast<CAI_Trader*>(inv_owner);
	if (!trader) return false;

	trader->dialog_sound_stop();
	return true;
}

#ifdef DEBUG
void CActor::DumpTasks()
{
	Level().GameTaskManager().DumpTasks();
}
#endif // DEBUG
