#include "stdafx.h"
#include "pch_script.h"
#include "xrr_item_facts_peer.h"
#include "xrr_container_sync.h"   // xrr_defer_item_props, refresh
#include "xrr_item_snapshot.h"    // xrr_spawn_item_with_snapshot
#include "xrr_entity_release.h"   // xrr_server_entity, xrr_release_entity
#include "xrr_mirror_map.h"       // xrr_adopt_host_id
#include "xrr_possession.h"       // the move verb, the InvFieldMask codec, the intent guard
#include "../net/xrr_net_manager.h"
#include "../core/xrr_buf.h"
#include "../player/xrr_peer_proxy.h"   // xrr_proxy_host_avatar_host_id
#include "Level.h"
#include "GameObject.h"
#include "InventoryOwner.h"       // refresh_if_container: the live-owner arm
#include "PhysicsShellHolder.h"
#include "../../xrphysics/PhysicsShell.h"   // the pin: per-element Fix()
#include "ai_object_location.h"   // the live-holder arm's lvid/gvid
#include "ai_space.h"
#include "alife_simulator.h"
#include "alife_object_registry.h"
#include "xrServer_Objects_ALife_Items.h"

// ── Handler preamble ────────────────────────────────────────────────────────

// The entity a fact names. xrr_server_entity, not the alife registry: the
// engine's non-alife NPC bolt is ordinary lootable loot with no registry row.
static CSE_Abstract* fact_entity(u16 item_id)
{
    if (!g_pGameLevel) return nullptr;
    return xrr_server_entity(item_id);
}

// A wire parent id and the holder it names here. cls == None means "not a fact
// destination": nothing resolvable at the id, or our own actor by raw id — a
// gift to us arrives as ITEM_MOVE(DEST_SELF). XRR_PARENT_OWN_ACTOR is the one
// fact that lands in our actor: an item the host created inside our avatar.
struct FactHolder
{
    u16       id { u16(-1) };
    XrrHolder h;
    bool      ok() const { return h.cls != XrrHolderClass::None; }
};

static FactHolder resolve_fact_holder(u16 parent_wire)
{
    FactHolder f;
    if (!g_pGameLevel) return f;

    // The host actor travels as the sentinel, decoded HERE rather than at the
    // wire read: this is the arm the retry drain re-runs, and a decode at the
    // read would drop the fact for good while the mirror is still missing.
    if (parent_wire == XRR_PARENT_HOST_ACTOR)
    {
        XrrNetManager* mgr = XrrNetManager::get();
        const u32 avatar = mgr ? xrr_proxy_host_avatar_host_id(mgr) : 0;
        if (!avatar) return f;
        parent_wire = static_cast<u16>(avatar);
    }

    CObject* me = Level().CurrentEntity();
    if (parent_wire == XRR_PARENT_OWN_ACTOR)
    {
        if (!me) return f;
        f.id = static_cast<u16>(me->ID());
        f.h  = xrr_classify_holder(f.id);
        return f;
    }
    if (me && me->ID() == parent_wire) return f;

    const XrrHolder h = xrr_classify_holder(parent_wire);
    if (h.cls == XrrHolderClass::None) return f;
    f.id = parent_wire;
    f.h  = h;
    return f;
}

// A fact changed what is inside a container. NOTHING else re-reads an OPEN
// container UI — the panel keeps drawing the list it built at open time. A live
// inventory owner counts too, for the open trade window; the Lua
// on_container_ui_refresh handles both panes and no-ops when closed.
static void refresh_if_container(u16 id)
{
    if (id == u16(-1) || !g_pGameLevel) return;
    const XrrHolder h = xrr_classify_holder(id);
    if (h.is_container() || (h.live && smart_cast<CInventoryOwner*>(h.live)))
        xrr_schedule_container_refresh(id);
}

// ── Physics placement ───────────────────────────────────────────────────────

// Ids the host declared pinned, waiting for their copy's physics shell. A queue
// rather than a plain set because an entity that never arrives (a level change
// in the deferred-online gap) would otherwise leave the number pinned for
// whatever inherits it.
static xr_vector<XrrDeferred> s_spawn_fixed;
static constexpr u32 SPAWN_FIXED_WAIT_FRAMES = 600;

// A CGameObject is created from a queued spawn packet, so its shell cannot be
// posed at add_online time — this is that pose, applied once the object exists.
struct PendingFixup : XrrDeferred
{
    Fvector pos;
    Fvector angle;   // o_Angle — the same euler net_Spawn orients from
};
static xr_vector<PendingFixup> s_pending_fixups;
static constexpr u32 FIXUP_WAIT_FRAMES = 60;

static void note_spawn_fixed(u16 id)
{
    s_spawn_fixed.push_back({ id, Device.dwFrame, Device.dwFrame + SPAWN_FIXED_WAIT_FRAMES });
}

static void forget_spawn_fixed(u16 id)
{
    for (auto it = s_spawn_fixed.begin(); it != s_spawn_fixed.end(); )
        it = (it->id == id) ? s_spawn_fixed.erase(it) : it + 1;
}

