#include "stdafx.h"
#include "xrr_npc_lock.h"
#include "../core/xrr_engine_bridge.h"
#include "../net/xrr_net_manager.h"
#include "../core/xrr_buf.h"
#include "../net/xrr_net_rpc.h"
#include "../../HUDManager.h"

static constexpr u32 LOCK_TIMEOUT_MS = 300000; // 5 min auto-release

struct NpcLock {
    HSteamNetConnection holder;
    u32 lock_time_ms;
};

static xr_map<u32, NpcLock> s_locks;

bool xrr_npc_lock_try(u32 npc_host_id, HSteamNetConnection holder)
{
    auto it = s_locks.find(npc_host_id);
    if (it != s_locks.end())
        return false;

    NpcLock lk;
    lk.holder       = holder;
    lk.lock_time_ms = Device.dwTimeGlobal;
    s_locks[npc_host_id] = lk;
    return true;
}

void xrr_npc_lock_release(u32 npc_host_id)
{
    s_locks.erase(npc_host_id);
}

void xrr_npc_lock_release_all(HSteamNetConnection holder)
{
    for (auto it = s_locks.begin(); it != s_locks.end(); )
    {
        if (it->second.holder == holder)
            it = s_locks.erase(it);
        else
            ++it;
    }
}

bool xrr_npc_lock_is_held(u32 npc_host_id)
{
    return s_locks.count(npc_host_id) > 0;
}

bool xrr_npc_lock_is_held_by(u32 npc_host_id, HSteamNetConnection holder)
{
    auto it = s_locks.find(npc_host_id);
    return it != s_locks.end() && it->second.holder == holder;
}

void xrr_npc_lock_tick()
{
    if (s_locks.empty()) return;

    const u32 now = Device.dwTimeGlobal;
    for (auto it = s_locks.begin(); it != s_locks.end(); )
    {
        if (now - it->second.lock_time_ms >= LOCK_TIMEOUT_MS)
        {
            Msg("[xrRazom] NPC lock timeout: npc_id=%u", it->first);
            it = s_locks.erase(it);
        }
        else
            ++it;
    }
}

// ── Local "busy NPC" set ───────────────────────────────────────────────────

static xr_set<u16> s_busy_npcs;

void xrr_npc_busy_add(u16 local_id)    { s_busy_npcs.insert(local_id); }
void xrr_npc_busy_remove(u16 local_id) { s_busy_npcs.erase(local_id); }
bool xrr_npc_is_busy(u16 local_id)     { return s_busy_npcs.count(local_id) > 0; }

void xrr_npc_lock_clear()
{
    s_locks.clear();
    s_busy_npcs.clear();
}

// ── Bridge functions for actor_communication.cpp ──────────────────────────

XrrTalkResult xrr_talk_peer_request(u16 npc_local_id)
{
    auto* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_session_active() || mgr->is_host())
        return XRR_TALK_PROCEED;

    u16 lid = mgr->pending_npc_lock_local_id();
    if (lid != u16(-1) && lid == npc_local_id)
        return XRR_TALK_BLOCKED;

    if (lid != u16(-1) && lid != npc_local_id)
    {
        mgr->send_npc_unlock(mgr->pending_npc_lock_host_id());
        mgr->clear_pending_npc_lock();
    }
    Msg("[xrRazom] xrr_talk_peer_request: requesting NPC lock for local_id=%u", npc_local_id);
    mgr->request_npc_lock(npc_local_id);
    return XRR_TALK_REQUEST_SENT;
}

bool xrr_talk_host_is_locked(u16 npc_local_id)
{
    auto* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_session_active() || !mgr->is_host())
        return false;
    return xrr_npc_lock_is_held(npc_local_id);
}

void xrr_talk_host_lock(u16 npc_local_id)
{
    auto* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_session_active() || !mgr->is_host())
        return;

    xrr_npc_lock_try(npc_local_id, k_HSteamNetConnection_Invalid);
    xrr_npc_busy_add(npc_local_id);

    XrrWriter bcast;
    bcast.w_u32(static_cast<u32>(npc_local_id));
    mgr->send_rpc_all(XrrMsgType::NPC_LOCK, bcast.buf);
    Msg("[xrRazom] xrr_talk_host_lock: self-locked NPC %u, broadcast to peers", npc_local_id);
}

void xrr_talk_release_pending()
{
    auto* mgr = XrrNetManager::get();
    if (!mgr) return;
    if (mgr->pending_npc_lock_host_id() != 0)
    {
        mgr->send_npc_unlock(mgr->pending_npc_lock_host_id());
        mgr->clear_pending_npc_lock();
    }
}
