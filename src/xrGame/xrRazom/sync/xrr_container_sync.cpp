#include "stdafx.h"
#include "pch_script.h"
#include "xrr_container_sync.h"
#include "xrr_entity_release.h"
#include "xrr_item_snapshot.h"
#include "xrr_mirror_map.h"     // adopt-by-id + fallback record (Wave 2 Stage 3)
#include "xrr_possession.h"     // transfer / promote / contention telemetry
#include "xrr_pda_sync.h"
#include "xrr_trade_sync.h"     // Npc-kind snapshot hand-off + stock-recipient registry
#include "xrr_sync_uid.h"       // xrr_uid_for_host_id — Npc snapshot addressing
#include "xrr_world_items.h"    // ITEM_STATE emit + container-arrival fact (stage 5c)
#include "../ai/xrr_ai_broadcast.h"   // XRR_BULK_CHUNK_BYTES
#include "../net/xrr_net_manager.h"
#include "../net/xrr_net_rpc.h"
#include "../core/xrr_buf.h"
#include "../core/xrr_lua_call.h"
#include "Level.h"
#include "../../xrEngine/xr_object_list.h"
#include "InventoryBox.h"
#include "Inventory_item.h"
#include "WeaponMagazined.h"
#include "entity_alive.h"
#include "GameObject.h"
#include "ai_space.h"
#include "script_engine.h"
#include "InventoryOwner.h"
#include "Inventory.h"
#include "ai_object_location.h"
#include "alife_simulator.h"
#include "alife_object_registry.h"
#include "xrServer.h"
#include "xrMessages.h"
#include "xrServer_Objects_ALife_Items.h"

// ── Suppression map ─────────────────────────────────────────────────────────
// Items currently in a container transfer. Prevents the engine's OnItemDrop /
// OnItemTake callbacks from broadcasting PLAYER_ITEM_DROP / PLAYER_ITEM_PICKUP.
// Time-based: an item stays suppressed for 2s after registration so that
// both the take AND any subsequent auto-destruction (e.g. item_money converting
// rubles to money balance) are caught.

static xr_map<u16, u32> s_suppressed_items;  // item_id → timestamp

// Container classification — the wire `kind` byte: 0 = inv_box, 1 = corpse,
// 0xFF = not a container. One derivation shared by the suppression seam and
// xrr_notify_container_move (which used to re-derive it inline).
static u8 classify_container(CObject* obj)
{
    if (smart_cast<CInventoryBox*>(obj))
        return 0;
    CEntityAlive* ea = smart_cast<CEntityAlive*>(obj);
    if (ea && !ea->g_Alive())
        return 1;
    return 0xFF;
}

static bool is_container_side(CObject* obj)
{
    return classify_container(obj) != 0xFF;
}

// Bar gladiator arena gear boxes (bar_arena_inventory_box / _box_2) are story
// objects with the SAME id on host and peer. Each fighter's gear-swap stores its
// own gear into "the box"; if container sync replicates that, both players' gear
// merges into one logical box and bar_arena_teleport_2 restores the wrong owner's
// gear — the reported "peer's gear lands on the host" when both fight at once.
// Treat them as per-actor LOCAL: never sync their contents in either direction
// (skip the CONTAINER_DELTA send AND the host content-push). Cheap: net_Find +
// a name check, only on the (infrequent) container-move/box-add seams.
static bool xrr_is_arena_gear_box(u16 box_id)
{
    CObject* o = Level().Objects.net_Find(box_id);
    if (!o)
        return false;
    LPCSTR nm = *o->cName();
    return nm && strstr(nm, "bar_arena_inventory_box") != nullptr;
}

void xrr_suppress_if_container(u16 from_id, u16 to_id, u16 item_id)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_session_active())
        return;

    CObject* from_obj = Level().Objects.net_Find(from_id);
    CObject* to_obj   = Level().Objects.net_Find(to_id);
    if (!from_obj || !to_obj)
        return;

    if (is_container_side(from_obj) || is_container_side(to_obj))
        s_suppressed_items[item_id] = Device.dwTimeGlobal;
}

bool xrr_is_container_transfer(u16 item_id)
{
    auto it = s_suppressed_items.find(item_id);
    if (it != s_suppressed_items.end())
    {
        if (Device.dwTimeGlobal - it->second < 2000)
            return true;
        s_suppressed_items.erase(it);
    }
    return false;
}

// ── Container delta broadcast ────────────────────────────────────────────────

void xrr_notify_container_move(u16 from_id, u16 to_id, u16 item_id)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_session_active())
        return;

    // 5d: peer → host intent only. The host's own container moves are stated
    // by the ownership seam (Process_event_ownership → xrr_on_world_item_taken
    // → ITEM_MOVE — the vanilla TransferItem path arms no world suppression),
    // so a host fanout here would be a second claimant on the same fact.
    if (mgr->is_host())
        return;

    // Arena gear boxes are per-actor local — never broadcast their moves.
    if (xrr_is_arena_gear_box(from_id) || xrr_is_arena_gear_box(to_id))
        return;

    CObject* from_obj = Level().Objects.net_Find(from_id);
    CObject* to_obj   = Level().Objects.net_Find(to_id);
    if (!from_obj || !to_obj)
        return;

    // Classify sides — one must be a container, the other the actor. Box beats
    // corpse, `from` beats `to` (same precedence the old inline derivation had).
    const u8 from_kind = classify_container(from_obj);
    const u8 to_kind   = classify_container(to_obj);

    u8  kind          = 0xFF;
    u32 container_id  = 0;
    u8  action        = 0;   // 0 = TAKE, 1 = PUT

    if      (from_kind == 0) { kind = 0; container_id = from_id; action = 0; }  // TAKE from box
    else if (to_kind   == 0) { kind = 0; container_id = to_id;   action = 1; }  // PUT into box
    else if (from_kind == 1) { kind = 1; container_id = from_id; action = 0; }  // TAKE from corpse
    else if (to_kind   == 1) { kind = 1; container_id = to_id;   action = 1; }  // PUT into corpse

    if (kind == 0xFF)
        return;

    // Resolve the host-side ID for the container.
    u32 host_id = container_id;

    if (kind == 1)
    {
        const u32 hid = mgr->mirrors().host_id_including_dead(static_cast<u16>(container_id));
        if (hid != 0)
            host_id = hid;
    }
    else if (kind == 0)
    {
        const u32 hid = XrrPdaSync::stash_host_id(static_cast<u16>(container_id));
        if (hid != 0)
            host_id = hid;
    }

    CObject* item_obj = Level().Objects.net_Find(item_id);
    if (!item_obj) return;
    CInventoryItem* itm = smart_cast<CInventoryItem*>(item_obj);
    if (!itm) return;

    // 4b: the TAKE direction routes BEFORE the local engine events run
    // (xrr_route_transfer_item consumed it), so only PUT ever reaches this
    // post-event notify.
    if (action == 0)
        return;

    XrrWriter w;
    w.w_u8(XRR_INTENT_PUT);
    w.w_u8(kind);
    w.w_u32(host_id);
    XrrItemSnapshot::from_item(itm).write(w);

    mgr->send_up_or_fanout(XrrMsgType::ITEM_INTENT, w.buf);
}

// ── Routing (stage-6 commit 4b, §4) ─────────────────────────────────────────
// On a peer, an action targeting a host-owned item is an INTENT: nothing
// happens locally; the host performs the vanilla op and the answer arrives on
// the fact channel — ITEM_MOVE with the dest-self rewrite for the originator
// (4a). One C++ seam in CScriptGameObject::TransferItem covers the Tronex
// On_Item_Exchange funnel and every base-script call site (§4.1); TakeItem's
// parented arm re-enters through the same predicate, and the ground-pickup
// twin lives below.

// The same local→host container-id mapping xrr_notify_container_move and the
// detach/unload senders derive inline.
static u32 container_host_id(u8 kind, u16 cont_local_id)
{
    XrrNetManager* mgr = XrrNetManager::get();
    u32 host_id = cont_local_id;
    if (kind == 1)
    {
        const u32 hid = mgr->mirrors().host_id_including_dead(cont_local_id);
        if (hid != 0) host_id = hid;
    }
    else
    {
        const u32 hid = XrrPdaSync::stash_host_id(cont_local_id);
        if (hid != 0) host_id = hid;
    }
    return host_id;
}

// Frame-coalesced TAKE intents, one batch per container (§4.3): a Tronex
// Take-All loops Action_Move over every item in one frame, and the measured
// 1293-item stash must be ONE message, not 1293 full snapshots. The payload
// shrinks to what the reader uses — id + section.
struct PendingTakeBatch
{
    u8  kind;
    u32 cont_host_id;
    xr_vector<std::pair<u16, xr_string>> items;
};
static xr_vector<PendingTakeBatch> s_pending_take_batches;

static void queue_container_take(u8 kind, u32 cont_host_id, u16 item_id, pcstr section)
{
    for (auto& b : s_pending_take_batches)
        if (b.kind == kind && b.cont_host_id == cont_host_id)
        {
            b.items.emplace_back(item_id, section);
            return;
        }
    PendingTakeBatch b;
    b.kind         = kind;
    b.cont_host_id = cont_host_id;
    b.items.emplace_back(item_id, section);
    s_pending_take_batches.push_back(std::move(b));
}

void xrr_tick_intent_takes()
{
    if (s_pending_take_batches.empty()) return;
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_session_active() || mgr->is_host())
    {
        s_pending_take_batches.clear();
        return;
    }
    for (const auto& b : s_pending_take_batches)
    {
        XrrWriter w;
        w.w_u8(XRR_INTENT_TAKE);
        w.w_u8(b.kind);
        w.w_u32(b.cont_host_id);
        w.w_u16(static_cast<u16>(b.items.size()));
        for (const auto& e : b.items)
        {
            w.w_u16(e.first);
            w.w_str(e.second.c_str());
        }
        mgr->send_up_or_fanout(XrrMsgType::ITEM_INTENT, w.buf);
        Msg("[xrRazom][route] TAKE intent: cont=%u kind=%u items=%u",
            b.cont_host_id, b.kind, static_cast<u32>(b.items.size()));
    }
    s_pending_take_batches.clear();
}

bool xrr_route_transfer_item(u16 from_id, u16 to_id, u16 item_id)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_session_active() || mgr->is_host()) return false;
    if (xrr_verb_applying()) return false;   // a verb-applied fact IS the answer
    if (!g_pGameLevel) return false;

    // Only "into MY OWN actor" routes. PUT / SELL / DROP are the peer's own
    // property leaving it — report-style, own-inventory authority (§4.3) —
    // and NPC↔NPC transfers are script logic both machines run for themselves.
    CObject* me = Level().CurrentEntity();
    if (!me || to_id != me->ID() || from_id == to_id) return false;

    // Arena gear boxes are per-actor local furniture — never routed.
    if (xrr_is_arena_gear_box(from_id)) return false;

    CObject* from_obj = Level().Objects.net_Find(from_id);
    CObject* item_obj = Level().Objects.net_Find(item_id);
    CInventoryItem* itm = item_obj ? smart_cast<CInventoryItem*>(item_obj) : nullptr;
    if (!from_obj || !itm) return false;

    const u8 kind = classify_container(from_obj);
    CEntityAlive*    ea = smart_cast<CEntityAlive*>(from_obj);
    CInventoryOwner* io = smart_cast<CInventoryOwner*>(from_obj);
    const bool live_npc = (kind == 0xFF) && ea && io && ea->g_Alive();
    if (kind == 0xFF && !live_npc) return false;   // not a host-owned source

    // Multiclick on an item already on its way out: consume, send nothing.
    if (item_obj->getDestroy()) return true;

    // In-flight guard (§4.4): this id's answer has not landed — a second
    // intent would only contend with ourselves. Consume the click.
    if (xrr_intent_inflight(item_id))
    {
        static u32 s_dup_lines = 0;
        if (s_dup_lines < 20)
        {
            ++s_dup_lines;
            Msg("[xrRazom][route] intent for %s(%u) already in flight — click dropped",
                itm->object().cNameSect().c_str(), item_id);
        }
        return true;
    }

    if (live_npc)
    {
        // Live-NPC source: a trade buy and a companion loot are the same op —
        // the host resolves the id in the NPC's inventory and transfers it
        // into our avatar. Money stays Lua-side; NPC_LOCK keeps a trade
        // single-machine, so cross-peer contention here is structural zero.
        u32 npc_host = from_id;
        const u32 hid = mgr->mirrors().host_id(from_id);
        if (hid != 0) npc_host = hid;
        xrr_send_trader_buy(npc_host, XrrItemSnapshot::from_item(itm));
    }
    else
    {
        queue_container_take(kind, container_host_id(kind, from_id), item_id,
                             itm->object().cNameSect().c_str());
    }
    xrr_intent_mark_inflight(item_id);
    return true;
}

