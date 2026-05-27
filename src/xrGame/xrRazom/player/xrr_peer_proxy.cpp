#include "stdafx.h"
#include "pch_script.h"
#include "../net/xrr_net_manager.h"
#include "../core/xrr_buf.h"
#include "../core/xrr_lua_call.h"
#include "../ai/xrr_ai_flags.h"
#include "../player/xrr_player_sync.h"  // xrr_player_sync_send_full
#include "../sync/xrr_item_snapshot.h"
#include "Level.h"
#include "Actor.h"
#include "ai/stalker/ai_stalker.h"
#include "stalker_movement_manager_smart_cover.h"
#include "ai_object_location.h"
#include "ai_space.h"
#include "alife_simulator.h"
#include "alife_object_registry.h"
#include "Inventory.h"
#include "Weapon.h"
#include "InventoryOwner.h"
#include "CustomMonster.h"
#include "ai/monsters/basemonster/base_monster.h"
#include "relation_registry.h"
#include "alife_registry_wrappers.h"
#include "relation_registry_defs.h"
#include "../sync/xrr_relation_sync.h"
#include "ai/monsters/control_animation_base.h"
#include "ai/monsters/bloodsucker/bloodsucker.h"
#include "ai/crow/ai_crow.h"
#include "xrServer.h"
#include "xrServer_Objects_Abstract.h"
#include "xrServer_Objects_ALife_Monsters.h"
#include "xrserver_objects_alife.h"
#include "xrMessages.h"
#include "../../xrEngine/xr_object_list.h"
#include "level_graph.h"
#include <cstdio>
#include <cstring>
#include <cmath>

// ── Host-side peer proxy lifecycle + join-time bulk emit ──────────────────────
// Both surfaces depend on proxy_section_for_faction (the per-faction xrr_proxy
// LTX picker), so they live together to keep that helper a translation-unit
// static.

namespace {

constexpr u8    PLANNER_PLAYER_DUMMY  = 254;  // marker so peer treats this as player avatar
constexpr u8    PLANNER_NPC           = 255;  // generic NPC (real planner state filled by AI broadcast)

// Per-faction proxy sections, defined in
// xrRazom/gamedata/configs/mod_system_xrr_proxy.ltx (DLTX overlay).
// Each variant inherits sim_default_stalker_0 with character_profile = actor_<faction>
// so the proxy spawns with the peer's truthful community (`actor_<faction>`) and
// empty <supplies>. The unsuffixed fallback uses character_profile=default
// (community = stalker) for peers whose faction is unknown / pre-select.
constexpr pcstr PROXY_SECTION_FALLBACK = "stalker_xrr_proxy";

// Whitelist mirrors xrr_proxy LTX variants. Returns a pcstr backed by a thread-unsafe
// static buffer — fine because all callers run on the host's main game thread. Faction
// names match ui_mm_faction_select.script's table_faction keys (without "actor_" prefix).
pcstr proxy_section_for_faction(pcstr faction)
{
    if (!faction || !faction[0]) return PROXY_SECTION_FALLBACK;

    // Accept db.actor:character_community() ("actor_stalker") and the bare key ("stalker").
    if (std::strncmp(faction, "actor_", 6) == 0) faction += 6;

    static const char* const k_known[] = {
        "stalker", "bandit", "dolg", "freedom", "csky", "ecolog",
        "army", "monolith", "renegade", "killer", "greh", "isg", "zombied"
    };
    for (const char* k : k_known)
    {
        if (std::strcmp(faction, k) == 0)
        {
            static char s_buf[64];
            std::snprintf(s_buf, sizeof(s_buf), "stalker_xrr_proxy_%s", k);
            return s_buf;
        }
    }
    return PROXY_SECTION_FALLBACK;
}

// Inventory section filter: delegates to shared inline in xrr_peer_data.h.
bool is_synced_inventory_item(pcstr sec)
{
    return xrr_is_synced_inventory_item(sec);
}

// Stalker initial AI state for ALIFE_ONLINE_BULK. State stream corrects within ~33ms,
// so accuracy here only matters for the first frame of pose rendering on the peer.
void derive_stalker_initial_state(CAI_Stalker* s, u8& body, u8& mental, u8& movement, u8& flags)
{
    body     = static_cast<u8>(s->movement().body_state());
    mental   = static_cast<u8>(s->movement().mental_state());
    movement = static_cast<u8>(s->movement().movement_type());

    flags = 0;
    if (auto* w = smart_cast<CWeapon*>(s->inventory().ActiveItem()))
    {
        if (w->strapped_mode()) flags |= FLAG_STRAPPED;
        if (w->IsWorking())     flags |= FLAG_FIRING;
    }
}

static void derive_monster_initial_flags(CBaseMonster* m, u8& flags)
{
    flags = 0;
    if (m->anim().is_attacking())
        flags |= FLAG_MONSTER_MELEE;

    if (auto* bs = smart_cast<CAI_Bloodsucker*>(m))
    {
        auto vis = bs->get_visibility_state();
        if (vis == CAI_Bloodsucker::partial_visibility)
            flags |= FLAG_MONSTER_VIS_PARTIAL;
        else if (vis == CAI_Bloodsucker::no_visibility)
            flags |= FLAG_MONSTER_VIS_NONE;
    }
}

// Builds an ALIFE_NPC_INVENTORY payload: u16 count, then `count` XrrItemSnapshot
// blobs. Returns true if any items were written.
bool serialize_inventory_to_payload(CInventoryOwner* owner, xr_vector<u8>& out, bool filter)
{
    out.clear();
    if (!owner) return false;

    XrrWriter w;
    u16 count = 0;
    const size_t count_pos = w.buf.size();
    w.w_u16(0); // placeholder

    for (PIItem item : owner->inventory().m_all)
    {
        if (!item) continue;
        pcstr sec = item->object().cNameSect().c_str();
        if (filter && !is_synced_inventory_item(sec)) continue;
        XrrItemSnapshot::from_item(item).write(w);
        ++count;
    }

    if (count == 0) return false;
    memcpy(&w.buf[count_pos], &count, sizeof(u16));
    out = std::move(w.buf);
    return true;
}

} // namespace

