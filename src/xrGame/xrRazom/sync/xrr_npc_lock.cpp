#include "stdafx.h"
#include "xrr_npc_lock.h"
#include "xrr_trade_sync.h"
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

xr_vector<u32> xrr_npc_lock_release_all(HSteamNetConnection holder)
{
    xr_vector<u32> released;
    for (auto it = s_locks.begin(); it != s_locks.end(); )
    {
        if (it->second.holder == holder)
        {
            released.push_back(it->first);
            it = s_locks.erase(it);
        }
        else
            ++it;
    }
    return released;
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

    // Collect timed-out ids first: erasing here invalidates the iterator, and
    // xrr_host_force_unlock_npc re-enters this map via xrr_npc_lock_release.
    const u32 now = Device.dwTimeGlobal;
    xr_vector<u32> timed_out;
    for (auto it = s_locks.begin(); it != s_locks.end(); )
    {
        if (now - it->second.lock_time_ms >= LOCK_TIMEOUT_MS)
        {
            timed_out.push_back(it->first);
            it = s_locks.erase(it);
        }
        else
            ++it;
    }

    // Finish the unlock (re-enable talk, clear busy, notify peers) so a stale
    // lock actually restores talkability instead of just vanishing from the map.
    for (u32 npc_host_id : timed_out)
    {
        Msg("[xrRazom] NPC lock timeout: npc_id=%u", npc_host_id);
        xrr_host_force_unlock_npc(npc_host_id);
    }
}

// ── Peer-side pending lock state (forward-declared for xrr_npc_lock_clear) ──

static u32 s_pending_lock_host_id  = 0;
static u16 s_pending_lock_local_id = u16(-1);

// ── Local "busy NPC" set ───────────────────────────────────────────────────

static xr_set<u16> s_busy_npcs;

void xrr_npc_busy_add(u16 local_id)    { s_busy_npcs.insert(local_id); }
void xrr_npc_busy_remove(u16 local_id) { s_busy_npcs.erase(local_id); }
bool xrr_npc_is_busy(u16 local_id)     { return s_busy_npcs.count(local_id) > 0; }

void xrr_npc_lock_clear()
{
    s_locks.clear();
    s_busy_npcs.clear();
    s_pending_lock_host_id  = 0;
    s_pending_lock_local_id = u16(-1);
}

// ── Peer-side pending lock — outbound sends ─────────────────────────────────

u32  xrr_pending_npc_lock_host_id()  { return s_pending_lock_host_id; }
u16  xrr_pending_npc_lock_local_id() { return s_pending_lock_local_id; }
void xrr_clear_pending_npc_lock()    { s_pending_lock_host_id = 0; s_pending_lock_local_id = u16(-1); }

void xrr_request_npc_lock(u16 local_npc_id)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || mgr->is_host()) return;

    // A mirror wears the host's id (wave 5), and a static all.spawn NPC shares it
    // — either way the local id IS the host id.
    const u32 host_id = static_cast<u32>(local_npc_id);

    Msg("[xrRazom] request_npc_lock: id=%u (mirror=%s)",
        local_npc_id, mgr->mirrors().is_mirror(local_npc_id) ? "yes" : "no");

    s_pending_lock_host_id  = host_id;
    s_pending_lock_local_id = local_npc_id;

    XrrWriter w;
    w.w_u32(host_id);
    mgr->send_to_host_reliable(XrrMsgType::NPC_LOCK, w.buf);
}

void xrr_send_npc_unlock(u32 npc_host_id)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr) return;

    XrrWriter w;
    w.w_u32(npc_host_id);

    if (mgr->is_host())
        mgr->send_rpc_all(XrrMsgType::NPC_UNLOCK, w.buf);
    else
        mgr->send_to_host_reliable(XrrMsgType::NPC_UNLOCK, w.buf);
}

// Engine-bridge (CUITalkWnd): release the NPC interaction lock when the talk
// dialog closes. Host releases + broadcasts; peer sends the unlock for its
// pending lock. Self-gating so the UI file carries no session logic.
void xrr_on_talk_dialog_closed(u16 npc_local_id)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_session_active()) return;

    if (mgr->is_host())
    {
        xrr_npc_lock_release(npc_local_id);
        xrr_npc_busy_remove(npc_local_id);
        xrr_send_npc_unlock(static_cast<u32>(npc_local_id));
    }
    else if (xrr_pending_npc_lock_host_id() != 0)
    {
        xrr_send_npc_unlock(xrr_pending_npc_lock_host_id());
        xrr_clear_pending_npc_lock();

        // A stock request may still be in flight (host defers the response
        // behind a buy_supplies restock). The peer just left the conversation
        // — a late response must not pop the trade window open mid-walk.
        // Clearing the pending flag makes it reconcile silently (open_ui=false
        // in xrr_npc_snapshot_arrived) and mark the trader synced, so the next
        // talk+trade opens instantly with correct stock.
        xrr_trade_set_stock_pending(false);
    }
}

// ── Bridge functions for actor_communication.cpp ──────────────────────────

XrrTalkResult xrr_talk_peer_request(u16 npc_local_id)
{
    auto* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_session_active() || mgr->is_host())
        return XRR_TALK_PROCEED;

    u16 lid = s_pending_lock_local_id;
    if (lid != u16(-1) && lid == npc_local_id)
        return XRR_TALK_BLOCKED;

    if (lid != u16(-1) && lid != npc_local_id)
    {
        xrr_send_npc_unlock(s_pending_lock_host_id);
        xrr_clear_pending_npc_lock();
    }
    Msg("[xrRazom] xrr_talk_peer_request: requesting NPC lock for local_id=%u", npc_local_id);
    xrr_request_npc_lock(npc_local_id);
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
    if (s_pending_lock_host_id != 0)
    {
        xrr_send_npc_unlock(s_pending_lock_host_id);
        xrr_clear_pending_npc_lock();
    }
}
