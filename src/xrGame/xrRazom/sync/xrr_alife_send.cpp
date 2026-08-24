#include "stdafx.h"
#include "pch_script.h"
#include "../net/xrr_net_manager.h"
#include "../core/xrr_buf.h"
#include "../core/xrr_engine_bridge.h"
#include "xrr_pda_sync.h"
#include "xrr_container_sync.h"
#include "xrr_world_items.h"
#include "xrr_mirror_map.h"       // adopt probe + released-id diag
#include "xrr_world_objects.h"
#include "xrr_world_seed.h"        // xrr_is_static_world_seed_se (STATIC_RELEASED widening)
#include "xrr_destroyable_sync.h"  // xrr_destroyed_prune (id-recycle guard); released-statics decls
#include "xrr_entity_release.h"    // xrr_release_entity (STATIC_RELEASED peer apply)
#include "xrr_relation_sync.h"     // xrr_send_npc_goodwill_on_online (crosshair parity)
#include "xrr_wounded.h"           // wounded cleanup on local-actor death
#include "xrr_npc_lock.h"          // xrr_npc_flags_get/_forget (NPC_FLAGS)
#include "xrr_zone_state_sync.h"   // ZONE_STATE cache: spawn apply + release purge
#include "Level.h"
#include "ai/stalker/ai_stalker.h"
#include "ai_object_location.h"
#include "Inventory.h"
#include "Actor.h"
#include "ai_space.h"
#include "alife_simulator.h"
#include "alife_object_registry.h"
#include "xrServer_Objects_ALife_Monsters.h"
#include "CustomMonster.h"
#include "InventoryOwner.h"
#include "InventoryBox.h"
#include "GameObject.h"
#include "ai/monsters/basemonster/base_monster.h"
#include "ai/monsters/control_animation_base.h"
#include "ai/monsters/bloodsucker/bloodsucker.h"
#include "ai/crow/ai_crow.h"
#include "../ai/xrr_ai_flags.h"
#include <algorithm>
#include <cstring>

// Defined in xrr_mirror_prop.cpp; gates per-attach diagnostic Msg lines.
extern bool g_xrr_trace_prop_sync;

// ── A-Life entity mirroring: host → peer broadcasts ───────────────────────────
// Runtime deltas (entity online/released, NPC died, weapon change), Layer-3
// script anim replication, and engine-side bridges (net_Spawn / Die) that
// gate when these fire. Bulk-accumulator state and methods live in
// sync/xrr_online_bulk.{h,cpp}.

void XrrNetManager::rpc_alife_entity_online(u32 host_id, pcstr section,
                                             float x, float y, float z, float yaw, u16 gvid, u32 lvid, u8 alive,
                                             pcstr weapon_section, u8 active_slot,
                                             pcstr visual_name, pcstr character_name,
                                             u8 body_state, u8 mental_state, u8 movement_type,
                                             u8 flags, u8 planner_state, u8 invulnerable,
                                             u64 owner_netid, pcstr community)
{
    XrrWriter w;
    w.w_u32(host_id);
    w.w_str(section);
    w.w_f32(x); w.w_f32(y); w.w_f32(z);
    w.w_f32(yaw);   // body yaw, rotateY convention (same as the AI bulk's AI_YAW)
    w.w_u16(gvid);
    w.w_u32(lvid);
    w.w_u8(alive);
    w.w_str(weapon_section);
    w.w_u8(active_slot);
    w.w_str(visual_name);
    w.w_str(character_name);
    // Initial AI state
    w.w_u8(body_state);
    w.w_u8(mental_state);
    w.w_u8(movement_type);
    w.w_u8(flags);
    w.w_u8(planner_state);
    w.w_u8(invulnerable);
    // Owner netid — non-zero only for player-dummy entries (planner_state == 254).
    w.w_u64(owner_netid);
    // Live community for stalker NPCs ("" elsewhere) — see OnlineBulkAccumulator.
    w.w_str(community);
    // Current capability flags (talkable / trader); flips after this ride
    // NPC_FLAGS edges.
    w.w_u8(xrr_npc_flags_get(static_cast<u16>(host_id)));
    send_rpc_all(XrrMsgType::ALIFE_ENTITY_ONLINE, w.buf);
}

void XrrNetManager::rpc_entity_released(u32 host_id)
{
    xrr_npc_flags_forget(static_cast<u16>(host_id));
    XrrWriter w;
    w.w_u32(host_id);
    send_rpc_all(XrrMsgType::ENTITY_RELEASED, w.buf);
}

void XrrNetManager::rpc_entity_offline(u32 host_id)
{
    // Same wire as rpc_entity_released (host_id), but sent UNGATED to every
    // connected peer — including one still mid-rejoin. The is_ready-gated
    // send_rpc_all would drop this in exactly the window the bug lives in: a
    // save-load / transition offlines an entity that already rode the join snapshot
    // (ALIFE_ONLINE_BULK, itself sent ungated) onto a not-yet-ready peer. Routing it
    // the same ungated, reliable, in-order path as the snapshot lets the peer either
    // switch the live mirror offline or — if its snapshot spawn hasn't drained yet —
    // cancel it via queued_spawn_released. The entity still exists offline, so a
    // re-online brings the same mirror back through ALIFE_ENTITY_ONLINE.
    //
    // Flags are NOT forgotten here (rpc_entity_released still does): the host keeps
    // the entity, so a re-online carrying the default would overwrite the peer's
    // still-correct copy — a trader mirror lost its XRR_NPC_TRADER bit that way.
    if (m_players.peers().empty()) return;
    XrrWriter w;
    w.w_u32(host_id);
    for (const auto& p : m_players.peers())
        m_rpc.send_reliable(p.conn, XrrMsgType::ENTITY_OFFLINE, w.buf);
}

void XrrNetManager::rpc_npc_died(u32 host_id)
{
    XrrWriter w;
    w.w_u32(host_id);
    send_rpc_all(XrrMsgType::NPC_DIED, w.buf);
}