// ── Free-space spawn placement ──────────────────────────────────────────────
// Adjusts spawn position away from the host actor to prevent capsule overlap.
// Tries 8 directions at OFFSET_DIST; falls back to the best candidate.

static constexpr float OVERLAP_DIST  = 1.5f;
static constexpr float OFFSET_DIST   = 2.0f;

static Fvector find_free_spawn_pos(const Fvector& wanted, u32 lvid)
{
    CObject* actor = Level().CurrentEntity();
    if (!actor) return wanted;

    const Fvector& actor_pos = actor->Position();
    if (wanted.distance_to_sqr(actor_pos) > OVERLAP_DIST * OVERLAP_DIST)
        return wanted;

    const CLevelGraph& lg = ai().level_graph();

    Fvector best = wanted;
    float   best_dist_sq = 0.f;

    for (int i = 0; i < 8; ++i)
    {
        float angle = float(i) * (PI_MUL_2 / 8.f);
        Fvector candidate;
        candidate.x = wanted.x + OFFSET_DIST * std::cosf(angle);
        candidate.y = wanted.y;
        candidate.z = wanted.z + OFFSET_DIST * std::sinf(angle);

        u32 v = lg.vertex_id(candidate);
        if (!lg.valid_vertex_id(v)) continue;

        float d = candidate.distance_to_sqr(actor_pos);
        if (d > best_dist_sq)
        {
            best = candidate;
            best.y = lg.vertex_position(v).y;
            best_dist_sq = d;
        }
    }

    Msg("[xrRazom] Proxy spawn adjusted: (%.1f,%.1f,%.1f) -> (%.1f,%.1f,%.1f) dist_to_actor=%.1f",
        wanted.x, wanted.y, wanted.z, best.x, best.y, best.z, std::sqrtf(best_dist_sq));
    return best;
}

