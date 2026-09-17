#include "stdafx.h"
#include "pch_script.h"          // Lua API (warfare bridge reads _G.WARFARE set)
#include "xrr_squad_sync.h"
#include "xrr_pda_sync.h"        // RemoteApplyScope, role_spot_on_srv
#include "xrr_join_chunk.h"      // JoinBulkChunker
#include "xrr_entity_release.h"  // xrr_release_entity
#include "../net/xrr_net_manager.h"
#include "../net/xrr_net_rpc.h"
#include "../core/xrr_buf.h"
#include "../core/xrr_lua_call.h"  // xrr_lua_collect_table
#include "script_engine.h"       // ai().script_engine().lua()
#include "Level.h"
#include "map_manager.h"
#include "map_location.h"
#include "ai_space.h"
#include "ai_object_location.h"
#include "game_graph.h"
#include "alife_simulator.h"
#include "alife_object_registry.h"
#include "xrServer_Objects_ALife.h"
#include "xrServer_Objects_ALife_Monsters.h"
#include "Actor.h"
#include "Inventory.h"
#include "inventory_item.h"
#include "character_info.h"
#include "specific_character.h"
#include "relation_registry.h"
#include "string_table.h"
#include <cstring>
#include <unordered_map>
#include <unordered_set>
#include <string>

// Squad registry sync — see xrr_squad_sync.h and
// docs/plans/xrr_squad_registry_sync.md.
//
// Wire (SQUAD_REGISTRY, reliable): u8 sub, then u16 count × entries —
//   sub=1 UPSERT: SquadEntry::write_upsert
//   sub=2 MOVE:   SquadEntry::write_move
//   sub=3 REMOVE: u32 squad
// JOIN_SQUAD_REGISTRY (chunked, first join only): u16 count × UPSERT entries.
// The field lists live on SquadEntry below and nowhere else: this block used to
// spell UPSERT out and had been missing its trailing flags byte since the byte
// was added.

namespace XrrSquadSync
{
namespace
{
    constexpr u8 SUB_UPSERT = 1;
    constexpr u8 SUB_MOVE   = 2;
    constexpr u8 SUB_REMOVE = 3;

    constexpr u32   SCAN_INTERVAL_MS   = 2000;  // a-life movement granularity
    constexpr u32   RENDER_INTERVAL_MS = 500;   // matches the old faction render tick
    constexpr float MOVE_THRESHOLD_SQ  = 100.f; // 10 m — below map-icon resolution

    constexpr pcstr BEACON_SECTION = "xrr_squad_beacon";

    // ── Faction tables (same ids as the retired faction-spot wire format) ────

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
        if (!name) return 0;
        for (u8 i = 0; i < sizeof(FACTION_NAMES) / sizeof(FACTION_NAMES[0]); ++i)
            if (std::strcmp(name, FACTION_NAMES[i]) == 0) return static_cast<u8>(i + 1);
        return 0;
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

    pcstr spot_for_faction(pcstr fac)
    {
        if (!fac) return "warfare_stalker_spot";
        for (const auto& e : WARFARE_SPOTS)
            if (std::strcmp(e.fac, fac) == 0) return e.spot;
        return "warfare_stalker_spot";
    }

    // ── Shared helpers ───────────────────────────────────────────────────────

    bool valid_gvid(u16 gvid)
    {
        return ai().get_game_graph() && gvid < ai().game_graph().header().vertex_count();
    }

    u32 level_id_of(u16 gvid)
    {
        return ai().game_graph().vertex(gvid)->level_id();
    }

    pcstr strip_actor_prefix(pcstr comm)
    {
        if (!comm) return "stalker";
        constexpr const char* PREFIX = "actor_";
        constexpr size_t PLEN = 6;
        if (std::strncmp(comm, PREFIX, PLEN) == 0 && comm[PLEN] != '\0') return comm + PLEN;
        return comm;
    }

    constexpr int FACTION_ENEMIES_THRESHOLD = -1000;
    constexpr int FACTION_FRIENDS_THRESHOLD =  1000;

    bool factions_enemy_of(pcstr a, pcstr b)
    {
        if (!a || !b || std::strcmp(a, "none") == 0 || std::strcmp(b, "none") == 0) return false;
        if (std::strcmp(a, b) == 0) return false;
        CHARACTER_COMMUNITY ca; ca.set(a);
        CHARACTER_COMMUNITY cb; cb.set(b);
        return RELATION_REGISTRY().GetCommunityRelation(ca.index(), cb.index()) <= FACTION_ENEMIES_THRESHOLD;
    }

    // Mirrors vanilla game_relations.is_factions_friends (>= FRIENDS) plus the
    // warfare `actor_faction == faction` shortcut (same faction = friend).
    bool factions_friend_of(pcstr a, pcstr b)
    {
        if (!a || !b || std::strcmp(a, "none") == 0 || std::strcmp(b, "none") == 0) return false;
        if (std::strcmp(a, b) == 0) return true;
        CHARACTER_COMMUNITY ca; ca.set(a);
        CHARACTER_COMMUNITY cb; cb.set(b);
        return RELATION_REGISTRY().GetCommunityRelation(ca.index(), cb.index()) >= FACTION_FRIENDS_THRESHOLD;
    }

