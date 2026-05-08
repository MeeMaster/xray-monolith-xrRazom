#include "stdafx.h"
#include "pch_script.h"
#include "xrr_pda_sync.h"
#include "xrr_container_sync.h"
#include "../net/xrr_net_manager.h"
#include "../core/xrr_buf.h"
#include "Level.h"
#include "map_manager.h"
#include "map_location.h"
#include "ai_space.h"
#include "script_engine.h"
#include "alife_simulator.h"
#include "alife_object_registry.h"
#include "alife_graph_registry.h"             // game_graph
#include "ai_object_location.h"               // CGameObject::ai_location()
#include "xrServer_Objects_ALife_Monsters.h"  // CSE_ALifeHumanStalker / CSE_ALifeTraderAbstract / CSE_ALifeOnlineOfflineGroup
#include "Actor.h"
#include "Inventory.h"
#include "inventory_item.h"
#include "character_info.h"
#include "specific_character.h"               // CHARACTER_COMMUNITY
#include "relation_registry.h"                // RELATION_REGISTRY
#include "xrr_pstor_serialize.h"              // pstor_patch_u16
#include "../net/xrr_net_rpc.h"               // XrrRpcDispatcher
#include <cstring>
#include <unordered_map>
#include <unordered_set>
#include <string>

// All four PDA spot families (sterrain, role markers, faction warfare, stash)
// are fully ported to C++. Stash peer-side anchor resolution uses a thin Lua
// trampoline to xrr_resolve_task_anchor (shadow-spawn chain stays in Lua).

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

    // ── Faction spot family (warfare_<faction>_spot, squad-anchored) ────────
    //
    // Index → faction-string AND faction-string → index. Wire format encodes
    // the faction as a u8 id; render decisions need the string form for
    // RELATION_REGISTRY lookups.
    constexpr const char* FACTION_NAMES[] = {
        "stalker",  // 1
        "bandit",   // 2
        "csky",     // 3
        "army",     // 4
        "freedom",  // 5
        "dolg",     // 6
        "ecolog",   // 7
        "killer",   // 8
        "monolith", // 9
        "greh",     // 10
        "renegade", // 11
        "isg",      // 12
        "zombied",  // 13
        "monster",  // 14
    };

    pcstr faction_id_to_name(u8 fac_id)
    {
        if (fac_id < 1 || fac_id > sizeof(FACTION_NAMES) / sizeof(FACTION_NAMES[0])) return "stalker";
        return FACTION_NAMES[fac_id - 1];
    }

    u8 faction_name_to_id(pcstr name)
    {
        if (!name) return 1;
        for (u8 i = 0; i < sizeof(FACTION_NAMES) / sizeof(FACTION_NAMES[0]); ++i)
            if (std::strcmp(name, FACTION_NAMES[i]) == 0) return static_cast<u8>(i + 1);
        return 1;  // default to stalker
    }

    struct WarfareSpotEntry { const char* spot; const char* fac; };
    // 13 entries — faction_id 14 (monster) deliberately has no warfare spot.
    constexpr WarfareSpotEntry WARFARE_SPOTS[] = {
        { "warfare_stalker_spot",  "stalker"  },
        { "warfare_bandit_spot",   "bandit"   },
        { "warfare_csky_spot",     "csky"     },
        { "warfare_army_spot",     "army"     },
        { "warfare_freedom_spot",  "freedom"  },
        { "warfare_duty_spot",     "dolg"     },
        { "warfare_ecolog_spot",   "ecolog"   },
        { "warfare_killer_spot",   "killer"   },
        { "warfare_monolith_spot", "monolith" },
        { "warfare_renegade_spot", "renegade" },
        { "warfare_greh_spot",     "greh"     },
        { "warfare_isg_spot",      "isg"      },
        { "warfare_zombied_spot",  "zombied"  },
    };

    pcstr faction_for_spot(pcstr spot)
    {
        if (!spot) return nullptr;
        for (const auto& e : WARFARE_SPOTS)
            if (std::strcmp(e.spot, spot) == 0) return e.fac;
        return nullptr;
    }

    pcstr spot_for_faction(pcstr fac)
    {
        if (!fac) return "warfare_stalker_spot";
        for (const auto& e : WARFARE_SPOTS)
            if (std::strcmp(e.fac, fac) == 0) return e.spot;
        return "warfare_stalker_spot";
    }

    // Host: which squads we've broadcast a faction-add for (idempotent guard).
    std::unordered_set<u32> s_host_fac_known;

    // Peer: per-squad render state. info.spot holds the currently-placed
    // warfare spot string (or empty if no spot active). info.last_loc_id
    // is the local CObject id where the spot was last placed (for clean
    // remove if the mirror id changes, e.g. cross-level transitions).
    struct FactionEntry
    {
        std::string fac;        // faction string (resolved from fac_id at apply time)
        u32         comm_srv;   // host's commander srv_id
        std::string spot;       // current warfare_*_spot, "" = none
        u16         last_loc_id;  // last local id where spot was placed, u16(-1) if never
    };
    std::unordered_map<u32, FactionEntry> s_faction_tracked;

    // Peer: commander srv_id → squad srv_id (death lookup).
    std::unordered_map<u32, u32> s_comm_to_squad;

    // Peer: throttle render — Lua coalesced via CreateTimeEvent(0); C++ runs
    // the render at most every RENDER_INTERVAL_MS in update() to avoid
    // recomputing every faction's relation/level on every game tick.
    constexpr u32 RENDER_INTERVAL_MS = 500;
    u32 s_last_render_ms = 0;

    // ── Stash spot family (treasure / tent / sleepbag — shadow-anchored) ──────
    constexpr const char* TREASURE_SPOTS[] = {
        "treasure",
        "treasure_unique",
        "treasure_searched",
        "treasure_all",
        "treasure_all_opened",
        "ui_pda2_actor_sleep_location",
    };

    // Host: known stash placements. Populated by the Lua-seam hook on host
    // and by a one-time brute-scan of alife on first join-bulk request
    // (catches save-loaded _ser stashes the seam hook never saw).
    struct StashMeta
    {
        std::string section;
        float x = 0.f, y = 0.f, z = 0.f;
        u32   lvid = 0;
        u16   gvid = 0;
        std::string hint;
    };
    // host_id → (spot_type → meta)
    std::unordered_map<u32, std::unordered_map<std::string, StashMeta>> s_host_stash_known;
    bool s_host_stash_scanned = false;

    // Peer: host_id → (spot_type → local anchor_id)
    std::unordered_map<u32, std::unordered_map<std::string, u16>> s_stash_tracked;

    // Peer: host_ids of stashes the local peer requested removal for.
    // Used to decide who gets the backpack item back in the STASH_REMOVE broadcast.
    std::unordered_set<u32> s_pending_stash_removal;

    // Forward decls — defined further down next to their state.
    void drain_pending_role();
    void render_faction_spots();
    void faction_remove_local(u32 squad_srv);
    bool actor_pda_tier(bool& out_can_friends, bool& out_can_neutrals);
}

