#include "stdafx.h"
#include "pch_script.h"
#include "xrr_possession.h"
#include "xrr_item_snapshot.h"
#include "xrr_container_sync.h"          // xrr_spawn_item_with_snapshot, xrr_defer_item_props
#include "xrr_entity_release.h"          // xrr_release_entity (online-safe GE_DESTROY)
#include "xrr_world_items.h"             // xrr_suppress_world_item (owner→owner transfers)
#include "../core/xrr_engine_bridge.h"   // xrr_is_player_dummy, spike declarations
#include "../core/xrr_id_space.h"        // lease owner/consume, possession mint
#include "../net/xrr_net_manager.h"
#include "../net/xrr_net_rpc.h"          // InvFieldMask, XrrInvRemoveReason
#include "../player/xrr_peer_data.h"
#include "../player/xrr_peer_db.h"
#include "../player/xrr_player_manager.h"
#include "ai_object_location.h"
#include "Level.h"
#include "../../xrEngine/xr_object_list.h"
#include "GameObject.h"
#include "entity_alive.h"                // g_Alive() gate on the settlement seam
#include "Inventory_item.h"
#include "game_cl_base.h"                // Game().SendPickUpEvent
#include "xrMessages.h"                  // GE_TRADE_SELL/BUY, GE_OWNERSHIP_REJECT, GE_CHANGE_POS
#include "ai_space.h"
#include "alife_simulator.h"
#include "alife_object_registry.h"
#include "xrServer.h"
#include "xrServer_Objects_ALife.h"
#include "xrServer_Objects_ALife_Items.h"

// ── State refresh (§4.5) ─────────────────────────────────────────────────────
// The entity already exists, so BOTH representations need the values: the CSE
// (what a host save serializes, what a later net_Spawn reads) and the live
// object. Mirrors the bake lambda in xrr_spawn_item_with_snapshot on the CSE
// side; XrrItemSnapshot::apply_to covers the live side.

static void apply_refresh(CSE_Abstract* se, CInventoryItem* itm,
                          const XrrItemSnapshot& snap)
{
    if (CSE_ALifeInventoryItem* ii = se->cast_inventory_item())
    {
        ii->m_fCondition = snap.condition;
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
    }
    snap.apply_se_data_to_cse(se->ID);
    if (itm)
        snap.apply_to(itm);
}

// ── The transfer helper (§1.2) ───────────────────────────────────────────────

