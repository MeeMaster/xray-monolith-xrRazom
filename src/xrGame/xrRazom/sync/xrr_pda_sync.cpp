#include "stdafx.h"
#include "pch_script.h"
#include "xrr_pda_sync.h"
#include "../net/xrr_net_manager.h"
#include "../core/xrr_buf.h"
#include "Level.h"
#include "map_manager.h"
#include "map_location.h"
#include "ai_space.h"
#include "alife_simulator.h"
#include "alife_object_registry.h"
#include "xrServer_Objects_ALife_Monsters.h"  // CSE_ALifeHumanStalker / CSE_ALifeTraderAbstract
#include <cstring>
#include <unordered_map>
#include <unordered_set>
#include <string>

// Per-family port lands incrementally on top of the skeleton:
//   * sterrain (circle_* / primary_object / fast_travel) — this commit.
//   * role markers, faction spots, render decision, stash family — follow-up
//     commits. Until then the live behaviour for those families still runs
//     through xrRazom/gamedata/scripts/xrr_pda_sync.script.

namespace XrrPdaSync
{
namespace
{
    bool s_session_active = false;
    bool s_as_host        = false;

    // Sterrain spot family — direct-id (peer applies with host's server id
    // directly). Source of truth for is_sterrain_spot() and the host-side
    // dedup table.
    constexpr const char* STERRAIN_SPOTS[] = {
        "circle_stalker",  "circle_bandit",   "circle_csky",   "circle_army",
        "circle_freedom",  "circle_dolg",     "circle_ecolog", "circle_killer",
        "circle_monolith", "circle_renegade", "circle_greh",   "circle_isg",
        "circle_zombied",  "circle_empty",    "circle_target",
        "primary_object",  "fast_travel",
    };

    // Host-side dedup: which sterrain spots have we already broadcast for
    // each alife id. Populated by the Lua-seam hook (on_lua_spot_added)
    // when the spot string matches the sterrain family. Cleared in
    // on_session_end.
    std::unordered_map<u16, std::unordered_set<std::string>> s_host_sterrain_known;

    bool host_sterrain_remember(u16 id, pcstr spot)
    {
        return s_host_sterrain_known[id].insert(spot).second;  // true if newly inserted
    }

    bool host_sterrain_forget(u16 id, pcstr spot)
    {
        auto it = s_host_sterrain_known.find(id);
        if (it == s_host_sterrain_known.end()) return false;
        bool erased = it->second.erase(spot) > 0;
        if (it->second.empty()) s_host_sterrain_known.erase(it);
        return erased;
    }

    // Per-thread: true while we're applying a remote map-spot delta and call
    // the Lua-seam wrappers ourselves. The hooks short-circuit so we don't
    // re-broadcast the placement back to the wire.
    thread_local bool tl_in_remote_apply = false;

    // Cap diagnostic logs so the Lua module's existing broadcasts (which still
    // own the live behaviour) don't drown the log while we observe the seam.
    int s_diag_logs_remaining = 20;

    bool diag_take()
    {
        if (s_diag_logs_remaining <= 0) return false;
        --s_diag_logs_remaining;
        return true;
    }

    // ── Role marker family (mirror-translated NPCs) ─────────────────────────
    constexpr const char* IMPORTANT_SPOTS[] = {
        "ui_pda2_trader_location",
        "ui_pda2_mechanic_location",
        "ui_pda2_medic_location",
        "ui_pda2_barman_location",
        "ui_pda2_quest_npc_location",
        "ui_pda2_special_location",
        "ui_pda2_scout_location",
    };

    constexpr u32 PENDING_ROLE_TTL_MS    = 30000;
    constexpr u32 RETRY_TICK_INTERVAL_MS = 1000;

    // Host: which role markers we've broadcast for each id.
    std::unordered_map<u16, std::unordered_set<std::string>> s_host_role_known;

    // Peer: which role markers we've successfully applied for each host srv_id.
    std::unordered_map<u32, std::unordered_set<std::string>> s_role_tracked;

    // Peer: deferred apply queue for entries arriving before mirror is ready.
    struct PendingRole { u32 srv_id; std::string spot; u32 deadline_ms; };
    xr_vector<PendingRole> s_pending_role;
    u32 s_last_retry_tick_ms = 0;

    // Host: one-time discovery-sweep flag. host_role_known might miss markers
    // placed before on_session_start fired (HostEnabled auto-start runs from
    // actor_on_first_update which can fire after stalker_generic placements).
    // First emit_role_to_join_bulk triggers a sweep of online stalkers to
    // backfill before the bulk goes out.
    bool s_host_role_scanned = false;

