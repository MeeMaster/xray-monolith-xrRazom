#include "stdafx.h"
#include "pch_script.h"
#include "xrr_pending_restore.h"
#include "xrr_player_sync.h"   // XrrPlayerSyncState
#include "../sync/xrr_container_sync.h"   // xrr_defer_item_props
#include "../sync/xrr_item_snapshot.h"
#include "../sync/xrr_entity_release.h"   // xrr_release_entity (online-safe GE_DESTROY)
#include "../sync/xrr_mirror_map.h"       // xrr_adopt_host_id (shared ID space)
#include "../sync/xrr_peer_pstor.h"       // xrr_peer_mdata_apply
#include "Actor.h"
#include "Inventory.h"
#include "Weapon.h"
#include "ai_object_location.h"
#include "ai_space.h"
#include "alife_simulator.h"
#include "alife_object_registry.h"
#include "xrServer.h"
#include "xrMessages.h"
#include "xrServer_Objects_ALife_Items.h"
#include "xrServer_Objects_ALife_Monsters.h"   // CSE_ALifeCreatureActor (world-create injection)
#include "actor_defs.h"
#include "script_engine.h"

void XrrPendingRestore::set(xr_vector<PeerInventoryItem>&& inv, u32 money,
                            u8 slot, bool authoritative)
{
    m_inventory     = std::move(inv);
    m_money         = money;
    m_equip_slot    = slot;
    m_authoritative = authoritative;
    m_injected      = 0;
}

void XrrPendingRestore::set_quickslots(const xr_string slots[4])
{
    for (int i = 0; i < 4; ++i)
        m_quickslots[i] = slots[i];
    m_has_quickslots = true;
}

void XrrPendingRestore::set_mdata(xr_vector<u8>&& blob)
{
    m_mdata         = std::move(blob);
    m_mdata_pending = true;
}

void XrrPendingRestore::clear()
{
    m_inventory.clear();
    m_money = 0;
    m_mdata.clear();
    m_mdata_pending = false;
    m_equip_slot       = 0;
    m_equip_frames     = 0;
    m_settle_frames    = 0;
    m_holster_frames   = 0;
    m_authoritative    = false;
    m_injected         = 0;
    m_slot_assignments.clear();
    for (int i = 0; i < 4; ++i)
        m_quickslots[i].clear();
    m_has_quickslots = false;
}

bool XrrPendingRestore::has_pending() const
{
    return !m_inventory.empty() || m_money > 0 || m_has_quickslots || m_mdata_pending
        || m_equip_frames > 0 || m_holster_frames > 0;
}

void XrrPendingRestore::tick(XrrPlayerSyncState& sync_state)
{
    // First: try_restore spawns into the live actor below, and each spawn
    // raises item_to_slot.
    if (m_mdata_pending)
        try_apply_mdata();
    if (!m_inventory.empty() || m_money > 0 || m_has_quickslots)
        try_restore();
    if (m_equip_frames > 0 || m_holster_frames > 0)
        try_deferred_equip(sync_state);
}

void XrrPendingRestore::apply_quickslots()
{
    for (int i = 0; i < 4; ++i)
    {
        xr_strcpy(ACTOR_DEFS::g_quick_use_slots[i],
                   sizeof(ACTOR_DEFS::g_quick_use_slots[i]),
                   m_quickslots[i].c_str());
        m_quickslots[i].clear();
    }
    m_has_quickslots = false;
    Msg("[xrRazom] Quickslots restored: [%s] [%s] [%s] [%s]",
        ACTOR_DEFS::g_quick_use_slots[0], ACTOR_DEFS::g_quick_use_slots[1],
        ACTOR_DEFS::g_quick_use_slots[2], ACTOR_DEFS::g_quick_use_slots[3]);
}

// Shared by both spawn paths: bundle entry → CSE fields the engine reads in
// net_Spawn. Mirrors the bake in xrr_spawn_item_with_snapshot.
static void bake_bundle_entry(CSE_Abstract* se, const PeerInventoryItem& item)
{
    if (CSE_ALifeInventoryItem* ii = se->cast_inventory_item())
    {
        ii->m_fCondition = item.condition;
        for (const auto& upg : item.upgrades)
            ii->add_upgrade(upg.c_str());
    }

    if (CSE_ALifeItemAmmo* ammo_se = se->cast_item_ammo())
        ammo_se->a_elapsed = item.count;
    else if (CSE_ALifeItemWeapon* wpn_se = se->cast_item_weapon())
    {
        wpn_se->a_elapsed = item.ammo_elapsed;
        wpn_se->ammo_type = item.ammo_type;   // loaded ammo index — engine reads E->ammo_type in net_Spawn
        wpn_se->m_addon_flags.assign(item.addon_state);
        // Underbarrel GL grenade — net_Spawn reads a_elapsed_grenades into
        // iAmmoElapsed2/m_ammoType2 (WeaponMagazinedWGrenade.cpp). Packed byte
        // is type<<6 | count, matching grenade_count_t::pack_to_byte.
        wpn_se->a_elapsed_grenades.unpack_from_byte(item.gl_grenades);
    }
}