    // PDA tier: 0 = none/basic (no squad spots), 2 = own faction, 3 = non-enemy.
    // Matches vanilla sim_squad_scripted:show() item_in_slot(8) checks.
    u8 actor_pda_tier()
    {
        CActor* actor = Actor();
        if (!actor) return 0;
        CInventoryItem* pda = actor->inventory().ItemFromSlot(PDA_SLOT);
        if (!pda) return 0;
        pcstr sec = pda->object().cNameSect().c_str();
        if (!sec) return 0;
        if (std::strcmp(sec, "device_pda_2") == 0) return 2;
        if (std::strcmp(sec, "device_pda_3") == 0) return 3;
        return 0;
    }

    // ═════════════════════════════ HOST ══════════════════════════════════════

    struct HostSquad
    {
        u32     comm_srv;
        u8      fac_id;
        u16     gvid;
        Fvector pos;
        bool    warfare;      // registered_with_warfare → peer uses campaign-map render
        u32     upsert_tick;  // scan tick of last appearance / comm / fac / warfare change
        u32     move_tick;    // scan tick of last gvid / pos change
    };

    std::unordered_map<u32, HostSquad> s_host;      // squad_srv → last-sent state
    struct Tombstone { u32 squad; u32 tick; };
    xr_vector<Tombstone>               s_removed;   // REMOVEs kept for catch-up
    std::unordered_map<u64, u32>       s_peer_tick; // netid → registry tick delivered
    u32                                s_tick = 0;  // increments per scan
    u32                                s_last_scan_ms = 0;

    struct CurSquad { u32 squad; u32 comm; u8 fac; u16 gvid; Fvector pos; bool warfare; };

    // Host: pull the set of squad server-ids registered with the warfare system
    // (Lua-only sim_squad_warfare state) via the xrr_patch_warfare bridge. Empty
    // when warfare is off. One bulk data query per scan — not a per-squad Lua
    // round-trip, and not a DLL→Lua→DLL loop (pure read).
    void read_warfare_squad_set(std::unordered_set<u32>& out)
    {
        out.clear();
        lua_State* L = ai().script_engine().lua();
        if (!L) return;
        if (!xrr_lua_collect_table(L, "xrr_collect_warfare_squads", "SQD warfare-set"))
            return;
        int idx = 1;
        lua_rawgeti(L, -1, idx++);
        const int n = static_cast<int>(lua_tointeger(L, -1));
        lua_pop(L, 1);
        for (int i = 0; i < n; ++i)
        {
            lua_rawgeti(L, -1, idx++);
            out.insert(static_cast<u32>(lua_tointeger(L, -1)));
            lua_pop(L, 1);
        }
        lua_pop(L, 1);   // the collector's table
    }

    // Warfare-set snapshot for the current scan pass (read once per pass —
    // one Lua bulk query, exactly as the old synchronous scan did).
    std::unordered_set<u32> s_warfare_ids;

    // One registry entry → eligible squad? The per-entry body of the scan;
    // s_warfare_ids must be current. Monster / zombied squads are skipped —
    // vanilla never renders them outside the debug HUD (same filter as the
    // retired join bulk).
    bool classify_squad(CSE_ALifeDynamicObject* se, CurSquad& out)
    {
        if (!se) return false;
        auto* squad = smart_cast<CSE_ALifeOnlineOfflineGroup*>(se);
        if (!squad) return false;
        if (squad->npc_count() == 0) return false;

        pcstr fac_name = nullptr;
        for (const auto& mkv : squad->squad_members())
        {
            if (auto* member = smart_cast<CSE_ALifeTraderAbstract*>(mkv.second->base()))
            {
                pcstr c = member->CommunityName();
                if (c && *c) { fac_name = c; break; }
            }
        }
        if (!fac_name) return false;
        if (std::strcmp(fac_name, "monster") == 0 || std::strcmp(fac_name, "zombied") == 0) return false;
        const u8 fac_id = faction_name_to_id(fac_name);
        if (fac_id == 0) return false;

        // Position source: the commander se-object (what vanilla anchors
        // the spot to); squad se as fallback while a commander is absent.
        const u16 comm = static_cast<u16>(squad->commander_id());
        CSE_ALifeDynamicObject* anchor = se;
        if (CSE_Abstract* cse = ai().alife().objects().object(comm, true))
            if (auto* cdyn = smart_cast<CSE_ALifeDynamicObject*>(cse))
                anchor = cdyn;
        if (!valid_gvid(anchor->m_tGraphID)) return false;

        out.squad   = static_cast<u32>(squad->ID);
        out.comm    = static_cast<u32>(comm);
        out.fac     = fac_id;
        out.gvid    = anchor->m_tGraphID;
        out.pos     = anchor->o_Position;
        out.warfare = s_warfare_ids.count(out.squad) != 0;
        return true;
    }

    // Full synchronous snapshot — join-path only (plan 81 W7: the periodic
    // scan is amortized below; a join already sits inside a burst, so one
    // full walk there is acceptable and keeps the catch-up diff exact).
    void collect(xr_vector<CurSquad>& out)
    {
        out.clear();
        if (!ai().get_alife()) return;
        read_warfare_squad_set(s_warfare_ids);
        for (const auto& kv : ai().alife().objects().objects())
        {
            CurSquad cs;
            if (classify_squad(kv.second, cs))
                out.push_back(cs);
        }
    }

    // ── W7 amortized registry walk ───────────────────────────────────────────
    // The full a-life registry runs to tens of thousands of entries on GAMMA,
    // and collect() above walks all of it — a single-frame hitch on the order of
    // milliseconds, which is why the periodic scan takes a chunk per frame here
    // and diffs when a pass completes. xr_map is ordered, so an id cursor
    // resumed via lower_bound is robust to registry churn mid-pass.
    xr_vector<CurSquad> s_partial;              // accumulates across chunks
    ALife::_OBJECT_ID   s_scan_cursor = 0;
    bool                s_pass_active = false;