void xrr_queue_world_item_fixup(u16 local_id, const Fvector& pos, const Fvector& angle)
{
    // Placed ON the resting spot, not sunk into it.
    s_pending_fixups.push_back({ { local_id, Device.dwFrame, Device.dwFrame + FIXUP_WAIT_FRAMES },
                                 { pos.x, pos.y + 0.15f, pos.z }, angle });
}

// The host's exact pose, no lift: a pin sits where the host's shell rests.
static void queue_exact_fixup(u16 id, const Fvector& pos, const Fvector& angle)
{
    s_pending_fixups.push_back({ { id, Device.dwFrame, Device.dwFrame + FIXUP_WAIT_FRAMES },
                                 pos, angle });
}

static void forget_fixup(u16 id)
{
    for (auto it = s_pending_fixups.begin(); it != s_pending_fixups.end(); )
        it = (it->id == id) ? s_pending_fixups.erase(it) : it + 1;
}

// setXYZ from o_Angle, the same call net_Spawn makes: one orientation
// convention, no physics quaternion to mis-convert. False until the shell exists.
static bool pose_shell(u16 id, const Fvector& pos, const Fvector& angle)
{
    CObject* obj = g_pGameLevel ? Level().Objects.net_Find(id) : nullptr;
    CPhysicsShellHolder* psh = obj ? smart_cast<CPhysicsShellHolder*>(obj) : nullptr;
    if (!psh || !psh->PPhysicsShell()) return false;

    Fmatrix xf;
    xf.setXYZ(angle);
    xf.c = pos;
    psh->XFORM().set(xf);
    psh->PPhysicsShell()->SetGlTransformDynamic(xf);
    return true;
}

// Pinning is Fix() on every element: the exact state the host's `fixed` byte
// measured, and what the mod-facing freeze (cphysics_shell_scripted::freeze)
// does. CPHObject::Freeze answers a different question.
static void fix_shell(CGameObject* go)
{
    CPhysicsShell* sh = xrr_item_shell(go);
    if (!sh) return;
    for (u16 i = 0; i < sh->get_ElementsNumber(); ++i)
        sh->get_ElementByStoreOrder(i)->Fix();
}

// The placement tail a copy that LINKED (or was moved by the verb) has to adopt:
// the fact carried it. Online — pin it at its first shell if the host says
// fixed, else queue the pose; offline — the CSE fields its next net_Spawn reads.
static void apply_placement_to_copy(u16 id, const XrrItemPlacement& pl)
{
    CSE_Abstract* se = fact_entity(id);
    CSE_ALifeDynamicObject* dyn = smart_cast<CSE_ALifeDynamicObject*>(se);

    if (dyn && dyn->m_bOnline)
    {
        // A pinned item needs no fixup — its pose is the host's already and the
        // anti-sink lift would only float it.
        if (!pl.fixed) { xrr_queue_world_item_fixup(id, pl.pos, pl.angle); return; }

        // No shell yet means the spawn is still in the net queue, or the reject
        // that freed a held copy has not reached the client: the drain pins it
        // the frame the shell appears.
        CObject* o = Level().Objects.net_Find(id);
        CGameObject* go = o ? smart_cast<CGameObject*>(o) : nullptr;
        if (go && xrr_item_shell(go)) fix_shell(go);
        else                          note_spawn_fixed(id);
        return;
    }

    // Only the pose: nothing bounds when this peer's a-life onlines the copy, so
    // a pin declared now would expire before it could act.
    if (!se) return;
    se->o_Angle = pl.angle;
    if (dyn) dyn->o_Position = pl.pos;
}

// ── Deferred online ─────────────────────────────────────────────────────────
// A CObject created while the level is still precaching (dwPrecacheFrame > 0) is
// never registered by the renderer — present and flagged visible, never drawn.
// So a join-bulk item creates its CSE at join and onlines a settle window past
// load.
struct DeferredOnline { u16 id; Fvector pos; Fvector angle; bool fixed; };
static xr_vector<DeferredOnline> s_deferred_online;
static u32 s_postload_frames = 0;
static constexpr u32 POSTLOAD_SETTLE_FRAMES = 120;   // ~2 s past precache

static void drain_deferred_online()
{
    if (g_pGameLevel && Device.dwPrecacheFrame == 0) ++s_postload_frames;
    else                                             s_postload_frames = 0;

    if (s_deferred_online.empty() || s_postload_frames <= POSTLOAD_SETTLE_FRAMES) return;

    // The const accessor for the lookup (objects() is protected non-const); the
    // non-const simulator is only for add_online.
    const CALifeSimulator* ca = ai().get_alife();
    if (!ca) return;
    CALifeSimulator* alife = const_cast<CALifeSimulator*>(ca);

    // Spread a large join bulk over frames rather than dozens of CObjects at once.
    constexpr u32 ONLINE_PER_FRAME = 8;
    for (u32 done = 0; done < ONLINE_PER_FRAME && !s_deferred_online.empty(); ++done)
    {
        const DeferredOnline d = s_deferred_online.back();
        s_deferred_online.pop_back();

        CSE_ALifeDynamicObject* dyn =
            smart_cast<CSE_ALifeDynamicObject*>(ca->objects().object(d.id, true));
        if (!dyn || dyn->m_bOnline) continue;

        // The pin is declared one call before add_online, not at join: an entry
        // the session or the level outlives must leave nothing behind.
        if (d.fixed) note_spawn_fixed(d.id);
        alife->add_online(dyn, true);
        if (!d.fixed) xrr_queue_world_item_fixup(d.id, d.pos, d.angle);
    }
}