void XrrNetManager::rpc_peer_npc_killed(u16 npc_id)
{
    XrrWriter w;
    w.w_u64(get_my_snetid());  // sender netid → host resolves peer's proxy for kill attribution
    w.w_u16(npc_id);
    if (!m_is_host && m_client.is_connected())
        m_rpc.send_reliable(m_client.connection(), XrrMsgType::PEER_NPC_KILLED, w.buf);
}

void XrrNetManager::send_npc_weapon_change(u32 host_id, pcstr section, u8 slot)
{
    XrrWriter w;
    w.w_u16(static_cast<u16>(host_id));
    w.w_str(section);
    w.w_u8(slot);
    // NPC_EDGE_BATCH (audit item 11): coalesced with MONSTER_CONTROL_EDGE /
    // STALKER_PLANNER_EDGE instead of its own per-change reliable send.
    m_ai_broadcast.queue_edge(XrrMsgType::ALIFE_NPC_WEAPON_CHANGE, w.buf);
}

// ── Layer 3: NPC script animation replication ────────────────────────────────

void XrrNetManager::send_npc_script_anim(u32 host_id, LPCSTR anim, u8 flags)
{
    if (!anim || !anim[0]) return;
    u8 name_len = static_cast<u8>(std::min(std::strlen(anim), size_t(255)));
    XrrWriter w;
    w.w_u16(static_cast<u16>(host_id));
    w.w_u8(flags);
    w.w_u8(name_len);
    w.w_raw(anim, name_len);
    send_rpc_all(XrrMsgType::ALIFE_NPC_SCRIPT_ANIM, w.buf);
}

void XrrNetManager::send_npc_script_anim_clear(u32 host_id)
{
    XrrWriter w;
    w.w_u16(static_cast<u16>(host_id));
    w.w_u8(0xFFu);  // sentinel: clear all script animations
    w.w_u8(0u);     // name_len = 0
    send_rpc_all(XrrMsgType::ALIFE_NPC_SCRIPT_ANIM, w.buf);
}

// Engine-bridge: self-gating wrappers for the script-anim senders. Gated on
// host + active session so SOLO play never broadcasts. Mirror/dummy filtering
// lives here so call sites carry no session logic.

void xrr_send_npc_script_anim(u16 npc_id, pcstr anim, u8 flags)
{
    XrrNetManager* nm = XrrNetManager::get();
    if (!nm || !nm->is_host() || !nm->is_session_active()) return;
    if (xrr_is_mirror_npc(npc_id)) return;   // covers player dummies (subset)
    nm->send_npc_script_anim(static_cast<u32>(npc_id), anim, flags);
}

void xrr_send_npc_script_anim_clear(u16 npc_id)
{
    XrrNetManager* nm = XrrNetManager::get();
    if (!nm || !nm->is_host() || !nm->is_session_active()) return;
    if (xrr_is_mirror_npc(npc_id)) return;
    nm->send_npc_script_anim_clear(static_cast<u32>(npc_id));
}

// Reuses the ALIFE_NPC_SCRIPT_ANIM wire shape with sentinel flags so the
// peer's existing reader path handles prop attach/detach via the same dispatch
// branch as regular script anims.  flags=0xFE = attach prop, 0xFD = detach prop;
// `name` field carries the prop section (e.g. "guitar_a", "vodka", "anim_binoc").
void XrrNetManager::send_npc_prop_attach(u32 host_id, LPCSTR section, bool attached)
{
    if (!section || !section[0]) return;
    u8 name_len = static_cast<u8>(std::min(std::strlen(section), size_t(255)));
    XrrWriter w;
    w.w_u16(static_cast<u16>(host_id));
    w.w_u8(attached ? 0xFEu : 0xFDu);
    w.w_u8(name_len);
    w.w_raw(section, name_len);
    if (g_xrr_trace_prop_sync)
        Msg("[xrRazom][prop] HOST send npc=%u sec=%s %s", host_id, section,
            attached ? "ATTACH" : "DETACH");
    send_rpc_all(XrrMsgType::ALIFE_NPC_SCRIPT_ANIM, w.buf);
}

// Engine-bridge: called from CScriptGameObject::enable_attachable_item when
// state_mgr_animation's {a=...}/{d=...} directive runs.  Host-only.  Filters
// out actor-owned items (player anims handled by PEER_ANIM/PEER_EQUIPPED) and
// mirror-NPC-owned items (peer-side loopback prevention).
void xrr_on_npc_prop_attach(u16 owner_id, pcstr section, bool attached)
{
    if (!section || !section[0]) return;
    XrrNetManager* nm = XrrNetManager::get();
    // Session gate (not just is_host): SOLO must not broadcast — see
    // xrr_send_npc_script_anim above.
    if (!nm || !nm->is_host() || !nm->is_session_active()) return;
    if (xrr_is_mirror_npc(owner_id) || xrr_is_player_dummy(owner_id)) return;

    // Resolve owner — must be an online stalker NPC (not actor, not monster
    // — only stalkers go through state_mgr_animation's prop directives).
    if (!g_pGameLevel) return;
    CObject* obj = Level().Objects.net_Find(owner_id);
    if (!obj) return;
    if (!smart_cast<CAI_Stalker*>(obj)) return;

    nm->send_npc_prop_attach(static_cast<u32>(owner_id), section, attached);
}

// ── Engine bridge: object came online ─────────────────────────────────────────
// Replaces RegisterScriptCallback("game_object_on_net_spawn", on_entity_net_spawn)
// from xrr_net_server.script. Three filtering paths:
//   1. queued proxy weapon → equip via ensure_mirror_weapon, do not broadcast
//   2. peer-proxy stalker  → already known to the peer, do not broadcast
//   3. real NPC / monster  → broadcast ALIFE_ENTITY_ONLINE so peers mirror

