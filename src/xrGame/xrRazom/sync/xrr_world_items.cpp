#include "stdafx.h"
#include "pch_script.h"
#include "xrr_world_items.h"
#include "xrr_mirror_map.h"
#include "xrr_item_se_data.h"
#include "xrr_item_snapshot.h"  // ITEM_SPAWN payload (stage 5a)
#include "xrr_container_sync.h" // xrr_defer_item_props, xrr_spawn_item_with_snapshot
#include "xrr_join_chunk.h"     // JoinBulkChunker (JOIN_WORLD_ITEMS chunking)
#include "xrr_entity_release.h"
#include "xrr_possession.h"     // xrr_note_avatar_item_reject (§4.1 death settlement)
#include "xrr_pda_sync.h"       // resolve_fact_parent: runtime stash anchors
#include "xrr_trade_sync.h"     // creation seam: xrr_host_restock_pending (§2.4)
#include "xrr_world_objects.h"  // chained dispatch for non-item dynamic visuals
#include "xrr_world_seed.h"     // deferred se_object blob flush
#include "../core/xrr_engine_bridge.h"  // xrr_is_player_dummy (destroy hook's avatar arm)
#include "../net/xrr_net_manager.h"
#include "../core/xrr_buf.h"
#include "../mirror/xrr_mirror_registry.h"
#include "../player/xrr_peer_data.h"    // ITEM_STATE apply: PeerInventoryItem diff
#include "Level.h"
#include "InventoryBox.h"       // creation seam: deliverable-parent classification
#include "InventoryOwner.h"     // refresh_if_container: live-owner arm (4b BUY echo)
#include "Inventory_item.h"
#include "Weapon.h"
#include "WeaponAmmo.h"
#include "Missile.h"            // thrown-bolt destroy relay: the non-alife fake missile
#include "Explosive.h"
#include "entity_alive.h"
#include "GameObject.h"
#include "PhysicsShellHolder.h"
#include "ai_object_location.h"   // spawn_item_into_parent: holder's lvid/gvid
#include "ai_space.h"
#include "alife_simulator.h"
#include "alife_object_registry.h"
#include "level_graph.h"
#include "xrServer_Objects_ALife_Items.h"
#include "xrServer_Objects_ALife_Monsters.h"
#include <algorithm>   // std::remove_if (verb-exemption expiry)

// ── Suppression map ─────────────────────────────────────────────────────────
// Prevents duplicate ITEM_SPAWN when reject + net_Spawn fire for the same
// item, and prevents echo-back to the peer who sent PLAYER_ITEM_DROP/PICKUP.

struct WorldItemSuppress
{
    u16  item_id;
    u32  sender_conn;   // 0 = any; non-zero = skip only this peer
    u32  expire_tick;
    bool spawn_only;    // see the header: announced elsewhere, not unannounced
};

static xr_vector<WorldItemSuppress> s_suppress;
static constexpr u32 SUPPRESS_TTL_MS = 2000;

void xrr_suppress_world_item(u16 item_id, u32 sender_conn_or_zero, bool spawn_only)
{
    s_suppress.push_back({ item_id, sender_conn_or_zero,
                           Device.dwTimeGlobal + SUPPRESS_TTL_MS, spawn_only });
}

bool xrr_is_world_item_suppressed(u16 item_id, u32 conn, bool spawn_seam)
{
    u32 now = Device.dwTimeGlobal;
    for (auto it = s_suppress.begin(); it != s_suppress.end(); )
    {
        if (now > it->expire_tick) { it = s_suppress.erase(it); continue; }
        if (it->item_id == item_id && (it->sender_conn == 0 || it->sender_conn == conn)
            && (spawn_seam || !it->spawn_only))
            return true;
        ++it;
    }
    return false;
}

static u32 pop_world_item_exclude(u16 item_id)
{
    u32 now = Device.dwTimeGlobal;
    u32 result = 0;
    for (auto it = s_suppress.begin(); it != s_suppress.end(); )
    {
        if (now > it->expire_tick) { it = s_suppress.erase(it); continue; }
        if (it->item_id == item_id && it->sender_conn != 0)
        {
            result = it->sender_conn;
            it = s_suppress.erase(it);
            break;
        }
        ++it;
    }
    return result;
}

// ── Authoritative-consume arm (Wave 6 stage 8a) ─────────────────────────────
// The host's quest machinery destroys turn-in items wherever they are, including
// a peer's own inventory — the one holder class ITEM_REMOVE(DESTROY) refuses on
// purpose (duty 7, see xrr_handle_item_remove). Arming this window upgrades that
// single removal to XRR_ITEM_REMOVE_CONSUME, which the owner does obey (the same
// carve-out §7.14 gave host-stated gifts: obeying the authority is not prediction).
//
// It is a WINDOW, not a per-id mark: most quest families remove by id through
// vanilla's own Lua (recover_mutant_data_unset, cleanup_recover_item_on_corpse,
// xr_effects.remove_quest_item, the chimera-scan cleanup), so xrRazom never
// learns the id in advance — only WHEN (the host's on_complete replay).
//
// ⚠ SAFETY invariants — a removal the owner cannot refuse destroys a player's
// item with no recourse:
//   1. HOST ONLY — xrr_arm_quest_consume_window is a no-op off the host.
//   2. AVATAR-PARENTED ONLY (removal_cause_for) — the host's own actor,
//      containers, corpses and live NPCs keep DESTROY.
//   3. TIME-BOUNDED, self-closing (CONSUME_WINDOW_MS) — no close() call, so a
//      throw inside the host's pcall'd on_complete can't latch it open.
//   4. Exactly TWO arming sites: the Lua task_callback wrap (around the
//      on_complete replay) and xrr_consume_party_section (agr_u handover,
//      delivery on_cancel).
// A third site, or a widening of (2), re-opens the hazard duty 7 closed —
// don't add one without re-reading §7.22.5.
static u32 s_consume_window_until = 0;
static constexpr u32 CONSUME_WINDOW_MS = 2000;

void xrr_arm_quest_consume_window()
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host()) return;
    s_consume_window_until = Device.dwTimeGlobal + CONSUME_WINDOW_MS;
}

// The cause an avatar-held item's removal should carry. Called only from the two
// hooks that still know the parent — by broadcast time the engine has already
// rejected the item from its holder, so the SE reads free-standing there.
static u8 removal_cause_for(u16 parent_id)
{
    return (Device.dwTimeGlobal <= s_consume_window_until && xrr_is_player_dummy(parent_id))
         ? XRR_ITEM_REMOVE_CONSUME
         : XRR_ITEM_REMOVE_DESTROY;
}

// ── Peer-side identity (Wave 4) ─────────────────────────────────────────────
// There is no host_id ↔ local_id map any more. A wire id names the same entity
// on both machines because every mirror adopts the host's id at mint
// (xrr_adopt_host_id); items, debris and generic objects share one alife id
// space, so one rule covers all three channels. A mint that cannot adopt is
// visible but identity-less, and the probe's alarm names it.

// ── Deferred position fixup ────────────────────────────────────────────────
// CGameObject is created asynchronously (queued spawn packet), so we can't
// override position immediately after add_online(). Store pending fixups and
// apply them next frame when the CGameObject exists.

struct PendingFixup
{
    u16     local_id;
    Fvector pos;        // host position + small offset
    Fvector angle;      // host o_Angle — the same euler net_Spawn orients from
    u32     frame;      // Device.dwFrame when queued
};
static xr_vector<PendingFixup> s_pending_fixups;

static bool is_ground_item_se(CSE_Abstract* se);
static void broadcast_item_spawn(CSE_Abstract* se);
static bool spawn_item_into_parent(const XrrItemSnapshot& snap, u16 item_id, u16 parent_host);
static void drain_pending_creations();          // stage 5c creation seam (§3.2)
static void reset_creation_diag(const char* reason);
static void reset_state_diag(const char* reason);

// ── Parented ITEM_SPAWN queue (stage 5b) ────────────────────────────────────
// An avatar-inventory fact can outrun the avatar mirror it targets: the join
// dump rides right behind JOIN_WORLD_ITEMS while the mirror spawns from the
// alife-online stream seconds later. Facts whose parent doesn't resolve yet
// are parked and retried each tick.
struct PendingParentedSpawn
{
    XrrItemSnapshot snap;
    u16             item_id;
    u16             parent_host;
    u32             deadline;
};
static xr_vector<PendingParentedSpawn> s_pending_parented;
static constexpr u32 PARENTED_SPAWN_TTL_MS = 60000;

// ── Creation-seam queue (stage 5c, §3.2) ────────────────────────────────────
// One frame of slack between "the entity exists" and "the fact goes out".
// BOTH creation seams hand us an entity whose fields the caller has not baked
// yet (xrr_spawn_item_with_snapshot bakes AFTER alife->spawn_item returns), and
// a fact built inside the seam would ship section defaults — a mirror at the
// right id with the wrong condition/ammo, which is worse than no fact at all.
struct PendingCreation { u16 item_id; u16 parent_id; u32 frame; };
static xr_vector<PendingCreation> s_pending_creations;
// How long a queued fact waits for its parent's CObject before the parent is
// called genuinely offline (~2 s at 60 fps). Covers the holder-spawns-its-own-
// gear ordering; a parent that is really offline just expires here.
static constexpr u32 XRR_CREATION_PARENT_WAIT_FRAMES = 120;

// ── Deferred reject broadcast (host) ──────────────────────────────────────
// NPC death ejects ALL items (ID_Parent=0xffff), then re-parents non-weapon
// items back to the corpse in the same or next frame.  Broadcasting SPAWN
// immediately from the reject hook sends ghosts for transient items.
// Instead, queue and check next frame: only broadcast if still independent.

struct PendingReject
{
    u16 item_id;
    u32 frame;
};
static xr_vector<PendingReject> s_pending_rejects;

// ── Deferred peer reject cleanup ──────────────────────────────────────────
// On the peer, NPC death also rejects items from the peer's local alife.
// These are duplicates — the host will send ITEM_SPAWN for anything
// that should be on the ground.  Queue them for release on the next frame.
//
// Wave 6 stage 0 (T8): the entry now carries the section + parent it had at
// ENQUEUE. Both ends of this queue were silent, so the logs could not tell
// "never fires" from "fires invisibly" — and a raw id held across a frame is
// the deferred-id-keyed-queue class (engine_deferred_id_keyed_queues), where
// the id can be freed and handed to a different entity in between. A drain
// whose section has changed is therefore a wrongful destroy on a recycled id.
// Stage 0 only REPORTS the pair; stage 2 turns it into the fingerprint gate.
struct PendingPeerDestroy
{
    u16       local_id;
    u16       parent;      // the parent it was rejected from
    u32       frame;       // Device.dwFrame at enqueue
    bool      ours;        // the detach was OUR OWN GE_DESTROY cascade
    xr_string section;     // section at enqueue — the fingerprint half
};
static xr_vector<PendingPeerDestroy> s_pending_peer_destroys;

// Verb exemption (§1 duty 2). A verb-issued detach produces EXACTLY the
// signature the queue above selects for — an item detached from a non-actor
// parent, free-standing next frame — so without an id-scoped exemption the
// verb undoes itself one frame later. Both the world arm's GE_OWNERSHIP_REJECT
// and the owner→owner arm's GE_TRADE_SELL land in Process_event_reject, so one
// arming covers both. Consumed on first hit: a genuine reject for the same id
// a frame later must still be queued.
struct PeerDestroyExempt { u16 local_id; u32 frame; };
static xr_vector<PeerDestroyExempt> s_peer_destroy_exempt;

// Diag volume caps, per world entry. A corpse-heavy session rejects a handful
// of items per death, so these are generous — but a fingerprint MISMATCH is
// the actual finding and gets its own budget, so an ordinary flood can never
// bury it.
static constexpr u32 XRR_PEERDESTROY_MAX_LINES = 64;
static u32 s_pd_enq_logged      = 0;
static u32 s_pd_drain_logged    = 0;
static u32 s_pd_mismatch_logged = 0;
static u32 s_pd_enq_total       = 0;
static u32 s_pd_exempted        = 0;
static u32 s_pd_released        = 0;
static u32 s_pd_mismatch        = 0;
// Cause split (Wave 6 stage 0). enq_ours = the detach was OUR OWN GE_DESTROY
// cascade, i.e. this queue is chasing churn xrRazom created and can delete;
// enq_ext = something else detached it (the corpse's re-enabled brain is the
// leading candidate) and the queue is doing real work — the two verdicts
// point at opposite fixes.
static u32 s_pd_enq_ours        = 0;
static u32 s_pd_enq_ext         = 0;
static u32 s_pd_rel_ours        = 0;
static u32 s_pd_rel_ext         = 0;

static void reset_peer_destroy_diag(const char* reason)
{
    if (s_pd_enq_total || s_pd_exempted)
        Msg("[xrRazom][diag] peer-destroy census (%s): enqueued=%u (ours=%u external=%u) "
            "released=%u (ours=%u external=%u) fingerprint_mismatch=%u verb_exempt=%u",
            reason, s_pd_enq_total, s_pd_enq_ours, s_pd_enq_ext,
            s_pd_released, s_pd_rel_ours, s_pd_rel_ext, s_pd_mismatch, s_pd_exempted);
    s_pd_enq_logged = s_pd_drain_logged = s_pd_mismatch_logged = 0;
    s_pd_enq_total  = s_pd_exempted = s_pd_released = s_pd_mismatch = 0;
    s_pd_enq_ours   = s_pd_enq_ext = s_pd_rel_ours = s_pd_rel_ext = 0;
}

void xrr_exempt_peer_destroy(u16 local_id)
{
    s_peer_destroy_exempt.push_back({ local_id, Device.dwFrame });
}

// ── Stage 1 reachability census ─────────────────────────────────────────────
// try_link_existing_world_item returns false silently on two of its exits, so
// the first gate run could only say "the verb never fired", not why. s1_parented
// is the number that matters: how often the peer holds the host's id PARENTED
// when ITEM_SPAWN lands — the precondition stage 1 acts on.
static u32 s1_calls        = 0;   // runtime-arm calls (join bulk counted separately)
static u32 s1_no_entity    = 0;   // nothing at that host id -> plain spawn, identity adopts
static u32 s1_sec_mismatch = 0;   // id collision -> refused, as before
static u32 s1_free         = 0;   // present + free-standing -> the ordinary identity link
static u32 s1_parented     = 0;   // present + parented -> STAGE 1's branch
static u32 s1_verb_ok      = 0;
static u32 s1_no_placement = 0;   // join bulk reached the parented arm
static u32 s1_lines        = 0;
static constexpr u32 XRR_S1_MAX_LINES = 30;

