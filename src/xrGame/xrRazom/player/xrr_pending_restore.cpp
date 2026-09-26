#include "stdafx.h"
#include "pch_script.h"
#include "xrr_pending_restore.h"
#include "xrr_player_sync.h"   // XrrPlayerSyncState
#include "../sync/xrr_container_sync.h"   // xrr_defer_item_props
#include "../sync/xrr_item_snapshot.h"
#include "../sync/xrr_item_se_data.h"     // xrr_read_item_se_data (riders at world-create)
#include "../core/xrr_buf.h"              // XrrReader
#include "../sync/xrr_mirror_map.h"       // xrr_adopt_host_id (shared ID space)
#include "../sync/xrr_peer_mdata.h"       // xrr_peer_mdata_apply
#include "Actor.h"
#include "Inventory.h"
#include "Weapon.h"
#include "ai_space.h"
#include "alife_simulator.h"
#include "alife_object_registry.h"
#include "xrServer_Objects_ALife_Items.h"
#include "xrServer_Objects_ALife_Monsters.h"   // CSE_ALifeCreatureActor (world-create injection)
#include "actor_defs.h"
#include "script_engine.h"

void XrrPendingRestore::set(xr_vector<PeerInventoryItem>&& inv, u32 money, u8 slot)
{
    m_inventory  = std::move(inv);
    m_money      = money;
    m_equip_slot = slot;
}

void XrrPendingRestore::set_quickslots(const xr_string slots[4])
{
    for (int i = 0; i < 4; ++i)
        m_quickslots[i] = slots[i];
    m_has_quickslots = true;
}

void XrrPendingRestore::set_mdata(xr_vector<u8>&& blob, u64 at)
{
    m_mdata         = std::move(blob);
    m_mdata_at      = at;
    m_mdata_pending = true;
}

void XrrPendingRestore::clear()
{
    m_inventory.clear();
    m_money = 0;
    m_mdata.clear();
    m_mdata_at      = 0;
    m_mdata_pending = false;
    m_equip_slot       = 0;
    m_equip_frames     = 0;
    m_settle_frames    = 0;
    m_holster_frames   = 0;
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
    if (m_money > 0 || m_has_quickslots)
        apply_money_and_quickslots();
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

// Bundle entry → CSE fields the engine reads in net_Spawn. Mirrors the bake in
// xrr_spawn_item_with_snapshot.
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
        wpn_se->m_cur_scope = item.scope_index;
        // Underbarrel GL grenade — net_Spawn reads a_elapsed_grenades into
        // iAmmoElapsed2/m_ammoType2 (WeaponMagazinedWGrenade.cpp). Packed byte
        // is type<<6 | count, matching grenade_count_t::pack_to_byte.
        wpn_se->a_elapsed_grenades.unpack_from_byte(item.gl_grenades);
    }
}

// Post-online payload for the client-only fields the spawn packet can't carry
// (CEatableItem uses, the live GL round). 120 s: queued before the level
// exists, and the drain is gated on game_live — a whole level load and
// precache away. Entries are removed as soon as they apply, so the long window
// costs nothing. The se blob is NOT carried: it is applied at world-create,
// and a second apply here would land after the mods' first tick.
static void defer_bundle_props(u16 item_id, const PeerInventoryItem& item)
{
    constexpr u32 deadline_ms = 120000;
    XrrItemSnapshot snap;
    snap.section        = item.section;
    snap.condition      = item.condition;
    snap.ammo_count     = item.count;
    snap.ammo_elapsed   = item.ammo_elapsed;
    snap.ammo_type      = item.ammo_type;
    snap.remaining_uses = item.remaining_uses;
    snap.addon_state    = item.addon_state;
    snap.scope_index    = item.scope_index;
    snap.gl_grenades    = item.gl_grenades;
    snap.upgrades.reserve(item.upgrades.size());
    for (const auto& upg : item.upgrades)
        snap.upgrades.emplace_back(upg);
    xrr_defer_item_props(item_id, std::move(snap), u16(-1), deadline_ms);
}