// Post-online reconcile payload for the client-only fields the spawn packet
// can't carry (CEatableItem uses, the live GL round) + the se_object blob.
// deadline_ms: the world-create injection queues before the level exists and
// the drain only runs once the game is live, so its entries must outlive the
// whole load; runtime restores keep the 2 s default.
static void defer_bundle_props(u16 item_id, const PeerInventoryItem& item,
                               u32 deadline_ms = 2000)
{
    XrrItemSnapshot snap;
    snap.section        = item.section;
    snap.condition      = item.condition;
    snap.ammo_count     = item.count;
    snap.ammo_elapsed   = item.ammo_elapsed;
    snap.ammo_type      = item.ammo_type;
    snap.remaining_uses = item.remaining_uses;
    snap.addon_state    = item.addon_state;
    snap.gl_grenades    = item.gl_grenades;
    snap.upgrades.reserve(item.upgrades.size());
    for (const auto& upg : item.upgrades)
        snap.upgrades.emplace_back(upg);
    snap.se_data_blob = item.se_data_blob;   // per-item Lua se_object data
    xrr_defer_item_props(item_id, std::move(snap), u16(-1), deadline_ms);
}

void XrrPendingRestore::apply_mdata(bool live_world)
{
    if (!m_mdata_pending) return;
    m_mdata_pending = false;
    xrr_peer_mdata_apply(ai().script_engine().lua(), m_mdata, live_world);
    m_mdata.clear();
}

// Both earlier seams missed: the gear takes the post-online path, so the blob
// goes just ahead of its first spawn, into a world whose mods have run.
void XrrPendingRestore::try_apply_mdata()
{
    CActor* actor = Actor();
    if (!actor || !actor->g_Alive()) return;
    apply_mdata(true);
}

void XrrPendingRestore::inject_at_world_create()
{
    // Ahead of the early returns: the blob applies whether or not gear does.
    apply_mdata(false);

    if (m_inventory.empty()) return;
    if (!ai().get_alife()) return;

    CALifeSimulatorBase* alife = const_cast<CALifeSimulator*>(ai().get_alife());

    // Actor id is 0 by construction (the graph actor). It must still be OFFLINE:
    // add_online_impl walks `children` when the actor goes online, so a child
    // added after that would never reach the client inventory.
    // (objects() is protected on the base — go through the const simulator.)
    CSE_Abstract* se_actor = ai().get_alife()->objects().object(0, true);
    CSE_ALifeCreatureActor* actor_se = se_actor ? smart_cast<CSE_ALifeCreatureActor*>(se_actor) : nullptr;
    if (!actor_se || actor_se->m_bOnline) return;

    const Fvector& pos  = actor_se->o_Position;
    const u32      lvid = actor_se->m_tNodeID;
    const auto     gvid = actor_se->m_tGraphID;

    u32 adopted = 0, fallback = 0;
    for (const auto& item : m_inventory)
    {
        // Shared ID space: the bundle key is the host's id for this item. Probe
        // it; a failure is telemetry, not breakage — the item still restores,
        // its id just isn't shared (§Stage 1).
        const u16 want = xrr_adopt_host_id(item.peer_item_id, item.section.c_str());
        if (want == u16(-1)) ++fallback;

        CSE_Abstract* se = alife->spawn_item(item.section.c_str(), pos, lvid, gvid,
                                             actor_se->ID, true, want);
        if (!se) continue;

        bake_bundle_entry(se, item);
        // 120 s: the drain is gated on game_live, which is a whole level load
        // and precache away. Entries are removed as soon as they apply, so the
        // long window costs nothing.
        defer_bundle_props(se->ID, item, 120000);
        ++adopted;
    }

    m_injected = adopted;
    Msg("[xrRazom] Gear injected at world-create: %u of %u bundle entries as actor children "
        "(%u id fallback(s)) — actor comes online carrying them",
        adopted, (u32)m_inventory.size(), fallback);
}