void xrr_on_object_net_spawn(CGameObject* obj)
{
    if (!obj) return;

    // A spawn on an id present in the destroyed-objects set means the engine
    // recycled that id — the set entry no longer describes this object. Prune
    // before any session gating so the stale entry can't reach a late joiner's
    // JOIN_DESTROYED_OBJECTS replay. (Destroyed DestroyablePhysicsObjects and
    // exploded explosives release their CSE, freeing the id for re-mint.)
    xrr_destroyed_prune(obj->ID());

    // The LOCAL actor was just (re)created — CActor::net_Spawn assigns g_actor
    // before it reaches this seam. Before any session gating: the debug gate
    // arms the feature solo too, and a save load leaves the session live.
    if (obj == static_cast<CGameObject*>(g_actor))
        xrr_wounded_on_local_actor_spawn();

    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_session_active()) return;

    // Peer: world-item / world-object mirrors spawn with flCanSave=FALSE on the
    // SE (save-path exclusion, see spawn_ground_item), but net_Spawn just copied
    // that into the CObject's m_server_flags cache — whose flCanSave bit
    // CGrenade::Useful reads live (Actor_Feel pickup gating + grenade-danger
    // reactions). Repair the cached bit so ground mirrors behave exactly like
    // vanilla items; the save writer reads the SE, never this cache. Fires on
    // the initial spawn and on every later offline→online cycle. No-op for
    // identity-linked all.spawn items (their SE flag stays TRUE).
    //
    // Narrowed to inventory items: CGrenade::Useful is the only live consumer
    // of this cache, and every other mirror class (avatars, NPCs, world
    // objects, helis, anomaly zones) also spawns flCanSave=FALSE, so a blanket
    // repair would just set bits nothing reads. Not gated on H_Parent()==nullptr
    // either — the repair writes the CObject's cache, never the SE the save
    // writer reads, so reaching a held item would be cosmetic either way.
    if (!mgr->is_host() && smart_cast<CInventoryItem*>(obj)
        && !obj->TestServerFlag(CSE_ALifeObject::flCanSave))
        obj->SetServerFlag(CSE_ALifeObject::flCanSave, TRUE);

    // Peer: pin an item the host declared static, here rather than from a
    // deferred queue — this runs inside net_Spawn, so the shell is fixed before
    // the physics world ever steps it. Anything later is a race with gravity.
    if (!mgr->is_host())
        xrr_apply_item_spawn_fixed(obj);

    // Peer: a zone whose host state arrived before the peer had the object —
    // the join bulk races the seed's world-create apply. Cheap: the cache is
    // empty outside that window and the lookup is by id, before any cast.
    if (!mgr->is_host())
        XrrZoneStateSync::apply_pending(obj);

    if (!mgr->is_host()) return;

    // Player-dummy proxy came online on host — handled BEFORE the CActor bail
    // and the CCustomMonster routing below: under avatar_use_actor_class the
    // dummy is CActor-derived (CXrrPeerAvatar), which the actor check would
    // silently drop (peers would never spawn the avatar's mirror) and the
    // non-monster branch would misroute into the world-item channels.
    // Broadcast ALIFE_ENTITY_ONLINE with PLANNER_PLAYER_DUMMY + owner_netid so
    // each peer spawns a mirror keyed to the correct peer. The receiving peer
    // skips entries whose owner_netid matches its own snetid (self-mirror guard).
    {
        const u16 dummy_id = obj->ID();
        const bool is_dummy =
            mgr->is_player_dummy(dummy_id) ||
            std::strncmp(obj->cNameSect().c_str(), "stalker_xrr_proxy", 17) == 0 ||
            std::strcmp(obj->cNameSect().c_str(), "xrr_avatar") == 0;

        if (is_dummy)
        {
            const u64 owner_netid = mgr->player_dummy_peer_netid(dummy_id);
            if (owner_netid != 0)
            {
                if (auto* iown = smart_cast<CInventoryOwner*>(obj))
                {
                    pcstr weapon_sec  = "";
                    if (PIItem item = iown->inventory().ActiveItem())
                        weapon_sec = item->object().cNameSect().c_str();
                    const u8 active_slot = static_cast<u8>(iown->inventory().GetActiveSlot());
                    pcstr visual_name = obj->cNameVisual().c_str();
                    pcstr char_name   = "";
                    if (const CALifeSimulator* alife = ai().get_alife())
                    {
                        CSE_Abstract* se = alife->objects().object(dummy_id, true);
                        if (auto* trader = smart_cast<CSE_ALifeTraderAbstract*>(se))
                            char_name = trader->m_character_name_str.c_str();
                    }
                    const Fvector& pos = obj->Position();
                    mgr->rpc_alife_entity_online(
                        dummy_id, obj->cNameSect().c_str(),
                        pos.x, pos.y, pos.z, xrr_spawn_body_yaw(obj),
                        obj->ai_location().game_vertex_id(),
                        obj->ai_location().level_vertex_id(),
                        /*alive=*/1,
                        weapon_sec, active_slot,
                        visual_name, char_name,
                        /*body*/1, /*mental*/1, /*movement*/2,
                        /*flags*/0, /*planner_state*/254,
                        /*invulnerable*/0, owner_netid);
                }
            }

            // Queued initial weapon equip (formerly Path 1 — preserved).
            u8        qslot = 0;
            xr_string qsec;
            if (mgr->consume_proxy_spawn_weapon(dummy_id, qslot, qsec))
                mgr->mirrors().ensure_weapon(dummy_id, qslot, qsec.c_str());
            return;
        }
    }

    if (smart_cast<CActor*>(obj)) return;

    // Crows: CEntity, not CCustomMonster — broadcast as entity, not world item.
    if (CAI_Crow* crow = smart_cast<CAI_Crow*>(obj))
    {
        // The crow's own location, like every other entity here — the host actor's
        // used to stand in, which filed the mirror under a vertex that has nothing
        // to do with where the bird is.
        const Fvector& pos = obj->Position();
        const u32 lvid = crow->ai_location().level_vertex_id();
        const u16 gvid = crow->ai_location().game_vertex_id();
        mgr->rpc_alife_entity_online(obj->ID(), obj->cNameSect().c_str(),
                                     pos.x, pos.y, pos.z, xrr_spawn_body_yaw(obj),
                                     gvid, lvid, u8(crow->g_Alive() ? 1 : 0),
                                     "", 0, "", "", 0, 0, 0, 0, 0);
        return;
    }

    // Non-monsters: route through both world-item (items) and world-object
    // (non-item dynamic visuals — debris, lamps, generic phys props) channels.
    // Each filters by SE type so only the right channel emits.
    // Host: world treasure stashes (inventory boxes) generate their loot lazily
    // on open, which races a peer's first CONTAINER_OPEN. Queue the box when it
    // comes online so loot is pre-generated (drained next tick — never spawn
    // children inside net_Spawn) before anyone asks. Additive: the box still flows
    // through the world-item / world-object channels below unchanged.
    if (smart_cast<CInventoryBox*>(obj))
        xrr_mark_box_pending_loot(obj->ID());

    if (!smart_cast<CCustomMonster*>(obj))
    {
        xrr_on_world_item_online(obj->ID());
        xrr_on_world_object_online(obj->ID());
        return;
    }
    CCustomMonster* mon = smart_cast<CCustomMonster*>(obj);

    const u16 host_id = obj->ID();

    // Register host-local NPCs (stalkers + monsters) into the AI broadcast
    // scan registry.  Replaces the per-tick Level().Objects walk in
    // XrrAiBroadcast::on_host_tick — pruning is paired in xrr_on_entity_die's
    // prune_entity call.
    mgr->ai_broadcast().add_alive_npc(static_cast<u32>(host_id));

    // Regular NPC — collect data and broadcast.
    const Fvector& pos = mon->Position();
    u32 lvid = mon->ai_location().level_vertex_id();
    u16 gvid = mon->ai_location().game_vertex_id();

    pcstr section_name = obj->cNameSect().c_str();

    pcstr   weapon_sec  = "";
    u8      active_slot = 0;
    pcstr   visual_name = "";
    pcstr   char_name   = "";
    pcstr   community   = "";

    u8 flags = 0;

    if (CAI_Stalker* stalker = smart_cast<CAI_Stalker*>(obj))
    {
        if (PIItem item = stalker->inventory().ActiveItem())
            weapon_sec = item->object().cNameSect().c_str();
        active_slot = static_cast<u8>(stalker->inventory().GetActiveSlot());
        visual_name = obj->cNameVisual().c_str();
        // LIVE community, not the section profile — a story faction swap
        // (agent-rescue join) must survive into the mirror.
        community   = *stalker->CharacterInfo().Community().id();

        if (const CALifeSimulator* alife = ai().get_alife())
        {
            CSE_Abstract* se = alife->objects().object(host_id, true);
            // Raw name key (string ID / "first:lname" pair), NOT the translated
            // m_character_name — the mirror-spawn apply TranslateName()s it, so
            // each peer resolves the name in its own locale.
            if (auto* trader = smart_cast<CSE_ALifeTraderAbstract*>(se))
                char_name = trader->m_character_name_str.c_str();
        }
    }
    else if (auto* bm = smart_cast<CBaseMonster*>(obj))
    {
        if (bm->anim().is_attacking())
            flags |= FLAG_MONSTER_MELEE;
        if (auto* bs = smart_cast<CAI_Bloodsucker*>(bm))
        {
            auto vis = bs->get_visibility_state();
            if (vis == CAI_Bloodsucker::partial_visibility)
                flags |= FLAG_MONSTER_VIS_PARTIAL;
            else if (vis == CAI_Bloodsucker::no_visibility)
                flags |= FLAG_MONSTER_VIS_NONE;
        }
    }

    mgr->rpc_alife_entity_online(host_id, section_name,
                                 pos.x, pos.y, pos.z, xrr_spawn_body_yaw(mon),
                                 gvid, lvid, u8(mon->g_Alive() ? 1 : 0),
                                 weapon_sec, active_slot,
                                 visual_name, char_name,
                                 /*body_state*/0, /*mental_state*/0, /*movement_type*/0,
                                 flags, /*planner_state*/0, /*invulnerable*/0,
                                 /*owner_netid*/0, community);

    // Runtime mirrors got no inventory while alive: EmitJoinSync phase 2 covers
    // only NPCs online at join. Schedule the same kind=Npc full-list snapshot for
    // this one — the drain broadcasts once its items materialize (they are not
    // online inside this net_Spawn).
    if (smart_cast<CAI_Stalker*>(obj))
    {
        xrr_schedule_npc_snapshot(host_id);
        // Same coverage gap for relations: the proxy-spawn RELATION_SYNC walked
        // only then-online stalkers, so push this one's npc→proxy goodwill now —
        // the peer's crosshair over the fresh mirror matches the host's attitude.
        xrr_send_npc_goodwill_on_online(host_id);
    }
}

