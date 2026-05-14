#include "stdafx.h"
#include "xrr_pda_sync.h"
#include "xrr_pda_detail.h"
#include "../net/xrr_net_manager.h"
#include "../net/xrr_net_rpc.h"
#include "../core/xrr_buf.h"
#include "xrr_pstor_serialize.h"
#include "Level.h"
#include "map_manager.h"
#include "map_location.h"
#include "ai_space.h"
#include "ai_object_location.h"
#include "alife_simulator.h"
#include "alife_object_registry.h"
#include "alife_graph_registry.h"
#include "xrServer_Objects_ALife_Monsters.h"
#include "Actor.h"
#include "Inventory.h"
#include "inventory_item.h"
#include "character_info.h"
#include "specific_character.h"
#include "relation_registry.h"
#include <cstring>
#include <unordered_map>
#include <unordered_set>
#include <string>

namespace XrrPdaSync
{
namespace
{
    constexpr const char* FACTION_NAMES[] = {
        "stalker",  "bandit",   "csky",     "army",
        "freedom",  "dolg",     "ecolog",   "killer",
        "monolith", "greh",     "renegade", "isg",
        "zombied",  "monster",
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
        return 1;
    }

    struct WarfareSpotEntry { const char* spot; const char* fac; };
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

    std::unordered_set<u32> s_host_known;

    struct FactionEntry
    {
        std::string fac;
        u32         comm_srv;
        std::string spot;
        u16         last_loc_id;
    };
    std::unordered_map<u32, FactionEntry> s_tracked;
    std::unordered_map<u32, u32> s_comm_to_squad;

    constexpr u32 RENDER_INTERVAL_MS = 500;
    u32 s_last_render_ms = 0;

    // ── Relation helpers ────────────────────────────────────────────────────

    constexpr int FACTION_FRIENDS_THRESHOLD =  1000;
    constexpr int FACTION_ENEMIES_THRESHOLD = -1000;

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
        if (std::strcmp(a, b) == 0) return true;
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

    bool any_role_marker_on(u16 id)
    {
        constexpr const char* ROLE_SPOTS[] = {
            "ui_pda2_trader_location",   "ui_pda2_mechanic_location",
            "ui_pda2_medic_location",    "ui_pda2_barman_location",
            "ui_pda2_quest_npc_location","ui_pda2_special_location",
            "ui_pda2_scout_location",
        };
        for (const char* spot : ROLE_SPOTS)
        {
            const shared_str spot_ss(spot);
            if (Level().MapManager().HasMapLocation(spot_ss, id)) return true;
        }
        return false;
    }

    // ── Core faction logic ──────────────────────────────────────────────────

    void faction_remove_local(u32 squad_srv)
    {
        auto it = s_tracked.find(squad_srv);
        if (it == s_tracked.end()) return;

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
        s_tracked.erase(it);
    }

    void apply_add_local(u32 squad_srv, u32 comm_srv, u8 fac_id)
    {
        if (s_tracked.count(squad_srv)) return;
        FactionEntry e;
        e.fac         = faction_id_to_name(fac_id);
        e.comm_srv    = comm_srv;
        e.spot        = "";
        e.last_loc_id = u16(-1);
        s_tracked.emplace(squad_srv, std::move(e));
        if (comm_srv != 0) s_comm_to_squad[comm_srv] = squad_srv;
        s_last_render_ms = 0;
    }

    void render_spots()
    {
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

        for (auto& kv : s_tracked)
        {
            FactionEntry& info = kv.second;

            std::string target_spot;
            const u32 anchor_srv = info.comm_srv != 0 ? info.comm_srv : kv.first;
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
                if (!target_spot.empty() && loc_id != u16(-1))
                {
                    RemoteApplyScope scope;
                    const shared_str new_ss(target_spot.c_str());
                    CMapLocation* ml = Level().MapManager().AddMapLocation(new_ss, loc_id);
                    if (ml)
                        ml->SetHint(info.fac.c_str());
                    info.last_loc_id = loc_id;
                }
                info.spot = target_spot;
            }
        }
    }
}

// ── Public API (declared in xrr_pda_sync.h) ─────────────────────────────────

bool is_faction_spot(pcstr spot_type)
{
    return faction_for_spot(spot_type) != nullptr;
}

