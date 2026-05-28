#include "stdafx.h"
#include "pch_script.h"
#include "xrr_mirror_registry.h"
#include "../net/xrr_net_manager.h"
#include "../core/xrr_buf.h"
#include "ai/stalker/ai_stalker.h"
#include "Inventory.h"
#include "inventory_item.h"
#include "Weapon.h"
#include "WeaponMagazined.h"
#include "ai_space.h"
#include "alife_simulator.h"
#include "alife_object_registry.h"
#include "CustomMonster.h"
#include "InventoryOwner.h"
#include "ai_object_location.h"
#include "Level.h"
#include "xrServer.h"
#include "xrMessages.h"
#include "xrServer_Objects_Abstract.h"
#include "xrServer_Objects_ALife_Monsters.h"
#include <algorithm>

// ── Mirror weapon spawn / activate / addon state (peer-side) ─────────────────

// Slot-activation deadline. Each tick may strip late-arriving default supplies AND
// retry the placement until our_item appears in m_all and lands as ActiveItem(),
// which can take several ticks during a fresh proxy spawn on a slow load.
static constexpr u32 ACTIVATE_TIMEOUT_MS = 6000u;

// Deadline for replaying a WEAPON_CHANGE that beat its mirror into existence. On a
// level transition the peer is still loading when the host fires these, so the gap
// to mapping + online can span a load screen — keep the bound generous, but drop
// the entry eventually so an NPC that went offline host-side doesn't leak.
static constexpr u32 WEAPON_CHANGE_RETRY_TIMEOUT_MS = 15000u;

// ── Mirror weapon magazine refill (peer-side fire sync) ───────────────────────

void MirrorRegistry::refill_weapon(CAI_Stalker* st, bool force)
{
    if (!st) return;

    CWeaponMagazined* w = smart_cast<CWeaponMagazined*>(st->inventory().ActiveItem());
    if (!w) return;

    // If magazine has enough ammo, no refill needed. The host's GOAP reload + ammo-box
    // top-up (CObjectActionReload / try_advance_ammo) is dead on mirrors, so without a
    // forced top-up on the host's reload edge the mirror's magazine drifts down and can
    // empty mid-burst. force=true bypasses this threshold for exactly that case.
    if (!force && w->GetAmmoElapsed() >= 5) return;

    // Refill magazine to full — prevents VERIFY(m_magazine.size()) failure in FireTrace
    // This is a visual-only sync: mirror bullets don't deal damage (SendHitAllowed guard)
    w->RefillMagazineForMirror();

    Msg("[xrRazom][fire] MAGAZINE REFILL mirror=%s ammo=%d/%d",
        st->Name(), w->GetAmmoElapsed(), w->GetAmmoMagSize());
}

// ── Mirror weapon state management (peer-side) ─────────────────────────────────

void MirrorRegistry::release_weapon(u16 client_id)
{
    auto it = m_weapons.find(client_id);
    if (it == m_weapons.end()) return;

    u16 item_id = it->second.item_id;
    CALifeSimulator* a = const_cast<CALifeSimulator*>(ai().get_alife());
    if (!a) return;

    // Level().Server exists even in singleplayer (local server for A-Life)
    // but we guard for safety during level transitions
    if (!Level().Server) return;

    // Validate the alife object registry, not just Level().Server. The mirror weapon
    // may have been released elsewhere (e.g. NPC AI dropping a bolt that's irrelevant
    // to its loadout) — Server->ID_to_entity can return a dangling pointer in that
    // case, and CALifeSimulatorBase::release will deref a null objects().object(...)
    // because VERIFY is a no-op in release builds.
    CSE_Abstract* se = ai().get_alife()->objects().object(item_id, true);
    if (se)
    {
        const CALifeSimulator* ca = ai().get_alife();
        const xr_vector<u16> children_copy = se->children;
        for (u16 child_id : children_copy)
        {
            CSE_Abstract* child_se = ca->objects().object(child_id, true);
            if (child_se) a->release(child_se, true);
        }
        a->release(se, true);
        Msg("[xrRazom][Client] release_weapon: client_id=%u item_id=%u children=%u", client_id, item_id, (u32)children_copy.size());
    }
    m_weapons.erase(it);
}