// ── Engine bridge: a-life entity switched offline (host) ─────────────────────
// Symmetric counterpart to xrr_on_object_net_spawn. Called from
// CALifeSwitchManager::remove_online when the host's a-life switches an NPC /
// monster / crow offline — which, with the per-player bubble, only happens once
// it has left EVERY player's online radius.
//
// Host-authoritative offline edge: stops the per-tick broadcast AND sends
// ENTITY_OFFLINE so each peer offlines its mirror. The old peer-autonomous model sent
// NOTHING here, betting that the host offlines an NPC only once it has left EVERY
// player's bubble — so each peer's actor would be far from its own mirror and the
// peer engine would offline it by distance too. That bet loses on save-load /
// level-transition: the engine's a-life reconciliation offlines entities INSIDE the
// shared bubble (host + peer standing on them), and a mirror is an AI-gated
// host-driven visual the peer cannot self-simulate, so it strands as a frozen,
// unkillable orphan. The entity itself is NOT released here — it still exists
// offline, so a re-online re-mirrors it at the same id; true teardown happens only
// on real release() via xrr_on_alife_entity_release below.
//
// Player dummies are excluded (proxy teardown owns their lifecycle); items/boxes
// flow through xrr_on_world_item_offline.
void xrr_on_alife_npc_offline(u16 id)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_session_active() || !mgr->is_host()) return;
    if (mgr->is_player_dummy_local(id)) return;

    if (!g_pGameLevel) return;
    CObject* obj = Level().Objects.net_Find(id);
    if (!obj) return;
    if (!smart_cast<CCustomMonster*>(obj) && !smart_cast<CAI_Crow*>(obj)) return;

    // Stop the per-tick state broadcast for an entity that no longer has a live
    // CObject (paired with the add_alive_npc on the online edge).
    mgr->ai_broadcast().prune_entity(static_cast<u32>(id));

    // Offline the mirror on every peer (host-authoritative offline — see header note).
    mgr->rpc_entity_offline(static_cast<u32>(id));
}

