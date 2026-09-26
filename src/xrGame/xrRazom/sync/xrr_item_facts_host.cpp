#include "stdafx.h"
#include "pch_script.h"
#include "xrr_item_facts_host.h"
#include "xrr_entity_release.h"   // xrr_server_entity, xrr_release_in_flight
#include "xrr_possession.h"       // anim-prop test, PeerDb forget, InvFieldMask writer
#include "xrr_trade_sync.h"       // xrr_host_restock_pending
#include "../core/xrr_engine_bridge.h"  // xrr_is_player_dummy
#include "../core/xrr_buf.h"
#include "../core/xrr_lua_call.h"   // xrr_lua_call_bool (eager box loot)
#include "../net/xrr_net_manager.h"
#include "../net/xrr_net_rpc.h"     // XRR_CONT_NONE, INV_F_*
#include "Level.h"
#include "GameObject.h"
#include "Missile.h"              // the non-alife fake missile a thrown bolt flies as
#include "Explosive.h"
#include "../../xrphysics/PhysicsShell.h"   // item_is_fixed: per-element isFixed()
#include "../../xrphysics/IPhysicsShellHolder.h"   // the frozen shell's owner
#include "ai_space.h"
#include "script_engine.h"
#include "alife_simulator.h"
#include "alife_object_registry.h"
#include "xrServer_Objects_ALife_Items.h"

// Every seam and writer in this file starts here: the manager only while a
// session is live, we are the host, and a world exists. The last is the
// level-unload guard — a volley of facts for the departing level's ids would
// land on peers after their new-level spawn.
static XrrNetManager* host_session()
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_session_active() || !mgr->is_host() || !g_pGameLevel)
        return nullptr;
    return mgr;
}

// ── Suppression ledger ──────────────────────────────────────────────────────
// See the header: a sender-scoped entry is the recipient the next emitter
// excludes; a spawn-only entry is an item another channel already announced.

struct WorldItemSuppress
{
    u16  item_id;
    u32  sender_conn;   // 0 only with spawn_only
    u32  expire_tick;
    bool spawn_only;
};

static xr_vector<WorldItemSuppress> s_suppress;
static constexpr u32 SUPPRESS_TTL_MS = 2000;

void xrr_suppress_world_item(u16 item_id, u32 sender_conn_or_zero, bool spawn_only)
{
    s_suppress.push_back({ item_id, sender_conn_or_zero,
                           Device.dwTimeGlobal + SUPPRESS_TTL_MS, spawn_only });
}

// The first live entry for `item_id` that `pred` accepts; expired entries are
// dropped on the way.
template <class Pred>
static xr_vector<WorldItemSuppress>::iterator find_suppress(u16 item_id, Pred pred)
{
    const u32 now = Device.dwTimeGlobal;
    for (auto it = s_suppress.begin(); it != s_suppress.end(); )
    {
        if (now > it->expire_tick) { it = s_suppress.erase(it); continue; }
        if (it->item_id == item_id && pred(*it)) return it;
        ++it;
    }
    return s_suppress.end();
}

static bool spawn_announced_elsewhere(u16 item_id)
{
    // Sequenced: find_suppress erases expired entries, which moves end().
    const auto it = find_suppress(item_id, [](const WorldItemSuppress& s) { return s.spawn_only; });
    return it != s_suppress.end();
}

// The sender to exclude from the fact about to go out, consumed as it is read.
static u32 pop_world_item_exclude(u16 item_id)
{
    auto it = find_suppress(item_id, [](const WorldItemSuppress& s) { return s.sender_conn != 0; });
    if (it == s_suppress.end()) return 0;
    const u32 result = it->sender_conn;
    s_suppress.erase(it);
    return result;
}

// ── Authoritative-consume arm ───────────────────────────────────────────────
// Marks one removal XRR_ITEM_REMOVE_CONSUME, the only cause that also drops the
// item from the avatar's recorded gear — the record a peer cannot correct for an
// item it never chose to give up. A WINDOW, not a per-id mark: quest families
// remove by id from vanilla Lua, so only WHEN is known. Host-only,
// avatar-parented only, self-closing; re-arming inside it only pushes the close
// out (xrr_consume_party_section re-arms per candidate).
static u32 s_consume_window_until = 0;
static constexpr u32 CONSUME_WINDOW_MS = 2000;

void xrr_arm_quest_consume_window()
{
    if (!host_session()) return;
    s_consume_window_until = Device.dwTimeGlobal + CONSUME_WINDOW_MS;
}

