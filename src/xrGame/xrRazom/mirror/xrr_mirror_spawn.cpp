#include "stdafx.h"
#include "pch_script.h"
#include "xrr_mirror_registry.h"
#include "xrr_mirror_apply.h"
#include "../sync/xrr_entity_release.h"
#include "character_community.h"
#include "../ai/xrr_ai_flags.h"
#include "ai/stalker/ai_stalker.h"
#include "stalker_movement_manager_smart_cover.h"
#include "stalker_animation_manager.h"
#include "Inventory.h"
#include "inventory_item.h"
#include "ai_space.h"
#include "alife_simulator.h"
#include "alife_object_registry.h"
#include "game_graph.h"
#include "level_graph.h"
#include "CustomMonster.h"
#include "InventoryOwner.h"
#include "ai_object_location.h"
#include "Level.h"
#include "ai_monster_space.h"
#include "ai/monsters/basemonster/base_monster.h"
#include "ai/monsters/control_animation_base.h"
#include "ai/monsters/bloodsucker/bloodsucker.h"
#include "ai/monsters/pseudodog/psy_dog.h"
#include "ai/crow/ai_crow.h"
#include "Missile.h"
#include "Explosive.h"
#include "entity_alive.h"
#include "xrServer_Objects_Abstract.h"
#include "xrServer_Objects_ALife_Monsters.h"
#include "../sync/xrr_mirror_map.h"
#include "../core/xrr_perf_stats.h"
#include "../core/xrr_id_space.h"
#include "xrServer.h"
#include "../sync/xrr_physics_sync.h"
#include "../sync/xrr_disguise_sync.h"
#include "../net/xrr_net_manager.h"
#include "../sync/xrr_item_se_data.h"
#include "../sync/xrr_online_bulk.h"
#include "../core/xrr_buf.h"
#include "xrMessages.h"
#include "alife_story_registry.h"
#include "../../xrphysics/PhysicsShell.h"
#include "../../xrServerEntities/PHSynchronize.h"
#include "../player/xrr_peer_avatar.h"
#include "WeaponMagazined.h"
#include "WeaponMagazinedWGrenade.h"
#include <algorithm>
#include <cstring>

// Peer-side drains: queued mirror spawns → a-life entities, then the CObject
// setup once net_Find resolves, plus deferred avatar equips and peer grenades.

namespace
{
    // Nothing on a peer frees a reserved id with no entity and no lease, so a
    // longer wait only holds the join load screen.
    constexpr u32 MIRROR_CLAIM_RETRY_MS = 5000;

    // add_online brings each NPC's whole inventory onto the client, and an
    // unthrottled dense join can exhaust the heap mid-spawn.
    constexpr u32 MIRROR_ONLINES_PER_DRAIN = 4;
}

void MirrorRegistry::queued_spawn_died(u32 host_id)
{
    for (auto& e : m_pending_spawns)
        if (e.host_id == host_id && e.planner_state != 254)
        {
            e.alive = 0;
            Msg("[xrRazom][rel] queued mirror spawn host=%u sec=%s forced to corpse "
                "(NPC_DIED beat the drain)", host_id, e.section.c_str());
        }
}

void MirrorRegistry::queued_spawn_moved(u32 host_id, const Fvector& pos, u32 lvid, u16 gvid)
{
    for (auto& e : m_pending_spawns)
        if (e.host_id == host_id && e.planner_state != 254)
        {
            e.pos  = pos;
            e.lvid = lvid;
            e.gvid = gvid;
        }
}

// drop_avatars: a true release takes a still-queued avatar with it; the offline
// edge must not, because the host keeps the entity.
void MirrorRegistry::queued_spawn_released(u32 host_id, bool drop_avatars)
{
    const auto doomed = [host_id, drop_avatars](const PendingMirrorSpawn& e)
    { return e.host_id == host_id && (drop_avatars || e.planner_state != 254); };

    for (const auto& e : m_pending_spawns)
        if (doomed(e))
            Msg("[xrRazom][rel] DROP queued mirror spawn host=%u sec=%s "
                "(release beat the drain)", host_id, e.section.c_str());

    m_pending_spawns.erase(
        std::remove_if(m_pending_spawns.begin(), m_pending_spawns.end(), doomed),
        m_pending_spawns.end());
}

void MirrorRegistry::enqueue_spawn(PendingMirrorSpawn e)
{
    m_pending_spawns.erase(
        std::remove_if(m_pending_spawns.begin(), m_pending_spawns.end(),
            [&e](const PendingMirrorSpawn& q) { return q.host_id == e.host_id; }),
        m_pending_spawns.end());

    // The entity's inventory set and item facts follow on the same stream, and only
    // an existing CSE takes them in order.
    if (e.planner_state != 254 && register_mirror(e) == MirrorClaim::Drop)
        return;
    m_pending_spawns.push_back(std::move(e));
}

bool MirrorRegistry::awaiting_online(u16 id) const
{
    for (const auto& e : m_pending_spawns)
        if (e.host_id == id && e.planner_state != 254)
            return true;
    return false;
}

void MirrorRegistry::mark_pending_setup_dead(u16 client_id)
{
    for (auto& s : m_pending_setups)
        if (s.client_id == client_id)
            s.alive = 0;
}

void MirrorRegistry::drop_pending_setup(u16 client_id)
{
    m_pending_setups.erase(
        std::remove_if(m_pending_setups.begin(), m_pending_setups.end(),
            [this, client_id](const PendingMirrorSetup& s)
            {
                if (s.client_id != client_id) return false;
                // A stranded avatar deferral would replay over a later setup
                // for the same netid.
                if (s.planner_state == 254 && s.netid != 0)
                    m_deferred_equipped.erase(s.netid);
                return true;
            }),
        m_pending_setups.end());
}

void MirrorRegistry::set_script_anim(u16 id, pcstr name, u8 flags)
{
    if (!name || !name[0])
    {
        m_script_anims.erase(id);
        return;
    }
    MirrorScriptAnim& clip = m_script_anims[id];
    clip.name  = name;
    clip.flags = flags;
}