void MirrorRegistry::ensure_weapon(u16 client_id, u8 slot, pcstr section, u8 addon_state)
{
    if (!g_pGameLevel) return;

    CObject* obj = Level().Objects.net_Find(client_id);
    // Callers route weapon-change traffic through apply_weapon_change, which only
    // dispatches here once the mirror is mapped + online; other callers (player
    // dummies, spawn setup) likewise hold a live object. A null here means the
    // object vanished mid-flight — nothing to equip.
    if (!obj) return;

    CInventoryOwner* io = smart_cast<CInventoryOwner*>(obj);
    if (!io) return;

    // slot 0 = NO_ACTIVE_SLOT → deactivate. Mark the cached entry as inactive
    // so a subsequent equip with the same {section, slot} doesn't hit the
    // same-slot+section "true no-op" early return below and skip re-activation.
    if (slot == 0)
    {
        io->inventory().Activate(0);
        if (auto it = m_weapons.find(client_id); it != m_weapons.end())
            it->second.slot = 0;
        return;
    }

    // No weapon section → nothing to spawn
    if (!section || !section[0]) return;

    // Re-activation after deactivate (slot 0): cached entry's slot was zeroed
    // by the slot==0 branch above. Same section, weapon entity still alive in
    // the proxy inventory — just queue an activation and restore the slot. No
    // release/respawn churn.
    auto it = m_weapons.find(client_id);
    if (it != m_weapons.end()
        && it->second.slot == 0
        && it->second.section == section)
    {
        it->second.slot = slot;
        it->second.addon_state = addon_state;
        m_pending_slot_activations.push_back({ client_id, slot, Device.dwTimeGlobal + ACTIVATE_TIMEOUT_MS });
        return;
    }

    // Same slot+section: either a true no-op or an addon-only change (e.g. user
    // attached a scope without switching weapons). Update in place — no re-spawn.
    if (it != m_weapons.end()
        && it->second.slot == slot
        && it->second.section == section)
    {
        if (it->second.addon_state == addon_state)
            return;  // true no-op
        it->second.addon_state = addon_state;
        if (CObject* item_obj = Level().Objects.net_Find(it->second.item_id))
        {
            if (CWeapon* wpn = smart_cast<CWeapon*>(item_obj))
            {
                wpn->SetAddonsState(addon_state);
                wpn->InitAddons();              // re-load addon-derived params (e.g. m_fLaunchSpeed from GL's grenade_vel)
                wpn->UpdateAddonsVisibility();  // refresh world-model bones (silencer/scope/GL)
                return;
            }
        }
        // Item not online yet — re-queue activation so the lambda applies addon state
        // on a later tick.
        m_pending_slot_activations.push_back({ client_id, slot, Device.dwTimeGlobal + ACTIVATE_TIMEOUT_MS });
        return;
    }

    // Release old dummy if present
    release_weapon(client_id);

    CALifeSimulator* a = const_cast<CALifeSimulator*>(ai().get_alife());
    if (!a) return;

    // Strip any other items in the target slot. The mirror NPC's section may
    // spawn default supplies asynchronously (after MirrorSetup's one-shot cleanup
    // ran), leaving a default weapon (e.g. ppsh, pm) sitting in the slot we want
    // to occupy. If we don't remove it, Activate(slot) picks the default rather
    // than our newly-spawned mirror weapon.
    {
        xr_vector<u16> to_release;
        for (auto it_item = io->inventory().m_all.begin();
             it_item != io->inventory().m_all.end(); ++it_item)
        {
            CInventoryItem* item = *it_item;
            if (item->BaseSlot() == slot)
                to_release.push_back(item->object().ID());
        }
        const CALifeSimulator* ca = ai().get_alife();
        for (u16 item_id : to_release)
        {
            CSE_Abstract* item_se = ca->objects().object(item_id, true);
            if (item_se) a->release(item_se, true);
        }
    }

    CCustomMonster* monster = smart_cast<CCustomMonster*>(obj);
    if (!monster) return;

    const Fvector& pos = monster->Position();
    u32 lvid = monster->ai_location().level_vertex_id();
    u16 gvid = monster->ai_location().game_vertex_id();

    // Mirror NPCs are always online, so we must use server().Process_spawn()
    // to properly register the item with the server entity registry.
    // This matches the Lua alife():create() path for online parents.
    NET_Packet packet;
    packet.w_begin(M_SPAWN);
    packet.w_stringZ(section);

    // Create the entity with temporary ID
    CSE_Abstract* item = a->spawn_item(section, pos, lvid, gvid, client_id, false);
    if (!item)
    {
        Msg("![xrRazom][Client] ensure_weapon: spawn_item(%s) failed for client_id=%u",
            section, client_id);
        return;
    }

    // Write spawn packet and process through server
    item->Spawn_Write(packet, FALSE);
    a->server().FreeID(item->ID, 0);
    F_entity_Destroy(item);

    ClientID clientID;
    clientID.set(0xffff);

    u16 dummy;
    packet.r_begin(dummy);
    VERIFY(dummy == M_SPAWN);
    CSE_Abstract* se = a->server().Process_spawn(packet, clientID);

    if (!se)
    {
        Msg("![xrRazom][Client] ensure_weapon: Process_spawn failed for client_id=%u", client_id);
        return;
    }

    m_weapons[client_id] = { section, se->ID, slot, addon_state };
    m_pending_slot_activations.push_back({ client_id, slot, Device.dwTimeGlobal + ACTIVATE_TIMEOUT_MS });
}

