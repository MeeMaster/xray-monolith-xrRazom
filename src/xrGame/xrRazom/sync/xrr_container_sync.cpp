#include "stdafx.h"
#include "pch_script.h"
#include "xrr_container_sync.h"
#include "xrr_entity_release.h"
#include "xrr_item_snapshot.h"
#include "xrr_mirror_map.h"     // adopt-by-id + fallback record (Wave 2 Stage 3)
#include "xrr_possession.h"     // transfer / promote / contention telemetry
#include "xrr_pda_sync.h"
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

// ── Pending-release guard (host-side container delta) ────────────────────────
// xrr_apply_container_delta matches a box/corpse item by section + condition and
// queues an async GE_DESTROY. The server frees the CSE synchronously but the
// client CObject + the box's m_items entry linger until the engine processes the
// destroy a frame later. A rapid same-section burst ("Take All" on a stash of
// duplicates) then re-selects the same physical object — CObject present, CSE
// gone — and tears it down again via the orphan path, crashing when the stale
// GE_OWNERSHIP_REJECT reaches the box (InventoryBox.cpp:70). We mark each
// selected id here and skip it in the find loop for a window covering the async
// destroy, so the burst selects distinct objects. We must NOT touch m_items
// directly — the server's Process_event_destroy emits the box reject from the
// CSE's ID_Parent and the box maintains m_items itself.
static xr_map<u16, u32> s_pending_release;  // item_id → timestamp
static constexpr u32 PENDING_RELEASE_TTL_MS = 5000;

static bool is_pending_release(u16 item_id)
{
    auto it = s_pending_release.find(item_id);
    if (it == s_pending_release.end()) return false;
    if (Device.dwTimeGlobal - it->second < PENDING_RELEASE_TTL_MS)
        return true;
    s_pending_release.erase(it);
    return false;
}

// Its one writer was the detach path's optimistic local release, deleted in
// stage 5c — so the map has no writer left and the two guards below now always
// read false. Kept rather than ripped out here because the map's OTHER
// documented role (the async-destroy re-selection guard above) is on stage 6's
// delete list, which is where the whole family should go at once.

// ── Container delta broadcast ────────────────────────────────────────────────

void xrr_notify_container_move(u16 from_id, u16 to_id, u16 item_id)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_session_active())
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

    if (!mgr->is_host())
    {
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
    }

    CObject* item_obj = Level().Objects.net_Find(item_id);
    if (!item_obj) return;
    CInventoryItem* itm = smart_cast<CInventoryItem*>(item_obj);
    if (!itm) return;

    XrrWriter w;
    w.w_u8(action);
    w.w_u8(kind);
    w.w_u32(host_id);
    XrrItemSnapshot::from_item(itm).write(w);

    // Stage 5b: host→peer copies carry the taker's avatar id (here: the host
    // player, host id 0) so peers re-parent their container-mirror copy
    // instead of destroying it. The peer→host direction never carries it —
    // the host derives the taker from the sender connection.
    if (mgr->is_host())
        w.w_u16(0);

    mgr->send_up_or_fanout(XrrMsgType::CONTAINER_DELTA, w.buf);
}

// ── Deferred UI refresh ─────────────────────────────────────────────────────
// Spawned/released items go through the server pipeline asynchronously.
// We wait for the engine to fully process alife_release/create events before
// refreshing the UI. Time-based (ms) so it's framerate-independent.
static constexpr u32 CONTAINER_REFRESH_DELAY_MS = 400;

static u16 s_pending_refresh    = u16(-1);
static u32 s_pending_deadline   = 0;