// ── Engine bridge: a-life entity truly released (host) ───────────────────────
// Called from CALifeSimulatorBase::release for every alife object about to be
// destroyed (corpse cleanup, scripted despawn / release_object, squad-member
// removal, GE_DESTROY event processing). This is the REAL teardown — distinct
// from offline (above), which keeps the entity. Filters to creatures (stalkers /
// monsters / crows) via the CSE-side cast_creature_abstract() helper, so item /
// physics / world-object releases (which have their own channels) are untouched.
//
// Broadcasts ENTITY_RELEASED so each peer drops the mirror's record + GE_DESTROYs
// it. That message is also the peer-side invalidation edge for everything still
// queued against this id (wave 5 stage 6) — it rides the ordered reliable stream
// ahead of any re-mint of the id. No-op on peer / outside a session / for player
// dummies (their teardown is the proxy path, which sends ENTITY_RELEASED itself).
//
// NOTE: `se` is the CSE_Abstract (server entity) being released — passed instead
// of just the id so we can test cast_creature_abstract() without a live CObject
// (the entity may be offline, so net_Find would miss it).
// ── STATIC_RELEASED (§3.3.5): session-scoped list + broadcast ────────────────
// Generic statics (non-creature spawn-registry objects: inventory boxes,
// campfires, physic/climable objects, restrictors, ...) released host-side had
// no channel — peers kept ghost copies squatting freed host IDs. Entries carry
// the section as a fingerprint so a stale id can never kill an unrelated
// successor object on the peer. List is session-scoped for join replay;
// cleared at session end and on a host save load (the loaded world's timeline
// never saw these releases). Deliberately NOT cleared on level change —
// transitions continue one timeline, so the tombstones stay valid.

static xr_vector<std::pair<u16, xr_string>> s_released_statics;

void xrr_released_statics_clear() { s_released_statics.clear(); }

static void xrr_broadcast_static_released(u16 id, pcstr section)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr) return;

    s_released_statics.emplace_back(id, xr_string(section));

    if (!mgr->has_active_peers()) return;
    XrrWriter w;
    w.w_u16(1);
    w.w_u16(id);
    w.w_str(section);
    mgr->send_rpc_all(XrrMsgType::STATIC_RELEASED, w.buf);
    Msg("[xrRazom][idspace] STATIC_RELEASED: id=%u section=%s", u32(id), section);
}

void xrr_send_join_released_statics(HSteamNetConnection conn, u64 netid)
{
    if (s_released_statics.empty()) return;
    XrrWriter w;
    w.w_u16(static_cast<u16>(s_released_statics.size()));
    for (const auto& e : s_released_statics)
    {
        w.w_u16(e.first);
        w.w_str(e.second.c_str());
    }
    XrrRpcDispatcher::send_reliable(conn, XrrMsgType::STATIC_RELEASED, w.buf);
    Msg("[xrRazom][idspace] join replay: %u released statics -> peer %llu",
        (u32)s_released_statics.size(), netid);
}

// ── STATIC_LIVE_SET (Wave 2 Stage 0.5): dead-statics reconciliation ──────────
// The join-time counterpart of STATIC_RELEASED for PRE-SESSION history: the
// peer's fresh world carries every all.spawn static, including ones the host
// released long before any co-op session — ghosts that squat freed host ids
// (every deterministic adopt-fallback measured so far) and diverge the world
// state. The host sends the set of live spawn-registry ids as a bitset; the
// peer releases its non-creature spawn-registry objects that aren't in it.
// Spawn-id keyed (m_tSpawnID), so the two alife id spaces are never compared
// and no section fingerprint is needed.

void xrr_send_static_live_set(HSteamNetConnection conn, u64 netid)
{
    const CALifeSimulator* alife = ai().get_alife();
    if (!alife) return;

    const auto& objs = alife->objects().objects();
    u32 max_sid = 0, live = 0;
    for (const auto& kv : objs)
    {
        CSE_ALifeDynamicObject* o = kv.second;
        if (!o || o->m_tSpawnID == ALife::_SPAWN_ID(-1)) continue;
        const u32 sid = static_cast<u32>(o->m_tSpawnID);
        if (sid > max_sid) max_sid = sid;
        ++live;
    }
    if (!live) return;   // degenerate host state — never reconcile against an empty set

    const u32 bit_count = max_sid + 1;
    xr_vector<u8> bits((bit_count + 7) / 8, 0);
    for (const auto& kv : objs)
    {
        CSE_ALifeDynamicObject* o = kv.second;
        if (!o || o->m_tSpawnID == ALife::_SPAWN_ID(-1)) continue;
        const u32 sid = static_cast<u32>(o->m_tSpawnID);
        bits[sid >> 3] |= static_cast<u8>(1u << (sid & 7));
    }

    XrrWriter w;
    w.w_u32(bit_count);
    w.buf.insert(w.buf.end(), bits.begin(), bits.end());
    XrrRpcDispatcher::send_reliable(conn, XrrMsgType::STATIC_LIVE_SET, w.buf);
    Msg("[xrRazom][idspace] STATIC_LIVE_SET: %u live spawn ids (bitset %u bytes) -> peer %llu",
        live, static_cast<u32>(bits.size()), netid);
}