    void begin_pass()
    {
        read_warfare_squad_set(s_warfare_ids);
        s_partial.clear();
        s_scan_cursor = 0;
        s_pass_active = true;
    }

    // Returns true when the pass just completed (s_partial is the snapshot).
    bool collect_chunk()
    {
        const auto& objects = ai().alife().objects().objects();
        const u32 n = static_cast<u32>(objects.size());
        u32 chunk = n / 64 + 1;                 // full pass in <64 frames (~1 s)
        if (chunk < 256) chunk = 256;           // small registries: finish fast

        auto it = objects.lower_bound(s_scan_cursor);
        for (; it != objects.end() && chunk > 0; ++it, --chunk)
        {
            CurSquad cs;
            if (classify_squad(it->second, cs))
                s_partial.push_back(cs);
        }
        if (it == objects.end())
        {
            s_pass_active = false;
            return true;
        }
        s_scan_cursor = it->first;
        return false;
    }

    // UPSERT flags byte (bit0 = registered_with_warfare).
    constexpr u8 UPF_WARFARE = 0x01;

    // SQUAD_REGISTRY speaks two entry forms over the same fields, and the
    // sub-action byte says which. UPSERT is the whole squad; MOVE is the three
    // fields that change when it only walks. Each form's writer and reader sit
    // together — the upsert writer was shared but read by hand twice, and the
    // move form was written by hand twice and read once.
    struct SquadEntry
    {
        u32     squad{ 0 };
        u32     comm{ 0 };
        u8      fac{ 0 };
        u16     gvid{ 0 };
        Fvector pos{ 0.f, 0.f, 0.f };
        bool    warfare{ false };

        void write_upsert(XrrWriter& w) const
        {
            w.w_u32(squad);
            w.w_u32(comm);
            w.w_u8(fac);
            w.w_u16(gvid);
            w.w_vec3(pos);
            w.w_u8(warfare ? UPF_WARFARE : 0);
        }
        bool read_upsert(XrrReader& rd)
        {
            squad   = rd.r_u32();
            comm    = rd.r_u32();
            fac     = rd.r_u8();
            gvid    = rd.r_u16();
            pos     = rd.r_vec3();
            warfare = (rd.r_u8() & UPF_WARFARE) != 0;
            return rd.good();
        }

        // comm / fac / warfare are untouched by a MOVE — the receiver keeps the
        // ones its last UPSERT established (apply_move only writes gvid + pos).
        void write_move(XrrWriter& w) const
        {
            w.w_u32(squad);
            w.w_u16(gvid);
            w.w_vec3(pos);
        }
        bool read_move(XrrReader& rd)
        {
            squad = rd.r_u32();
            gvid  = rd.r_u16();
            pos   = rd.r_vec3();
            return rd.good();
        }

        static SquadEntry of(u32 squad_id, const HostSquad& e)
        {
            SquadEntry s;
            s.squad   = squad_id;
            s.comm    = e.comm_srv;
            s.fac     = e.fac_id;
            s.gvid    = e.gvid;
            s.pos     = e.pos;
            s.warfare = e.warfare;
            return s;
        }
    };

    void send_delta_batch(u8 sub, u16 count, const XrrWriter& body,
                          HSteamNetConnection conn = k_HSteamNetConnection_Invalid)
    {
        if (count == 0) return;
        XrrWriter w;
        w.w_u8(sub);
        w.w_u16(count);
        w.buf.insert(w.buf.end(), body.buf.begin(), body.buf.end());
        if (conn == k_HSteamNetConnection_Invalid)
            XrrNetManager::get()->send_rpc_all(XrrMsgType::SQUAD_REGISTRY, w.buf);
        else
            XrrRpcDispatcher::send_reliable(conn, XrrMsgType::SQUAD_REGISTRY, w.buf);
    }

    void prune_tombstones()
    {
        if (s_removed.empty() || s_peer_tick.empty()) return;
        u32 min_tick = u32(-1);
        for (const auto& kv : s_peer_tick)
            if (kv.second < min_tick) min_tick = kv.second;
        s_removed.erase(
            std::remove_if(s_removed.begin(), s_removed.end(),
                           [min_tick](const Tombstone& t) { return t.tick <= min_tick; }),
            s_removed.end());
    }