// The cause an avatar-held item's removal should carry. Only hooks that still
// know the parent may call it: by broadcast time the engine has already rejected
// the item from its holder, so the SE reads free-standing.
static u8 removal_cause_for(u16 parent_id)
{
    return (Device.dwTimeGlobal <= s_consume_window_until && xrr_is_player_dummy(parent_id))
         ? XRR_ITEM_REMOVE_CONSUME
         : XRR_ITEM_REMOVE_DESTROY;
}

// ── Channel membership ──────────────────────────────────────────────────────

// Runtime-planted explosives: alife_create'd and absent from all.spawn, so the
// exclusion below must not swallow them.
static xr_set<u16> s_planted_explosives;

void xrr_mark_planted_explosive(u16 id) { s_planted_explosives.insert(id); }

// A free-standing item entity is this channel's member. The exclusion is as
// narrow as the hazard: announcing an item the peer also loaded from all.spawn
// mints a same-id duplicate there, and CSE_ALifeItemExplosive is the only
// CSE_ALifeItem vanilla places loose in all.spawn — hence the only class that
// needs the destructive JOIN_EXPLOSIVES_AUTH reconcile instead. A planted mine
// is marked back in: otherwise the peer holds no _blow at the host's id and
// EXPLOSIVE_EXPLODE cannot resolve the blast.
bool xrr_item_rides_world_channel(CSE_Abstract* se)
{
    if (!se || se->ID_Parent != u16(-1)) return false;
    if (!smart_cast<CSE_ALifeItem*>(se)) return false;
    if (smart_cast<CSE_ALifeItemExplosive*>(se))
        return s_planted_explosives.count(se->ID) != 0;
    return true;
}

// The one non-alife destroy this channel has to voice: a host-thrown bolt
// expiring on its destroy_time. It flies as the fake missile (no registry
// record) while peers hold a real adopted copy nothing else would ever remove.
static bool is_thrown_bolt_expiring(u16 item_id)
{
    CObject* obj = Level().Objects.net_Find(item_id);
    if (!smart_cast<CMissile*>(obj) || smart_cast<CExplosive*>(obj)) return false;
    CSE_Abstract* se = xrr_server_entity(item_id);
    return se && smart_cast<CSE_ALifeItem*>(se) != nullptr;
}

// The same rule on the ALIFE arm. Every machine runs the thrown grenade's own
// fuse, so stating the host's detonation would land in the RTT gap and release
// the peer's copy early. flCanSave is the engine's thrown-vs-lootable test.
static bool is_thrown_grenade_detonating(CSE_Abstract* se)
{
    CSE_ALifeObject* ao = se ? smart_cast<CSE_ALifeObject*>(se) : nullptr;
    if (!ao || ao->m_flags.test(CSE_ALifeObject::flCanSave)) return false;
    CObject* obj = Level().Objects.net_Find(se->ID);
    return smart_cast<CMissile*>(obj) && smart_cast<CExplosive*>(obj);
}

// ── Holder classification ───────────────────────────────────────────────────

// The parents whose held-item facts ride this channel. A live NPC is excluded —
// the snapshot channel owns its inventory.
static bool holder_takes_item_facts(const XrrHolder& h)
{
    return h.cls == XrrHolderClass::Player || h.is_container();
}

// Removals reach one more holder: a live NPC's creations stay the snapshot's
// (churn), but a freed id is a number the host mints again, so the copy a
// peer's mirror still holds must go. A restock is wholesale; its snapshot
// replaces everything.
static bool holder_takes_removals(const XrrHolder& h, u16 holder_id)
{
    if (holder_takes_item_facts(h)) return true;
    return h.cls == XrrHolderClass::LiveNpc && !xrr_host_restock_pending(holder_id);
}

// A holder being torn down takes its children with it on every machine, so
// per-child REMOVEs race the cascade ENTITY_RELEASED already mirrors.
static bool parent_dying(u16 parent_id)
{
    CObject* pobj = Level().Objects.net_Find(parent_id);
    return xrr_release_in_flight(parent_id) || (pobj && pobj->getDestroy());
}

// The owner of an avatar parent, as a connection; 0 when the parent is not an
// avatar. Its own avatar's id names nothing on its machine, so a fact for it
// is addressed to its actor instead (send_item_spawn_to_owner).
static u32 avatar_owner_conn(u16 parent_id)
{
    XrrNetManager* mgr = host_session();
    if (!mgr || !xrr_is_player_dummy(parent_id)) return 0;

    const u64 netid = mgr->dummies().peer_netid(parent_id);
    if (!netid) return 0;
    const HSteamNetConnection conn = mgr->get_player_manager()->conn_by_netid(netid);
    return conn == k_HSteamNetConnection_Invalid ? 0 : static_cast<u32>(conn);
}