static void reset_stage1_diag(const char* reason)
{
    if (s1_calls)
        Msg("[xrRazom][diag] worlditem-link census (%s): calls=%u no_entity=%u sec_mismatch=%u "
            "free_standing=%u PARENTED=%u (verb_ok=%u no_placement=%u)",
            reason, s1_calls, s1_no_entity, s1_sec_mismatch, s1_free, s1_parented,
            s1_verb_ok, s1_no_placement);
    s1_calls = s1_no_entity = s1_sec_mismatch = s1_free = 0;
    s1_parented = s1_verb_ok = s1_no_placement = s1_lines = 0;
}

// Consume-on-hit; expired entries are dropped in the same pass. The window is
// this frame and the next: on a peer the GE_* events are processed inline
// (psNET_direct_connect → Server->OnMessage), so the reject lands inside the
// verb's own call — the extra frame is slack, not a requirement.
static bool peer_destroy_exempted(u16 local_id)
{
    bool hit = false;
    const u32 now = Device.dwFrame;
    for (auto it = s_peer_destroy_exempt.begin(); it != s_peer_destroy_exempt.end(); )
    {
        if (now > it->frame + 1) { it = s_peer_destroy_exempt.erase(it); continue; }
        if (!hit && it->local_id == local_id)
        {
            hit = true;
            it  = s_peer_destroy_exempt.erase(it);
            continue;
        }
        ++it;
    }
    return hit;
}

void xrr_queue_world_item_fixup(u16 local_id, const Fvector& pos, const Fvector& angle)
{
    // Same +0.15 lift spawn_ground_item applies (:694): the physics shell is
    // placed at the resting spot, not sunk into it.
    s_pending_fixups.push_back({ local_id, { pos.x, pos.y + 0.15f, pos.z },
                                 angle, Device.dwFrame });
}

// Join-bulk ground items postpone their add_online until the peer is past the
// load screen. A CObject created while the level is still precaching
// (dwPrecacheFrame > 0) is never registered by the renderer — the entity is
// present and flagged visible, but is never drawn — whereas one created at
// runtime renders normally. So we create the alife SE during join (condition /
// ammo / upgrades / se_object all apply to the SE) and online it — creating its
// CObject — a short settle window after load completes.
struct DeferredOnline { u16 local_id; Fvector pos; Fvector angle; bool fixed; };
static xr_vector<DeferredOnline> s_deferred_online;
static u32 s_postload_frames = 0;
static constexpr u32 POSTLOAD_SETTLE_FRAMES = 120;  // ~2s past precache before onlining

// ── Dynamically-planted explosives (host) ─────────────────────────────────
// Level-static explosive props (barrels/gas) are excluded from the world-item
// channel below (peers already own them from all.spawn → ID-dup). Runtime-planted
// mines are alife_create'd and absent from the peer's all.spawn, so they MUST sync
// like any ground item. The host tags each planted mine id here at plant time;
// is_ground_item_se then lets tagged ids through the spawn / join-bulk path so the
// peer spawns the _blow at the host's id — otherwise EXPLOSIVE_EXPLODE
// can't resolve the id and the blast is invisible (regression from 351885b5).
static xr_set<u16> s_planted_explosives;

void xrr_mark_planted_explosive(u16 id) { s_planted_explosives.insert(id); }

void xrr_world_items_update()
{
    u32 now = Device.dwFrame;

    // Online the deferred join items once the peer has been past the load screen
    // for the settle window, so their CObjects are created at runtime (and thus
    // registered by the renderer) rather than during precache.
    if (g_pGameLevel && Device.dwPrecacheFrame == 0)
        ++s_postload_frames;
    else
        s_postload_frames = 0;

    if (!s_deferred_online.empty() && s_postload_frames > POSTLOAD_SETTLE_FRAMES)
    {
        CALifeSimulator* alife = ai().get_alife()
                                     ? const_cast<CALifeSimulator*>(ai().get_alife())
                                     : nullptr;
        if (alife)
        {
            // Online a few per frame so a large join bulk doesn't spawn dozens of
            // CObjects in a single frame (one-off, drains over the next frames).
            constexpr u32 ONLINE_PER_FRAME = 8;
            for (u32 done = 0; done < ONLINE_PER_FRAME && !s_deferred_online.empty(); ++done)
            {
                const DeferredOnline d = s_deferred_online.back();
                s_deferred_online.pop_back();

                // const accessor for the lookup (objects() is protected non-const),
                // non-const alife only for the mutating add_online below.
                CSE_Abstract* se = ai().get_alife()->objects().object(d.local_id, true);
                CSE_ALifeDynamicObject* dyn = smart_cast<CSE_ALifeDynamicObject*>(se);
                if (dyn && !dyn->m_bOnline)
                {
                    alife->add_online(dyn, true);
                    if (!d.fixed)
                        s_pending_fixups.push_back({ d.local_id,
                                                     {d.pos.x, d.pos.y + 0.15f, d.pos.z},
                                                     d.angle, Device.dwFrame });
                }
            }
        }
    }

    // Sibling channel: drain world-object transform fixups.  Same per-tick
    // cadence, same lifecycle constraints — co-locating avoids duplicating
    // the Device.dwFrame plumbing in xrr_net_manager::update().
    xrr_world_objects_tick();

    // Same rationale for the seed's deferred se_object flush: it needs a tick
    // that runs after world-create, and this is already that tick.
    xrr::worldseed::tick();

    // Expire verb exemptions the reject hook never consumed. It prunes as it
    // goes, but only when a reject actually arrives — and an arming whose
    // Process_event_reject bailed early (no child link) never produces one, so
    // without this the entry would outlive its frame and could swallow a
    // genuine reject for the same id much later.
    if (!s_peer_destroy_exempt.empty())
    {
        auto stale = std::remove_if(s_peer_destroy_exempt.begin(), s_peer_destroy_exempt.end(),
            [now](const PeerDestroyExempt& e) { return now > e.frame + 1; });
        s_peer_destroy_exempt.erase(stale, s_peer_destroy_exempt.end());
    }

    // ── Peer: deferred position fixups for synced ground items ──
    if (!s_pending_fixups.empty())
    {
        auto w = s_pending_fixups.begin();
        for (auto r = s_pending_fixups.begin(); r != s_pending_fixups.end(); ++r)
        {
            if (now <= r->frame) { if (w != r) *w = std::move(*r); ++w; continue; }

            CObject* obj = Level().Objects.net_Find(r->local_id);
            CPhysicsShellHolder* psh = obj ? smart_cast<CPhysicsShellHolder*>(obj) : nullptr;
            if (psh && psh->PPhysicsShell())
            {
                // setXYZ, the same call CGameObject::net_Spawn makes from
                // o_Angle: one convention for orientation everywhere, and no
                // physics quaternion to mis-convert. Forcing identity here was
                // flattening every mirrored item's pose.
                Fmatrix xf;
                xf.setXYZ(r->angle);
                xf.c = r->pos;
                psh->XFORM().set(xf);
                psh->PPhysicsShell()->SetGlTransformDynamic(xf);
                continue;
            }

            if (now - r->frame <= 60)
            {
                if (w != r) *w = std::move(*r);
                ++w;
            }
        }
        s_pending_fixups.erase(w, s_pending_fixups.end());
    }

    // ── Peer: parented ITEM_SPAWN facts waiting on their avatar mirror ──
    if (!s_pending_parented.empty())
    {
        auto w2 = s_pending_parented.begin();
        for (auto r = s_pending_parented.begin(); r != s_pending_parented.end(); ++r)
        {
            if (spawn_item_into_parent(r->snap, r->item_id, r->parent_host))
                continue;   // consumed
            if (Device.dwTimeGlobal <= r->deadline)
            {
                if (w2 != r) *w2 = std::move(*r);
                ++w2;
                continue;
            }
            Msg("![xrRazom] ItemSpawn(parent): id=%u sec=%s parent=%u never resolved — "
                "fact dropped (mirror never spawned?)",
                r->item_id, r->snap.section.c_str(), r->parent_host);
        }
        s_pending_parented.erase(w2, s_pending_parented.end());
    }

    // ── Host: creation-seam facts (one frame behind the seam) ──
    drain_pending_creations();

    // ── Host: deferred reject broadcast ──
    if (!s_pending_rejects.empty())
    {
        const CALifeSimulator* alife = ai().get_alife();
        auto w = s_pending_rejects.begin();
        for (auto r = s_pending_rejects.begin(); r != s_pending_rejects.end(); ++r)
        {
            if (now <= r->frame) { if (w != r) *w = std::move(*r); ++w; continue; }

            CSE_Abstract* se = alife ? alife->objects().object(r->item_id, true) : nullptr;
            if (se && is_ground_item_se(se))
                broadcast_item_spawn(se);
        }
        s_pending_rejects.erase(w, s_pending_rejects.end());
    }

    // ── Peer: destroy NPC-rejected items that the host is authoritative over ──
    if (!s_pending_peer_destroys.empty())
    {
        CALifeSimulator* alife = ai().get_alife()
                                     ? const_cast<CALifeSimulator*>(ai().get_alife())
                                     : nullptr;
        auto w = s_pending_peer_destroys.begin();
        for (auto r = s_pending_peer_destroys.begin(); r != s_pending_peer_destroys.end(); ++r)
        {
            if (now <= r->frame) { if (w != r) *w = std::move(*r); ++w; continue; }

            if (alife)
            {
                CSE_Abstract* se = ai().get_alife()->objects().object(r->local_id, true);

                // Wave 6 stage 0 (T8) — DIAGNOSTIC ONLY. The resolve here is
                // deliberately WIDER than the release decision below: the engine's
                // non-alife NPC bolt is a real server entity with no registry
                // entry, so the registry-only lookup reports it "gone" when it is
                // not. The release still keys on `se` alone, so stage 0 changes no
                // behaviour — it only stops the queue being invisible.
                CSE_Abstract* se_any = se ? se : xrr_server_entity(r->local_id);
                const char* now_sec = se_any ? se_any->s_name.c_str() : "";
                const bool  free_standing = se && se->ID_Parent == u16(-1);
                const bool  mismatch = se_any && !r->section.empty()
                                       && xr_strcmp(now_sec, r->section.c_str()) != 0;

                if (mismatch)
                {
                    ++s_pd_mismatch;
                    if (s_pd_mismatch_logged < XRR_PEERDESTROY_MAX_LINES)
                    {
                        ++s_pd_mismatch_logged;
                        Msg("![xrRazom][diag] peer-destroy FINGERPRINT MISMATCH id=%u enq_sec=%s "
                            "now_sec=%s enq_parent=%u now_parent=%u — the id was recycled under the "
                            "queue. Stage 0 only reports: the release below still runs as before.",
                            r->local_id, r->section.c_str(), now_sec,
                            r->parent, se_any->ID_Parent);
                    }
                }

                if (s_pd_drain_logged < XRR_PEERDESTROY_MAX_LINES)
                {
                    ++s_pd_drain_logged;
                    // Four outcomes, not three: `se == nullptr` with `se_any` live
                    // is the non-alife bolt, which the release decision skips —
                    // reading that as "re-parented" is exactly the mis-attribution
                    // a registry-only census would produce.
                    const char* verdict = free_standing ? "RELEASE"
                                        : se           ? "kept (re-parented)"
                                        : se_any       ? "kept (not in the alife registry)"
                                                       : "kept (entity gone)";
                    Msg("[xrRazom][diag] peer-destroy DRAIN id=%u enq_sec=%s now_sec=%s "
                        "enq_parent=%u now_parent=%u cause=%s -> %s",
                        r->local_id,
                        r->section.empty() ? "<no-cse>" : r->section.c_str(),
                        se_any ? now_sec : "<gone>",
                        r->parent,
                        se_any ? se_any->ID_Parent : u16(-1),
                        r->ours ? "xrr-release" : "external",
                        verdict);
                }

                // Free-standing only (skip items still parented to an owner).
                // xrr_release_entity sends GE_DESTROY when the item is online — a
                // raw release would orphan the live CObject + recycle its id.
                //
                // NOTE: this queue holds RAW IDS across frames, and the parent
                // test guards re-parenting, NOT the id having been freed and
                // handed to a different entity meanwhile. Bounded here by the
                // one-frame lifetime; see engine_deferred_id_keyed_queues for the
                // class and for the fingerprinting the safe_release_manager queue
                // needed once ids started recycling aggressively. The mismatch
                // report above is that fingerprint, measured but not yet enforced.
                if (free_standing)
                {
                    ++s_pd_released;
                    if (r->ours) ++s_pd_rel_ours; else ++s_pd_rel_ext;
                    xrr_release_entity(r->local_id);
                }
            }
        }
        s_pending_peer_destroys.erase(w, s_pending_peer_destroys.end());
    }
}

void xrr_world_items_clear()
{
    // Drop the map; do NOT release what it names.
    //
    // This ran only from end_session, and every path that reaches end_session
    // with a live world kicks the peer to the main menu a frame or two later:
    // OnSessionLost and OnSessionReset both end in exec_console_cmd("disconnect")
    // (xrr_net_client.script), both guarded by `if not level.present() then
    // return end`, and the quit paths disconnect or quit outright. The remaining
    // entry points (a failed connect dialog, the faction screen) have no world at
    // all. So the engine's own net_Stop/Unload destroys these entities moments
    // later — exactly as it already does for mirrors at every level teardown,
    // where reset_level_state deliberately releases nothing for the same reason.
    //
    // Releasing them by hand first was doing the engine's job early, on ids the
    // player might still be holding — which is why, back when a translation map
    // existed, xrr_on_actor_item_take had to erase its entry the moment an item
    // entered the peer's inventory.
    xrr_diag_clear_released_ids();
    s_suppress.clear();
    s_consume_window_until = 0;
    s_pending_fixups.clear();
    s_pending_rejects.clear();
    s_pending_peer_destroys.clear();
    s_peer_destroy_exempt.clear();
    s_pending_parented.clear();
    s_pending_creations.clear();
    reset_peer_destroy_diag("session end");
    reset_stage1_diag("session end");
    reset_creation_diag("session end");
    reset_state_diag("session end");
    s_deferred_online.clear();
    s_postload_frames = 0;
    s_planted_explosives.clear();
}