    // Diff one completed snapshot against s_host, broadcast deltas to ready
    // peers, advance the ready peers' sync ticks.
    void diff_and_broadcast(const xr_vector<CurSquad>& cur)
    {
        XrrNetManager* mgr = XrrNetManager::get();

        ++s_tick;

        XrrWriter upserts; u16 n_upsert = 0;
        XrrWriter moves;   u16 n_move   = 0;
        XrrWriter removes; u16 n_remove = 0;

        static std::unordered_map<u32, bool> seen;
        seen.clear();

        for (const CurSquad& c : cur)
        {
            seen[c.squad] = true;
            auto it = s_host.find(c.squad);
            if (it == s_host.end())
            {
                HostSquad e{ c.comm, c.fac, c.gvid, c.pos, c.warfare, s_tick, s_tick };
                SquadEntry::of(c.squad, e).write_upsert(upserts); ++n_upsert;
                s_host.emplace(c.squad, e);
                continue;
            }

            HostSquad& e = it->second;
            const bool identity_changed = (e.comm_srv != c.comm) || (e.fac_id != c.fac)
                                       || (e.warfare != c.warfare);
            const bool moved = (e.gvid != c.gvid)
                            || (e.pos.distance_to_sqr(c.pos) > MOVE_THRESHOLD_SQ);
            if (!identity_changed && !moved) continue;

            e.comm_srv = c.comm; e.fac_id = c.fac; e.gvid = c.gvid; e.pos = c.pos;
            e.warfare = c.warfare;
            if (identity_changed)
            {
                e.upsert_tick = e.move_tick = s_tick;
                SquadEntry::of(c.squad, e).write_upsert(upserts); ++n_upsert;
            }
            else
            {
                e.move_tick = s_tick;
                SquadEntry::of(c.squad, e).write_move(moves);
                ++n_move;
            }
        }

        for (auto it = s_host.begin(); it != s_host.end(); )
        {
            if (seen.count(it->first)) { ++it; continue; }
            // Confirm before removing: the amortized walk can miss an entry
            // when the registry churns mid-pass. A direct lookup says whether
            // the squad is really gone/empty; if it still classifies, keep the
            // stale entry — the next pass refreshes it. A REMOVE tears the
            // spot off every peer's map, so a false one is visible flicker.
            if (CSE_Abstract* cse = ai().alife().objects().object(it->first, true))
            {
                CurSquad chk;
                if (classify_squad(smart_cast<CSE_ALifeDynamicObject*>(cse), chk))
                {
                    ++it;
                    continue;
                }
            }
            removes.w_u32(it->first); ++n_remove;
            s_removed.push_back({ it->first, s_tick });
            it = s_host.erase(it);
        }

        if (n_upsert || n_move || n_remove)
        {
            send_delta_batch(SUB_UPSERT, n_upsert, upserts);
            send_delta_batch(SUB_MOVE,   n_move,   moves);
            send_delta_batch(SUB_REMOVE, n_remove, removes);
            Msg("[xrRazom][SQD] scan t=%u: %u upsert / %u move / %u remove (%u tracked)",
                s_tick, n_upsert, n_move, n_remove, (u32)s_host.size());
        }

        // Ready peers received this broadcast (send_rpc_all targets exactly
        // them); transitioning / joining peers keep their old tick and get a
        // catch-up from emit_join_bulk.
        XrrPlayerManager* pm = mgr->get_player_manager();
        for (const auto& p : pm->peers())
            if (pm->is_ready(p.netid) && s_peer_tick.count(p.netid))
                s_peer_tick[p.netid] = s_tick;

        prune_tombstones();
    }

    // Full synchronous scan-diff — join path only (emit_join_bulk needs the
    // registry folded NOW for an exact catch-up). Aborts any in-flight
    // amortized pass: its partial snapshot is superseded by this full one.
    void host_scan()
    {
        static xr_vector<CurSquad> cur;
        collect(cur);
        s_pass_active = false;
        diff_and_broadcast(cur);
    }

    // ═════════════════════════════ PEER ══════════════════════════════════════

    struct PeerSquad
    {
        u32     comm_srv;
        u8      fac_id;
        u16     gvid;
        Fvector pos;
        bool    warfare = false;        // registered_with_warfare → campaign-map render
        std::string spot;               // spot type currently shown ("" = none)
        u16     anchor_id = u16(-1);    // local object id the spot sits on
        u16     beacon_id = u16(-1);    // materialized beacon (may be parked)
        u32     task_ref_ms = 0;        // last anchor_for_host_id hit (task riding the anchor)
    };

    std::unordered_map<u32, PeerSquad> s_reg;           // squad_srv → registry entry
    std::unordered_map<u32, u32>       s_comm_to_squad; // comm_srv → squad_srv (reverse index)
    u32 s_last_render_ms = 0;

    // A task spot is riding this squad's anchor: keep the beacon alive even
    // when the squad *mark* is not shown. The stamp refreshes on every
    // anchor_for_host_id hit (vanilla check_task re-resolves every few
    // seconds), so the window only lapses once the task completes / retargets
    // — then the next render tick releases the beacon (bounded, self-healing,
    // same shape as the shadow dedup sweep).
    constexpr u32 TASK_REF_GRACE_MS = 12000;

    bool task_referenced(const PeerSquad& e)
    {
        return e.task_ref_ms != 0 && Device.dwTimeGlobal - e.task_ref_ms <= TASK_REF_GRACE_MS;
    }

    void hide_spot(PeerSquad& e)
    {
        if (e.spot.empty() || e.anchor_id == u16(-1)) { e.spot.clear(); e.anchor_id = u16(-1); return; }
        if (g_pGameLevel)
        {
            const shared_str spot_ss(e.spot.c_str());
            if (Level().MapManager().HasMapLocation(spot_ss, e.anchor_id))
            {
                XrrPdaSync::RemoteApplyScope scope;
                Level().MapManager().RemoveMapLocation(spot_ss, e.anchor_id);
            }
        }
        e.spot.clear();
        e.anchor_id = u16(-1);
    }

    void release_beacon(PeerSquad& e)
    {
        if (e.beacon_id == u16(-1)) return;
        if (e.anchor_id == e.beacon_id)
            hide_spot(e);
        if (ai().get_alife() && ai().alife().objects().object(e.beacon_id, true))
            xrr_release_entity(e.beacon_id);
        e.beacon_id = u16(-1);
    }