bool xrr_transfer_item(u16 item_id, u16 new_parent, const Fvector* world_pos,
                       const XrrItemSnapshot* refresh,
                       u32 world_lvid, u16 world_gvid)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host() || !mgr->is_session_active()) return false;
    if (!g_pGameLevel) return false;

    CObject* obj = Level().Objects.net_Find(item_id);
    CInventoryItem* itm = obj ? smart_cast<CInventoryItem*>(obj) : nullptr;
    if (!itm || obj->getDestroy())
    {
        Msg("![xrRazom][possess] transfer: item %u not a live inventory item", item_id);
        return false;
    }

    // xrr_server_entity: also resolves the engine's non-alife NPC bolt (server
    // entity, no registry entry) so a corpse-bolt take is an ordinary transfer.
    CSE_Abstract* se_abs = xrr_server_entity(item_id);
    CSE_ALifeObject* se = se_abs ? smart_cast<CSE_ALifeObject*>(se_abs) : nullptr;
    if (!se)
    {
        Msg("![xrRazom][possess] transfer: item %u has no server entity", item_id);
        return false;
    }

    // Parentage comes from the SERVER entity, never from the client object.
    // Process_event_ownership / _reject rewrite ID_Parent synchronously
    // (xrServer_process_event_ownership.cpp:88, xrServer_process_event_reject
    // .cpp:76), but the CObject's H_Parent() only catches up when the broadcast
    // event is drained from the game-event queue — a frame later. Two possession
    // messages from one peer arrive in the same dispatch drain, so H_Parent()
    // here would describe the world as it was before the previous one.
    const u16 cur_parent_id = se_abs->ID_Parent;

    if (cur_parent_id == new_parent)
    {
        Msg("![xrRazom][possess] transfer: item %u already parented to %u — no-op", item_id, new_parent);
        return false;
    }

    // §4.5: refresh lands BEFORE the move becomes visible to anyone else.
    if (refresh)
        apply_refresh(se_abs, itm, *refresh);

    // flCanSave discipline (§1.2/§4.6). Expected pre-state mirrors the last
    // transfer's post-state — a mismatch means some path toggled (or should
    // have toggled) the flag outside this helper.
    const bool from_avatar = cur_parent_id != u16(-1) && xrr_is_player_dummy(cur_parent_id);
    const bool to_avatar   = new_parent    != u16(-1) && xrr_is_player_dummy(new_parent);
    const bool expected_pre = !from_avatar;   // held by avatar → FALSE, else TRUE
    const bool actual_pre   = !!se->m_flags.test(CSE_ALifeObject::flCanSave);
    if (actual_pre != expected_pre)
        Msg("![xrRazom][possess] transfer %s(%u): flCanSave pre-state %d, expected %d — missed toggle upstream",
            se->s_name.c_str(), item_id, actual_pre ? 1 : 0, expected_pre ? 1 : 0);

    if (new_parent == u16(-1))
    {
        // → world at world_pos (vanilla drop_item_and_teleport pair).
        if (!world_pos)
        {
            Msg("![xrRazom][possess] transfer %u: world destination needs a position", item_id);
            return false;
        }
        if (cur_parent_id == u16(-1))
        {
            Msg("![xrRazom][possess] transfer %u: already a world item — no-op", item_id);
            return false;
        }
        NET_Packet P;
        CGameObject::u_EventGen(P, GE_OWNERSHIP_REJECT, cur_parent_id);
        P.w_u16(item_id);
        CGameObject::u_EventSend(P);

        NET_Packet PP;
        CGameObject::u_EventGen(PP, GE_CHANGE_POS, item_id);
        PP.w_vec3(*world_pos);
        CGameObject::u_EventSend(PP);

        // Place the SERVER entity too. Both events above are processed
        // synchronously (CLevel::Send → Server->OnMessage, Level_network.cpp:307),
        // so by now the engine's detach has copied the PARENT's placement onto the
        // item (CSE_ALifeDynamicObject::detach, alife_trader_abstract.cpp:138) and
        // GE_CHANGE_POS has moved only the live physics shell
        // (inventory_item.cpp:281). Nothing will ever reconcile the two in this
        // game type: CInventoryItem::net_Export returns immediately under
        // IsGameTypeSingle (inventory_item.cpp:648) and
        // CSE_ALifeInventoryItem::UPDATE_Read bails on the resulting zero item
        // count (xrServer_Objects_ALife_Items.cpp:200) — the o_Position write at
        // :232 is unreachable. write_item_fields broadcasts exactly these fields,
        // and a host save serializes them, so they are ours to set.
        if (CSE_ALifeDynamicObject* dyn = smart_cast<CSE_ALifeDynamicObject*>(se_abs))
        {
            dyn->o_Position = *world_pos;
            if (world_lvid != u32(-1)) dyn->m_tNodeID  = world_lvid;
            if (world_gvid != u16(-1)) dyn->m_tGraphID = world_gvid;
        }
    }
    else
    {
        CObject* dst = Level().Objects.net_Find(new_parent);
        if (!dst || dst->getDestroy())
        {
            Msg("![xrRazom][possess] transfer %u: destination %u not live", item_id, new_parent);
            return false;
        }
        if (cur_parent_id != u16(-1))
        {
            // owner/box → owner (vanilla transfer_item pair).
            //
            // The item is momentarily free-standing between the two events, and
            // Process_event_ownership fires xrr_on_world_item_taken BEFORE it
            // writes the new parent (xrServer_process_event_ownership.cpp:86),
            // so the pair would emit a WORLD_ITEM_REMOVE for an item that never
            // entered the world-item channel. Nobody holds a ground mirror of an
            // inventory/container item, so suppress it for every peer — the
            // owning channel (CONTAINER_DELTA, PEER_GIVE_ITEM) is what tells
            // them. Only this branch: a transfer OUT to the world genuinely
            // wants its SPAWN broadcast, and a ground pickup genuinely wants the
            // REMOVE to reach the peers that were not the picker.
            xrr_suppress_world_item(item_id, 0);

            NET_Packet P;
            CGameObject::u_EventGen(P, GE_TRADE_SELL, cur_parent_id);
            P.w_u16(item_id);
            CGameObject::u_EventSend(P);

            CGameObject::u_EventGen(P, GE_TRADE_BUY, new_parent);
            P.w_u16(item_id);
            CGameObject::u_EventSend(P);
        }
        else
        {
            // ground → owner (vanilla pickup event).
            Game().SendPickUpEvent(new_parent, item_id);
        }
    }

    se->m_flags.set(CSE_ALifeObject::flCanSave, to_avatar ? FALSE : TRUE);

    Msg("[xrRazom][possess] transfer %s(%u): parent %u -> %u%s flCanSave=%d",
        se->s_name.c_str(), item_id, cur_parent_id, new_parent,
        refresh ? " (refreshed)" : "", to_avatar ? 0 : 1);
    return true;
}

// ── Lease-id promotion (§1.4) ────────────────────────────────────────────────

CSE_Abstract* xrr_promote_leased_id(u16 id, const XrrItemSnapshot& snap,
                                    const Fvector& pos, u32 lvid, u16 gvid,
                                    u16 parent_id)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host() || !mgr->is_session_active()) return nullptr;
    if (!g_pGameLevel || !Level().Server) return nullptr;

    CALifeSimulator* alife = const_cast<CALifeSimulator*>(ai().get_alife());
    if (!alife) return nullptr;

    const u64 owner = xrr::idspace::host_lease_owner_of(id);
    if (!owner)
    {
        // The peer named an id we never leased: a lease record dropped by a world
        // reload, or an id the peer minted from its own generator after a starved
        // draw. Identity is still worth keeping — the peer holds the item under
        // this id and keys every later INV_ITEM_OP by it — so adopt the id
        // whenever the generator says it is free. Only a taken id is a genuine
        // identity loss; both branches stay loud (telemetry for Stage 5).
        if (Level().Server->xrr_id_is_free(id))
        {
            Msg("![xrRazom][possess] promote: id %u (%s) in no lease record but free — adopted",
                id, snap.section.c_str());
            return xrr_spawn_item_with_snapshot(alife, snap, pos, lvid, gvid, parent_id, id);
        }
        Msg("![xrRazom][possess] promote: id %u (%s) in no lease record and TAKEN on host — "
            "fresh mint, identity lost", id, snap.section.c_str());
        return xrr_spawn_item_with_snapshot(alife, snap, pos, lvid, gvid, parent_id);
    }

    // FreeID + immediate requested-path re-reserve: both run synchronously
    // inside this call on the host main tick — nothing can interleave.
    Level().Server->FreeID(id, 0);
    xrr::idspace::host_lease_consume(owner, id);

    CSE_Abstract* se = xrr_spawn_item_with_snapshot(alife, snap, pos, lvid, gvid, parent_id, id);
    if (!se)
    {
        Msg("![xrRazom][possess] promote: spawn(%s) at id %u FAILED — id leaked from lease of %llu",
            snap.section.c_str(), id, owner);
        return nullptr;
    }
    Msg("[xrRazom][possess] promoted leased id %u (%s) of peer %llu into a world entity",
        id, snap.section.c_str(), owner);
    return se;
}