void xrr_world_items_drop_stale_peer_destroys()
{
    // See the header. Entries here were enqueued while the old world's objects
    // were being bulk-destroyed; every id they name belongs to a world that no
    // longer exists. Counters are left alone — the census still reports what
    // the unload enqueued.
    const size_t n = s_pending_peer_destroys.size();
    if (!n) return;
    s_pending_peer_destroys.clear();
    Msg("[xrRazom][diag] peer-destroy purge (level objects removed): dropped %u stale "
        "entries from the dead world", (u32)n);
}

void xrr_world_items_reset_maps()
{
    xrr_diag_clear_released_ids();
    s_suppress.clear();
    s_consume_window_until = 0;
    s_pending_fixups.clear();
    s_pending_rejects.clear();
    s_pending_peer_destroys.clear();
    s_peer_destroy_exempt.clear();
    s_pending_parented.clear();
    s_pending_creations.clear();
    reset_peer_destroy_diag("level transition");
    reset_stage1_diag("level transition");
    reset_creation_diag("level transition");
    reset_state_diag("level transition");
    s_deferred_online.clear();
    s_postload_frames = 0;
    s_planted_explosives.clear();
    xrr_intent_clear_all_inflight();   // 4b: pending answers died with the level
}

// ── Helpers ─────────────────────────────────────────────────────────────────

static bool is_ground_item_se(CSE_Abstract* se)
{
    if (!se || se->ID_Parent != u16(-1)) return false;
    if (!smart_cast<CSE_ALifeItem*>(se)) return false;
    // Level-static explosive props (barrels / fuelcans / gas balloons) are
    // world-resident, never pickupable, and synced via the dedicated explosive-auth
    // channel (JOIN_EXPLOSIVES_AUTH at join/transition; DESTROYABLE_DESTROY /
    // EXPLOSIVE_EXPLODE / PHYS_STATE_BULK at runtime). Excluding them here stops the
    // world-item channel from creating identical-ID duplicates on peers that already
    // loaded them from their own all.spawn. EXCEPTION: a runtime-planted mine is
    // alife_create'd (absent from the peer's all.spawn) and tagged in
    // s_planted_explosives — it must sync like any ground item so the peer spawns
    // the _blow at the host's id (else EXPLOSIVE_EXPLODE can't resolve it).
    if (smart_cast<CSE_ALifeItemExplosive*>(se))
        return s_planted_explosives.count(se->ID) != 0;
    return true;
}

// The one non-alife destroy the world-item channel has to voice: a bolt the
// host threw itself, expiring on its vanilla destroy_time. It flies as the fake
// missile (server entity, no registry record), and peers hold a real adopted
// copy spawned off PLAYER_GRENADE_THROW that nothing else would ever remove.
// The gate is deliberately tight — the live object must still be a missile and
// must not be explosive, so a detonating grenade stays out.
// Free-standing is the caller's `parent_at_destroy == u16(-1)`, not ID_Parent —
// the enclosing comment explains why that field must not be read here.
static bool is_thrown_bolt_expiring(u16 item_id)
{
    CObject* obj = g_pGameLevel ? Level().Objects.net_Find(item_id) : nullptr;
    if (!smart_cast<CMissile*>(obj) || smart_cast<CExplosive*>(obj)) return false;
    CSE_Abstract* se = xrr_server_entity(item_id);
    return se && smart_cast<CSE_ALifeItem*>(se) != nullptr;
}

// The same rule on the ALIFE arm. Every machine holds a copy of a thrown grenade
// running the same fuse, so each reaches the explosion by itself and the host's
// death is not a fact to state: the peer's copy is spawned one RTT later and
// arms its fuse then, so the remove always lands in that gap and releases the
// copy before it can go off. Only the host twin of a PEER throw is alife and can
// reach here. flCanSave is the engine's own test for a thrown missile vs a
// lootable one (CGrenade::Useful, Grenade.cpp:224).
static bool is_thrown_grenade_detonating(CSE_Abstract* se)
{
    CSE_ALifeObject* ao = se ? smart_cast<CSE_ALifeObject*>(se) : nullptr;
    if (!ao || ao->m_flags.test(CSE_ALifeObject::flCanSave)) return false;
    CObject* obj = g_pGameLevel ? Level().Objects.net_Find(se->ID) : nullptr;
    return smart_cast<CMissile*>(obj) && smart_cast<CExplosive*>(obj);
}

// Host-side: is this parent id the host actor or a player avatar? These are
// the destinations whose held items have NO owning reconcile channel, so their
// destroys must ride ITEM_REMOVE (see the destroy hook's avatar arm).
static bool parent_is_player(u16 parent_id)
{
    if (xrr_is_player_dummy(parent_id)) return true;
    CObject* me = g_pGameLevel ? Level().CurrentEntity() : nullptr;
    return me && me->ID() == parent_id;
}

// Box or corpse — the two container classes whose contents every peer mirrors
// as real entities and which the creation seam already announces into. A LIVE
// NPC is deliberately not one of them (stage 6 owns NPC inventories), so the
// destroy channel and the creation channel cover exactly the same set.
//
// Falls back to the CSE when nothing is online at that id: an offline box still
// holds its children on both machines, so its mutations must ride the same fact
// channel. The CSE-level corpse test is the one
// CSE_ALifeCreatureAbstract::can_switch_offline uses.
static bool parent_is_container(u16 parent_id)
{
    if (!g_pGameLevel) return false;
    if (CObject* o = Level().Objects.net_Find(parent_id))
    {
        CEntityAlive* ea = smart_cast<CEntityAlive*>(o);
        return smart_cast<CInventoryBox*>(o) != nullptr || (ea && !ea->g_Alive());
    }
    CSE_Abstract* se = xrr_server_entity(parent_id);
    if (!se) return false;
    if (smart_cast<CSE_ALifeInventoryBox*>(se)) return true;
    CSE_ALifeCreatureAbstract* ca = smart_cast<CSE_ALifeCreatureAbstract*>(se);
    return ca && ca->get_health() <= 0.f;
}

// The one parent class the peer can apply a CREATION fact to when the HOST has
// nothing online at that id: a box, which the peer resolves either live or on
// its own CSE, whichever side of the sweep it happens to be on. Deliberately
// narrower than parent_is_container, which also answers for an offline corpse —
// the removal channel handles those (xrr_release_entity works offline), the
// creation one has no arm for them.
static bool parent_is_box_cse(u16 parent_id)
{
    if (!g_pGameLevel) return false;
    return smart_cast<CSE_ALifeInventoryBox*>(xrr_server_entity(parent_id)) != nullptr;
}

// Payload capture for ITEM_SPAWN and (since stage 6 commit 3) the join bulk.
// Prefer the live object (richer — remaining_uses, canonical GL magazines); fall
// back to the SE when the CObject doesn't exist yet: the online hook fires from
// the net_Spawn seam, before the object registers in Level().Objects. Even the
// SE arm carries upgrades, GL state and the se blob.
XrrItemSnapshot xrr_item_snapshot_of_se(CSE_Abstract* se)
{
    CObject* obj = g_pGameLevel ? Level().Objects.net_Find(se->ID) : nullptr;
    CInventoryItem* itm = (obj && !obj->getDestroy()) ? smart_cast<CInventoryItem*>(obj) : nullptr;
    if (itm)
        return XrrItemSnapshot::from_item(itm);

    XrrItemSnapshot s;
    s.item_id = static_cast<u16>(se->ID);
    s.section = se->s_name.c_str();
    if (CSE_ALifeInventoryItem* ii = se->cast_inventory_item())
    {
        s.condition = ii->m_fCondition;
        s.upgrades.reserve(ii->m_upgrades.size());
        for (const shared_str& upg : ii->m_upgrades)
            s.upgrades.emplace_back(upg.c_str());
    }
    if (CSE_ALifeItemWeapon* wpn = smart_cast<CSE_ALifeItemWeapon*>(se))
    {
        s.ammo_elapsed = wpn->a_elapsed;
        s.ammo_type    = wpn->ammo_type;
        s.addon_state  = static_cast<u8>(wpn->m_addon_flags.get());
        s.gl_grenades  = wpn->a_elapsed_grenades.pack_to_byte();
    }
    else if (CSE_ALifeItemAmmo* am = smart_cast<CSE_ALifeItemAmmo*>(se))
    {
        s.ammo_count = am->a_elapsed;
    }
    s.se_data_blob = xrr_capture_item_se_blob(static_cast<u16>(se->ID));
    return s;
}

// Is this item pinned in place on THIS machine? The mod-facing freeze
// (cphysics_shell_scripted::freeze) is Fix() on every element, so isFixed() is
// that exact state rather than a proxy for it — CPHObject::Freeze / isEnabled
// are a different mechanism and would answer a different question.
static bool item_is_fixed(u16 id)
{
    if (!g_pGameLevel) return false;
    CObject* obj = Level().Objects.net_Find(id);
    CGameObject* go = obj ? smart_cast<CGameObject*>(obj) : nullptr;
    CPhysicsShellHolder* psh = go ? go->cast_physics_shell_holder() : nullptr;
    CPhysicsShell* sh = psh ? psh->PPhysicsShell() : nullptr;
    if (!sh || !sh->get_ElementsNumber()) return false;
    for (u16 i = 0; i < sh->get_ElementsNumber(); ++i)
        if (!sh->get_ElementByStoreOrder(i)->isFixed()) return false;
    return true;
}

// Peer: ids the host declared pinned, consumed by the net_Spawn seam below.
// A set rather than a fixup entry because the whole point is to act INSIDE
// net_Spawn — before the body can take a single simulation step — and the
// fixup queue by construction runs a frame or more later.
static xr_set<u16> s_spawn_fixed;

void xrr_note_item_spawns_fixed(u16 id) { s_spawn_fixed.insert(id); }

// Called from xrr_on_object_net_spawn, i.e. from inside CGameObject::net_Spawn.
// Host authority for a static prop means the peer never simulates it: not
// "simulate, then pin it back", which is a race the simulation wins.
void xrr_apply_item_spawn_fixed(CGameObject* go)
{
    if (s_spawn_fixed.empty() || !go) return;
    auto it = s_spawn_fixed.find(static_cast<u16>(go->ID()));
    if (it == s_spawn_fixed.end()) return;
    s_spawn_fixed.erase(it);

    CPhysicsShellHolder* psh = go->cast_physics_shell_holder();
    CPhysicsShell* sh = psh ? psh->PPhysicsShell() : nullptr;
    if (!sh) return;
    for (u16 i = 0; i < sh->get_ElementsNumber(); ++i)
        sh->get_ElementByStoreOrder(i)->Fix();
}

// parent 0xFFFF = free-standing in the world. `exclude_conn` skips one peer —
// the world arm pops a sender-scoped suppression entry, the parented arm
// (stage 5c) uses it to keep an avatar's own gear away from its owner.
static void broadcast_item_spawn_to(CSE_Abstract* se, u16 parent, u32 exclude_conn)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_session_active() || !mgr->is_host()) return;

    // The host's own use-animation prop is as transient as a peer's: born into
    // the actor, consumed by the script that made it, gone within the second.
    // Announcing one has every peer mint a mirror copy inside the host's avatar
    // and tear it down again — churn for an item nobody may hold. The REMOVE arm
    // stays un-guarded on purpose, so a peer carrying one from an older host
    // build still gets told to drop it.
    if (se && xrr_section_is_anim_prop(se->s_name.c_str())) return;

    CSE_ALifeDynamicObject* dyn = smart_cast<CSE_ALifeDynamicObject*>(se);
    const Fvector pos = dyn ? dyn->o_Position : Fvector{0, 0, 0};

    XrrWriter w;
    w.w_u16(static_cast<u16>(se->ID));
    xrr_item_snapshot_of_se(se).write(w);
    // §2.2b: 0 is a RELATIVE id ("this machine's actor") and never goes on the
    // wire — the host actor travels as the sentinel, readers reject a raw 0.
    w.w_u16(parent == 0 ? XRR_PARENT_HOST_ACTOR : parent);
    w.w_f32(pos.x); w.w_f32(pos.y); w.w_f32(pos.z);
    // o_Angle, not the shell's quaternion: this is the field net_Spawn orients
    // from, so sender and receiver share one convention by construction.
    const Fvector ang = se->o_Angle;
    w.w_f32(ang.x); w.w_f32(ang.y); w.w_f32(ang.z);
    w.w_u8(item_is_fixed(static_cast<u16>(se->ID)) ? 1u : 0u);
    w.w_u32(dyn ? dyn->m_tNodeID : 0);
    w.w_u16(dyn ? dyn->m_tGraphID : 0);

    if (exclude_conn)
        mgr->send_rpc_all_except(static_cast<HSteamNetConnection>(exclude_conn),
                                 XrrMsgType::ITEM_SPAWN, w.buf);
    else
        mgr->send_rpc_all(XrrMsgType::ITEM_SPAWN, w.buf);
}

static void broadcast_item_spawn(CSE_Abstract* se)
{
    broadcast_item_spawn_to(se, u16(-1), pop_world_item_exclude(se->ID));
}

// Defined with the creation seams below; needed here by broadcast_item_move.
static u32 avatar_owner_conn(u16 parent_id);