    bool host_role_remember(u16 id, pcstr spot)
    {
        return s_host_role_known[id].insert(spot).second;
    }

    bool host_role_forget(u16 id, pcstr spot)
    {
        auto it = s_host_role_known.find(id);
        if (it == s_host_role_known.end()) return false;
        bool erased = it->second.erase(spot) > 0;
        if (it->second.empty()) s_host_role_known.erase(it);
        return erased;
    }

    // Forward decls — defined further down next to their state.
    void drain_pending_role();
}

void on_session_start(bool as_host)
{
    s_session_active        = true;
    s_as_host               = as_host;
    s_diag_logs_remaining   = 20;
    Msg("[xrRazom][PDA] session start as_host=%d", as_host ? 1 : 0);
}

void on_session_end()
{
    s_session_active = false;
    s_as_host        = false;
    s_host_sterrain_known.clear();
    s_host_role_known.clear();
    s_host_role_scanned = false;
    s_role_tracked.clear();
    s_pending_role.clear();
    s_last_retry_tick_ms = 0;
    Msg("[xrRazom][PDA] session end");
}

bool is_sterrain_spot(pcstr spot_type)
{
    if (!spot_type) return false;
    for (const char* s : STERRAIN_SPOTS)
        if (std::strcmp(s, spot_type) == 0) return true;
    return false;
}

bool is_role_spot(pcstr spot_type)
{
    if (!spot_type) return false;
    for (const char* s : IMPORTANT_SPOTS)
        if (std::strcmp(s, spot_type) == 0) return true;
    return false;
}

// Per-tick update — drains the role-marker retry queue at a fixed cadence so
// peer entries deferred by a missing mirror keep retrying until the mirror
// comes online or PENDING_ROLE_TTL_MS elapses. Faction render / faction
// retry land here in commit 2c.
void update()
{
    if (s_as_host)         return;
    if (!s_session_active) return;
    if (s_pending_role.empty()) return;

    const u32 now = Device.dwTimeGlobal;
    if (now - s_last_retry_tick_ms < RETRY_TICK_INTERVAL_MS) return;
    s_last_retry_tick_ms = now;
    drain_pending_role();
}

void on_lua_spot_added(u16 id, pcstr spot_type, pcstr hint, bool serializable)
{
    if (tl_in_remote_apply) return;
    if (!s_session_active)  return;
    (void)hint;
    (void)serializable;

    if (s_as_host && is_sterrain_spot(spot_type))
    {
        if (host_sterrain_remember(id, spot_type))
        {
            if (XrrNetManager* mgr = XrrNetManager::get())
                mgr->send_map_spot_sterrain_add(id, spot_type);
        }
        return;
    }

    if (s_as_host && is_role_spot(spot_type))
    {
        if (host_role_remember(id, spot_type))
        {
            if (XrrNetManager* mgr = XrrNetManager::get())
                mgr->send_map_spot_role_add(id, spot_type);
        }
        return;
    }

    if (diag_take())
        Msg("[xrRazom][PDA][seam] add%s id=%u spot=%s",
            serializable ? "_ser" : "", id, spot_type ? spot_type : "");
}

void on_lua_spot_removed(u16 id, pcstr spot_type)
{
    if (tl_in_remote_apply) return;
    if (!s_session_active)  return;

    if (s_as_host && is_sterrain_spot(spot_type))
    {
        if (host_sterrain_forget(id, spot_type))
        {
            if (XrrNetManager* mgr = XrrNetManager::get())
                mgr->send_map_spot_sterrain_remove(id, spot_type);
        }
        return;
    }

    if (s_as_host && is_role_spot(spot_type))
    {
        if (host_role_forget(id, spot_type))
        {
            if (XrrNetManager* mgr = XrrNetManager::get())
                mgr->send_map_spot_role_remove(id, spot_type);
        }
        return;
    }

    if (diag_take())
        Msg("[xrRazom][PDA][seam] remove id=%u spot=%s", id, spot_type ? spot_type : "");
}

void on_lua_spot_removed_all(u16 id)
{
    if (tl_in_remote_apply) return;
    if (!s_session_active)  return;
    if (diag_take())
        Msg("[xrRazom][PDA][seam] remove_all id=%u", id);
}

RemoteApplyScope::RemoteApplyScope()  { tl_in_remote_apply = true;  }
RemoteApplyScope::~RemoteApplyScope() { tl_in_remote_apply = false; }
bool in_remote_apply()                { return tl_in_remote_apply;  }

// ── Sterrain receive (peer-side apply) ───────────────────────────────────────

namespace
{
    void apply_sterrain_add_local(u16 id, pcstr spot_type)
    {
        if (!spot_type || !*spot_type) return;
        const shared_str spot_ss(spot_type);
        if (Level().MapManager().HasMapLocation(spot_ss, id)) return;
        RemoteApplyScope scope;  // suppress echo via the level_script.cpp seam hooks
        Level().MapManager().AddMapLocation(spot_ss, id);
    }