// ── The one spawn ───────────────────────────────────────────────────────────

// Every arm's spawn: adopt the host's id so the copy answers to the same number
// (0xFFFF from the probe = a fresh mint carrying NO identity — present and
// lootable, never nameable by the host again), bake the snapshot into the spawn
// packet, and keep the copy out of the peer's save, since a serialized
// host-authoritative copy resurrects as an untracked ghost. The bake maps the
// ammo fields by CLASS (ammo_count for a box, ammo_elapsed for a magazine);
// remaining_uses and the GL magazine have no CSE home, so they belong to the
// props step each arm owns.
static CSE_Abstract* spawn_copy(const XrrItemSnapshot& snap, const Fvector& pos,
                                u32 lvid, u16 gvid, u16 parent_id)
{
    CALifeSimulator* alife = const_cast<CALifeSimulator*>(ai().get_alife());
    if (!alife) return nullptr;

    const u16 adopt = xrr_adopt_host_id(snap.item_id, snap.section.c_str());
    CSE_Abstract* se = xrr_spawn_item_with_snapshot(alife, snap, pos, lvid, gvid,
                                                    parent_id, adopt);
    if (!se) return nullptr;

    if (CSE_ALifeObject* ao = smart_cast<CSE_ALifeObject*>(se))
        ao->m_flags.set(CSE_ALifeObject::flCanSave, FALSE);
    return se;
}

static u16 spawn_ground_copy(const XrrItemSnapshot& snap, const XrrItemPlacement& pl,
                             bool defer_online)
{
    CALifeSimulator* alife = const_cast<CALifeSimulator*>(ai().get_alife());
    if (!alife) return u16(-1);

    CSE_Abstract* se = spawn_copy(snap, pl.pos, pl.lvid, pl.gvid, u16(-1));
    if (!se) return u16(-1);

    // Orient the CSE before it goes online: net_Spawn does setXYZ(o_Angle), so
    // the object is BORN in the host's pose. A frame later loses the race.
    se->o_Angle = pl.angle;

    const u16 id = static_cast<u16>(se->ID);
    CSE_ALifeDynamicObject* dyn = smart_cast<CSE_ALifeDynamicObject*>(se);
    if (dyn && !dyn->m_bOnline)
    {
        if (defer_online)
            s_deferred_online.push_back({ id, pl.pos, pl.angle, pl.fixed });
        else
        {
            // Declared before add_online so the pin drain sees the entry on the
            // copy's first tick with a shell.
            if (pl.fixed) note_spawn_fixed(id);
            alife->add_online(dyn, true);
            if (!pl.fixed) xrr_queue_world_item_fixup(id, pl.pos, pl.angle);
        }
    }
    return id;
}

// ── The link arm ────────────────────────────────────────────────────────────
// Every outcome is counted, and the three Blocked flavours apart: a fact that
// reaches neither a link nor a spawn is where an identity-less duplicate comes
// from.
enum class LinkOutcome : u8
{
    NoEntity,   // nothing at that id — the caller spawns and identity adopts
    Linked,     // the copy took the fact, in place or re-parented by the verb
    Blocked,    // an entity exists at the id and cannot take it
};

static u32 s_link_calls     = 0;
static u32 s_link_no_entity = 0;
static u32 s_link_free      = 0;   // present + free-standing: the identity link
static u32 s_link_moved     = 0;   // present + parented: re-parented to the ground
static u32 s_link_mismatch  = 0;   // id collision
static u32 s_link_no_move   = 0;   // parented, and the join bulk has no verb
static u32 s_link_refused   = 0;   // the verb refused the re-parent
static u32 s_link_lines     = 0;

static void park_world_move(u16 id, const XrrItemPlacement& pl);