void MirrorRegistry::note_script_anim(u16 id, pcstr name, u8 flags)
{
    const bool clear = (flags == 0xFFu);
    // A play_cycle carries no 0x01.
    if (!clear && (!(flags & 0x01u) || !name || !name[0]))
        return;

    const char* anim  = clear ? "" : name;
    const u8    aflag = clear ? 0 : flags;
    // A queued record overwrites the mirror's clip when it drains, so it takes the edge too.
    for (auto& e : m_pending_spawns)
        if (e.host_id == id && e.planner_state != 254)
        {
            e.script_anim       = anim;
            e.script_anim_flags = aflag;
        }

    // A one-shot pops on the host with no edge, so keeping it would replay it stale.
    if (is_mirror(id) && (clear || (flags & XRR_SCRIPT_ANIM_LOOPED)))
        set_script_anim(id, anim, aflag);
}

// Inside net_Spawn the animation manager is not up yet; the drain applies it.
void MirrorRegistry::on_mirror_net_spawn(u16 id)
{
    if (m_script_anims.count(id))
        m_spawned_script_anims.push_back({ id, Device.dwFrame });
}

void MirrorRegistry::drain_spawned_script_anims()
{
    if (!g_pGameLevel || m_spawned_script_anims.empty()) return;

    const u32 now = Device.dwFrame;
    auto it = std::remove_if(m_spawned_script_anims.begin(), m_spawned_script_anims.end(),
        [this, now](const SpawnedMirror& s)
        {
            if (now <= s.frame) return false;

            const auto clip = m_script_anims.find(s.id);
            if (clip == m_script_anims.end()) return true;

            // A queued clip is an edge applied since the spawn, which is newer.
            CAI_Stalker* st = smart_cast<CAI_Stalker*>(Level().Objects.net_Find(s.id));
            if (st && st->g_Alive() && st->animation().script_animations().empty())
                xrr_mirror_add_script_anim(st, clip->second.name.c_str(),
                                           (clip->second.flags & 0x02u) != 0,
                                           (clip->second.flags & 0x04u) != 0);

            // A spawn record's one-shot front is good for this spawn only.
            if (!(clip->second.flags & XRR_SCRIPT_ANIM_LOOPED))
                m_script_anims.erase(clip);
            return true;
        });
    m_spawned_script_anims.erase(it, m_spawned_script_anims.end());
}

void MirrorRegistry::drain_pending_mirror_spawns(u64 inbound_source_netid,
                                                  const PlayerDummyCallback& on_player_dummy)
{
    if (!g_pGameLevel || m_pending_spawns.empty()) return;

    // A CObject onlined during precache is never registered by the renderer, so
    // it is never drawn.
    if (Device.dwPrecacheFrame > 0) return;

    CALifeSimulator* a = const_cast<CALifeSimulator*>(ai().get_alife());
    if (!a) return;

    // Stamped here, past the precache gate, which can hold the drain for seconds.
    const u32 now = Device.dwTimeGlobal;
    const auto keep_retrying = [now](PendingMirrorSpawn& entry)
    {
        if (!entry.claim_retry_since_ms)
        {
            entry.claim_retry_since_ms = now;
            Msg("[xrRazom][idspace] mirror claim waiting: host=%u sec=%s — id reserved locally",
                entry.host_id, entry.section.c_str());
            return true;
        }
        if (now - entry.claim_retry_since_ms < MIRROR_CLAIM_RETRY_MS)
            return true;

        const CSE_Abstract* occ = xrr_server_entity(u16(entry.host_id));
        Msg("![xrRazom][idspace] mirror claim gave up: host=%u sec=%s — id still reserved after "
            "%u ms (occupant %s), entry dropped", entry.host_id, entry.section.c_str(),
            now - entry.claim_retry_since_ms, occ ? occ->s_name.c_str() : "none");
        return false;
    };

    u32 online_budget = MIRROR_ONLINES_PER_DRAIN;

    // False while an old client object of this id or a child is still registered:
    // net_Spawn refuses a spawn over it. A GE_DESTROY to a parented object is
    // ignored, so past the deadline the online goes ahead as it did before the wait.
    const auto slots_ready = [now](PendingMirrorSpawn& entry)
    {
        if (xrr_client_slots_clear(u16(entry.host_id)))
        {
            entry.slots_wait_since_ms = 0;
            return true;
        }
        if (!entry.slots_wait_since_ms)
        {
            entry.slots_wait_since_ms = now;
            Msg("[xrRazom][Client] mirror online waiting: host=%u sec=%s — an old client object "
                "still holds the id or a child id", entry.host_id, entry.section.c_str());
            return false;
        }
        if (now - entry.slots_wait_since_ms < MIRROR_CLAIM_RETRY_MS)
            return false;
        Msg("![xrRazom][Client] mirror online stopped waiting: host=%u sec=%s — an old client object "
            "still holds the id or a child id after %u ms; onlining anyway",
            entry.host_id, entry.section.c_str(), now - entry.slots_wait_since_ms);
        return true;
    };

    // False = the entry waits a frame.
    const auto online_mirror = [this, a, inbound_source_netid, &online_budget, &slots_ready]
        (PendingMirrorSpawn& entry)
    {
        if (!online_budget)
            return false;
        // Its own live object fills the slots; reonline_mirror only refreshes the clip.
        const auto* dyn = smart_cast<const CSE_ALifeDynamicObject*>(
            static_cast<const CALifeSimulator*>(a)->objects().object(u16(entry.host_id), true));
        if (dyn && dyn->m_bOnline)
        {
            reonline_mirror(entry, a, inbound_source_netid);
            return true;
        }
        if (!slots_ready(entry))
            return false;
        if (reonline_mirror(entry, a, inbound_source_netid))
            --online_budget;
        return true;
    };

    auto it = std::remove_if(m_pending_spawns.begin(), m_pending_spawns.end(),
        [this, a, inbound_source_netid, &on_player_dummy, &keep_retrying, &online_mirror, &slots_ready]
        (PendingMirrorSpawn& entry)
        {
            if (holds_entity(entry))
            {
                // Re-onlining an avatar would clear its pin.
                if (entry.planner_state == 254)
                    return true;
                return online_mirror(entry);
            }

            // Registered even when the online must wait: the sets and facts behind
            // this entry on the stream need the CSE, and it creates no client object.
            if (entry.planner_state != 254)
            {
                const MirrorClaim claim = register_mirror(entry);
                if (claim == MirrorClaim::Retry)
                    return !keep_retrying(entry);
                if (claim == MirrorClaim::Drop)
                    return true;
                return online_mirror(entry);
            }

            // Avatars skip the online cap: one per peer, queued behind every NPC of
            // the bulk, and each PLAYER_STATE before it exists is dropped.
            const MirrorClaim claim = claim_host_id(entry);
            if (claim == MirrorClaim::Retry)
                return !keep_retrying(entry);
            if (claim != MirrorClaim::Adopted)
                return true;
            if (!slots_ready(entry))
                return false;

            CSE_Abstract* se = create_mirror_cse(entry, a);
            if (!se)
                return true;
            const u16 cid = static_cast<u16>(se->ID);

            // The bulk sender is always the host, so the owner comes from owner_netid.
            const u64 owner = entry.owner_netid != 0 ? entry.owner_netid : inbound_source_netid;
            on_player_dummy(owner, entry.host_id, cid);
            Msg("[xrRazom][Client] PlayerDummySpawn: owner_netid=%llu host=%u → client=%u sec=%s",
                owner, entry.host_id, cid, entry.section.c_str());

            // After registration, so the first net_Spawn is already gated.
            if (auto* dyn = smart_cast<CSE_ALifeDynamicObject*>(se))
            {
                a->switch_online(dyn);
                dyn->can_switch_offline(false);
                dyn->can_switch_online(false);
            }

            push_mirror_setup(entry, cid, inbound_source_netid);

            Msg("[xrRazom][Client] MirrorSpawn: host=%u → client=%u sec=%s",
                entry.host_id, cid, entry.section.c_str());
            return true;
        });

    m_pending_spawns.erase(it, m_pending_spawns.end());
}

