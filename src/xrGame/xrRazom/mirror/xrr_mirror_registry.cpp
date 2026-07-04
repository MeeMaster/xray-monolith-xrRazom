#include "stdafx.h"
#include "pch_script.h"
#include "xrr_mirror_registry.h"
#include "xrr_mirror_apply.h"   // xrr_erase_monster_ability_state
#include "../net/xrr_net_manager.h"
#include "../net/xrr_net_rpc.h"       // XrrMsgType::PEER_VISIBLE_SET (plan 6 send)
#include "../core/xrr_buf.h"          // XrrWriter — PEER_VISIBLE_SET payload
#include "../core/xrr_engine_bridge.h"
#include "../core/xrr_perf_stats.h"   // crow_forced / sched_bubble counters
#include "../ai/xrr_ai_broadcast.h"   // alive-NPC registry — crow-set population
#include "../player/xrr_player_lean.h"
#include "../sync/xrr_entity_release.h"
#include "../sync/xrr_sync_uid.h"
#include "../../xrEngine/xr_object_list.h"  // net_Find — crow-set rebuild
#include "../../xrEngine/gamemtllib.h"      // fVisTransparencyFactor — occlusion wedge
#include "../../xrEngine/vis_common.h"      // vis_data::hom_frame — peer render-visibility
#include <algorithm>                  // nth_element — xrr_crow_cap
#include "ai_space.h"
#include "alife_simulator.h"
#include "alife_object_registry.h"
#include "Actor.h"               // Actor() — target of mirror→actor goodwill
#include "relation_registry.h"   // RELATION_REGISTRY().SetGoodwill (mirror crosshair colour)

// ── Host-side sync-uid allocator (xrr_sync_uid.h) ────────────────────────────
// Lives here next to xrr_nearest_actor_distance — both are host-side free
// helpers that physically belong to the same TU as the mirror registry. Monotonic
// u32, never reused within a session; uid 0 = none. See header for the rationale.
namespace {
    u32                          s_next_uid = 1;
    std::unordered_map<u32, u32> s_host_to_uid;   // host server id → uid
    std::unordered_map<u32, u32> s_uid_to_host;   // uid → host server id
}

u32 xrr_uid_for_host_id(u32 host_id)
{
    auto it = s_host_to_uid.find(host_id);
    if (it != s_host_to_uid.end())
        return it->second;
    const u32 uid = s_next_uid++;
    s_host_to_uid[host_id] = uid;
    s_uid_to_host[uid]     = host_id;
    return uid;
}

u32 xrr_host_id_for_uid(u32 uid)
{
    auto it = s_uid_to_host.find(uid);
    return (it != s_uid_to_host.end()) ? it->second : u32(0);
}

void xrr_release_uid_for_host_id(u32 host_id)
{
    auto it = s_host_to_uid.find(host_id);
    if (it == s_host_to_uid.end())
        return;
    s_uid_to_host.erase(it->second);
    s_host_to_uid.erase(it);
}

void xrr_sync_uid_reset()
{
    s_host_to_uid.clear();
    s_uid_to_host.clear();
    s_next_uid = 1;
}

// ── Mirror registry ──────────────────────────────────────────────────────────
// Authoritative registration / lookup for peer-side mirror NPCs and player
// dummies. xrr_is_mirror_npc() is the canonical check used in engine hooks
// (shedule_Update, UpdateCL) to suppress AI and enable the sync path for peer
// mirror entities. We deliberately do NOT use Local()/Remote() flags — those
// gate dormant vanilla MP paths (net_Export R_ASSERT, net_Relevant,
// MakeUpdatePackets) that must not activate in Anomaly's single-player context.
//
// Subsystems split across sibling .cpps:
//   xrr_mirror_weapon.cpp   — refill/release/ensure + slot activation drain
//   xrr_mirror_torch.cpp    — torch spawn/release + apply/drain
//   xrr_mirror_detector.cpp — detector mesh + arm pose
//   xrr_mirror_spawn.cpp    — pending mirror spawn/setup + peer grenade drain
//
// Peer/host hit RPC senders and host-side relay live in
// net/xrr_rpc_npc_hit.cpp alongside the receive-side handlers.

bool MirrorRegistry::is_mirror(u16 client_id) const
{
    return m_client_ids.count(client_id) != 0;
}

void MirrorRegistry::add(u32 sync_uid, u32 host_id, u16 client_id)
{
    m_client_ids.insert(client_id);
    if (sync_uid != 0)
    {
        m_uid_to_client[sync_uid]  = client_id;
        m_client_to_uid[client_id] = sync_uid;
    }
    m_host_to_client[host_id] = client_id;
    m_client_to_host[client_id] = host_id;
}