static void broadcast_item_move(u16 item_id, u16 new_parent)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_session_active() || !mgr->is_host()) return;

    u32 exclude = pop_world_item_exclude(item_id);

    // Placement tail: the spot the item is leaving. Consumed only by the world
    // arm (new_parent == 0xFFFF, unemitted until 5b); informational otherwise.
    Fvector pos{0, 0, 0};
    u32 lvid = 0;
    u16 gvid = 0;
    if (const CALifeSimulator* alife = ai().get_alife())
        if (CSE_ALifeDynamicObject* dyn =
                smart_cast<CSE_ALifeDynamicObject*>(alife->objects().object(item_id, true)))
        {
            pos  = dyn->o_Position;
            lvid = dyn->m_tNodeID;
            gvid = dyn->m_tGraphID;
        }

    Fvector mang{0.f, 0.f, 0.f};
    if (const CALifeSimulator* al = ai().get_alife())
        if (CSE_Abstract* mse = al->objects().object(item_id, true))
            mang = mse->o_Angle;
    auto build = [&](u16 dest)
    {
        XrrWriter w;
        w.w_u16(item_id);
        w.w_u16(dest);
        w.w_f32(pos.x); w.w_f32(pos.y); w.w_f32(pos.z);
        w.w_f32(mang.x); w.w_f32(mang.y); w.w_f32(mang.z);
        w.w_u8(item_is_fixed(item_id) ? 1u : 0u);
        w.w_u32(lvid);
        w.w_u16(gvid);
        return w.buf;
    };

    // A move into a peer avatar is per-recipient (stage 6 commit 4a,
    // generalized from the gift path): the destination peer cannot resolve its
    // OWN avatar's host id — it has no self-mirror — so it gets
    // XRR_ITEM_DEST_SELF and everyone else the real id. Today the container /
    // trade / pickup intents still exclude their sender (who predicted
    // locally), and that sender IS the avatar's owner, so the self payload
    // goes out only for host-initiated moves into an avatar — the gift. Under
    // routing (4b) the exclusion goes and this rewrite becomes the taker's
    // confirmation.
    const u32 owner_conn = avatar_owner_conn(new_parent);
    if (owner_conn)
    {
        const xr_vector<u8> self_buf  = build(XRR_ITEM_DEST_SELF);
        const xr_vector<u8> other_buf = build(new_parent);
        for (const auto& p : mgr->get_player_manager()->peers())
        {
            if (!mgr->get_player_manager()->is_ready(p.netid)) continue;
            if (exclude && static_cast<u32>(p.conn) == exclude) continue;
            XrrRpcDispatcher::send_reliable(p.conn, XrrMsgType::ITEM_MOVE,
                static_cast<u32>(p.conn) == owner_conn ? self_buf : other_buf);
        }
        return;
    }

    // §2.2b: the host actor (id 0 — a RELATIVE id) travels as the sentinel.
    const xr_vector<u8> buf = build(new_parent == 0 ? XRR_PARENT_HOST_ACTOR : new_parent);
    if (exclude)
        mgr->send_rpc_all_except(static_cast<HSteamNetConnection>(exclude),
                                 XrrMsgType::ITEM_MOVE, buf);
    else
        mgr->send_rpc_all(XrrMsgType::ITEM_MOVE, buf);
}

// ── ITEM_STATE (stage 5c) ───────────────────────────────────────────────────
// The host→all half of the InvFieldMask pair. Every emit site names only the
// fields it touched; the values come from the entity, so the message can never
// disagree with what the host actually holds.

void xrr_broadcast_item_state(u16 item_id, u16 field_mask, u32 exclude_conn)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_session_active() || !mgr->is_host()) return;
    if (!g_pGameLevel) return;

    // SLOT / PLACE belong to the equip channel — strip them here so no emit
    // site has to remember (the reader strips them too).
    field_mask &= ~u16(INV_F_SLOT | INV_F_PLACE);
    if (!field_mask) return;

    // A state fact for an entity whose CREATION fact has not gone out yet would
    // arrive at a peer that has no such entity and be refused (the spilled ammo
    // box is born and stated in the same frame, and the creation emit is
    // deferred one frame by design). The spawn carries these fields anyway.
    for (const auto& c : s_pending_creations)
        if (c.item_id == item_id) return;

    CSE_Abstract* se = xrr_server_entity(item_id);
    if (!se || !smart_cast<CSE_ALifeItem*>(se)) return;

    // No peer was told this prop exists (broadcast_item_spawn_to refuses it), so
    // a state fact about it names an entity nobody has. The deferred se_object
    // resync is the one that reached this far.
    if (xrr_section_is_anim_prop(se->s_name.c_str())) return;

    XrrWriter w;
    w.w_u16(item_id);
    w.w_u16(field_mask);
    xrr_write_inv_fields(w, field_mask, xrr_item_snapshot_of_se(se));

    if (exclude_conn)
        mgr->send_rpc_all_except(static_cast<HSteamNetConnection>(exclude_conn),
                                 XrrMsgType::ITEM_STATE, w.buf);
    else
        mgr->send_rpc_all(XrrMsgType::ITEM_STATE, w.buf);
}

static void broadcast_item_remove(u16 item_id, u8 reason)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_session_active() || !mgr->is_host()) return;

    u32 exclude = pop_world_item_exclude(item_id);

    XrrWriter w;
    w.w_u16(item_id);
    w.w_u8(reason);

    if (exclude)
        mgr->send_rpc_all_except(static_cast<HSteamNetConnection>(exclude),
                                 XrrMsgType::ITEM_REMOVE, w.buf);
    else
        mgr->send_rpc_all(XrrMsgType::ITEM_REMOVE, w.buf);
}

// ── Host-side hooks ─────────────────────────────────────────────────────────

void xrr_on_world_item_reject(u16 item_id, u16 parent_id)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_session_active())
        return;

    // Peer side: queue NPC-rejected items for destruction.  The host is
    // authoritative for ground items; the peer's local NPC death drops are
    // duplicates that would stack on top of the host's ITEM_SPAWN.
    // Only suppress non-actor rejects — the peer player's own drops must stay.
    if (!mgr->is_host())
    {
        if (parent_id != 0 && g_pGameLevel)
        {
            CObject* actor = Level().CurrentEntity();
            if (!actor || actor->ID() != parent_id)
            {
                // §1 duty 2: a verb-issued detach lands here with exactly this
                // signature. Without the exemption the verb undoes itself on the
                // next frame's drain.
                if (peer_destroy_exempted(item_id))
                {
                    ++s_pd_exempted;
                    Msg("[xrRazom][possess] peer-destroy EXEMPT id=%u parent=%u — verb-issued move",
                        item_id, parent_id);
                    return;
                }

                // xrr_server_entity, not the registry: the non-alife NPC bolt has
                // no registry entry, and an empty fingerprint would make the drain
                // report say nothing for exactly the class this wave is about.
                CSE_Abstract* se = xrr_server_entity(item_id);

                PendingPeerDestroy e;
                e.local_id = item_id;
                e.parent   = parent_id;
                e.frame    = Device.dwFrame;
                // The cause discriminator. Process_event_reject knows the item
                // and its old parent but NOT who detached it — so ask the only
                // component that could have: if xrRazom issued a destroy for
                // this id this frame or last, the reject is our own cascade.
                e.ours     = xrr_release_in_flight(item_id);
                if (se) e.section = se->s_name.c_str();

                ++s_pd_enq_total;
                if (e.ours) ++s_pd_enq_ours; else ++s_pd_enq_ext;
                if (s_pd_enq_logged < XRR_PEERDESTROY_MAX_LINES)
                {
                    ++s_pd_enq_logged;
                    Msg("[xrRazom][diag] peer-destroy ENQUEUE #%u id=%u sec=%s parent=%u cause=%s",
                        s_pd_enq_total, item_id,
                        e.section.empty() ? "<no-cse>" : e.section.c_str(), parent_id,
                        e.ours ? "xrr-release" : "external");
                }
                s_pending_peer_destroys.push_back(std::move(e));
            }
        }
        return;
    }

    // §4.1 death settlement: this is the engine's universal "item left parent"
    // chokepoint (GE_OWNERSHIP_REJECT *and* GE_TRADE_SELL both land in
    // Process_event_reject), so it catches a host player looting a dead avatar's
    // corpse through the vanilla transfer_item path — which never goes through
    // xrr_transfer_item. Note it before the ground-item filter below: the item
    // is leaving an inventory, not arriving on the ground.
    xrr_note_avatar_item_reject(item_id, parent_id);

    // Host side: defer broadcast by one frame.  NPC death ejects ALL items
    // (ID_Parent=0xffff), then the engine re-parents non-weapon items back
    // to the corpse.  Checking next frame avoids broadcasting transient items.
    const CALifeSimulator* alife = ai().get_alife();
    if (!alife) return;

    CSE_Abstract* se = alife->objects().object(item_id, true);
    if (!is_ground_item_se(se))
        return;

    s_pending_rejects.push_back({ item_id, Device.dwFrame });
}

void xrr_on_world_item_online(u16 item_id)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_session_active() || !mgr->is_host()) return;

    if (xrr_is_world_item_suppressed(item_id, 0, /*spawn_seam=*/true))
        return;

    const CALifeSimulator* alife = ai().get_alife();
    if (!alife) return;

    CSE_Abstract* se = alife->objects().object(item_id, true);
    if (!is_ground_item_se(se)) return;

    broadcast_item_spawn(se);
}

// ── Creation seams + container arrival (stage 5c, §3.2/§3.3) ────────────────

// The owner of an avatar parent, as a connection. A fact about a peer's OWN
// avatar must never reach that peer: it has no self-mirror, so the fact would
// park in the parented-spawn retry queue for its full TTL and then expire
// loudly. Returns 0 when `parent_id` is not an avatar (host actor included).
static u32 avatar_owner_conn(u16 parent_id)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_player_dummy(parent_id)) return 0;

    const u64 netid = mgr->player_dummy_netid(parent_id);
    if (!netid) return 0;
    for (const auto& p : mgr->get_player_manager()->peers())
        if (p.netid == netid) return static_cast<u32>(p.conn);
    return 0;
}

// Creation census, per world entry. `offline_parent` counts the facts with no
// live parent that still do NOT emit — everything but an offline box, whose
// contents the peer owns on its own CSE. The rest (offline corpse, an avatar id
// with no CObject) would only park in the retry queue and expire.
static u32 s_create_emitted       = 0;
static u32 s_create_restock       = 0;
static u32 s_create_offline_parent= 0;
static u32 s_create_npc_parent    = 0;
static u32 s_create_gone          = 0;
// Every drop path names the fact it dropped. The 5c gate could measure that
// container spills produced no fact but not WHICH check ate them — a census
// that counts without naming cannot answer the only question a gate asks.
static u32 s_create_drop_lines    = 0;
static constexpr u32 XRR_CREATE_MAX_DROP_LINES = 40;

// ITEM_STATE apply census (peer). `refused` is the honest half: an id that
// names nothing here, a non-item wearing it, or our own actor's copy (duty 7).
static u32 s_state_applied = 0;
static u32 s_state_refused = 0;
static u32 s_state_parked  = 0;   // merged into a not-yet-materialised spawn
static u32 s_state_lines   = 0;
static constexpr u32 XRR_STATE_MAX_LINES = 40;

static void reset_state_diag(const char* reason)
{
    if (s_state_applied || s_state_refused)
        Msg("[xrRazom][diag] item-state census (%s): applied=%u (parked=%u) refused=%u",
            reason, s_state_applied, s_state_parked, s_state_refused);
    s_state_applied = s_state_refused = s_state_parked = s_state_lines = 0;
}

static void reset_creation_diag(const char* reason)
{
    if (s_create_emitted || s_create_restock || s_create_offline_parent
        || s_create_npc_parent || s_create_gone)
        Msg("[xrRazom][diag] item-creation census (%s): emitted=%u restock_excluded=%u "
            "offline_parent=%u live_npc_parent=%u gone_before_emit=%u",
            reason, s_create_emitted, s_create_restock, s_create_offline_parent,
            s_create_npc_parent, s_create_gone);
    s_create_emitted = s_create_restock = s_create_offline_parent = 0;
    s_create_npc_parent = s_create_gone = s_create_drop_lines = 0;
}

void xrr_on_item_created_in_parent(u16 item_id, u16 parent_id)
{
    if (parent_id == u16(-1)) return;     // free-standing — the online hook owns it

    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_session_active() || !mgr->is_host()) return;
    if (!g_pGameLevel) return;

    s_pending_creations.push_back({ item_id, parent_id, Device.dwFrame });
}

static void log_creation_drop(const PendingCreation& c, CSE_Abstract* se, const char* why)
{
    if (s_create_drop_lines >= XRR_CREATE_MAX_DROP_LINES) return;
    ++s_create_drop_lines;
    Msg("[xrRazom][diag] item-creation DROP id=%u sec=%s parent=%u (now %d) — %s",
        c.item_id, se ? se->s_name.c_str() : "<no-cse>", c.parent_id,
        se ? int(se->ID_Parent) : -1, why);
}