bool MirrorRegistry::holds_entity(const PendingMirrorSpawn& entry) const
{
    if (entry.host_id >= 0xFFFFu || !is_mirror_or_corpse(u16(entry.host_id)))
        return false;
    const CSE_Abstract* se = xrr_server_entity(u16(entry.host_id));
    if (!se || 0 != xr_strcmp(se->s_name.c_str(), entry.section.c_str()))
        return false;

    // Every avatar shares one section.
    if (entry.planner_state == 254 && entry.owner_netid != 0)
    {
        XrrNetManager* mgr = XrrNetManager::get();
        return mgr && mgr->dummies().peer_netid(entry.host_id) == entry.owner_netid;
    }
    return true;
}

// One eviction step per call; whatever it frees is re-probed before the adopt.
MirrorClaim MirrorRegistry::claim_host_id(const PendingMirrorSpawn& entry)
{
    pcstr sec = entry.section.c_str();
    if (entry.host_id >= 0xFFFFu)
    {
        Msg("![xrRazom][idspace] mirror claim refused: host=%u sec=%s — not a valid id, entry dropped",
            entry.host_id, sec);
        return MirrorClaim::Drop;
    }

    xrServer* srv = g_pGameLevel ? Level().Server : nullptr;
    if (!srv)
        return MirrorClaim::Retry;

    const u16 id = u16(entry.host_id);
    if (is_mirror_or_corpse(id))
    {
        if (holds_entity(entry))
            return MirrorClaim::Present;
        // The host releases an id before re-minting it, so a different
        // registered entity here is a release this peer missed.
        const CSE_Abstract* stale = xrr_server_entity(id);
        Msg("![xrRazom][idspace] mirror stale teardown: host=%u sec=%s — registered %s torn down",
            entry.host_id, sec, stale ? stale->s_name.c_str() : "(no entity)");
        teardown_registered(id);
    }
    else if (!srv->xrr_id_is_free(id))
    {
        CSE_Abstract* occ = xrr_server_entity(id);
        if (xrr_is_own_actor_or_item(id, occ))
        {
            Msg("![xrRazom][idspace] mirror claim refused: host=%u sec=%s — id holds this peer's own "
                "%s (parent %u), entry dropped", entry.host_id, sec,
                occ ? occ->s_name.c_str() : "actor", occ ? u32(occ->ID_Parent) : 0u);
            return MirrorClaim::Drop;
        }
        if (occ)
        {
            if (!xrr_release_in_flight(id))
                Msg("![xrRazom][idspace] mirror squatter evict: host=%u sec=%s — local %s (parent %u)",
                    entry.host_id, sec, occ->s_name.c_str(), u32(occ->ID_Parent));
            if (!xrr_release_squatter(id, sec, "mirror"))
            {
                Msg("![xrRazom][idspace] mirror claim refused: host=%u sec=%s — occupant %s kept, entry dropped",
                    entry.host_id, sec, occ->s_name.c_str());
                return MirrorClaim::Drop;
            }
        }
        else if (xrr::idspace::peer_pool_holds(id))
        {
            Msg("![xrRazom][idspace] mirror pool withdraw: host=%u sec=%s — id was in this peer's lease pool",
                entry.host_id, sec);
            xrr::idspace::peer_pool_withdraw(id);
        }
    }

    // The probe is mandatory: spawn_item's PerformIDgen on a taken id is an R_ASSERT CTD.
    if (!srv->xrr_id_is_free(id))
        return MirrorClaim::Retry;

    return xrr_adopt_host_id(entry.host_id, sec) == id ? MirrorClaim::Adopted : MirrorClaim::Retry;
}

CSE_Abstract* MirrorRegistry::create_mirror_cse(const PendingMirrorSpawn& entry, CALifeSimulator* a)
{
    CSE_Abstract* se = a->spawn_item(entry.section.c_str(), entry.pos, entry.lvid, entry.gvid,
                                     u16(-1), true, u16(entry.host_id));
    if (!se)
    {
        Msg("![xrRazom][Client] MirrorSpawn failed: host=%u sec=%s", entry.host_id, entry.section.c_str());
        return nullptr;
    }

    // spawn_item zeroes the angle, and a mirror whose UpdateCL never runs
    // keeps it. The CSE stores the negated rotateY yaw (net_Spawn negates
    // o_torso.yaw back).
    se->o_Angle.y = -entry.yaw;
    if (auto* cr = smart_cast<CSE_ALifeCreatureAbstract*>(se))
        cr->o_torso.yaw = -entry.yaw;

    // Never saved: flCanSave on the parentless mirror also excludes its
    // child subtree. Set after spawn_item so only the save path sees it.
    if (auto* ao = smart_cast<CSE_ALifeObject*>(se))
        ao->m_flags.set(CSE_ALifeObject::flCanSave, FALSE);

    if (!entry.visual.empty())
    {
        if (auto* visual = smart_cast<CSE_Visual*>(se))
            visual->set_visual(entry.visual.c_str());
    }

    // Both fields: CInventoryOwner::load re-translates m_character_name_str
    // during net_Spawn, clobbering a display-name-only write.
    if (!entry.char_name.empty())
    {
        if (auto* trader = smart_cast<CSE_ALifeTraderAbstract*>(se))
        {
            trader->m_character_name_str = entry.char_name;
            trader->m_character_name     = TranslateName(entry.char_name.c_str());
        }
    }

    // The host's live community: the section profile's goes stale once the host
    // changes the faction, and CharacterInfo().Init falls back to it only while
    // the index is unset. Dummies send "".
    if (!entry.community.empty())
    {
        CHARACTER_COMMUNITY community;
        community.set(entry.community.c_str());
        if (community.index() >= 0)
        {
            if (auto* trader = smart_cast<CSE_ALifeTraderAbstract*>(se))
                trader->m_community_index = community.index();
            if (auto* creature = smart_cast<CSE_ALifeCreatureAbstract*>(se))
                creature->s_team = community.team();
        }
    }
    return se;
}