    // Keep a live beacon's se-object at the squad's synced graph position.
    // Written DIRECTLY (o_Position + m_tGraphID) rather than via teleport_object
    // so the beacon can FOLLOW a squad across levels: CMapLocation renders an
    // offline object from draw_level_position() (== o_Position) on the level
    // named by m_tGraphID, so a warfare squad on another level shows on the
    // global map's other-level rect. The beacon never onlines / never saves, so
    // the graph-registry bookkeeping teleport_object would do is irrelevant, and
    // m_tNodeID (unused for map draw) is left as spawned. Non-warfare squads
    // never reach a cross-level position — render() releases their beacon the
    // moment they go off-level.
    void update_beacon_position(PeerSquad& e)
    {
        if (e.beacon_id == u16(-1)) return;
        if (!ai().get_alife() || !valid_gvid(e.gvid)) return;
        CSE_ALifeDynamicObject* se = nullptr;
        if (CSE_Abstract* abs = ai().alife().objects().object(e.beacon_id, true))
            se = smart_cast<CSE_ALifeDynamicObject*>(abs);
        if (!se) { e.beacon_id = u16(-1); return; }

        // A non-warfare squad renders only on the actor's level, so once it
        // leaves the beacon's level release immediately — otherwise the beacon
        // (and its spot) would drag onto the new level until the next render
        // tick. Warfare beacons instead FOLLOW the squad anywhere (whole-map
        // campaign view), so they fall through to the position write below.
        // A TASK-referenced beacon also follows cross-level: the vanilla task
        // spot anchored on it must keep tracking the squad (CMapLocation
        // renders other-level spots natively); the squad *mark* stays hidden
        // off-level regardless — render() computes its own show decision.
        if (!e.warfare && !task_referenced(e) && level_id_of(se->m_tGraphID) != level_id_of(e.gvid))
        {
            release_beacon(e);
            return;
        }
        if (se->m_tGraphID == e.gvid && se->o_Position.similar(e.pos, 0.5f)) return;
        se->m_tGraphID = e.gvid;
        se->o_Position = e.pos;
    }

    // Wave 5: a commander mirror wears comm_srv itself, so what the anchor
    // resolve asks is membership plus "is its CObject actually up right now".
    // Membership is kept — not against a stale id, but because it preserves the
    // existing mirror-vs-beacon choice: a squad whose commander the host has not
    // put online anchors on its beacon, which gets MOVE deltas, rather than on
    // this peer's own dormant copy, which does not.
    bool commander_mirror_here(const XrrNetManager* mgr, u32 comm_srv)
    {
        if (!g_pGameLevel || comm_srv > 0xFFFFu) return false;
        const u16 id = static_cast<u16>(comm_srv);
        return mgr->mirrors().is_mirror(id) && Level().Objects.net_Find(id) != nullptr;
    }

    u16 ensure_beacon(PeerSquad& e)
    {
        if (e.beacon_id != u16(-1))
        {
            if (ai().get_alife() && ai().alife().objects().object(e.beacon_id, true))
                return e.beacon_id;
            e.beacon_id = u16(-1);   // stale (released / level transition)
        }
        const CALifeSimulator* alife_ro = ai().get_alife();
        if (!alife_ro || !valid_gvid(e.gvid)) return u16(-1);

        CALifeSimulator* alife = const_cast<CALifeSimulator*>(alife_ro);
        CSE_Abstract* se = alife->spawn_item(BEACON_SECTION, e.pos, 0,
                                             e.gvid, u16(-1));
        if (!se)
        {
            Msg("![xrRazom][SQD] beacon spawn failed gvid=%u", u32(e.gvid));
            return u16(-1);
        }
        if (auto* ao = smart_cast<CSE_ALifeObject*>(se))
        {
            // Inert forever: never onlines (no client object, no visual, no
            // AI), never saved — re-derived from the registry each session.
            ao->can_switch_online(false);
            ao->can_switch_offline(false);
            ao->m_flags.set(CSE_ALifeObject::flCanSave, FALSE);
        }
        e.beacon_id = static_cast<u16>(se->ID);
        return e.beacon_id;
    }

    void apply_upsert(u32 squad, u32 comm, u8 fac, u16 gvid, const Fvector& pos, bool warfare)
    {
        // Reverse index: drop a stale comm→squad mapping when the commander
        // changed (death/replacement UPSERT), then record the current one.
        auto old = s_reg.find(squad);
        if (old != s_reg.end() && old->second.comm_srv != comm)
        {
            auto r = s_comm_to_squad.find(old->second.comm_srv);
            if (r != s_comm_to_squad.end() && r->second == squad)
                s_comm_to_squad.erase(r);
        }
        s_comm_to_squad[comm] = squad;

        PeerSquad& e = s_reg[squad];
        e.comm_srv = comm;
        e.fac_id   = fac;
        e.gvid     = gvid;
        e.pos      = pos;
        e.warfare  = warfare;
        update_beacon_position(e);
    }

    void apply_move(u32 squad, u16 gvid, const Fvector& pos)
    {
        auto it = s_reg.find(squad);
        if (it == s_reg.end()) return;   // pre-snapshot delta — bulk will carry it
        it->second.gvid = gvid;
        it->second.pos  = pos;
        update_beacon_position(it->second);
    }

    void apply_remove(u32 squad)
    {
        auto it = s_reg.find(squad);
        if (it == s_reg.end()) return;
        auto r = s_comm_to_squad.find(it->second.comm_srv);
        if (r != s_comm_to_squad.end() && r->second == squad)
            s_comm_to_squad.erase(r);
        hide_spot(it->second);
        release_beacon(it->second);
        s_reg.erase(it);
    }

    float dist_xz_sq(const Fvector& a, const Fvector& b)
    {
        const float dx = a.x - b.x, dz = a.z - b.z;
        return dx * dx + dz * dz;
    }

