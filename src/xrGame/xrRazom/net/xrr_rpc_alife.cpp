#include "stdafx.h"
#include "pch_script.h"
#include "../core/xrr_lua_call.h"
#include "xrr_net_rpc.h"
#include "xrr_net_manager.h"
#include "../core/xrr_buf.h"
#include "../mirror/xrr_mirror_apply.h"
#include "../mirror/xrr_mirror_registry.h"
#include "../sync/xrr_world_items.h"
#include "../sync/xrr_world_objects.h"
#include "../sync/xrr_artifact_sync.h"
#include "../sync/xrr_entity_release.h"
#include "../sync/xrr_sync_uid.h"   // xrr_host_id_for_uid (PEER_NPC_KILLED resolve)
#include "Level.h"
#include "ai/stalker/ai_stalker.h"
#include "ai_object_location.h"
#include "entity_alive.h"
#include "CustomMonster.h"
#include "ai_space.h"
#include "alife_simulator.h"
#include "alife_object_registry.h"
#include "xrServer_Objects_ALife_Monsters.h"   // CSE_ALifeCreatureAbstract::set_health (dead-on-offline)

void xrr_handle_peer_npc_hit(XrrReader& rd);
void xrr_handle_peer_actor_hit(XrrReader& rd);

// ── ALife / NPC mirror handlers ───────────────────────────────────────────────

static void read_mirror_spawn_entry(XrrReader& rd, PendingMirrorSpawn& e)
{
    e.host_id = rd.r_u32();
    e.sync_uid = rd.r_u32();      // never-recycled identity (keys the mirror map)
    XrrStrView sec = rd.r_str();  e.section.assign(sec.ptr, sec.len);
    e.x = rd.r_f32(); e.y = rd.r_f32(); e.z = rd.r_f32();
    e.yaw = rd.r_f32();
    e.gvid = rd.r_u16();
    e.lvid = rd.r_u32();
    e.alive = rd.r_u8();
    XrrStrView weap = rd.r_str();  e.weap_sec.assign(weap.ptr, weap.len);
    e.weap_slot = rd.r_u8();
    XrrStrView vis = rd.r_str();   e.visual.assign(vis.ptr, vis.len);
    XrrStrView chr = rd.r_str();   e.char_name.assign(chr.ptr, chr.len);
    e.body_state    = rd.r_u8();
    e.mental_state  = rd.r_u8();
    e.movement_type = rd.r_u8();
    e.flags         = rd.r_u8();
    e.planner_state = rd.r_u8();
    e.invulnerable  = rd.r_u8();
    e.owner_netid   = rd.r_u64();
}

static void skip_mirror_spawn_entry(XrrReader& rd)
{
    rd.r_u32(); rd.r_u32(); rd.r_str();   // host_id, sync_uid, section
    rd.r_f32(); rd.r_f32(); rd.r_f32(); rd.r_f32();   // x, y, z, yaw
    rd.r_u16(); rd.r_u32(); rd.r_u8();
    rd.r_str(); rd.r_u8();
    rd.r_str(); rd.r_str();
    rd.r_u8(); rd.r_u8(); rd.r_u8(); rd.r_u8(); rd.r_u8(); rd.r_u8();
    rd.r_u64();
}