// ── Join-time bulk: online entities + inventories → single peer ───────────────
// Replaces the Lua emit_online_entities_to_peer + send_inventories_to_peer pair
// from xrr_net_server.script. Walks Level().Objects directly so there's no
// per-entity Lua round-trip. Inventory packets are sent immediately after the
// entity bulk; the peer's drain_pending_inventories holds them until each
// mirror is online.

void XrrNetManager::emit_join_sync_to(u64 peer_netid)
{
    if (!is_host() || !is_session_active() || !g_pGameLevel) return;

    CObjectList& list = Level().Objects;
    const u32    n    = list.o_count();

    // Joining peer's own proxy host id — skipped from the bulk so the peer
    // doesn't spawn a mirror of itself. Other peer proxies ARE emitted as
    // player-dummies so the joining peer sees existing peers.
    const u32 joining_proxy_id = player_dummy_host_id(peer_netid);

    // ── Phase 1: ALIFE_ONLINE_BULK ───────────────────────────────────────────
    m_online_bulk.begin(peer_netid);
    u32 bulk_count = 0;

    for (u32 i = 0; i < n; ++i)
    {
        CObject* o = list.o_get_by_iterator(i);
        if (!o) continue;
        if (smart_cast<CActor*>(o)) continue;

        if (CAI_Crow* crow = smart_cast<CAI_Crow*>(o))
        {
            const Fvector& pos = crow->Position();
            const u8 alive = crow->g_Alive() ? 1 : 0;
            u32 lvid = 0;
            u16 gvid = 0;
            if (CActor* a = smart_cast<CActor*>(Level().CurrentEntity()))
            {
                lvid = a->ai_location().level_vertex_id();
                gvid = a->ai_location().game_vertex_id();
            }
            m_online_bulk.add_entity(o->ID(), o->cNameSect().c_str(),
                                     pos.x, pos.y, pos.z, gvid, lvid, alive,
                                     "", 0, "", "", 0, 0, 0, 0, 0);
            ++bulk_count;
            continue;
        }

        CCustomMonster* mon = smart_cast<CCustomMonster*>(o);
        if (!mon) continue;

        const u16 host_id = o->ID();

        // Skip the joining peer's own proxy — the peer doesn't need a mirror
        // of itself. Other peer proxies still need to be emitted.
        if (static_cast<u32>(host_id) == joining_proxy_id) continue;

        pcstr section = o->cNameSect().c_str();

        // Player-dummy proxy entries (other peers' avatars). Emit with
        // PLANNER_PLAYER_DUMMY + owner_netid so the joining peer registers
        // each dummy under the correct peer netid.
        const bool is_other_dummy =
            is_player_dummy(host_id) ||
            std::strncmp(section, "stalker_xrr_proxy", 17) == 0;

        if (is_other_dummy)
        {
            const u64 owner_netid = player_dummy_peer_netid(host_id);
            if (owner_netid == 0) continue;  // not registered yet — skip

            CAI_Stalker* st = smart_cast<CAI_Stalker*>(o);
            if (!st) continue;

            pcstr weapon_sec  = "";
            if (PIItem item = st->inventory().ActiveItem())
                weapon_sec = item->object().cNameSect().c_str();
            const u8 active_slot = static_cast<u8>(st->inventory().GetActiveSlot());
            pcstr visual_name = o->cNameVisual().c_str();
            pcstr char_name = "";
            if (const CALifeSimulator* alife = ai().get_alife())
            {
                CSE_Abstract* se = alife->objects().object(host_id, true);
                if (auto* trader = smart_cast<CSE_ALifeTraderAbstract*>(se))
                    char_name = trader->m_character_name.c_str();
            }

            const Fvector& pos  = mon->Position();
            const u32      lvid = mon->ai_location().level_vertex_id();
            const u16      gvid = mon->ai_location().game_vertex_id();

            m_online_bulk.add_entity(host_id, section,
                                     pos.x, pos.y, pos.z, gvid, lvid, /*alive=*/1,
                                     weapon_sec, active_slot,
                                     visual_name, char_name,
                                     /*body*/1, /*mental*/1, /*movement*/2,
                                     /*flags*/0, PLANNER_PLAYER_DUMMY,
                                     /*invulnerable*/0, owner_netid);
            ++bulk_count;
            continue;
        }

        const Fvector& pos     = mon->Position();
        const u32      lvid    = mon->ai_location().level_vertex_id();
        const u16      gvid    = mon->ai_location().game_vertex_id();
        const u8       alive   = mon->g_Alive() ? 1 : 0;

        pcstr weapon_sec  = "";
        u8    active_slot = 0;
        pcstr visual_name = "";
        pcstr char_name   = "";
        u8    body_state = 0, mental_state = 0, movement_type = 0, flags = 0;
        u8    planner_state  = PLANNER_NPC;
        u8    invulnerable   = mon->invulnerable() ? 1 : 0;

        if (CAI_Stalker* st = smart_cast<CAI_Stalker*>(o))
        {
            if (PIItem item = st->inventory().ActiveItem())
                weapon_sec = item->object().cNameSect().c_str();
            active_slot = static_cast<u8>(st->inventory().GetActiveSlot());
            visual_name = o->cNameVisual().c_str();

            // A stalker that just came online hasn't drawn a weapon yet, so
            // ActiveItem() is null even though best_weapon() (AI-authoritative)
            // already knows its weapon. Carry best_weapon in the spawn snapshot so
            // the mirror equips it via the reliable spawn→setup queue. The
            // post-spawn WEAPON_CHANGE self-heal can't cover this: it arrives
            // before the mirror object is online, net_Find fails, and it's dropped
            // with no retry (confirmed in logs).
            if (!weapon_sec[0])
            {
                if (CInventoryItem* bw = st->best_weapon())
                {
                    weapon_sec  = bw->object().cNameSect().c_str();
                    active_slot = static_cast<u8>(bw->BaseSlot());
                }
            }

            if (const CALifeSimulator* alife = ai().get_alife())
            {
                CSE_Abstract* se = alife->objects().object(host_id, true);
                if (auto* trader = smart_cast<CSE_ALifeTraderAbstract*>(se))
                    char_name = trader->m_character_name.c_str();
            }

            derive_stalker_initial_state(st, body_state, mental_state, movement_type, flags);
        }
        else if (auto* bm = smart_cast<CBaseMonster*>(o))
        {
            derive_monster_initial_flags(bm, flags);
        }

        m_online_bulk.add_entity(host_id, section,
                                 pos.x, pos.y, pos.z, gvid, lvid, alive,
                                 weapon_sec, active_slot,
                                 visual_name, char_name,
                                 body_state, mental_state, movement_type, flags, planner_state,
                                 invulnerable);
        ++bulk_count;
    }

    // Host actor as a player-dummy proxy entry so the peer sees the host avatar.
    if (CActor* a = smart_cast<CActor*>(Level().CurrentEntity()))
    {
        if (a->g_Alive())
        {
            const Fvector& pos  = a->Position();
            const u32      lvid = a->ai_location().level_vertex_id();
            const u16      gvid = a->ai_location().game_vertex_id();

            pcstr visual_name = a->cNameVisual().c_str();
            pcstr weapon_sec  = "";
            u8    active_slot = static_cast<u8>(a->inventory().GetActiveSlot());
            if (PIItem item = a->inventory().ActiveItem())
                weapon_sec = item->object().cNameSect().c_str();

            // Use the host's own nickname rather than the actor CSE's
            // m_character_name — the latter is the actor section's default
            // ("Marked One" etc.), not the player's chosen handle.
            pcstr char_name = get_nickname();

            // Host actor's community is "actor_<faction>" (set by faction-select).
            // Pick the matching proxy section so peer mirror's community lines up
            // with what host-side NPCs already see.
            pcstr host_faction = "";
            if (auto* iown = smart_cast<CInventoryOwner*>(a))
                host_faction = *iown->CharacterInfo().Community().id();

            u8 host_flags = derive_player_flags(a);

            m_online_bulk.add_entity(a->ID(), proxy_section_for_faction(host_faction),
                                     pos.x, pos.y, pos.z, gvid, lvid, /*alive=*/1,
                                     weapon_sec, active_slot,
                                     visual_name, char_name,
                                     /*body*/1, /*mental*/1, /*movement*/2,
                                     host_flags, PLANNER_PLAYER_DUMMY,
                                     /*invulnerable*/0, /*owner_netid*/get_my_snetid());
            ++bulk_count;
        }
    }

    m_online_bulk.flush();
    Msg("[xrRazom][Server] EmitJoinSync: %u entities → peer %llu", bulk_count, peer_netid);

    // ── Phase 2: per-stalker inventory ───────────────────────────────────────
    // Sent immediately; the peer queues each packet until its mirror is online
    // (drain_pending_inventories runs every tick).
    u32 inv_count = 0;
    for (u32 i = 0; i < n; ++i)
    {
        CObject* o = list.o_get_by_iterator(i);
        if (!o) continue;
        if (smart_cast<CActor*>(o)) continue;

        CAI_Stalker* st = smart_cast<CAI_Stalker*>(o);
        if (!st) continue;

        const u16 host_id = o->ID();
        if (is_player_dummy(host_id)) continue;
        if (std::strncmp(o->cNameSect().c_str(), "stalker_xrr_proxy", 17) == 0) continue;

        xr_vector<u8> payload;
        if (!serialize_inventory_to_payload(static_cast<CInventoryOwner*>(st), payload, false))
            continue;

        // client_id is unknown to the host (peer assigns it on receive); send 0
        // and let the peer resolve via mirror_client_id(host_id).
        send_npc_inventory(peer_netid, host_id, /*client_id*/0, payload);
        ++inv_count;
    }
    Msg("[xrRazom][Server] EmitJoinSync: inventory for %u stalkers → peer %llu", inv_count, peer_netid);
}