// ── Stage 6 carry-forward: contention telemetry ──────────────────────────────
// Count the loser, never act on it. Stage 6 builds arbitration against these
// numbers instead of a synthetic double-intent; until then a late or duplicate
// intent is a clean no-op, which is rule 5 of §Stage 6 already satisfied.

namespace
{
    xr_map<xr_string, u32> s_contended;   // channel → count
    u32                    s_contended_total{ 0 };

    // ── Stage 5 MEASUREMENT (temporary, no behaviour change) ─────────────────
    // The Stage 4 gate measured 3 identity losses at one transition but could
    // not say WHO took the id, and that decides the fix: an occupant that is
    // save-resident (spawn_id != -1, or present the instant the save finishes
    // loading) cannot be avoided by reserving earlier, while a level-start
    // runtime mint can. s_gear_taken_* separate exactly those two.
    u32 s_gear_taken_at_ready{ 0 };   // taken by CLIENT_READY (today's seam)
    u32 s_gear_taken_at_load { 0 };   // already taken the instant alife load returned
    u32 s_gear_probed_at_load{ 0 };
    u32 s_materialize_lost   { 0 };   // items that actually lost identity

    // Name whoever holds `id`, for the two collision reports. Mirrors the
    // adopt-fallback probe in xrr_mirror_map.cpp: an alife entity (section +
    // spawn id say which class of squatter) vs. a bare generator reservation.
    void describe_id_occupant(u16 id, char* out, size_t cap)
    {
        const CALifeSimulator* alife = ai().get_alife();
        CSE_Abstract* occ = alife ? alife->objects().object(id, true) : nullptr;
        if (!occ)
        {
            xr_strcpy(out, cap, "reserved, NO entity (runtime mint or lease pool)");
            return;
        }
        xr_sprintf(out, cap, "%s spawn_id=%d parent=%u",
                   occ->s_name.c_str(),
                   occ->m_tSpawnID == ALife::_SPAWN_ID(-1) ? -1 : int(occ->m_tSpawnID),
                   occ->ID_Parent);
    }
}

void xrr_note_possession_contended(const char* channel, u16 item_id, pcstr section,
                                   u16 want_parent, u16 have_parent)
{
    ++s_contended_total;
    ++s_contended[channel ? channel : "?"];
    Msg("![xrRazom][possess] CONTENDED %s: %s(%u) expected parent %u, has %u — intent dropped "
        "(loser #%u this session)", channel ? channel : "?",
        section && *section ? section : "?", item_id, want_parent, have_parent,
        s_contended_total);
}

void xrr_dump_possession_telemetry(const char* tag)
{
    Msg("[xrRazom][possess] contention telemetry (%s): %u contended intents",
        tag, s_contended_total);
    for (const auto& kv : s_contended)
        Msg("[xrRazom][possess]   %-16s %u", kv.first.c_str(), kv.second);
    s_contended.clear();
    s_contended_total = 0;

    // Stage 5 MEASUREMENT. The two "taken" figures are the whole question: if
    // at-load stays 0 while at-ready climbs, every collision is opened by the
    // host's own level-start mints and moving the reservation to the alife-load
    // seam removes the class. If at-load matches at-ready, the occupants are
    // save-resident and only the materialise fallback can help.
    Msg("[xrRazom][possess] gear-id census (%s): reserved_at_load=%u taken_at_load=%u "
        "taken_at_ready=%u not_materialised=%u",
        tag, s_gear_probed_at_load, s_gear_taken_at_load,
        s_gear_taken_at_ready, s_materialize_lost);
    s_gear_taken_at_ready = s_gear_taken_at_load = 0;
    s_gear_probed_at_load = s_materialize_lost = 0;
}

// ── Stage 1: avatar real inventory (§4.4) ────────────────────────────────────

namespace
{
    // THE live possession record for one peer, for one session.
    //
    // Gear ids are session-scoped by design (§4.4: "nothing needs ID
    // persistence across sessions, since the peer world resets anyway") — every
    // join re-mints them. So they live here, in memory, and never on disk: the
    // sidecar carries item CONTENTS, and its map key is an arbitrary index the
    // next join overwrites before the bundle is even written.
    //
    // The two halves have different lifetimes, and conflating them was a bug:
    //   inventory — id ↔ item. Survives the HOST's own world reloads (level
    //               change, quickload), which is exactly what makes the
    //               transition-continuity rule work. Dies with the session or
    //               when the peer leaves.
    //   reserved  — ids marked in the host generator with no entity behind them
    //               yet. A rebuilt generator has no record of these, so they are
    //               FORGOTTEN (never freed) at every alife load; freeing them
    //               into a fresh generator pushes unallocated ids into its block
    //               free lists and corrupts the heap.
    struct PeerPossession
    {
        std::unordered_map<u32, PeerInventoryItem> inventory;
        xr_vector<u16>                             reserved;
        // The peer's own reported bootstrap frontier block for this session
        // (0 = not reported yet). Deliberately NOT persisted: it can only be
        // derived from a live peer, and a stale one outliving the process is
        // what let an inflated value ratchet the lease window shut.
        u32                                        frontier_block{ 0 };
    };
    xr_map<u64, PeerPossession> s_possession;