bool xrr_route_ground_pickup(u16 who_id, u16 what_id)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_session_active() || mgr->is_host()) return false;
    if (xrr_verb_applying()) return false;   // the verb's ground→owner arm
    if (!g_pGameLevel) return false;

    // Only the player's OWN pickups route — a mirror receiving a host-stated
    // ground→owner move goes through the verb, which is already exempt above.
    CObject* me = Level().CurrentEntity();
    if (!me || who_id != me->ID()) return false;

    // Free-standing, class-checked, host-shared. The known peer-local classes
    // stay local: the actor's own engine-spawned system PDA (stamped by
    // m_original_owner; the host never had it, so routing would make it
    // unpickable) and a registry-owned mirror torch.
    CSE_Abstract* se = xrr_server_entity(what_id);
    if (!se || se->ID_Parent != u16(-1)) return false;
    if (!smart_cast<CSE_ALifeItem*>(se)) return false;
    if (mgr->mirrors().is_torch_item(what_id)) return false;
    if (CSE_ALifeItemPDA* pda = smart_cast<CSE_ALifeItemPDA*>(se))
        if (pda->m_original_owner == me->ID()) return false;

    if (xrr_intent_inflight(what_id)) return true;   // answer pending — swallow

    CObject* item_obj = Level().Objects.net_Find(what_id);
    if (!item_obj || item_obj->getDestroy()) return true;

    const Fvector& pos = item_obj->Position();
    mgr->rpc_player_item_pickup(se->s_name.c_str(), pos.x, pos.y, pos.z,
                                static_cast<u32>(what_id));
    xrr_intent_mark_inflight(what_id);
    Msg("[xrRazom][route] TAKE_GROUND intent: %s(%u)", se->s_name.c_str(), what_id);
    return true;
}

// ── Deferred UI refresh ─────────────────────────────────────────────────────
// Spawned/released items go through the server pipeline asynchronously.
// We wait for the engine to fully process alife_release/create events before
// refreshing the UI. Time-based (ms) so it's framerate-independent; the
// 400 ms default lives on the declaration (callers with deferred content —
// the disassembly part timer — pass their own).

static u16 s_pending_refresh    = u16(-1);
static u32 s_pending_deadline   = 0;

void xrr_schedule_container_refresh(u16 box_id, u32 delay_ms)
{
    s_pending_refresh  = box_id;
    s_pending_deadline = Device.dwTimeGlobal + delay_ms;
}

void xrr_tick_container_refresh()
{
    // Drain expired suppression entries
    if (!s_suppressed_items.empty())
    {
        const u32 now = Device.dwTimeGlobal;
        for (auto it = s_suppressed_items.begin(); it != s_suppressed_items.end(); )
        {
            if (now - it->second >= 2000)
                it = s_suppressed_items.erase(it);
            else
                ++it;
        }
    }

    if (s_pending_refresh == u16(-1)) return;
    if (Device.dwTimeGlobal < s_pending_deadline) return;

    u16 box_id = s_pending_refresh;
    s_pending_refresh = u16(-1);

    if (!g_pGameLevel) return;

    luabind::functor<void> fn;
    if (ai().script_engine().functor("xrr_net_client.on_container_ui_refresh", fn))
        fn(box_id);
}

// ── Deferred box send (host-side) ───────────────────────────────────────────
// try_spawn_treasure creates alife entities that need one server update tick
// before they appear in CInventoryBox::m_items. 150ms covers a few frames
// with margin while staying imperceptible to the peer.
static constexpr u32 BOX_SPAWN_DELAY_MS  = 100;
static constexpr u32 CORPSE_SEND_DELAY_MS = 250;
static constexpr u32 BOX_POLL_DEADLINE_MS = 1000;  // poll-send hard cap for treasure boxes

struct DeferredBoxSend
{
    HSteamNetConnection conn;
    u16                 box_id;
    u32                 deadline;
    u8                  kind;
    bool                solicited;
    bool                poll;        // send as soon as box->m_items is non-empty (or at deadline)
};

static xr_vector<DeferredBoxSend> s_deferred_box_sends;
static xr_set<u16>                s_pending_box_loot;   // boxes queued for eager loot gen

void xrr_schedule_deferred_box_send(HSteamNetConnection peer_conn, u16 box_id, bool solicited, u8 kind, bool poll)
{
    // Treasure boxes poll until their freshly-generated loot materializes (capped
    // by BOX_POLL_DEADLINE_MS); corpses / empty boxes use the short fixed delay.
    const u32 delay = poll ? BOX_POLL_DEADLINE_MS
                           : ((kind == 1) ? CORPSE_SEND_DELAY_MS : BOX_SPAWN_DELAY_MS);
    s_deferred_box_sends.push_back({peer_conn, box_id, Device.dwTimeGlobal + delay, kind, solicited, poll});
}

void xrr_tick_deferred_box_send()
{
    if (s_deferred_box_sends.empty()) return;
    const u32 now = Device.dwTimeGlobal;

    for (auto it = s_deferred_box_sends.begin(); it != s_deferred_box_sends.end(); )
    {
        bool ready = now >= it->deadline;
        // Poll boxes: send the moment the freshly-generated loot has materialized
        // into box->m_items, instead of waiting out the full deadline.
        if (!ready && it->poll && g_pGameLevel)
        {
            CObject* obj = Level().Objects.net_Find(it->box_id);
            CInventoryBox* box = obj ? smart_cast<CInventoryBox*>(obj) : nullptr;
            if (box && !box->m_items.empty())
                ready = true;
        }
        if (ready)
        {
            xrr_send_container_snapshot(it->conn,
                                        it->kind == 1 ? XrrSnapKind::Corpse : XrrSnapKind::Box,
                                        it->box_id,
                                        it->solicited ? XRR_SNAP_SOLICITED : u8(0));
            it = s_deferred_box_sends.erase(it);
        }
        else
            ++it;
    }
}

// ── Eager box loot (host-side) ──────────────────────────────────────────────
// try_spawn_treasure must run on the main tick, not inside net_Spawn (spawning
// children while the box is mid-net_Spawn is unsafe). Queue on box-online, drain
// here. Reuses the idempotent Lua xrr_ensure_box_loot so contents exist before a
// peer's first request — peer-first opens then behave like host-first opens.
static constexpr u32 EAGER_BOX_LOOT_PER_TICK = 6;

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
        luabind::functor<bool> fn;
        if (ai().script_engine().functor("xrr_ensure_box_loot", fn))
            fn(*it);   // spawns if a content treasure; idempotent (no-op) otherwise
        it = s_pending_box_loot.erase(it);
        ++done;
    }
}

void xrr_force_destroy_object(u16 id)
{
    if (!g_pGameLevel) return;
    CObject* obj = Level().Objects.net_Find(id);
    if (!obj) return;

    // Idempotent: an object already flagged for destruction has GE_DESTROY
    // (and possibly GE_OWNERSHIP_REJECT) queued. Re-tearing it down — or even
    // re-queueing those events — operates on a half-freed object and crashes
    // when the stale events are processed. Bail before doing anything.
    if (obj->getDestroy()) return;

    // If a server entity exists, the normal event pipeline works.
    CSE_Abstract* se = (ai().get_alife())
        ? ai().alife().objects().object(id, true)
        : nullptr;

    if (se)
    {
        CObject* parent = obj->H_Parent();
        if (parent)
        {
            NET_Packet R;
            R.w_begin(M_EVENT);
            R.w_u32(Level().timeServer());
            R.w_u16(GE_OWNERSHIP_REJECT);
            R.w_u16(parent->ID());
            R.w_u16(id);
            Level().Send(R, net_flags(TRUE, TRUE));
        }
        NET_Packet P;
        P.w_begin(M_EVENT);
        P.w_u32(Level().timeServer());
        P.w_u16(GE_DESTROY);
        P.w_u16(id);
        Level().Send(P, net_flags(TRUE, TRUE));
        return;
    }

    // Orphan: game_object exists but has no server entity.
    // The event pipeline can't process GE_DESTROY without one, so detach
    // from parent and queue for deferred destruction.
    Msg("[xrRazom] force_destroy_object: orphan path id=%u", id);

    if (obj->H_Parent())
    {
        // Properly remove from parent's CInventory (all containers + slots)
        // to prevent dangling pointers. DropItem with just_before_destroy=true
        // skips gameplay side effects; dont_create_shell=true skips physics.
        CInventoryOwner* io = smart_cast<CInventoryOwner*>(obj->H_Parent());
        CInventoryItem*  ii = smart_cast<CInventoryItem*>(obj);
        CGameObject*     go = smart_cast<CGameObject*>(obj);
        if (io && ii && go && ii->m_pInventory)
            io->inventory().DropItem(go, true, true);

        obj->H_SetParent(NULL, true);
    }

    obj->setVisible(FALSE);
    obj->setEnabled(FALSE);
    obj->setDestroy(TRUE);
}

// ── Deferred item property queue ────────────────────────────────────────────
// Spawned items go through the server pipeline asynchronously — the game_object
// doesn't exist yet when alife().create() returns. This queue retries until the
// object comes online, then applies the captured snapshot.

struct PendingItemProps
{
    u16             item_id;
    u16             container_id;   // u16(-1) unless spawned into a box/corpse
    u32             deadline;
    XrrItemSnapshot snap;
};

static xr_vector<PendingItemProps> s_pending_props;

void xrr_defer_item_props(u16 item_id, XrrItemSnapshot snap, u16 container_id,
                          u32 deadline_ms)
{
    // Per-item Lua se_object blob (parts/PDA-info/disguise/…): apply to the CSE
    // now, before the online object materialises + its binder runs. The deferred
    // apply_to below runs post-online and only touches engine state. No-op when
    // the snapshot carried no se_object data.
    snap.apply_se_data_to_cse(item_id);

    PendingItemProps p;
    p.item_id      = item_id;
    p.container_id = container_id;
    p.deadline     = Device.dwTimeGlobal + deadline_ms;
    p.snap         = std::move(snap);
    s_pending_props.push_back(std::move(p));
}

void xrr_tick_pending_item_props()
{
    if (s_pending_props.empty()) return;
    const u32 now = Device.dwTimeGlobal;

    auto write = s_pending_props.begin();
    for (auto read = s_pending_props.begin(); read != s_pending_props.end(); ++read)
    {
        CObject* obj = Level().Objects.net_Find(read->item_id);
        if (!obj)
        {
            if (now <= read->deadline)
            {
                if (write != read) *write = std::move(*read);
                ++write;
            }
            continue;
        }

        // Recycled-id guard (stage 6 commit 3). This queue is id-keyed, and an
        // entry now waits up to 120 s — the join bulk's ground items only come
        // online a settle window past precache, which is long enough for an id to
        // be freed and re-minted for an unrelated entity. Fingerprint the wait
        // with the section the snapshot was captured from, exactly as the
        // peer-destroy queue does, and drop rather than write a stranger's
        // condition / ammo / uses onto whatever wears the id now. Snapshots with
        // no section (placeholder captures) are unfingerprintable and pass.
        if (!read->snap.section.empty()
            && xr_strcmp(obj->cNameSect().c_str(), read->snap.section.c_str()) != 0)
        {
            Msg("![xrRazom] pending item props DROPPED: id=%u captured as %s but %s wears "
                "that id now — recycled id",
                read->item_id, read->snap.section.c_str(), obj->cNameSect().c_str());
            continue;
        }

        if (CInventoryItem* itm = smart_cast<CInventoryItem*>(obj))
            read->snap.apply_to(itm);
    }
    s_pending_props.erase(write, s_pending_props.end());
}

// ── Container item release ──────────────────────────────────────────────────
// Online-safe release lives in xrr_release_entity (online → GE_DESTROY, offline →
// alife->release, orphan → xrr_force_destroy_object). Kept as a named wrapper so
// the container call sites read clearly.