MirrorClaim MirrorRegistry::register_mirror(const PendingMirrorSpawn& entry)
{
    CALifeSimulator* a = const_cast<CALifeSimulator*>(ai().get_alife());
    if (!a)
        return MirrorClaim::Retry;

    const MirrorClaim claim = claim_host_id(entry);
    if (claim != MirrorClaim::Adopted)
        return claim;

    CSE_Abstract* se = create_mirror_cse(entry, a);
    if (!se)
        return MirrorClaim::Drop;

    add(u16(se->ID));
    m_never_onlined.insert(u16(se->ID));
    set_script_anim(u16(se->ID), entry.script_anim.c_str(), entry.script_anim_flags);

    // Mirrors are exempt from the peer's creature online block, so this flag
    // alone keeps a-life from onlining it before the drain does.
    if (auto* dyn = smart_cast<CSE_ALifeDynamicObject*>(se))
        dyn->can_switch_online(false);
    return MirrorClaim::Adopted;
}

struct XrrCreatureRow
{
    u16           id = 0;
    XrrStrView    spawn{};
    XrrStrView    update{};
    xr_vector<u8> blob;
};

namespace
{
    struct RowHeader { string128 section; u16 id = u16(-1); u16 parent = u16(-1); };

    // Spawn_Read rewinds the spawn packet itself; the header is read only to look.
    bool load_row(const XrrCreatureRow& r, NET_Packet& spawn, NET_Packet& update, RowHeader& h)
    {
        if (!r.spawn.len || r.spawn.len > sizeof(spawn.B.data) || r.update.len > sizeof(update.B.data))
            return false;
        spawn.B.count = r.spawn.len;
        std::memcpy(spawn.B.data, r.spawn.ptr, r.spawn.len);
        update.B.count = r.update.len;
        std::memcpy(update.B.data, r.update.ptr, r.update.len);

        u16 type;
        spawn.r_begin(type);
        if (type != M_SPAWN) return false;
        spawn.r_stringZ(h.section);
        string256 name_replace;
        spawn.r_stringZ(name_replace);
        u8 b;
        spawn.r_u8(b);
        spawn.r_u8(b);
        Fvector v;
        spawn.r_vec3(v);
        spawn.r_vec3(v);
        u16 respawn;
        spawn.r_u16(respawn);
        spawn.r_u16(h.id);
        spawn.r_u16(h.parent);

        update.r_begin(type);
        return type == M_UPDATE;
    }

    CSE_ALifeDynamicObject* create_from_row(const XrrCreatureRow& r)
    {
        NET_Packet spawn, update;
        RowHeader h;
        if (!load_row(r, spawn, update, h)) return nullptr;
        CSE_Abstract* se = F_entity_Create(h.section);
        auto* dyn = smart_cast<CSE_ALifeDynamicObject*>(se);
        if (!dyn)
        {
            if (se) F_entity_Destroy(se);
            return nullptr;
        }
        dyn->Spawn_Read(spawn);
        dyn->UPDATE_Read(update);
        return dyn;
    }

    // Same section and parent, or the registry would hold a different object.
    bool read_row_in_place(const XrrCreatureRow& r, CSE_ALifeDynamicObject* se)
    {
        NET_Packet spawn, update;
        RowHeader h;
        if (!load_row(r, spawn, update, h) || xr_strcmp(h.section, se->s_name.c_str())
            || h.id != se->ID || h.parent != se->ID_Parent)
            return false;
        // The story registry and the graph registry index these.
        const ALife::_STORY_ID story = se->m_story_id;
        const GameGraph::_GRAPH_ID graph = se->m_tGraphID;
        se->Spawn_Read(spawn);
        se->UPDATE_Read(update);
        se->m_story_id  = story;
        se->m_tGraphID  = graph;
        return true;
    }

    void destroy_unregistered(CSE_ALifeDynamicObject* se)
    {
        CSE_Abstract* abs = se;
        F_entity_Destroy(abs);
    }

    void store_row_blob(u16 id, const xr_vector<u8>& blob)
    {
        if (blob.empty()) return;
        XrrReader br(blob.data(), blob.size());
        xrr_read_item_se_data(br, id);
    }

    bool on_this_level(GameGraph::_GRAPH_ID gvid)
    {
        const CGameGraph& gg = ai().game_graph();
        return gg.valid_vertex_id(gvid) && gg.vertex(gvid)->level_id() == ai().level_graph().level_id();
    }

    constexpr u32 ROW_DROP_LINES = 32;
    u32 s_row_drop_lines = 0;
}

void MirrorRegistry::adopt_row(CSE_ALifeDynamicObject* se)
{
    se->m_flags.set(CSE_ALifeObject::flCanSave, FALSE);
    se->can_switch_online(false);
    if (auto* mon = smart_cast<CSE_ALifeMonsterAbstract*>(se))
        mon->m_smart_terrain_id = 0xffff;

    const u16 id = static_cast<u16>(se->ID);
    m_from_rows.insert(id);
    const auto* cr = smart_cast<CSE_ALifeCreatureAbstract*>(se);
    if (cr && !cr->g_Alive())
        m_corpse_ids.insert(id);
    else
    {
        add(id);
        m_never_onlined.insert(id);
    }
}