void MirrorRegistry::remove_client(u16 client_id)
{
    // Capture the weapon/torch entity ids BEFORE releasing them. release_weapon
    // and release_torch GE_DESTROY these items (and erase their tracking maps),
    // but the child loop below iterates se->children — which STILL lists them
    // this tick, because GE_DESTROY is async and the CSE child list isn't pruned
    // until the event processes. Re-releasing the same id queues a SECOND
    // GE_DESTROY: the engine frees the CSE/id twice, orphaning the live CObject
    // and recycling its id under it — surfacing as "entity not found" reject spam
    // and a dangling ph_ref_object crash in the MT-thread physics collision step.
    // So skip them in the loop; they are already torn down exactly once above.
    const auto wit = m_weapons.find(client_id);
    const u16  weapon_item = (wit != m_weapons.end()) ? wit->second.item_id : u16(-1);
    const auto tit = m_torches.find(client_id);
    const u16  torch_item  = (tit != m_torches.end()) ? tit->second.item_id : u16(-1);

    release_weapon(client_id);
    release_torch(client_id);
    release_prop(client_id);

    const CALifeSimulator* ca = ai().get_alife();
    if (ca)
    {
        CSE_Abstract* se = ca->objects().object(client_id, true);
        if (se)
        {
            // The NPC itself is NOT destroyed here (it survives as a corpse on
            // death; the ENTITY_RELEASED caller GE_DESTROYs it). xrr_release_entity
            // sends GE_DESTROY for online children — each is detached from the
            // parent's children list cleanly, so a later parent cascade finds no
            // stale entries. (Was: raw release orphaned the live child CObjects +
            // recycled their ids, and produced "entity not found" reject spam.)
            // Copy: the release path mutates se->children in-place.
            const xr_vector<u16> children_copy = se->children;
            for (u16 child_id : children_copy)
            {
                if (child_id == weapon_item || child_id == torch_item)
                    continue;   // already GE_DESTROYed by release_weapon/release_torch
                xrr_release_entity(child_id);
            }
        }
    }

    xrr_invalidate_player_lean(client_id);

    m_client_ids.erase(client_id);

    // Erase the host-id maps — but only clear the forward entry if it still points
    // to THIS client. A recycled host_id may already have been re-pointed to a newer
    // mirror (online beat a delayed release); tearing this older/dead client down
    // must not nuke the live one's mapping. (The uid path below has no such hazard —
    // uids are never reused — which is the whole point of the rework.)
    auto hit = m_client_to_host.find(client_id);
    if (hit != m_client_to_host.end())
    {
        const u32 h = hit->second;
        auto fwd = m_host_to_client.find(h);
        if (fwd != m_host_to_client.end() && fwd->second == client_id)
            m_host_to_client.erase(fwd);
        m_client_to_host.erase(hit);
    }
    for (auto dit = m_dead_host_to_client.begin(); dit != m_dead_host_to_client.end(); )
    {
        if (dit->second == client_id) dit = m_dead_host_to_client.erase(dit);
        else ++dit;
    }

    // Erase the uid maps (primary identity).
    auto uit = m_client_to_uid.find(client_id);
    if (uit != m_client_to_uid.end())
    {
        m_uid_to_client.erase(uit->second);
        m_client_to_uid.erase(uit);
    }

    m_last_flags.erase(client_id);
    m_last_body_state.erase(client_id);
    m_last_mental_state.erase(client_id);
    xrr_erase_monster_ability_state(client_id);
}

void MirrorRegistry::remove(u32 host_id)
{
    const u16 cid = client_id_including_dead(host_id);
    if (cid != u16(-1))
        remove_client(cid);
    else
        m_dead_host_to_client.erase(host_id);   // stale dead entry, no live client
}

void MirrorRegistry::remove_by_uid(u32 sync_uid)
{
    auto it = m_uid_to_client.find(sync_uid);
    if (it != m_uid_to_client.end())
        remove_client(it->second);
}

void MirrorRegistry::move_to_dead(u32 host_id)
{
    auto it = m_host_to_client.find(host_id);
    if (it == m_host_to_client.end())
        return;   // not a live mirror — leave any existing dead mapping intact

    const u16 client_id = it->second;

    // The mirror becomes a corpse — do NOT wipe its inventory here. The corpse keeps
    // its items and reconcile_container (CONTAINER_CONTENTS, which the host defers
    // until the dropped weapon has physically left the NPC) is authoritative for
    // corpse loot: it keeps matched items, spawns host-only loot, and releases surplus
    // — including the active weapon the host dropped to the world via WORLD_ITEM_SPAWN.
    // The peer generates no loot of its own (death_manager NOP'd in xrr_patch_client),
    // and a dead NPC has no brain so CStalkerActionDead never runs to drop a duplicate
    // weapon locally. The old wipe (release_weapon + the full child loop in remove())
    // was an early-dev leftover: it double-freed the weapon/torch and forced reconcile
    // to respawn the entire corpse (kept=0 spawned=N).
    //
    // Torch/prop are visual lifecycles, not loot — release them. The torch must
    // enable(false) to detach cleanly from the parent attachment owner, otherwise
    // CAttachmentOwner::net_Destroy R_ASSERTs on level unload.
    release_torch(client_id);
    release_prop(client_id);

    // Forget the live weapon tracking WITHOUT destroying the weapon: it stays on the
    // corpse for reconcile to own, and this makes the WORLD_ITEM_SPAWN-side
    // release_weapon a no-op so the weapon is released exactly once (by reconcile).
    m_weapons.erase(client_id);

    // Stop treating it as a LIVE mirror: AI-state deltas no longer apply, and
    // xrr_on_entity_die must see is_mirror()==false during Die() so it doesn't misreport
    // the peer as the killer. Keep the id mapping in the dead table so corpse container
    // sync can still translate host->client ids (client_id_including_dead).
    xrr_invalidate_player_lean(client_id);
    m_client_ids.erase(client_id);
    m_client_to_host.erase(client_id);
    m_last_flags.erase(client_id);
    m_last_body_state.erase(client_id);
    m_last_mental_state.erase(client_id);
    xrr_erase_monster_ability_state(client_id);
    m_host_to_client.erase(it);

    m_dead_host_to_client[host_id] = client_id;
}