// Drained one frame after the seam fired — see PendingCreation.
static void drain_pending_creations()
{
    if (s_pending_creations.empty()) return;

    const u32 now = Device.dwFrame;

    auto w = s_pending_creations.begin();
    for (auto r = s_pending_creations.begin(); r != s_pending_creations.end(); ++r)
    {
        if (now <= r->frame) { if (w != r) *w = std::move(*r); ++w; continue; }

        // xrr_server_entity, NOT the alife registry (§1 duty 1). An item created
        // client-side into a container — an unload spill, a detached addon — is a
        // real parented server entity that need not have a registry row, which is
        // exactly the class the registry lookup here was silently dropping.
        CSE_Abstract* se = xrr_server_entity(r->item_id);
        if (!se || !smart_cast<CSE_ALifeItem*>(se) || se->ID_Parent != r->parent_id)
        {
            ++s_create_gone;   // destroyed, or already re-homed by its own channel
            log_creation_drop(*r, se, !se ? "no server entity"
                                    : !smart_cast<CSE_ALifeItem*>(se) ? "not an item"
                                    : "re-parented before the emit");
            continue;
        }

        // A trader restock is a WHOLESALE REPLACEMENT (buy_supplies destroys the
        // ruck and respawns it), and a stream of creation facts over that reopens
        // ADOPT-OVER-RELEASED — the exact hazard that made the stage 4 gate
        // replace the delta stream with a set reconcile (§2.4). The stock
        // snapshot (CONTAINER_SNAPSHOT kind=NPC) owns restocks; the seam stays
        // out of them entirely.
        if (xrr_host_restock_pending(r->parent_id))
        {
            ++s_create_restock;
            log_creation_drop(*r, se, "trader restock in progress");
            continue;
        }

        // "Not online YET" is not "offline": a holder's own spawn_supplies
        // creates its gear from inside the holder's spawn, one or more frames
        // before the holder's CObject exists. Give the parent a bounded window
        // to materialise before consulting the CSE, which exists from frame one
        // and would call that holder offline.
        CObject* pobj = Level().Objects.net_Find(r->parent_id);
        if (!pobj && now - r->frame <= XRR_CREATION_PARENT_WAIT_FRAMES)
        {
            if (w != r) *w = std::move(*r);
            ++w;
            continue;
        }

        // Parent classes a peer can actually resolve: a player (host actor or
        // avatar — always mirrored), a box (level-static, same id both sides), a
        // corpse (mirrored, and the class this stage's arrival hook is about).
        // A LIVE NPC is deliberately excluded, permanently: its mirror exists
        // only inside the host's broadcast set, so a fact for one that a peer
        // does not mirror can only park in the retry queue until it expires.
        // Live-NPC inventories travel as whole CONTAINER_SNAPSHOT kind=Npc sets
        // instead (join sweep, runtime-mirror broadcast, trade stock, corpse).
        //
        // Past the wait, a fill of a box that is offline right now travels too —
        // the peer applies it to its own box CSE. Only a box: parent_is_player
        // answers off the dummy registry alone and parent_is_container also
        // answers for an offline corpse, and the peer's spawn arm resolves
        // neither without a live CObject, so emitting either parks a fact
        // nothing can satisfy until its TTL.
        const bool deliverable = pobj
            ? (parent_is_player(r->parent_id) || parent_is_container(r->parent_id))
            : parent_is_box_cse(r->parent_id);
        if (!deliverable)
        {
            if (pobj)
            {
                ++s_create_npc_parent;
                log_creation_drop(*r, se, "parent is a live NPC (snapshot channel owns it)");
            }
            else
            {
                ++s_create_offline_parent;
                log_creation_drop(*r, se, "parent never came online");
            }
            continue;
        }

        // Already announced by another channel this frame (a container PUT arm
        // that spawned the entity itself, a gift materialization).
        if (xrr_is_world_item_suppressed(r->item_id, 0, /*spawn_seam=*/true))
        {
            ++s_create_gone;
            log_creation_drop(*r, se, "another channel already claimed it");
            continue;
        }

        ++s_create_emitted;
        broadcast_item_spawn_to(se, r->parent_id, avatar_owner_conn(r->parent_id));
    }
    s_pending_creations.erase(w, s_pending_creations.end());
}

void xrr_on_host_alife_item_release(u16 item_id, u16 parent_id)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_session_active() || !mgr->is_host()) return;
    if (!g_pGameLevel || parent_id == u16(-1)) return;

    CSE_Abstract* se = xrr_server_entity(item_id);
    if (!se || !smart_cast<CSE_ALifeItem*>(se)) return;

    if (!parent_is_player(parent_id) && !parent_is_container(parent_id)) return;

    // Same cascade guard the destroy hook uses: a holder being torn down takes
    // its children with it on every machine, and one REMOVE per child would
    // race that teardown.
    CObject* pobj = Level().Objects.net_Find(parent_id);
    const bool parent_dying = xrr_release_in_flight(parent_id)
                           || (pobj && pobj->getDestroy());
    if (parent_dying || xrr_is_world_item_suppressed(item_id)) return;

    // A queued creation fact for this id would announce an entity that is about
    // to stop existing — drop both rather than emit a spawn/remove pair.
    for (auto it = s_pending_creations.begin(); it != s_pending_creations.end(); ++it)
        if (it->item_id == item_id) { s_pending_creations.erase(it); return; }

    const u8 cause = removal_cause_for(parent_id);
    // Stating CONSUME means "gone everywhere", so the host's own record of the
    // item must go with it. The peer cannot report this one back to us.
    if (cause == XRR_ITEM_REMOVE_CONSUME)
        xrr_forget_avatar_item_by_avatar(parent_id, item_id);
    broadcast_item_remove(item_id, cause);
}

void xrr_on_container_item_arrived(u16 container_id, u16 item_id)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_session_active() || !mgr->is_host()) return;
    if (!g_pGameLevel) return;

    // Creation seams announce creations, ownership seams announce moves (§3.1).
    // An entity created into this container is already queued as a SPAWN — a
    // MOVE on top would be a second claim on the same fact.
    for (const auto& c : s_pending_creations)
        if (c.item_id == item_id) return;

    // Another channel is mid-announcement for this id (an owner→owner transfer
    // suppressed the world hooks, a drop echo). Its owner tells the peers.
    if (xrr_is_world_item_suppressed(item_id)) return;

    // xrr_server_entity, not the registry — same reason as the creation drain.
    CSE_Abstract* se = xrr_server_entity(item_id);
    if (!se || !smart_cast<CSE_ALifeItem*>(se)) return;

    broadcast_item_move(item_id, container_id);
}

void xrr_on_world_item_taken(u16 item_id, u16 new_parent)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_session_active() || !mgr->is_host()) return;
    if (!g_pGameLevel) return;

    // Purge phys-sync state unconditionally: pickup doesn't destroy the object,
    // so without this a taken item leaves a stale m_settled entry behind and a
    // re-drop within SETTLED_DISPLACED range of the old resting spot would never
    // be re-tracked (peer would then miss the drop's physics playback).
    mgr->phys_broadcast().on_object_destroyed(item_id);

    // Never announced → never move. Spawn-dedup entries (the host-side thrown
    // missile) are spawn-only and do not reach this check: peers were told about
    // that item by PLAYER_GRENADE_THROW, so a take of it is news they need. Since
    // stage-6 commit 4a the gift arms NOTHING, because broadcast_item_move below
    // does the per-recipient dest-self rewrite the gift's own stating used to
    // exist for. This hook is therefore the one voice for gifts, container and
    // trade moves alike; owner→owner intents still arm SENDER-SCOPED entries, and
    // pop_world_item_exclude turns those into the sender exclusion (the
    // sender predicted locally — dies with the prediction in 4b).
    if (xrr_is_world_item_suppressed(item_id)) return;

    // xrr_server_entity, not the registry (5d): the engine's non-alife NPC
    // bolt is a real, lootable corpse item with a server entity but no
    // registry row. While the relay existed it covered bolt takes; now this
    // seam is the only voice, and the registry-only lookup would silently
    // skip exactly that class.
    CSE_Abstract* se = xrr_server_entity(item_id);
    if (!se || se->ID_Parent != u16(-1)) return;
    if (!smart_cast<CSE_ALifeItem*>(se)) return;

    // Wave 6 stage 5a: a pickup is a parent change, not a removal — the peer
    // re-parents its live entity through the verb and the id survives. This is
    // the §7.2.1 fix: the old REMOVE destroyed the very precondition the later
    // SPAWN's verb call needed.
    broadcast_item_move(item_id, new_parent);
}

void xrr_on_world_item_offline(u16 item_id)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_session_active() || !mgr->is_host())
    {
        xrr_on_world_object_offline(item_id);  // safe no-op when not host
        return;
    }

    // Guard against the level-unload switch-offline flood (matching
    // xrr_on_alife_npc_offline): a volley of removes for the departing
    // level's ids would land on peers AFTER their map clear + new-level
    // spawn, where every unmapped id rolls the identity-fallback dice.
    if (!g_pGameLevel) return;

    mgr->phys_broadcast().on_object_destroyed(item_id);

    const CALifeSimulator* alife = ai().get_alife();
    if (!alife)
    {
        xrr_on_world_object_offline(item_id);
        return;
    }

    CSE_Abstract* se = alife->objects().object(item_id, true);
    if (is_ground_item_se(se))
    {
        if (!xrr_is_world_item_suppressed(item_id))  // never announced → never remove
            broadcast_item_remove(item_id, XRR_ITEM_REMOVE_OFFLINE);
    }
    else
        xrr_on_world_object_offline(item_id);
}

void xrr_on_world_item_destroy(u16 item_id, u16 parent_at_destroy)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_session_active() || !mgr->is_host())
    {
        xrr_on_world_object_destroy(item_id);
        return;
    }

    // Level-unload teardown guard — see xrr_on_world_item_offline.
    if (!g_pGameLevel) return;

    mgr->phys_broadcast().on_object_destroyed(item_id);

    const CALifeSimulator* alife = ai().get_alife();
    if (!alife)
    {
        xrr_on_world_object_destroy(item_id);
        return;
    }

    // Every arm keys on parent_at_destroy, NOT the entity's ID_Parent: the
    // engine rejected the item from its holder just before this hook, so the
    // SE always reads free-standing here, and reading ID_Parent instead would
    // route every held-item destroy through the free-standing arm.
    CSE_Abstract* se = alife->objects().object(item_id, true);
    if (parent_at_destroy == u16(-1))
    {
        if (is_ground_item_se(se)
            && !is_thrown_grenade_detonating(se)      // it goes off on its own everywhere
            && !xrr_is_world_item_suppressed(item_id))  // never announced → never remove
            broadcast_item_remove(item_id, XRR_ITEM_REMOVE_DESTROY);
        else if (!is_ground_item_se(se))
        {
            // The host's own thrown bolt is the vanilla fake missile — a server
            // entity with no alife record, so the arm above cannot see it — yet
            // peers hold a real adopted copy spawned off PLAYER_GRENADE_THROW,
            // and its ~45 s destroy_time is the only thing that ever ends that
            // copy's life. Deliberately narrow: a grenade detonation and every
            // other non-alife destroy must not start emitting removes.
            if (is_thrown_bolt_expiring(item_id))
                broadcast_item_remove(item_id, XRR_ITEM_REMOVE_DESTROY);
            xrr_on_world_object_destroy(item_id);
        }
    }
    else if (se && smart_cast<CSE_ALifeItem*>(se)
             && (parent_is_player(parent_at_destroy)
                 || parent_is_container(parent_at_destroy)))
    {
        // An item destroyed inside a player, or inside a box/corpse — peers
        // hold live copies of both classes, and (since 5c retired the
        // whole-container push) nothing else reports a box's item destroys.
        // §3.4's section swap made this visible: detaching a weapon's
        // menu_scope clones it at a new id and destroys the old one, and
        // without this the pre-swap weapon stayed on other machines as a
        // ghost. Live NPCs stay out — stage 6 owns that inventory.
        //
        // Avatar TEARDOWN is excluded: a disconnect/rejoin destroys the avatar
        // with its whole inventory in one recursive cascade, while
        // ENTITY_RELEASED already tears the mirror down on every peer with its
        // children. The avatar's own release is in flight during that cascade
        // (release_peer_proxy → xrr_release_entity → child recursion runs
        // inside the same Process_event_destroy call) — that's the
        // discriminator; getDestroy covers the tail of the same cascade.
        CObject* pobj = Level().Objects.net_Find(parent_at_destroy);
        const bool parent_dying = xrr_release_in_flight(parent_at_destroy)
                               || (pobj && pobj->getDestroy());
        if (!parent_dying && !xrr_is_world_item_suppressed(item_id))
        {
            const u8 cause = removal_cause_for(parent_at_destroy);
            if (cause == XRR_ITEM_REMOVE_CONSUME)
                xrr_forget_avatar_item_by_avatar(parent_at_destroy, item_id);
            broadcast_item_remove(item_id, cause);
        }
    }
}

// ── Join bulk ───────────────────────────────────────────────────────────────

// The ADDITIVE half of the world channel (§2.4a): it links or spawns, never
// releases. Destructive ground reconciliation is class-split elsewhere —
// STATIC_LIVE_SET, JOIN_EXPLOSIVES_AUTH, ITEM_REMOVE — so this bulk needs no
// surplus pass, which is exactly why it can be chunked with no FINAL flag and
// no terminator: each chunk is a complete, independently-appliable statement.
//
// Stage 6 commit 3: one XrrItemSnapshot per entry (was write_item_fields, whose
// merged `ammo` u16 and missing remaining_uses / gl_grenades silently dropped a
// partially-eaten eatable's uses and a GL-loaded weapon's grenade), chunked at
// XRR_BULK_CHUNK_BYTES like every sibling bulk.
void xrr_send_join_world_items(u32 conn_as_u32, u64 netid)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr) return;

    const CALifeSimulator* alife = ai().get_alife();
    if (!alife) return;

    HSteamNetConnection conn = static_cast<HSteamNetConnection>(conn_as_u32);
    JoinBulkChunker c(conn, XrrMsgType::JOIN_WORLD_ITEMS);
    u32 diag_lines = 0;

    const auto& objects = alife->objects().objects();
    for (const auto& kv : objects)
    {
        CSE_ALifeDynamicObject* obj = kv.second;
        if (!obj || !obj->m_bOnline) continue;
        // The channel's OWN membership predicate — stage 6 commit 3 replaced this
        // site's open-coded copy of it. A level-static explosive barrel is a
        // genuine CSE_ALifeItem, so the class test alone let every online barrel
        // ride the join bulk while the runtime channel excluded it; the peer
        // already owns those from its own all.spawn (JOIN_EXPLOSIVES_AUTH
        // reconciles them), so they were pure payload. Runtime-planted mines are
        // tagged in s_planted_explosives and still travel.
        if (!is_ground_item_se(obj)) continue;

        // A use-animation prop standing in the world is a leftover from a save
        // written before we stopped persisting them (fix_scripts sweeps them).
        // Shipping one in the join bundle hands every peer the same leftover —
        // and items_anm_dummy has no cform, so it is a crash the peer inherits
        // from the host's save rather than its own. Never travel one.
        if (xrr_section_is_anim_prop(obj->s_name.c_str())) continue;

        c.next_entry();
        // Prefers the LIVE object, which for an online ground item is the real
        // CInventoryItem — so remaining_uses and the canonical GL magazine come
        // from the item itself rather than from a CSE that cannot hold them.
        const XrrItemSnapshot snap = xrr_item_snapshot_of_se(obj);
        snap.write(c.w);
        c.w.w_f32(obj->o_Position.x);
        c.w.w_f32(obj->o_Position.y);
        c.w.w_f32(obj->o_Position.z);
        c.w.w_f32(obj->o_Angle.x);
        c.w.w_f32(obj->o_Angle.y);
        c.w.w_f32(obj->o_Angle.z);
        c.w.w_u8(item_is_fixed(static_cast<u16>(obj->ID)) ? 1u : 0u);
        c.w.w_u32(obj->m_tNodeID);
        c.w.w_u16(obj->m_tGraphID);

        // Gate evidence for the two fields the retired encoding lost. Only the
        // items that carry them, capped — a dense world is ~140 entries.
        if ((snap.remaining_uses > 0 || snap.gl_grenades > 0) && diag_lines < 20)
        {
            ++diag_lines;
            Msg("[xrRazom][diag] join-item OUT id=%u sec=%s uses=%u gl=0x%02X "
                "ammo=%u/%u", snap.item_id, snap.section.c_str(),
                snap.remaining_uses, snap.gl_grenades,
                snap.ammo_elapsed, snap.ammo_count);
        }
    }

    const u32 total = c.finish();
    Msg("[xrRazom] JoinWorldItems: %u items in %u chunk(s) -> peer %llu",
        total, c.chunks(), netid);
}