pcstr MirrorRegistry::register_row(CALifeSimulator* a, CSE_ALifeDynamicObject* obj, bool root)
{
    xrServer* srv = g_pGameLevel ? Level().Server : nullptr;
    if (!srv) return "no server";

    const u16 id = static_cast<u16>(obj->ID);
    if (!srv->xrr_id_is_free(id))
    {
        CSE_Abstract* occ = xrr_server_entity(id);
        if (occ)
        {
            if (xrr_is_own_actor_or_item(id, occ)) return "the id holds this peer's own";
            if (!xrr_release_squatter(id, obj->s_name.c_str(), "creature row")) return "the occupant is kept";
        }
        else if (xrr::idspace::peer_pool_holds(id))
            xrr::idspace::peer_pool_withdraw(id);
    }
    // Also destroys a stray client object an online release left at the id.
    if (xrr_adopt_host_id(id, obj->s_name.c_str()) != id) return "the occupant is still releasing";

    const CALifeSimulator* ca = a;
    if (obj->m_story_id != INVALID_STORY_ID && ca->story_objects().object(obj->m_story_id, true))
    {
        Msg("![xrRazom][rows] creature row id=%u sec=%s: story id %u already held here — registered without it",
            u32(id), obj->s_name.c_str(), u32(obj->m_story_id));
        obj->m_story_id = INVALID_STORY_ID;
    }

    if (root)
        adopt_row(obj);
    srv->PerformIDgen(id);
    a->register_object(obj, true);
    obj->m_bALifeControl = true;
    return nullptr;
}

XrrRowsApply MirrorRegistry::apply_creature_rows(XrrReader& rd, PendingMirrorSpawn& out)
{
    const u16 n = rd.r_u16();
    // A row is at least 7 bytes: a garbage count must not size the allocation.
    if (!n || n > rd.remaining() / 7) return XrrRowsApply::Malformed;
    xr_vector<XrrCreatureRow> rows(n);
    for (XrrCreatureRow& r : rows)
    {
        r.id     = rd.r_u16();
        r.spawn  = rd.r_str_raw(rd.r_u16());
        r.update = rd.r_str_raw(rd.r_u16());
        if (!xrr_read_se_blob_field(rd, r.blob)) return XrrRowsApply::Malformed;
    }
    if (!out.read_tail(rd)) return XrrRowsApply::Malformed;

    const CALifeSimulator* ca = ai().get_alife();
    if (!ca || !g_pGameLevel)
    {
        Msg("![xrRazom][rows] creature row id=%u arrived with no a-life — dropped", u32(rows[0].id));
        return XrrRowsApply::Skip;
    }
    CALifeSimulator* a = const_cast<CALifeSimulator*>(ca);

    CSE_ALifeDynamicObject* root = create_from_row(rows[0]);
    if (!root)
    {
        Msg("![xrRazom][rows] creature row id=%u unreadable — dropped", u32(rows[0].id));
        return XrrRowsApply::Skip;
    }

    const u16 id = static_cast<u16>(root->ID);
    const auto* cr = smart_cast<CSE_ALifeCreatureAbstract*>(root);
    const bool alive = !cr || cr->g_Alive();
    out.host_id       = id;
    out.section       = root->s_name.c_str();
    out.pos           = root->o_Position;
    out.gvid          = root->m_tGraphID;
    out.lvid          = root->m_tNodeID;
    out.alive         = alive ? 1 : 0;
    out.planner_state = XRR_PLANNER_NPC;
    // For the create path, when the row cannot be registered.
    if (auto* vis = smart_cast<CSE_Visual*>(root))
        out.visual = vis->get_visual();
    if (auto* trader = smart_cast<CSE_ALifeTraderAbstract*>(root))
    {
        out.char_name = trader->m_character_name_str.c_str();
        if (trader->m_community_index >= 0)
            out.community = *CHARACTER_COMMUNITY::IndexToId(trader->m_community_index);
    }

    if (!on_this_level(root->m_tGraphID))
    {
        Msg("![xrRazom][rows] creature row id=%u sec=%s is on another level — dropped", u32(id), out.section.c_str());
        destroy_unregistered(root);
        return XrrRowsApply::Skip;
    }

    // Kept offline since its last online here: refresh it in place.
    if (auto* rec = smart_cast<CSE_ALifeDynamicObject*>(ca->objects().object(id, true)))
    {
        if (is_mirror_or_corpse(id))
        {
            // A record whose story id clashed here was registered without it. A name
            // is no identity: mods rename NPCs.
            const bool same = rec->s_name == root->s_name
                           && (rec->m_story_id == root->m_story_id || rec->m_story_id == INVALID_STORY_ID)
                           && !(is_corpse(id) && alive);
            if (same)
            {
                destroy_unregistered(root);
                if (!rec->m_bOnline)
                    refresh_from_rows(a, rec, rows, alive);
                return XrrRowsApply::Enqueue;
            }
            Msg("![xrRazom][rows] creature row id=%u sec=%s: the record here is another creature (%s) — torn down",
                u32(id), out.section.c_str(), rec->s_name.c_str());
            teardown_registered(id);
        }
    }

    if (pcstr why = register_row(a, root, /*root*/ true))
    {
        Msg("![xrRazom][rows] creature row id=%u sec=%s not registered — %s; it mirrors through the create path",
            u32(id), out.section.c_str(), why);
        destroy_unregistered(root);
        return XrrRowsApply::Enqueue;
    }

    xr_set<u16> kept;
    kept.insert(id);
    u32 children = 0, dropped = 0;
    for (size_t i = 1; i < rows.size(); ++i)
    {
        CSE_ALifeDynamicObject* child = create_from_row(rows[i]);
        pcstr why = !child ? "unreadable"
                  : !kept.count(static_cast<u16>(child->ID_Parent)) ? "parent not registered"
                  : register_row(a, child, /*root*/ false);
        if (why)
        {
            if (s_row_drop_lines++ < ROW_DROP_LINES)
                Msg("![xrRazom][rows] creature %u: child row id=%u %s not registered — %s", u32(id),
                    u32(rows[i].id), child ? child->s_name.c_str() : "?", why);
            if (child) destroy_unregistered(child);
            ++dropped;
            continue;
        }
        kept.insert(static_cast<u16>(child->ID));
        store_row_blob(static_cast<u16>(child->ID), rows[i].blob);
        ++children;
    }
    Msg("[xrRazom][rows] creature created: id=%u sec=%s %s, %u children (%u dropped)",
        u32(id), out.section.c_str(), alive ? "alive" : "dead", children, dropped);
    return XrrRowsApply::Enqueue;
}