void MirrorRegistry::clear()
{
    // Release all mirror weapon alife entities before clearing the registry.
    // A bare clear() discards IDs without releasing, leaving weapon items live and
    // parented to their stalker when level teardown fires setDestroy — that causes
    // "incorrect destroy sequence" errors and a crash during level unload.
    // This teardown path always runs while the level is still up (disconnect fires
    // before level destruction), so release_weapon's alife guards succeed.
    {
        xr_vector<u16> clients;
        clients.reserve(m_weapons.size());
        for (const auto& kv : m_weapons)
            clients.push_back(kv.first);
        for (u16 cid : clients)
            release_weapon(cid);
    }

    // Release all mirror torches before clearing — same alife-release reasoning
    // as mirror weapons above.
    {
        xr_vector<u16> clients;
        clients.reserve(m_torches.size());
        for (const auto& kv : m_torches)
            clients.push_back(kv.first);
        for (u16 cid : clients)
            release_torch(cid);
    }

    // Release all mirror cosmetic props — same alife-release reasoning.
    {
        xr_vector<u16> clients;
        clients.reserve(m_props.size());
        for (const auto& kv : m_props)
            clients.push_back(kv.first);
        for (u16 cid : clients)
            release_prop(cid);
    }

    // NPC entity + children release is NOT done here — these entities may be
    // online (active CObjects), and releasing them mid-frame crashes the engine.
    // No explicit release is needed: mirror NPCs spawn flCanSave=FALSE (never
    // serialized, so the autosave reload resurrects none) and the engine's
    // net_Stop/Unload destroys the live CObjects for free on quit/transition.

    for (u16 cid : m_client_ids)
        xrr_invalidate_player_lean(cid);

    m_client_ids.clear();
    m_uid_to_client.clear();
    m_client_to_uid.clear();
    m_host_to_client.clear();
    m_client_to_host.clear();
    m_dead_host_to_client.clear();
    m_last_flags.clear();
    m_last_body_state.clear();
    m_last_mental_state.clear();
    xrr_clear_monster_ability_state();
    m_weapons.clear();
    m_detector_sections.clear();
    m_torches.clear();
    m_props.clear();
    m_actor_goodwill.clear();
    m_pending_slot_activations.clear();
    m_pending_weapon_changes.clear();
    m_pending_torch_switches.clear();
    m_pending_spawns.clear();
    m_pending_setups.clear();
    m_pending_grenades.clear();
    m_pending_dead.clear();
    m_pending_released.clear();
    m_deferred_equipped.clear();
}

u16 MirrorRegistry::client_id(u32 host_id) const
{
    auto it = m_host_to_client.find(host_id);
    return (it != m_host_to_client.end()) ? it->second : u16(-1);
}

u32 MirrorRegistry::host_id(u16 client_id) const
{
    auto it = m_client_to_host.find(client_id);
    return (it != m_client_to_host.end()) ? it->second : u32(0);
}

u16 MirrorRegistry::client_id_by_uid(u32 sync_uid) const
{
    auto it = m_uid_to_client.find(sync_uid);
    return (it != m_uid_to_client.end()) ? it->second : u16(-1);
}

u32 MirrorRegistry::uid_of_client(u16 client_id) const
{
    auto it = m_client_to_uid.find(client_id);
    return (it != m_client_to_uid.end()) ? it->second : u32(0);
}

// ── Mirror→actor relation ────────────────────────────────────────────────────
// Apply the host-authoritative goodwill onto the local relation registry as
// mirror→actor. SetGoodwill (not Change) — the host sends the absolute value, so a
// replay is idempotent. No-op until the actor exists (early join frames).
static void apply_mirror_goodwill_toward_actor(u16 client_id, s32 goodwill)
{
    CActor* actor = Actor();
    if (!actor) return;
    RELATION_REGISTRY().SetGoodwill(client_id, actor->ID(), goodwill);
}

void MirrorRegistry::set_actor_goodwill(u32 sync_uid, s32 goodwill)
{
    if (sync_uid == 0) return;
    m_actor_goodwill[sync_uid] = goodwill;        // hold for a not-yet-online mirror
    const u16 cid = client_id_by_uid(sync_uid);
    if (cid != u16(-1))
        apply_mirror_goodwill_toward_actor(cid, goodwill);
}

void MirrorRegistry::apply_actor_goodwill(u16 client_id)
{
    const u32 uid = uid_of_client(client_id);
    if (uid == 0) return;
    auto it = m_actor_goodwill.find(uid);
    if (it != m_actor_goodwill.end())
        apply_mirror_goodwill_toward_actor(client_id, it->second);
}

u16 MirrorRegistry::client_id_including_dead(u32 host_id) const
{
    u16 cid = client_id(host_id);
    if (cid != u16(-1))
        return cid;
    auto it = m_dead_host_to_client.find(host_id);
    return (it != m_dead_host_to_client.end()) ? it->second : u16(-1);
}

u32 MirrorRegistry::host_id_including_dead(u16 client_id) const
{
    u32 hid = host_id(client_id);
    if (hid != u32(0))
        return hid;
    // O(n) scan over dead table — bounded by kills per session (typically < 50).
    for (const auto& kv : m_dead_host_to_client)
    {
        if (kv.second == client_id)
            return kv.first;
    }
    return u32(0);
}

// Bridge function — called from vanilla engine files (CustomMonster.cpp, ai_stalker.cpp).
// Kept out of xrr_net_manager.h so engine files include only xrr_engine_bridge.h.
bool xrr_is_mirror_npc(u16 id)
{
    XrrNetManager* mgr = XrrNetManager::get();
    return mgr && mgr->mirrors().is_mirror(id);
}