// `allow_verb` turns a PARENTED local copy from a refusal into a re-parent
// through the verb; the join bulk withholds it.
static LinkOutcome link_existing_copy(const XrrItemSnapshot& snap,
                                      const XrrItemPlacement& pl, bool allow_verb)
{
    const u16   id      = snap.item_id;
    const char* section = snap.section.c_str();

    ++s_link_calls;
    CSE_Abstract* existing = fact_entity(id);
    if (!existing) { ++s_link_no_entity; return LinkOutcome::NoEntity; }

    // Above the parent test on purpose: xrr_move_item takes no section, so
    // checking the wire section against the local entity is this caller's job.
    if (xr_strcmp(existing->s_name.c_str(), section) != 0)
    {
        ++s_link_mismatch;
        Msg("![xrRazom] WorldItem link: section mismatch id=%u local=%s wire=%s parent=%u",
            id, existing->s_name.c_str(), section, u32(existing->ID_Parent));
        return LinkOutcome::Blocked;
    }

    const bool parented = existing->ID_Parent != u16(-1);
    if (xrr_log_budget(s_link_lines, 30))
        Msg("[xrRazom][diag] worlditem-link: host=%u sec=%s parent=%u -> %s",
            id, section, u32(existing->ID_Parent),
            parented ? "PARENTED" : "free-standing (identity link)");

    if (parented && !allow_verb) { ++s_link_no_move; return LinkOutcome::Blocked; }

    // The host says this item is on the ground and we hold it parented: move the
    // one entity we own instead of minting a second one for its id. The verb goes
    // before the bake so a refusal leaves the copy untouched; a copy whose
    // CObject is still in the net queue is re-asked from the move queue, the way
    // a parented ITEM_MOVE is.
    XrrMoveResult r = XrrMoveResult::NoOp;
    if (parented)
    {
        r = xrr_move_item(id, 0xFFFFu, &pl.pos, pl.lvid, pl.gvid, /*host_stated=*/true);
        if (r != XrrMoveResult::Applied && r != XrrMoveResult::InFlight)
        {
            ++s_link_refused;   // the verb logged its own reason
            return LinkOutcome::Blocked;
        }
    }

    if (CSE_ALifeInventoryItem* inv = smart_cast<CSE_ALifeInventoryItem*>(existing))
        inv->m_fCondition = snap.condition;

    if (CSE_ALifeItemWeapon* wpn = smart_cast<CSE_ALifeItemWeapon*>(existing))
    {
        wpn->set_ammo_elapsed(snap.ammo_elapsed);
        wpn->ammo_type = snap.ammo_type;
        wpn->m_addon_flags.assign(snap.addon_state);
        wpn->m_cur_scope = snap.scope_index;
    }
    else if (CSE_ALifeItemAmmo* am = smart_cast<CSE_ALifeItemAmmo*>(existing))
        am->a_elapsed = snap.ammo_count;   // a box's stack size lives here

    // The client-only fields (remaining_uses, the live GL magazine, the client
    // upgrade install) are the caller's through xrr_defer_item_props: the CSE
    // cannot hold them and this copy may already be online.
    if (!parented)
    {
        ++s_link_free;
        apply_placement_to_copy(id, pl);
        return LinkOutcome::Linked;
    }

    if (r == XrrMoveResult::Applied) apply_placement_to_copy(id, pl);
    else                             park_world_move(id, pl);
    ++s_link_moved;
    return LinkOutcome::Linked;
}

u16 xrr_place_ground_item(const XrrItemSnapshot& snap, const XrrItemPlacement& pl,
                          bool join_bulk)
{
    const LinkOutcome out = link_existing_copy(snap, pl, /*allow_verb=*/!join_bulk);

    if (out == LinkOutcome::Blocked)
    {
        Msg("![xrRazom] WorldItem %s(%u): the local copy cannot take this fact — NOT spawning "
            "a second one (a fresh mint carries no identity)",
            snap.section.c_str(), snap.item_id);
        return u16(-1);
    }
    if (out == LinkOutcome::Linked) return snap.item_id;
    return spawn_ground_copy(snap, pl, /*defer_online=*/join_bulk);
}

void xrr_release_ground_item_copy(u16 local_id)
{
    const CALifeSimulator* alife = ai().get_alife();
    if (!alife) return;

    CSE_Abstract* se = alife->objects().object(local_id, true);
    if (!se) return;

    // Channel-ownership guard: `local_id` is a raw host id and may name an
    // unrelated local entity. Only a free-standing item-class SE goes
    // (explosives included — the auth reconcile releases through here).
    if (se->ID_Parent != u16(-1) || !smart_cast<CSE_ALifeItem*>(se))
    {
        Msg("![xrRazom] WorldItemRemove BLOCKED: local=%u sec=%s parent=%u — not a "
            "free-standing item", local_id, se->s_name.c_str(), se->ID_Parent);
        return;
    }

    // The host's phys-sync cleanup runs from its xrServer events and the peer
    // has no equivalent seam. Idempotent for items.
    if (XrrNetManager* mgr = XrrNetManager::get())
        mgr->phys_broadcast().on_object_destroyed(local_id);

    xrr_release_entity(local_id);
}

// ── Parented facts ──────────────────────────────────────────────────────────
// An avatar-inventory fact can outrun the mirror it targets by seconds, so one
// whose holder is not here yet is parked and re-asked each tick.
struct PendingParentedSpawn : XrrDeferred
{
    XrrItemSnapshot snap;
    u16             parent_wire;   // undecoded: the drain re-runs the sentinel decode
};
static xr_vector<PendingParentedSpawn> s_pending_parented;
static constexpr u32 PARENTED_WAIT_FRAMES = 3600;