// ── Relation snapshot helpers ────────────────────────────────────────────────

static void snapshot_proxy_relations(u16 proxy_id, PeerPlayerData& pd)
{
    pd.relation_community.clear();
    pd.relation_personal.clear();

    // 1. Community goodwill toward the proxy (stored in proxy's own RELATION_DATA).
    const RELATION_DATA* proxy_rel =
        RELATION_REGISTRY::relation_registry().registry().objects_ptr(proxy_id);
    if (proxy_rel)
    {
        for (auto it = proxy_rel->communities.begin(); it != proxy_rel->communities.end(); ++it)
        {
            if (it->second.Goodwill() != 0)
            {
                PeerCommunityGoodwill cg;
                cg.community_index = static_cast<u8>(it->first);
                cg.goodwill        = it->second.Goodwill();
                pd.relation_community.push_back(cg);
            }
        }
    }

    // 2. Personal goodwill FROM NPCs toward the proxy.
    const u32 n = Level().Objects.o_count();
    for (u32 i = 0; i < n; ++i)
    {
        CObject* o = Level().Objects.o_get_by_iterator(i);
        if (!o) continue;
        CAI_Stalker* st = smart_cast<CAI_Stalker*>(o);
        if (!st || st->ID() == proxy_id || st->is_proxy_player()) continue;

        const RELATION_DATA* rel =
            RELATION_REGISTRY::relation_registry().registry().objects_ptr(st->ID());
        if (!rel) continue;
        auto pit = rel->personal.find(proxy_id);
        if (pit != rel->personal.end() && pit->second.Goodwill() != 0)
        {
            PeerRelationEntry entry;
            entry.npc_id   = st->ID();
            entry.goodwill = pit->second.Goodwill();
            pd.relation_personal.push_back(entry);
            if (pd.relation_personal.size() >= 128) break;
        }
    }

    // 3. Current reputation and rank
    CObject* proxy_obj = Level().Objects.net_Find(proxy_id);
    CInventoryOwner* iown = smart_cast<CInventoryOwner*>(proxy_obj);
    if (iown)
    {
        pd.reputation = iown->Reputation();
        pd.rank       = iown->Rank();
    }

    Msg("[xrRazom] snapshot_proxy_relations id=%u: community=%u personal=%u",
        proxy_id, pd.relation_community.size(), pd.relation_personal.size());
}