// Is this item pinned on THIS machine? The mod-facing freeze
// (cphysics_shell_scripted::freeze) is Fix() on every element, so isFixed() is
// that exact state — CPHObject::Freeze / isEnabled answer a different question.
bool xrr_item_is_fixed(u16 id)
{
    if (!g_pGameLevel) return false;
    CObject* obj = Level().Objects.net_Find(id);
    CPhysicsShell* sh = xrr_item_shell(obj ? smart_cast<CGameObject*>(obj) : nullptr);
    if (!sh || !sh->get_ElementsNumber()) return false;
    for (u16 i = 0; i < sh->get_ElementsNumber(); ++i)
        if (!sh->get_ElementByStoreOrder(i)->isFixed()) return false;
    return true;
}

// ── Deferred-fact queues ────────────────────────────────────────────────────

// One frame of slack between "the entity exists" and "the fact goes out": both
// creation seams bake the entity's fields only after alife->spawn_item returns,
// so a fact built inside the seam would ship the right id with section-default
// condition and ammo.
struct PendingCreation : XrrDeferred { u16 parent_id; };
static xr_vector<PendingCreation> s_pending_creations;
// How long a queued fact waits for its parent's CObject before the parent counts
// as genuinely offline — the holder-spawns-its-own-gear ordering.
static constexpr u32 XRR_CREATION_PARENT_WAIT_FRAMES = 120;

// NPC death ejects EVERY item (ID_Parent = 0xffff) and re-parents the non-weapon
// ones back onto the corpse within the frame, so the spawn goes out a frame
// later and only while the item still reads free-standing. That re-test is also
// what keeps a reject and the item's own net_Spawn from both announcing it.
struct PendingReject : XrrDeferred {};
static xr_vector<PendingReject> s_pending_rejects;

// ── Wire writers ────────────────────────────────────────────────────────────

void xrr_write_item_spawn(XrrWriter& w, CSE_Abstract* se, u16 parent_wire)
{
    CSE_ALifeDynamicObject* dyn = smart_cast<CSE_ALifeDynamicObject*>(se);

    w.w_u16(static_cast<u16>(se->ID));
    xrr_item_snapshot_of_se(se).write(w);
    w.w_u16(parent_wire);

    XrrItemPlacement pl;
    if (dyn)
    {
        pl.pos  = dyn->o_Position;
        pl.lvid = dyn->m_tNodeID;
        pl.gvid = dyn->m_tGraphID;
    }
    // o_Angle, not the shell's quaternion: net_Spawn orients from this field.
    pl.angle = se->o_Angle;
    // Only the free-standing arm reads the tail, so the per-element shell walk is
    // worth running only there.
    pl.fixed = parent_wire == u16(-1) && xrr_item_is_fixed(static_cast<u16>(se->ID));
    pl.write(w);
}

// parent 0xFFFF = free-standing in the world. `exclude_conn` skips one peer: a
// popped suppression sender, or an avatar's own gear kept from its owner.
static void broadcast_item_spawn_to(CSE_Abstract* se, u16 parent, u32 exclude_conn)
{
    XrrNetManager* mgr = host_session();
    if (!mgr) return;

    // A use-animation prop is born into the actor and gone within the second, so
    // announcing one is pure mirror churn. The REMOVE arm stays un-guarded on
    // purpose: a peer already carrying one must still be told to drop it.
    if (xrr_section_is_anim_prop(se->s_name.c_str())) return;

    XrrWriter w;
    // 0 is a RELATIVE id ("this machine's actor") and never goes on the wire —
    // the host actor travels as the sentinel, and readers reject a raw 0.
    xrr_write_item_spawn(w, se, parent == 0 ? XRR_PARENT_HOST_ACTOR : parent);

    if (exclude_conn)
        mgr->send_rpc_all_except(static_cast<HSteamNetConnection>(exclude_conn),
                                 XrrMsgType::ITEM_SPAWN, w.buf);
    else
        mgr->send_rpc_all(XrrMsgType::ITEM_SPAWN, w.buf);
}

static void broadcast_item_spawn(CSE_Abstract* se)
{
    broadcast_item_spawn_to(se, u16(-1), pop_world_item_exclude(static_cast<u16>(se->ID)));
}