// ── Player-inventory replication (stage 5b) ────────────────────────────────
// Vanilla MP's model: every client gets every other player's full inventory.
// Each held item is one ITEM_SPAWN(parent = the player's id) fact — real
// entities at shared ids in the avatar mirrors, which is what lets a gift or
// a drop re-parent an entity every machine already owns.

// One ITEM_SPAWN payload per held item of `player_id` (the host actor or an
// avatar). The mirror torch registry owns its own peer-local device_torch, so
// the real torch is skipped rather than seating a second one.
static u32 build_player_item_facts(u16 player_id, xr_vector<xr_vector<u8>>& out)
{
    const CALifeSimulator* alife = ai().get_alife();
    if (!alife) return 0;

    CSE_Abstract* pse = alife->objects().object(player_id, true);
    if (!pse) return 0;

    CSE_ALifeDynamicObject* pdyn = smart_cast<CSE_ALifeDynamicObject*>(pse);
    const Fvector pos = pdyn ? pdyn->o_Position : Fvector{0, 0, 0};
    const u32 lvid = pdyn ? pdyn->m_tNodeID  : 0;
    const u16 gvid = pdyn ? pdyn->m_tGraphID : 0;

    u32 n = 0;
    for (u16 child_id : pse->children)
    {
        CSE_Abstract* cse = alife->objects().object(child_id, true);
        if (!cse || !smart_cast<CSE_ALifeItem*>(cse)) continue;
        if (xr_strcmp(cse->s_name.c_str(), "device_torch") == 0) continue;

        XrrWriter w;
        w.w_u16(child_id);
        xrr_item_snapshot_of_se(cse).write(w);
        // §2.2b: player_id 0 = the host actor — a RELATIVE id, sentinel on the wire.
        w.w_u16(player_id == 0 ? XRR_PARENT_HOST_ACTOR : player_id);
        w.w_f32(pos.x); w.w_f32(pos.y); w.w_f32(pos.z);
        w.w_f32(cse->o_Angle.x);
        w.w_f32(cse->o_Angle.y);
        w.w_f32(cse->o_Angle.z);
        w.w_u8(item_is_fixed(child_id) ? 1u : 0u);
        w.w_u32(lvid);
        w.w_u16(gvid);
        out.push_back(std::move(w.buf));
        ++n;
    }
    return n;
}

// Join: every player's held items to the joining peer — the host actor plus
// every avatar EXCEPT the joiner's own (the peer owns its own inventory; its
// avatar is the HOST-side representation of exactly those items).
void xrr_send_join_player_items(u32 conn_as_u32, u64 joiner_netid)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host()) return;
    if (!g_pGameLevel) return;

    xr_vector<u16> players;
    if (CObject* actor = Level().CurrentEntity())
        players.push_back(static_cast<u16>(actor->ID()));
    for (const auto& p : mgr->get_player_manager()->peers())
    {
        if (p.netid == joiner_netid) continue;
        const u32 avatar_h = mgr->player_dummy_host_id(p.netid);
        if (avatar_h) players.push_back(static_cast<u16>(avatar_h));
    }

    HSteamNetConnection conn = static_cast<HSteamNetConnection>(conn_as_u32);
    u32 total = 0;
    for (u16 pid : players)
    {
        xr_vector<xr_vector<u8>> facts;
        build_player_item_facts(pid, facts);
        for (auto& buf : facts)
            XrrRpcDispatcher::send_reliable(conn, XrrMsgType::ITEM_SPAWN, buf);
        total += static_cast<u32>(facts.size());
    }
    Msg("[xrRazom] JoinPlayerItems: %u items across %u players -> peer %llu",
        total, static_cast<u32>(players.size()), joiner_netid);
}

// Every gear entity is created through xrr_spawn_item_with_snapshot, i.e.
// through one of the two creation seams — so each item announces itself once
// (owner excluded), and a post-join broadcast here would only re-tell what the
// seam already said. The JOIN dump above stays: it covers items that existed
// BEFORE the peer joined, which no seam in this session ever fired for.

// ── Peer-side handlers ──────────────────────────────────────────────────────

// Defined in alife_simulator_script.cpp
extern CSE_Abstract* CALifeSimulator__spawn_item2(
    CALifeSimulator* self, LPCSTR section, const Fvector& position,
    u32 level_vertex_id, GameGraph::_GRAPH_ID game_vertex_id,
    ALife::_OBJECT_ID id_parent);

// Returns the new local item id, or u16(-1) on failure.
// defer_online=true (join-bulk path): create the alife SE now but postpone
// add_online (CObject creation) until the peer is past the load screen, since a
// CObject created during precache is never registered by the renderer. Runtime
// spawns pass false and online immediately.
static u16 spawn_ground_item(const XrrItemSnapshot& snap,
                              float x, float y, float z, const Fvector& angle,
                              bool fixed, u32 lvid, u16 gvid,
                              bool defer_online = false)
{
    CALifeSimulator* alife = const_cast<CALifeSimulator*>(ai().get_alife());
    if (!alife) return u16(-1);

    const Fvector pos{x, y, z};
    // Wave 1: adopt the host's ID when free locally. 0xffff falls back to a
    // fresh mint that carries NO identity (Wave 4) — the item is present and
    // lootable, the host simply cannot name it; xrr_adopt_host_id logs it.
    const u16 adopt = xrr_adopt_host_id(snap.item_id, snap.section.c_str());

    // The shared bake maps the ammo fields by CLASS: ammo_count for a box,
    // ammo_elapsed for a weapon magazine. A hand-rolled bake that writes
    // ammo_elapsed into both fields births a dropped ammo box's CSE with a
    // count of 0, repaired only by the later apply_to — so this must stay on
    // the shared helper, not a local one.
    //
    // gl_grenades and remaining_uses are deliberately not baked (matching the
    // shared spawn): they have no honest CSE representation here, and a ground
    // item is flCanSave=FALSE below, so nothing ever serializes this CSE. The
    // deferred apply_to owns both on the live object.
    CSE_Abstract* se = xrr_spawn_item_with_snapshot(alife, snap, pos, lvid, gvid,
                                                    u16(-1), adopt);
    if (!se) return u16(-1);

    // Host-authoritative ground mirror — never serialize into the peer's local
    // save (matches mirror/proxy/world-object/stash flCanSave policy). It is
    // re-synced via JOIN_WORLD_ITEMS / ITEM_SPAWN every session; a saved
    // copy resurrects as an untracked ghost and duplicates the host's re-send
    // when the players return to the level. The live CObject's cached m_server_flags
    // copy is repaired back to TRUE in xrr_on_object_net_spawn so the one live
    // flCanSave consumer (CGrenade::Useful → pickup gating + grenade-danger
    // checks in Actor_Feel) keeps vanilla behaviour; the save writer reads the
    // SE, not that cache. xrr_on_actor_item_take restores the SE flag when the
    // peer picks the item up into its inventory.
    if (CSE_ALifeObject* ao = smart_cast<CSE_ALifeObject*>(se))
        ao->m_flags.set(CSE_ALifeObject::flCanSave, FALSE);

    // Orient the CSE before it goes online: CGameObject::net_Spawn does
    // XFORM().setXYZ(E->o_Angle), so the object is BORN in the host's pose
    // instead of spawning identity and being corrected a frame later — which
    // is a race the physics simulation wins.
    se->o_Angle = angle;

    // Declared before add_online so the net_Spawn seam can pin the shell the
    // moment it exists — the body never gets a tick to fall in.
    if (fixed) xrr_note_item_spawns_fixed(static_cast<u16>(se->ID));

    CSE_ALifeDynamicObject* dyn = smart_cast<CSE_ALifeDynamicObject*>(se);
    if (dyn && !dyn->m_bOnline)
    {
        if (defer_online)
            // Postpone the CObject creation until the peer is past load.
            s_deferred_online.push_back({ static_cast<u16>(se->ID), Fvector{x, y, z},
                                          angle, fixed });
        else
        {
            alife->add_online(dyn, true);
            // A pinned item needs no fixup at all: the CSE already carries the
            // host's position and angle, net_Spawn builds from both, and the
            // shell is fixed before it can move. The +0.15 lift exists so a
            // SETTLING item doesn't spawn sunk into terrain and get shoved out
            // — applied to a pose the host declared exact, it just floats the
            // object 15 cm above where the host has it.
            if (!fixed)
                s_pending_fixups.push_back({ se->ID, {x, y + 0.15f, z}, angle,
                                             Device.dwFrame });
        }
    }

    return static_cast<u16>(se->ID);
}

static void release_ground_item(u16 local_id)
{
    const CALifeSimulator* alife = ai().get_alife();
    if (!alife) return;

    CSE_Abstract* se = alife->objects().object(local_id, true);
    if (!se) return;

    // Channel-ownership guard: local_id may come from the remove handler's
    // identity fallback (raw HOST id == whatever local entity wears that
    // number — host and peer runtime id pools recycle independently, so
    // collisions are routine and differ per peer). Only release what the item
    // channel can own: a free-standing item-class SE. CSE_ALifeItemExplosive
    // stays allowed (the explosives-auth reconcile releases through here);
    // creatures / world objects / proxies wearing a colliding id must survive
    // a stray remove. Mirrors the ID-collision guard on the spawn-link path.
    if (se->ID_Parent != u16(-1) || !smart_cast<CSE_ALifeItem*>(se))
    {
        Msg("![xrRazom] WorldItemRemove BLOCKED: local=%u sec=%s parent=%u — not a free-standing item",
            local_id, se->s_name.c_str(), se->ID_Parent);
        return;
    }

    // Peer-side phys-sync cleanup — host's hook runs from xrServer events,
    // peer has no equivalent so we drop kin-snapshot / body-disabled / etc.
    // here.  Idempotent for items (which usually aren't tracked).
    if (XrrNetManager* mgr = XrrNetManager::get())
        mgr->phys_broadcast().on_object_destroyed(local_id);

    xrr_release_entity(local_id);
}

// Returns true if the host_item_id already exists in the peer's local alife
// (all.spawn-resident — both clients have it by identity ID). In that case,
// records an identity link so downstream remove / pickup / physics resolves
// route through the existing entity and applies host-authoritative mutable
// state.  Returns false if no matching local SE exists OR if the local SE's
// section doesn't match the wire — caller should fall through to spawn the
// item as a genuine host-originated dynamic item.
//
// Wave 6 stage 1: when the local copy is PARENTED, `move_to` (non-null) turns
// this from a refusal into a re-parent. See the arm below. Callers that pass
// nullptr keep the pre-stage-1 behaviour.
static bool try_link_existing_world_item(const XrrItemSnapshot& snap,
                                          const Fvector* move_to = nullptr,
                                          u32 move_lvid = u32(-1), u16 move_gvid = u16(-1))
{
    const u16   host_item_id = snap.item_id;
    const char* section      = snap.section.c_str();

    // Wave 6 stage 1 (§1 duty 1): resolve through xrr_server_entity, not the
    // alife registry — the engine's non-alife NPC bolt is a real parented server
    // entity with no registry entry, and the verb resolves that way internally.
    ++s1_calls;
    CSE_Abstract* existing = xrr_server_entity(host_item_id);
    if (!existing) { ++s1_no_entity; return false; }

    // ID-collision guard: a peer-side spawn could hold this id for an unrelated
    // section. Hoisted above the parent test in stage 1 — xrr_move_item takes no
    // section, so checking the wire section is this caller's job. Same refusal
    // as before; a parented collision now logs instead of returning silently.
    if (xr_strcmp(existing->s_name.c_str(), section) != 0)
    {
        ++s1_sec_mismatch;
        Msg("![xrRazom] WorldItem link: section mismatch id=%u local=%s wire=%s parent=%u",
            host_item_id, existing->s_name.c_str(), section, u32(existing->ID_Parent));
        return false;
    }

    if (existing->ID_Parent == u16(-1)) ++s1_free; else ++s1_parented;
    if (s1_lines < XRR_S1_MAX_LINES)
    {
        ++s1_lines;
        Msg("[xrRazom][diag] worlditem-link: host=%u sec=%s parent=%u -> %s",
            host_item_id, section, u32(existing->ID_Parent),
            existing->ID_Parent == u16(-1) ? "free-standing (identity link)"
                                           : "PARENTED (stage 1 arm)");
    }

    if (existing->ID_Parent != u16(-1))
    {
        // Wave 6 stage 1: the host says this item is on the ground and we hold
        // it parented — move it, instead of refusing and letting the caller mint
        // a second entity for an id we already own. All seven duties live inside
        // the verb; don't repeat any here (a second physics fixup would fight
        // its own). On refusal it changes nothing, so we degrade to pre-stage-1
        // behaviour. Then fall through and apply the host's state as usual.
        //
        // ⚠ First reachable in stage 5a: the pickup used to arrive as
        // WORLD_ITEM_REMOVE and clear the peer's copy before the SPAWN, so
        // this precondition could not occur. ITEM_MOVE keeps the copy parented
        // (typically inside a player avatar mirror), and a host drop then
        // lands exactly here. See §7.3 of xrr_wave6_reparent_verb.md.
        if (!move_to) { ++s1_no_placement; return false; }  // join bulk — see the caller
        if (!xrr_move_item(host_item_id, 0xFFFFu, move_to, move_lvid, move_gvid,
                           /*host_stated=*/true))
            return false;                                  // the verb logged its own reason
        ++s1_verb_ok;
    }

    if (CSE_ALifeInventoryItem* inv = smart_cast<CSE_ALifeInventoryItem*>(existing))
        inv->m_fCondition = snap.condition;

    if (CSE_ALifeItemWeapon* wpn = smart_cast<CSE_ALifeItemWeapon*>(existing))
    {
        wpn->set_ammo_elapsed(snap.ammo_elapsed);
        wpn->ammo_type = snap.ammo_type;
        wpn->m_addon_flags.assign(snap.addon_state);
    }
    else if (CSE_ALifeItemAmmo* am = smart_cast<CSE_ALifeItemAmmo*>(existing))
    {
        // ammo_count, not ammo_elapsed — a box's stack size lives in the former
        // (the snapshot keeps them apart; the retired join wire merged both into
        // one u16 and this arm read the wrong half for every ammo box).
        am->a_elapsed = snap.ammo_count;
    }

    // The client-only fields (remaining_uses, the live GL magazine, the client
    // upgrade install) are the CALLER's job via xrr_defer_item_props — the CSE
    // cannot hold them and this arm's object may already be online.
    return true;
}