void MirrorRegistry::drain_pending_slot_activations()
{
    if (!g_pGameLevel || m_pending_slot_activations.empty()) return;

    auto it = std::remove_if(m_pending_slot_activations.begin(), m_pending_slot_activations.end(),
        [this](PendingSlotActivate& entry)
        {
            CObject* obj = Level().Objects.net_Find(entry.client_id);
            if (!obj) return true;  // mirror gone

            CInventoryOwner* io = smart_cast<CInventoryOwner*>(obj);
            if (!io)
            {
                Msg("![xrRazom][Client] activate_slot: client_id=%u not an InventoryOwner — discarding slot=%u",
                    entry.client_id, entry.slot);
                return true;
            }

            // Force our tracked mirror weapon into the slot before activation. Asynchronous
            // alife release of late-arriving default supplies doesn't update m_all in the
            // same tick, so Activate(slot) would otherwise pick a stale default. Slot() with
            // strict_placement=true bypasses CanPutInSlot and writes m_slots[slot].m_pIItem
            // directly, guaranteeing Activate sees our item.
            u16 keep_id = u16(-1);
            auto wit = m_weapons.find(entry.client_id);
            if (wit != m_weapons.end() && wit->second.slot == entry.slot)
                keep_id = wit->second.item_id;

            CInventoryItem* our_item = nullptr;
            xr_vector<u16> to_release;
            for (auto it_item = io->inventory().m_all.begin();
                 it_item != io->inventory().m_all.end(); ++it_item)
            {
                CInventoryItem* item = *it_item;
                u16 id = item->object().ID();
                // Find our weapon by ID alone — the host may have placed it in a slot
                // different from its config BaseSlot (e.g. a primary weapon dragged into
                // the pistol slot). Filtering by BaseSlot would miss it.
                if (id == keep_id)
                {
                    our_item = item;
                    continue;
                }
                if (item->BaseSlot() == entry.slot)
                    to_release.push_back(id);
            }
            if (!to_release.empty())
            {
                CALifeSimulator* a = const_cast<CALifeSimulator*>(ai().get_alife());
                if (a)
                {
                    const CALifeSimulator* ca = ai().get_alife();
                    for (u16 item_id : to_release)
                    {
                        CSE_Abstract* item_se = ca->objects().object(item_id, true);
                        if (item_se) a->release(item_se, true);
                    }
                }
            }

            if (our_item)
            {
                // bNotActivate=true: Slot() with default false would auto-call
                // Activate(slot_id) when the slot is already active or no slot is
                // active — combined with our explicit Activate() below that fires
                // the holster/draw animation twice.
                io->inventory().Slot(entry.slot, our_item, true, true);

                // Apply tracked addon state (scope/silencer/GL bitfield) to the mirror
                // weapon. UpdateAddonsVisibility() refreshes the world-model bones —
                // SetAddonsState alone is a raw write that doesn't toggle silencer/GL
                // visibility (only scope happens to refresh via other engine paths).
                if (wit != m_weapons.end())
                {
                    if (CWeapon* wpn = smart_cast<CWeapon*>(our_item))
                    {
                        wpn->SetAddonsState(wit->second.addon_state);
                        wpn->InitAddons();              // re-load addon-derived params (e.g. m_fLaunchSpeed from GL's grenade_vel)
                        wpn->UpdateAddonsVisibility();
                    }
                }
            }

            io->inventory().Activate(entry.slot);

            if (io->inventory().GetActiveSlot() == entry.slot)
            {
                // Only consider it done when our specific item is the active one. Otherwise
                // a stale default may be active even though the slot index matches — keep
                // retrying so the next tick (after async release of defaults) lands ours.
                CInventoryItem* active = io->inventory().ActiveItem();
                if (keep_id == u16(-1) || (active && active->object().ID() == keep_id))
                    return true;
            }

            if (Device.dwTimeGlobal > entry.deadline_ms)
            {
                Msg("![xrRazom][Client] activate_slot timeout: client_id=%u target_slot=%u active_slot=%d",
                    entry.client_id, entry.slot, io->inventory().GetActiveSlot());
                return true;  // timeout
            }

            return false;  // keep retrying
        });

    m_pending_slot_activations.erase(it, m_pending_slot_activations.end());
}