bool xrr_is_player_dummy(u16 id)
{
    XrrNetManager* mgr = XrrNetManager::get();
    return mgr && mgr->is_player_dummy_local(id);
}

// A peer-side mirror that has died (move_to_dead cleared it from the live set but
// its uid mapping persists). Used by CAI_Stalker::Hit / CBaseMonster::Hit to relay
// a peer's shot on a CORPSE to the host (which shoves the authoritative ragdoll;
// CORPSE_POSE streams the reaction back). Distinct from xrr_is_mirror_npc, which is
// false for corpses. No-op (false) outside an active session, so vanilla is untouched.
bool xrr_is_mirror_corpse(u16 id)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_session_active()) return false;
    MirrorRegistry& m = mgr->mirrors();
    return !m.is_mirror(id) && m.uid_of_client(id) != 0;
}

bool xrr_friendly_fire()
{
    XrrNetManager* mgr = XrrNetManager::get();
    return mgr && mgr->friendly_fire();
}

bool xrr_is_host()
{
    XrrNetManager* mgr = XrrNetManager::get();
    return !mgr || mgr->is_host();
}

bool xrr_is_peer_session()
{
    XrrNetManager* mgr = XrrNetManager::get();
    return mgr && mgr->is_session_active() && !mgr->is_host();
}

bool xrr_session_active()
{
    XrrNetManager* mgr = XrrNetManager::get();
    return mgr && mgr->is_session_active();
}

bool xrr_has_active_peers()
{
    XrrNetManager* mgr = XrrNetManager::get();
    return mgr && mgr->has_active_peers();
}

u32 xrr_player_dummy_ids(u16* out, u32 cap)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr) return 0;
    u32 n = 0;
    for (u32 host_id : mgr->player_dummy_host_ids())
    {
        if (n >= cap) break;
        out[n++] = u16(host_id);
    }
    return n;
}

void xrr_mirror_forget(u16 local_id)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr) return;
    u32 hid = mgr->mirrors().host_id(local_id);
    if (hid != 0) mgr->mirrors().remove(hid);
}

void xrr_send_entity_released(u16 host_id)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (mgr && mgr->is_session_active() && mgr->is_host())
        mgr->rpc_entity_released(host_id);
}

void xrr_tick(lua_State* L)
{
    if (XrrNetManager* mgr = XrrNetManager::get())
        mgr->update(L);
}

void xrr_on_local_actor_net_spawned()
{
    if (XrrNetManager* mgr = XrrNetManager::get())
        mgr->on_local_actor_net_spawned();
}

void xrr_on_alife_save(const char* save_name)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr) return;
    // Refresh live proxies' reputation/rank/goodwill into PeerDb so this save
    // persists current values, not the stale snapshot from the last peer
    // disconnect. Both calls no-op when not hosting / no peers connected.
    mgr->snapshot_all_proxy_relations();
    mgr->peer_db().save(save_name);
}

void xrr_on_alife_load(const char* game_name, bool loaded_from_save)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr) return;
    // Sidecar = single source of truth: PeerDb always mirrors the world that
    // was just created. See XrrNetManager::on_alife_load / bridge contract.
    mgr->on_alife_load(game_name, loaded_from_save);
}

// Peer-side hard invariant for the alife switch-online path (Stage E of the NPC
// lifecycle rework). See xrr_engine_bridge.h for the full contract. Block the
// peer's own native creatures/squads from going online; allow host-driven mirrors
// and player-dummy proxies; no-op on host / solo.
bool xrr_peer_blocks_online(u16 id)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_session_active() || mgr->is_host())
        return false;                          // host / solo — vanilla path untouched
    if (mgr->mirrors().is_mirror(id))          // host-driven mirror creature — allowed online
        return false;
    if (mgr->is_player_dummy_local(id))        // remote-player avatar proxy — allowed online
        return false;
    return true;                               // peer's own native creature/squad — block
}

bool xrr_should_hold_load()
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->pending_world_sync())
        return false;
    if (mgr->world_sync_ready())
    {
        // Full join bulk landed and mirror NPCs have spawned — release the hold
        // and disarm so subsequent frames (and a same-frame re-poll) don't re-hold.
        mgr->set_pending_world_sync(false);
        return false;
    }
    return true;
}

void xrr_on_host_save_load(const char* save_name)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (mgr) mgr->on_host_save_load(save_name);
}

void xrr_broadcast_game_saved(const char* save_name)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (mgr && mgr->is_host())
        mgr->broadcast_game_saved(save_name);
}

void xrr_send_peer_load_last_save_request()
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (mgr) mgr->send_peer_load_last_save_request();
}

#include "Level.h"
#include "entity_alive.h"

CEntityAlive* xrr_find_nearest_proxy(const Fvector& pos, float max_dist)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr) return nullptr;

    const auto& ids = mgr->player_dummy_host_ids();
    if (ids.empty()) return nullptr;

    CEntityAlive* best = nullptr;
    float best_dist_sq = max_dist * max_dist;

    for (u32 host_id : ids)
    {
        CObject* obj = Level().Objects.net_Find(u16(host_id));
        if (!obj) continue;
        CEntityAlive* ea = smart_cast<CEntityAlive*>(obj);
        if (!ea || !ea->g_Alive()) continue;
        float d_sq = pos.distance_to_sqr(ea->Position());
        if (d_sq < best_dist_sq)
        {
            best_dist_sq = d_sq;
            best = ea;
        }
    }
    return best;
}