static void restore_proxy_relations(u16 new_proxy_id, const PeerPlayerData& pd)
{
    // 1. Restore community goodwill toward the new proxy ID.
    for (const auto& cg : pd.relation_community)
    {
        RELATION_REGISTRY().SetCommunityGoodwill(
            static_cast<CHARACTER_COMMUNITY_INDEX>(cg.community_index),
            new_proxy_id, cg.goodwill);
    }

    // 2. Restore personal goodwill from NPCs that are still online.
    u32 restored = 0;
    for (const auto& pe : pd.relation_personal)
    {
        CObject* npc = Level().Objects.net_Find(pe.npc_id);
        if (npc)
        {
            RELATION_REGISTRY().SetGoodwill(pe.npc_id, new_proxy_id, pe.goodwill);
            ++restored;
        }
    }
    Msg("[xrRazom] restore_proxy_relations id=%u: community=%u personal=%u/%u",
        new_proxy_id, pd.relation_community.size(), restored, pd.relation_personal.size());
}

// ── Peer proxy lifecycle (host side) ──────────────────────────────────────────
// Spawn: creates the server entity, sets nickname/visual on the CSE before it
// goes online, registers it as a player dummy, queues the initial weapon, and
// fires a full PLAYER_STATE so the peer doesn't wait up to ~2s for the heartbeat.
// Release: tears all of the above down on disconnect.