void recv_delta_faction_add(u32 squad_srv, u32 comm_srv, u8 fac_id)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || mgr->is_host()) return;
    apply_add_local(squad_srv, comm_srv, fac_id);
}

void recv_delta_faction_remove(u32 squad_srv)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || mgr->is_host()) return;
    faction_remove_local(squad_srv);
}

void recv_join_faction_begin()
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || mgr->is_host()) return;
    RemoteApplyScope scope;
    for (auto& kv : s_tracked)
    {
        FactionEntry& info = kv.second;
        if (!info.spot.empty() && info.last_loc_id != u16(-1))
        {
            const shared_str spot_ss(info.spot.c_str());
            if (Level().MapManager().HasMapLocation(spot_ss, info.last_loc_id))
                Level().MapManager().RemoveMapLocation(spot_ss, info.last_loc_id);
        }
    }
    s_tracked.clear();
    s_comm_to_squad.clear();
}

void recv_join_faction_spot(u32 squad_srv, u32 comm_srv, u8 fac_id)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || mgr->is_host()) return;
    apply_add_local(squad_srv, comm_srv, fac_id);
}

void emit_faction_join_bulk(HSteamNetConnection conn, u64 netid)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host()) return;
    if (!ai().get_alife()) return;

    CActor* actor = Actor();
    if (!actor) return;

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
        if (std::strcmp(fac_name, "monster") == 0 || std::strcmp(fac_name, "zombied") == 0) continue;

        const auto squad_lvl_id = ai().game_graph().vertex(squad->m_tGraphID)->level_id();
        if (squad_lvl_id != host_lvl_id) continue;
        if (factions_enemy_of(actor_comm, fac_name)) continue;

        const u32 comm_srv = static_cast<u32>(squad->commander_id());
        const u8  fac_id   = faction_name_to_id(fac_name);
        w.w_u32(static_cast<u32>(squad->ID));
        w.w_u32(comm_srv);
        w.w_u8(fac_id);
        ++count;
        s_host_known.insert(static_cast<u32>(squad->ID));
    }

    if (count == 0)
    {
        Msg("[xrRazom][PDA] SyncJoinFactionSpots: 0 squads -> peer %llu", netid);
        return;
    }

    pstor_patch_u16(w.buf, count_offset, count);
    XrrRpcDispatcher::send_reliable(conn, XrrMsgType::JOIN_FACTION_SPOTS, w.buf);
    Msg("[xrRazom][PDA] SyncJoinFactionSpots: %u squads -> peer %llu", count, netid);
}

// ── Detail hooks (called by coordinator) ────────────────────────────────────

namespace detail
{
    void faction_clear()
    {
        s_host_known.clear();
        s_tracked.clear();
        s_comm_to_squad.clear();
        s_last_render_ms = 0;
    }

    void faction_host_added(u16 id, pcstr spot_type)
    {
        pcstr fac = faction_for_spot(spot_type);
        if (!fac) return;
        if (!s_host_known.insert(static_cast<u32>(id)).second) return;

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

    void faction_host_removed(u16 id, pcstr spot_type)
    {
        if (!faction_for_spot(spot_type)) return;
        if (s_host_known.erase(static_cast<u32>(id)) > 0)
            if (XrrNetManager* mgr = XrrNetManager::get())
                mgr->send_map_spot_faction_remove(static_cast<u32>(id));
    }

    void faction_tick(u32 now)
    {
        if (s_tracked.empty()) return;
        if (now - s_last_render_ms < RENDER_INTERVAL_MS) return;
        s_last_render_ms = now;
        render_spots();
    }

    void faction_host_entity_died(u16 local_id)
    {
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
            if (s_host_known.erase(static_cast<u32>(group)) > 0)
                if (XrrNetManager* mgr = XrrNetManager::get())
                    mgr->send_map_spot_faction_remove(static_cast<u32>(group));
        }
    }

    void faction_peer_entity_died(u16 local_id)
    {
        XrrNetManager* mgr = XrrNetManager::get();
        if (!mgr) return;
        const u32 host_srv = mgr->mirrors().host_id(local_id);
        if (host_srv == 0) return;

        auto cs = s_comm_to_squad.find(host_srv);
        if (cs != s_comm_to_squad.end())
            faction_remove_local(cs->second);
    }
}

}  // namespace XrrPdaSync