static void container_release_item(u16 item_id)
{
    xrr_release_entity(item_id);
}

// True when `item_id`'s SERVER entity is still parented to `cont_id`.
//
// Wave 2 Stage 3: a container item is no longer destroyed when a peer takes
// it — it is transferred into that peer's avatar. `getDestroy()` therefore
// stops being the "already gone" signal, and the container's own client-side
// list is a frame behind: Process_event_reject rewrites ID_Parent inline
// (xrServer_process_event_reject.cpp:76, CLevel::Send → Server->OnMessage,
// Level_network.cpp:305) while CInventoryBox::m_items is only erased when the
// broadcast event drains (InventoryBox.cpp:70), and a burst of intents from one
// peer is handled in a single dispatch drain. So the CSE is the only honest
// answer here — deferred-state seam #5.
static bool cse_child_of(u16 item_id, u16 cont_id)
{
    // xrr_server_entity: same widening as container_item_by_id — the engine
    // NPC bolt has no alife-registry entry but a real, parented server entity.
    CSE_Abstract* se = xrr_server_entity(item_id);
    return se && se->ID_Parent == cont_id;
}

// ── Condition-baked container spawn ─────────────────────────────────────────
// Spawn a container/corpse item with its condition/ammo/addon written into the
// spawn packet, so the materialised online object never briefly appears at the
// section-default (full) condition. Without this, the deferred apply_to is the
// ONLY condition write — leaving a window where item_parts.evaluate_parts (peer,
// on take) seeds parts from the wrong full value and XrrItemSnapshot::from_item
// (the peer→host PeerDb capture) records full. That window is the "looted poor
// weapon reads as repaired after rejoin" race, and the engine's own
// set_condition-on-fresh-online quirk (death_manager.spawn_with_condition
// documents it) makes the post-online correction unreliable on top.
//
// Mirrors CALifeSimulator__spawn_item2 — the online-parent path is the only one
// a corpse/box the peer is looting takes — with the snapshot's fields set on the
// CSE before Spawn_Write. apply_se_data_to_cse (parts blob) and the deferred
// apply_to (remaining_uses / upgrades) still run on top; their condition/addon
// writes become no-ops since the values now already match.
CSE_Abstract* xrr_spawn_item_with_snapshot(CALifeSimulator* alife,
                                           const XrrItemSnapshot& snap,
                                           const Fvector& pos, u32 lvid, u16 gvid,
                                           u16 parent_id,
                                           u16 xrr_requested_id)
{
    if (!alife) return nullptr;

    auto bake = [&](CSE_Abstract* se)
    {
        if (!se) return;
        if (CSE_ALifeInventoryItem* ii = se->cast_inventory_item())
        {
            ii->m_fCondition = snap.condition;
            // Upgrades persist only via the CSE (STATE_Write); bake them in so the
            // freshly-spawned client picks them up in net_Spawn_install_upgrades and
            // a save before the deferred apply still keeps them. See apply_to.
            ii->m_upgrades.clear();
            ii->m_upgrades.reserve(snap.upgrades.size());
            for (const xr_string& u : snap.upgrades)
                ii->m_upgrades.push_back(shared_str(u.c_str()));
        }
        if (CSE_ALifeItemAmmo* ammo = se->cast_item_ammo())
            ammo->a_elapsed = static_cast<u16>(snap.ammo_count);
        else if (CSE_ALifeItemWeapon* wpn = se->cast_item_weapon())
        {
            wpn->a_elapsed = static_cast<u16>(snap.ammo_elapsed);
            wpn->ammo_type = snap.ammo_type;
            wpn->m_addon_flags.assign(snap.addon_state);
            // NOTE: the underbarrel GL round (snap.gl_grenades) is deliberately NOT
            // baked here. net_Spawn's SP branch sets iAmmoElapsed2 but never fills
            // m_magazine2, and GetCanonicalMagazines (the from_item capture) reads
            // m_magazine2.size() in normal mode — so it would still capture 0. The
            // deferred apply_to reconciles the live GL post-online; the loaded-round
            // count surviving a rejoin is a separate, wider limitation.
        }
    };

    CSE_ALifeDynamicObject* parent = (parent_id != ALife::_OBJECT_ID(-1))
        ? ai().alife().objects().object(parent_id, true)
        : nullptr;

    // No / offline parent: the object isn't materialising right now — set the
    // fields on the CSE directly; net_Spawn reads them when it later comes online.
    if (parent_id == ALife::_OBJECT_ID(-1) || !parent || !parent->m_bOnline)
    {
        CSE_Abstract* se = alife->spawn_item(snap.section.c_str(), pos, lvid, gvid, parent_id,
                                             true, xrr_requested_id);
        bake(se);
        return se;
    }

    // Online parent: build the spawn packet from a temp CSE with fields baked in,
    // then Process_spawn — the online object reads them in net_Spawn.
    NET_Packet packet;
    packet.w_begin(M_SPAWN);
    packet.w_stringZ(snap.section.c_str());

    // Shared ID space (§3.1 online-parent path): the temp is built AT the
    // requested id, exactly as the offline branch above does — Process_spawn
    // then reserves that same id (the vanilla MP client flow; the caller probed
    // it free, which is the guarantee the offline branch already relies on).
    //
    // It used to spawn the temp fresh and overwrite tmp->ID afterwards, and that
    // cost one leased id per ADOPTED item: the fresh draw came off the peer's
    // lease pool (spawn_item -> PerformIDgen(0xffff) -> xrr_lease_draw) while the
    // packet carried the host's id, so FreeID handed the drawn id back to the
    // engine generator and never to s_peer_pool, which only ever grows by a host
    // grant. Invisible in every counter, because the item's identity came out
    // perfect — the better adoption worked, the faster the pool drained. Measured
    // 3583 such draws in one mirror-dense world entry, whose "fresh mint" census
    // read as NPC inventory sections because each throwaway temp is created from
    // the item's own section.
    //
    // It also fixes a name/id mismatch: set_name_replace bakes the id into the
    // entity name inside spawn_item (alife_simulator_base.cpp:117-127), i.e.
    // BEFORE the old overwrite, so every adopted online-parent spawn carried a
    // name naming a different id than it had.
    //
    // registration=false, so this touches the generator and nothing else — which
    // is why freeing it immediately below is enough. Same free-then-re-reserve
    // dance as xrr_promote_leased_id, on one tick, nothing can interleave.
    CSE_Abstract* tmp = alife->spawn_item(snap.section.c_str(), pos, lvid, gvid, parent_id,
                                          false, xrr_requested_id);
    if (!tmp) return nullptr;
    bake(tmp);
    const u16 tmp_id = tmp->ID;
    tmp->Spawn_Write(packet, FALSE);
    alife->server().FreeID(tmp_id, 0);
    F_entity_Destroy(tmp);

    ClientID clientID;
    clientID.set(0xffff);
    u16 dummy;
    packet.r_begin(dummy);
    VERIFY(dummy == M_SPAWN);
    return alife->server().Process_spawn(packet, clientID);
}

// ── CONTAINER_SNAPSHOT reassembly + dispatch (peer-side) ────────────────────
// The host emits snapshots in XRR_BULK_CHUNK_BYTES-bounded chunks (see
// xrr_send_container_snapshot); reconciliation is destructive (releases
// surplus in-scope peer items) so it must only run over the COMPLETE set —
// accumulate here until the FINAL flag arrives.

namespace {
    // (kind << 32 | cont_id) → accumulating snapshot set
    xr_map<u64, xr_vector<XrrItemSnapshot>> s_snapshot_chunks;
}

void xrr_receive_container_snapshot(lua_State* L, XrrReader& rd)
{
    if (!g_pGameLevel) return;

    const u8  kind_b  = rd.r_u8();
    const u8  flags   = rd.r_u8();
    const u32 cont_id = rd.r_u32();
    const u32 uid     = (kind_b == static_cast<u8>(XrrSnapKind::Npc)) ? rd.r_u32() : 0;
    const u16 count   = rd.r_u16();
    if (!rd.good() || kind_b > static_cast<u8>(XrrSnapKind::Npc))
        return;

    const u64 key = (static_cast<u64>(kind_b) << 32) | cont_id;
    xr_vector<XrrItemSnapshot>& pending = s_snapshot_chunks[key];
    for (u16 i = 0; i < count; ++i)
    {
        XrrItemSnapshot s;
        if (!s.read(rd)) break;
        if (s.section.empty()) continue;          // placeholder slot (null box item)
        pending.push_back(std::move(s));
    }
    if (!(flags & XRR_SNAP_FINAL))
        return;

    xr_vector<XrrItemSnapshot> items;
    items.swap(pending);
    s_snapshot_chunks.erase(key);

    // Final-chunk owner tail.
    u32 money = 0;
    if (kind_b != static_cast<u8>(XrrSnapKind::Box) && rd.good() && (rd.end - rd.p) >= 4)
        money = rd.r_u32();
    XrrStrView cfg{};
    if (kind_b == static_cast<u8>(XrrSnapKind::Npc) && rd.good())
        cfg = rd.r_str();

    const bool solicited = (flags & XRR_SNAP_SOLICITED) != 0;
    const s32  total     = static_cast<s32>(items.size());
    Msg("[xrRazom] recv_container_snapshot: kind=%u id=%u items=%d flags=0x%02X",
        kind_b, cont_id, total, flags);

    XrrNetManager* mgr = XrrNetManager::get();

    switch (static_cast<XrrSnapKind>(kind_b))
    {
    case XrrSnapKind::Box:
    {
        u16 local_id = static_cast<u16>(cont_id);
        if (mgr && !mgr->is_host())
        {
            const u16 cid = XrrPdaSync::stash_local_id(static_cast<u16>(cont_id));
            if (cid != u16(-1)) local_id = cid;
        }
        xrr_reconcile_set(XrrSnapKind::Box, local_id, items, 0);

        // Don't latch an empty box as synced — a content treasure that arrived
        // empty (lost a materialization race) must stay re-requestable on the
        // next open. Synced/treasure key on the WIRE id, as before.
        if (solicited && total > 0)
            xrr_mark_container_synced(static_cast<u16>(cont_id));
        if ((flags & XRR_SNAP_TREASURE) && total > 0)
        {
            lua_pushnumber(L, cont_id);
            xrr_lua_call_safe(L, "xrr_on_treasure_box_received", 1);
        }
        break;
    }
    case XrrSnapKind::Corpse:
    {
        u16 local_id = static_cast<u16>(cont_id);
        if (mgr && !mgr->is_host())
        {
            const u16 cid = mgr->mirrors().client_id_including_dead(static_cast<u16>(cont_id));
            if (cid != u16(-1)) local_id = cid;
        }
        xrr_reconcile_set(XrrSnapKind::Corpse, local_id, items, money);
        if (solicited)
            xrr_mark_container_synced(static_cast<u16>(cont_id));
        break;
    }
    case XrrSnapKind::Npc:
        // Stock sets: cooldown gate, uid→mirror / shared-id→static-trader
        // resolve, trade-UI pending handling. Non-stock (join) sets: queued
        // unconditionally. All on the trade side.
        xrr_npc_snapshot_arrived(cont_id, uid, std::move(items), money,
                                 cfg.ptr, cfg.len,
                                 (flags & XRR_SNAP_CORRECTIVE) != 0,
                                 (flags & XRR_SNAP_STOCK) != 0);
        break;
    }
}

// ── The unified set reconcile (C++ fast-path) ───────────────────────────────
// Called from xrr_receive_container_snapshot (and the Npc pending-queue drain)
// with the reassembled snapshot set.
//
// Wave 2 Stage 3: keyed by the SHARED id the snapshot carries (§2), so a
// stash of twenty identical ammo boxes pairs exactly instead of by
// section-and-condition-within-2%. The section+condition pass survives only as
// the fallback for a snapshot the host could not name (0xFFFF) — which no host
// writer produces — and is logged when it fires.
//   - matched pairs → snap.apply_to (covers condition/ammo/uses/addon/upgrades)
//   - surplus host items → spawn adopting the host id + defer apply
//   - surplus in-scope peer items → release
// Kind fixes census / release scope / owner tail — see xrr_container_sync.h.