float xrr_nearest_peer_dist_sq(const Fvector& pos)
{
    XrrNetManager* mgr = XrrNetManager::get();
    // Host-only: a peer never authoritatively simulates these NPCs (its copies are
    // AI-gated mirrors), so the bubble would only burn scheduler slots there. The
    // empty-cache check below also covers single-player / peerless host.
    if (!mgr || !mgr->is_host()) return -1.f;

    const xr_vector<XrrNetManager::PeerView>& pv = mgr->sched_peer_views();
    if (pv.empty()) return -1.f;

    float best = pv[0].pos.distance_to_sqr(pos);
    for (size_t i = 1; i < pv.size(); ++i)
    {
        const float d = pv[i].pos.distance_to_sqr(pos);
        if (d < best) best = d;
    }
    return best;
}

float xrr_nearest_actor_distance(const Fvector& obj_pos, float host_actor_dist)
{
    // -1 on a peer / single-player / peerless host → vanilla path untouched.
    const float peer_sq = xrr_nearest_peer_dist_sq(obj_pos);
    if (peer_sq < 0.f)
        return host_actor_dist;
    const float peer_dist = _sqrt(peer_sq);
    return (peer_dist < host_actor_dist) ? peer_dist : host_actor_dist;
}

// Crow tuning. An NPC is force-kept a full-framerate engine "crow" on the host when
// it's either inside the always-on CORE sphere of any peer (any direction — covers
// melee range and instant turns) or inside that peer's forward view WEDGE out to
// RADIUS. The wedge mirrors vanilla's "rendered → crow" rule but reconstructed from
// the peer's synced facing, so the host only pays full-framerate UpdateCL for NPCs
// the peer can actually render — not the whole sphere around them.
//
// COS2 is cos(half-angle)^2. The game's max FOV is 140 deg and full-140 users are
// rare, so we size the wedge to ~140 deg (half-angle 70, cos(70)^2 ~= 0.117) instead
// of a full hemisphere. The wedge is centered on the proxy's *body* facing, which
// tracks the camera yaw closely in first person — so a typical-FOV player (<=~100
// deg) still gets 20-30 deg of body-vs-camera margin per side, and only the rare
// full-140 user may see brief edge clipping when the body trails a fast camera turn.
// Widen toward a hemisphere with COS2 = 0, or narrow further by raising COS2 (a
// tighter wedge wants re-centering on the synced aim yaw first). Beyond RADIUS, or
// behind the peer outside the core, NPCs fall back to schedule-rate UpdateCL.
static const float XRR_PEER_CROW_CORE_SQ   =  25.f *  25.f;
static const float XRR_PEER_CROW_RADIUS_SQ = 100.f * 100.f;
static const float XRR_PEER_CROW_COS2      = 0.117f;   // ~140 deg wedge — see above

// Scope crow tier: when a peer is scoped/glassing (x8/x10 / binoculars), extend the
// force-sim bubble down a thin, long sightline so distant scoped targets advance their
// locomotion per-frame on the host (the broadcast scope tier is useless if the host
// integrates them at schedule rate). Mirror of XRR_SCOPE_TX_* in xrr_ai_broadcast.h —
// keep the two in sync. Narrow wedge → few NPCs → bounded host CPU cost.
static const float XRR_PEER_SCOPE_CROW_RADIUS_SQ = 600.f * 600.f;
static const float XRR_PEER_SCOPE_CROW_COS2      = 0.933f;   // cos(15 deg)^2 → ~30 deg wedge

// ── Per-frame crow set (plan 2 Stage A/B) ────────────────────────────────────
// The old xrr_peer_wants_crow(pos) was a PULL test: every AlwaysTheCrow call
// redid the peer loop + wedge math, and nothing had a global view of how many
// NPCs were being force-crowed. Inverted: one geometry pass per frame
// (xrr_crow_set_rebuild, from XrrNetManager::update) classifies the broadcast's
// alive-NPC registry against each PeerView and fills a membership set;
// AlwaysTheCrow becomes an O(1) id lookup. Same per-(NPC, peer) geometry as
// before — verbatim in crow_classify — so with the cap off the set is exactly
// the population the old test answered true for.

enum class CrowVerdict : u8 { None, Core, Wedge, Scope };

static CrowVerdict crow_classify(const Fvector& pos, const XrrNetManager::PeerView& v,
                                 float& out_d_sq)
{
    Fvector to;
    to.sub(pos, v.pos);
    const float d_sq = to.square_magnitude();
    out_d_sq = d_sq;
    if (d_sq < XRR_PEER_CROW_CORE_SQ) return CrowVerdict::Core;  // close: any angle

    const bool within_normal = (d_sq <= XRR_PEER_CROW_RADIUS_SQ);
    const bool within_scope  = (v.scoped && d_sq <= XRR_PEER_SCOPE_CROW_RADIUS_SQ);
    if (!within_normal && !within_scope) return CrowVerdict::None;  // beyond all reach

    // Unknown facing → can't form a wedge; fall back to the sphere, but only within
    // the normal radius (never omnidirectionally crow the long scope range).
    if (v.fwd.x == 0.f && v.fwd.z == 0.f)
        return within_normal ? CrowVerdict::Wedge : CrowVerdict::None;

    // Horizontal wedge test, sqrt-free. fwd is unit-length in XZ, so
    // dot == horiz_dist * cos(angle); compare squared against cos2 * horiz_sq.
    const float dot = to.x * v.fwd.x + to.z * v.fwd.z;
    if (dot <= 0.f) return CrowVerdict::None;                      // behind the peer
    const float horiz_sq = to.x * to.x + to.z * to.z;

    // Normal ~140 deg wedge — bounded to the 100 m reach.
    if (within_normal && dot * dot >= XRR_PEER_CROW_COS2 * horiz_sq)
        return CrowVerdict::Wedge;
    // Scope tier: thin ~30 deg sightline extended to the scope reach.
    if (within_scope && dot * dot >= XRR_PEER_SCOPE_CROW_COS2 * horiz_sq)
        return CrowVerdict::Scope;
    return CrowVerdict::None;
}