void MirrorRegistry::refresh_from_rows(CALifeSimulator* a, CSE_ALifeDynamicObject* rec,
                                       const xr_vector<XrrCreatureRow>& rows, bool alive)
{
    const u16 id = static_cast<u16>(rec->ID);
    // The vertex stays the registry's; reonline_mirror teleports to the row's pose.
    if (!read_row_in_place(rows[0], rec))
    {
        Msg("![xrRazom][rows] creature %u: row unreadable onto its record — kept as it was", u32(id));
        return;
    }
    rec->m_flags.set(CSE_ALifeObject::flCanSave, FALSE);
    rec->can_switch_online(false);
    if (auto* mon = smart_cast<CSE_ALifeMonsterAbstract*>(rec))
        mon->m_smart_terrain_id = 0xffff;

    xr_map<u16, const XrrCreatureRow*> wanted;
    for (size_t i = 1; i < rows.size(); ++i)
        wanted[rows[i].id] = &rows[i];

    const CALifeSimulator* ca = a;
    u32 kept_n = 0, released = 0, registered = 0, dropped = 0;
    xr_set<u16> present;
    present.insert(id);
    const xr_vector<ALife::_OBJECT_ID> had = rec->children;
    for (const ALife::_OBJECT_ID c : had)
    {
        auto* child = smart_cast<CSE_ALifeDynamicObject*>(ca->objects().object(c, true));
        const auto it = wanted.find(static_cast<u16>(c));
        if (child && it != wanted.end() && read_row_in_place(*it->second, child))
        {
            present.insert(static_cast<u16>(c));
            store_row_blob(static_cast<u16>(c), it->second->blob);
            ++kept_n;
            continue;
        }
        // The record is offline, so this release is synchronous.
        xrr_release_entity(static_cast<u16>(c));
        ++released;
    }
    for (size_t i = 1; i < rows.size(); ++i)
    {
        if (present.count(rows[i].id)) continue;
        CSE_ALifeDynamicObject* child = create_from_row(rows[i]);
        pcstr why = !child ? "unreadable"
                  : !present.count(static_cast<u16>(child->ID_Parent)) ? "parent not registered"
                  : register_row(a, child, /*root*/ false);
        if (why)
        {
            if (s_row_drop_lines++ < ROW_DROP_LINES)
                Msg("![xrRazom][rows] creature %u: child row id=%u %s not registered — %s", u32(id),
                    u32(rows[i].id), child ? child->s_name.c_str() : "?", why);
            if (child) destroy_unregistered(child);
            ++dropped;
            continue;
        }
        present.insert(static_cast<u16>(child->ID));
        store_row_blob(static_cast<u16>(child->ID), rows[i].blob);
        ++registered;
    }

    if (!alive && is_mirror(id))
        move_to_dead(id);

    Msg("[xrRazom][rows] creature refreshed: id=%u sec=%s %s, children kept=%u registered=%u released=%u dropped=%u",
        u32(id), rec->s_name.c_str(), alive ? "alive" : "dead", kept_n, registered, released, dropped);
}

void MirrorRegistry::push_mirror_setup(const PendingMirrorSpawn& entry, u16 cid, u64 inbound_netid)
{
    PendingMirrorSetup setup;
    setup.client_id     = cid;
    setup.weap_slot     = entry.weap_slot;
    setup.weap_sec      = entry.weap_sec;
    setup.body_state    = entry.body_state;
    setup.mental_state  = entry.mental_state;
    setup.movement_type = entry.movement_type;
    setup.flags         = entry.flags;
    setup.planner_state = entry.planner_state;
    setup.invulnerable  = entry.invulnerable;
    setup.alive         = entry.alive;
    if (entry.planner_state == 254)
        setup.netid = entry.owner_netid != 0 ? entry.owner_netid : inbound_netid;

    // Newest wins: a stale setup must not replay pre-offline state over a re-online.
    for (auto& s : m_pending_setups)
        if (s.client_id == cid)
        {
            s = std::move(setup);
            return;
        }
    m_pending_setups.push_back(std::move(setup));
}

bool MirrorRegistry::reonline_mirror(const PendingMirrorSpawn& entry, CALifeSimulator* a,
                                     u64 inbound_netid)
{
    const u16 cid = u16(entry.host_id);
    auto* dyn = smart_cast<CSE_ALifeDynamicObject*>(
        static_cast<const CALifeSimulator*>(a)->objects().object(cid, true));
    if (!dyn) return false;

    set_script_anim(cid, entry.script_anim.c_str(), entry.script_anim_flags);

    dyn->can_switch_online(true);   // cleared on the host's offline edge and by register_mirror

    if (dyn->m_bOnline)
        return false;

    const bool first = m_never_onlined.count(cid) != 0;

    // add_online requires the entity on the level being played; onlining a foreign
    // level's vertex would corrupt this level's registries.
    const CGameGraph& gg = ai().game_graph();
    if (!gg.valid_vertex_id(entry.gvid)
        || gg.vertex(entry.gvid)->level_id() != ai().level_graph().level_id())
    {
        dyn->can_switch_online(false);
        Msg("![xrRazom][Client] %s: host=%u gvid=%u not on this level — left offline",
            first ? "MirrorSpawn" : "MirrorReOnline", entry.host_id, entry.gvid);
        return false;
    }

    // Not a field write: the graph registry buckets by m_tGraphID. Also undoes the
    // peer's own offline a-life drift while the mirror was held.
    a->teleport_object(cid, entry.gvid, entry.lvid, entry.pos);
    // The CSE stores the negated body yaw, as create_mirror_cse writes it.
    dyn->o_Angle.y = -entry.yaw;
    if (auto* cr = smart_cast<CSE_ALifeCreatureAbstract*>(dyn))
        cr->o_torso.yaw = -entry.yaw;

    a->switch_online(dyn);
    // Only the host's offline edge takes it offline again.
    dyn->can_switch_offline(false);
    m_never_onlined.erase(cid);

    // A setup push into a corpse would re-mint into the corpse reconcile's loadout.
    if (!is_corpse(cid))
        push_mirror_setup(entry, cid, inbound_netid);

    if (first)
        Msg("[xrRazom][Client] MirrorSpawn: host=%u → client=%u sec=%s",
            entry.host_id, cid, entry.section.c_str());
    else
    {
        ++xrr_stats().mir_reon;
        Msg("[xrRazom][Client] MirrorReOnline: host=%u sec=%s", entry.host_id, entry.section.c_str());
    }
    return true;
}