    void apply_sterrain_remove_local(u16 id, pcstr spot_type)
    {
        if (!spot_type || !*spot_type) return;
        const shared_str spot_ss(spot_type);
        if (!Level().MapManager().HasMapLocation(spot_ss, id)) return;
        RemoteApplyScope scope;
        Level().MapManager().RemoveMapLocation(spot_ss, id);
    }
}

void recv_delta_sterrain_add(u32 srv_id, pcstr spot_type)
{
    if (s_as_host) return;  // host-originated; we sent it
    apply_sterrain_add_local(static_cast<u16>(srv_id), spot_type);
}

void recv_delta_sterrain_remove(u32 srv_id, pcstr spot_type)
{
    if (s_as_host) return;
    apply_sterrain_remove_local(static_cast<u16>(srv_id), spot_type);
}

void recv_join_sterrain(pcstr spot_type, u32 srv_id)
{
    if (s_as_host) return;
    apply_sterrain_add_local(static_cast<u16>(srv_id), spot_type);
}

// ── Sterrain join-bulk writer (host-side) ────────────────────────────────────

void append_sterrain_to_join_bulk(XrrWriter& w, u16& count)
{
    if (!s_as_host) return;
    for (const auto& kv : s_host_sterrain_known)
    {
        const u16 id = kv.first;
        for (const auto& spot : kv.second)
        {
            w.w_str(spot.c_str());
            w.w_u32(static_cast<u32>(id));
            ++count;
        }
    }
}

// ── Role marker receive (peer-side apply) ────────────────────────────────────

namespace
{
    void apply_role_add_local(u32 srv_id, pcstr spot_type)
    {
        if (!spot_type || !*spot_type) return;
        XrrNetManager* mgr = XrrNetManager::get();
        if (!mgr) return;

        // Already tracked → no-op (re-application is harmless but spammy in logs).
        auto tracked = s_role_tracked.find(srv_id);
        if (tracked != s_role_tracked.end() && tracked->second.count(spot_type)) return;

        const u16 loc_id = mgr->get_local_id_by_server_id(static_cast<u16>(srv_id));
        if (loc_id == u16(-1))
        {
            // Mirror not yet online — defer for retry tick to drain.
            s_pending_role.push_back({ srv_id, spot_type, Device.dwTimeGlobal + PENDING_ROLE_TTL_MS });
            return;
        }

        const shared_str spot_ss(spot_type);
        if (!Level().MapManager().HasMapLocation(spot_ss, loc_id))
        {
            // Resolve hint from the local alife entry's character_name —
            // mirrored peer NPCs carry the host's name through the spawn bulk.
            pcstr hint = "";
            if (CSE_Abstract* se = ai().alife().objects().object(loc_id, true))
                if (auto* trader = smart_cast<CSE_ALifeTraderAbstract*>(se))
                    hint = trader->m_character_name.c_str();

            RemoteApplyScope scope;
            CMapLocation* ml = Level().MapManager().AddMapLocation(spot_ss, loc_id);
            if (ml && hint && *hint) ml->SetHint(hint);
        }

        s_role_tracked[srv_id].insert(spot_type);
    }

    void apply_role_remove_local(u32 srv_id, pcstr spot_type)
    {
        if (!spot_type || !*spot_type) return;
        XrrNetManager* mgr = XrrNetManager::get();
        if (!mgr) return;

        auto tracked = s_role_tracked.find(srv_id);
        if (tracked == s_role_tracked.end() || !tracked->second.count(spot_type)) return;

        const u16 loc_id = mgr->get_local_id_by_server_id(static_cast<u16>(srv_id));
        if (loc_id != u16(-1))
        {
            const shared_str spot_ss(spot_type);
            if (Level().MapManager().HasMapLocation(spot_ss, loc_id))
            {
                RemoteApplyScope scope;
                Level().MapManager().RemoveMapLocation(spot_ss, loc_id);
            }
        }

        tracked->second.erase(spot_type);
        if (tracked->second.empty()) s_role_tracked.erase(tracked);
    }