namespace {

// ── XRR_DIAG — TEMPORARY Stage 3 diagnostics ────────────────────────────────
// Investigating the box-2011 CTD: a 1293-item stash reconciled as
// `kept=1281 spawned=12 released=0`, i.e. 12 peer items were invisible to the
// census, so they were neither matched nor released and 12 duplicates were
// spawned. The log cannot currently distinguish which filter dropped them —
// the pre-Stage-3 section-count pairing would have printed the same numbers.
// Volume-capped: a join sweep reconciles the same stash from empty and must
// not print one line per item.
// REMOVE once the class is identified — and NOT in the same build as the fix.
constexpr u32 XRR_DIAG_MAX_LINES = 24;

struct CensusSkip { u16 id; const char* why; u16 parent; };

// The container's live in-census item ids, plus (diagnostics) everything the
// container lists that did NOT qualify, with the reason. The three reasons are
// the whole question: `no-object` and `not-an-item` are the pre-existing
// filter, `no-cse` / `other-parent` are the Stage 3 one (deferred-state seam
// #5 — the client-side list lags a frame behind a transfer, and Stage 3
// transfers instead of destroying).
// Npc kind: census is m_all (matching must see slotted items — a stock item
// the host holds in its ruck can legitimately sit auto-placed in the mirror's
// slot), ruck_out collects the subset the release scope owns. The IsInvalid
// skip mirrors the old trade census exactly.
void collect_peer_item_ids(CObject* cont_obj, XrrSnapKind kind, u16 cont_id,
                           xr_vector<u16>& out, xr_vector<CensusSkip>& skipped,
                           xr_set<u16>& ruck_out)
{
    auto qualify = [&](u16 id, CObject* obj) -> bool
    {
        CInventoryItem* itm = obj ? smart_cast<CInventoryItem*>(obj) : nullptr;
        if (!itm)
        {
            skipped.push_back({ id, obj ? "not-an-item" : "no-object", u16(-1) });
            return false;
        }
        // xrr_server_entity, not the alife registry: a live NPC-bolt copy is a
        // real CSE child of the corpse with no registry entry, and the
        // registry-only census made it invisible — so every contents delivery
        // re-spawned the host's bolt next to it (the pre-session-corpse double
        // bolt, gate 2026-07-27). The census must speak the same lookup
        // language as the resolvers it feeds pass 1 with.
        CSE_Abstract* se = xrr_server_entity(id);
        if (!se)
        {
            skipped.push_back({ id, "no-cse", u16(-1) });
            return false;
        }
        if (se->ID_Parent != cont_id)
        {
            skipped.push_back({ id, "other-parent", se->ID_Parent });
            return false;
        }
        return true;
    };

    if (kind == XrrSnapKind::Box)
    {
        CInventoryBox* box = smart_cast<CInventoryBox*>(cont_obj);
        if (!box) return;
        for (u16 item_id : box->m_items)
            if (qualify(item_id, Level().Objects.net_Find(item_id)))
                out.push_back(item_id);
        return;
    }

    CInventoryOwner* owner = smart_cast<CInventoryOwner*>(cont_obj);
    if (!owner) return;
    for (PIItem item : owner->inventory().m_all)
    {
        if (!item) continue;
        if (kind == XrrSnapKind::Npc && item->IsInvalid()) continue;
        const u16 id = static_cast<u16>(item->object().ID());
        if (qualify(id, &item->object())) out.push_back(id);
    }
    if (kind == XrrSnapKind::Npc)
        for (PIItem item : owner->inventory().m_ruck)
        {
            if (!item || item->IsInvalid()) continue;
            ruck_out.insert(static_cast<u16>(item->object().ID()));
        }
}

pcstr section_of(u16 id)
{
    CObject* obj = Level().Objects.net_Find(id);
    CInventoryItem* itm = obj ? smart_cast<CInventoryItem*>(obj) : nullptr;
    return itm ? itm->object().cNameSect().c_str() : "";
}

} // namespace

void xrr_reconcile_set(XrrSnapKind kind, u16 local_id,
                       xr_vector<XrrItemSnapshot>& host_items, u32 money)
{
    const bool is_owner = kind != XrrSnapKind::Box;  // Corpse + Npc iterate CInventoryOwner

    CObject* cont_obj = Level().Objects.net_Find(local_id);
    if (!cont_obj)
    {
        Msg("![xrRazom] reconcile_set: not found id=%u kind=%u",
            local_id, static_cast<u8>(kind));
        return;
    }

    // Sanity check container kind before iterating its contents.
    if (is_owner && !smart_cast<CInventoryOwner*>(cont_obj))
    {
        Msg("![xrRazom] reconcile_set: not CInventoryOwner id=%u", local_id);
        return;
    }
    if (!is_owner && !smart_cast<CInventoryBox*>(cont_obj))
    {
        Msg("![xrRazom] reconcile_set: not CInventoryBox id=%u", local_id);
        return;
    }

    // --- Build the peer index, keyed by local item id ---
    xr_vector<u16>         peer_ids;
    xr_vector<CensusSkip>  skipped;      // XRR_DIAG
    xr_set<u16>            ruck_ids;     // Npc only: the subset the release scope owns
    collect_peer_item_ids(cont_obj, kind, local_id, peer_ids, skipped, ruck_ids);

    // XRR_DIAG: what the container LISTS vs what the server entity says it
    // holds vs what qualified. A divergence between `listed` and `cse_children`
    // is a stale client-side list; a non-empty `skipped` names the class that
    // is going missing.
    {
        u32 listed = 0, cse_kids = 0;
        if (is_owner)
        {
            if (CInventoryOwner* o = smart_cast<CInventoryOwner*>(cont_obj))
                listed = static_cast<u32>(o->inventory().m_all.size());
        }
        else if (CInventoryBox* b = smart_cast<CInventoryBox*>(cont_obj))
            listed = static_cast<u32>(b->m_items.size());

        const CALifeSimulator* al = ai().get_alife();
        if (CSE_Abstract* cse = al ? al->objects().object(local_id, true) : nullptr)
            cse_kids = static_cast<u32>(cse->children.size());

        Msg("[xrRazom][diag] census id=%u kind=%u: listed=%u cse_children=%u qualified=%u "
            "skipped=%u host_sent=%u", local_id, static_cast<u8>(kind), listed, cse_kids,
            static_cast<u32>(peer_ids.size()), static_cast<u32>(skipped.size()),
            static_cast<u32>(host_items.size()));

        u32 n = 0;
        for (const CensusSkip& s : skipped)
        {
            if (n++ >= XRR_DIAG_MAX_LINES)
            {
                Msg("[xrRazom][diag]   (+%u more skipped)",
                    static_cast<u32>(skipped.size()) - XRR_DIAG_MAX_LINES);
                break;
            }
            Msg("[xrRazom][diag]   skip id=%u why=%-12s parent=%u sec=%s",
                s.id, s.why, s.parent, section_of(s.id));
        }
    }

    // In-flight spawns for this container (queued by a previous reconcile /
    // delta PUT, not yet attached to m_items) count as present — otherwise two
    // CONTENTS for the same box drained back-to-back (a dirty broadcast queued
    // behind a join + the join sweep itself) double-spawn every item: the
    // second reconcile sees an empty box and spawns the full list again.
    // This is deferred-state seam #4: the "current contents" capture has to
    // include our own writes that have not materialised yet.
    xr_set<u16> pending_ids;
    {
        xr_set<u16> live_ids;
        for (u16 id : peer_ids) live_ids.insert(id);
        for (PendingItemProps& p : s_pending_props)
        {
            if (p.container_id != local_id) continue;
            if (live_ids.count(p.item_id)) continue;
            peer_ids.push_back(p.item_id);
            pending_ids.insert(p.item_id);
        }
    }

    // Local id → its section, so an id match can be section-verified (an id
    // alone is only trustworthy while identity holds).
    xr_map<u16, xr_string> peer_sec;
    for (u16 id : peer_ids)
    {
        if (pending_ids.count(id))
        {
            for (const PendingItemProps& p : s_pending_props)
                if (p.item_id == id) { peer_sec[id] = p.snap.section; break; }
        }
        else
            peer_sec[id] = section_of(id);
    }

    CGameObject* go = smart_cast<CGameObject*>(cont_obj);
    Fvector pos  = cont_obj->Position();
    u32     lvid = go ? go->ai_location().level_vertex_id() : 0;
    u16     gvid = go ? go->ai_location().game_vertex_id() : 0;

    u32 kept = 0, spawned = 0, released = 0, fuzzy = 0, adopt_fail = 0;
    u32 slotted = 0, spawn_fail = 0;

    // XRR_DIAG (Wave 6 stage 0): the local ids the host's set NAMES, captured
    // before the passes mutate host_items (pass 2 clears `section`, pass 3 moves
    // the snapshot out). The surplus loop below reports `released=N` and nothing
    // else, so which items were released has only ever been arithmetic — that is
    // how the corpse-42675 analysis had to be done. With this set the loop can
    // say WHY each release happened: an id the host never listed is a genuine
    // surplus, an id it did list is a pairing failure (section mismatch, or the
    // id claimed by an earlier snapshot) and a different defect entirely.
    xr_set<u16> host_named_local;
    for (const XrrItemSnapshot& s : host_items)
    {
        if (s.item_id == u16(-1)) continue;
        host_named_local.insert(s.item_id);
    }

    // Pass 1 — pair by SHARED id. Wave 4: the id the host names IS the local id,
    // so the pairing is a direct lookup. This is what makes a take-all burst of
    // twenty identical ammo boxes trivially correct.
    xr_set<u16>  matched_peer;
    xr_vector<XrrItemSnapshot*> unmatched_host;
    unmatched_host.reserve(host_items.size());

    for (XrrItemSnapshot& s : host_items)
    {
        u16 want = u16(-1);
        if (s.item_id != u16(-1))
        {
            auto sec_it = peer_sec.find(s.item_id);
            if (sec_it != peer_sec.end() && !matched_peer.count(s.item_id)
                && xr_strcmp(sec_it->second.c_str(), s.section.c_str()) == 0)
                want = s.item_id;
        }
        if (want == u16(-1)) { unmatched_host.push_back(&s); continue; }

        matched_peer.insert(want);
        ++kept;
        if (pending_ids.count(want))
        {
            // Not attached yet — refresh the queued snapshot so the deferred
            // apply lands the newest host values.
            for (PendingItemProps& p : s_pending_props)
                if (p.item_id == want) { p.snap = s; break; }
            continue;
        }
        if (kind == XrrSnapKind::Npc && !ruck_ids.count(want))
        {
            // Matched outside the release scope (the auto-place divergence —
            // see collect_peer_item_ids). Keep it — one entity, right identity
            // — but leave it alone: refreshing or moving it would fight the
            // mirror-weapon stream, which owns the mirror's slots. Consequence
            // is cosmetic: this stock item is not listed for sale in the
            // peer's trade window.
            ++slotted;
            continue;
        }
        CObject* obj = Level().Objects.net_Find(want);
        if (CInventoryItem* itm = obj ? smart_cast<CInventoryItem*>(obj) : nullptr)
            s.apply_to(itm);
    }

    // XRR_DIAG: the entries pass 1 could not pair BY ID. Suppressed when
    // everything is unmatched (a from-empty join sweep, where it says nothing).
    // Each line answers "did the peer ever have this id, and where is it now".
    if (!unmatched_host.empty() && unmatched_host.size() < host_items.size())
    {
        Msg("[xrRazom][diag] unmatched-by-id id=%u: %u of %u host entries",
            local_id, static_cast<u32>(unmatched_host.size()),
            static_cast<u32>(host_items.size()));
        u32 n = 0;
        for (XrrItemSnapshot* s : unmatched_host)
        {
            if (n++ >= XRR_DIAG_MAX_LINES)
            {
                Msg("[xrRazom][diag]   (+%u more unmatched)",
                    static_cast<u32>(unmatched_host.size()) - XRR_DIAG_MAX_LINES);
                break;
            }
            const CALifeSimulator* al = ai().get_alife();
            CSE_Abstract* se = (al && s->item_id != u16(-1))
                ? al->objects().object(s->item_id, true) : nullptr;
            Msg("[xrRazom][diag]   unmatched host_id=%u sec=%s local_cse=%s local_parent=%u",
                s->item_id, s->section.c_str(),
                se ? se->s_name.c_str() : "<none>", se ? se->ID_Parent : u16(-1));
        }
    }

    // Pass 2 — section fallback, and ONLY for a snapshot the host could not name.
    //
    // A named id pass 1 could not pair means the host's entity is one this peer
    // has never seen — a NEW entity — not a cue to find something that looks
    // similar. Letting named ids fall through here is the no-chaining rule
    // (Stage 2) broken, and it is not theoretical: Stage 4 measured the identical
    // shape in the trade reconcile demote 471 of 515 items to mirror_map
    // fallbacks on one restock, and this copy fired 5 times in the Stage 5
    // measurement session — every one of them mis-pairing a host item onto a
    // stale local ghost (a mirror NPC's fallback-spawned weapon that the host had
    // replaced, an ammo box the host had destroyed and re-minted). And a mis-pair is
    // permanent: nothing records that the two ids differ, so `from_item` keeps
    // reporting a local id as shared — the refused-intent dupe class.
    //
    // Named ids go to pass 3 instead: it spawns them and adopts the host id, and
    // the stale local copy falls out as surplus and is released. Ordering is
    // already correct for that — pass 3 spawns BEFORE the surplus release below,
    // which is the ADOPT-OVER-RELEASED constraint behind the box-2011 CTD.
    for (XrrItemSnapshot* s : unmatched_host)
    {
        if (s->item_id != u16(-1)) continue;   // named → pass 3, never fuzzy
        u16 want = u16(-1);
        for (u16 id : peer_ids)
        {
            if (matched_peer.count(id)) continue;
            // Npc: fuzzy candidates come from the release scope only — a
            // slotted item is never trade stock (old trade reconcile searched
            // ruck_ids for the same reason). Pending spawns stay eligible.
            if (kind == XrrSnapKind::Npc && !ruck_ids.count(id) && !pending_ids.count(id))
                continue;
            auto sec_it = peer_sec.find(id);
            if (sec_it == peer_sec.end()) continue;
            if (xr_strcmp(sec_it->second.c_str(), s->section.c_str()) != 0) continue;
            want = id;
            break;
        }
        if (want == u16(-1)) continue;

        matched_peer.insert(want);
        ++kept; ++fuzzy;
        Msg("![xrRazom][possess] reconcile FUZZY: [%s] host id %u matched local %u in container %u",
            s->section.c_str(), s->item_id, want, local_id);
        if (pending_ids.count(want))
        {
            for (PendingItemProps& p : s_pending_props)
                if (p.item_id == want) { p.snap = *s; break; }
        }
        else
        {
            CObject* obj = Level().Objects.net_Find(want);
            if (CInventoryItem* itm = obj ? smart_cast<CInventoryItem*>(obj) : nullptr)
                s->apply_to(itm);
        }
        // Consumed either way — pass 3 skips an empty section. Clearing only on
        // the live branch would have let a pending match spawn a second copy.
        s->section.clear();
    }

    // Pass 3 — surplus host items: spawn, adopting the host id so the mirror
    // shares identity from birth (the §6 "not routable" row becomes routable
    // here, by design). A failed probe keeps the fresh mint, identity-less: the
    // item is there and lootable, but the host cannot name it, and a take of it
    // is refused loudly rather than resolved by guesswork.
    for (XrrItemSnapshot* s : unmatched_host)
    {
        if (s->section.empty()) continue;                    // consumed by pass 2
        CALifeSimulator* alife = const_cast<CALifeSimulator*>(ai().get_alife());
        const u16 adopt = xrr_adopt_host_id(s->item_id, s->section.c_str());
        if (adopt == u16(-1) && s->item_id != u16(-1)) ++adopt_fail;
        CSE_Abstract* se = xrr_spawn_item_with_snapshot(alife, *s, pos, lvid, gvid,
                                                        local_id, adopt);
        if (!se)
        {
            ++spawn_fail;
            Msg("![xrRazom] reconcile_set: SPAWN FAILED sec=%s", s->section.c_str());
            continue;
        }
        ++spawned;
        // XRR_DIAG: the last lines before the box-2011 CTD are these spawns, so
        // they identify which entity's arrival preceded the crash. Capped —
        // a from-empty join sweep runs this 1293 times.
        if (spawned <= XRR_DIAG_MAX_LINES || (adopt != u16(-1) && se->ID != adopt))
            Msg("[xrRazom][diag]   spawn #%u sec=%s host_id=%u adopt=%u -> got=%u into=%u",
                spawned, s->section.c_str(), s->item_id, adopt,
                static_cast<u32>(se->ID), local_id);
        xrr_defer_item_props(se->ID, std::move(*s), local_id);
    }

    // Surplus in-scope peer items — release. Never release a pending id: its
    // client spawn is still in flight (async-destroy-reselection CTD class). A
    // genuinely-surplus pending item self-heals on the next reconcile once it
    // has materialized as a live surplus.
    // Npc: only RUCK ids are releasable (slots belong to the mirror-weapon
    // stream / torch registry / outfit — the release scope, §2.5), and the
    // mechanic differs: a live NPC's AI evaluates its inventory, so surplus
    // items must be synchronously detached before the async GE_DESTROY (the
    // best-weapon-evaluator UAF class) — the bulk detach lives in trade_sync.
    // Iterating peer_ids (the QUALIFIED census) rather than raw m_ruck also
    // spares a mid-transfer item whose CSE parent already moved elsewhere —
    // strictly safer than the old trade reconcile, and consistent with how
    // Box/Corpse always built their surplus set.
    xr_vector<u16> npc_to_destroy;
    for (u16 id : peer_ids)
    {
        if (matched_peer.count(id)) continue;
        if (pending_ids.count(id)) continue;
        if (kind == XrrSnapKind::Npc && !ruck_ids.count(id)) continue;

        // XRR_DIAG (Wave 6 stage 0): name the item, not just the count. Capped
        // the same way as the spawn-side diag above — a from-empty join sweep
        // runs this loop 1293 times.
        if (released < XRR_DIAG_MAX_LINES)
        {
            auto sec_it = peer_sec.find(id);
            CSE_Abstract* se = xrr_server_entity(id);
            Msg("[xrRazom][diag]   surplus release id=%u sec=%s parent=%u why=%s from=%u",
                id,
                sec_it != peer_sec.end() && !sec_it->second.empty()
                    ? sec_it->second.c_str() : "<none>",
                se ? se->ID_Parent : u16(-1),
                // "named-not-paired" is the interesting one: the host's set DOES
                // carry this local id, so pass 1 refused it on the section
                // cross-check (or an earlier snapshot claimed it) and pass 3 then
                // spawned a duplicate next to it.
                host_named_local.count(id) ? "named-not-paired" : "not-in-host-set",
                local_id);
        }
        else if (released == XRR_DIAG_MAX_LINES)
            Msg("[xrRazom][diag]   (+more surplus releases, capped at %u)", XRR_DIAG_MAX_LINES);

        if (kind == XrrSnapKind::Npc)
            npc_to_destroy.push_back(id);
        else
            container_release_item(id);
        ++released;
    }
    if (!npc_to_destroy.empty())
        if (CInventoryOwner* owner = smart_cast<CInventoryOwner*>(cont_obj))
            xrr_npc_detach_destroy_items(owner, npc_to_destroy);

    // --- Owner tails ---
    if (kind == XrrSnapKind::Corpse)
    {
        if (CInventoryOwner* owner = smart_cast<CInventoryOwner*>(cont_obj))
        {
            if (owner->get_money() != money)
                owner->set_money(money, false);
        }
        if (go)
        {
            luabind::functor<void> fn;
            if (ai().script_engine().functor("se_save_var", fn))
                fn(local_id, go->cName().c_str(), "death_dropped", true);
        }
    }
    else if (kind == XrrSnapKind::Npc)
    {
        if (CInventoryOwner* owner = smart_cast<CInventoryOwner*>(cont_obj))
            owner->set_money(money, false);
    }

    xrr_schedule_container_refresh(local_id);

    Msg("[xrRazom] reconcile_set: kind=%u id=%u kept=%u spawned=%u spawn_fail=%u released=%u "
        "pending=%u fuzzy=%u adopt_fail=%u slotted=%u money=%u",
        static_cast<u8>(kind), local_id, kept, spawned, spawn_fail, released,
        static_cast<u32>(pending_ids.size()), fuzzy, adopt_fail, slotted,
        kind == XrrSnapKind::Box ? 0 : money);
}