// The owner's copy of a creation inside its avatar, addressed to its actor.
static void send_item_spawn_to_owner(CSE_Abstract* se, u16 avatar_id)
{
    XrrNetManager* mgr = host_session();
    if (!mgr) return;
    if (xrr_section_is_anim_prop(se->s_name.c_str())) return;
    const u64 netid = mgr->dummies().peer_netid(avatar_id);
    if (!netid) return;

    XrrWriter w;
    xrr_write_item_spawn(w, se, XRR_PARENT_OWN_ACTOR);
    mgr->send_rpc_to(netid, XrrMsgType::ITEM_SPAWN, w.buf);
}

static void broadcast_item_move(u16 item_id, u16 new_parent)
{
    XrrNetManager* mgr = host_session();
    if (!mgr) return;

    const u32 exclude = pop_world_item_exclude(item_id);

    // Placement tail: the spot the item is leaving. Consumed only by the world
    // arm (new_parent == 0xFFFF); informational otherwise.
    XrrItemPlacement pl;
    if (const CALifeSimulator* alife = ai().get_alife())
        if (CSE_Abstract* se = alife->objects().object(item_id, true))
        {
            pl.angle = se->o_Angle;
            if (CSE_ALifeDynamicObject* dyn = smart_cast<CSE_ALifeDynamicObject*>(se))
            {
                pl.pos  = dyn->o_Position;
                pl.lvid = dyn->m_tNodeID;
                pl.gvid = dyn->m_tGraphID;
            }
        }
    pl.fixed = xrr_item_is_fixed(item_id);

    auto build = [&](u16 dest)
    {
        XrrWriter w;
        w.w_u16(item_id);
        w.w_u16(dest);
        pl.write(w);
        return w.buf;
    };

    // A move into a peer avatar is per-recipient: with no self-mirror the
    // destination peer cannot resolve its OWN avatar's host id, so it gets
    // XRR_ITEM_DEST_SELF while everyone else gets the real id.
    const u32 owner_conn = avatar_owner_conn(new_parent);
    if (owner_conn)
    {
        const xr_vector<u8> self_buf  = build(XRR_ITEM_DEST_SELF);
        const xr_vector<u8> other_buf = build(new_parent);
        const HSteamNetConnection skip = exclude ? static_cast<HSteamNetConnection>(exclude)
                                                 : k_HSteamNetConnection_Invalid;
        // A copy: ready_conns hands out a scratch buffer no send may outlive.
        const xr_vector<HSteamNetConnection> conns = mgr->ready_conns(skip);
        for (HSteamNetConnection c : conns)
            XrrRpcDispatcher::send_reliable(c, XrrMsgType::ITEM_MOVE,
                static_cast<u32>(c) == owner_conn ? self_buf : other_buf);
        return;
    }

    const xr_vector<u8> buf = build(new_parent == 0 ? XRR_PARENT_HOST_ACTOR : new_parent);
    if (exclude)
        mgr->send_rpc_all_except(static_cast<HSteamNetConnection>(exclude),
                                 XrrMsgType::ITEM_MOVE, buf);
    else
        mgr->send_rpc_all(XrrMsgType::ITEM_MOVE, buf);
}

static void broadcast_item_remove(u16 item_id, u8 reason)
{
    XrrNetManager* mgr = host_session();
    if (!mgr) return;

    const u32 exclude = pop_world_item_exclude(item_id);

    XrrWriter w;
    w.w_u16(item_id);
    w.w_u8(reason);

    if (exclude)
        mgr->send_rpc_all_except(static_cast<HSteamNetConnection>(exclude),
                                 XrrMsgType::ITEM_REMOVE, w.buf);
    else
        mgr->send_rpc_all(XrrMsgType::ITEM_REMOVE, w.buf);
}

// ── ITEM_STATE ──────────────────────────────────────────────────────────────
// The host→all half of the InvFieldMask pair. An emit site names only the fields
// it touched; the values come from the entity — or, for a forwarded peer MUTATE,
// from the diff as received — never transcribed by the caller.

// The guards both writers share. Returns the entity, or nullptr for nothing to
// send. Strips SLOT / PLACE from the mask in place.
static CSE_Abstract* item_state_target(u16 item_id, u16& field_mask)
{
    if (!host_session()) return nullptr;

    // SLOT / PLACE belong to the equip channel — stripped here so no emit site
    // has to remember (the reader strips them too).
    field_mask &= ~u16(INV_F_SLOT | INV_F_PLACE);
    if (!field_mask) return nullptr;

    // A state fact whose CREATION fact is still queued would reach a peer that
    // has no such entity and be refused. The spawn carries these fields anyway.
    for (const auto& c : s_pending_creations)
        if (c.id == item_id) return nullptr;

    CSE_Abstract* se = xrr_server_entity(item_id);
    if (!se || !smart_cast<CSE_ALifeItem*>(se)) return nullptr;

    // No peer was told this prop exists (broadcast_item_spawn_to refuses it), so
    // a state fact about it names an entity nobody has.
    if (xrr_section_is_anim_prop(se->s_name.c_str())) return nullptr;
    return se;
}