// Shared mirror teardown for the two host-authoritative despawn edges:
// ENTITY_RELEASED (true release — host also drops the uid) and ENTITY_OFFLINE
// (a-life offline — host keeps the uid for a later re-online). The peer-side action
// is identical, so both route here.
//
// Prefer the never-recycled uid: it resolves to exactly the entity the host
// despawned even if that host id was since reused for a newer mirror (the
// delayed-despawn-destroys-the-wrong-NPC bug). Fall back to the legacy host-id map
// for entities with no uid (e.g. dummies). If the mirror's join-snapshot spawn
// hasn't drained yet, flag the uid so that queued spawn is dropped rather than
// surfacing a mirror the host has already despawned.
static void xrr_teardown_mirror(u32 host_id, u32 uid, const char* tag)
{
    auto* mgr = XrrNetManager::get();
    if (!mgr || !g_pGameLevel) return;

    u16 cid = mgr->mirrors().client_id_by_uid(uid);
    const bool by_uid = (cid != u16(-1));
    if (!by_uid)
        cid = mgr->mirrors().client_id_including_dead(host_id);

    if (cid != u16(-1))
    {
        if (by_uid) mgr->mirrors().remove_by_uid(uid);  // GE_DESTROYs children + all maps
        else        mgr->mirrors().remove(host_id);
        mgr->mirrors().drop_pending_setup(cid);  // cancel setup if still pending
        xrr_release_entity(cid);                 // online → GE_DESTROY, offline → release
        Msg("[xrRazom] %s: host=%u uid=%u client=%u", tag, host_id, uid, cid);
    }
    else
    {
        // Despawn beat the mirror's queued spawn — drop the spawn when it drains
        // rather than letting an already-despawned NPC mirror appear.
        mgr->mirrors().note_pending_released(uid);
    }
}