// ── Single-item container delta (C++ fast-path) ────────────────────────────
// TAKE: transfer the named item into the taking peer's avatar (fallback:
//       section+condition match + release, pre-Stage-3 semantics).
// PUT:  transfer the avatar-held item into the container (fallback: spawn).

// Stage 3 primary resolve: the item the peer NAMED, inside the container it
// named. Answered by that id alone — never chained into the position/section
// matcher (Stage 2's lesson: a named id the host cannot honour means "not my
// entity", not "find something similar"). Returns u16(-1) and reports the
// contention when the entity exists but has already moved.
static u16 container_item_by_id(u16 cont_id, u16 item_id, const char* section,
                                const char* channel, bool report_contention = true,
                                XrrItemResolve* out_cause = nullptr)
{
    auto fail = [&](XrrItemResolve c) { if (out_cause) *out_cause = c; return u16(-1); };
    if (out_cause) *out_cause = XrrItemResolve::Resolved;

    if (item_id == u16(-1)) return fail(XrrItemResolve::NoEntity);

    // xrr_server_entity, not the alife registry alone: the engine's NPC bolt
    // (CInventoryOwner::spawn_supplies → Level().spawn_item) is a real, lootable
    // corpse item with a server entity but no registry entry — the registry-only
    // lookup answered "never had this id" and every peer bolt take earned a
    // corrective send plus a phantom respawn (traced 2026-07-27, bandit 63788).
    CSE_Abstract* se = xrr_server_entity(item_id);
    if (!se) return fail(XrrItemResolve::NoEntity);   // never had this id

    // Section first, THEN parent. An unrelated entity wearing this id is an id
    // collision, not contention — counting it as contention would poison the
    // number Stage 6 is supposed to be built against.
    if (section && *section && xr_strcmp(se->s_name.c_str(), section) != 0)
    {
        Msg("![xrRazom][possess] %s: id %u is %s here, sender says %s — id collision, ignored",
            channel, item_id, se->s_name.c_str(), section);
        return fail(XrrItemResolve::Collision);
    }

    if (se->ID_Parent != cont_id)
    {
        // The right item, in the wrong place: someone else's intent already
        // moved it. Count the loser; act on nothing — the CSE parent IS the
        // claim, and Stage 6 wants the measured frequency. Only the host counts:
        // it is the only machine where the parent is authoritative.
        if (report_contention)
            xrr_note_possession_contended(channel, item_id, se->s_name.c_str(),
                                          cont_id, se->ID_Parent);
        return fail(XrrItemResolve::Contended);
    }

    CObject* obj = Level().Objects.net_Find(item_id);
    if (!obj || obj->getDestroy()) return fail(XrrItemResolve::Dead);
    return item_id;
}

void xrr_apply_container_take(u8 kind, u16 local_cont_id,
                              const xr_vector<std::pair<u16, xr_string>>& items,
                              u16 taker_avatar_id, u32 sender_conn)
{
    XrrNetManager* net = XrrNetManager::get();
    if (!net || !net->is_host())
        return;

    CObject* cont_obj = Level().Objects.net_Find(local_cont_id);
    if (!cont_obj)
    {
        Msg("[xrRazom] container_take: container not found id=%u", local_cont_id);
        return;
    }

    const bool can_move = taker_avatar_id != u16(-1);
    u32 moved = 0, contended = 0, refused = 0, divergent = 0;

    for (const auto& entry : items)
    {
        // Resolve the id the sender named, inside the container it named.
        // Wave 4: the wire id IS the entity.
        XrrItemResolve cause = XrrItemResolve::Resolved;
        const u16 id = container_item_by_id(local_cont_id, entry.first,
                                            entry.second.c_str(), "container-take",
                                            /*report_contention=*/true, &cause);
        if (id != u16(-1))
        {
            // Possession change. The ownership seam states ITEM_MOVE to
            // EVERYONE — dest-self for the taker (4a), which under routing is
            // its only confirmation: the sender predicted NOTHING, so a
            // failure here must REFUSE, never destroy. (The old degrade,
            // container_release_item, existed to match an optimistic local
            // take that no longer happens — destroying now would lose the
            // item for every machine.)
            if (can_move && xrr_transfer_item(id, taker_avatar_id, nullptr, nullptr))
            {
                ++moved;
                continue;
            }
            ++refused;
            Msg("![xrRazom][possess] container-take: %s(%u) -> avatar %u REFUSED (%s) "
                "— nothing moved anywhere", entry.second.c_str(), id, taker_avatar_id,
                can_move ? "transfer failed" : "avatar not materialised");
            continue;
        }
        if (cause == XrrItemResolve::Contended)
        {
            ++contended;   // counted by container_item_by_id; no corrective (§4.4a)
            continue;
        }
        ++divergent;       // NoEntity / Collision / Dead — the sender's view is wrong
    }

    // §4.4a, demoted-not-deleted: divergence is the detector. Under a
    // reliable, ordered fact stream a peer should never name an id that
    // resolves to nothing — re-sync its view once per batch, loudly.
    // Contention gets NO corrective: the winning move's fact already reached
    // the loser, and its view never changed.
    if (divergent && sender_conn)
    {
        Msg("![xrRazom][possess] container-take: %u divergent id(s) in cont %u — "
            "corrective snapshot", divergent, local_cont_id);
        xrr_schedule_deferred_box_send(static_cast<HSteamNetConnection>(sender_conn),
                                       local_cont_id, false, kind, false);
    }
    if (items.size() > 1 || contended || refused || divergent)
        Msg("[xrRazom][possess] container-take batch: cont=%u moved=%u contended=%u "
            "refused=%u divergent=%u", local_cont_id, moved, contended, refused,
            divergent);
    xrr_schedule_container_refresh(local_cont_id);
}