    // avatar id → deadline while its materialized inventory comes online.
    // 3 s is the same order as MirrorRegistry's ACTIVATE_TIMEOUT_MS: long
    // enough for a 600-item spawn burst to drain, short enough that a genuinely
    // missing weapon still reaches the (now loud) fallback.
    constexpr u32 GEAR_INFLIGHT_MS = 3000;
    xr_map<u16, u32> s_gear_inflight;

    XrrItemSnapshot snapshot_of(const PeerInventoryItem& it)
    {
        XrrItemSnapshot snap;
        snap.section        = it.section;
        snap.condition      = it.condition;
        snap.ammo_count     = it.count;
        snap.ammo_elapsed   = it.ammo_elapsed;
        snap.ammo_type      = it.ammo_type;
        snap.remaining_uses = it.remaining_uses;
        snap.addon_state    = it.addon_state;
        snap.gl_grenades    = it.gl_grenades;
        snap.upgrades.reserve(it.upgrades.size());
        for (const auto& upg : it.upgrades)
            snap.upgrades.emplace_back(upg);
        snap.se_data_blob   = it.se_data_blob;
        return snap;
    }

    // The item's live object, but only when it is still held by `avatar_id`.
    //
    // "Held by" is decided on the SERVER entity. Process_event_reject clears
    // ID_Parent synchronously (xrServer_process_event_reject.cpp:76) while the
    // CObject keeps its H_Parent() until the broadcast event is drained from the
    // game-event queue a frame later — and a peer's PLAYER_ITEM_DROP and the
    // INV_ITEM_OP REMOVE behind it are handled in the SAME dispatch drain. Asking
    // the client object made the REMOVE destroy the very entity the drop had just
    // transferred to the ground (the item vanished host-side, 2026-07-26).
    CInventoryItem* avatar_held_item(u16 avatar_id, u16 item_id)
    {
        if (!g_pGameLevel || avatar_id == u16(-1)) return nullptr;
        // xrr_server_entity: a transferred NPC bolt is avatar-held with no
        // registry entry — the registry-only lookup made its consumed-REMOVE
        // no-op, leaving the avatar a phantom bolt.
        CSE_Abstract* se = xrr_server_entity(item_id);
        if (!se || se->ID_Parent != avatar_id) return nullptr;
        CObject* obj = Level().Objects.net_Find(item_id);
        if (!obj || obj->getDestroy()) return nullptr;
        return smart_cast<CInventoryItem*>(obj);
    }
}

u32 xrr_peer_frontier_block(u64 netid)
{
    auto it = s_possession.find(netid);
    return it != s_possession.end() ? it->second.frontier_block : 0;
}

void xrr_note_peer_frontier(u64 netid, u32 frontier_block)
{
    if (frontier_block) s_possession[netid].frontier_block = frontier_block;
}

u32 xrr_mint_peer_gear_ids(u64 netid, PeerPlayerData& pd)
{
    // A previous LOAD_LEVEL to this peer may still hold reservations (the peer
    // bounced before CLIENT_READY, or the host re-sent). They are superseded —
    // dropped BEFORE the guards below, so a mint that bails can't strand them.
    xrr_drop_gear_reservations(netid);

    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host()) return 0;
    if (!g_pGameLevel || !Level().Server) return 0;

    PeerPossession& rec = s_possession[netid];
    rec.inventory.clear();
    rec.inventory.reserve(pd.inventory.size());
    rec.reserved.reserve(pd.inventory.size());

    for (auto& kv : pd.inventory)
    {
        const u16 id = xrr::idspace::host_mint_possession_id(rec.frontier_block);
        if (id == u16(-1))
        {
            Msg("![xrRazom][possess] gear mint: generator gave no id for %s — entry dropped",
                kv.second.section.c_str());
            continue;
        }
        PeerInventoryItem it = kv.second;
        it.peer_item_id = id;
        rec.inventory.emplace(static_cast<u32>(id), std::move(it));
        rec.reserved.push_back(id);
    }

    pd.inventory = rec.inventory;
    Msg("[xrRazom][possess] gear mint: %u shared ids for '%s' (frontier block %u)",
        (u32)rec.reserved.size(), pd.nickname.c_str(), rec.frontier_block);
    return static_cast<u32>(rec.reserved.size());
}