bool xrr_dispatch_alife_msg(lua_State* L, XrrMsgType type, XrrReader& rd)
{
    switch (type)
    {
    case XrrMsgType::ALIFE_ONLINE_BULK:
    {
        u16 count           = rd.r_u16();
        u64 bulk_sender     = rd.r_u64();  // host snetid — kept for backward-compat logging only
        if (auto* mgr = XrrNetManager::get())
        {
            mgr->online_bulk().set_inbound_source_netid(bulk_sender);
            const u64 my_netid = mgr->get_my_snetid();
            for (u16 i = 0; i < count; ++i)
            {
                PendingMirrorSpawn entry;
                read_mirror_spawn_entry(rd, entry);
                // Self-mirror guard: a player-dummy entry owned by this peer is
                // its own actor — never spawn a mirror of ourselves.
                if (entry.planner_state == 254 && entry.owner_netid == my_netid)
                    continue;
                mgr->mirrors().enqueue_spawn(std::move(entry));
            }
        }
        else
        {
            for (u16 i = 0; i < count; ++i)
                skip_mirror_spawn_entry(rd);
        }
        return true;
    }
    case XrrMsgType::ALIFE_ENTITY_ONLINE:
    {
        if (auto* mgr = XrrNetManager::get())
        {
            PendingMirrorSpawn entry;
            read_mirror_spawn_entry(rd, entry);
            // Self-mirror guard — see ALIFE_ONLINE_BULK above.
            if (entry.planner_state == 254 && entry.owner_netid == mgr->get_my_snetid())
                return true;
            mgr->mirrors().enqueue_spawn(std::move(entry));
        }
        else
        {
            skip_mirror_spawn_entry(rd);
        }
        return true;
    }
    case XrrMsgType::ENTITY_RELEASED:
    {
        u32 host_id = rd.r_u32();
        u32 uid     = rd.r_u32();
        xrr_teardown_mirror(host_id, uid, "EntityReleased");
        return true;
    }
    case XrrMsgType::ENTITY_OFFLINE:
    {
        // Host a-life offlined an entity a peer may mirror (incl. the save-load /
        // transition "offline inside the bubble" case). Same teardown as
        // ENTITY_RELEASED; the host keeps the uid, so a re-online re-mirrors via
        // ALIFE_ENTITY_ONLINE — which spawns fresh since teardown cleared the uid map.
        u32 host_id = rd.r_u32();
        u32 uid     = rd.r_u32();
        xrr_teardown_mirror(host_id, uid, "EntityOffline");
        return true;
    }
    case XrrMsgType::NPC_DIED:
    {
        u32 host_id = rd.r_u32();
        u32 uid     = rd.r_u32();
        auto* mgr = XrrNetManager::get();
        if (!mgr || !g_pGameLevel) return true;

        // Recycle-safe: client_id_by_uid covers both live and corpse mirrors (the
        // uid map persists through move_to_dead), so a single lookup replaces the
        // old live + client_id_including_dead pair.
        u16 client_id = mgr->mirrors().client_id_by_uid(uid);
        if (client_id == u16(-1))
        {
            // Death beat the mirror's queued spawn (uid not mapped yet): remember
            // it so the spawn comes up as a corpse, not a live NPC running in place.
            mgr->mirrors().note_pending_dead(uid);
            return true;
        }

        // Move to dead-mirror table BEFORE calling Die so the engine death
        // callback (xrr_on_entity_die peer path) doesn't route back through
        // rpc_peer_npc_killed (which would notify the host that the peer
        // killed an NPC the host already killed). The ID mapping is preserved
        // in the dead table so corpse container sync can still translate IDs.
        mgr->mirrors().move_to_dead(host_id);

        CObject* obj = Level().Objects.net_Find(client_id);
        CEntityAlive* ea = smart_cast<CEntityAlive*>(obj);
        if (ea && ea->g_Alive())
        {
            // Self-killer: CEntityAlive::Die emits GE_ASSIGN_KILLER which
            // dereferences who->ID(); passing the entity itself avoids a null
            // deref and registers a benign self-kill on the peer side. The
            // important effects are the death callback, character_physics
            // ::in_Die() ragdoll trigger, and the stalker/monster Die overrides.
            ea->Die(ea);
        }
        else if (CEntity* ent = smart_cast<CEntity*>(obj))
        {
            // Crow path: CAI_Crow inherits CEntity, not CEntityAlive.
            // CEntity::Die + CAI_Crow::Die handle ragdoll via CreateSkeleton.
            if (ent->g_Alive())
                ent->Die(ent);
        }
        else if (!obj)
        {
            // No live CObject — the mirror is either mid-spawn (setup pending) or the
            // peer-autonomous engine has offlined it (peer far). The Die() above was a
            // no-op; flip any queued setup to a corpse, and zero the CSE health so the
            // mirror onlines DEAD (not resurrected alive) whenever the peer next nears
            // it — that resurrect prevention is the critical part.
            //
            // It does NOT itself build a visible ragdoll for a death that landed while
            // the mirror was offline (the engine builds the ragdoll from the Die()
            // EVENT, not from a health-0 spawn). That missing-corpse-on-approach case
            // is a non-critical mid-rework gap, left for the full offline map
            // population (Stage D.2) to cover properly rather than band-aided here.
            // objects() is only reachable via the const overload (the non-const path
            // is protected through the virtual base); the returned CSE is still mutable.
            mgr->mirrors().mark_pending_setup_dead(client_id);
            if (const CALifeSimulator* ca = ai().get_alife())
            {
                CSE_Abstract* se = ca->objects().object(client_id, true);
                if (auto* cr = smart_cast<CSE_ALifeCreatureAbstract*>(se))
                    cr->set_health(0.f);
            }
        }
        return true;
    }
    case XrrMsgType::ALIFE_NPC_WEAPON_CHANGE:
    {
        u32        sync_uid = rd.r_u32();
        XrrStrView sec      = rd.r_str();
        u8         slot     = rd.r_u8();
        if (auto* mgr = XrrNetManager::get())
        {
            xr_string sec_str(sec.ptr, sec.len);
            // Route through apply_weapon_change so a change that outruns the mirror
            // spawn (mapping not registered yet / CObject offline) is deferred and
            // replayed rather than dropped.
            mgr->mirrors().apply_weapon_change(sync_uid, slot, sec_str.c_str());
        }
        return true;
    }
    case XrrMsgType::ALIFE_NPC_INVENTORY:
    {
        u32 sync_uid  = rd.r_u32();
        u16 client_id = rd.r_u16();          // host-side hint (0); peer resolves itself
        (void)client_id;

        auto* mgr = XrrNetManager::get();
        if (!mgr) return true;

        // Remaining bytes are the snapshot list (u16 count + N snapshots).
        // Copy into a heap buffer so the queue can keep it past this stack frame.
        if (!rd.good()) return true;
        const size_t remaining = static_cast<size_t>(rd.end - rd.p);
        xr_vector<u8> payload;
        payload.assign(rd.p, rd.p + remaining);

        // Queue unconditionally — mirror may not be online for several ticks after
        // ALIFE_ONLINE_BULK arrives. drain runs each tick once net_Find resolves.
        mgr->queue_npc_inventory(sync_uid, std::move(payload));
        return true;
    }
    case XrrMsgType::GRENADE_THROW:
    {
        u32        thrower_uid     = rd.r_u32();   // never-recycled identity of the thrower
        u32        host_grenade_id = rd.r_u32();   // grenade entity id (item-map, unchanged)
        XrrStrView section         = rd.r_str();
        float ox = rd.r_f32(), oy = rd.r_f32(), oz = rd.r_f32();
        float vx = rd.r_f32(), vy = rd.r_f32(), vz = rd.r_f32();

        auto* mgr = XrrNetManager::get();
        if (!mgr) return true;

        u16 client_id = mgr->mirrors().client_id_by_uid(thrower_uid);
        if (client_id == u16(-1))
        {
            Msg("![xrRazom] GRENADE_THROW: no mirror for thrower uid=%u", thrower_uid);
            return true;
        }

        CObject* obj = Level().Objects.net_Find(client_id);
        CAI_Stalker* st = smart_cast<CAI_Stalker*>(obj);
        if (!st)
        {
            Msg("![xrRazom] GRENADE_THROW: mirror client=%u not a stalker", client_id);
            return true;
        }

        char sec_buf[128];
        xrr_copy_strview(sec_buf, section);

        // Use origin + velocity sent by host — no need to recompute on peer.
        PendingPeerGrenade e;
        e.section         = sec_buf;
        e.pos             = Fvector{ox, oy, oz};
        e.vel             = Fvector{vx, vy, vz};
        e.lvid            = st->ai_location().level_vertex_id();
        e.gvid            = st->ai_location().game_vertex_id();
        e.entity_id       = 0;
        e.initiator_id    = st->ID();   // mirror stalker — xrr_is_mirror_npc gate in CExplosive::Explode
        e.host_grenade_id = host_grenade_id;
        e.deadline_ms     = 0;
        mgr->mirrors().enqueue_grenade(std::move(e));
        return true;
    }
    case XrrMsgType::PEER_NPC_KILLED:
    {
        u64 sender_netid = rd.r_u64();
        u32 sync_uid     = rd.r_u32();

        if (!g_pGameLevel) return true;

        // The peer can't know the host's (possibly recycled) id — resolve the
        // host's current id from the never-recycled uid the host minted.
        u32 host_id = xrr_host_id_for_uid(sync_uid);
        if (host_id == 0) return true;   // uid unknown (already released)

        CObject* obj = Level().Objects.net_Find(static_cast<u16>(host_id));
        CEntityAlive* ea = smart_cast<CEntityAlive*>(obj);
        if (!ea || !ea->g_Alive()) return true;

        // Respect host-side invulnerability — quest NPCs, scripted-immune targets.
        if (CCustomMonster* npc = smart_cast<CCustomMonster*>(obj))
            if (npc->invulnerable()) return true;

        // Resolve the peer's proxy as killer for faction goodwill cascade.
        CObject* killer_obj = nullptr;
        if (auto* mgr = XrrNetManager::get())
        {
            u32 killer_id = mgr->player_dummy_host_id(sender_netid);
            if (killer_id != 0)
                killer_obj = Level().Objects.net_Find(static_cast<u16>(killer_id));
        }
        if (!killer_obj)
            killer_obj = Level().CurrentControlEntity();

        ea->Die(killer_obj ? killer_obj : ea);
        return true;
    }
    case XrrMsgType::PEER_NPC_HIT:
        xrr_handle_peer_npc_hit(rd);
        return true;
    case XrrMsgType::PEER_ACTOR_HIT:
        xrr_handle_peer_actor_hit(rd);
        return true;
    case XrrMsgType::ALIFE_NPC_STATE_BULK:
        xrr_apply_npc_state_bulk(L, rd);
        return true;
    case XrrMsgType::ALIFE_NPC_SCRIPT_ANIM:
        xrr_apply_npc_script_anim(rd);
        return true;
    case XrrMsgType::NPC_SHOTS:
        xrr_apply_npc_shots(rd);
        return true;
    case XrrMsgType::ITEM_SPAWN:
        xrr_handle_item_spawn(rd);
        return true;
    case XrrMsgType::ITEM_MOVE:
        xrr_handle_item_move(rd);
        return true;
    case XrrMsgType::ITEM_REMOVE:
        xrr_handle_item_remove(rd);
        return true;
    case XrrMsgType::ITEM_STATE:
        xrr_handle_item_state(rd);
        return true;
    case XrrMsgType::JOIN_WORLD_ITEMS:
        xrr_handle_join_world_items(rd);
        return true;
    case XrrMsgType::JOIN_EXPLOSIVES_AUTH:
        xrr_handle_join_explosives_auth(rd);
        return true;
    case XrrMsgType::WORLD_OBJECT_SPAWN:
        xrr_handle_world_object_spawn(rd);
        return true;
    case XrrMsgType::WORLD_OBJECT_REMOVE:
        xrr_handle_world_object_remove(rd);
        return true;
    case XrrMsgType::JOIN_OBJECTS_AUTH:
        xrr_handle_join_objects_auth(rd);
        return true;
    case XrrMsgType::JOIN_ARTIFACT_PATHS:
    {
        const u16 count = rd.r_u16();
        for (u16 i = 0; i < count; ++i)
        {
            const u32  host_id = rd.r_u32();
            XrrStrView path    = rd.r_str();
            const u16  wp_idx  = rd.r_u16();
            const float fxz    = rd.r_f32();
            const float fy     = rd.r_f32();
            if (!rd.good()) break;   // truncated packet — don't replay zeroed entries

            // Wave 4: identity, presence-checked — the `continue` is what keeps
            // a path replay for an artefact this peer does not have from
            // anchoring on whatever else wears that id. The g_pGameLevel test
            // rides on the same `continue` rather than bailing out of the case:
            // this bulk lands during the join, the reads above must still run to
            // keep the stream aligned, and a no-level replay resolved nothing
            // before either (the map was empty until spawns had happened).
            if (host_id > 0xFFFF) continue;
            const u16 local_id = static_cast<u16>(host_id);
            if (!g_pGameLevel || !Level().Objects.net_Find(local_id)) continue;

            char path_buf[256];
            xrr_copy_strview(path_buf, path);

            lua_getglobal(L, "OnArtifactPath");
            if (lua_isfunction(L, -1))
            {
                lua_pushnumber(L, local_id);
                lua_pushstring(L, path_buf);
                lua_pushnumber(L, wp_idx);
                lua_pushnumber(L, fxz);
                lua_pushnumber(L, fy);
                xrr_lua_pcall(L, 5, 0, "OnArtifactPath");
            }
            else
                lua_pop(L, 1);
        }
        return true;
    }
    case XrrMsgType::ARTIFACT_POS:
        xrr_handle_artifact_pos(rd);
        return true;
    case XrrMsgType::ARTIFACT_REVEAL:
        xrr_handle_artifact_reveal(rd);
        return true;
    case XrrMsgType::DETECTOR_BEEP:
        xrr_handle_detector_beep(rd);
        return true;
    default:
        return false;
    }
}