void xrr_apply_container_put(u8 kind, u16 local_cont_id,
                             const XrrItemSnapshot& snap,
                             u16 taker_avatar_id, u32 sender_conn)
{
    // 5d: host-only. Peers learn about container moves from the fact channel
    // (ITEM_MOVE / ITEM_SPAWN / ITEM_REMOVE); the host→peer relay is retired.
    XrrNetManager* net = XrrNetManager::get();
    if (!net || !net->is_host())
        return;

    CObject* cont_obj = Level().Objects.net_Find(local_cont_id);
    if (!cont_obj)
    {
        Msg("[xrRazom] apply_container_put: container not found id=%u", local_cont_id);
        return;
    }

    // The sender's avatar may not have materialised yet (CLIENT_READY sent,
    // avatar pending): the intent is still id-resolved and honoured, it just
    // degrades to the pre-Stage-3 destroy / spawn.
    const bool can_move = taker_avatar_id != u16(-1);

    CGameObject* go = smart_cast<CGameObject*>(cont_obj);
    Fvector pos  = cont_obj->Position();
    u32     lvid = go ? go->ai_location().level_vertex_id() : 0;
    u16     gvid = go ? go->ai_location().game_vertex_id() : 0;

    {
        // Dedupe: a duplicate PUT intent for an id already in this container
        // must not reach arm 2 — the promote would find the lease consumed and
        // the id taken, and fresh-mint an identity-less copy. Presence +
        // section + parent make it the same item: refresh, don't spawn.
        if (snap.item_id != u16(-1))
            if (CSE_Abstract* held = xrr_server_entity(snap.item_id))
                if (held->ID_Parent == local_cont_id
                    && xr_strcmp(held->s_name.c_str(), snap.section.c_str()) == 0)
                {
                    xrr_defer_item_props(snap.item_id, snap, local_cont_id);
                    return;
                }

        if (can_move && snap.item_id != u16(-1))
        {
            // Arm 1: the avatar holds the entity (join gear, a ground pickup, a
            // previous container take) → transfer it into the container with the
            // mandatory §4.5 refresh. Mark the id BEFORE the move: the
            // GE_TRADE_BUY lands in CInventoryBox::OnEvent → xrr_on_box_item_added
            // (InventoryBox.cpp:45), and the ownership seam already states this
            // move as ITEM_MOVE (5d) — the arrived hook / full-contents push
            // would be a second claimant on the same fact.
            if (xrr_avatar_holds_item(taker_avatar_id, snap.item_id, snap.section.c_str()))
            {
                s_suppressed_items[snap.item_id] = Device.dwTimeGlobal;
                if (xrr_transfer_item(snap.item_id, local_cont_id, nullptr, &snap,
                                      u32(-1), u16(-1), sender_conn))
                    return;
                Msg("![xrRazom][possess] container-put: %s(%u) avatar %u -> container %u FAILED "
                    "— falling back to a fresh spawn", snap.section.c_str(), snap.item_id,
                    taker_avatar_id, local_cont_id);
                s_suppressed_items.erase(snap.item_id);
            }
            else
            {
                // Arm 2: no entity behind the id — the peer minted this item
                // itself from its lease pool (bolt, craft, unload spill). Promote
                // the reservation into a real entity, parented to the container.
                CSE_Abstract* se = xrr_promote_leased_id(snap.item_id, snap, pos, lvid, gvid,
                                                         local_cont_id);
                if (se)
                {
                    xrr_defer_item_props(se->ID, snap, local_cont_id);
                    s_suppressed_items[se->ID] = Device.dwTimeGlobal;
                    return;
                }
                Msg("![xrRazom][possess] container-put: promote of id %u (%s) FAILED — "
                    "falling back to a fresh spawn", snap.item_id, snap.section.c_str());
            }
        }

        CALifeSimulator* alife = const_cast<CALifeSimulator*>(ai().get_alife());
        // Host fallback: adopt the id the snapshot names so the sender's copy
        // shares identity; a failed probe keeps the old fresh-mint,
        // identity-less (xrr_adopt_host_id logs it). The creation seam
        // announces the spawn as ITEM_SPAWN(parent = container) — on the
        // sender it lands on an entity already parented there and no-ops.
        const u16 adopt = xrr_adopt_host_id(snap.item_id, snap.section.c_str());
        CSE_Abstract* se = xrr_spawn_item_with_snapshot(alife, snap, pos, lvid, gvid,
                                                        local_cont_id, adopt);
        if (se)
        {
            xrr_defer_item_props(se->ID, snap, local_cont_id);
            // Mark it so the GE_OWNERSHIP_TAKE that fires when it materializes
            // doesn't trigger a redundant full-contents push.
            s_suppressed_items[se->ID] = Device.dwTimeGlobal;
        }
    }
}

// ── Container addon detach (CONTAINER_DELTA action 2) ───────────────────────

void xrr_send_container_detach_addon(u16 cont_local_id, u16 wpn_local_id, u8 typ)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_session_active() || mgr->is_host())
        return;

    CObject* cont_obj = Level().Objects.net_Find(cont_local_id);
    const u8 kind = cont_obj ? classify_container(cont_obj) : u8(0xFF);
    if (kind == 0xFF)
    {
        Msg("[xrRazom] container_detach: id=%u is not a container", cont_local_id);
        return;
    }

    CObject* wpn_obj = Level().Objects.net_Find(wpn_local_id);
    CInventoryItem* itm = wpn_obj ? smart_cast<CInventoryItem*>(wpn_obj) : nullptr;
    if (!itm)
        return;

    // Multiclick guard: drop repeats on an object already on its way out.
    if (wpn_obj->getDestroy())
        return;

    // Same local→host container-id mapping as xrr_notify_container_move.
    u32 host_id = cont_local_id;
    if (kind == 1)
    {
        const u32 hid = mgr->mirrors().host_id_including_dead(cont_local_id);
        if (hid != 0) host_id = hid;
    }
    else
    {
        const u32 hid = XrrPdaSync::stash_host_id(cont_local_id);
        if (hid != 0) host_id = hid;
    }

    XrrWriter w;
    w.w_u8(XRR_INTENT_DETACH_ADDON);
    w.w_u8(kind);
    w.w_u32(host_id);
    w.w_u8(typ);
    XrrItemSnapshot::from_item(itm).write(w);
    mgr->send_up_or_fanout(XrrMsgType::ITEM_INTENT, w.buf);

    // NO optimistic local removal (stage 5c). It existed because the only
    // answer a detach ever got back was a whole-container re-send: destroy the
    // weapon now, and "if the host fails to match, its corrective contents send
    // restores it". The host now answers per item — ITEM_STATE(ADDON_STATE) for
    // an in-place detach (§3.4: the weapon is mutated and KEEPS its id) and
    // ITEM_REMOVE(old) + ITEM_SPAWN(clone) for a section swap — so destroying
    // the weapon here is destroying the very entity the answer is about.
    // Measured in the 5c gate: two detaches in a row on one weapon, the second
    // one in-place, left the detaching peer with no gun at all while the host
    // and the other peer both had it (`peer-destroy … cause=xrr-release`).
    // A take of the pre-answer weapon is no longer a dupe risk either: the
    // take resolves BY ID, and the id either survives (in-place) or is
    // explicitly removed (swap).
    xrr_schedule_container_refresh(cont_local_id);
}

void xrr_host_container_detach_addon(lua_State* L, HSteamNetConnection sender,
                                     u8 kind, u16 cont_id,
                                     u8 typ, const XrrItemSnapshot& snap)
{
    CObject* cont_obj = Level().Objects.net_Find(cont_id);
    if (!cont_obj)
    {
        Msg("[xrRazom] container_detach: container not found id=%u", cont_id);
        return;
    }

    // The peer mutates nothing locally (5c removed the optimistic release), so
    // a resolve failure follows the §4.4a split: contention — the weapon
    // moved under another intent — gets NOTHING (the mover's fact converges
    // the peer); a genuinely unresolvable id is divergence and earns the
    // corrective snapshot, deferred so a duplicate request arriving right
    // behind a successful one serializes the settled post-detach box.
    //
    // Stage 3: the id resolves the weapon exactly (two identical scoped rifles
    // in one stash were the tolerance matcher's failure class).
    XrrItemResolve cause = XrrItemResolve::Resolved;
    const u16 wpn_id = container_item_by_id(cont_id, snap.item_id, snap.section.c_str(),
                                            "container-detach",
                                            /*report_contention=*/true, &cause);
    static const char* const typ_names[] = { "scope", "sil", "gl" };

    if (wpn_id == u16(-1) || typ > 2)
    {
        if (cause == XrrItemResolve::Contended && typ <= 2)
        {
            Msg("[xrRazom] container_detach: [%s] id=%u already moved — contention, "
                "no corrective", snap.section.c_str(), snap.item_id);
            return;
        }
        Msg("![xrRazom] container_detach: no match for [%s] typ=%u in id=%u — divergence, "
            "corrective send", snap.section.c_str(), typ, cont_id);
        xrr_schedule_deferred_box_send(sender, cont_id, false, kind, false);
        return;
    }

    lua_pushnumber(L, wpn_id);
    lua_pushstring(L, typ_names[typ]);
    if (!xrr_lua_call_safe(L, "xrr_host_on_container_detach", 2))
    {
        Msg("[xrRazom] container_detach: xrr_host_on_container_detach missing/failed");
        xrr_schedule_deferred_box_send(sender, cont_id, false, kind, false);
        return;
    }

    // Stage 5c — the detach is told as facts, not as a box re-send (§3.4):
    //   in-place detach (silencer / GL / ordinary scope): the weapon is mutated
    //     and keeps its id → ITEM_STATE(ADDON_STATE) here, and the one new addon
    //     entity rides the creation seam into the container;
    //   section swap (menu_scope): a weapon CLONE at a new id + the addon, both
    //     from the creation seam.
    // KNOWN RESIDUAL, deliberately left to 5d (plan §7.10): the swap's destroy
    // of the OLD weapon emits nothing — the destroy hook stays silent for
    // container-parented items — so a third machine keeps the pre-swap weapon
    // until it next opens the container. The requesting peer is unaffected (it
    // released its copy optimistically before asking).
    xrr_broadcast_item_state(wpn_id, INV_F_ADDON_STATE | INV_F_CONDITION);

    // The deferred corpse broadcast is NOT part of the box-push debounce family
    // stage 5c retires, and it is what still covers the swap-destroy on a
    // corpse — left exactly as it was until 5d gives that destroy its own
    // ITEM_REMOVE.
    if (kind != 0)
        xrr_schedule_corpse_broadcast(cont_id);

    // The HOST's own open container UI: peers refresh through reconcile, but
    // this mutation never crossed the host's UI — without this the host keeps
    // showing the stale scoped weapon (dead icon) until reopen. Same refresh
    // the host already gets when a peer takes an item (handle_container_delta).
    xrr_schedule_container_refresh(cont_id);
}