// true = the fact is CONSUMED (it landed, or it was refused for a terminal
// reason); false = the holder is not ready here, park it and re-ask.
static bool spawn_item_into_parent(const XrrItemSnapshot& snap, u16 item_id, u16 parent_wire)
{
    if (!ai().get_alife()) return false;

    const FactHolder p = resolve_fact_holder(parent_wire);

    // An offline holder — a corpse the host loots outside this peer's bubble —
    // has no live object to spawn under, and parking the fact would leave that
    // holder empty here for good. Not the host actor: its mirror is never
    // offline, so a miss there really is "not ready yet".
    CSE_ALifeDynamicObject* offline =
        (!p.h.live && p.h.se && !p.h.se->m_bOnline && parent_wire != XRR_PARENT_HOST_ACTOR)
            ? p.h.se : nullptr;
    if (!p.ok() || (!p.h.live && !offline)) return false;

    if (CSE_Abstract* held = fact_entity(item_id))
    {
        if (xr_strcmp(held->s_name.c_str(), snap.section.c_str()) != 0)
        {
            // The host minted this id, so whatever sits at it here is nothing
            // the host knows. Our own inventory is the exception: an item we
            // carry is not destroyed over a bookkeeping gap, the fact is lost
            // instead. Anything else is a leftover or a local mint — released,
            // and the fact retried once it is gone.
            CObject* actor = Level().CurrentEntity();
            if (actor && held->ID_Parent == actor->ID())
            {
                Msg("![xrRazom] ItemSpawn(parent): id=%u wire=%s vs our own %s — id collision, "
                    "dropped", item_id, snap.section.c_str(), held->s_name.c_str());
                return true;
            }
            if (!xrr_release_in_flight(item_id))
            {
                Msg("![xrRazom] ItemSpawn(parent): id=%u wire=%s vs local %s — id collision, "
                    "releasing the local squatter", item_id, snap.section.c_str(), held->s_name.c_str());
                xrr_release_entity(item_id);
            }
            return false;
        }

        if (held->ID_Parent == p.id)
        {
            xrr_defer_item_props(item_id, snap);
            refresh_if_container(p.id);
            return true;
        }

        // Same entity, different holder: the fact is news about WHERE it sits,
        // so re-parent the copy through the verb rather than consume the fact as
        // a props refresh and leave it wherever it was.
        const u16 from = held->ID_Parent;
        const XrrMoveResult r = xrr_move_item(item_id, p.id, nullptr, u32(-1), u16(-1),
                                              /*host_stated=*/true);
        if (r == XrrMoveResult::InFlight) return false;   // the copy's spawn is still queued
        if (r == XrrMoveResult::Refused)
        {
            Msg("![xrRazom] ItemSpawn(parent): id=%u sec=%s -> %u refused by the verb — the "
                "local copy stays at parent %u", item_id, snap.section.c_str(), p.id, from);
            return true;
        }

        xrr_defer_item_props(item_id, snap);
        refresh_if_container(from);
        refresh_if_container(p.id);
        return true;
    }

    if (offline)
    {
        CSE_Abstract* se = spawn_copy(snap, offline->o_Position, offline->m_tNodeID,
                                      offline->m_tGraphID, p.id);
        if (!se)
        {
            Msg("![xrRazom] ItemSpawn(parent): OFFLINE holder %u spawn FAILED sec=%s",
                p.id, snap.section.c_str());
            return true;
        }
        // No xrr_defer_item_props: an offline child has no client object coming,
        // so the entry could only sit until its deadline. The blob has a CSE
        // home and goes straight on.
        snap.apply_se_data_to_cse(static_cast<u16>(se->ID));
        Msg("[xrRazom] ItemSpawn(parent): id=%u sec=%s -> OFFLINE holder %u (CSE apply)",
            item_id, snap.section.c_str(), p.id);
        return true;
    }

    CGameObject* pgo = p.h.live;
    CSE_Abstract* se = spawn_copy(snap, pgo->Position(),
                                  pgo->ai_location().level_vertex_id(),
                                  pgo->ai_location().game_vertex_id(), p.id);
    if (!se)
    {
        Msg("![xrRazom] ItemSpawn(parent): spawn FAILED sec=%s parent=%u",
            snap.section.c_str(), p.id);
        return true;
    }

    xrr_defer_item_props(static_cast<u16>(se->ID), snap, p.id);

    // The equip channel may be waiting on exactly this weapon: an avatar mirror
    // may not fall back to a minted stand-in, so re-run its arm now. Our own
    // actor has no mirror to arm.
    CObject* me = Level().CurrentEntity();
    if (p.h.cls == XrrHolderClass::Player && !(me && me->ID() == p.id))
        if (XrrNetManager* mgr = XrrNetManager::get())
            mgr->mirrors().rearm(p.id);

    refresh_if_container(p.id);
    return true;
}

// ── Moves ───────────────────────────────────────────────────────────────────
// The verb answered InFlight: the wire fields wait here and are re-asked each
// tick until the copy's CObject lands.
struct PendingMove : XrrDeferred
{
    u16              dest;   // 0xFFFF = the world; the host-actor sentinel is decoded at read time
    XrrItemPlacement pl;
};
static xr_vector<PendingMove> s_pending_moves;
static constexpr u32 MOVE_WAIT_FRAMES = 120;
static u32 s_move_defer_lines = 0;

// A newer fact about the id supersedes a parked one.
static void forget_parked_move(u16 id)
{
    for (auto it = s_pending_moves.begin(); it != s_pending_moves.end(); )
    {
        if (it->id == id) it = s_pending_moves.erase(it);
        else              ++it;
    }
}

static void park_world_move(u16 id, const XrrItemPlacement& pl)
{
    forget_parked_move(id);
    if (xrr_log_budget(s_move_defer_lines, 32))
        Msg("[xrRazom][possess] ItemMove %u -> world: in flight — deferred", id);
    s_pending_moves.push_back({ { id, Device.dwFrame, Device.dwFrame + MOVE_WAIT_FRAMES },
                                u16(-1), pl });
}