namespace {
    std::unordered_set<u16> s_crow_set;
}

// Console "xrr_crow_cap" (0 = off): per-peer cap on NORMAL-wedge crows — the K
// nearest are kept. Core-sphere (melee range) and scoped-sightline (300 m+
// zoomed combat) members are EXEMPT and never counted against K, so capping
// can never degrade close-quarters or long-range-scope fidelity (plan 2 B).
int g_xrr_crow_cap = 0;

// Console "xrr_crow_occl" (0 = off): occlusion-aware wedge (plan 2 Stage C).
// Vanilla only crows a 30–100 m NPC that was recently RENDERED (hom_frame in
// CObject::UpdateCL) — HOM occluders are designer-authored solids, so fences /
// gratings / glass / bushes never occlude. Our wedge can't query HOM from the
// peer's viewpoint, so it uses the AI-VISION primitive instead: a RayQuery
// whose callback multiplies per-hit SGameMtl::fVisTransparencyFactor until the
// accumulated visibility drops below a threshold (the exact mechanism stalker
// perception uses — see feel_vision_callback / ray_query_callback). Static
// geometry only; see-through materials are flagged transparent in mtl configs,
// so the fence case matches vanilla by the same data vanilla AI uses.
// Applies to NORMAL-wedge candidates only; core sphere and scoped sightline
// are exempt (a scope should track a target ducking behind cover).
int g_xrr_crow_occl = 0;

// Visibility threshold: matches the stalker-vision default order
// (visual_memory_manager transparency_threshold ≈ 0.25; HUD pick uses 0.34).
static const float XRR_OCCL_VIS_THR   = 0.25f;
static const u32   XRR_OCCL_TTL_MS    = 500;  // re-test cadence per (peer, NPC)
static const u32   XRR_OCCL_GRACE_MS  = 700;  // stay crowed this long past last visible verdict
static const u32   XRR_OCCL_RAY_BUDGET = 8;   // max rays per frame (rebuild)

namespace {

struct OcclRay { float vis; };

BOOL xrr_occl_ray_cb(collide::rq_result& result, LPVOID params)
{
    OcclRay* p = static_cast<OcclRay*>(params);
    if (result.O) return TRUE;  // rqtStatic — dynamic hits shouldn't occur; ignore
    CDB::TRI* T = Level().ObjectSpace.GetStaticTris() + result.element;
    p->vis *= GMLib.GetMaterialByIdx(T->material)->fVisTransparencyFactor;
    return p->vis > XRR_OCCL_VIS_THR;  // keep tracing while still see-through
}

bool xrr_occl_ray_visible(const Fvector& eye, const Fvector& target)
{
    Fvector d;
    d.sub(target, eye);
    const float range = d.magnitude();
    if (range < EPS_L) return true;
    d.div(range);

    OcclRay p{ 1.f };
    collide::ray_defs RD(eye, d, range, CDB::OPT_CULL, collide::rqtStatic);
    static collide::rq_results s_rqr;  // reused scratch — main thread only
    s_rqr.r_clear();
    Level().ObjectSpace.RayQuery(s_rqr, RD, xrr_occl_ray_cb, &p, nullptr, nullptr);
    return p.vis > XRR_OCCL_VIS_THR;
}

// Per-(peer hid, NPC id) verdict cache. Key = (peer_hid << 16) | npc_id — both
// are u16-range engine ids. Entries re-test every TTL under the shared per-
// frame ray budget; an NPC stays crow-eligible until GRACE has elapsed since
// its last visible verdict (brief doorframe occlusion doesn't strobe). Never-
// tested candidates are visible by construction (never under-simulate first).
// Recycled ids can inherit a ≤TTL-stale verdict — self-heals on the next test.
struct OcclEntry { u32 next_test_ms; u32 last_visible_ms; };
std::unordered_map<u32, OcclEntry> s_occl_cache;

// True → candidate counts as visible (crow-eligible) for this peer.
bool xrr_occl_check(u32 peer_hid, u16 npc_id, const Fvector& peer_pos,
                    const Fvector& npc_pos, u32 now, u32& ray_budget)
{
    const u32 key = (peer_hid << 16) | npc_id;
    OcclEntry& e = s_occl_cache[key];
    if (e.last_visible_ms == 0) e.last_visible_ms = now;  // fresh entry → visible

    if (now >= e.next_test_ms && ray_budget > 0)
    {
        --ray_budget;
        ++xrr_stats().occl_rays;
        e.next_test_ms = now + XRR_OCCL_TTL_MS;
        Fvector eye = peer_pos;  eye.y    += 1.6f;  // proxy position is at feet
        Fvector tgt = npc_pos;   tgt.y    += 0.9f;  // chest-ish; low monsters just read visible more often
        if (xrr_occl_ray_visible(eye, tgt))
            e.last_visible_ms = now;
    }
    return now - e.last_visible_ms <= XRR_OCCL_GRACE_MS;
}

} // namespace