    // Peer's OWN warfare map-display options (per-install ui_options — each
    // player's own fog-of-war / hide preference, not synced), via the
    // xrr_patch_warfare bridge. fog_dist arrives as a radius → returned squared.
    // Absent (warfare not loaded) → whole-map + show-all fallback.
    void read_warfare_opts(bool& fog, float& fog_dist_sq, bool& hide_unfriendly)
    {
        fog = false; fog_dist_sq = 0.f; hide_unfriendly = false;
        lua_State* L = ai().script_engine().lua();
        if (!L) return;
        if (!xrr_lua_collect_table(L, "xrr_get_warfare_display_opts", "SQD warfare-opts"))
            return;
        lua_rawgeti(L, -1, 1); fog = lua_tonumber(L, -1) != 0; lua_pop(L, 1);
        lua_rawgeti(L, -1, 2); { const float d = static_cast<float>(lua_tonumber(L, -1));
                                 fog_dist_sq = d * d; } lua_pop(L, 1);
        lua_rawgeti(L, -1, 3); hide_unfriendly = lua_tonumber(L, -1) != 0; lua_pop(L, 1);
        lua_pop(L, 1);   // options table
    }

    // Minimal snapshot of an actor-faction squad for the warfare_visible
    // friendly-intel fallback (level + position are the only fields it reads).
    // Built once per render() call — the source fields (gvid/fac_id/pos)
    // cannot change mid-call — instead of a fresh O(n) s_reg scan per
    // warfare-registered squad.
    struct ActorFactionCandidate { u32 level; Fvector pos; };

    // Warfare campaign-map visibility for a registered squad — transliterated
    // from sim_squad_warfare's show() override. NO PDA gate; uses this peer's
    // own options. fog off → whole map (show unless hidden by hide_unfriendly);
    // fog on → visible when near the actor OR near an actor-faction squad on the
    // target's level; enemies hidden when hide_unfriendly. Relation checks use
    // vanilla's (squad, actor) argument order — community_relation is a
    // directional matrix, so the order matters for asymmetric factions.
    // af_cand/af_cand_built: render()'s per-call candidate cache, filled lazily
    // on the first squad that actually needs the fallback scan.
    bool warfare_visible(const PeerSquad& e, pcstr fac, pcstr my_comm,
                         const Fvector& actor_pos, u32 my_level,
                         bool fog, float fog_dist_sq, bool hide_unfriendly,
                         xr_vector<ActorFactionCandidate>& af_cand, bool& af_cand_built)
    {
        const bool is_friend = factions_friend_of(fac, my_comm);
        const bool is_enemy  = factions_enemy_of(fac, my_comm);
        const u32  s_level   = level_id_of(e.gvid);

        if (!fog)
            return is_friend || !hide_unfriendly;   // whole map

        bool vis = (s_level == my_level) && (dist_xz_sq(e.pos, actor_pos) < fog_dist_sq);
        if (!vis)
        {
            // Friendly intel: an actor-faction squad on the target's level near
            // it reveals it (vanilla scans squads_by_level[level] over every
            // actor-faction group, registered or not — and the target itself is
            // in that set, so an actor-faction squad self-reveals at distance 0).
            if (!af_cand_built)
            {
                af_cand_built = true;
                for (const auto& kv : s_reg)
                {
                    const PeerSquad& f = kv.second;
                    if (!valid_gvid(f.gvid)) continue;
                    if (std::strcmp(faction_id_to_name(f.fac_id), my_comm) != 0) continue;
                    af_cand.push_back({ level_id_of(f.gvid), f.pos });
                }
            }
            for (const auto& c : af_cand)
            {
                if (c.level != s_level) continue;
                if (dist_xz_sq(c.pos, e.pos) < fog_dist_sq) { vis = true; break; }
            }
        }
        if (is_enemy && hide_unfriendly) vis = false;
        return vis;
    }