// Peer side. Releases run synchronously in the handler ON PURPOSE: the world
// sweeps whose adopts need these ids freed (world items/objects, containers,
// stash) ride the same reliable stream right behind this message and can
// drain in the same tick — a deferred/rate-limited release would reorder
// behind them. Overwhelmingly offline, so synchronous alife release is cheap;
// the few online ghosts go through GE_DESTROY and free their ids async, with
// stragglers caught by the probe fallback, bounded and logged.
void xrr_handle_static_live_set(XrrReader& rd)
{
    const u32 bit_count  = rd.r_u32();
    // 64-bit math: bit_count near UINT_MAX would wrap (bit_count+7)/8 to a
    // tiny byte_count and defeat the length guard (same overflow class
    // r_str_raw defends against in xrr_buf.h).
    const u64 byte_count = (static_cast<u64>(bit_count) + 7) / 8;
    if (!rd.good() || static_cast<u64>(rd.end - rd.p) < byte_count)
    {
        Msg("![xrRazom][idspace] STATIC_LIVE_SET: malformed payload — ignored");
        return;
    }
    const u8* bits = rd.p;

    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || mgr->is_host()) return;
    const CALifeSimulator* alife = ai().get_alife();
    if (!alife) return;

    // Once per world entry, ahead of the adopt-heavy sweeps riding behind this
    // message: close the previous entry's adopt-fallback tally and re-arm the
    // divergence alarm.
    xrr_adopt_fallback_new_entry();

    // Collect first — the releases mutate the registry being walked.
    // out_of_range: peer spawn ids the host's bitset cannot even express —
    // i.e. the peer's all.spawn has MORE spawn points than the host's. They are
    // released like any ghost (correct hygiene), but a non-zero count means the
    // two installs' world files differ, which deserves its own number instead
    // of disappearing into the ghost total.
    xr_vector<u16> ghosts;
    u32 out_of_range = 0;
    for (const auto& kv : alife->objects().objects())
    {
        CSE_ALifeDynamicObject* o = kv.second;
        if (!o) continue;
        if (o->m_tSpawnID == ALife::_SPAWN_ID(-1)) continue;   // runtime mint
        if (o->cast_creature_abstract()) continue;             // creatures: own channels
        const u32 sid = static_cast<u32>(o->m_tSpawnID);
        if (sid >= bit_count) ++out_of_range;
        const bool host_has = sid < bit_count
            && (bits[sid >> 3] & (1u << (sid & 7))) != 0;
        if (!host_has)
            ghosts.push_back(static_cast<u16>(o->ID));
    }

    u32 released = 0, online_released = 0;
    for (u16 id : ghosts)
    {
        // Re-validate per release: a ghost parent (box) may already have taken
        // its ghost children down with it.
        CSE_Abstract* g = alife->objects().object(id, true);
        if (!g) continue;

        // XRR_DIAG (box-2011 CTD): an ONLINE ghost's GE_DESTROY frees the id
        // synchronously server-side but destroys the client object only when
        // the broadcast drains a frame later — the queued destroy can land on
        // whatever adopted the id in the meantime (watch for container items
        // vanishing between the join sweep and the first box open).
        const bool live = (g_pGameLevel && Level().Objects.net_Find(id) != nullptr);
        if (live)
        {
            ++online_released;
            if (online_released <= 64)
                Msg("[xrRazom][idspace]   ghost ONLINE: id=%u spawn_id=%d %s parent=%u",
                    u32(id), int(g->m_tSpawnID), g->s_name.c_str(), u32(g->ID_Parent));
        }
        else if (released - online_released < 8)
        {
            // Log a few offline ones too, for composition alongside the online ones above.
            Msg("[xrRazom][idspace]   ghost offline: id=%u spawn_id=%d %s parent=%u",
                u32(id), int(g->m_tSpawnID), g->s_name.c_str(), u32(g->ID_Parent));
        }

        xrr_diag_note_released_id(id, live);   // XRR_DIAG: arms the adopt-side tap
        xrr_release_entity(id);
        ++released;
    }
    Msg("[xrRazom][idspace] STATIC_LIVE_SET: released %u ghost statics "
        "(%u ONLINE / %u offline, %u candidates, %u beyond host bitset, host set %u bits)",
        released, online_released, released - online_released,
        static_cast<u32>(ghosts.size()), out_of_range, bit_count);

    // ── [spawn]-children sweep ───────────────────────────────────────────────
    // spawn_supplies children are minted at world creation with m_tSpawnID = -1,
    // invisible to the reconcile above, and squat exactly the ids a mature host
    // has recycled. Their contents are never authoritative on a peer — the
    // container channel overwrites them box by box — so release them all here;
    // contents refill on first open via CONTAINER_REQUEST.
    // Excluded by construction: creature-parented inventories, free-standing
    // items, and runtime stashes (spawn_id -1 parent fails the registry-parent test).
    xr_vector<u16> children;
    for (const auto& kv : alife->objects().objects())
    {
        CSE_ALifeDynamicObject* o = kv.second;
        if (!o) continue;
        if (o->m_tSpawnID != ALife::_SPAWN_ID(-1)) continue;   // registry static: handled above
        if (o->ID_Parent == ALife::_OBJECT_ID(-1)) continue;   // free-standing
        if (o->cast_creature_abstract()) continue;
        // all.spawn residue only. Replicated container content carries
        // flCanSave=FALSE (the same save-path exclusion every other mirror class
        // uses); spawn_supplies keep the CSE ctor's all-bits default. This sweep
        // runs on every world entry, but a registry that survived a cross-level
        // transition has no residue left — without this test the only thing
        // still matching the filter is the container channel's own work.
        if (!o->can_save()) continue;
        CSE_ALifeDynamicObject* p = alife->objects().object(o->ID_Parent, true);
        if (!p) continue;
        if (p->m_tSpawnID == ALife::_SPAWN_ID(-1)) continue;   // runtime parent (stash, ...)
        if (p->cast_creature_abstract()) continue;             // actor/avatar/NPC inventory
        children.push_back(o->ID);
    }

    u32 swept = 0, swept_online = 0;
    for (u16 id : children)
    {
        // Re-validate per release, same as the ghost drain above.
        CSE_Abstract* c = alife->objects().object(id, true);
        if (!c) continue;

        const bool live = (g_pGameLevel && Level().Objects.net_Find(id) != nullptr);
        if (swept < 32)
            Msg("[xrRazom][idspace]   swept child: id=%u %s parent=%u%s",
                u32(id), c->s_name.c_str(), u32(c->ID_Parent), live ? " (ONLINE)" : "");

        xrr_diag_note_released_id(id, live);   // XRR_DIAG: arms the adopt-side tap
        xrr_release_entity(id);
        ++swept;
        if (live) ++swept_online;
    }
    if (!children.empty())
        Msg("[xrRazom][idspace] STATIC_LIVE_SET: swept %u [spawn]-children of live statics "
            "(%u ONLINE, %u candidates)",
            swept, swept_online, static_cast<u32>(children.size()));

    // Every ONLINE release above queued a GE_DESTROY for its client object; the
    // loopback delivers those into game_events synchronously (xrServer::SendTo_LL
    // -> Level().OnMessage), so they are all pending right now. Drain them before
    // returning: the adopt sweeps riding behind this message re-issue these ids,
    // and an undrained destroy leaves the doomed CObject exported by net_Export
    // under an id whose server CSE is already someone else — a Process_update
    // size-mismatch fatal. The drain flips getDestroy() on the doomed objects
    // (net_Export skips those) while keeping the synchronous same-tick ordering
    // the sweeps depend on.
    if ((online_released || swept_online) && g_pGameLevel)
        Level().ProcessGameEvents();
}