// The host actor as a PARENT id on this peer: its avatar mirror. Wave 5 stage 3
// stopped the host's actor riding the wire as the relative id 0, so it now wears
// a minted stand-in id (XrrNetManager::host_actor_wire_id) and a peer has NOTHING
// registered at 0 — decoding the sentinel back to 0 resolves to the peer's own
// actor and is refused by duty 7.
// 0 = not resolvable yet; the caller parks the fact, it does not act on it.
static u16 host_actor_parent_id()
{
    XrrNetManager* mgr = XrrNetManager::get();
    return mgr ? static_cast<u16>(mgr->host_avatar_host_id()) : 0;
}

// Registry hit first, identity LAST — the same order xrr_move_item's destination
// resolve uses. Stage 5c widened this from avatars-only to every parent class
// the creation seams can name (box, corpse, NPC mirror, runtime stash anchor).
// The identity arm is guarded by "a live local object actually wears that id",
// which is what a level-static box legitimately satisfies on both machines.
//
// Wave 5 turned the avatar and mirror arms into presence questions — they wear
// the host's id now, so they no longer change the VALUE. What survives is the
// from_registry flag, which gates the class check below. Only the runtime stash
// anchor is still a real local mint.
static u16 resolve_fact_parent(u16 parent_host)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !g_pGameLevel) return u16(-1);

    // §2.2b: the host actor travels as the sentinel and resolves to its avatar
    // mirror. Decoded HERE rather than at the wire read because this is the arm
    // the retry drain re-runs: the join dump can outrun the avatar mirror by
    // seconds (see the parked-fact queue), and a decode at the read would have
    // only "unknown" to answer with and would drop the fact for good.
    if (parent_host == XRR_PARENT_HOST_ACTOR)
    {
        parent_host = host_actor_parent_id();
        if (!parent_host) return u16(-1);
    }

    u16  local         = parent_host;
    bool from_registry = mgr->is_player_dummy(parent_host)              // peer avatar
                      || mgr->mirrors().is_mirror_or_corpse(parent_host); // NPC mirror / corpse
    if (!from_registry)
    {
        const u16 stash = XrrPdaSync::stash_local_id(parent_host);      // runtime stash anchor
        if (stash != u16(-1))
        {
            local         = stash;
            from_registry = true;
        }
    }

    CObject* o = Level().Objects.net_Find(local);
    if (!o || o->getDestroy()) return u16(-1);

    // The identity arm reaches a parent no registry claims — a level-static box
    // or a shared-id static NPC, both legitimate. It is still worth a sanity
    // filter: a fact naming a parent that cannot hold an item at all is a
    // malformed fact, not a resolution to act on. Silent: the caller parks the
    // fact and the expiry line names it once, instead of once per tick.
    if (!from_registry
        && !smart_cast<CInventoryBox*>(o) && !smart_cast<CEntityAlive*>(o))
        return u16(-1);

    // Duty 7: our own actor is never a fact destination — the peer owns its own
    // inventory. (A gift addressed to us arrives as ITEM_MOVE(DEST_SELF), whose
    // verb owns that one carve-out.)
    CObject* me = Level().CurrentEntity();
    if (me && me->ID() == local) return u16(-1);

    return local;
}

// Peer: a fact changed what is inside a container. NOTHING else re-reads an
// OPEN container UI — the delta/detach paths have always scheduled this
// refresh and the fact paths did not, which is the "reopen heals" class: the
// entity really was created/mutated locally, the panel just kept drawing the
// list it built when the player opened it.
static void refresh_if_container(u16 local_id)
{
    if (local_id == u16(-1) || !g_pGameLevel) return;
    CObject* o = Level().Objects.net_Find(local_id);
    if (!o) return;
    // Box, corpse — and since 4b a LIVE inventory owner too: a routed trade
    // buy's dest-self echo moves the item out of the trader mirror, and the
    // open trade window only re-reads it through this schedule (the Lua
    // on_container_ui_refresh handles both trade and loot panes, and no-ops
    // when no window is open).
    CEntityAlive* ea = smart_cast<CEntityAlive*>(o);
    if (smart_cast<CInventoryBox*>(o)
        || (ea && (!ea->g_Alive() || smart_cast<CInventoryOwner*>(o))))
        xrr_schedule_container_refresh(local_id);
}

// Returns true when the fact is CONSUMED (spawned, refreshed, or refused for
// a terminal reason); false = parent not ready, caller should park/keep it.
static bool spawn_item_into_parent(const XrrItemSnapshot& snap, u16 item_id, u16 parent_host)
{
    CALifeSimulator* alife = const_cast<CALifeSimulator*>(ai().get_alife());
    if (!alife) return false;

    const u16 parent_local = resolve_fact_parent(parent_host);

    // resolve_fact_parent requires a LIVE parent — that guard is the identity
    // arm's correctness condition, so an offline box lands here with no local
    // id. Parking would leave the peer reading that box empty until someone
    // walks up to it; its CSE is right here instead. The host-actor sentinel is
    // excluded: it resolves to an avatar mirror, which is never offline, so a
    // miss there really is "not ready yet" and belongs to the retry queue.
    CSE_ALifeInventoryBox* offline_box = nullptr;
    if (parent_local == u16(-1) && parent_host != XRR_PARENT_HOST_ACTOR)
    {
        CSE_ALifeInventoryBox* box = smart_cast<CSE_ALifeInventoryBox*>(xrr_server_entity(parent_host));
        if (box && !box->m_bOnline) offline_box = box;
    }
    if (parent_local == u16(-1) && !offline_box) return false;

    // Duplicate guard: the entity may already exist — a MOVE beat the dump, or
    // this is a resend. Same identity → refresh only; a section mismatch is an
    // id collision and is dropped loudly (a fresh mint would duplicate).
    if (CSE_Abstract* held = xrr_server_entity(item_id))
    {
        if (xr_strcmp(held->s_name.c_str(), snap.section.c_str()) == 0)
        {
            xrr_defer_item_props(item_id, snap);
            refresh_if_container(parent_local);
            return true;
        }
        Msg("![xrRazom] ItemSpawn(parent): id=%u wire=%s vs local %s — id collision, dropped",
            item_id, snap.section.c_str(), held->s_name.c_str());
        return true;
    }

    if (offline_box)
    {
        const u16 adopt = xrr_adopt_host_id(item_id, snap.section.c_str());
        CSE_Abstract* se = xrr_spawn_item_with_snapshot(alife, snap, offline_box->o_Position,
                                                        offline_box->m_tNodeID, offline_box->m_tGraphID,
                                                        parent_host, adopt);
        if (!se)
        {
            Msg("![xrRazom] ItemSpawn(parent): OFFLINE box %u spawn FAILED sec=%s",
                parent_host, snap.section.c_str());
            return true;
        }
        if (CSE_ALifeObject* ao = smart_cast<CSE_ALifeObject*>(se))
            ao->m_flags.set(CSE_ALifeObject::flCanSave, FALSE);
        // No xrr_defer_item_props: an offline child has no client object coming,
        // so the entry could only sit until its deadline. The se blob is the half
        // that has a CSE home and goes straight on.
        snap.apply_se_data_to_cse(static_cast<u16>(se->ID));
        Msg("[xrRazom] ItemSpawn(parent): id=%u sec=%s -> OFFLINE box %u (CSE apply)",
            item_id, snap.section.c_str(), parent_host);
        return true;
    }

    CObject* po = Level().Objects.net_Find(parent_local);
    CGameObject* pgo = po ? smart_cast<CGameObject*>(po) : nullptr;
    if (!pgo) return false;

    const Fvector pos  = po->Position();
    const u32     lvid = pgo->ai_location().level_vertex_id();
    const u16     gvid = pgo->ai_location().game_vertex_id();

    const u16 adopt = xrr_adopt_host_id(item_id, snap.section.c_str());
    CSE_Abstract* se = xrr_spawn_item_with_snapshot(alife, snap, pos, lvid, gvid,
                                                    parent_local, adopt);
    if (!se)
    {
        Msg("![xrRazom] ItemSpawn(parent): spawn FAILED sec=%s parent=%u",
            snap.section.c_str(), parent_local);
        return true;
    }

    // Mirror-held state is host-authoritative — never into the peer's save.
    if (CSE_ALifeObject* ao = smart_cast<CSE_ALifeObject*>(se))
        ao->m_flags.set(CSE_ALifeObject::flCanSave, FALSE);

    xrr_defer_item_props(se->ID, snap, parent_local);

    // The equip channel may be waiting on exactly this weapon: 5b forbids the
    // fallback mint for avatar mirrors (their real inventory is the only
    // source), so re-run the arm now that the real item exists.
    if (XrrNetManager* mgr = XrrNetManager::get())
        if (mgr->is_player_dummy_local(parent_local))
            mgr->mirrors().rearm(parent_local);

    refresh_if_container(parent_local);
    return true;
}

void xrr_handle_item_spawn(XrrReader& rd)
{
    const u16 host_item_id = rd.r_u16();
    XrrItemSnapshot snap;
    if (!snap.read(rd)) return;
    u16 parent = rd.r_u16();
    const float x = rd.r_f32(), y = rd.r_f32(), z = rd.r_f32();
    Fvector angle;
    angle.x = rd.r_f32(); angle.y = rd.r_f32(); angle.z = rd.r_f32();
    const bool fixed = rd.r_u8() != 0;
    const u32 lvid = rd.r_u32();
    const u16 gvid = rd.r_u16();
    if (!rd.good() || snap.section.empty()) return;

    // §2.2b: 0 is inexpressible now. The host actor arrives as the sentinel and
    // is carried UNDECODED into the parented arm below — resolve_fact_parent
    // turns it into the host's avatar mirror, and parks the fact for retry for
    // as long as the join bulk still owes this peer that mirror.
    if (parent == 0)
    {
        Msg("![xrRazom] ItemSpawn %s(%u): raw 0 parent on the wire — retired encoding, dropped",
            snap.section.c_str(), host_item_id);
        return;
    }

    if (parent != u16(-1))
    {
        if (!spawn_item_into_parent(snap, host_item_id, parent))
            s_pending_parented.push_back({ std::move(snap), host_item_id, parent,
                                           Device.dwTimeGlobal + PARENTED_SPAWN_TTL_MS });
        return;
    }

    // Wave 4: identity is structural — try_link IS the recycled-id staleness
    // guard (entity present at the id + section match). A mismatch falls
    // through to a fresh spawn.
    //
    // Wave 6 stage 1: the runtime arm gets the verb — an id the peer holds
    // PARENTED is moved to the ground instead of refused (the placement is
    // what enables the move). Stage 5a is this arm's first reachable caller:
    // the pickup no longer destroys the precondition (§7.2.1).
    u16 local_id;
    const Fvector wire_pos{ x, y, z };
    if (try_link_existing_world_item(snap, &wire_pos, lvid, gvid))
        local_id = host_item_id;                                 // identity-link or verb-moved
    else
        local_id = spawn_ground_item(snap, x, y, z, angle, fixed, lvid, gvid);

    if (local_id == u16(-1)) return;

    // Client-only snapshot fields (remaining_uses, GL round) + the se_object
    // blob — none of them has a CSE representation, so the bake cannot carry them.
    // Deferred: the spawn arm's object is not online yet, and for the link arm
    // the writes are no-ops once the baked values already match.
    xrr_defer_item_props(local_id, snap);
}

void xrr_handle_item_move(XrrReader& rd)
{
    const u16 host_item_id = rd.r_u16();
    u16 new_parent         = rd.r_u16();
    const float x = rd.r_f32(), y = rd.r_f32(), z = rd.r_f32();
    Fvector angle;
    angle.x = rd.r_f32(); angle.y = rd.r_f32(); angle.z = rd.r_f32();
    const bool fixed = rd.r_u8() != 0;
    const u32 lvid = rd.r_u32();
    const u16 gvid = rd.r_u16();
    if (!rd.good() || !g_pGameLevel) return;

    // 4b: any move fact about an id is the answer (or the pre-emption) of a
    // pending intent on it — the in-flight guard releases the item for clicks.
    xrr_intent_clear_inflight(host_item_id);

    // §2.2b: the host actor arrives as the sentinel and resolves to its avatar
    // mirror. Unlike the spawn arm there is no retry queue here, so an
    // unresolvable host avatar is a dropped fact and says so — but a move into
    // the host's inventory presupposes a session already streaming deltas, by
    // which point Phase A has long since delivered that mirror.
    // (XRR_ITEM_DEST_SELF passes through untouched — the verb owns that one.)
    if (new_parent == XRR_PARENT_HOST_ACTOR)
    {
        new_parent = host_actor_parent_id();
        if (!new_parent)
        {
            Msg("![xrRazom] ItemMove %u: host actor's avatar mirror is not registered "
                "— fact dropped", host_item_id);
            return;
        }
    }
    else if (new_parent == 0)
    {
        Msg("![xrRazom] ItemMove %u: raw 0 dest on the wire — retired encoding, dropped",
            host_item_id);
        return;
    }

    // Nothing at that id → nothing to move. Routine, not an anomaly: the host
    // also announces moves of items this peer never held (e.g. an item from
    // the host's own starting inventory entering a box) — the owning channel's
    // adopt-spawn covers those.
    CSE_Abstract* cur = xrr_server_entity(host_item_id);
    if (!cur)
        return;

    // NO "already true" shortcut here. `new_parent` is a HOST id and
    // `cur->ID_Parent` a LOCAL one — comparing them raw is identity-first
    // resolution, which the verb refuses on purpose. The two coincide for most
    // classes since wave 5, but NOT for the runtime stash anchor, which is still
    // a peer-local mint that only the verb's destination resolve translates.
    //
    // The verb's own post-resolution test (`cur_parent == want_parent`) is the
    // authoritative one; this shortcut only ever existed to spare a log line on
    // the NPC-death burst, which is capped there instead.

    // The container the item is LEAVING: if a peer has that panel open, the item
    // has to disappear from it now, not on reopen.
    const u16 old_parent_local = cur->ID_Parent;

    // The verb is the ONLY parent-writing path (task constraint). It refuses
    // and changes nothing on failure, logging its own reason.
    const Fvector pos{ x, y, z };
    if (new_parent == u16(-1))
    {
        if (xrr_move_item(host_item_id, 0xFFFFu, &pos, lvid, gvid, /*host_stated=*/true))
        {
            // The move places the item; only the fixup poses it. Ids are shared,
            // so the host id is the local one. A pinned item is skipped for the
            // same reason as at spawn — the lift would float it off its pose.
            if (!fixed)
                xrr_queue_world_item_fixup(host_item_id, pos, angle);
            refresh_if_container(old_parent_local);
        }
        return;
    }
    if (xrr_move_item(host_item_id, new_parent, nullptr,
                      u32(-1), u16(-1), /*host_stated=*/true))
    {
        refresh_if_container(old_parent_local);
        if (CSE_Abstract* moved = xrr_server_entity(host_item_id))
            refresh_if_container(moved->ID_Parent);   // the LOCAL parent the verb resolved
        return;
    }

    // Refused (offline mirror destination, CanTakeItem, dest resolves to our
    // own actor, …). Degrade to the pre-split pickup semantics for a
    // free-standing copy: release it so the peer doesn't keep a ghost ground
    // item the host has already handed to an owner. A parented copy is left to
    // its owning channel — exactly the old REMOVE's BLOCKED outcome.
    CSE_Abstract* se = xrr_server_entity(host_item_id);
    if (se && se->ID_Parent == u16(-1) && smart_cast<CSE_ALifeItem*>(se))
    {
        Msg("[xrRazom][possess] ItemMove %u -> %u refused by the verb — releasing the "
            "free-standing local copy (pre-split pickup semantics)",
            host_item_id, new_parent);
        release_ground_item(host_item_id);
    }
}