// ── WEAPON_CHANGE deferral (peer-side) ───────────────────────────────────────
// ALIFE_NPC_WEAPON_CHANGE is dispatched the instant it arrives, but the mirror it
// targets is only *queued* by ALIFE_ONLINE_BULK — the host↔client mapping isn't
// registered until drain_pending_mirror_spawns, and the CObject isn't online until
// the setup pass. On a level transition (peer mid-load) the change reliably beats
// both, so it must be held on host_id and replayed once the mirror is ready.

void MirrorRegistry::apply_weapon_change(u32 host_id, u8 slot, pcstr section)
{
    const u16  cid   = client_id(host_id);
    const bool ready = (cid != u16(-1)) && g_pGameLevel
                       && Level().Objects.net_Find(cid) != nullptr;

    if (ready)
        ensure_weapon(cid, slot, section);
    else
        defer_weapon_change(host_id, slot, section);
}

void MirrorRegistry::defer_weapon_change(u32 host_id, u8 slot, pcstr section)
{
    // Collapse to latest-per-host: a burst of changes while the mirror isn't ready
    // should converge on the host's final weapon, not replay churn.
    for (auto& e : m_pending_weapon_changes)
    {
        if (e.host_id == host_id)
        {
            e.slot        = slot;
            e.section     = section ? section : "";
            e.deadline_ms = Device.dwTimeGlobal + WEAPON_CHANGE_RETRY_TIMEOUT_MS;
            return;
        }
    }
    m_pending_weapon_changes.push_back({ host_id, slot, section ? section : "",
                                         Device.dwTimeGlobal + WEAPON_CHANGE_RETRY_TIMEOUT_MS });
}

void MirrorRegistry::drain_pending_weapon_changes()
{
    if (!g_pGameLevel || m_pending_weapon_changes.empty()) return;

    auto it = std::remove_if(m_pending_weapon_changes.begin(), m_pending_weapon_changes.end(),
        [this](PendingWeaponChange& e)
        {
            // Replay only once the mirror is mapped AND online, so ensure_weapon's
            // own net_Find succeeds (it can't re-enter this queue — apply paths only
            // defer, and ensure_weapon never touches m_pending_weapon_changes).
            const u16 cid = client_id(e.host_id);
            if (cid != u16(-1) && Level().Objects.net_Find(cid))
            {
                ensure_weapon(cid, e.slot, e.section.c_str());
                return true;
            }
            if (Device.dwTimeGlobal > e.deadline_ms)
            {
                Msg("![xrRazom][Client] weapon-change retry timeout: host=%u section=%s slot=%u — mirror never came online",
                    e.host_id, e.section.empty() ? "<empty>" : e.section.c_str(), e.slot);
                return true;
            }
            return false;
        });

    m_pending_weapon_changes.erase(it, m_pending_weapon_changes.end());
}