    // Peer render of the squad registry. Two display models, per squad:
    //  - warfare-registered (e.warfare): the sim_squad_warfare campaign-map view
    //    (whole-map / fog-of-war, no PDA gate, this peer's own options); may
    //    render cross-level via a beacon that follows the squad anywhere.
    //  - otherwise: vanilla sim_squad_scripted:show() — same level, PDA-2 → own
    //    community, PDA-3 → non-enemy.
    // Both suppress while the commander carries a role marker.
    void render()
    {
        XrrNetManager* mgr = XrrNetManager::get();
        // Level first: Actor() dereferences Level(), and update() runs from the
        // main menu too.
        if (!g_pGameLevel) return;
        CActor* actor = Actor();
        if (!actor || !ai().get_game_graph()) return;

        const u8 tier = actor_pda_tier();

        const u16 actor_gvid = actor->ai_location().game_vertex_id();
        if (!valid_gvid(actor_gvid)) return;
        const u32 my_level = level_id_of(actor_gvid);

        const shared_str my_comm_ss = actor->CharacterInfo().Community().id();
        pcstr my_comm = strip_actor_prefix(my_comm_ss.size() ? *my_comm_ss : "stalker");

        const Fvector actor_pos = actor->Position();

        // Warfare options are read at most once per render tick, and only if the
        // registry actually holds a warfare-registered squad.
        bool  wf_read = false, wf_fog = false, wf_hide = false;
        float wf_fog_dist_sq = 0.f;

        // Actor-faction candidate cache for warfare_visible's friendly-intel
        // fallback (see ActorFactionCandidate) — built at most once per render
        // tick; the static retains capacity across ticks (peer main thread only).
        static xr_vector<ActorFactionCandidate> af_cand;
        af_cand.clear();
        bool af_cand_built = false;

        for (auto& kv : s_reg)
        {
            PeerSquad& e = kv.second;
            pcstr fac = faction_id_to_name(e.fac_id);

            std::string target;
            if (valid_gvid(e.gvid) && !XrrPdaSync::role_spot_on_srv(e.comm_srv))
            {
                bool show = false;
                if (e.warfare)
                {
                    if (!wf_read) { read_warfare_opts(wf_fog, wf_fog_dist_sq, wf_hide); wf_read = true; }
                    show = warfare_visible(e, fac, my_comm, actor_pos, my_level,
                                           wf_fog, wf_fog_dist_sq, wf_hide,
                                           af_cand, af_cand_built);
                }
                else if (tier >= 2 && level_id_of(e.gvid) == my_level)
                {
                    const bool same_comm = std::strcmp(my_comm, fac) == 0;
                    show = (tier == 2 && same_comm) ||
                           (tier == 3 && !factions_enemy_of(my_comm, fac));
                }
                if (show)
                    target = spot_for_faction(fac);
            }

            u16 desired_anchor = u16(-1);
            if (!target.empty())
            {
                // Vanilla online/offline analog: live commander mirror when
                // one exists (smooth movement via the AI broadcast), beacon
                // otherwise (graph position at scan granularity). The mirror
                // wears comm_srv itself (wave 5) — what is asked here is
                // whether we hold one, not what its id is.
                if (commander_mirror_here(mgr, e.comm_srv))
                    desired_anchor = static_cast<u16>(e.comm_srv);
                else
                    desired_anchor = ensure_beacon(e);
                if (desired_anchor == u16(-1))
                    target.clear();
            }

            if (target == e.spot && (target.empty() || desired_anchor == e.anchor_id))
                continue;

            hide_spot(e);
            if (target.empty())
            {
                // Squad stopped rendering on this peer (off-level, PDA tier too
                // low, now enemy, or a role marker on the commander) — release
                // its beacon so update_beacon_position stops teleporting an
                // inert se-object on every delta and we don't leak one per
                // shown-then-hidden squad. It re-materializes lazily via
                // ensure_beacon if the squad renders again. A beacon PARKED
                // under a live mirror is NOT released (target is non-empty
                // there), so bubble-edge flicker still avoids spawn/release churn.
                //
                // EXCEPT while a task spot rides this squad's anchor
                // (anchor_for_host_id stamped it within the grace window):
                // the vanilla task spot — owned by check_task, not by this
                // render loop — sits on the beacon and must keep tracking.
                // Once the task reference lapses AND the mark is not shown,
                // the next render tick releases it here.
                if (!task_referenced(e))
                    release_beacon(e);
                continue;
            }

            const shared_str spot_ss(target.c_str());
            XrrPdaSync::RemoteApplyScope scope;
            CMapLocation* ml = Level().MapManager().AddMapLocation(spot_ss, desired_anchor);
            if (ml)
            {
                ml->SetSerializable(false);   // re-derived from the registry
                ml->SetHint(*CStringTable().translate(fac));
            }
            e.spot      = target;
            e.anchor_id = desired_anchor;
        }
    }
}

// ── Public API ───────────────────────────────────────────────────────────────

void update()
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_session_active()) return;

    PROF_EVENT("xrr::squad");
    const u32 now = Device.dwTimeGlobal;
    if (mgr->is_host())
    {
        if (!mgr->has_active_peers()) return;
        if (!g_pGameLevel || !ai().get_alife()) return;

        // Amortized scan (plan 81 W7): a chunk per frame while a pass is
        // active, diff on completion. The 2 s interval gates pass STARTS, so
        // the diff cadence matches the old synchronous scan — minus its
        // single-frame registry walk (see the W7 note above collect()).
        if (s_pass_active)
        {
            if (collect_chunk())
                diff_and_broadcast(s_partial);
            return;
        }
        if (now - s_last_scan_ms < SCAN_INTERVAL_MS) return;
        s_last_scan_ms = now;
        begin_pass();
        if (collect_chunk())            // small registry: finished in one chunk
            diff_and_broadcast(s_partial);
        return;
    }

    if (s_reg.empty()) return;
    if (now - s_last_render_ms < RENDER_INTERVAL_MS) return;
    s_last_render_ms = now;
    render();
}

void clear()
{
    for (auto& kv : s_reg)
    {
        hide_spot(kv.second);
        release_beacon(kv.second);
    }
    s_reg.clear();
    s_comm_to_squad.clear();
    s_last_render_ms = 0;

    s_host.clear();
    s_removed.clear();
    s_peer_tick.clear();
    s_tick = 0;
    s_last_scan_ms = 0;
    s_pass_active = false;
    s_partial.clear();
    s_scan_cursor = 0;
}

void on_peer_disconnected(u64 netid)
{
    s_peer_tick.erase(netid);
    prune_tombstones();
}