u32 xrr_reserve_recorded_gear_ids(u64 netid)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host()) return 0;
    if (!g_pGameLevel || !Level().Server) return 0;

    auto it_rec = s_possession.find(netid);
    if (it_rec == s_possession.end()) return 0;
    PeerPossession& rec = it_rec->second;
    if (rec.inventory.empty()) return 0;
    // This join already minted a bundle — those ids are reserved already.
    if (!rec.reserved.empty()) return 0;

    u32 taken = 0;
    rec.reserved.reserve(rec.inventory.size());
    for (const auto& kv : rec.inventory)
    {
        if (kv.first > 0xFFFFu) continue;
        const u16 id = static_cast<u16>(kv.first);
        if (!Level().Server->xrr_id_is_free(id))
        {
            // Stage 5 MEASUREMENT: name the squatter. Compare against the
            // at-alife-load probe — anything taken here but free there was
            // minted by the host's own level start, i.e. avoidable.
            char who[192];
            describe_id_occupant(id, who, sizeof(who));
            Msg("![xrRazom][possess] gear id %u (%s) already taken at CLIENT_READY — occupant %s",
                id, kv.second.section.c_str(), who);
            ++taken;
            ++s_gear_taken_at_ready;
            continue;
        }
        Level().Server->PerformIDgen(id);
        rec.reserved.push_back(id);
    }

    const u32 n = static_cast<u32>(rec.reserved.size());
    Msg("[xrRazom][possess] re-reserved %u recorded gear id(s) for peer %llu before the lease "
        "grant (%u already taken by the reloaded world)", n, netid, taken);
    return n;
}

u32 xrr_materialize_avatar_inventory(u64 netid, u16 avatar_id, PeerPlayerData& pd)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host() || !g_pGameLevel || !Level().Server) return 0;

    CALifeSimulator* alife = const_cast<CALifeSimulator*>(ai().get_alife());
    if (!alife) return 0;

    auto rec_it = s_possession.find(netid);
    if (rec_it == s_possession.end() || rec_it->second.inventory.empty()) return 0;
    PeerPossession& rec = rec_it->second;

    CObject* avatar = Level().Objects.net_Find(avatar_id);
    CGameObject* av_go = avatar ? smart_cast<CGameObject*>(avatar) : nullptr;
    if (!av_go)
    {
        Msg("![xrRazom][possess] materialize: avatar %u not online — peer '%s' keeps a cosmetic avatar",
            avatar_id, pd.nickname.c_str());
        return 0;
    }

    // The record is the authority for ids, not PeerDb — PeerDb is rebuilt from
    // the sidecar by every world load and its keys carry no meaning.
    pd.inventory = rec.inventory;
    xr_vector<u16> reserved;
    reserved.swap(rec.reserved);
    auto is_reserved = [&reserved](u16 id)
    {
        return std::find(reserved.begin(), reserved.end(), id) != reserved.end();
    };

    const Fvector& pos  = av_go->Position();
    const u32      lvid = av_go->ai_location().level_vertex_id();
    const u16      gvid = av_go->ai_location().game_vertex_id();

    u32 made = 0, fallback = 0;
    std::unordered_map<u32, PeerInventoryItem> rekeyed;
    rekeyed.reserve(pd.inventory.size());
    // Entries we deliberately do NOT create (their id is owned by the loaded
    // world). They stay in PeerDb at the peer's own id — see the loop below.
    std::unordered_map<u32, PeerInventoryItem> unaddressable;

    for (auto& kv : pd.inventory)
    {
        const u16 want = (kv.first <= 0xFFFFu) ? static_cast<u16>(kv.first) : u16(-1);
        XrrItemSnapshot snap = snapshot_of(kv.second);
        u16 request = want;

        if (want != u16(-1) && is_reserved(want))
        {
            // Our own reservation: hand it back to the generator so the
            // requested-id spawn below can re-reserve it. Both halves run
            // synchronously on the host main tick (§1.4).
            Level().Server->FreeID(want, 0);
        }
        else if (want != u16(-1) && !Level().Server->xrr_id_is_free(want))
        {
            // The recorded id is owned by the world we just loaded. A fresh mint
            // here used to be the answer, and it was the worst of both worlds:
            // the host re-keyed its own record to the new id and the peer was
            // never told (the mirror map is peer-side and empty here), so the
            // pair desynchronised PERMANENTLY — every later INV_ITEM_OP from the
            // peer resolved to nothing, so the avatar's copy never updated and
            // was never destroyed, the entry re-materialised and could collide
            // again on every subsequent load, and corpse-looting that avatar
            // handed a real duplicate of a stale item back into the world (a
            // surface that only exists because Stage 3 opened corpse looting).
            //
            // So don't create it. The avatar simply lacks the item, which loses
            // nothing that was not already lost: the peer still holds it, the
            // PeerDb entry below still carries it at the id the peer keys by, and
            // a rejoin re-mints it into a fresh bundle. §4.1 softcore semantics
            // are unaffected.
            char who[192];
            describe_id_occupant(want, who, sizeof(who));
            Msg("![xrRazom][possess] materialize: id %u (%s) is owned by the loaded world "
                "(occupant %s) — NOT materialised; the peer keeps it, the avatar does not",
                want, snap.section.c_str(), who);
            ++fallback;
            ++s_materialize_lost;
            unaddressable.emplace(kv.first, kv.second);
            continue;
        }

        CSE_Abstract* se = xrr_spawn_item_with_snapshot(alife, snap, pos, lvid, gvid,
                                                        avatar_id, request);
        if (!se)
        {
            Msg("![xrRazom][possess] materialize: spawn(%s) into avatar %u FAILED",
                snap.section.c_str(), avatar_id);
            continue;
        }

        // §4.6: avatar-held items are never serialized — the avatar itself is
        // flCanSave=FALSE, so a saved child would dangle. PeerDb (sidecar) is
        // the cross-session record for these.
        if (CSE_ALifeObject* ao = smart_cast<CSE_ALifeObject*>(se))
            ao->m_flags.set(CSE_ALifeObject::flCanSave, FALSE);

        xrr_defer_item_props(se->ID, snap);

        PeerInventoryItem it = kv.second;
        it.peer_item_id = se->ID;
        rekeyed.emplace(static_cast<u32>(se->ID), std::move(it));
        ++made;
    }

    // Free anything reserved but not consumed above (an entry that vanished
    // from the record between LOAD_LEVEL and now — e.g. death settlement).
    for (u16 id : reserved)
        if (rec.inventory.find(static_cast<u32>(id)) == rec.inventory.end())
            Level().Server->FreeID(id, 0);

    // The RECORD follows the entities — an entry we could not create must not be
    // re-materialised (or re-collide) on the next load. PeerDb keeps it, at the
    // peer's own id: the peer still holds the item and still keys every
    // INV_ITEM_OP by that id, so on_item_add / on_item_remove stay addressable
    // and a rejoin's xrr_mint_peer_gear_ids re-mints it into a fresh bundle.
    // A fresh mint can never land on `want` (it was taken), so no key collides.
    rec.inventory = rekeyed;
    for (auto& kv : unaddressable)
        rekeyed.emplace(kv.first, std::move(kv.second));
    pd.inventory.swap(rekeyed);
    if (made)
        s_gear_inflight[avatar_id] = Device.dwTimeGlobal + GEAR_INFLIGHT_MS;
    Msg("[xrRazom][possess] avatar %u ('%s') given a real inventory: %u item(s), "
        "%u not materialised (id owned by the loaded world, kept in PeerDb)",
        avatar_id, pd.nickname.c_str(), made, fallback);
    return made;
}