// ── Container weapon unload (CONTAINER_DELTA action 3) ──────────────────────

void xrr_send_container_unload(u16 cont_local_id, u16 wpn_local_id)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_session_active() || mgr->is_host())
        return;

    CObject* cont_obj = Level().Objects.net_Find(cont_local_id);
    const u8 kind = cont_obj ? classify_container(cont_obj) : u8(0xFF);
    if (kind == 0xFF)
    {
        Msg("[xrRazom] container_unload: id=%u is not a container", cont_local_id);
        return;
    }

    CObject* wpn_obj = Level().Objects.net_Find(wpn_local_id);
    CInventoryItem*   itm = wpn_obj ? smart_cast<CInventoryItem*>(wpn_obj) : nullptr;
    CWeaponMagazined* wm  = wpn_obj ? smart_cast<CWeaponMagazined*>(wpn_obj) : nullptr;
    if (!itm || !wm)
        return;
    if (wpn_obj->getDestroy())
        return;
    if (wm->GetAmmoElapsed() <= 0)
        return;   // already empty — nothing to forward

    // Same local→host container-id mapping as the detach path.
    u32 host_id = cont_local_id;
    if (kind == 1)
    {
        const u32 hid = mgr->mirrors().host_id_including_dead(cont_local_id);
        if (hid != 0) host_id = hid;
    }
    else
    {
        const u32 hid = XrrPdaSync::stash_host_id(cont_local_id);
        if (hid != 0) host_id = hid;
    }

    XrrWriter w;
    w.w_u8(XRR_INTENT_UNLOAD);
    w.w_u8(kind);
    w.w_u32(host_id);
    XrrItemSnapshot::from_item(itm).write(w);   // pre-unload snapshot for matching
    mgr->send_up_or_fanout(XrrMsgType::ITEM_INTENT, w.buf);

    // NO optimistic local unload (4b — the last predicted container mutation).
    // The host runs the authoritative unload; the emptied magazine arrives as
    // ITEM_STATE (whose apply refreshes the open panel) and the spilled ammo
    // as creation facts. The old local clear existed for the whole-container
    // re-send era and was exactly the state a refused intent had to snap back.
}

// Engine-bridge hook, defined further down with the other container hooks.
void xrr_on_weapon_magazine_unloaded(CGameObject* wpn);

void xrr_host_container_unload(HSteamNetConnection sender, u8 kind, u16 cont_id,
                               const XrrItemSnapshot& snap)
{
    CObject* cont_obj = Level().Objects.net_Find(cont_id);
    if (!cont_obj)
    {
        Msg("[xrRazom] container_unload: container not found id=%u", cont_id);
        return;
    }

    // Id only (see the detach path). The peer mutates nothing locally (4b), so
    // an unresolved unload follows the §4.4a split: contention → nothing,
    // divergence → corrective + loud.
    XrrItemResolve cause = XrrItemResolve::Resolved;
    const u16 wpn_id = container_item_by_id(cont_id, snap.item_id, snap.section.c_str(),
                                            "container-unload",
                                            /*report_contention=*/true, &cause);
    CObject* wpn_obj = (wpn_id != u16(-1)) ? Level().Objects.net_Find(wpn_id) : nullptr;
    CWeaponMagazined* wm = wpn_obj ? smart_cast<CWeaponMagazined*>(wpn_obj) : nullptr;
    if (!wm)
    {
        if (wpn_id == u16(-1) && cause == XrrItemResolve::Contended)
        {
            Msg("[xrRazom] container_unload: [%s] id=%u already moved — contention, "
                "no corrective", snap.section.c_str(), snap.item_id);
            return;
        }
        Msg("![xrRazom] container_unload: no match for [%s] in id=%u — divergence, "
            "corrective send", snap.section.c_str(), cont_id);
        xrr_schedule_deferred_box_send(sender, cont_id, false, kind, false);
        return;
    }

    Msg("[xrRazom] container_unload: [%s] id=%u ammo=%d in cont=%u",
        snap.section.c_str(), wpn_id, wm->GetAmmoElapsed(), cont_id);
    wm->UnloadMagazine(true);   // ammo lands in the container

    // Same seam as a host-UI unload — stage 5c: ITEM_STATE for the emptied
    // weapon and for every ammo item in the container (the spilled rounds
    // either created a new box, which rides the creation seam, or MERGED into
    // an existing one, which fires no engine event at all and is exactly what
    // the whole-container push used to cover).
    xrr_on_weapon_magazine_unloaded(wm);

    // Refresh the host's own open container UI (same as the detach path).
    xrr_schedule_container_refresh(cont_id);
}

// ── Container-item disassembly (4c, §5/B) — see the header ──────────────────

void xrr_send_container_disassemble(u16 cont_local_id, u16 item_local_id,
                                    pcstr tool_section)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_session_active() || mgr->is_host())
        return;

    CObject* cont_obj = Level().Objects.net_Find(cont_local_id);
    const u8 kind = cont_obj ? classify_container(cont_obj) : u8(0xFF);
    if (kind == 0xFF)
    {
        Msg("[xrRazom] container_disassemble: id=%u is not a container", cont_local_id);
        return;
    }

    CObject* item_obj = Level().Objects.net_Find(item_local_id);
    CInventoryItem* itm = item_obj ? smart_cast<CInventoryItem*>(item_obj) : nullptr;
    if (!itm || item_obj->getDestroy())
        return;
    if (xrr_intent_inflight(item_local_id))
        return;   // answer pending (a take, or a previous disassemble) — swallow

    XrrWriter w;
    w.w_u8(XRR_INTENT_DISASSEMBLE);
    w.w_u8(kind);
    w.w_u32(container_host_id(kind, cont_local_id));
    w.w_u16(item_local_id);
    w.w_str(itm->object().cNameSect().c_str());
    w.w_str(tool_section ? tool_section : "");
    mgr->send_up_or_fanout(XrrMsgType::ITEM_INTENT, w.buf);

    xrr_intent_mark_inflight(item_local_id);
    Msg("[xrRazom][route] DISASSEMBLE intent: %s(%u) in cont=%u tool=%s",
        itm->object().cNameSect().c_str(), item_local_id, cont_local_id,
        tool_section ? tool_section : "<none>");
}

void xrr_host_container_disassemble(lua_State* L, HSteamNetConnection sender,
                                    u8 kind, u16 cont_id, u16 item_id,
                                    pcstr section, pcstr tool_section,
                                    u16 avatar_id)
{
    CObject* cont_obj = Level().Objects.net_Find(cont_id);
    if (!cont_obj)
    {
        Msg("[xrRazom] container_disassemble: container not found id=%u", cont_id);
        return;
    }

    // The peer mutated only its OWN tool (deliberately optimistic — §5/B), so
    // a resolve failure follows the §4.4a split: contention → nothing (the
    // mover's fact converges the peer; it lost one tool-use), divergence →
    // corrective + loud.
    XrrItemResolve cause = XrrItemResolve::Resolved;
    const u16 obj_id = container_item_by_id(cont_id, item_id, section,
                                            "container-disassemble",
                                            /*report_contention=*/true, &cause);
    if (obj_id == u16(-1))
    {
        if (cause == XrrItemResolve::Contended)
        {
            Msg("[xrRazom] container_disassemble: [%s] id=%u already moved — contention, "
                "no corrective (the sender spent a tool use)", section, item_id);
            return;
        }
        Msg("![xrRazom] container_disassemble: no match for [%s] id=%u in cont=%u — "
            "divergence, corrective send", section, item_id, cont_id);
        xrr_schedule_deferred_box_send(sender, cont_id, false, kind, false);
        return;
    }

    // The Lua executor bypasses func_disassembly (its Alt-warning gate would
    // silently veto a remote request on the HOST's own MCM), resolves the tool
    // in the avatar and suppresses the host-side news / fx / statistic.
    lua_pushnumber(L, obj_id);
    lua_pushstring(L, tool_section ? tool_section : "");
    lua_pushnumber(L, avatar_id);
    if (!xrr_lua_call_safe(L, "xrr_host_on_container_disassemble", 3))
    {
        Msg("![xrRazom] container_disassemble: xrr_host_on_container_disassemble "
            "missing/failed — corrective send");
        xrr_schedule_deferred_box_send(sender, cont_id, false, kind, false);
        return;
    }

    // Parts spawn into the container on vanilla's part timer — which the Lua
    // executor's is_animations_on wrap forces to delay 0 for remote runs (the
    // 3 s existed to sync with the acting machine's animation, which plays on
    // the PEER) — and ride the creation facts; the item's release states
    // ITEM_REMOVE. 1000 ms covers the zero-delay time event + materialisation
    // with margin (run 2 taught that a refresh firing before the parts exist
    // makes the host reopen the panel).
    xrr_schedule_container_refresh(cont_id, 1000);
}

// ── Deferred corpse broadcast (host-side) ───────────────────────────────────
// After xrr_ensure_corpse_loot spawns items via alife():create(), we need a
// server update tick for them to materialize before broadcasting to all peers.

struct DeferredCorpseBroadcast
{
    u16 npc_id;
    u32 deadline;
};

static xr_vector<DeferredCorpseBroadcast> s_deferred_corpse_broadcasts;

void xrr_schedule_corpse_broadcast(u16 npc_id)
{
    for (const auto& e : s_deferred_corpse_broadcasts)
        if (e.npc_id == npc_id) return;
    s_deferred_corpse_broadcasts.push_back({npc_id, Device.dwTimeGlobal + CORPSE_SEND_DELAY_MS});
}

void xrr_tick_deferred_corpse_broadcast()
{
    if (s_deferred_corpse_broadcasts.empty()) return;
    const u32 now = Device.dwTimeGlobal;

    for (auto it = s_deferred_corpse_broadcasts.begin(); it != s_deferred_corpse_broadcasts.end(); )
    {
        if (now >= it->deadline)
        {
            xrr_broadcast_container_snapshot(it->npc_id, XrrSnapKind::Corpse);
            it = s_deferred_corpse_broadcasts.erase(it);
        }
        else
            ++it;
    }
}

// ── Synced-container tracking (peer-side) ───────────────────────────────────
// TTL debounce, not a permanent latch: a permanent flag turned any missed
// update (delta/push arriving while the peer's box was offline) into permanent
// divergence — the open-time re-request, the only self-heal, stayed blocked
// for the rest of the level. Now "synced" only suppresses re-requests briefly
// after a solicited reply (rapid reopen spam); every later open re-pulls the
// host's authoritative contents.
static constexpr u32 CONTAINER_SYNC_TTL_MS = 5000;
static xr_map<u16, u32> s_synced_containers;   // wire id → solicited-reply time

// Stage 5c deleted the whole box-push debounce family (s_box_push_dirty /
// s_box_loot_activity / s_recent_detach_boxes and their tick). Every one of
// those knobs existed for one reason: the only way to tell a peer that
// something inside a container changed was to re-send the entire container, so
// the send had to be debounced against attach bursts, deferred around in-flight
// takes, and force-shortened around a detach round-trip. With ITEM_STATE and
// the creation seams the host states the change itself, and there is nothing
// left to schedule (§2.6, "dies with ITEM_STATE").

void xrr_mark_container_synced(u16 box_id)    { s_synced_containers[box_id] = Device.dwTimeGlobal; }
bool xrr_is_container_synced(u16 box_id)
{
    auto it = s_synced_containers.find(box_id);
    if (it == s_synced_containers.end()) return false;
    if (Device.dwTimeGlobal - it->second < CONTAINER_SYNC_TTL_MS) return true;
    s_synced_containers.erase(it);
    return false;
}
void xrr_clear_synced_containers()            { s_synced_containers.clear(); s_deferred_box_sends.clear(); s_deferred_corpse_broadcasts.clear(); s_pending_box_loot.clear(); s_snapshot_chunks.clear(); }

// ── Outbound sends ──────────────────────────────────────────────────────────

// Engine-bridge (CUIGameSP::StartCarBody): self-gating peer-side wrapper so
// the UI file carries no session logic. Keeps the corpse diagnostic that used
// to live inline at the call site.
void xrr_request_container_open(u16 container_local_id, bool is_corpse)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_session_active() || mgr->is_host()) return;

    if (is_corpse)
    {
        CObject* obj = g_pGameLevel ? Level().Objects.net_Find(container_local_id) : nullptr;
        CEntityAlive* ea = obj ? smart_cast<CEntityAlive*>(obj) : nullptr;
        Msg("[xrRazom] StartCarBody(corpse): other_id=%u alive=%d",
            container_local_id, ea ? (ea->g_Alive() ? 1 : 0) : -1);
    }

    xrr_request_container_contents(container_local_id, is_corpse ? 1 : 0);
}