// Peer side: destroy the same-ID local copy of a host-released static. The
// section fingerprint guards against a stale entry (id since recycled locally)
// killing an unrelated object. Handles online (GE_DESTROY via
// xrr_release_entity) and offline (direct alife release) copies alike — the
// peer may be on a different level than the released object.
void xrr_handle_static_released(XrrReader& rd)
{
    const u16 count = rd.r_u16();
    if (!ai().get_alife()) return;

    u16 applied = 0;
    for (u16 i = 0; i < count && rd.good(); ++i)
    {
        const u16 id = rd.r_u16();
        XrrStrView section = rd.r_str();

        // Before the presence test, not after: a seed fixture can be sitting in
        // the retry queue exactly BECAUSE it has no local entity yet, and a
        // release the host issues while it waits must cancel it. Otherwise the
        // ghost sweep frees the id, the retry drain finds it free, and the
        // deleted fixture is resurrected on the peer.
        xrr::worldseed::forget_pending_retry(id);
        xrr::worldseed::forget_pending_mutation(id);
        XrrZoneStateSync::forget(id);

        CSE_Abstract* se = ai().alife().objects().object(id, true);
        if (!se) continue;   // already gone locally
        if (0 != std::strncmp(se->s_name.c_str(), section.ptr, section.len)
            || se->s_name.size() != section.len)
        {
            Msg("![xrRazom][idspace] STATIC_RELEASED id=%u section mismatch (local=%s wire=%.*s) — skipped",
                u32(id), se->s_name.c_str(), (int)section.len, section.ptr);
            continue;
        }
        xrr_release_entity(id);
        ++applied;
    }
    if (count > 1 || applied)
        Msg("[xrRazom][idspace] STATIC_RELEASED: %u/%u applied", applied, count);
}

void xrr_on_alife_entity_release(class CSE_Abstract* se)
{
    if (!se) return;
    XrrNetManager* mgr = XrrNetManager::get();

    if (!mgr || !mgr->is_session_active() || !mgr->is_host()) return;
    // Guard against a release flood during level-unload teardown (g_pGameLevel
    // goes null first), matching xrr_on_alife_npc_offline. Real in-game releases
    // (corpse cleanup, scripted despawn) always run with the level up.
    if (!g_pGameLevel) return;

    // Creatures only below — items/physics/world objects release through their
    // own channels... except generic STATICS, which had none (§3.3.5). Statics
    // are spawn-registry objects (m_tSpawnID != 0xffff; spawn_item dynamics set
    // 0xffff), discriminated here before the creature filter.
    if (!se->cast_creature_abstract())
    {
        // m_tSpawnID lives on CSE_Abstract (xrServer_Object_Base.h:98).
        // The seed-set widening: runtime-mint fixtures are the m_tSpawnID==-1
        // complement — WORLD_OBJECT_REMOVE can't carry their destroy (peers
        // ignore it for seed-owned identity copies, since that message
        // conflates offline with destroy), and the non-PHSkeleton classes
        // (inventory boxes, zones, level changers) never had a remove voice
        // at all. A runtime PHSkeleton destroy now double-voices with
        // WORLD_OBJECT_REMOVE — same fingerprinted-no-op redundancy all.spawn
        // PHSkeleton destroys already have.
        if (se->m_tSpawnID != ALife::_SPAWN_ID(-1) || xrr_is_static_world_seed_se(se))
            xrr_broadcast_static_released(static_cast<u16>(se->ID), se->s_name.c_str());
        return;
    }

    const u16 id = static_cast<u16>(se->ID);
    if (mgr->is_player_dummy_local(id)) return;   // proxy teardown owns dummy release

    mgr->ai_broadcast().prune_entity(static_cast<u32>(id));
    mgr->corpse_broadcast().on_object_removed(static_cast<u16>(id));  // stop streaming a released corpse
    mgr->rpc_entity_released(static_cast<u32>(id));
}

// Defined below; forward-declared so xrr_on_entity_die can take the immediate
// path for empty-handed dead NPCs without going via the pending-death-drop map.
void xrr_finalize_corpse(u16 npc_id);

// ── Engine bridge: entity died ────────────────────────────────────────────────
// Replaces RegisterScriptCallback("npc_on_death_callback", on_npc_death) from
// xrr_net_server.script. Fires for every CEntityAlive::Die — actor death is
// excluded so vanilla single-player flow is untouched.