bool xrr_avatar_gear_pending(u16 avatar_id)
{
    auto it = s_gear_inflight.find(avatar_id);
    if (it == s_gear_inflight.end()) return false;
    if (Device.dwTimeGlobal >= it->second)
    {
        s_gear_inflight.erase(it);
        return false;
    }
    return true;
}

void xrr_drop_gear_reservations(u64 netid)
{
    auto it = s_possession.find(netid);
    if (it == s_possession.end()) return;
    PeerPossession& rec = it->second;
    if (!rec.reserved.empty())
    {
        if (g_pGameLevel && Level().Server)
            for (u16 id : rec.reserved)
                Level().Server->FreeID(id, 0);
        Msg("[xrRazom][possess] released %u un-materialized gear reservation(s) of peer %llu",
            (u32)rec.reserved.size(), netid);
        rec.reserved.clear();
    }
    // The id↔item record goes with them: whatever replaces it is minted fresh.
    // The peer's reported frontier survives — it describes the peer's world,
    // not this bundle, and re-deriving it would cost a whole session.
    rec.inventory.clear();
}

void xrr_drop_all_gear_reservations()
{
    for (auto& kv : s_possession)
        xrr_drop_gear_reservations(kv.first);
    s_possession.clear();   // session over — the frontier goes too
}

void xrr_forget_gear_reservations()
{
    u32 n = 0;
    for (auto& kv : s_possession)
    {
        n += static_cast<u32>(kv.second.reserved.size());
        kv.second.reserved.clear();   // forget ONLY the generator marks
    }
    if (n)
        Msg("[xrRazom][possess] forgetting %u gear reservation(s) after alife load — the rebuilt "
            "generator never allocated them (id records kept for continuity)", n);
}

// Host: re-take every recorded gear id the instant the new generator exists.
//
// This runs from xrr_on_alife_load, i.e. the moment CALifeStorageManager::load
// returns (alife_update_manager.cpp:318). That is the earliest point at which a
// reservation can mean anything, and the only point at which it is guaranteed to
// succeed: every saved object was just re-run through PerformIDgen
// (alife_storage_manager.cpp:157), so the generator's allocated set is EXACTLY
// the save's ids, and nothing else has minted yet — Level().OnAlifeSimulatorLoaded()
// is the next statement. Avatar-held gear is flCanSave=FALSE, so it is never in
// the save; every recorded id is therefore free here by construction.
//
// It used to run at CLIENT_READY instead (xrr_reserve_recorded_gear_ids, still
// called there as a no-op second chance). Measured across a 7-entry session:
// 0 of 5278 recorded ids were taken at THIS seam, while 69 had been taken by
// CLIENT_READY — the host's own level start mints into the free list in between,
// and every one of those 69 cost an item its identity silently (the host re-keyed
// its record and the peer was never told). Deferred-state seam #2: a reservation
// belongs to one generator instance, so it has to be re-made the instant that
// instance appears, not a join later.
void xrr_reserve_gear_ids_at_alife_load()
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host() || !g_pGameLevel || !Level().Server) return;

    for (auto& rec_kv : s_possession)
    {
        PeerPossession& rec = rec_kv.second;
        if (rec.inventory.empty()) continue;
        // xrr_forget_gear_reservations() runs immediately before us at this same
        // seam, so `reserved` is empty and nothing here can double-reserve.
        if (!rec.reserved.empty()) continue;

        // A save load is about to re-mint this peer's whole bundle from the
        // world being loaded (flush_pending_save_load_notify, a few statements
        // later at this same seam). The ids in the record describe the world we
        // just LEFT, so re-reserving them is work we immediately undo — and,
        // worse, every one the loaded save happens to own was counted as an id
        // collision, which is how a perfectly healthy save load reported
        // "taken_at_load=2330" next to "not_materialised=0".
        if (mgr->save_load_notify_pending(rec_kv.first))
        {
            Msg("[xrRazom][possess] gear ids: peer %llu is re-minting its bundle for the loaded "
                "save — %u recorded id(s) left alone", rec_kv.first, (u32)rec.inventory.size());
            continue;
        }

        u32 taken = 0;
        rec.reserved.reserve(rec.inventory.size());
        for (const auto& kv : rec.inventory)
        {
            if (kv.first > 0xFFFFu) continue;
            const u16 id = static_cast<u16>(kv.first);
            if (!Level().Server->xrr_id_is_free(id))
            {
                // Save-resident: the loaded world legitimately owns this id.
                // Unavoidable by ordering — the materialise fallback handles it.
                ++taken;
                ++s_gear_taken_at_load;
                if (taken <= 8)
                {
                    char who[192];
                    describe_id_occupant(id, who, sizeof(who));
                    Msg("![xrRazom][possess] gear id %u (%s) already taken AT ALIFE LOAD — occupant %s",
                        id, kv.second.section.c_str(), who);
                }
                continue;
            }
            Level().Server->PerformIDgen(id);
            rec.reserved.push_back(id);
            ++s_gear_probed_at_load;
        }
        Msg("[xrRazom][possess] gear ids re-taken at alife load: peer %llu — %u reserved, "
            "%u already owned by the loaded save", rec_kv.first,
            (u32)rec.reserved.size(), taken);
    }
}