void emit_join_bulk(HSteamNetConnection conn, u64 netid)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host() || !ai().get_alife()) return;

    // Capture the peer's last-delivered tick BEFORE host_scan(): a re-joining
    // peer is already back in m_ready_peers, so host_scan() would advance its
    // s_peer_tick to the current tick and the catch-up below would then compute
    // an EMPTY diff — dropping every squad change made during the transition
    // window. This is the whole point of delta-only resync, so order matters.
    auto pt = s_peer_tick.find(netid);
    const bool have_prev = (pt != s_peer_tick.end());
    const u32  since     = have_prev ? pt->second : 0u;

    // Fold any pending changes into s_host so the snapshot / catch-up below
    // is current (ready peers get the same diff via the broadcast inside).
    host_scan();
    s_last_scan_ms = Device.dwTimeGlobal;

    if (have_prev)
    {
        // Level-transition re-join: the peer's registry survived — send only
        // what changed while it was not ready (delta-only resync).
        XrrWriter upserts; u16 n_upsert = 0;
        XrrWriter moves;   u16 n_move   = 0;
        XrrWriter removes; u16 n_remove = 0;

        for (const auto& kv : s_host)
        {
            const HostSquad& e = kv.second;
            if (e.upsert_tick > since)
            {
                SquadEntry::of(kv.first, e).write_upsert(upserts); ++n_upsert;
            }
            else if (e.move_tick > since)
            {
                SquadEntry::of(kv.first, e).write_move(moves);
                ++n_move;
            }
        }
        for (const Tombstone& t : s_removed)
            if (t.tick > since) { removes.w_u32(t.squad); ++n_remove; }

        send_delta_batch(SUB_UPSERT, n_upsert, upserts, conn);
        send_delta_batch(SUB_MOVE,   n_move,   moves,   conn);
        send_delta_batch(SUB_REMOVE, n_remove, removes, conn);

        s_peer_tick[netid] = s_tick;
        Msg("[xrRazom][SQD] catch-up (since t=%u): %u upsert / %u move / %u remove -> peer %llu",
            since, n_upsert, n_move, n_remove, netid);
        return;
    }

    // First join (or reconnect): full snapshot.
    JoinBulkChunker c(conn, XrrMsgType::JOIN_SQUAD_REGISTRY);
    for (const auto& kv : s_host)
    {
        c.next_entry();
        SquadEntry::of(kv.first, kv.second).write_upsert(c.w);
    }
    const u32 total = c.finish();
    s_peer_tick[netid] = s_tick;
    Msg("[xrRazom][SQD] join bulk: %u squads (%u chunks) -> peer %llu",
        total, c.chunks(), netid);
}

void recv_join_chunk(XrrReader& rd)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || mgr->is_host()) return;

    const u16 count = rd.r_u16();
    for (u16 i = 0; i < count && rd.good(); ++i)
    {
        SquadEntry s;
        if (!s.read_upsert(rd)) break;
        apply_upsert(s.squad, s.comm, s.fac, s.gvid, s.pos, s.warfare);
    }
    Msg("[xrRazom][SQD] join chunk: %u squads (%u tracked)", count, (u32)s_reg.size());
}

void recv_delta(XrrReader& rd)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || mgr->is_host()) return;

    const u8  sub   = rd.r_u8();
    const u16 count = rd.r_u16();
    for (u16 i = 0; i < count && rd.good(); ++i)
    {
        switch (sub)
        {
        case SUB_UPSERT:
        {
            SquadEntry s;
            if (!s.read_upsert(rd)) return;
            apply_upsert(s.squad, s.comm, s.fac, s.gvid, s.pos, s.warfare);
            break;
        }
        case SUB_MOVE:
        {
            SquadEntry s;
            if (!s.read_move(rd)) return;
            apply_move(s.squad, s.gvid, s.pos);
            break;
        }
        case SUB_REMOVE:
            apply_remove(rd.r_u32());
            break;
        default:
            Msg("![xrRazom][SQD] unknown sub-action 0x%02X", sub);
            return;
        }
    }
}

u16 anchor_for_host_id(u32 host_id)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || mgr->is_host() || !ai().get_alife()) return u16(-1);

    // host_id is either the squad's own srv id or its commander's (the host's
    // resolve_task_marker_anchor re-anchors squad targets to the commander).
    auto it = s_reg.find(host_id);
    if (it == s_reg.end())
    {
        auto r = s_comm_to_squad.find(host_id);
        if (r == s_comm_to_squad.end()) return u16(-1);
        it = s_reg.find(r->second);
        if (it == s_reg.end()) return u16(-1);
    }
    PeerSquad& e = it->second;

    // Same anchor resolution as render(): live commander mirror when one
    // exists, on-demand beacon otherwise. Deliberately independent of the
    // squad-mark show decision — a task may need a beacon for a squad whose
    // mark is hidden (enemy target, PDA tier, hide_unfriendly).
    u16 anchor = u16(-1);
    if (commander_mirror_here(mgr, e.comm_srv))
        anchor = static_cast<u16>(e.comm_srv);
    else
        anchor = ensure_beacon(e);

    if (anchor != u16(-1))
    {
        // Log the first hit and each re-acquire after a lapse — not the
        // steady-state re-stamp every check_task tick.
        if (!task_referenced(e))
            Msg("[xrRazom][SQD] task anchor host=%u -> squad %u anchor %u",
                host_id, it->first, u32(anchor));
        e.task_ref_ms = Device.dwTimeGlobal;
    }
    return anchor;
}

bool host_id_is_squad(u32 host_id)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host()) return false;
    if (s_host.count(host_id)) return true;
    // Linear scan is fine: called only from the task drift path (>5 s apart).
    for (const auto& kv : s_host)
        if (kv.second.comm_srv == host_id) return true;
    return false;
}

void invalidate_local_anchors()
{
    // Level transition: spots and beacons die with the old level's
    // map manager / a-life — drop the local ids, KEEP the registry
    // (the host resyncs it delta-only via the catch-up path).
    for (auto& kv : s_reg)
    {
        PeerSquad& e = kv.second;
        e.spot.clear();
        e.anchor_id = u16(-1);
        e.beacon_id = u16(-1);
    }
}

}  // namespace XrrSquadSync