    // Drain the deferred-apply queue: retry resolves, drop entries past their
    // deadline. Called every RETRY_TICK_INTERVAL_MS from update().
    void drain_pending_role()
    {
        if (s_pending_role.empty()) return;
        XrrNetManager* mgr = XrrNetManager::get();
        if (!mgr) return;

        const u32 now = Device.dwTimeGlobal;
        for (auto it = s_pending_role.begin(); it != s_pending_role.end(); )
        {
            const u16 loc_id = mgr->get_local_id_by_server_id(static_cast<u16>(it->srv_id));
            if (loc_id != u16(-1))
            {
                const u32 srv_copy = it->srv_id;
                const std::string spot_copy = it->spot;
                it = s_pending_role.erase(it);
                apply_role_add_local(srv_copy, spot_copy.c_str());
            }
            else if (now > it->deadline_ms)
            {
                Msg("[xrRazom][PDA] gave up on role srv=%u spot=%s", it->srv_id, it->spot.c_str());
                it = s_pending_role.erase(it);
            }
            else
            {
                ++it;
            }
        }
    }
}

void recv_delta_role_add(u32 srv_id, pcstr spot_type)
{
    if (s_as_host) return;
    apply_role_add_local(srv_id, spot_type);
}

void recv_delta_role_remove(u32 srv_id, pcstr spot_type)
{
    if (s_as_host) return;
    apply_role_remove_local(srv_id, spot_type);
}

void recv_join_role_marker(pcstr spot_type, u32 srv_id)
{
    if (s_as_host) return;
    apply_role_add_local(srv_id, spot_type);
}

// Death hook: peer drops role_tracked entries for the dying NPC and removes
// any leftover map markers from the local PDA (engine cleans up on despawn,
// but explicit removal avoids stale markers if despawn is delayed).
void on_entity_died(u16 local_id)
{
    if (s_as_host)         return;  // host has no role_tracked state
    if (!s_session_active) return;

    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr) return;
    const u16 host_srv = mgr->get_server_id_by_local_id(local_id);
    if (host_srv == u16(-1)) return;

    auto it = s_role_tracked.find(static_cast<u32>(host_srv));
    if (it == s_role_tracked.end()) return;

    {
        RemoteApplyScope scope;
        for (const auto& spot : it->second)
        {
            const shared_str spot_ss(spot.c_str());
            if (Level().MapManager().HasMapLocation(spot_ss, local_id))
                Level().MapManager().RemoveMapLocation(spot_ss, local_id);
        }
    }
    s_role_tracked.erase(it);
}

// ── Role join-bulk writer (host-side) ────────────────────────────────────────

namespace
{
    // One-time discovery sweep: walks online stalkers, queries the map manager
    // for any role markers, and backfills s_host_role_known. Covers placements
    // that landed before on_session_start fired (HostEnabled auto-start runs
    // from actor_on_first_update, which can fire after stalker_generic resets
    // and re-applies role markers on online NPCs).
    void host_role_discovery_sweep()
    {
        if (s_host_role_scanned) return;
        s_host_role_scanned = true;

        if (!ai().get_alife()) return;
        const auto& objects = ai().alife().objects().objects();
        u32 found = 0;
        for (const auto& kv : objects)
        {
            CSE_ALifeDynamicObject* se = kv.second;
            if (!se || !se->m_bOnline) continue;
            if (!smart_cast<CSE_ALifeHumanStalker*>(se)) continue;

            for (const char* spot : IMPORTANT_SPOTS)
            {
                const shared_str spot_ss(spot);
                if (Level().MapManager().HasMapLocation(spot_ss, se->ID))
                {
                    if (host_role_remember(se->ID, spot)) ++found;
                }
            }
        }
        if (found > 0)
            Msg("[xrRazom][PDA] role discovery sweep: backfilled %u markers", found);
    }
}

void append_role_to_join_bulk(XrrWriter& w, u16& count)
{
    if (!s_as_host) return;
    host_role_discovery_sweep();
    for (const auto& kv : s_host_role_known)
    {
        const u16 id = kv.first;
        for (const auto& spot : kv.second)
        {
            w.w_str(spot.c_str());
            w.w_u32(static_cast<u32>(id));
            ++count;
        }
    }
}

}  // namespace XrrPdaSync