void on_session_start(bool as_host)
{
    s_session_active        = true;
    s_as_host               = as_host;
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
    s_host_fac_known.clear();
    s_faction_tracked.clear();
    s_comm_to_squad.clear();
    s_last_render_ms = 0;
    s_host_stash_known.clear();
    s_host_stash_scanned = false;
    s_stash_tracked.clear();
    s_pending_stash_removal.clear();
    Msg("[xrRazom][PDA] session end");
}

bool is_faction_spot(pcstr spot_type)
{
    return faction_for_spot(spot_type) != nullptr;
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

bool is_stash_spot(pcstr spot_type)
{
    if (!spot_type) return false;
    for (const char* s : TREASURE_SPOTS)
        if (std::strcmp(s, spot_type) == 0) return true;
    return false;
}

namespace
{
    // Matches stalker_generic.reset_show_spot hint strings so peer markers
    // display the same category label as the host ("Trader", not "Loris").
    pcstr role_spot_hint(pcstr spot_type)
    {
        if (!spot_type) return "";
        if (std::strcmp(spot_type, "ui_pda2_trader_location")    == 0) return "st_ui_pda_legend_trader";
        if (std::strcmp(spot_type, "ui_pda2_mechanic_location")  == 0) return "st_ui_pda_legend_mechanic";
        if (std::strcmp(spot_type, "ui_pda2_medic_location")     == 0) return "st_ui_pda_legend_medic";
        if (std::strcmp(spot_type, "ui_pda2_barman_location")    == 0) return "st_ui_pda_legend_barman";
        if (std::strcmp(spot_type, "ui_pda2_quest_npc_location") == 0) return "st_ui_pda_legend_vip";
        if (std::strcmp(spot_type, "ui_pda2_special_location")   == 0) return "st_ui_pda_legend_special";
        if (std::strcmp(spot_type, "ui_pda2_scout_location")     == 0) return "st_ui_pda_legend_scout";
        return "";
    }
}

// Per-tick update — peer-side: drains the role-marker retry queue at a fixed
// cadence and runs the faction render (PDA-tier-gated, throttled). Host-side:
// no-op.
void update()
{
    if (s_as_host)         return;
    if (!s_session_active) return;

    const u32 now = Device.dwTimeGlobal;

    if (!s_pending_role.empty() && now - s_last_retry_tick_ms >= RETRY_TICK_INTERVAL_MS)
    {
        s_last_retry_tick_ms = now;
        drain_pending_role();
    }

    if (!s_faction_tracked.empty() && now - s_last_render_ms >= RENDER_INTERVAL_MS)
    {
        s_last_render_ms = now;
        render_faction_spots();
    }
}

void on_lua_spot_added(u16 id, pcstr spot_type, pcstr hint, bool serializable)
{
    if (tl_in_remote_apply) return;
    if (!s_session_active)  return;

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

    if (s_as_host)
    {
        if (pcstr fac = faction_for_spot(spot_type))
        {
            // First broadcast for this squad — resolve commander via the
            // alife squad and ship FACTION_ADD with squad/commander/fac_id.
            if (s_host_fac_known.insert(static_cast<u32>(id)).second)
            {
                u32 comm_srv = 0;
                if (ai().get_alife())
                {
                    if (CSE_Abstract* se = ai().alife().objects().object(id, true))
                        if (auto* squad = smart_cast<CSE_ALifeOnlineOfflineGroup*>(se))
                            if (squad->npc_count() > 0)
                                comm_srv = static_cast<u32>(squad->commander_id());
                }
                if (XrrNetManager* mgr = XrrNetManager::get())
                    mgr->send_map_spot_faction_add(static_cast<u32>(id), comm_srv, faction_name_to_id(fac));
            }
            return;
        }
    }

    if (s_as_host && is_stash_spot(spot_type))
    {
        const u32 uid = static_cast<u32>(id);
        auto& slots = s_host_stash_known[uid];
        if (slots.count(spot_type)) return;  // already known
        CSE_ALifeDynamicObject* se = nullptr;
        if (ai().get_alife())
            if (CSE_Abstract* abs = ai().alife().objects().object(id, true))
                se = smart_cast<CSE_ALifeDynamicObject*>(abs);
        StashMeta meta;
        if (se)
        {
            meta.section = se->s_name.c_str();
            meta.x = se->o_Position.x; meta.y = se->o_Position.y; meta.z = se->o_Position.z;
            meta.lvid = se->m_tNodeID;
            meta.gvid = se->m_tGraphID;
        }
        meta.hint = hint ? hint : "";
        if (XrrNetManager* mgr = XrrNetManager::get())
            mgr->send_map_spot_stash_add(uid, spot_type, meta.section.c_str(),
                                         meta.x, meta.y, meta.z, meta.lvid, meta.gvid,
                                         meta.hint.c_str());
        slots.emplace(spot_type, std::move(meta));
        return;
    }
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

    if (s_as_host && faction_for_spot(spot_type))
    {
        if (s_host_fac_known.erase(static_cast<u32>(id)) > 0)
        {
            if (XrrNetManager* mgr = XrrNetManager::get())
                mgr->send_map_spot_faction_remove(static_cast<u32>(id));
        }
        return;
    }

    if (s_as_host && is_stash_spot(spot_type))
    {
        const u32 uid = static_cast<u32>(id);
        auto it = s_host_stash_known.find(uid);
        if (it == s_host_stash_known.end()) return;
        if (it->second.erase(spot_type) > 0)
        {
            if (XrrNetManager* mgr = XrrNetManager::get())
                mgr->send_map_spot_stash_remove(uid, spot_type);
        }
        if (it->second.empty()) s_host_stash_known.erase(it);
        return;
    }

    if (!s_as_host && is_stash_spot(spot_type))
    {
        const u32 host_id = stash_host_id(id);
        if (host_id != 0)
        {
            s_pending_stash_removal.insert(host_id);
            if (XrrNetManager* mgr = XrrNetManager::get())
                mgr->send_peer_stash_remove(host_id, spot_type);
            auto it = s_stash_tracked.find(host_id);
            if (it != s_stash_tracked.end())
            {
                it->second.erase(spot_type);
                if (it->second.empty()) s_stash_tracked.erase(it);
            }
            Msg("[xrRazom][PDA] peer: stash removed local=%u host=%u spot=%s", id, host_id, spot_type);
        }
        else
        {
            Msg("![xrRazom][PDA] peer: stash_host_id=0 for local=%u spot=%s — not tracked", id, spot_type);
        }
        return;
    }
}

void on_lua_spot_removed_all(u16 id)
{
    if (tl_in_remote_apply) return;
    if (!s_session_active)  return;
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
        // primary_object placements are owned by peer's pda.fill_primary_objects
        // (called from xrr_callbacks.OnJoinPreComplete and bind_stalker's first
        // update). That path resolves story_object_id locally and supplies a
        // localized hint string. Pre-placing here would make fill_primary_objects
        // skip its level.map_add_object_spot call (it gates on
        // level.map_has_object_spot == 0), leaving an unhinted marker.
        if (std::strcmp(spot_type, "primary_object") == 0) return;
        // Other sterrain families (circle_* warfare ownership, fast_travel)
        // bail when peer has no local alife entry for this id — matches
        // xrr_pda_sync.script:apply_sterrain_add's safety check.
        if (!ai().get_alife()) return;
        if (!ai().alife().objects().object(id, true)) return;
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
    void apply_role_add_local(u32 srv_id, pcstr spot_type, bool from_drain = false)
    {
        if (!spot_type || !*spot_type) return;
        XrrNetManager* mgr = XrrNetManager::get();
        if (!mgr) return;

        auto tracked = s_role_tracked.find(srv_id);
        if (tracked != s_role_tracked.end() && tracked->second.count(spot_type))
            return;

        const u16 loc_id = mgr->mirrors().client_id(srv_id);
        if (loc_id == u16(-1))
        {
            if (!from_drain)
                s_pending_role.push_back({ srv_id, spot_type, Device.dwTimeGlobal + PENDING_ROLE_TTL_MS });
            return;
        }

        // Wait until the CObject is online. stalker_generic.reset_show_spot
        // runs during net_Spawn scheme setup and calls remove_level_spot which
        // would erase a marker placed before that point. By deferring until
        // the CObject exists we place AFTER the scheme-driven removal.
        if (!Level().Objects.net_Find(loc_id))
        {
            if (!from_drain)
                s_pending_role.push_back({ srv_id, spot_type, Device.dwTimeGlobal + PENDING_ROLE_TTL_MS });
            return;
        }

        const shared_str spot_ss(spot_type);
        if (!Level().MapManager().HasMapLocation(spot_ss, loc_id))
        {
            pcstr hint = role_spot_hint(spot_type);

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

        const u16 loc_id = mgr->mirrors().client_id(srv_id);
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
            if (now > it->deadline_ms)
            {
                Msg("[xrRazom][PDA] gave up on role srv=%u spot=%s", it->srv_id, it->spot.c_str());
                it = s_pending_role.erase(it);
                continue;
            }

            const u16 loc_id = mgr->mirrors().client_id(it->srv_id);
            if (loc_id == u16(-1) || !Level().Objects.net_Find(loc_id))
            {
                ++it;
                continue;
            }

            const u32 srv_copy = it->srv_id;
            const std::string spot_copy = it->spot;
            it = s_pending_role.erase(it);
            apply_role_add_local(srv_copy, spot_copy.c_str(), true);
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

// Death hook — runs for both host and peer. Peer drops role_tracked entries
// and faction-tracked entries for the dying NPC's squad commander; host
// detects "last-of-squad died" and broadcasts FACTION_REMOVE.
void on_entity_died(u16 local_id)
{
    if (!s_session_active) return;

    if (s_as_host)
    {
        // Host: when the last member of a squad dies, broadcast FACTION_REMOVE
        // so peers can drop the squad's spot. Mirrors xrr_pda_sync.script's
        // host_on_npc_death which was the npc_on_death_callback hook.
        if (!ai().get_alife()) return;
        CSE_Abstract* victim_se = ai().alife().objects().object(local_id, true);
        auto* monster = smart_cast<CSE_ALifeMonsterAbstract*>(victim_se);
        if (!monster) return;
        const u16 group = monster->m_group_id;
        if (group == u16(-1)) return;
        CSE_Abstract* group_se = ai().alife().objects().object(group, true);
        auto* squad = smart_cast<CSE_ALifeOnlineOfflineGroup*>(group_se);
        if (!squad) return;
        if (squad->npc_count() <= 1)
        {
            if (s_host_fac_known.erase(static_cast<u32>(group)) > 0)
                if (XrrNetManager* mgr = XrrNetManager::get())
                    mgr->send_map_spot_faction_remove(static_cast<u32>(group));
        }
        return;
    }

    // Peer: clean role_tracked for the NPC's host srv_id, plus drop any
    // faction entry whose commander we just killed locally.
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr) return;
    const u32 host_srv = mgr->mirrors().host_id(local_id);
    if (host_srv == 0) return;

    auto rt = s_role_tracked.find(host_srv);
    if (rt != s_role_tracked.end())
    {
        RemoteApplyScope scope;
        for (const auto& spot : rt->second)
        {
            const shared_str spot_ss(spot.c_str());
            if (Level().MapManager().HasMapLocation(spot_ss, local_id))
                Level().MapManager().RemoveMapLocation(spot_ss, local_id);
        }
        s_role_tracked.erase(rt);
    }

    auto cs = s_comm_to_squad.find(host_srv);
    if (cs != s_comm_to_squad.end())
    {
        const u32 squad_srv = cs->second;
        faction_remove_local(squad_srv);
    }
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

// ── Faction receive + render (peer-side) ─────────────────────────────────────

namespace
{
    void faction_remove_local(u32 squad_srv)
    {
        auto it = s_faction_tracked.find(squad_srv);
        if (it == s_faction_tracked.end()) return;

        FactionEntry& info = it->second;
        if (!info.spot.empty() && info.last_loc_id != u16(-1))
        {
            const shared_str spot_ss(info.spot.c_str());
            if (Level().MapManager().HasMapLocation(spot_ss, info.last_loc_id))
            {
                RemoteApplyScope scope;
                Level().MapManager().RemoveMapLocation(spot_ss, info.last_loc_id);
            }
        }
        if (info.comm_srv != 0)
            s_comm_to_squad.erase(info.comm_srv);
        s_faction_tracked.erase(it);
    }

    // Resolve actor's PDA tier. Returns true if the actor has a PDA equipped;
    // out_can_friends / out_can_neutrals indicate which warfare-spot subsets
    // the tier shows (tier 2 = friends only, tier 3 = friends + neutrals).
    bool actor_pda_tier(bool& out_can_friends, bool& out_can_neutrals)
    {
        out_can_friends  = false;
        out_can_neutrals = false;
        CActor* actor = Actor();
        if (!actor) return false;
        CInventoryItem* pda = actor->inventory().ItemFromSlot(PDA_SLOT);
        if (!pda) return false;
        pcstr sec = pda->object().cNameSect().c_str();
        if (!sec) return false;
        if (std::strcmp(sec, "device_pda_2") == 0) { out_can_friends = true; }
        else if (std::strcmp(sec, "device_pda_3") == 0) { out_can_friends = true; out_can_neutrals = true; }
        return true;
    }

    // Mirrors game_relations.is_factions_friends/enemies. Thresholds match
    // the Lua FRIENDS=1000, ENEMIES=-1000 constants in
    // gamedata/scripts/game_relations.script.
    constexpr int FACTION_FRIENDS_THRESHOLD = 1000;
    constexpr int FACTION_ENEMIES_THRESHOLD = -1000;

    // Lua's get_actor_true_community() strips the "actor_" prefix from
    // db.actor:character_community() to get the faction string used by
    // squad/relation lookups. Match that here so faction-add filters and
    // render friend/enemy checks compare apples to apples.
    pcstr strip_actor_prefix(pcstr comm)
    {
        if (!comm) return "stalker";
        constexpr const char* PREFIX = "actor_";
        constexpr size_t PLEN = 6;
        if (std::strncmp(comm, PREFIX, PLEN) == 0 && comm[PLEN] != '\0') return comm + PLEN;
        return comm;
    }

    bool factions_friend_of(pcstr a, pcstr b)
    {
        if (!a || !b || std::strcmp(a, "none") == 0 || std::strcmp(b, "none") == 0) return false;
        if (std::strcmp(a, b) == 0) return true;  // same faction always friend
        CHARACTER_COMMUNITY ca; ca.set(a);
        CHARACTER_COMMUNITY cb; cb.set(b);
        return RELATION_REGISTRY().GetCommunityRelation(ca.index(), cb.index()) >= FACTION_FRIENDS_THRESHOLD;
    }

    bool factions_enemy_of(pcstr a, pcstr b)
    {
        if (!a || !b || std::strcmp(a, "none") == 0 || std::strcmp(b, "none") == 0) return false;
        CHARACTER_COMMUNITY ca; ca.set(a);
        CHARACTER_COMMUNITY cb; cb.set(b);
        return RELATION_REGISTRY().GetCommunityRelation(ca.index(), cb.index()) <= FACTION_ENEMIES_THRESHOLD;
    }

    // True if any role marker (ui_pda2_*_location) is currently placed on
    // `id` — used by the render to suppress the faction warfare spot when
    // a role marker already occupies the same squad commander.
    bool any_role_marker_on(u16 id)
    {
        for (const char* spot : IMPORTANT_SPOTS)
        {
            const shared_str spot_ss(spot);
            if (Level().MapManager().HasMapLocation(spot_ss, id)) return true;
        }
        return false;
    }

    void render_faction_spots()
    {
        if (s_as_host) return;
        CActor* actor = Actor();
        if (!actor) return;

        bool can_friends = false, can_neutrals = false;
        const bool has_pda = actor_pda_tier(can_friends, can_neutrals);
        if (!has_pda) return;

        const shared_str my_level   = Level().name();
        const shared_str my_comm_ss = actor->CharacterInfo().Community().id();
        pcstr my_comm = strip_actor_prefix(my_comm_ss.size() ? *my_comm_ss : "stalker");

        XrrNetManager* mgr = XrrNetManager::get();
        if (!mgr || !ai().get_alife()) return;

        for (auto& kv : s_faction_tracked)
        {
            const u32 squad_srv = kv.first;
            FactionEntry& info  = kv.second;

            std::string target_spot;
            const u32 anchor_srv = info.comm_srv != 0 ? info.comm_srv : squad_srv;
            const u16 loc_id     = mgr->mirrors().client_id(anchor_srv);

            if (loc_id != u16(-1))
            {
                if (CSE_Abstract* se_abs = ai().alife().objects().object(loc_id, true))
                if (auto* se = smart_cast<CSE_ALifeDynamicObject*>(se_abs))
                {
                    const auto level_id = ai().game_graph().vertex(se->m_tGraphID)->level_id();
                    const shared_str se_level = ai().game_graph().header().level(level_id).name();
                    if (se_level == my_level && !any_role_marker_on(loc_id))
                    {
                        const bool is_friend = factions_friend_of(my_comm, info.fac.c_str());
                        const bool is_enemy  = factions_enemy_of(my_comm, info.fac.c_str());
                        if ((is_friend && can_friends) || (!is_friend && !is_enemy && can_neutrals))
                            target_spot = spot_for_faction(info.fac.c_str());
                    }
                }
            }

            if (target_spot != info.spot)
            {
                // Remove old spot from wherever it last lived.
                const u16 remove_id = (loc_id != u16(-1)) ? loc_id : info.last_loc_id;
                if (remove_id != u16(-1) && !info.spot.empty())
                {
                    const shared_str old_ss(info.spot.c_str());
                    if (Level().MapManager().HasMapLocation(old_ss, remove_id))
                    {
                        RemoteApplyScope scope;
                        Level().MapManager().RemoveMapLocation(old_ss, remove_id);
                    }
                }
                // Add the new spot if any.
                if (!target_spot.empty() && loc_id != u16(-1))
                {
                    RemoteApplyScope scope;
                    const shared_str new_ss(target_spot.c_str());
                    CMapLocation* ml = Level().MapManager().AddMapLocation(new_ss, loc_id);
                    if (ml)
                    {
                        // Hint = raw faction name. The Lua prototype passed
                        // game.translate_string(fac) here for a localized form;
                        // CStringTable is available but its include path adds
                        // build risk for marginal UX gain — defer to a polish
                        // pass if user-visible localization is desired.
                        ml->SetHint(info.fac.c_str());
                    }
                    info.last_loc_id = loc_id;
                }
                info.spot = target_spot;
            }
        }
    }

    void apply_faction_add_local(u32 squad_srv, u32 comm_srv, u8 fac_id)
    {
        if (s_faction_tracked.count(squad_srv)) return;  // already tracked
        FactionEntry e;
        e.fac         = faction_id_to_name(fac_id);
        e.comm_srv    = comm_srv;
        e.spot        = "";
        e.last_loc_id = u16(-1);
        s_faction_tracked.emplace(squad_srv, std::move(e));
        if (comm_srv != 0) s_comm_to_squad[comm_srv] = squad_srv;
        // Trigger a render on next tick (don't bypass the throttle — the
        // render is cheap and a 500 ms wait is invisible to the user).
        s_last_render_ms = 0;
    }
}

void recv_delta_faction_add(u32 squad_srv, u32 comm_srv, u8 fac_id)
{
    if (s_as_host) return;
    apply_faction_add_local(squad_srv, comm_srv, fac_id);
}

void recv_delta_faction_remove(u32 squad_srv)
{
    if (s_as_host) return;
    faction_remove_local(squad_srv);
}

void recv_join_faction_begin()
{
    if (s_as_host) return;
    // Drop any leftover entries from a previous session/level — host's bulk
    // is the new authoritative snapshot.
    RemoteApplyScope scope;
    for (auto& kv : s_faction_tracked)
    {
        FactionEntry& info = kv.second;
        if (!info.spot.empty() && info.last_loc_id != u16(-1))
        {
            const shared_str spot_ss(info.spot.c_str());
            if (Level().MapManager().HasMapLocation(spot_ss, info.last_loc_id))
                Level().MapManager().RemoveMapLocation(spot_ss, info.last_loc_id);
        }
    }
    s_faction_tracked.clear();
    s_comm_to_squad.clear();
}

void recv_join_faction_spot(u32 squad_srv, u32 comm_srv, u8 fac_id)
{
    if (s_as_host) return;
    apply_faction_add_local(squad_srv, comm_srv, fac_id);
}

// ── Faction join-bulk writer (host-side) ─────────────────────────────────────
//
// Mirrors the Lua collect_faction_spots: walks online squads on the host's
// level, filters non-monster + not-enemy-of-actor + has members. Wire format
// matches the existing JOIN_FACTION_SPOTS reader at xrr_rpc_join.cpp.
void emit_faction_join_bulk(HSteamNetConnection conn, u64 netid)
{
    if (!s_as_host) return;
    if (!ai().get_alife()) return;

    CActor* actor = Actor();
    if (!actor) return;

    // Resolve host's current level via actor's game vertex.
    const auto host_lvl_id = ai().game_graph().vertex(actor->ai_location().game_vertex_id())->level_id();
    const shared_str actor_comm_ss = actor->CharacterInfo().Community().id();
    pcstr actor_comm = strip_actor_prefix(actor_comm_ss.size() ? *actor_comm_ss : "stalker");

    XrrWriter w;
    const size_t count_offset = w.buf.size();
    w.w_u16(0);
    u16 count = 0;

    const auto& objects = ai().alife().objects().objects();
    for (const auto& kv : objects)
    {
        CSE_ALifeDynamicObject* se = kv.second;
        if (!se) continue;
        auto* squad = smart_cast<CSE_ALifeOnlineOfflineGroup*>(se);
        if (!squad) continue;
        if (squad->npc_count() == 0) continue;

        // Determine faction by walking the squad's members — pick the first
        // member's community. (Lua uses the squad's player_id which is set
        // by simulation_objects after creation; member community is the
        // C++-visible equivalent.)
        pcstr fac_name = nullptr;
        for (const auto& mkv : squad->squad_members())
        {
            if (auto* member = smart_cast<CSE_ALifeTraderAbstract*>(mkv.second->base()))
            {
                pcstr c = member->CommunityName();
                if (c && *c) { fac_name = c; break; }
            }
        }
        if (!fac_name) continue;

        // Skip monsters / zombied — the warfare spot family doesn't include them.
        if (std::strcmp(fac_name, "monster") == 0 || std::strcmp(fac_name, "zombied") == 0) continue;

        // Skip squads on a different level than the host.
        const auto squad_lvl_id = ai().game_graph().vertex(squad->m_tGraphID)->level_id();
        if (squad_lvl_id != host_lvl_id) continue;

        // Skip enemies of the host actor.
        if (factions_enemy_of(actor_comm, fac_name)) continue;

        const u32 comm_srv = static_cast<u32>(squad->commander_id());
        const u8  fac_id   = faction_name_to_id(fac_name);
        w.w_u32(static_cast<u32>(squad->ID));
        w.w_u32(comm_srv);
        w.w_u8(fac_id);
        ++count;
        s_host_fac_known.insert(static_cast<u32>(squad->ID));
    }

    if (count == 0)
    {
        Msg("[xrRazom][PDA] SyncJoinFactionSpots: 0 squads → peer %llu", netid);
        return;
    }

    pstor_patch_u16(w.buf, count_offset, count);

    XrrRpcDispatcher::send_reliable(conn, XrrMsgType::JOIN_FACTION_SPOTS, w.buf);
    Msg("[xrRazom][PDA] SyncJoinFactionSpots: %u squads → peer %llu", count, netid);
}

// ── Stash receive + apply (peer-side) ────────────────────────────────────────

namespace
{
    // Calls xrr_net_client.xrr_resolve_anchor_for_pda(host_id, section, x, y, z, lvid, gvid)
    // Returns anchor_id (u16) or u16(-1) if unresolved.
    u16 lua_resolve_stash_anchor(u32 host_id, pcstr section, float x, float y, float z, u32 lvid, u16 gvid)
    {
        lua_State* L = ai().script_engine().lua();
        if (!L) return u16(-1);

        lua_getglobal(L, "xrr_resolve_anchor_for_pda");
        if (!lua_isfunction(L, -1)) { lua_pop(L, 1); return u16(-1); }

        lua_pushnumber(L, static_cast<lua_Number>(host_id));
        lua_pushstring(L, section ? section : "");
        lua_pushnumber(L, x);
        lua_pushnumber(L, y);
        lua_pushnumber(L, z);
        lua_pushnumber(L, static_cast<lua_Number>(lvid));
        lua_pushnumber(L, static_cast<lua_Number>(gvid));

        if (lua_pcall(L, 7, 1, 0) != 0)
        {
            Msg("[xrRazom][PDA] lua_resolve_stash_anchor pcall error: %s", lua_tostring(L, -1));
            lua_pop(L, 1);
            return u16(-1);
        }

        if (lua_isnil(L, -1)) { lua_pop(L, 1); return u16(-1); }
        const u16 result = static_cast<u16>(lua_tointeger(L, -1));
        lua_pop(L, 1);
        return result;
    }

    void apply_stash_add(u32 host_id, pcstr spot, pcstr section,
                         float x, float y, float z, u32 lvid, u16 gvid, pcstr hint)
    {
        if (!spot || !*spot) return;

        auto& slots = s_stash_tracked[host_id];
        auto existing = slots.find(spot);
        if (existing != slots.end())
        {
            if (ai().get_alife() && ai().alife().objects().object(existing->second, true))
                return;  // already anchored and alive
        }

        const u16 anchor_id = lua_resolve_stash_anchor(host_id, section, x, y, z, lvid, gvid);
        if (anchor_id == u16(-1))
        {
            Msg("[xrRazom][PDA] apply_stash_add: unresolved host=%u section=%s", host_id, section ? section : "");
            return;
        }

        const shared_str spot_ss(spot);
        if (!Level().MapManager().HasMapLocation(spot_ss, anchor_id))
        {
            pcstr label = (hint && *hint) ? hint : "";
            if (!label[0])
            {
                if (ai().get_alife())
                    if (CSE_Abstract* se = ai().alife().objects().object(anchor_id, true))
                        label = se->s_name.c_str();
            }
            RemoteApplyScope scope;
            CMapLocation* ml = Level().MapManager().AddMapLocation(spot_ss, anchor_id);
            if (ml)
            {
                ml->SetSerializable(true);
                ml->SetHint(label);
            }
            Msg("[xrRazom][PDA] apply_stash_add: placed host=%u anchor=%u spot=%s label=%s",
                host_id, anchor_id, spot, label);
        }
        slots[spot] = anchor_id;
    }

    void apply_stash_remove(u32 host_id, pcstr spot, pcstr item_section)
    {
        if (!spot || !*spot) return;

        auto it = s_stash_tracked.find(host_id);
        if (it != s_stash_tracked.end())
        {
            auto sit = it->second.find(spot);
            if (sit != it->second.end())
            {
                const u16 anchor_id = sit->second;
                const shared_str spot_ss(spot);
                if (Level().MapManager().HasMapLocation(spot_ss, anchor_id))
                {
                    RemoteApplyScope scope;
                    Level().MapManager().RemoveMapLocation(spot_ss, anchor_id);
                }
                xrr_force_destroy_object(anchor_id);
                Msg("[xrRazom][PDA] apply_stash_remove: removed+released host=%u anchor=%u spot=%s",
                    host_id, anchor_id, spot);
                it->second.erase(sit);
                if (it->second.empty()) s_stash_tracked.erase(it);
            }
        }

        // Return the backpack item to the peer that emptied the stash.
        // Runs even when s_stash_tracked was already cleaned by on_lua_spot_removed
        // (peer emptied the stash locally before the host broadcast arrived).
        if (item_section && *item_section && s_pending_stash_removal.erase(host_id) > 0)
        {
            luabind::functor<void> fn;
            if (ai().script_engine().functor("xrr_give_actor_item", fn))
            {
                fn(item_section);
                Msg("[xrRazom][PDA] stash backpack returned: section=%s", item_section);
            }
        }
    }

    // Host: one-time brute-scan of alife to discover save-loaded _ser stashes
    // that bypassed the Lua-seam hook (engine restores them on save-load
    // without going through Lua). Called before the first join-bulk.
    void host_stash_discovery_sweep()
    {
        if (s_host_stash_scanned) return;
        s_host_stash_scanned = true;
        if (!ai().get_alife()) return;

        u32 found = 0;
        const auto& objects = ai().alife().objects().objects();
        for (const auto& kv : objects)
        {
            CSE_ALifeDynamicObject* se = kv.second;
            if (!se) continue;
            const u16 id = se->ID;
            for (const char* spot : TREASURE_SPOTS)
            {
                const shared_str spot_ss(spot);
                if (Level().MapManager().HasMapLocation(spot_ss, id))
                {
                    auto& slots = s_host_stash_known[static_cast<u32>(id)];
                    if (!slots.count(spot))
                    {
                        StashMeta meta;
                        meta.section = se->s_name.c_str();
                        meta.x = se->o_Position.x; meta.y = se->o_Position.y; meta.z = se->o_Position.z;
                        meta.lvid = se->m_tNodeID;
                        meta.gvid = se->m_tGraphID;
                        slots.emplace(spot, std::move(meta));
                        ++found;
                    }
                }
            }
        }
        if (found > 0)
            Msg("[xrRazom][PDA] stash discovery sweep: backfilled %u entries", found);
    }
}

void recv_delta_stash_add(u32 host_id, pcstr spot, pcstr section,
                          float x, float y, float z, u32 lvid, u16 gvid, pcstr hint)
{
    if (s_as_host) return;
    apply_stash_add(host_id, spot, section, x, y, z, lvid, gvid, hint);
}

void recv_delta_stash_remove(u32 host_id, pcstr spot, pcstr item_section)
{
    if (s_as_host)
    {
        // Peer emptied a stash — host must remove entity + spot + tracking
        // and broadcast STASH_REMOVE to all peers.
        const u16 uid = static_cast<u16>(host_id);
        const shared_str spot_ss(spot);

        // Look up the backpack item section before releasing the entity.
        xr_string bp_section;
        {
            luabind::functor<pcstr> fn;
            if (ai().script_engine().functor("xrr_on_stash_cleaned", fn))
            {
                pcstr s = fn(host_id);
                if (s && *s) bp_section = s;
            }
        }

        if (Level().MapManager().HasMapLocation(spot_ss, uid))
        {
            RemoteApplyScope scope;
            Level().MapManager().RemoveMapLocation(spot_ss, uid);
        }
        xrr_force_destroy_object(uid);

        auto it = s_host_stash_known.find(host_id);
        if (it != s_host_stash_known.end())
        {
            it->second.erase(spot);
            if (it->second.empty()) s_host_stash_known.erase(it);
        }

        if (XrrNetManager* mgr = XrrNetManager::get())
            mgr->send_map_spot_stash_remove(host_id, spot,
                bp_section.empty() ? nullptr : bp_section.c_str());

        Msg("[xrRazom][PDA] host: peer removed stash host_id=%u spot=%s item=%s",
            host_id, spot, bp_section.c_str());
        return;
    }
    apply_stash_remove(host_id, spot, item_section);
}

void recv_join_stash_spot(u32 host_id, pcstr spot, pcstr section,
                          float x, float y, float z, u32 lvid, u16 gvid, pcstr hint)
{
    if (s_as_host) return;
    apply_stash_add(host_id, spot, section, x, y, z, lvid, gvid, hint);
}

void invalidate_stale_stash_anchors()
{
    if (s_as_host) return;
    for (auto it = s_stash_tracked.begin(); it != s_stash_tracked.end(); )
    {
        for (auto sit = it->second.begin(); sit != it->second.end(); )
        {
            if (!ai().get_alife() || !ai().alife().objects().object(sit->second, true))
                sit = it->second.erase(sit);
            else
                ++sit;
        }
        if (it->second.empty())
            it = s_stash_tracked.erase(it);
        else
            ++it;
    }
}

u32 stash_host_id(u16 local_id)
{
    for (const auto& kv : s_stash_tracked)
        for (const auto& sv : kv.second)
            if (sv.second == local_id) return kv.first;
    return 0;
}

u16 stash_local_id(u32 host_id)
{
    auto it = s_stash_tracked.find(host_id);
    if (it == s_stash_tracked.end() || it->second.empty()) return u16(-1);
    return it->second.begin()->second;
}

// ── Stash join-bulk writer (host-side) ───────────────────────────────────────

void emit_stash_join_bulk(HSteamNetConnection conn, u64 netid)
{
    if (!s_as_host) return;
    host_stash_discovery_sweep();

    XrrWriter w;
    const size_t count_offset = w.buf.size();
    w.w_u16(0);
    u16 count = 0;

    for (const auto& kv : s_host_stash_known)
    {
        const u32 host_id = kv.first;
        for (const auto& sv : kv.second)
        {
            const StashMeta& meta = sv.second;
            w.w_u32(host_id);
            w.w_str(sv.first.c_str());
            w.w_str(meta.section.c_str());
            w.w_f32(meta.x);
            w.w_f32(meta.y);
            w.w_f32(meta.z);
            w.w_u32(meta.lvid);
            w.w_u16(meta.gvid);
            w.w_str(meta.hint.c_str());
            ++count;
        }
    }

    if (count == 0)
    {
        Msg("[xrRazom][PDA] SyncJoinStashSpots: 0 stashes -> peer %llu", netid);
        return;
    }

    pstor_patch_u16(w.buf, count_offset, count);
    XrrRpcDispatcher::send_reliable(conn, XrrMsgType::JOIN_STASH_SPOTS, w.buf);
    Msg("[xrRazom][PDA] SyncJoinStashSpots: %u stashes -> peer %llu", count, netid);
}

}  // namespace XrrPdaSync