void xrr_schedule_container_refresh(u16 box_id)
{
    s_pending_refresh  = box_id;
    s_pending_deadline = Device.dwTimeGlobal + CONTAINER_REFRESH_DELAY_MS;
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

    // Drain expired pending-release entries (container-delta re-selection guard)
    if (!s_pending_release.empty())
    {
        const u32 now = Device.dwTimeGlobal;
        for (auto it = s_pending_release.begin(); it != s_pending_release.end(); )
        {
            if (now - it->second >= PENDING_RELEASE_TTL_MS)
                it = s_pending_release.erase(it);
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
            xrr_send_container_contents(it->conn, it->box_id, it->kind, it->solicited);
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

// ── CONTAINER_CONTENTS chunk reassembly (peer-side) ─────────────────────────
// The host emits container contents in XRR_BULK_CHUNK_BYTES-bounded chunks
// (see xrr_send_container_contents); reconciliation is destructive (releases
// surplus peer items) so it must only run over the COMPLETE set — accumulate
// here until the final chunk (wire_kind bit 0x08) arrives.

namespace {
    xr_map<u16, xr_vector<XrrItemSnapshot>> s_pending_contents;
}

s32 xrr_container_contents_chunk(u16 host_id, bool is_corpse, bool last_chunk,
                                 u16 item_count, XrrReader& rd)
{
    xr_vector<XrrItemSnapshot>& pending = s_pending_contents[host_id];
    for (u16 i = 0; i < item_count; ++i)
    {
        XrrItemSnapshot s;
        if (!s.read(rd)) break;
        if (s.section.empty()) continue;          // placeholder slot (null box item)
        pending.push_back(std::move(s));
    }

    if (!last_chunk)
        return -1;

    u32 money = 0;
    if (is_corpse && rd.good() && (rd.end - rd.p) >= 4)
        money = rd.r_u32();

    xr_vector<XrrItemSnapshot> items;
    items.swap(pending);
    s_pending_contents.erase(host_id);

    xrr_reconcile_container(host_id, items, is_corpse, money);
    return static_cast<s32>(items.size());
}

// ── Container reconciliation (C++ fast-path) ────────────────────────────────
// Called from xrr_container_contents_chunk with the reassembled snapshot set.
//
// Wave 2 Stage 3: keyed by the SHARED id the snapshot now carries (§2), so a
// stash of twenty identical ammo boxes pairs exactly instead of by
// section-and-condition-within-2%. The section+condition pass survives only as
// the fallback for a snapshot the host could not name (0xFFFF) — which no host
// writer produces — and is logged when it fires.
//   - matched pairs → snap.apply_to (covers condition/ammo/uses/addon/upgrades)
//   - surplus host items → spawn adopting the host id + defer apply
//   - surplus peer items → release
// is_corpse: true iterates CInventoryOwner::inventory(), trailing u32 is money;
//            false iterates CInventoryBox::m_items, no money tail.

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

// The container's live item ids, plus (diagnostics) everything the container
// lists that did NOT qualify, with the reason. The three reasons are the whole
// question: `no-object` and `not-an-item` are the pre-existing filter,
// `no-cse` / `other-parent` are the Stage 3 one (deferred-state seam #5 — the
// client-side list lags a frame behind a transfer, and Stage 3 transfers
// instead of destroying).
void collect_peer_item_ids(CObject* cont_obj, bool is_corpse, u16 cont_id,
                           xr_vector<u16>& out, xr_vector<CensusSkip>& skipped)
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

    if (is_corpse)
    {
        CInventoryOwner* owner = smart_cast<CInventoryOwner*>(cont_obj);
        if (!owner) return;
        for (PIItem item : owner->inventory().m_all)
        {
            if (!item) continue;
            const u16 id = static_cast<u16>(item->object().ID());
            if (qualify(id, &item->object())) out.push_back(id);
        }
    }
    else
    {
        CInventoryBox* box = smart_cast<CInventoryBox*>(cont_obj);
        if (!box) return;
        for (u16 item_id : box->m_items)
            if (qualify(item_id, Level().Objects.net_Find(item_id)))
                out.push_back(item_id);
    }
}

pcstr section_of(u16 id)
{
    CObject* obj = Level().Objects.net_Find(id);
    CInventoryItem* itm = obj ? smart_cast<CInventoryItem*>(obj) : nullptr;
    return itm ? itm->object().cNameSect().c_str() : "";
}

} // namespace

void xrr_reconcile_container(u16 host_id, xr_vector<XrrItemSnapshot>& host_items,
                             bool is_corpse, u32 money)
{
    // --- Translate host ID → local ID ---
    XrrNetManager* mgr = XrrNetManager::get();
    u16 local_id = host_id;
    if (mgr && !mgr->is_host())
    {
        u16 cid = is_corpse
            ? mgr->mirrors().client_id_including_dead(host_id)
            : XrrPdaSync::stash_local_id(host_id);
        if (cid != u16(-1)) local_id = cid;
    }

    CObject* cont_obj = Level().Objects.net_Find(local_id);
    if (!cont_obj)
    {
        Msg("![xrRazom] reconcile_container: not found id=%u (host=%u) corpse=%d",
            local_id, host_id, is_corpse ? 1 : 0);
        return;
    }

    // Sanity check container kind before iterating its contents.
    if (is_corpse && !smart_cast<CInventoryOwner*>(cont_obj))
    {
        Msg("![xrRazom] reconcile_container: not CInventoryOwner id=%u", local_id);
        return;
    }
    if (!is_corpse && !smart_cast<CInventoryBox*>(cont_obj))
    {
        Msg("![xrRazom] reconcile_container: not CInventoryBox id=%u", local_id);
        return;
    }

    // --- Build the peer index, keyed by local item id ---
    xr_vector<u16>         peer_ids;
    xr_vector<CensusSkip>  skipped;      // XRR_DIAG
    collect_peer_item_ids(cont_obj, is_corpse, local_id, peer_ids, skipped);

    // XRR_DIAG: what the container LISTS vs what the server entity says it
    // holds vs what qualified. A divergence between `listed` and `cse_children`
    // is a stale client-side list; a non-empty `skipped` names the class that
    // is going missing.
    {
        u32 listed = 0, cse_kids = 0;
        if (is_corpse)
        {
            if (CInventoryOwner* o = smart_cast<CInventoryOwner*>(cont_obj))
                listed = static_cast<u32>(o->inventory().m_all.size());
        }
        else if (CInventoryBox* b = smart_cast<CInventoryBox*>(cont_obj))
            listed = static_cast<u32>(b->m_items.size());

        const CALifeSimulator* al = ai().get_alife();
        if (CSE_Abstract* cse = al ? al->objects().object(local_id, true) : nullptr)
            cse_kids = static_cast<u32>(cse->children.size());

        Msg("[xrRazom][diag] census id=%u corpse=%d: listed=%u cse_children=%u qualified=%u "
            "skipped=%u host_sent=%u", local_id, is_corpse ? 1 : 0, listed, cse_kids,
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
        if (!se) continue;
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

    // Surplus peer items — release. Never release a pending id: its client
    // spawn is still in flight (async-destroy-reselection CTD class). A
    // genuinely-surplus pending item self-heals on the next reconcile once
    // it has materialized as a live surplus.
    for (u16 id : peer_ids)
    {
        if (matched_peer.count(id)) continue;
        if (pending_ids.count(id)) continue;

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

        container_release_item(id);
        ++released;
    }

    // --- Corpse-only tail: money + death_dropped flag ---
    if (is_corpse)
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

    xrr_schedule_container_refresh(local_id);

    Msg("[xrRazom] reconcile_container: corpse=%d id=%u kept=%u spawned=%u released=%u pending=%u "
        "fuzzy=%u adopt_fail=%u money=%u",
        is_corpse ? 1 : 0, local_id, kept, spawned, released,
        static_cast<u32>(pending_ids.size()), fuzzy, adopt_fail, is_corpse ? money : 0);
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
                                const char* channel, bool report_contention = true)
{
    if (item_id == u16(-1)) return u16(-1);

    // xrr_server_entity, not the alife registry alone: the engine's NPC bolt
    // (CInventoryOwner::spawn_supplies → Level().spawn_item) is a real, lootable
    // corpse item with a server entity but no registry entry — the registry-only
    // lookup answered "never had this id" and every peer bolt take earned a
    // corrective send plus a phantom respawn (traced 2026-07-27, bandit 63788).
    CSE_Abstract* se = xrr_server_entity(item_id);
    if (!se) return u16(-1);                       // never had this id

    // Section first, THEN parent. An unrelated entity wearing this id is an id
    // collision, not contention — counting it as contention would poison the
    // number Stage 6 is supposed to be built against.
    if (section && *section && xr_strcmp(se->s_name.c_str(), section) != 0)
    {
        Msg("![xrRazom][possess] %s: id %u is %s here, sender says %s — id collision, ignored",
            channel, item_id, se->s_name.c_str(), section);
        return u16(-1);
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
        return u16(-1);
    }

    CObject* obj = Level().Objects.net_Find(item_id);
    if (!obj || obj->getDestroy()) return u16(-1);
    return item_id;
}

void xrr_apply_container_delta(u8 action, u8 kind, u16 local_cont_id,
                               const XrrItemSnapshot& snap,
                               u16 taker_avatar_id, u32 sender_conn,
                               u32 host_cont_id)
{
    CObject* cont_obj = Level().Objects.net_Find(local_cont_id);
    if (!cont_obj)
    {
        Msg("[xrRazom] apply_container_delta: container not found id=%u", local_cont_id);
        return;
    }

    // Two separate questions, and conflating them hid a case: `on_host` decides
    // whether this machine owns the entity (so an unresolved named id owes the
    // sender a corrective send), `can_move` additionally requires the sender's
    // avatar to exist. A peer that sent CLIENT_READY but whose avatar has not
    // materialised yet lands on `on_host && !can_move`: the take is still
    // id-resolved, it just degrades to the pre-Stage-3 destroy.
    XrrNetManager* net = XrrNetManager::get();
    const bool on_host  = net && net->is_host();
    const bool can_move = on_host && taker_avatar_id != u16(-1);

    CGameObject* go = smart_cast<CGameObject*>(cont_obj);
    Fvector pos  = cont_obj->Position();
    u32     lvid = go ? go->ai_location().level_vertex_id() : 0;
    u16     gvid = go ? go->ai_location().game_vertex_id() : 0;

    if (action == 0) // TAKE
    {
        // Resolve the id the sender named, inside the container it named. Wave 4:
        // both machines read it verbatim — the wire id IS the entity on either
        // side, so a relay no longer needs a translation step of its own.
        const u16 id = container_item_by_id(local_cont_id, snap.item_id, snap.section.c_str(),
                                            "container-take", /*report_contention=*/on_host);
        if (id != u16(-1))
        {
            // Possession change — the §2.1 channel collapse made physical: a
            // container take and a ground pickup are now the same call. Only on
            // the host, and only for the peer that asked: a relay describes
            // another machine's player, whose local mirror we simply drop.
            if (can_move)
            {
                if (xrr_transfer_item(id, taker_avatar_id, nullptr, nullptr))
                    return;
                Msg("![xrRazom][possess] container-take: %s(%u) -> avatar %u FAILED — "
                    "legacy destroy, identity lost", snap.section.c_str(), id, taker_avatar_id);
            }
            // Stage 5b: the relay names the taker now — re-parent our copy
            // into the taker's avatar mirror instead of destroying it (avatar
            // inventories are real, and destroy-then-readopt is the exact
            // squat class the fact channel exists to remove). Refusal (mirror
            // offline, not spawned yet) degrades to the release below.
            if (!on_host && taker_avatar_id != u16(-1)
                && xrr_move_item(id, taker_avatar_id, nullptr))
            {
                xrr_note_delta_redundancy(false, true);
                return;
            }

            if (!on_host) xrr_note_delta_redundancy(false, true);
            container_release_item(id);
            return;
        }

        // Unresolved on a peer = the item is no longer in our copy of the
        // container, i.e. the fact channel already moved it out. That is the
        // census's `noop`, and 5d's go signal is this branch taking every take.
        if (!on_host) xrr_note_delta_redundancy(false, false);

        // Adoption is the ONLY path. A take we cannot resolve by id — whether
        // the sender named one we don't have, or told us identity was never
        // shared for it (0xFFFF) — is answered with the truth, never with a
        // guess. Section matching here used to destroy whichever similar item
        // it found; when it picked wrong, the two machines diverged silently.
        //
        // This is Stage 6's failure semantics arriving early: the take simply
        // does not happen, and the corrective send re-syncs the peer's view so
        // the item visibly snaps back. Stage 6 removes the flicker by removing
        // the optimistic local take; until then a visible refusal beats a
        // silent divergence. (Stage 6's own delete list expects this: it ties
        // s_pending_release's async-destroy-reselection role to "the fuzzy
        // destroy paths in Stage 5".)
        Msg("![xrRazom][possess] container-take: id %u (%s) unresolved in container %u — "
            "no section fallback, corrective send", snap.item_id, snap.section.c_str(),
            local_cont_id);
        if (on_host && sender_conn)
            xrr_schedule_deferred_box_send(static_cast<HSteamNetConnection>(sender_conn),
                                           local_cont_id, false, kind, false);
    }
    else if (action == 1) // PUT
    {
        // Stage 5a: the fact channel may have already re-homed this very entity
        // into the container — a host-side put fires the ownership seam, which
        // broadcasts ITEM_MOVE, and the verb moves the peer's live copy before
        // this delta lands. A second claimant here would fresh-mint a duplicate
        // (the adopt probe finds the id taken by our own moved entity).
        // Presence + section + parent make it the same item: refresh, don't spawn.
        if (snap.item_id != u16(-1))
            if (CSE_Abstract* held = xrr_server_entity(snap.item_id))
            {
                if (held->ID_Parent == local_cont_id
                    && xr_strcmp(held->s_name.c_str(), snap.section.c_str()) == 0)
                {
                    // The fact channel already put it here — census `noop`.
                    if (net && !net->is_host()) xrr_note_delta_redundancy(false, false);
                    xrr_defer_item_props(snap.item_id, snap, local_cont_id);
                    return;
                }

                // Stage 5b: our copy may live in a player avatar mirror (a
                // pickup MOVE parked it there — avatar inventories are real
                // now). The put re-homes that same entity; spawning instead
                // would leave a mirror ghost squatting the id AND mint an
                // identity-less duplicate. Peer-side only — the host's arms
                // below already resolve by id.
                if (net && !net->is_host() && host_cont_id != 0
                    && held->ID_Parent != u16(-1)
                    && xr_strcmp(held->s_name.c_str(), snap.section.c_str()) == 0
                    && net->is_player_dummy_local(held->ID_Parent)
                    && xrr_move_item(snap.item_id, host_cont_id, nullptr))
                {
                    xrr_note_delta_redundancy(false, true);
                    xrr_defer_item_props(snap.item_id, snap, local_cont_id);
                    return;
                }
            }

        if (can_move && snap.item_id != u16(-1))
        {
            // Arm 1: the avatar holds the entity (join gear, a ground pickup, a
            // previous container take) → transfer it into the container with the
            // mandatory §4.5 refresh. Mark the id BEFORE the move: the
            // GE_TRADE_BUY lands in CInventoryBox::OnEvent → xrr_on_box_item_added
            // (InventoryBox.cpp:45), and this is a tracked delta that the peers
            // already received — the full-contents push would be redundant.
            // (The world-item channel's own transient is suppressed inside
            // xrr_transfer_item, which owns that discipline for every
            // owner→owner move.)
            if (xrr_avatar_holds_item(taker_avatar_id, snap.item_id, snap.section.c_str()))
            {
                s_suppressed_items[snap.item_id] = Device.dwTimeGlobal;
                if (xrr_transfer_item(snap.item_id, local_cont_id, nullptr, &snap))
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
        // A peer reaching the fresh spawn means no fact ever announced this item
        // into this container — census `acted`, and the loudest kind.
        if (net && !net->is_host()) xrr_note_delta_redundancy(false, true);
        // Peer side (and the host's fallback): adopt the id the snapshot names so
        // the mirror shares identity; a failed probe keeps the old fresh-mint,
        // identity-less (xrr_adopt_host_id logs it).
        const u16 adopt = xrr_adopt_host_id(snap.item_id, snap.section.c_str());
        CSE_Abstract* se = xrr_spawn_item_with_snapshot(alife, snap, pos, lvid, gvid,
                                                        local_cont_id, adopt);
        if (se)
        {
            xrr_defer_item_props(se->ID, snap, local_cont_id);
            // This item entered the box via a tracked CONTAINER_DELTA PUT (already
            // broadcast to peers). Mark it so the GE_OWNERSHIP_TAKE that fires when
            // it materializes doesn't trigger a redundant full-contents push.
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
    if (wpn_obj->getDestroy() || is_pending_release(wpn_local_id))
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
    w.w_u8(2);            // action 2 = DETACH_ADDON
    w.w_u8(kind);
    w.w_u32(host_id);
    w.w_u8(typ);
    XrrItemSnapshot::from_item(itm).write(w);
    mgr->send_up_or_fanout(XrrMsgType::CONTAINER_DELTA, w.buf);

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

    // The peer released its weapon copy optimistically on click — every early
    // exit below must send it the real contents back, or the weapon stays
    // missing on its side. Deferred (not immediate) so a duplicate request
    // arriving right behind a successful one serializes the settled post-
    // detach box, not the mid-swap state.
    //
    // Stage 3: the id resolves the weapon exactly (two identical scoped rifles
    // in one stash were the tolerance matcher's failure class); the section
    // matcher is the fallback for an item whose identity is not shared.
    // Id only — an unresolved detach falls into the corrective send below.
    const u16 wpn_id = container_item_by_id(cont_id, snap.item_id, snap.section.c_str(),
                                            "container-detach");
    static const char* const typ_names[] = { "scope", "sil", "gl" };

    if (wpn_id == u16(-1) || typ > 2)
    {
        Msg("[xrRazom] container_detach: no match for [%s] typ=%u in id=%u — corrective send",
            snap.section.c_str(), typ, cont_id);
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
    if (wpn_obj->getDestroy() || is_pending_release(wpn_local_id))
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
    w.w_u8(3);            // action 3 = UNLOAD_WEAPON
    w.w_u8(kind);
    w.w_u32(host_id);
    XrrItemSnapshot::from_item(itm).write(w);   // pre-unload snapshot for matching
    mgr->send_up_or_fanout(XrrMsgType::CONTAINER_DELTA, w.buf);

    // Optimistic local unload — magazine only, NO ammo spawn: the host runs the
    // authoritative unload and its content push delivers the ammo. If the host
    // fails to match, its corrective contents send restores the magazine.
    wm->UnloadMagazine(false);
    xrr_schedule_container_refresh(cont_local_id);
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

    // Id only (see the detach path) — an unresolved unload corrects below.
    const u16 wpn_id = container_item_by_id(cont_id, snap.item_id, snap.section.c_str(),
                                            "container-unload");
    CObject* wpn_obj = (wpn_id != u16(-1)) ? Level().Objects.net_Find(wpn_id) : nullptr;
    CWeaponMagazined* wm = wpn_obj ? smart_cast<CWeaponMagazined*>(wpn_obj) : nullptr;
    if (!wm)
    {
        // The peer cleared its magazine optimistically — send it the real
        // contents back so the weapon state re-converges.
        Msg("[xrRazom] container_unload: no match for [%s] in id=%u — corrective send",
            snap.section.c_str(), cont_id);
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
            xrr_broadcast_container_contents(it->npc_id, 1);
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
void xrr_clear_synced_containers()            { s_synced_containers.clear(); s_deferred_box_sends.clear(); s_deferred_corpse_broadcasts.clear(); s_pending_box_loot.clear(); s_pending_release.clear(); s_pending_contents.clear(); }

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
    w.w_u16(wire_id);
    w.w_u8(kind);
    mgr->send_to_host_reliable(XrrMsgType::CONTAINER_REQUEST, w.buf);

    // Start the TTL at request time, not only on the reply: a single open can
    // reach this through both the engine StartCarBody hook and the Lua
    // physic_object_on_use seam (narrow ui_inventory no-op window) — the second
    // call must not send a duplicate request. The solicited reply refreshes it.
    xrr_mark_container_synced(wire_id);
}

void xrr_send_container_contents(HSteamNetConnection peer_conn, u16 id, u8 kind, bool solicited)
{
    if (!g_pGameLevel) return;

    CObject* obj = Level().Objects.net_Find(id);
    if (!obj)
    {
        Msg("![xrRazom] send_container_contents: object not found id=%u kind=%u", id, kind);
        return;
    }

    // Derived here (not caller-passed) so every send path — solicited response,
    // join sweep, content push — carries the flag; the join sweep dropping it
    // was why a peer's stash take never fired "Stash found" on the host.
    bool is_treasure = false;
    if (kind == 0)
    {
        luabind::functor<bool> fn;
        if (ai().script_engine().functor("xrr_is_treasure_box", fn))
            is_treasure = fn(id);
    }

    // Bit 1 of the kind byte carries the treasure flag so the peer can fire
    // the "Stash found" notification on first take. Bit 3 (0x08) marks the
    // FINAL chunk — contents are emitted in XRR_BULK_CHUNK_BYTES-bounded chunks
    // (a 700-item stash in one buffer is the historical STASH_REMOVE CTD class);
    // the corpse money tail rides only the final chunk. Reassembly:
    // xrr_container_contents_chunk.
    const u8 wire_kind = kind | (is_treasure ? 0x02 : 0x00) | (solicited ? 0x04 : 0x00);

    XrrWriter w;
    u16 chunk_count = 0;
    u32 total = 0;
    u32 chunks = 0;
    const size_t count_offset = 3;   // [id:u16][wire_kind:u8][count:u16]

    auto begin_chunk = [&]() {
        w.buf.clear();
        w.w_u16(id);
        w.w_u8(wire_kind);
        w.w_u16(0);              // count placeholder
        chunk_count = 0;
    };
    auto flush_chunk = [&](bool last) {
        if (last)
            w.buf[2] |= 0x08;    // final-chunk bit in the wire_kind byte
        memcpy(w.buf.data() + count_offset, &chunk_count, 2);
        XrrRpcDispatcher::send_reliable(peer_conn, XrrMsgType::CONTAINER_CONTENTS, w.buf);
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

    if (kind == 0)
    {
        CInventoryBox* box = smart_cast<CInventoryBox*>(obj);
        if (!box)
        {
            Msg("![xrRazom] send_container_contents: not a box id=%u", id);
            return;
        }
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
    else
    {
        CInventoryOwner* owner = smart_cast<CInventoryOwner*>(obj);
        if (!owner)
        {
            Msg("![xrRazom] send_container_contents: not an inventory owner id=%u", id);
            return;
        }
        for (PIItem item : owner->inventory().m_all)
        {
            if (!item || item->IsInvalid()) continue;
            emit_snapshot(XrrItemSnapshot::from_item(item));
        }
        w.w_u32(static_cast<u32>(owner->get_money()));   // final chunk only
        flush_chunk(true);
    }

    Msg("[xrRazom] send_container_contents: id=%u kind=%u solicited=%d items=%u chunks=%u",
        id, kind, solicited ? 1 : 0, total, chunks);
}

void xrr_broadcast_container_contents(u16 id, u8 kind)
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
        xrr_send_container_contents(p.conn, id, kind);
        ++sent;
    }
    Msg("[xrRazom] broadcast_container_contents: id=%u kind=%u peers=%u skipped_joining=%u",
        id, kind, sent, skipped);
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
// its own channel's business (ALIFE_NPC_INVENTORY), and per-item facts for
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

// ── Delta-redundancy census (stage 5c → 5d's merge condition) ───────────────
// Every peer-side apply of a host→peer CONTAINER_DELTA / TRADER_DELTA counts
// once: `acted` = this relay resolved an entity and moved / spawned / destroyed
// it, `noop` = the fact channel had already done it (or there was nothing to
// resolve). `acted = 0` across a gate session is the proof that the relays
// carry no unique information any more, which is what turns 5d's retirement
// from a bet into a deletion. Any `acted` line names a seam 5c missed.
static u32 s_cdelta_acted = 0, s_cdelta_noop = 0;
static u32 s_tdelta_acted = 0, s_tdelta_noop = 0;

void xrr_note_delta_redundancy(bool trader, bool acted)
{
    if (trader) { if (acted) ++s_tdelta_acted; else ++s_tdelta_noop; }
    else        { if (acted) ++s_cdelta_acted; else ++s_cdelta_noop; }
}

void xrr_report_delta_redundancy_census(const char* reason)
{
    Msg("[xrRazom][diag] delta-redundancy census (%s): container acted=%u noop=%u, "
        "trader acted=%u noop=%u",
        reason, s_cdelta_acted, s_cdelta_noop, s_tdelta_acted, s_tdelta_noop);
    s_cdelta_acted = s_cdelta_noop = s_tdelta_acted = s_tdelta_noop = 0;
}
