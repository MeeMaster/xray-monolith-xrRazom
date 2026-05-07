#include "stdafx.h"
#include "xrr_npc_lock.h"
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