static void send_item_state(u16 item_id, u16 field_mask, const XrrItemSnapshot& src,
                            u32 exclude_conn)
{
    XrrWriter w;
    w.w_u16(item_id);
    w.w_u16(field_mask);
    xrr_write_inv_fields(w, field_mask, src);

    XrrNetManager* mgr = XrrNetManager::get();   // non-null: item_state_target checked
    if (exclude_conn)
        mgr->send_rpc_all_except(static_cast<HSteamNetConnection>(exclude_conn),
                                 XrrMsgType::ITEM_STATE, w.buf);
    else
        mgr->send_rpc_all(XrrMsgType::ITEM_STATE, w.buf);
}

void xrr_broadcast_item_state(u16 item_id, u16 field_mask, u32 exclude_conn)
{
    CSE_Abstract* se = item_state_target(item_id, field_mask);
    if (!se) return;
    send_item_state(item_id, field_mask,
                    xrr_item_snapshot_of_se(se, (field_mask & INV_F_SE_DATA) != 0),
                    exclude_conn);
}

void xrr_forward_item_state(u16 item_id, u16 field_mask, const XrrItemSnapshot& src,
                            u32 exclude_conn)
{
    if (!item_state_target(item_id, field_mask)) return;
    send_item_state(item_id, field_mask, src, exclude_conn);
}

void xrr_on_item_shell_frozen(CPhysicsShell* shell, bool /*frozen*/)
{
    if (!host_session() || !shell || !shell->get_ElementsNumber()) return;

    IPhysicsShellHolder* holder = shell->get_ElementByStoreOrder(0)->PhysicsRefObject();
    if (!holder) return;
    const u16 id = holder->ObjectID();

    // A held item has no shell to freeze and a parented one is its holder
    // channel's; the value itself is read off the shell by the writer.
    CSE_Abstract* se = xrr_server_entity(id);
    if (!se || se->ID_Parent != u16(-1) || !xrr_item_rides_world_channel(se)) return;
    xrr_broadcast_item_state(id, INV_F_FIXED);
}

// ── Held-item removal ───────────────────────────────────────────────────────

// The removal of an item leaving a player's or a box's hands, stated while the
// parent is still known. Callers have already classified the parent.
static void state_held_item_removal(u16 item_id, u16 parent_id)
{
    if (parent_dying(parent_id)) return;

    // A queued creation fact for this id would announce an entity that is about
    // to stop existing — drop both rather than emit a spawn/remove pair.
    for (auto it = s_pending_creations.begin(); it != s_pending_creations.end(); ++it)
        if (it->id == item_id) { s_pending_creations.erase(it); return; }

    const u8 cause = removal_cause_for(parent_id);
    // Stating CONSUME means "gone everywhere", so the host's own record of the
    // item must go with it. The peer cannot report this one back to us.
    if (cause == XRR_ITEM_REMOVE_CONSUME)
        xrr_forget_avatar_item_by_avatar(parent_id, item_id);
    broadcast_item_remove(item_id, cause);
}

// ── Host-side seams ─────────────────────────────────────────────────────────

void xrr_on_world_item_reject(u16 item_id, u16 parent_id)
{
    if (!host_session()) return;

    const CALifeSimulator* alife = ai().get_alife();
    if (!alife) return;

    CSE_Abstract* se = alife->objects().object(item_id, true);
    if (!xrr_item_rides_world_channel(se)) return;

    // Offline limbo on its way to release, already stated as a removal by
    // xrr_on_world_item_offline — an offline entity is on nobody's ground.
    const CSE_ALifeObject* ao = smart_cast<CSE_ALifeObject*>(se);
    if (ao && !ao->m_bOnline
        && xrr_classify_holder(parent_id).cls == XrrHolderClass::Player)
        return;

    s_pending_rejects.push_back({ { item_id, Device.dwFrame, Device.dwFrame + 1 } });
}

void xrr_on_world_item_online(u16 item_id)
{
    if (!host_session()) return;

    if (spawn_announced_elsewhere(item_id)) return;

    const CALifeSimulator* alife = ai().get_alife();
    if (!alife) return;

    CSE_Abstract* se = alife->objects().object(item_id, true);
    if (!xrr_item_rides_world_channel(se)) return;

    broadcast_item_spawn(se);
}