void XrrNetManager::spawn_peer_proxy(u64 peer_netid, pcstr nickname, pcstr visual,
                                     pcstr faction, pcstr weapon_section, u8 active_slot,
                                     float x, float y, float z, u32 lvid, u32 gvid)
{
    if (!is_host() || !is_session_active() || !g_pGameLevel) return;

    CALifeSimulator* alife = const_cast<CALifeSimulator*>(ai().get_alife());
    if (!alife) return;

    pcstr proxy_section = proxy_section_for_faction(faction);

    Fvector pos; pos.set(x, y, z);
    pos = find_free_spawn_pos(pos, lvid);
    lvid = ai().level_graph().vertex_id(pos);
    CSE_Abstract* se = alife->spawn_item(proxy_section, pos, lvid, gvid, ALife::_OBJECT_ID(-1));
    if (!se)
    {
        Msg("![xrRazom][Server] spawn_peer_proxy: alife create failed for peer %llu", peer_netid);
        return;
    }

    const u16 proxy_id = se->ID;

    // Set character name on the trader CSE so the host UI shows the peer's nickname.
    if (nickname && nickname[0])
    {
        if (auto* trader = smart_cast<CSE_ALifeTraderAbstract*>(se))
        {
            trader->m_character_name_str = nickname;
            trader->m_character_name     = TranslateName(nickname);
        }
    }

    // Set visual on the CSE before net_Spawn so the proxy comes online wearing
    // the peer's selected outfit instead of the section default.
    if (visual && visual[0])
    {
        if (auto* sev = smart_cast<CSE_Visual*>(se))
            sev->set_visual(visual, false);
    }

    // Set rep/rank on the SE entity BEFORE switch_online so that
    // CharacterInfo().Init(pTrader) during net_Spawn picks up the correct
    // values. SetReputation/SetRank need the CObject which doesn't exist yet.
    PeerPlayerData* pd = m_peer_db.find(nickname);
    if (pd)
    {
        if (auto* trader = smart_cast<CSE_ALifeTraderAbstract*>(se))
        {
            if (pd->reputation != 0) trader->m_reputation = pd->reputation;
            if (pd->rank != 0)       trader->m_rank       = pd->rank;
        }
    }

    register_player_dummy(peer_netid, proxy_id, proxy_id);

    if (weapon_section && weapon_section[0] && active_slot > 0)
        register_proxy_spawn_weapon(proxy_id, active_slot, weapon_section);

    // Force online immediately — on revisited levels the alife update loop has
    // 100+ entities queued for switch_online from the level load burst.  The proxy
    // would sit behind them for several seconds, dropping every PLAYER_STATE packet
    // in the meantime. Calling switch_online here triggers Process_spawn in the
    // same frame, so the CProxyStalker CObject exists before the next RPC dispatch.
    if (auto* dyn = smart_cast<CSE_ALifeDynamicObject*>(se))
        alife->switch_online(dyn);

    // Restore persisted community/personal relations for the new proxy ID.
    if (pd)
        restore_proxy_relations(proxy_id, *pd);

    // Sync current community goodwill + rep/rank to the peer so its UI is correct.
    xrr_send_relation_sync(proxy_id);

    // Push host's current actor state immediately — peer renders the host avatar
    // at the correct pose without waiting for the ~2s heartbeat.
    xrr_player_sync_send_full(this, peer_netid);

    Msg("[xrRazom][Server] Spawned peer proxy id=%u nick=%s section=%s for peer %llu",
        proxy_id, nickname ? nickname : "?", proxy_section, peer_netid);
}