void xrr_on_entity_die(CGameObject* victim)
{
    if (!victim) return;
    // Wounded co-op cleanup for the LOCAL actor's real death (self-gating:
    // no-op unless the victim is the wounded local player).
    xrr_wounded_notify_death(victim);
    if (smart_cast<CActor*>(victim)) return;

    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_session_active()) return;

    mgr->phys_broadcast().on_object_destroyed(victim->ID());

    // PDA cleanup runs on both sides. Peer-side drops role_tracked entries
    // for the dying NPC and removes leftover map markers; host-side is a
    // no-op (engine cleans its own map locations on despawn).
    XrrPdaSync::on_entity_died(victim->ID());

    if (mgr->is_host())
    {
        Msg("[xrRazom] xrr_on_entity_die HOST: id=%u section=%s",
            victim->ID(), victim->cNameSect().c_str());

        mgr->ai_broadcast().prune_entity(static_cast<u32>(victim->ID()));

        // Player dummy death is driven by PLAYER_DIED, not NPC_DIED — skip to
        // avoid double-Die() on peers when the proxy is killed via PLAYER_DIED.
        if (mgr->is_player_dummy_local(victim->ID())) return;

        // Loot generation + corpse broadcast must wait until CStalkerActionDead
        // has physically dropped the active-slot weapon (up to ~500 ms death-grip
        // burst + 1 tick for SetDropManual → DropItem). Broadcasting earlier
        // sends a snapshot with the weapon still in the corpse's inventory; a
        // later snapshot then says it's gone, and the peer's reconcile destroys
        // the lingering child item — same id can ride two destroy pipelines in
        // consecutive ticks and trigger a physics use-after-free
        // (physics_game.cpp:192). If the NPC has an active-slot item we defer
        // and let xrr_on_inventory_owner_item_drop (or the 1.5 s fallback)
        // finalize; otherwise we finalize immediately.
        if (CAI_Stalker* st = smart_cast<CAI_Stalker*>(victim))
        {
            const bool has_active_item =
                st->inventory().GetActiveSlot() != NO_ACTIVE_SLOT
                && st->inventory().ActiveItem() != nullptr;

            if (has_active_item)
                mgr->mark_pending_death_drop(victim->ID());
            else
                xrr_finalize_corpse(victim->ID());
        }

        mgr->rpc_npc_died(victim->ID());

        // Start streaming the corpse's ragdoll so peers see the same fall and
        // resting pose, and reactions (push/shot/grenade) echo back. Tolerant of
        // the ragdoll shell not being active yet — the tick re-validates and the
        // 1 Hz scan is the safety net. Player-dummy proxies are filtered inside
        // the corpse channel (their death is PLAYER_DIED).
        mgr->corpse_broadcast().register_corpse(victim->ID());
        return;
    }

    // Peer side: if a mirror NPC died locally (anomaly, friendly fire, etc.),
    // notify the host so it kills the authoritative copy. Replaces the Lua
    // on_mirrored_npc_death callback — all calls here are C++ (no Lua trip).
    // Echo prevention: when NPC_DIED arrives from host, its handler calls
    // move_to_dead() before Die(), so is_mirror() returns false here.
    if (!mgr->mirrors().is_mirror(victim->ID())) return;
    if (mgr->is_player_dummy_local(victim->ID())) return;   // avatar death is PLAYER_DIED
    mgr->rpc_peer_npc_killed(victim->ID());
}

// ── Corpse finalize ──────────────────────────────────────────────────────────
// Runs the Lua side of corpse-loot generation (create_release_item +
// actor_on_loot_money) via the xrr_corpse_finalize functor, then schedules the
// deferred container broadcast. The 250 ms delay inside
// xrr_schedule_corpse_broadcast covers the alife spawn-tick + ItemProcessor
// condition pass for newly-created items. Called from two sites:
//   1. xrr_on_inventory_owner_item_drop — canonical post-drop signal for NPCs
//      with an active-slot item.
//   2. xrr_on_entity_die immediate branch — empty-handed NPCs.
//   3. XrrNetManager::tick_pending_death_drops — 1.5 s deadline fallback.

void xrr_finalize_corpse(u16 npc_id)
{
    luabind::functor<void> fn;
    if (ai().script_engine().functor("xrr_corpse_finalize", fn))
        fn(static_cast<u32>(npc_id));
    xrr_schedule_corpse_broadcast(npc_id);
}

// ── Engine bridge: inventory-owner item drop ─────────────────────────────────
// Engine fires this for every DropItem detach (CInventory::DropItem →
// m_pOwner->OnItemDrop). We only care about the post-death drop on the host:
// the active-slot weapon physically leaving a dead NPC's inventory. Filters:
//   - host-only
//   - !just_before_destroy (excludes our own xrr_force_destroy_object orphan
//     path which calls DropItem(true, true))
//   - owner is a dead CEntityAlive (excludes alive actor / NPC inventory ops)
//   - owner is not a mirror (defensive; mirrors never run on host anyway)
//   - owner is in the pending-death-drop set (excludes loot-step ammo releases
//     that fire OnItemDrop as side effects of xrr_finalize_corpse itself)
// On pass: clear the pending entry FIRST so the subsequent
// create_release_item's own DropItem callbacks short-circuit, then finalize.

void xrr_on_inventory_owner_item_drop(CInventoryOwner* owner,
                                      CInventoryItem* /*item*/,
                                      bool just_before_destroy)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host()) return;
    if (just_before_destroy) return;

    CGameObject* go = smart_cast<CGameObject*>(owner);
    if (!go) return;
    if (xrr_is_mirror_npc(go->ID())) return;

    CEntityAlive* alive = smart_cast<CEntityAlive*>(go);
    if (!alive || alive->g_Alive()) return;

    if (!mgr->is_pending_death_drop(go->ID())) return;
    mgr->clear_pending_death_drop(go->ID());

    Msg("[xrRazom] death-drop hook: finalizing corpse id=%u after active-item drop",
        go->ID());
    xrr_finalize_corpse(go->ID());
}

// ── Engine bridge: crow died ─────────────────────────────────────────────────
// CAI_Crow inherits CEntity (not CEntityAlive), so xrr_on_entity_die never
// fires for crows. This dedicated bridge handles both sides:
//   Host: broadcast NPC_DIED so peers ragdoll the mirror crow.
//   Peer: send PEER_NPC_KILLED if this is a mirror crow we received from host.

void xrr_on_crow_die(CGameObject* crow)
{
    if (!crow) return;

    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_session_active()) return;

    if (mgr->is_host())
    {
        mgr->rpc_npc_died(crow->ID());
    }
    else
    {
        if (!mgr->mirrors().is_mirror(crow->ID())) return;

        // Move to the corpse set first so the NPC_DIED that bounces back
        // from host doesn't re-fire Die() or echo PEER_NPC_KILLED.
        mgr->mirrors().move_to_dead(crow->ID());
        mgr->rpc_peer_npc_killed(crow->ID());
    }
}