void xrr_handle_item_remove(XrrReader& rd)
{
    const u16 host_item_id = rd.r_u16();
    const u8  reason       = rd.r_u8();
    if (!rd.good() || !g_pGameLevel) return;

    xrr_intent_clear_inflight(host_item_id);   // 4b: see xrr_handle_item_move

    if (reason == XRR_ITEM_REMOVE_OFFLINE)
    {
        // The whole point of the cause split: offline is not destruction. The
        // entity AND its id stay — a later re-online arrives as ITEM_SPAWN and
        // identity-links right back onto this copy.
        Msg("[xrRazom] ItemRemove: id=%u went offline on the host — kept (id not freed)",
            host_item_id);
        return;
    }

    CSE_Abstract* se = xrr_server_entity(host_item_id);
    if (!se) return;

    if (se->ID_Parent == u16(-1))
    {
        // release_ground_item re-checks class + free-standing (channel-ownership
        // guard) and does the phys-sync cleanup.
        release_ground_item(host_item_id);
        return;
    }

    // DESTROY of a held copy — the host destroyed the real entity and this
    // machine still holds its mirror. Two holder classes qualify, the same two
    // the destroy hook emits for: a player avatar mirror (a pickup MOVE parked
    // it there) and a box / corpse. Never a live NPC (stage 6 owns that
    // inventory), and — for a plain DESTROY — never our own actor: duty 7, a
    // peer's own inventory is peer-authoritative and must not be edited by a
    // fact it did not originate.
    //
    // CONSUME (stage 8a) is exactly that one carve-out. The host's quest
    // machinery consumed a turn-in item that lives in OUR hands, and there is no
    // other way for it to say so — under shared ids the entity it destroyed and
    // the one we hold are the same id. This is the third duty-7 relaxation and
    // it follows the same rule as §7.14's host-stated gift: the host STATING a
    // fact about our inventory is authority, not prediction. Peer-side
    // prediction stays banned; nothing here lets us act first.
    if ((reason == XRR_ITEM_REMOVE_DESTROY || reason == XRR_ITEM_REMOVE_CONSUME)
        && smart_cast<CSE_ALifeItem*>(se))
    {
        XrrNetManager* mgr = XrrNetManager::get();
        CObject* me = Level().CurrentEntity();
        const u16 holder = se->ID_Parent;
        const bool own_actor = me && holder == me->ID();
        const bool ours_to_release = mgr && me
                                  && (own_actor
                                      ? reason == XRR_ITEM_REMOVE_CONSUME
                                      : (mgr->is_player_dummy_local(holder)
                                         || parent_is_container(holder)));
        if (ours_to_release)
        {
            Msg("[xrRazom] ItemRemove: id=%u sec=%s destroyed inside %u%s — releasing "
                "the mirror copy", host_item_id, se->s_name.c_str(), holder,
                own_actor ? " (OUR OWN actor — host-stated CONSUME)" : "");
            mgr->phys_broadcast().on_object_destroyed(host_item_id);
            xrr_release_entity(host_item_id);
            refresh_if_container(holder);   // an open panel must lose it now
            return;
        }
    }

    Msg("[xrRazom] ItemRemove: id=%u sec=%s parent=%u reason=%u — parented copy left to "
        "its owning channel", host_item_id, se->s_name.c_str(), se->ID_Parent, reason);
}

void xrr_handle_item_state(XrrReader& rd)
{
    const u16 host_item_id = rd.r_u16();
    const u16 field_mask   = rd.r_u16();
    if (!rd.good()) return;

    PeerInventoryItem diff{};
    if (!xrr_read_inv_fields(rd, field_mask, diff)) return;

    // Never re-parents — parentage is the verb's alone (task constraint). The
    // apply owns its own class guard and duty-7 refusal.
    bool applied = xrr_apply_item_state(host_item_id, field_mask, diff);
    bool parked  = false;

    // Not here YET is not the same as not ours. A parented ITEM_SPAWN waits in
    // the retry queue until its holder's mirror exists, and every state fact
    // for that item in the meantime would be refused against an entity that
    // does not exist. Merge the fields into the parked fact instead, so the
    // entity materialises with the newest state the host has stated.
    if (!applied)
    {
        for (auto& p : s_pending_parented)
        {
            if (p.item_id != host_item_id) continue;
            xrr_merge_inv_fields(field_mask, diff, p.snap);
            applied = parked = true;
            ++s_state_parked;
            break;
        }
    }

    if (applied) ++s_state_applied; else ++s_state_refused;

    // An ammo count or an addon bitfield that changed inside an OPEN box/corpse
    // is only visible once the panel re-reads it.
    if (CSE_Abstract* changed = xrr_server_entity(host_item_id))
        refresh_if_container(changed->ID_Parent);

    // A REFUSAL is always named. The cap exists for the applied stream, but
    // the refusals are the half a gate needs to read to learn which items were
    // dropped and why.
    if (!applied || s_state_lines < XRR_STATE_MAX_LINES)
    {
        ++s_state_lines;
        CSE_Abstract* se = xrr_server_entity(host_item_id);
        Msg("[xrRazom][diag] ItemState id=%u mask=0x%03X sec=%s parent=%u -> %s",
            host_item_id, field_mask,
            se ? se->s_name.c_str() : "<none>",
            se ? se->ID_Parent : u16(-1),
            parked ? "merged into a parked spawn"
                   : applied ? "applied" : "refused");
    }
}

// A join ground item's add_online is postponed until POSTLOAD_SETTLE_FRAMES past
// precache and then drained a few per frame, while xrr_defer_item_props measures
// its deadline from the moment we queue — mid-load. The 2 s default would expire
// on EVERY entry before its object existed, silently, taking the client-only
// fields with it. Same window and same reasoning as the world-create gear
// injection (xrr_pending_restore.cpp).
static constexpr u32 JOIN_ITEM_PROPS_DEADLINE_MS = 120000;

void xrr_handle_join_world_items(XrrReader& rd)
{
    const u16 count = rd.r_u16();
    u16 linked = 0, spawned = 0, failed = 0, diag_lines = 0;

    for (u16 i = 0; i < count; ++i)
    {
        XrrItemSnapshot snap;
        // A short read costs stream alignment for every entry behind it, so stop
        // reading this chunk. Chunks are self-contained statements — the rest of
        // the bulk arrives and applies independently.
        if (!snap.read(rd)) break;
        const float x = rd.r_f32(), y = rd.r_f32(), z = rd.r_f32();
        Fvector angle;
        angle.x = rd.r_f32(); angle.y = rd.r_f32(); angle.z = rd.r_f32();
        const bool fixed = rd.r_u8() != 0;
        const u32   lvid = rd.r_u32();
        const u16   gvid = rd.r_u16();
        if (!rd.good() || snap.section.empty()) break;

        u16 local_id;
        // Wave 6 stage 1, DECIDED: no verb on the join bulk (no `move_to`).
        // It couldn't work — this path defers add_online past precache, so the
        // source CObject usually doesn't exist and Level().CurrentEntity() is
        // null, which the verb refuses on. And it would be wrong anyway: §2.4a
        // makes this bulk the ADDITIVE half of the world channel. Parentage
        // disagreements at join belong to the corpse/container reconcile.
        if (try_link_existing_world_item(snap))
        {
            local_id = snap.item_id;
            ++linked;
        }
        else
        {
            // Defer add_online until the peer is past the load screen — a CObject
            // created during precache is never registered by the renderer.
            local_id = spawn_ground_item(snap, x, y, z, angle, fixed, lvid, gvid, /*defer_online=*/true);
            if (local_id != u16(-1)) ++spawned;
        }

        if (local_id == u16(-1)) { ++failed; continue; }

        // The post-online half: remaining_uses, the live GL magazine, the client
        // upgrade install + InitAddons, and the se_object blob onto the CSE (which
        // exists now — spawn_ground_item created it, only its onlining is
        // deferred). Stage 6 commit 3 added this call: the join bulk was the last
        // item channel with no deferred apply at all, so even the fields the old
        // wire DID carry only reached the CSE, never the live item.
        xrr_defer_item_props(local_id, snap, u16(-1), JOIN_ITEM_PROPS_DEADLINE_MS);

        // Gate evidence for the two fields the retired encoding dropped. Capped
        // as a runaway guard; in practice only partially-used eatables and
        // GL-loaded weapons print.
        if ((snap.remaining_uses > 0 || snap.gl_grenades > 0) && diag_lines < 8)
        {
            ++diag_lines;
            Msg("[xrRazom][diag] join-item IN host=%u local=%u sec=%s uses=%u gl=0x%02X "
                "ammo=%u/%u -> %s", snap.item_id, local_id, snap.section.c_str(),
                snap.remaining_uses, snap.gl_grenades, snap.ammo_elapsed, snap.ammo_count,
                local_id == snap.item_id ? "identity" : "re-minted");
        }
    }

    Msg("[xrRazom] JoinWorldItems: received %u items (linked=%u spawned=%u failed=%u)",
        count, linked, spawned, failed);
}

// ── Explosive-prop authoritative reconciliation ───────────────────────────
// Sent at every join + level transition.  Host snapshots every independent
// CSE_ALifeItemExplosive in its alife (online + offline); peer releases any
// local explosive whose ID isn't in the snapshot.
//
// Why explosives specifically: they're the only CSE_ALifeItem subclass that
// vanilla Anomaly places loose in all.spawn, so they're the only category
// where both sides' alife load identical copies that can drift apart when
// the host destroys / removes one out-of-band.

void xrr_send_join_explosives_auth(HSteamNetConnection conn, u64 netid)
{
    const CALifeSimulator* alife = ai().get_alife();
    if (!alife) return;

    XrrWriter ids_buf;
    u16 count = 0;

    const auto& objects = alife->objects().objects();
    for (const auto& kv : objects)
    {
        CSE_Abstract* se = kv.second;
        if (!se || se->ID_Parent != u16(-1)) continue;
        if (!smart_cast<CSE_ALifeItemExplosive*>(se)) continue;
        // Runtime-planted mines are world-item-managed (spawned + reconciled via
        // the world-item channel), not level-static all.spawn props — leave them
        // out of the auth set and let their own channel own their lifecycle.
        if (s_planted_explosives.count(se->ID)) continue;
        ids_buf.w_u16(static_cast<u16>(se->ID));
        ++count;
    }

    XrrWriter w;
    w.w_u16(count);
    if (count > 0)
        w.buf.insert(w.buf.end(), ids_buf.buf.begin(), ids_buf.buf.end());

    XrrRpcDispatcher::send_reliable(conn, XrrMsgType::JOIN_EXPLOSIVES_AUTH, w.buf);
    Msg("[xrRazom] JoinExplosivesAuth: %u IDs -> peer %llu", count, netid);
}

void xrr_handle_join_explosives_auth(XrrReader& rd)
{
    const u16 count = rd.r_u16();

    xr_set<u16> host_set;
    for (u16 i = 0; i < count; ++i)
        host_set.insert(rd.r_u16());

    if (!g_pGameLevel) return;

    const CALifeSimulator* alife = ai().get_alife();
    if (!alife) return;

    // Collect IDs to release in a separate pass — release_ground_item dispatches
    // GE_DESTROY / alife->release(), either of which mutates the alife object
    // table we're iterating.
    xr_vector<u16> to_release;
    const auto& objects = alife->objects().objects();
    for (const auto& kv : objects)
    {
        CSE_Abstract* se = kv.second;
        if (!se || se->ID_Parent != u16(-1)) continue;
        if (!smart_cast<CSE_ALifeItemExplosive*>(se)) continue;
        const u16 id = static_cast<u16>(se->ID);
        // Under identity, a mirror's local id equals its host id, so a mirror
        // the host still has is already caught by host_set.count(id) above —
        // no separate mirror-skip is needed; one the host no longer has SHOULD
        // be released, which is this pass's whole job.
        if (host_set.count(id)) continue;
        to_release.push_back(id);
    }

    for (u16 id : to_release)
        release_ground_item(id);

    Msg("[xrRazom] JoinExplosivesAuth: host set=%u local released=%u",
        static_cast<u32>(host_set.size()), static_cast<u32>(to_release.size()));
}