// ── Peer-reported render visibility (plan 6) ─────────────────────────────────
// The peer's own renderer already computes real frustum + HOM visibility of the
// host's NPCs (its local mirror clones). Instead of the host approximating that
// with the occlusion-blind wedge, the peer reports the host-ids it actually drew
// this frame and the host crows exactly those (∪ a host-computed core sphere).
// This transports the peer's real HOM result — it does not reconstruct it.
// Peer→host only; the host consumes it under xrr_crow_source=1, else the wedge
// path is byte-for-byte untouched.

int g_xrr_crow_source = 0;

static const u32   XRR_VIS_GRACE_MS    = 700;  // per-id: crow this long after last seen in a set
static const u32   XRR_VIS_STALE_MS    = 500;  // per-peer: no set for this long → wedge fallback
static const u32   XRR_VIS_RENDER_TOL  = 3;    // "drawn within N frames" recency tolerance
static const float XRR_VIS_MAX_DIST_SQ = 200.f * 200.f;  // don't crow far background NPCs

namespace {
    // host_id → time (ms) this id last appeared in a set, for per-id grace.
    struct PeerVisState { u32 last_recv_ms = 0; std::unordered_map<u16, u32> vis; };
    std::unordered_map<u32, PeerVisState> s_peer_vis;   // keyed by proxy host-id (== PeerView.hid)
}

void xrr_peer_visible_set_receive(u32 peer_hid, const u16* ids, u32 count)
{
    const u32 now = Device.dwTimeGlobal;
    PeerVisState& p = s_peer_vis[peer_hid];
    p.last_recv_ms = now;
    for (u32 i = 0; i < count; ++i)
        p.vis[ids[i]] = now;
    // Bound the per-peer map: drop ids not seen within the grace window.
    if (p.vis.size() > 256)
        for (auto it = p.vis.begin(); it != p.vis.end(); )
        {
            if (now - it->second > XRR_VIS_GRACE_MS) it = p.vis.erase(it);
            else ++it;
        }
}

// Peer-side producer: collect the host-ids of mirrors the peer's own renderer
// drew this frame. renderable_Render stamps hom_frame = dwFrame on a real draw
// (a PAST frame during the logic phase this runs in); HOM-culled objects keep a
// FUTURE re-test stamp (>= dwFrame). So "drawn recently" = hom_frame in the
// recent past window. (Flag choice hom_frame vs accept_frame — confirm in-game
// against a known wall; plan 6 Stage A.)
static void xrr_build_peer_visible_set(XrrNetManager* mgr, xr_vector<u16>& out)
{
    out.clear();
    if (!mgr || !g_pGameLevel) return;
    CActor* actor = Actor();
    const u32 frame = Device.dwFrame;
    for (u16 local_id : mgr->mirrors().client_ids())
    {
        CObject* obj = Level().Objects.net_Find(local_id);
        if (!obj || !obj->Visual()) continue;
        const u32 hf = obj->Visual()->getVisData().hom_frame;
        if (hf >= frame || hf + XRR_VIS_RENDER_TOL < frame) continue;   // not drawn recently
        if (actor && actor->Position().distance_to_sqr(obj->Position()) > XRR_VIS_MAX_DIST_SQ)
            continue;
        const u32 host = mgr->mirrors().host_id(local_id);
        if (host) out.push_back(static_cast<u16>(host));
    }
}

void xrr_send_peer_visible_set(XrrNetManager* mgr)
{
    if (!mgr || mgr->is_host()) return;   // peer → host only
    static xr_vector<u16> ids;            // reused, main-thread send
    xrr_build_peer_visible_set(mgr, ids);
    XrrWriter w;
    w.w_u64(mgr->get_my_snetid());
    w.w_u16(static_cast<u16>(ids.size()));
    for (u16 h : ids) w.w_u16(h);
    mgr->send_to_host_unreliable(XrrMsgType::PEER_VISIBLE_SET, w.buf);
}

void xrr_crow_set_clear()
{
    if (!s_crow_set.empty()) s_crow_set.clear();
    if (!s_occl_cache.empty()) s_occl_cache.clear();
    if (!s_peer_vis.empty()) s_peer_vis.clear();   // drop peer visibility on teardown
    // Zero the crow snapshots so the [xrr-stats] line reads 0 while peerless
    // instead of a stale count from the last window that had peers (review nit).
    XrrPerfStats& st = xrr_stats();
    st.crow_forced = st.occl_hidden = 0;
    st.crow_core = st.crow_wedge = st.crow_scope = st.crow_peer = st.crow_dummy = 0;
    st.crow_peak = st.crow_wedge_peak = 0;
}