void XrrPendingRestore::apply_mdata()
{
    if (!m_mdata_pending) return;
    m_mdata_pending = false;
    xrr_peer_mdata_apply(ai().script_engine().lua(), m_mdata, m_mdata_at);
    m_mdata.clear();
    m_mdata_at = 0;
}

// Order matters, and it is vanilla's: a save load restores se_object and the
// mods' per-item tables from the .scoc, then fires load_state, and only then
// do objects come online. So the gear's se blobs (per-item riders included)
// are written into m_data as each entity is created, and the m_data blob's
// load_state fire comes AFTER the loop — the mods alias tables that are
// already populated, and item_to_slot / actor_on_item_take find the entries
// there instead of minting fresh ones.
void XrrPendingRestore::inject_at_world_create()
{
    if (m_inventory.empty())
    {
        apply_mdata();
        return;
    }

    // Actor id is 0 by construction (the graph actor). It must still be OFFLINE:
    // add_online_impl walks `children` when the actor goes online, so a child
    // added after that would never reach the client inventory.
    // (objects() is protected on the base — go through the const simulator.)
    CSE_Abstract* se_actor = ai().get_alife() ? ai().get_alife()->objects().object(0, true) : nullptr;
    CSE_ALifeCreatureActor* actor_se = se_actor ? smart_cast<CSE_ALifeCreatureActor*>(se_actor) : nullptr;
    if (!actor_se || actor_se->m_bOnline)
    {
        Msg("![xrRazom] Gear injection: no offline actor entity at world-create — "
            "%u bundle entries dropped", (u32)m_inventory.size());
        m_inventory.clear();
        apply_mdata();
        return;
    }
    CALifeSimulatorBase* alife = const_cast<CALifeSimulator*>(ai().get_alife());

    const Fvector& pos  = actor_se->o_Position;
    const u32      lvid = actor_se->m_tNodeID;
    const auto     gvid = actor_se->m_tGraphID;

    u32 adopted = 0, fallback = 0, riders = 0;
    m_slot_assignments.clear();
    for (const auto& item : m_inventory)
    {
        // Shared ID space: the bundle key is the host's id for this item. Probe
        // it; a failure is telemetry, not breakage — the item still restores,
        // its id just isn't shared (§Stage 1).
        const u16 want = xrr_adopt_host_id(item.peer_item_id, item.section.c_str());
        if (want == u16(-1)) ++fallback;

        // Asserts on an unknown section — the HELLO config fingerprint is what
        // keeps a peer's item set equal to the host's.
        CSE_Abstract* se = alife->spawn_item(item.section.c_str(), pos, lvid, gvid,
                                             actor_se->ID, true, want);
        bake_bundle_entry(se, item);
        if (!item.se_data_blob.empty())
        {
            XrrReader rd(item.se_data_blob.data(), item.se_data_blob.size());
            xrr_read_item_se_data(rd, se->ID);
            ++riders;
        }
        defer_bundle_props(se->ID, item);
        ++adopted;

        if (item.place == 1 || item.place == 2) // eItemPlaceSlot or eItemPlaceBelt
            m_slot_assignments.push_back({item.section, item.slot, item.place});
    }

    Msg("[xrRazom] Gear injected at world-create: %u of %u bundle entries as actor children "
        "(%u id fallback(s), %u se blobs restored) — actor comes online carrying them; "
        "%u slot/belt assignments for the deferred equip",
        adopted, (u32)m_inventory.size(), fallback, riders, (u32)m_slot_assignments.size());
    m_inventory.clear();
    apply_mdata();
    // Take slots each item into its base slot as it comes online; the equip
    // pass corrects that to the record once the actor is live.
    m_equip_frames = 3;
}

void XrrPendingRestore::apply_money_and_quickslots()
{
    CActor* actor = Actor();
    if (!actor || !actor->g_Alive()) return;

    if (m_money > 0)
    {
        actor->set_money(m_money, false);
        Msg("[xrRazom] Gear restore: set money to %u", m_money);
        m_money = 0;
    }
    if (m_has_quickslots)
        apply_quickslots();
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
            // so the host rebuilds its PeerDb map with the peer-side
            // CGameObject::IDs of this world's injection.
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