void xrr_record_avatar_item(u64 netid, u16 avatar_id, u16 item_id,
                            const PeerInventoryItem& item)
{
    // Only what the avatar physically holds: a container/trade/gift ADD names an
    // id with no host entity behind it (Stage 3), and recording those would make
    // the next materialise spawn items the peer got through a channel that hasn't
    // been migrated yet.
    if (!avatar_held_item(avatar_id, item_id)) return;

    auto rec_it = s_possession.find(netid);
    if (rec_it == s_possession.end()) return;

    PeerInventoryItem copy = item;
    copy.peer_item_id = item_id;
    rec_it->second.inventory[static_cast<u32>(item_id)] = std::move(copy);
}

void xrr_forget_avatar_item(u64 netid, u16 item_id)
{
    auto rec_it = s_possession.find(netid);
    if (rec_it == s_possession.end()) return;
    rec_it->second.inventory.erase(static_cast<u32>(item_id));
}

bool xrr_avatar_holds_item(u16 avatar_id, u16 item_id, pcstr section)
{
    CInventoryItem* itm = avatar_held_item(avatar_id, item_id);
    if (!itm) return false;
    if (section && *section && xr_strcmp(itm->object().cNameSect().c_str(), section) != 0)
    {
        Msg("![xrRazom][possess] avatar %u holds %s at id %u, not the %s the peer named — "
            "id diverged, treating as not held", avatar_id,
            itm->object().cNameSect().c_str(), item_id, section);
        return false;
    }
    return true;
}

bool xrr_destroy_avatar_item(u16 avatar_id, u16 item_id, u8 reason)
{
    CInventoryItem* itm = avatar_held_item(avatar_id, item_id);
    if (!itm) return false;   // already re-homed by another channel, or never ours

    static const char* kReason[] = { "consumed", "depleted", "transferred" };
    Msg("[xrRazom][possess] avatar %u drops %s(%u) — %s", avatar_id,
        itm->object().cNameSect().c_str(), item_id,
        reason < 3 ? kReason[reason] : "?");
    xrr_release_entity(item_id);
    return true;
}

void xrr_mutate_avatar_item(u16 avatar_id, u16 item_id, u16 field_mask,
                            const PeerInventoryItem& diff)
{
    // SLOT / PLACE are the avatar's ONLY un-applied fields (see below) and they
    // are also the bulk of the traffic: the peer's post-restore equip sweep
    // sends one per item — 476 of 492 mutates in a measured join. Skipping them
    // here avoids a from_item + apply_to round trip per item at the heaviest
    // moment of the join.
    if (0 == (field_mask & ~u16(INV_F_SLOT | INV_F_PLACE))) return;

    CInventoryItem* itm = avatar_held_item(avatar_id, item_id);
    if (!itm) return;

    const CALifeSimulator* alife = ai().get_alife();
    CSE_Abstract* se = alife ? alife->objects().object(item_id, true) : nullptr;
    if (!se) return;

    // Merge the diff onto the item's current state, then reuse the transfer
    // helper's refresh: it writes BOTH representations (CSE — what a host save
    // serializes — and the live object).
    XrrItemSnapshot snap = XrrItemSnapshot::from_item(itm);
    if (field_mask & INV_F_CONDITION)      snap.condition      = diff.condition;
    if (field_mask & INV_F_COUNT)          snap.ammo_count     = diff.count;
    if (field_mask & INV_F_AMMO_ELAPSED)   snap.ammo_elapsed   = diff.ammo_elapsed;
    if (field_mask & INV_F_AMMO_TYPE)      snap.ammo_type      = diff.ammo_type;
    if (field_mask & INV_F_GL_GRENADES)    snap.gl_grenades    = diff.gl_grenades;
    if (field_mask & INV_F_ADDON_STATE)    snap.addon_state    = diff.addon_state;
    if (field_mask & INV_F_REMAINING_USES) snap.remaining_uses = diff.remaining_uses;
    if (field_mask & INV_F_UPGRADES)
    {
        snap.upgrades.clear();
        snap.upgrades.reserve(diff.upgrades.size());
        for (const auto& upg : diff.upgrades)
            snap.upgrades.emplace_back(upg);
    }
    if (field_mask & INV_F_SE_DATA)        snap.se_data_blob   = diff.se_data_blob;

    // SLOT / PLACE are deliberately NOT applied: the avatar's visible loadout is
    // owned by the equip channel (PLAYER_EQUIPPED → ensure_weapon →
    // reconcile_active_weapon), which slots the active item itself.
    apply_refresh(se, itm, snap);
}