void MirrorRegistry::drain_pending_mirror_setups()
{
    if (!g_pGameLevel || m_pending_setups.empty()) return;

    CALifeSimulator* a = const_cast<CALifeSimulator*>(ai().get_alife());
    if (!a) return;

    auto it = std::remove_if(m_pending_setups.begin(), m_pending_setups.end(),
        [this, a](PendingMirrorSetup& entry)
        {
            // No timeout: the state is sent once and unrecoverable.
            CObject* obj = Level().Objects.net_Find(entry.client_id);
            if (!obj)
                return false;

            if (smart_cast<CAI_Crow*>(obj))
            {
                if (entry.alive == 0)
                {
                    if (CEntity* ent = smart_cast<CEntity*>(obj))
                    {
                        if (ent->g_Alive())
                        {
                            move_to_dead(entry.client_id);
                            ent->Die(ent);
                            Msg("[xrRazom][Client] MirrorSetup crow corpse: id=%u",
                                entry.client_id);
                        }
                    }
                }
                Msg("[xrRazom][Client] MirrorSetup crow done: client=%u", entry.client_id);
                return true;
            }

            // Dummies only: drop a weapon from an early PLAYER_EQUIPPED so the equip
            // below re-applies. An NPC mirror's weapon is its inventory snapshot's.
            if (entry.planner_state == 254)
                release_weapon(entry.client_id);

            // Fresher than the spawn entry: when present it supplies the equip.
            const DeferredPlayerEquipped* deferred =
                (entry.planner_state == 254 && entry.netid != 0)
                    ? take_deferred_equipped(entry.netid) : nullptr;

            if (!entry.weap_sec.empty() && entry.weap_slot > 0 && !deferred)
                ensure_weapon(entry.client_id, entry.weap_slot, entry.weap_sec.c_str());

            CAI_Stalker* st = smart_cast<CAI_Stalker*>(obj);
            if (st)
            {
                using namespace MonsterSpace;

                EBodyState body = (entry.body_state == u8(eBodyStateCrouch))
                                ? eBodyStateCrouch : eBodyStateStand;

                // Walk=0, Run=1, Stand=2 — NOT a vtier; do not remap.
                EMovementType mtype = static_cast<EMovementType>(entry.movement_type);
                if (mtype != eMovementTypeWalk && mtype != eMovementTypeRun
                    && mtype != eMovementTypeStand)
                    mtype = eMovementTypeStand;

                EMentalState mental = static_cast<EMentalState>(entry.mental_state);
                if (mental != eMentalStateDanger && mental != eMentalStateFree
                    && mental != eMentalStatePanic)
                    mental = eMentalStateFree;

                // Seed the dedup caches so AI_FLAGS doesn't re-issue these. From the
                // next frame UpdateCL derives movement_type from velocity.
                st->movement().set_body_state(body);
                m_last_body_state[entry.client_id] = static_cast<u8>(body);
                st->movement().set_movement_type(mtype);

                // Free+Crouch is an invalid combination.
                if (!(mental == eMentalStateFree && body == eBodyStateCrouch))
                {
                    st->movement().set_mental_state(mental);
                    m_last_mental_state[entry.client_id] = static_cast<u8>(mental);
                }

                if (entry.planner_state != u8(-1) && entry.planner_state != 254)
                    st->animation().set_mirror_planner_state(static_cast<u32>(entry.planner_state));

                // A dummy's health is the sender's; local damage would fork it. The
                // _direct setter, because invulnerable() refuses writes on mirrors.
                if (entry.planner_state == 254)
                    st->set_invulnerable_direct(true);

                if (entry.planner_state != 254 && entry.invulnerable)
                    st->set_invulnerable_direct(true);
            }

            // Idle override until the first state bulk, so local AI never animates it.
            if (auto* bm = smart_cast<CBaseMonster*>(obj))
            {
                bm->xrr_mirror_anim = true;
                bm->anim().set_override_animation(eAnimStandIdle);

                u8 vis_bits = entry.flags & (FLAG_MONSTER_VIS_PARTIAL | FLAG_MONSTER_VIS_NONE);
                if (vis_bits)
                {
                    if (auto* bs = smart_cast<CAI_Bloodsucker*>(bm))
                    {
                        if (vis_bits & FLAG_MONSTER_VIS_NONE)
                            bs->force_visibility_state(CAI_Bloodsucker::no_visibility);
                        else if (vis_bits & FLAG_MONSTER_VIS_PARTIAL)
                            bs->force_visibility_state(CAI_Bloodsucker::partial_visibility);
                    }
                }

                if (smart_cast<CPsyDogPhantom*>(bm))
                {
                    obj->setVisible(TRUE);
                    obj->setEnabled(TRUE);
                    obj->spatial_move();
                }
            }

            // Corpse-on-join: no NPC_DIED will come for a death that preceded the join.
            if (entry.alive == 0 && entry.planner_state != 254)
            {
                if (CEntityAlive* ea = smart_cast<CEntityAlive*>(obj))
                {
                    if (ea->g_Alive())
                    {
                        // Before Die, so xrr_on_entity_die doesn't echo PEER_NPC_KILLED.
                        move_to_dead(entry.client_id);
                        ea->Die(ea);
                        Msg("[xrRazom][Client] MirrorSetup corpse: id=%u",
                            entry.client_id);
                    }
                }
            }

            if (deferred)
            {
                if (CXrrPeerAvatar* av = smart_cast<CXrrPeerAvatar*>(obj))
                    av->apply_equipped(deferred->visual.c_str(),
                                       deferred->weapon_sec.c_str(),
                                       deferred->active_slot,
                                       deferred->addon_state,
                                       deferred->fire_mode,
                                       deferred->gl_mode,
                                       deferred->detector_sec.c_str(),
                                       deferred->lights,
                                       deferred->weapon_item_id,
                                       deferred->outfit_item_id,
                                       deferred->helmet_item_id,
                                       deferred->torch_item_id);
                else
                    Msg("![xrRazom][Client] deferred PLAYER_EQUIPPED: client=%u is not an avatar — dropped",
                        entry.client_id);
                m_deferred_equipped.erase(entry.netid);
            }

            // DISGUISE_MIRROR usually lands before the avatar exists, so only the
            // netid-keyed copy was set; apply it now that net_Find resolves.
            if (entry.planner_state == 254 && entry.netid != 0)
            {
                if (XrrNetManager* mgr = XrrNetManager::get())
                {
                    const xr_string comm = mgr->dummies().community(entry.netid);
                    if (!comm.empty())
                        xrr_apply_disguise_community(entry.client_id, comm.c_str());
                }
            }

            apply_actor_goodwill(entry.client_id);

            return true;
        });

    m_pending_setups.erase(it, m_pending_setups.end());
}