// The verb plus its post-actions, shared by the incoming fact and the in-flight
// retry. No raw `dest == ID_Parent` shortcut: DEST_SELF resolves inside the
// verb, which owns the no-op verdict.
static XrrMoveResult apply_item_move(const PendingMove& m)
{
    // Nothing at that id → nothing to move. Routine: the host also announces
    // moves of items this peer never held, which the owning channel's spawn covers.
    CSE_Abstract* cur = fact_entity(m.id);
    if (!cur) return XrrMoveResult::Refused;

    // The container the item is LEAVING: an open panel has to lose it now, not
    // on reopen.
    const u16  from     = cur->ID_Parent;
    const bool to_world = (m.dest == u16(-1));

    const XrrMoveResult res = to_world
        ? xrr_move_item(m.id, 0xFFFFu, &m.pl.pos, m.pl.lvid, m.pl.gvid, /*host_stated=*/true)
        : xrr_move_item(m.id, m.dest, nullptr, u32(-1), u16(-1), /*host_stated=*/true);

    if (res == XrrMoveResult::Refused)
    {
        // Nothing is released. The verb changed nothing and logged why; under
        // shared ids the host's next fact about this id lands on the copy we
        // keep, while a destroyed copy leaves it nothing to land on.
        Msg("![xrRazom] ItemMove %u -> %u: refused by the verb — local copy kept (parent %u)",
            m.id, m.dest, from);
        return res;
    }
    if (res == XrrMoveResult::InFlight) return res;

    if (res == XrrMoveResult::Applied) refresh_if_container(from);
    if (to_world)
    {
        // The verb places the item, the placement poses it — and the pose is
        // queued here alone, so one move means one fixup. A no-op carries it
        // too: the copy was already free-standing (a local eject beat the
        // fact) and sits wherever it fell, not where the host says.
        apply_placement_to_copy(m.id, m.pl);
        return res;
    }
    if (res != XrrMoveResult::Applied) return res;

    if (CSE_Abstract* moved = fact_entity(m.id))
        refresh_if_container(moved->ID_Parent);   // the LOCAL parent the verb resolved
    return res;
}

// ── ITEM_STATE ──────────────────────────────────────────────────────────────
// `refused` = an id that names nothing here, a non-item wearing it, or our own
// actor's copy.
static u32 s_state_applied = 0;
static u32 s_state_refused = 0;
static u32 s_state_parked  = 0;   // merged into a not-yet-materialised spawn
static u32 s_state_lines   = 0;

// Not here YET is not "not ours": while a parented ITEM_SPAWN waits for its
// holder, every state fact for it would refuse against an entity that does not
// exist. Merge into the parked fact so it materialises current.
static bool merge_into_parked(u16 item_id, u16 field_mask, const PeerInventoryItem& diff)
{
    for (auto& p : s_pending_parented)
    {
        if (p.id != item_id) continue;
        xrr_merge_inv_fields(field_mask, diff, p.snap);
        ++s_state_parked;
        return true;
    }
    return false;
}

// The host's pin, stated from the script freeze there — the spawn fact could not
// carry it, the freeze came after. The copy is posed exactly where the host's
// rests and pinned there, now if it has a shell, else from the queues at its
// first one. The spawn's anti-sink lift is dropped either way: it would float
// the pin. A release voids a pin still waiting.
static bool apply_item_pinned(u16 id, const PeerInventoryItem& diff)
{
    if (!smart_cast<CSE_ALifeItem*>(fact_entity(id))) return false;

    forget_fixup(id);
    CObject* o = Level().Objects.net_Find(id);
    CGameObject* go = o ? smart_cast<CGameObject*>(o) : nullptr;
    if (diff.fixed)
    {
        if (pose_shell(id, diff.fixed_pos, diff.fixed_angle))
            fix_shell(go);
        else
        {
            queue_exact_fixup(id, diff.fixed_pos, diff.fixed_angle);   // drained before the pin
            note_spawn_fixed(id);
        }
        return true;
    }
    forget_spawn_fixed(id);
    if (CPhysicsShell* sh = go ? xrr_item_shell(go) : nullptr)
        for (u16 i = 0; i < sh->get_ElementsNumber(); ++i)
            sh->get_ElementByStoreOrder(i)->ReleaseFixed();
    return true;
}

// ── Fact handlers ───────────────────────────────────────────────────────────

void xrr_handle_item_spawn(XrrReader& rd)
{
    const u16 item_id = rd.r_u16();
    XrrItemSnapshot snap;
    if (!snap.read(rd)) return;
    const u16 parent = rd.r_u16();
    XrrItemPlacement pl;
    pl.read(rd);
    if (!rd.good() || snap.section.empty()) return;

    if (parent == 0)
    {
        Msg("![xrRazom] ItemSpawn %s(%u): raw 0 parent on the wire — retired encoding, dropped",
            snap.section.c_str(), item_id);
        return;
    }

    if (parent != u16(-1))
    {
        // The sentinel rides in UNDECODED: resolve_fact_holder does the decode,
        // so a fact whose mirror the join bulk still owes this peer can be
        // parked and retried instead of dropped.
        if (!spawn_item_into_parent(snap, item_id, parent))
            s_pending_parented.push_back(
                { { item_id, Device.dwFrame, Device.dwFrame + PARENTED_WAIT_FRAMES },
                  std::move(snap), parent });
        return;
    }

    const u16 local_id = xrr_place_ground_item(snap, pl, /*join_bulk=*/false);
    if (local_id == u16(-1)) return;

    // Client-only snapshot fields (remaining_uses, the GL round) + the se_object
    // blob: no CSE representation, so the bake cannot carry them. Deferred
    // because the spawn arm's object is not online yet.
    xrr_defer_item_props(local_id, snap);
}