void XrrPendingRestore::try_restore()
{
    if (m_inventory.empty() && m_money == 0)
    {
        // Quickslots-only restore (inventory kept across the transition, layout
        // shipped alone) used to strand here forever — apply before bailing.
        if (m_has_quickslots)
            apply_quickslots();
        return;
    }

    CActor* actor = Actor();
    if (!actor || !actor->g_Alive()) return;
    if (!ai().get_alife()) return;

    CALifeSimulatorBase* alife = const_cast<CALifeSimulator*>(ai().get_alife());
    const Fvector& pos = actor->Position();
    u32 lvid = actor->ai_location().level_vertex_id();
    GameGraph::_GRAPH_ID gvid = actor->ai_location().game_vertex_id();
    u16 parent_id = actor->ID();

    // ── Additive reconciliation ──────────────────────────────────────────────
    // The bundle is a FLOOR, not an authority.  The engine re-assigns
    // CGameObject::IDs on every reload, so peer_item_id can't match live items
    // — we match by section instead.  Spawn only what's missing and NEVER
    // remove a live item: the host's PeerDb is known to drift behind the peer
    // (it issues a full REQUEST_INVENTORY whenever it sees a MUTATE for an item
    // it never registered), so a removing reconciler would delete items the
    // host hasn't caught up on yet.  Outcomes:
    //   • all sections already present (engine kept inventory) -> spawned == 0,
    //     leave money/loadout untouched and bail.
    //   • some/all sections missing (same-level wipe) -> refill the gap.
    xr_map<xr_string, u32> live_counts;
    for (PIItem pi : actor->inventory().m_all)
    {
        if (pi)
            ++live_counts[pi->object().cNameSect().c_str()];
    }

    u32 spawned = 0;
    for (const auto& item : m_inventory)
    {
        // Already present?  Charge it against the live budget and leave the
        // (fresher) live item alone — don't overwrite its condition/ammo.
        u32& live = live_counts[item.section];
        if (live > 0)
        {
            --live;
            continue;
        }

        // Spawn_Write below w_begin()s the packet itself — no manual header.
        NET_Packet packet;

        // Shared ID space (§3.1 online-parent path): the bundle key is the
        // host's id for this item — probe it FIRST and build the temp at that
        // id, so both machines name the same entity and no id is drawn to be
        // thrown away. A failed probe returns 0xffff, which is spawn_item's own
        // "vanilla fresh" value, so the fallback needs no branch: the item still
        // restores, at a fresh id, logged by xrr_adopt_host_id.
        const u16 want = xrr_adopt_host_id(item.peer_item_id, item.section.c_str());

        CSE_Abstract* tmp = alife->spawn_item(
            item.section.c_str(), pos, lvid, gvid, parent_id, false, want);
        if (!tmp) continue;

        bake_bundle_entry(tmp, item);

        const u16 tmp_id = tmp->ID;
        tmp->Spawn_Write(packet, FALSE);
        alife->server().FreeID(tmp_id, 0);
        F_entity_Destroy(tmp);

        ClientID clientID;
        clientID.set(0xffff);

        u16 dummy;
        packet.r_begin(dummy);
        VERIFY(dummy == M_SPAWN);

        CSE_Abstract* se = alife->server().Process_spawn(packet, clientID);
        if (!se) continue;
        ++spawned;

        // CEatableItem::m_iRemainingUses lives on the client-side CGameObject,
        // not the server entity — so it can't ride the spawn packet.  Queue a
        // deferred apply that fires after the item comes online (same pattern
        // container/trader/NPC-join sync uses).  Without this a partially-drunk
        // purified water restores with full charges.
        defer_bundle_props(se->ID, item);
    }

    // ── Authoritative replace (in-game save-load only) ───────────────────────
    // The additive pass above NEVER removes a live item — correct for a normal
    // transition, where the bundle is the peer's own inventory and the host's
    // PeerDb may lag behind. But a save-load ships the loaded save's COMPLETE
    // inventory, while the peer arrives still carrying the loadout from the
    // session it loaded OUT of (the engine's ChangeLevel preserves it). Without
    // removal those two loadouts union into duplicate gear. So, ONLY when the
    // host flagged this restore authoritative, drop every live item the bundle
    // didn't account for: after the spawn loop, live_counts holds — per section —
    // the count of live copies no bundle entry matched. Collect IDs first; the
    // GE_DESTROY behind xrr_release_entity is async and must not invalidate
    // m_all mid-walk.
    if (m_authoritative)
    {
        xr_vector<u16> contaminants;
        for (PIItem pi : actor->inventory().m_all)
        {
            if (!pi) continue;
            u32& rem = live_counts[pi->object().cNameSect().c_str()];
            if (rem == 0) continue;
            contaminants.push_back(static_cast<u16>(pi->object().ID()));
            --rem;
        }
        for (u16 id : contaminants)
            xrr_release_entity(id);
        if (!contaminants.empty())
            Msg("[xrRazom] Authoritative restore: removed %u stale item(s) absent from the loaded save's bundle",
                (u32)contaminants.size());
    }

    // Nothing was missing — the peer kept its inventory across the transition.
    // Leave money, slot layout and quickslots exactly as the live actor has
    // them: the bundle's money may lag the peer's earnings, and re-running the
    // equip pass would needlessly un-slot/re-slot an already-correct loadout.
    // NOT the same as an injected restore: there the bundle items are live
    // because THIS restore put them there at world-create, so money, quickslots
    // and the equip pass still have to run.
    if (spawned == 0 && m_injected == 0 && !m_inventory.empty())
    {
        Msg("[xrRazom] Inventory reconcile: all %u bundle entries already present — no-op",
            (u32)m_inventory.size());
        m_inventory.clear();
        m_money          = 0;
        m_has_quickslots = false;
        return;
    }

    // A wipe (or partial wipe) was refilled — restore the rest of the
    // authoritative state so it matches.
    if (m_money > 0)
    {
        actor->set_money(m_money, false);
        Msg("[xrRazom] Inventory reconcile: set money to %u", m_money);
    }

    Msg("[xrRazom] Inventory reconcile: spawned %u of %u bundle entries (%u already injected at world-create)",
        spawned, (u32)m_inventory.size(), m_injected);

    m_slot_assignments.clear();
    for (const auto& item : m_inventory)
    {
        if (item.place == 1 || item.place == 2) // eItemPlaceSlot or eItemPlaceBelt
            m_slot_assignments.push_back({item.section, item.slot, item.place});
    }
    if (!m_slot_assignments.empty())
        Msg("[xrRazom] Saved %u slot/belt assignments for deferred equip",
            (u32)m_slot_assignments.size());

    m_inventory.clear();
    m_money = 0;
    m_injected = 0;

    if (m_has_quickslots)
        apply_quickslots();

    m_equip_frames = 3;
}