// A take that still reads parented here is a divergence, not routine: the engine
// rejects an item from its holder before handing it over.
static u32 s_taken_parented_lines = 0;

void xrr_on_world_item_taken(u16 item_id, u16 new_parent)
{
    XrrNetManager* mgr = host_session();
    if (!mgr) return;

    // Whoever holds it now, it is no longer planted in the world; a stale mark
    // would follow the id into whatever the engine mints there next.
    s_planted_explosives.erase(item_id);

    // Purge phys-sync state unconditionally: a pickup doesn't destroy the object,
    // so a surviving m_settled entry would stop a re-drop near the old resting
    // spot (within SETTLED_DISPLACED) from ever being re-tracked.
    mgr->phys_broadcast().on_object_destroyed(item_id);

    // xrr_server_entity, not the registry: the non-alife NPC bolt is a real,
    // lootable corpse item with a server entity but no registry row.
    CSE_Abstract* se = xrr_server_entity(item_id);
    if (!se || !smart_cast<CSE_ALifeItem*>(se)) return;

    if (se->ID_Parent != u16(-1))
    {
        if (xrr_log_budget(s_taken_parented_lines))
            Msg("![xrRazom] ItemTaken %u -> %u: reads parented to %u here, no reject ran "
                "first — fact dropped, this is a divergence",
                item_id, new_parent, u32(se->ID_Parent));
        return;
    }

    broadcast_item_move(item_id, new_parent);
}

void xrr_on_world_item_offline(u16 item_id)
{
    XrrNetManager* mgr = host_session();
    if (!mgr) return;

    mgr->phys_broadcast().on_object_destroyed(item_id);

    const CALifeSimulator* alife = ai().get_alife();
    if (!alife) return;

    CSE_Abstract* se = alife->objects().object(item_id, true);

    // A script switching a held item offline (vanilla safe_release_manager)
    // rejects it into offline limbo and releases it a frame later, and both of
    // those see a free-standing entity — this is the last hook that sees it held.
    if (se && se->ID_Parent != u16(-1) && smart_cast<CSE_ALifeItem*>(se)
        && xrr_classify_holder(se->ID_Parent).cls == XrrHolderClass::Player)
    {
        state_held_item_removal(item_id, se->ID_Parent);
        return;
    }

    if (xrr_item_rides_world_channel(se))
        broadcast_item_remove(item_id, XRR_ITEM_REMOVE_OFFLINE);
}

void xrr_on_world_item_destroy(u16 item_id, u16 parent_at_destroy)
{
    XrrNetManager* mgr = host_session();
    if (!mgr) return;

    mgr->phys_broadcast().on_object_destroyed(item_id);

    const CALifeSimulator* alife = ai().get_alife();
    if (!alife) return;

    // Every arm keys on parent_at_destroy, NOT the entity's ID_Parent: the engine
    // rejected the item from its holder just before this hook, so the SE always
    // reads free-standing and ID_Parent would misroute every held-item destroy.
    CSE_Abstract* se = alife->objects().object(item_id, true);

    // Membership first, then drop the mark: the mark is what makes a planted mine
    // a member, and this destroy is the only fact that ends the peers' copy.
    const bool rides = xrr_item_rides_world_channel(se);
    s_planted_explosives.erase(item_id);

    if (parent_at_destroy == u16(-1))
    {
        if (rides)
        {
            if (!is_thrown_grenade_detonating(se))       // it goes off on its own everywhere
                broadcast_item_remove(item_id, XRR_ITEM_REMOVE_DESTROY);
        }
        // The host's own thrown bolt has no alife record, so the arm above cannot
        // see it — yet its destroy_time is the only thing that ever ends the
        // peers' adopted copy. Deliberately narrow.
        else if (is_thrown_bolt_expiring(item_id))
            broadcast_item_remove(item_id, XRR_ITEM_REMOVE_DESTROY);
    }
    // An item destroyed inside a holder peers keep copies of: nothing else
    // reports the destroy.
    else if (se && smart_cast<CSE_ALifeItem*>(se)
             && holder_takes_removals(xrr_classify_holder(parent_at_destroy), parent_at_destroy))
        state_held_item_removal(item_id, parent_at_destroy);
}