void xrr_handle_item_move(XrrReader& rd)
{
    const u16 item_id = rd.r_u16();
    u16       dest    = rd.r_u16();
    XrrItemPlacement pl;
    pl.read(rd);
    if (!rd.good() || !g_pGameLevel) return;

    // Any move fact about an id answers (or pre-empts) a pending intent on it.
    xrr_intent_clear_inflight(item_id);

    // The host actor arrives as the sentinel. With no retry queue here an
    // unresolvable avatar is a dropped fact — acceptable, since a move
    // presupposes a session past Phase A. XRR_ITEM_DEST_SELF and 0xFFFF pass
    // straight through to the verb, which classifies every other destination
    // itself: it needs InFlight, a verdict the holder table has no word for.
    if (dest == XRR_PARENT_HOST_ACTOR)
    {
        const FactHolder h = resolve_fact_holder(dest);
        if (!h.ok())
        {
            Msg("![xrRazom] ItemMove %u: the host actor's avatar mirror is not registered "
                "— fact dropped", item_id);
            return;
        }
        dest = h.id;
    }
    else if (dest == 0)
    {
        Msg("![xrRazom] ItemMove %u: raw 0 dest on the wire — retired encoding, dropped",
            item_id);
        return;
    }

    forget_parked_move(item_id);

    const PendingMove mv{ { item_id, Device.dwFrame, Device.dwFrame + MOVE_WAIT_FRAMES },
                          dest, pl };
    if (apply_item_move(mv) != XrrMoveResult::InFlight) return;

    if (xrr_log_budget(s_move_defer_lines, 32))
        Msg("[xrRazom][possess] ItemMove %u -> %u: in flight — deferred", item_id, dest);
    s_pending_moves.push_back(mv);
}

void xrr_handle_item_remove(XrrReader& rd)
{
    const u16 item_id = rd.r_u16();
    const u8  reason  = rd.r_u8();
    if (!rd.good() || !g_pGameLevel) return;

    xrr_intent_clear_inflight(item_id);   // see xrr_handle_item_move

    if (reason == XRR_ITEM_REMOVE_OFFLINE)
    {
        // Offline is not destruction: the entity AND its id stay, so a later
        // re-online arrives as ITEM_SPAWN and identity-links back onto this copy.
        Msg("[xrRazom] ItemRemove: id=%u went offline on the host — kept (id not freed)",
            item_id);
        return;
    }

    CSE_Abstract* se = fact_entity(item_id);
    if (!se) return;

    if (se->ID_Parent == u16(-1))
    {
        xrr_release_ground_item_copy(item_id);
        return;
    }

    // Release wherever the copy sits: the holder is deliberately not classified
    // here. Emission is where a removal is decided against, and it decides from
    // the authoritative view — a second opinion from this side's laggier one can
    // only drop a true fact. Our own inventory is no exception; the peer's
    // authority over it is over intent, never existence.
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr) return;

    const u16 holder = se->ID_Parent;
    if (!smart_cast<CSE_ALifeItem*>(se))
    {
        // A removal can only name an item on the host, so an id naming something
        // else here is a live divergence, not a routine refusal.
        Msg("![xrRazom] ItemRemove: id=%u names %s (parent %u) here, not an item — kept",
            item_id, se->s_name.c_str(), holder);
        return;
    }

    CObject* me = Level().CurrentEntity();
    // Before the release: the binding is id-keyed, so a recycled id would bind
    // whatever the mirror's teardown then releases.
    const u16 forgot = mgr->mirrors().forget_weapon_item(item_id);
    Msg("[xrRazom] ItemRemove: id=%u sec=%s destroyed inside %u reason=%u%s — releasing "
        "the local copy%s", item_id, se->s_name.c_str(), holder, reason,
        (me && holder == me->ID()) ? " (OUR OWN inventory — host-stated)" : "",
        forgot != u16(-1) ? " [dropped tracked-weapon binding]" : "");
    mgr->phys_broadcast().on_object_destroyed(item_id);
    xrr_release_entity(item_id);
    refresh_if_container(holder);   // an open panel must lose it now
}