void XrrPendingRestore::try_deferred_equip(XrrPlayerSyncState& sync_state)
{
    // Persistent weapon un-slot window
    if (m_holster_frames > 0)
    {
        --m_holster_frames;
        CActor* actor = Actor();
        if (actor && actor->g_Alive() && !m_slot_assignments.empty())
        {
            CInventory& inv = actor->inventory();
            for (u16 s = KNIFE_SLOT; s <= inv.LastSlot(); ++s)
            {
                bool has_assignment = false;
                for (const auto& a : m_slot_assignments)
                    if (a.place == 1 && a.slot == s) { has_assignment = true; break; }
                if (has_assignment) continue;

                PIItem si = inv.ItemFromSlot(s);
                if (!si) continue;
                if (smart_cast<CWeapon*>(&si->object()))
                {
                    inv.Ruck(si);
                    Msg("[xrRazom] Holster window: moved %s from slot %u to ruck",
                        si->object().cNameSect().c_str(), s);
                }
            }
        }
        if (m_holster_frames == 0)
        {
            m_slot_assignments.clear();
            m_equip_slot = 0;
            // Post-restore rekey: items are spawned, equipped, and the
            // holster window has settled. Force a PLAYER_INVENTORY snapshot
            // so host rebuilds its PeerDb map with the NEW peer-side
            // CGameObject::IDs assigned by Process_spawn — pre-restore IDs
            // are stale once try_restore re-creates the inventory.
            sync_state.inv_force_send = true;
            // And one PLAYER_EQUIPPED: the equip poll was suppressed for the
            // whole restore, and the only snapshot sent so far (send_full's)
            // predates it — without a forced resend the dressed visual never
            // ships when the poll baseline seeds after the restore.
            sync_state.equipped_force_send = true;
        }
    }

    // One-shot equip pass
    if (m_equip_frames <= 0) return;
    if (--m_equip_frames > 0) return;

    CActor* actor = Actor();
    if (!actor || !actor->g_Alive()) return;

    // An assignment-less bundle is a placement data gap (fresh-character
    // template, PeerDb drift), not "everything belongs in the ruck" — leave
    // the engine's auto-equip alone. The holster window still runs so the
    // post-restore rekey snapshot fires; its weapon sweep is gated on
    // assignments existing and stays inert.
    if (m_slot_assignments.empty())
    {
        Msg("[xrRazom] Deferred equip: no slot/belt assignments — placement left as-is");
        m_holster_frames = 15;
        return;
    }

    CInventory& inv = actor->inventory();

    // Nothing may be active or mid-switch while the pass moves items: Activate()
    // reads an active slot as a shown item, so a target re-slotted while its
    // own hide is in flight ends hidden with the slot still marked active. Take
    // auto-activated whichever weapon spawned first — take it down the way a
    // manual switch does and let Update finish before touching a slot.
    if (inv.GetActiveSlot() != NO_ACTIVE_SLOT || inv.GetNextActiveSlot() != NO_ACTIVE_SLOT)
    {
        if (inv.GetNextActiveSlot() != NO_ACTIVE_SLOT)
            inv.Activate(NO_ACTIVE_SLOT);
        if (++m_settle_frames < 120)
        {
            m_equip_frames = 1;
            return;
        }
        Msg("![xrRazom] Deferred equip: active slot never cleared (%u frames) — proceeding",
            (u32)m_settle_frames);
    }
    m_settle_frames = 0;

    // Phase 1: un-slot everything the record does not place there. Take slots
    // each item into its base slot as it spawns, and an outfit the peer had
    // stowed comes online worn — the record is what says otherwise. An
    // occupant the record does place there stays put.
    u32 cleared = 0;
    for (u16 s = KNIFE_SLOT; s <= inv.LastSlot(); ++s)
    {
        PIItem si = inv.ItemFromSlot(s);
        if (!si) continue;
        bool keep = false;
        for (const auto& a : m_slot_assignments)
            if (a.place == 1 && a.slot == s && a.section == si->object().cNameSect().c_str())
            { keep = true; break; }
        if (keep) continue;
        inv.Ruck(si);
        ++cleared;
    }

    // Phase 2a: Slot items FIRST. Armor specifically must equip before
    // artifacts get belted — the bare actor has ZERO artifact-belt slots;
    // outfits unlock them. Belting any artifact before armor fails
    // unconditionally. Stat order ("artifacts before armor") is the
    // player's setup-time preference, not a restore-time constraint —
    // Anomaly recalculates artifact stats on each equip regardless of
    // armor state.
    u32 slotted = 0, belted = 0;
    for (const auto& a : m_slot_assignments)
    {
        if (a.place != 1) continue;
        for (PIItem pi : inv.m_all)
        {
            if (!pi) continue;
            if (a.section != pi->object().cNameSect().c_str()) continue;
            if (pi->CurrPlace() == eItemPlaceSlot) continue;
            if (inv.Slot(a.slot, pi, true))
            {
                ++slotted;
                Msg("[xrRazom] Deferred equip: slotted %s → slot %u", a.section.c_str(), a.slot);
            }
            break;
        }
    }

    // Phase 2b: Belt items (artifacts, grenades) — armor now equipped so
    // the belt's full artifact-slot count is available.
    for (const auto& a : m_slot_assignments)
    {
        if (a.place != 2) continue;
        for (PIItem pi : inv.m_all)
        {
            if (!pi) continue;
            if (a.section != pi->object().cNameSect().c_str()) continue;
            if (pi->CurrPlace() == eItemPlaceBelt) continue;
            if (inv.Belt(pi))
            {
                ++belted;
                Msg("[xrRazom] Deferred equip: belted %s", a.section.c_str());
            }
            break;
        }
    }

    // The active slot last, through the engine's own switch — nothing is active
    // by now, so Activate() queues it and Update shows it. A bundle with no
    // active slot matches no assignment and leaves the hands empty.
    for (const auto& a : m_slot_assignments)
        if (a.place == 1 && a.slot == m_equip_slot)
        {
            inv.Activate(m_equip_slot);
            break;
        }

    m_holster_frames = 15;

    Msg("[xrRazom] Deferred equip: cleared %u slots, slotted %u, belted %u (active_slot=%u, assignments=%u)",
        cleared, slotted, belted, m_equip_slot, (u32)m_slot_assignments.size());
}