void xrr_on_item_created_in_parent(u16 item_id, u16 parent_id)
{
    if (parent_id == u16(-1)) return;     // free-standing — the online hook owns it
    if (!host_session()) return;

    s_pending_creations.push_back({ { item_id, Device.dwFrame,
                                      Device.dwFrame + XRR_CREATION_PARENT_WAIT_FRAMES },
                                    parent_id });
}

u32 xrr_creations_pending_for_parent(u16 parent_id)
{
    // This frame only: an entry parked waiting for an offline parent can sit in
    // the queue for XRR_CREATION_PARENT_WAIT_FRAMES, and that is old news, not
    // "loot just appeared".
    u32 n = 0;
    for (const auto& c : s_pending_creations)
        if (c.parent_id == parent_id && c.queued == Device.dwFrame) ++n;
    return n;
}

void xrr_on_host_alife_item_release(u16 item_id, u16 parent_id)
{
    if (!host_session()) return;

    // The one release path a planted mine can take without a destroy hook
    // (vanilla mine_killer releases it offline).
    s_planted_explosives.erase(item_id);
    if (parent_id == u16(-1)) return;

    CSE_Abstract* se = xrr_server_entity(item_id);
    if (!se || !smart_cast<CSE_ALifeItem*>(se)) return;

    if (!holder_takes_removals(xrr_classify_holder(parent_id), parent_id)) return;

    state_held_item_removal(item_id, parent_id);
}

void xrr_on_container_item_arrived(u16 container_id, u16 item_id)
{
    if (!host_session()) return;

    // Creation seams announce creations, ownership seams announce moves. An
    // entity created into this container is already queued as a SPAWN.
    for (const auto& c : s_pending_creations)
        if (c.id == item_id) return;

    // xrr_server_entity, not the registry — same reason as the creation drain.
    CSE_Abstract* se = xrr_server_entity(item_id);
    if (!se || !smart_cast<CSE_ALifeItem*>(se)) return;

    broadcast_item_move(item_id, container_id);
}

// ── Creation drain ──────────────────────────────────────────────────────────

// Creation census, per world entry. `offline_parent` counts facts with no live
// parent that still do not emit — everything but an offline box.
static u32 s_create_emitted        = 0;
static u32 s_create_restock        = 0;
static u32 s_create_offline_parent = 0;
static u32 s_create_npc_parent     = 0;
static u32 s_create_gone           = 0;
// Every drop path names the fact it dropped: counting without naming cannot say
// WHICH check ate a fact.
static u32 s_create_drop_lines     = 0;