void xrr_handle_item_state(XrrReader& rd)
{
    const u16 item_id    = rd.r_u16();
    const u16 field_mask = rd.r_u16();
    if (!rd.good()) return;

    PeerInventoryItem diff{};
    if (!xrr_read_inv_fields(rd, field_mask, diff)) return;

    // The pin is not an inventory field and rides alone: it lands on the shell.
    if (field_mask == INV_F_FIXED)
    {
        const bool pinned = apply_item_pinned(item_id, diff);
        if (pinned) ++s_state_applied; else ++s_state_refused;
        if (!pinned || xrr_log_budget(s_state_lines, 40))
            Msg("[xrRazom][diag] ItemState id=%u pin=%d -> %s", item_id, diff.fixed ? 1 : 0,
                pinned ? "applied" : "refused");
        return;
    }

    // Never re-parents — parentage is the verb's alone. The apply owns its own
    // class guard and its refusal of our own actor's items.
    bool applied = xrr_apply_item_state(item_id, field_mask, diff);
    const bool parked = !applied && merge_into_parked(item_id, field_mask, diff);
    if (parked) applied = true;

    if (applied) ++s_state_applied; else ++s_state_refused;

    // An ammo count or an addon bitfield that changed inside an OPEN box/corpse
    // is only visible once the panel re-reads it.
    CSE_Abstract* se = fact_entity(item_id);
    refresh_if_container(se ? se->ID_Parent : u16(-1));

    // A refusal is always named and never spends the applied stream's budget.
    if (!applied || xrr_log_budget(s_state_lines, 40))
        Msg("[xrRazom][diag] ItemState id=%u mask=0x%03X sec=%s parent=%u -> %s",
            item_id, field_mask,
            se ? se->s_name.c_str() : "<none>",
            se ? se->ID_Parent : u16(-1),
            parked ? "merged into a parked spawn" : applied ? "applied" : "refused");
}

// ── Lifecycle ───────────────────────────────────────────────────────────────

static void print_link_census(const char* reason)
{
    if (s_link_calls)
        Msg("[xrRazom][diag] worlditem-link census (%s): calls=%u no_entity=%u linked=%u "
            "(free=%u verb_moved=%u) blocked=%u (mismatch=%u no_verb=%u verb_refused=%u)",
            reason, s_link_calls, s_link_no_entity, s_link_free + s_link_moved,
            s_link_free, s_link_moved,
            s_link_mismatch + s_link_no_move + s_link_refused,
            s_link_mismatch, s_link_no_move, s_link_refused);

    s_link_calls = s_link_no_entity = s_link_free = s_link_moved = 0;
    s_link_mismatch = s_link_no_move = s_link_refused = s_link_lines = 0;
}

static void print_state_census(const char* reason)
{
    if (s_state_applied || s_state_refused)
        Msg("[xrRazom][diag] item-state census (%s): applied=%u (parked=%u) refused=%u",
            reason, s_state_applied, s_state_parked, s_state_refused);

    s_state_applied = s_state_refused = s_state_parked = s_state_lines = 0;
}

void xrr_item_facts_peer_tick()
{
    drain_deferred_online();

    xrr_drain_deferred(s_pending_fixups, "item-fixup", [](PendingFixup& f, bool)
    {
        return pose_shell(f.id, f.pos, f.angle);
    });

    xrr_drain_deferred(s_pending_parented, "item-spawn(parent)",
                       [](PendingParentedSpawn& p, bool last)
    {
        if (spawn_item_into_parent(p.snap, p.id, p.parent_wire)) return true;
        if (!last) return false;
        // Which holder it waited on is the whole diagnostic, so this expiry is
        // named rather than left to the drain's generic line.
        Msg("![xrRazom] ItemSpawn(parent): id=%u sec=%s parent=%u never landed — fact "
            "dropped (holder never resolved, or the copy never came online)",
            p.id, p.snap.section.c_str(), p.parent_wire);
        return true;
    });

    xrr_drain_deferred(s_pending_moves, "item-move", [](PendingMove& m, bool last)
    {
        if (apply_item_move(m) != XrrMoveResult::InFlight) return true;
        if (!last) return false;
        CSE_Abstract* se = xrr_server_entity(m.id);
        Msg("![xrRazom][possess] ItemMove %u -> %u: online with no client object after %u "
            "frames (CSE parent %u) — fact dropped, this is a divergence",
            m.id, m.dest, m.deadline - m.queued, se ? se->ID_Parent : u16(-1));
        return true;
    });

    // Pinned at the first tick the copy has a shell. CPhysicItem::net_Spawn
    // builds it after the net_Spawn seam has fired, so nothing earlier can act;
    // one frame of gravity on a body at rest is a millimetre.
    xrr_drain_deferred(s_spawn_fixed, "item-pin", [](XrrDeferred& d, bool)
    {
        // Item-class only: the number can be re-minted inside the window.
        if (!smart_cast<CSE_ALifeItem*>(fact_entity(d.id))) return false;
        CObject* obj = g_pGameLevel ? Level().Objects.net_Find(d.id) : nullptr;
        CGameObject* go = obj ? smart_cast<CGameObject*>(obj) : nullptr;
        if (!go || !xrr_item_shell(go)) return false;
        fix_shell(go);
        return true;
    });
}

void xrr_item_facts_peer_clear(const char* reason)
{
    s_pending_fixups.clear();
    s_pending_parented.clear();
    s_pending_moves.clear();
    s_move_defer_lines = 0;
    s_spawn_fixed.clear();
    s_deferred_online.clear();
    s_postload_frames = 0;
    print_link_census(reason);
    print_state_census(reason);
}