void xrr_request_container_contents(u16 id, u8 kind)
{
    Msg("[xrRazom] request_container_contents ENTER: id=%u kind=%u", id, kind);

    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr) return;

    u16 wire_id = id;

    if (kind == 1 && !mgr->is_host())
    {
        const u32 hid = mgr->mirrors().host_id_including_dead(id);
        if (hid != 0)
            wire_id = static_cast<u16>(hid);
    }

    if (kind == 0 && !mgr->is_host())
    {
        const u32 hid = XrrPdaSync::stash_host_id(id);
        if (hid != 0)
            wire_id = static_cast<u16>(hid);
    }

    if (xrr_is_container_synced(wire_id))
    {
        Msg("[xrRazom] request_container_contents: BLOCKED by synced flag id=%u wire_id=%u kind=%u",
            id, wire_id, kind);
        return;
    }

    Msg("[xrRazom] request_container_contents: sending id=%u wire_id=%u kind=%u",
        id, wire_id, kind);
    XrrWriter w;
    w.w_u8(kind);
    w.w_u32(wire_id);
    mgr->send_to_host_reliable(XrrMsgType::CONTAINER_OPEN, w.buf);

    // Start the TTL at request time, not only on the reply: a single open can
    // reach this through both the engine StartCarBody hook and the Lua
    // physic_object_on_use seam (narrow ui_inventory no-op window) — the second
    // call must not send a duplicate request. The solicited reply refreshes it.
    xrr_mark_container_synced(wire_id);
}

void xrr_send_container_snapshot(HSteamNetConnection peer_conn, XrrSnapKind kind,
                                 u16 id, u8 flags, bool npc_full_list)
{
    if (!g_pGameLevel) return;
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host()) return;

    CObject* obj = Level().Objects.net_Find(id);
    if (!obj)
    {
        Msg("![xrRazom] send_container_snapshot: object not found id=%u kind=%u",
            id, static_cast<u8>(kind));
        return;
    }

    // Per-kind cast + header extras, resolved before any chunk is written.
    CInventoryBox*   box   = nullptr;
    CInventoryOwner* owner = nullptr;
    if (kind == XrrSnapKind::Box)
    {
        box = smart_cast<CInventoryBox*>(obj);
        if (!box)
        {
            Msg("![xrRazom] send_container_snapshot: not a box id=%u", id);
            return;
        }
        // Treasure bit derived here (not caller-passed) so every send path —
        // solicited response, join sweep, content push — carries it; the join
        // sweep dropping it was why a peer's stash take never fired "Stash
        // found" on the host.
        luabind::functor<bool> fn;
        if (ai().script_engine().functor("xrr_is_treasure_box", fn))
            if (fn(id))
                flags |= XRR_SNAP_TREASURE;
    }
    else
    {
        owner = smart_cast<CInventoryOwner*>(obj);
        if (!owner)
        {
            Msg("![xrRazom] send_container_snapshot: not an inventory owner id=%u", id);
            return;
        }
    }

    u32       sync_uid = 0;
    xr_string cfg;
    if (kind == XrrSnapKind::Npc)
    {
        // Ruck scope IS the trade-stock channel — stamp it on the wire so the
        // peer applies the stock receive semantics (see XRR_SNAP_STOCK).
        if (!npc_full_list)
            flags |= XRR_SNAP_STOCK;

        // Both keys ride the header: the uid resolves mirrors (never-recycled,
        // the deferred queue's safety key), the entity id resolves static
        // all.spawn traders. Mints on first use — stable for this entity.
        sync_uid = xrr_uid_for_host_id(id);

        // The trader's live trade cfg path (items\trade\*.ltx, proto 50) —
        // fetched for the trade-stock scope only; the join full-list sweep
        // covers every stalker, whose mirrors keep their local fallback (same
        // as the retired ALIFE_NPC_INVENTORY channel).
        if (!npc_full_list)
            if (lua_State* L = mgr->lua_state())
            {
                lua_getglobal(L, "xrr_get_trader_cfg");
                if (lua_isfunction(L, -1))
                {
                    lua_pushnumber(L, id);
                    if (xrr_lua_pcall(L, 1, 1, "xrr_get_trader_cfg"))
                    {
                        if (lua_isstring(L, -1))
                            cfg = lua_tostring(L, -1);
                        lua_pop(L, 1);
                    }
                }
                else
                    lua_pop(L, 1);
            }
    }

    XrrWriter w;
    u16 chunk_count = 0;
    u32 total = 0;
    u32 chunks = 0;
    size_t flags_pos = 0, count_pos = 0;

    auto begin_chunk = [&]() {
        w.buf.clear();
        w.w_u8(static_cast<u8>(kind));
        flags_pos = w.buf.size();
        w.w_u8(static_cast<u8>(flags & ~XRR_SNAP_FINAL));
        w.w_u32(id);
        if (kind == XrrSnapKind::Npc)
            w.w_u32(sync_uid);
        count_pos = w.buf.size();
        w.w_u16(0);              // count placeholder
        chunk_count = 0;
    };
    auto flush_chunk = [&](bool last) {
        if (last)
            w.buf[flags_pos] |= XRR_SNAP_FINAL;
        memcpy(&w.buf[count_pos], &chunk_count, sizeof(u16));
        mgr->send_rpc_to_conn(peer_conn, XrrMsgType::CONTAINER_SNAPSHOT, w.buf);
        ++chunks;
    };
    auto emit_snapshot = [&](const XrrItemSnapshot& snap) {
        if (w.buf.size() > XRR_BULK_CHUNK_BYTES - 256)
        {
            flush_chunk(false);
            begin_chunk();
        }
        snap.write(w);
        ++chunk_count;
        ++total;
    };

    begin_chunk();

    if (kind == XrrSnapKind::Box)
    {
        for (u16 item_id : box->m_items)
        {
            CObject* itm_obj = Level().Objects.net_Find(item_id);
            CInventoryItem* itm = itm_obj ? smart_cast<CInventoryItem*>(itm_obj) : nullptr;
            // from_item(nullptr) writes a default snapshot (empty section);
            // peer's chunk parse skips empty-section slots.
            emit_snapshot(XrrItemSnapshot::from_item(itm));
        }
        flush_chunk(true);
    }
    else if (kind == XrrSnapKind::Corpse)
    {
        for (PIItem item : owner->inventory().m_all)
        {
            if (!item || item->IsInvalid()) continue;
            emit_snapshot(XrrItemSnapshot::from_item(item));
        }
        w.w_u32(static_cast<u32>(owner->get_money()));   // owner tail, final chunk only
        flush_chunk(true);
    }
    else // Npc
    {
        // RUCK for trade stock — the trade UI lists exactly the trader's ruck;
        // slotted (equipped/personal) items are not tradeable and the mirror's
        // equipped weapon is owned by the mirror-weapon stream. m_all only for
        // the join sweep, where the mirror spawns empty (see the header note).
        const TIItemContainer& list = npc_full_list ? owner->inventory().m_all
                                                    : owner->inventory().m_ruck;
        for (PIItem item : list)
        {
            if (!item || item->IsInvalid()) continue;
            emit_snapshot(XrrItemSnapshot::from_item(item));
        }
        w.w_u32(static_cast<u32>(owner->get_money()));   // owner tail, final chunk only
        w.w_str(cfg.c_str());
        flush_chunk(true);

        // Remember who holds a mirror of this trader's STOCK: a restock
        // replaces it wholesale and has to reach exactly these peers
        // (xrr_tick_restock_diffs). Trade-stock scope only — the join
        // full-list sweep never registered recipients on the old channel
        // either, and a restock only ever fires for traders being traded with.
        if (!npc_full_list)
            xrr_trade_note_stock_recipient(id, peer_conn);
    }

    Msg("[xrRazom] send_container_snapshot: id=%u kind=%u flags=0x%02X items=%u chunks=%u",
        id, static_cast<u8>(kind), flags, total, chunks);
}

void xrr_broadcast_container_snapshot(u16 id, XrrSnapKind kind)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host()) return;
    XrrPlayerManager* pm = mgr->get_player_manager();
    if (!pm || pm->peers().empty()) return;

    // is_ready gate: a peer that has not yet run sync_join_all is mid-handshake.
    // Its STATIC_LIVE_SET has not landed, so the ghost statics it built locally
    // still occupy the ids these contents name, and every one of them refuses to
    // adopt. With two peers the host serialises the joins ~700 ms apart, and a
    // broadcast firing in that gap reaches the peer whose join has not started —
    // the 2026-07-27 multi-peer session took 32 refusals that way and tripped
    // WORLD-BUILD DIVERGENT on a world that was in fact identical.
    // Skipping costs nothing: XrrJoinSync::containers re-sends the authoritative
    // snapshot to that peer later in its own bundle, ordered after
    // static_live_set on the same reliable stream. Same contract the squad and
    // AI broadcasts already follow.
    u32 sent = 0, skipped = 0;
    for (const auto& p : pm->peers())
    {
        if (!pm->is_ready(p.netid)) { ++skipped; continue; }
        xrr_send_container_snapshot(p.conn, kind, id);
        ++sent;
    }
    Msg("[xrRazom] broadcast_container_snapshot: id=%u kind=%u peers=%u skipped_joining=%u",
        id, static_cast<u8>(kind), sent, skipped);
}

// ── Host-side container ARRIVAL hooks (stage 5c, §3.3) ──────────────────────
// These used to report box DIRTINESS — "something changed in here, re-send the
// whole thing" — while throwing away the item identity the engine handed them.
// Now they report the arrival itself: the identity was always available.

void xrr_on_box_item_added(u16 box_id, u16 item_id)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host() || !mgr->is_session_active()) return;

    // SURVIVES, inverted (§2.6): this guard is not channel arbitration, it
    // guards ONE engine event reachable by two code paths on this machine. The
    // container PUT arm both performs the transfer/spawn AND receives this
    // hook; without it every host-side box arrival is announced twice.
    if (xrr_is_container_transfer(item_id)) return;

    // Arena gear boxes are per-actor local — never told to peers at all.
    if (xrr_is_arena_gear_box(box_id)) return;

    xrr_on_container_item_arrived(box_id, item_id);
}

// The hook corpses never had (§3.3). CAI_Stalker::OnEvent GE_OWNERSHIP_TAKE is
// the box hook's exact twin; its absence is why xrr_on_weapon_magazine_unloaded
// had to be hand-written as a seam. Corpses only: a LIVE stalker's inventory is
// its own channel's business (CONTAINER_SNAPSHOT kind=Npc), and per-item facts for
// every NPC pickup in the world would be noise no mirror can use.
void xrr_on_npc_item_added(u16 npc_id, u16 item_id)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host() || !mgr->is_session_active()) return;
    if (!g_pGameLevel) return;

    CObject* owner = Level().Objects.net_Find(npc_id);
    if (!owner || classify_container(owner) != 1) return;   // corpses only

    if (xrr_is_container_transfer(item_id)) return;         // same guard as the box

    xrr_on_container_item_arrived(npc_id, item_id);
}

// Engine hook: the host unloaded a weapon via the UI (CScriptGameObject::
// [Force]UnloadMagazine), or the host executed a peer's unload request. When
// the weapon sits in a box/corpse the rounds either become a NEW ammo box (the
// creation seam announces it) or MERGE into an existing one — which fires no
// engine event whatsoever, and was the reason this seam had to exist. So:
// ITEM_STATE for the emptied weapon, and ITEM_STATE(COUNT) for every ammo item
// in the container, which covers the merge without having to guess which box
// absorbed the rounds. Containers hold a handful of items; this is a rare event.
void xrr_on_weapon_magazine_unloaded(CGameObject* wpn)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host() || !mgr->is_session_active() || !wpn) return;

    CObject* parent = wpn->H_Parent();
    if (!parent) return;
    const u8 kind = classify_container(parent);
    if (kind == 0xFF) return;   // actor / live NPC / not a container
    const u16 cont_id = static_cast<u16>(parent->ID());
    if (kind == 0 && xrr_is_arena_gear_box(cont_id)) return;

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