static void log_creation_drop(const PendingCreation& c, CSE_Abstract* se, const char* why)
{
    if (!xrr_log_budget(s_create_drop_lines, 40)) return;
    Msg("[xrRazom][diag] item-creation DROP id=%u sec=%s parent=%u (now %d) — %s",
        u32(c.id), se ? se->s_name.c_str() : "<no-cse>", u32(c.parent_id),
        se ? int(se->ID_Parent) : -1, why);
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

static bool apply_pending_creation(PendingCreation& c, bool last)
{
    // xrr_server_entity, NOT the alife registry: an item created client-side into
    // a container (an unload spill, a detached addon) is a real server entity
    // with no registry row.
    CSE_Abstract* se = xrr_server_entity(c.id);
    if (!se || !smart_cast<CSE_ALifeItem*>(se) || se->ID_Parent != c.parent_id)
    {
        ++s_create_gone;   // destroyed, or already re-homed by its own channel
        log_creation_drop(c, se, !se ? "no server entity"
                                : !smart_cast<CSE_ALifeItem*>(se) ? "not an item"
                                : "re-parented before the emit");
        return true;
    }

    // A trader restock is a wholesale replacement (buy_supplies destroys the ruck
    // and respawns it); a stream of creation facts over that reopens
    // ADOPT-OVER-RELEASED. CONTAINER_SNAPSHOT kind=NPC owns restocks.
    if (xrr_host_restock_pending(c.parent_id))
    {
        ++s_create_restock;
        log_creation_drop(c, se, "trader restock in progress");
        return true;
    }

    // "Not online YET" is not "offline": spawn_supplies creates a holder's gear
    // from inside the holder's own spawn, frames before its CObject exists — and
    // the CSE, which exists from frame one, would call it offline.
    const XrrHolder h = xrr_classify_holder(c.parent_id);
    if (!h.live && !last) return false;

    // Emit only what the peer's spawn arm can seat; anything else would park
    // there until its TTL. Offline, that is a box CSE alone.
    if (h.live && !holder_takes_item_facts(h))
    {
        ++s_create_npc_parent;
        log_creation_drop(c, se, "parent is a live NPC (snapshot channel owns it)");
        return true;
    }
    if (!h.live && h.cls != XrrHolderClass::Box)
    {
        ++s_create_offline_parent;
        log_creation_drop(c, se, "parent never came online");
        return true;
    }

    ++s_create_emitted;
    // The owner's copy is addressed to its actor; a sender that predicted the
    // creation is skipped. Every emitter pops, or the entry lives its full TTL
    // and swallows a later MOVE or REMOVE for the id.
    const u32 popped = pop_world_item_exclude(c.id);
    const u32 owner  = avatar_owner_conn(c.parent_id);
    broadcast_item_spawn_to(se, c.parent_id, owner ? owner : popped);
    if (owner && owner != popped)
        send_item_spawn_to_owner(se, c.parent_id);
    return true;
}

// Engine hook: the host unloaded a weapon via the UI, or ran a peer's unload
// request. Rounds spilled into a box/corpse either become a NEW ammo box (the
// creation seam announces it) or MERGE into an existing one, which fires no
// engine event at all — hence ITEM_STATE(COUNT) over every ammo item there.
void xrr_on_weapon_magazine_unloaded(CGameObject* wpn)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host() || !mgr->is_session_active() || !wpn) return;

    CObject* parent = wpn->H_Parent();
    if (!parent)
    {
        // On the ground nothing spills; the count alone keeps every copy in step.
        if (xrr_item_rides_world_channel(xrr_server_entity(static_cast<u16>(wpn->ID()))))
            xrr_broadcast_item_state(static_cast<u16>(wpn->ID()),
                                     INV_F_AMMO_ELAPSED | INV_F_AMMO_TYPE);
        return;
    }
    const u8 kind = static_cast<u8>(xrr_container_kind(parent));
    if (kind == XRR_CONT_NONE) return;   // actor / live NPC / not a container
    const u16 cont_id = static_cast<u16>(parent->ID());

    xrr_broadcast_item_state(static_cast<u16>(wpn->ID()),
                             INV_F_AMMO_ELAPSED | INV_F_AMMO_TYPE);

    const CALifeSimulator* alife = ai().get_alife();
    CSE_Abstract* cse = alife ? alife->objects().object(cont_id, true) : nullptr;
    if (!cse) return;
    for (u16 child_id : cse->children)
    {
        CSE_Abstract* c = alife->objects().object(child_id, true);
        if (c && smart_cast<CSE_ALifeItemAmmo*>(c))
            xrr_broadcast_item_state(child_id, INV_F_COUNT);
    }
}

// ── Eager box loot (host-side) ──────────────────────────────────────────────
// Loot generation must run on the main tick — spawning children while the box
// is mid-net_Spawn is unsafe. Queue on box-online, drain here, so contents exist
// before a peer's first request.
static constexpr u32 EAGER_BOX_LOOT_PER_TICK = 6;

static xr_set<u16> s_pending_box_loot;   // boxes queued for eager loot gen

void xrr_mark_box_pending_loot(u16 box_id)
{
    s_pending_box_loot.insert(box_id);
}

void xrr_tick_pending_box_loot()
{
    if (s_pending_box_loot.empty()) return;
    if (!g_pGameLevel) return;

    u32  done = 0;
    auto it   = s_pending_box_loot.begin();
    while (it != s_pending_box_loot.end() && done < EAGER_BOX_LOOT_PER_TICK)
    {
        // spawns if a content treasure; idempotent (no-op) otherwise
        xrr_lua_call_bool(ai().script_engine().lua(), "xrr_ensure_box_loot", *it);
        it = s_pending_box_loot.erase(it);
        ++done;
    }
}

void xrr_item_facts_host_tick()
{
    xrr_drain_deferred(s_pending_creations, "ItemSpawn(creation)", apply_pending_creation);

    xrr_drain_deferred(s_pending_rejects, "ItemSpawn(reject)",
        [](PendingReject& r, bool /*last*/)
    {
        const CALifeSimulator* alife = ai().get_alife();
        CSE_Abstract* se = alife ? alife->objects().object(r.id, true) : nullptr;
        if (se && xrr_item_rides_world_channel(se))
            broadcast_item_spawn(se);
        return true;   // one frame of slack, one attempt — deadline is queued + 1
    });
}

void xrr_item_facts_host_clear(const char* reason)
{
    s_suppress.clear();
    s_consume_window_until = 0;
    s_pending_creations.clear();
    s_pending_rejects.clear();
    s_planted_explosives.clear();
    s_pending_box_loot.clear();
    s_taken_parented_lines = 0;
    reset_creation_diag(reason);
}