void MirrorRegistry::defer_player_equipped(u64 sender_netid, pcstr visual, pcstr weapon_sec,
                                           u8 active_slot, u8 lights,
                                           pcstr detector, u8 addon_state, u8 fire_mode, u8 gl_mode,
                                           u16 weapon_item_id, u16 outfit_item_id, u16 helmet_item_id,
                                           u16 torch_item_id)
{
    DeferredPlayerEquipped d;
    d.visual       = visual ? visual : "";
    d.weapon_sec   = weapon_sec ? weapon_sec : "";
    d.active_slot  = active_slot;
    d.lights       = lights;
    d.detector_sec = detector ? detector : "";
    d.addon_state  = addon_state;
    d.fire_mode    = fire_mode;
    d.gl_mode      = gl_mode;
    d.weapon_item_id = weapon_item_id;
    d.outfit_item_id = outfit_item_id;
    d.helmet_item_id = helmet_item_id;
    d.torch_item_id  = torch_item_id;
    m_deferred_equipped[sender_netid] = std::move(d);
    Msg("[xrRazom][Client] defer_player_equipped: netid=%llu visual=%s weapon=%s torch=%u lights=%u",
        sender_netid, visual ? visual : "", weapon_sec ? weapon_sec : "",
        (unsigned)torch_item_id, (unsigned)lights);
}

const DeferredPlayerEquipped* MirrorRegistry::take_deferred_equipped(u64 netid)
{
    auto it = m_deferred_equipped.find(netid);
    if (it == m_deferred_equipped.end()) return nullptr;
    return &it->second;
}

void MirrorRegistry::drain_pending_grenades()
{
    if (!g_pGameLevel || m_pending_grenades.empty()) return;

    CALifeSimulator* a = const_cast<CALifeSimulator*>(ai().get_alife());
    if (!a) return;

    auto it = std::remove_if(m_pending_grenades.begin(), m_pending_grenades.end(),
        [this, a](PendingPeerGrenade& e)
        {
            // Peers only (the host pre-fills entity_id). On an adopt refusal a bolt
            // is skipped, since an unnamed lootable bolt is worse than none; a
            // grenade flies at a fresh id, its damage being host-authoritative.
            if (e.entity_id == 0)
            {
                const u16 adopt = e.host_grenade_id != 0
                    ? xrr_adopt_host_id(e.host_grenade_id, e.section.c_str())
                    : u16(-1);
                if (e.host_grenade_id != 0 && adopt == u16(-1))
                {
                    // An unreadable section reads as a bolt — the safe half.
                    pcstr cls = pSettings->section_exist(e.section.c_str())
                             && pSettings->line_exist(e.section.c_str(), "class")
                              ? pSettings->r_string(e.section.c_str(), "class") : nullptr;
                    const bool is_bolt = !cls || strstr(cls, "II_BOLT") != nullptr;
                    Msg("![xrRazom][grenade] adopt of host id %u (%s) failed — %s",
                        e.host_grenade_id, e.section.c_str(),
                        is_bolt ? "spawn skipped"
                                : "flying it at a fresh local id (no host physics)");
                    if (is_bolt)
                        return true;
                }
                CSE_Abstract* se = a->spawn_item(e.section.c_str(), e.pos, e.lvid, e.gvid, u16(-1), true, adopt);
                if (!se)
                {
                    Msg("![xrRazom] PeerGrenade spawn failed: sec=%s", e.section.c_str());
                    return true;
                }
                e.entity_id = se->ID;
                e.deadline_ms = Device.dwTimeGlobal + 500u;
                if (auto* ao = smart_cast<CSE_ALifeObject*>(se))
                    ao->m_flags.set(CSE_ALifeObject::flCanSave, FALSE);
                return false;
            }

            CObject* obj = Level().Objects.net_Find(e.entity_id);
            if (!obj)
            {
                if (Device.dwTimeGlobal > e.deadline_ms)
                {
                    Msg("![xrRazom] PeerGrenade timeout: entity=%u sec=%s", e.entity_id, e.section.c_str());
                    return true;
                }
                return false;
            }

            CMissile* missile = smart_cast<CMissile*>(obj);
            if (missile)
            {
                missile->peer_activate_throw(e.pos, e.vel, e.initiator_id);
                // Else Initiator() is the grenade itself and Explode's mirror gate
                // stops suppressing the local damage.
                if (CExplosive* explosive = smart_cast<CExplosive*>(obj))
                    explosive->SetInitiator(e.initiator_id);

                XrrNetManager* mgr = XrrNetManager::get();

                if (e.host_grenade_id != 0 && e.entity_id == u16(e.host_grenade_id)
                    && mgr && !mgr->is_host())
                {
                    // Seeding Disable()s the body so host snapshots drive it, not
                    // local ODE. Never for a fresh-id fallback: nothing would drive it.
                    CPhysicsShellHolder* psh =
                        smart_cast<CGameObject*>(obj)->cast_physics_shell_holder();
                    if (psh && psh->PPhysicsShell() && psh->PPhysicsShell()->isActive())
                        mgr->phys_broadcast().seed_kinematic(e.entity_id, psh->PPhysicsShell());
                }
                else if (mgr && mgr->is_host())
                {
                    // Only once the CObject exists, or on_host_tick erases the mark.
                    mgr->phys_broadcast().mark_interesting(e.entity_id);
                }
            }
            return true;
        });

    m_pending_grenades.erase(it, m_pending_grenades.end());
}