// ── Deferred materialisation + §4.1 death settlement ────────────────────────

namespace
{
    struct PendingSettle { u16 item_id; u64 netid; u32 frame; };
    xr_vector<PendingSettle> s_pending_settles;

    // Avatars whose inventory is waiting for their client object to exist.
    struct PendingMaterialize { u64 netid; u16 avatar_id; u32 deadline; };
    xr_vector<PendingMaterialize> s_pending_materialize;

    // Generous: the avatar's spawn event is processed within a frame or two,
    // but a join drain can be busy. A miss is loud, not silent.
    constexpr u32 MATERIALIZE_TIMEOUT_MS = 15000;
}

void xrr_queue_avatar_materialize(u64 netid, u16 avatar_id)
{
    for (auto& e : s_pending_materialize)
        if (e.netid == netid) { e.avatar_id = avatar_id; e.deadline = Device.dwTimeGlobal + MATERIALIZE_TIMEOUT_MS; return; }
    s_pending_materialize.push_back({ netid, avatar_id, Device.dwTimeGlobal + MATERIALIZE_TIMEOUT_MS });
    // Arm the fallback-suppression window NOW, not at materialise time: the
    // weapon-arm drain runs every tick from here on and would otherwise
    // fallback-spawn the active weapon while we are still waiting.
    s_gear_inflight[avatar_id] = Device.dwTimeGlobal + MATERIALIZE_TIMEOUT_MS + GEAR_INFLIGHT_MS;
}

void xrr_note_avatar_item_reject(u16 item_id, u16 parent_id)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host() || !mgr->is_session_active()) return;
    if (!xrr_is_player_dummy(parent_id)) return;

    // Only a DEAD avatar settles: a live peer moving its own gear is ordinary
    // possession churn, reported over INV_ITEM_OP by the peer itself.
    CObject* av = g_pGameLevel ? Level().Objects.net_Find(parent_id) : nullptr;
    CEntityAlive* alive = av ? smart_cast<CEntityAlive*>(av) : nullptr;
    if (!alive || alive->g_Alive()) return;

    const u64 netid = mgr->player_dummy_netid(parent_id);
    if (!netid) return;

    s_pending_settles.push_back({ item_id, netid, Device.dwFrame });
}

void xrr_tick_possession()
{
    XrrNetManager* mgr = XrrNetManager::get();

    // ── Deferred avatar materialisation ─────────────────────────────────────
    if (!s_pending_materialize.empty() && mgr && g_pGameLevel)
    {
        auto done = std::remove_if(s_pending_materialize.begin(), s_pending_materialize.end(),
            [mgr](const PendingMaterialize& p)
            {
                CObject* av = Level().Objects.net_Find(p.avatar_id);
                if (!av || av->getDestroy())
                {
                    if (Device.dwTimeGlobal < p.deadline) return false;   // keep waiting
                    Msg("![xrRazom][possess] materialize: avatar %u never came online — "
                        "peer keeps a cosmetic avatar this session", p.avatar_id);
                    return true;
                }
                xr_string nick = mgr->get_player_manager()->peer_nickname(p.netid);
                PeerPlayerData* pd = nick.empty() ? nullptr : mgr->peer_db().find(nick.c_str());
                if (!pd)
                {
                    Msg("![xrRazom][possess] materialize: no PeerDb entry for peer %llu — skipped", p.netid);
                    return true;
                }
                xrr_materialize_avatar_inventory(p.netid, p.avatar_id, *pd);
                return true;
            });
        s_pending_materialize.erase(done, s_pending_materialize.end());
    }

    // ── Death settlement ────────────────────────────────────────────────────
    if (s_pending_settles.empty()) return;

    const CALifeSimulator* alife = ai().get_alife();

    auto dead = std::remove_if(s_pending_settles.begin(), s_pending_settles.end(),
        [&](const PendingSettle& p)
        {
            if (p.frame >= Device.dwFrame) return false;   // decide next frame
            if (!mgr || !alife) return true;

            // Survived the frame → genuinely looted off the corpse. Gone →
            // this was the rejoin GE_DESTROY cascade tearing the avatar down;
            // the record stays and the restore re-mints it (§4.1 case 2).
            if (!alife->objects().object(p.item_id, true))
                return true;

            xr_string nick = mgr->get_player_manager()->peer_nickname(p.netid);
            if (nick.empty()) return true;
            PeerPlayerData* pd = mgr->peer_db().find(nick.c_str());
            if (!pd) return true;

            auto it = pd->inventory.find(static_cast<u32>(p.item_id));
            if (it == pd->inventory.end()) return true;
            Msg("[xrRazom][possess] settlement: %s(%u) looted off '%s' corpse — PeerDb entry erased",
                it->second.section.c_str(), p.item_id, nick.c_str());
            pd->inventory.erase(it);
            return true;
        });
    s_pending_settles.erase(dead, s_pending_settles.end());
}