void xrr_crow_set_rebuild()
{
    s_crow_set.clear();
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host() || !g_pGameLevel) return;
    const xr_vector<XrrNetManager::PeerView>& pv = mgr->sched_peer_views();
    if (pv.empty()) return;

    // Player dummies are ALWAYS members: a peer's own proxy sits at that peer's
    // position (dist 0 < core), so the old position test force-crowed every
    // dummy whenever peers existed. Keeps proxy locomotion + prop contact
    // physics full-rate; their held weapons crow through owner-id membership.
    for (u32 hid : mgr->player_dummy_host_ids())
        s_crow_set.insert(static_cast<u16>(hid));
    const u32 n_dummy = static_cast<u32>(s_crow_set.size());  // every member so far is a dummy

    struct Cand { float d_sq; u16 id; };
    u32 n_core = 0, n_wedge = 0, n_scope = 0, n_peer = 0;   // per-tier crow counts (plan 6)
    static xr_vector<xr_vector<Cand>> s_wedge;   // per-peer cap candidates (reused, main-thread only)
    const size_t np      = pv.size();
    const bool   cap_on  = g_xrr_crow_cap > 0;
    const bool   occl_on = g_xrr_crow_occl > 0;
    const u32    now     = Device.dwTimeGlobal;
    u32          ray_budget = XRR_OCCL_RAY_BUDGET;
    u32          occl_hidden = 0;
    if (cap_on)
    {
        s_wedge.resize(np);
        for (auto& w : s_wedge) w.clear();
    }
    // Hygiene: the occlusion cache accumulates (peer, NPC) pairs; entries for
    // dead/recycled ids are 12 bytes each, so just flush when it grows silly.
    if (occl_on && s_occl_cache.size() > 8192) s_occl_cache.clear();

    // Peer-source (plan 6): per peer, is its visibility stream fresh? If so, crow
    // that peer's reported ids (∪ the host-computed core sphere) instead of the
    // wedge; if stale (join / hitch) fall back to the wedge for THAT peer only.
    const bool peer_src = g_xrr_crow_source > 0;
    static xr_vector<const PeerVisState*> s_peer_use;   // reused, main-thread only
    s_peer_use.assign(np, nullptr);
    if (peer_src)
        for (size_t i = 0; i < np; ++i)
        {
            auto it = s_peer_vis.find(pv[i].hid);
            if (it != s_peer_vis.end() && (now - it->second.last_recv_ms) <= XRR_VIS_STALE_MS)
                s_peer_use[i] = &it->second;
        }

    for (const auto& kv : mgr->ai_broadcast().alive_npcs())
    {
        const u16 id = static_cast<u16>(kv.first);
        if (s_crow_set.count(id)) continue;
        CObject* obj = Level().Objects.net_Find(id);
        if (!obj) continue;
        const Fvector pos = obj->Position();

        for (size_t i = 0; i < np; ++i)
        {
            float d_sq;
            const CrowVerdict cv = crow_classify(pos, pv[i], d_sq);

            if (s_peer_use[i])   // peer-source, fresh: host core sphere ∪ peer-reported
            {
                bool vis = (cv == CrowVerdict::Core);   // close bubble always (host-computed)
                if (!vis)
                {
                    auto pit = s_peer_use[i]->vis.find(id);
                    vis = (pit != s_peer_use[i]->vis.end())
                          && (now - pit->second <= XRR_VIS_GRACE_MS);
                }
                if (!vis) continue;   // not close and not peer-visible → try the next peer
                if (s_crow_set.insert(id).second)
                {
                    if (cv == CrowVerdict::Core) ++n_core; else ++n_peer;
                }
                break;
            }

            // Wedge mode (global wedge source, or this peer's stream is stale → fallback)
            if (cv == CrowVerdict::None) continue;
            // Occlusion filter (Stage C) — NORMAL wedge only; core sphere and
            // scoped sightline bypass. Runs BEFORE the cap so K slots go to
            // NPCs this peer can actually see.
            if (cv == CrowVerdict::Wedge && occl_on
                && !xrr_occl_check(pv[i].hid, id, pv[i].pos, pos, now, ray_budget))
            {
                ++occl_hidden;
                continue;   // occluded for this peer — try the next peer
            }
            if (cv == CrowVerdict::Wedge && cap_on)
            {
                s_wedge[i].push_back({ d_sq, id });
                continue;   // may still be core/scope for another peer
            }
            if (s_crow_set.insert(id).second)   // core / scope / visible uncapped wedge
            {
                if      (cv == CrowVerdict::Core)  ++n_core;
                else if (cv == CrowVerdict::Scope) ++n_scope;
                else                               ++n_wedge;
            }
            break;
        }
    }

    if (cap_on)
    {
        const size_t K = static_cast<size_t>(g_xrr_crow_cap);
        for (auto& w : s_wedge)
        {
            if (w.size() > K)
                std::nth_element(w.begin(), w.begin() + K, w.end(),
                                 [](const Cand& a, const Cand& b) { return a.d_sq < b.d_sq; });
            const size_t take = w.size() < K ? w.size() : K;
            for (size_t j = 0; j < take; ++j)
                if (s_crow_set.insert(w[j].id).second) ++n_wedge;
        }
    }

    XrrPerfStats& st = xrr_stats();
    st.crow_forced = static_cast<u32>(s_crow_set.size());
    st.occl_hidden = occl_hidden;
    st.crow_core   = n_core;
    st.crow_wedge  = n_wedge;
    st.crow_scope  = n_scope;
    st.crow_peer   = n_peer;
    st.crow_dummy  = n_dummy;
    const u32 replaceable = n_wedge + n_peer;   // the "variable" tier in whichever mode
    if (st.crow_forced > st.crow_peak)       st.crow_peak = st.crow_forced;
    if (replaceable    > st.crow_wedge_peak) st.crow_wedge_peak = replaceable;
}

bool xrr_peer_wants_crow_id(u16 id)
{
    return !s_crow_set.empty() && s_crow_set.count(id) != 0;
}

void xrr_stat_sched_bubble_hit()
{
    ++xrr_stats().sched_bubble_hits;
}