void XrrNetManager::release_peer_proxy(u64 peer_netid)
{
    if (!is_host()) return;

    const u32 host_id = player_dummy_host_id(peer_netid);
    if (host_id == 0)
    {
        // No proxy was registered (peer disconnected before reaching CLIENT_READY).
        release_player_dummy(peer_netid);  // idempotent — clears any partial state
        return;
    }

    // Snapshot proxy relations before destroying the entity.
    xr_string nick = get_player_manager()->peer_nickname(peer_netid);
    PeerPlayerData* pd = m_peer_db.find(nick.c_str());
    if (pd && g_pGameLevel)
        snapshot_proxy_relations(static_cast<u16>(host_id), *pd);
    else
        Msg("![xrRazom] release_peer_proxy: cannot snapshot relations — nick='%s' pd=%p level=%p",
            nick.c_str(), pd, g_pGameLevel);

    // Release the alife server entity. For online entities, alife->release(...)
    // is a no-op for our needs — the script-side alife:release() actually sends
    // a GE_DESTROY event (see CALifeSimulator__release in alife_simulator_script.cpp).
    // We replicate that hack here so the proxy actually leaves the world.
    if (const CALifeSimulator* ca = ai().get_alife())
    {
        if (CSE_Abstract* se = ca->objects().object(static_cast<u16>(host_id), true))
        {
            CSE_ALifeObject* alo = smart_cast<CSE_ALifeObject*>(se);
            if (alo && !alo->m_bOnline)
            {
                CALifeSimulator* a = const_cast<CALifeSimulator*>(ca);
                a->release(se, true);
            }
            else
            {
                // Destroy inventory children first. Forced GE_DESTROY on an online
                // stalker bypasses the death-and-drop path, so any items still parented
                // to the proxy (mirror weapons, knife, addons) would trigger
                // "incorrect destroy sequence" in setDestroy. Send GE_DESTROY for each
                // child up front. Iterate a copy because the children vector mutates
                // as releases are processed.
                const xr_vector<u16> children_copy = se->children;
                for (u16 child_id : children_copy)
                {
                    NET_Packet child_pk;
                    child_pk.w_begin(M_EVENT);
                    child_pk.w_u32(Level().timeServer());
                    child_pk.w_u16(GE_DESTROY);
                    child_pk.w_u16(child_id);
                    Level().Send(child_pk, net_flags(TRUE, TRUE));
                }

                NET_Packet packet;
                packet.w_begin(M_EVENT);
                packet.w_u32(Level().timeServer());
                packet.w_u16(GE_DESTROY);
                packet.w_u16(static_cast<u16>(host_id));
                Level().Send(packet, net_flags(TRUE, TRUE));
            }
        }
    }

    // Notify peers so their mirror copies of this proxy go away too.
    rpc_entity_released(host_id);

    // Drop the player-dummy registration and any queued initial weapon.
    release_player_dummy(peer_netid);
    u8 dummy_slot; xr_string dummy_sec;
    consume_proxy_spawn_weapon(static_cast<u16>(host_id), dummy_slot, dummy_sec);

    Msg("[xrRazom][Server] Released peer proxy id=%u for peer %llu", host_id, peer_netid);
}
