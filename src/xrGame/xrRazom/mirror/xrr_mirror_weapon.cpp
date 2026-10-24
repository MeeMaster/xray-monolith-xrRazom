#include "stdafx.h"
#include "pch_script.h"
#include "xrr_mirror_registry.h"
#include "../net/xrr_net_manager.h"
#include "../core/xrr_buf.h"
#include "../sync/xrr_entity_release.h"
#include "../sync/xrr_possession.h"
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

// Peer-side mirror weapons: activating the host's weapon from the inventory,
// addon state, and the deferred arm / WEAPON_CHANGE queues.

// Must clear the host's deferred inventory-snapshot broadcast (≤3 s).
static constexpr u32 ACTIVATE_TIMEOUT_MS = 6000u;

void MirrorRegistry::refill_weapon(CInventoryOwner* st, bool force)
{
    if (!st) return;

    CWeaponMagazined* w = smart_cast<CWeaponMagazined*>(st->inventory().ActiveItem());
    if (!w) return;

    // The reload AI is dead on mirrors, so the host's reload edge forces the top-up.
    if (!force && w->GetAmmoElapsed() >= 5) return;

    // An empty magazine fails VERIFY(m_magazine.size()) in FireTrace. Called per
    // shell, so no log.
    w->RefillMagazineForMirror();
}

// InitAddons re-registers physics geoms, so only on a real change.
static void apply_addons(CInventoryItem* item, u8 addons)
{
    CWeapon* wpn = smart_cast<CWeapon*>(item);
    if (!wpn || addons == XRR_ADDONS_UNSTATED || wpn->GetAddonsState() == addons) return;
    wpn->SetAddonsState(addons);
    wpn->InitAddons();
    wpn->UpdateAddonsVisibility();
}

// The item in `slot` while that slot is drawn or being drawn. Not GetActiveSlot:
// mid-switch it still names the slot being hidden.
static CInventoryItem* drawn_in_slot(CInventoryOwner* io, u8 slot)
{
    CInventory& inv = io->inventory();
    if (inv.GetNextActiveSlot() != slot) return nullptr;
    return inv.ItemFromSlot(slot);
}

// The bound id wins, since an avatar can hold two of one section. Section is the
// fallback for unbound entries and a re-bind after a snapshot re-apply re-ids.
static CInventoryItem* find_desired_item(const MirrorWeapon& w, CInventoryOwner* io)
{
    const u16  bound      = w.item_id;
    const bool have_bound = bound != 0 && bound != u16(-1);
    CInventoryItem* by_section = nullptr;
    for (CInventoryItem* item : io->inventory().m_all)
    {
        if (!item) continue;
        if (have_bound && item->object().ID() == bound)
            return item;
        if (!by_section && w.section == item->object().cNameSect().c_str())
            by_section = item;
    }
    return by_section;
}

bool MirrorRegistry::reconcile_active_weapon(u16 client_id)
{
    auto wit = m_weapons.find(client_id);
    if (wit == m_weapons.end()) return true;

    if (!g_pGameLevel) return false;
    CObject* obj = Level().Objects.net_Find(client_id);
    if (!obj) return false;
    CInventoryOwner* io = smart_cast<CInventoryOwner*>(obj);
    if (!io) return false;

    const u8 slot = wit->second.slot;

    CInventoryItem* found = find_desired_item(wit->second, io);
    if (!found) return false;

    // strict_placement wins regardless of BaseSlot but never moves the slot's
    // occupant, so ruck that first, as vanilla's own swap does.
    PIItem occupant = io->inventory().ItemFromSlot(slot);
    if (occupant && occupant != found)
        io->inventory().Ruck(occupant);
    io->inventory().Slot(slot, found, /*bNotActivate*/true, /*strict_placement*/true);
    io->inventory().Activate(slot);

    apply_addons(found, wit->second.addon_state);
    wit->second.item_id = found->object().ID();

    if (io->inventory().GetActiveSlot() == slot)
    {
        CInventoryItem* active = io->inventory().ActiveItem();
        if (active && active->object().ID() == wit->second.item_id)
        {
            m_weapons.erase(wit);
            return true;
        }
    }
    return false;
}

void MirrorRegistry::reconcile_drawn_weapon(u16 client_id, u8 slot)
{
    if (m_weapons.count(client_id))
    {
        reconcile_active_weapon(client_id);
        return;
    }
    // Nothing pending: the host's slot is the whole truth.
    CInventoryOwner* io = smart_cast<CInventoryOwner*>(Level().Objects.net_Find(client_id));
    if (io && (slot == NO_ACTIVE_SLOT || io->inventory().ItemFromSlot(slot)))
        io->inventory().Activate(slot);
}

static bool mirror_is_avatar(u16 client_id)
{
    XrrNetManager* mgr = XrrNetManager::get();
    return mgr && (mgr->is_host() ? mgr->dummies().is_dummy(client_id)
                                  : mgr->dummies().is_dummy_local(client_id));
}

// Only ever mints an avatar's machine-local bolt; refuses everything else.
void MirrorRegistry::spawn_weapon_entity(u16 client_id)
{
    auto wit = m_weapons.find(client_id);
    if (wit == m_weapons.end() || wit->second.section.empty()) return;
    if (!g_pGameLevel) return;

    // Avatars are CActor-derived, not CCustomMonster.
    CGameObject* owner = smart_cast<CGameObject*>(Level().Objects.net_Find(client_id));
    if (!owner) return;

    // By value: spawn_item below can rehash m_weapons out from under `wit`.
    const xr_string section = wit->second.section;

    XrrNetManager* mgr = XrrNetManager::get();

    if (mirror_is_avatar(client_id))
    {
        // Every stalker mints its own bolt in spawn_supplies, so it never rides
        // the join facts. Peer only: on the host the avatar inventory is real.
        if (xrr_section_is_bolt(section.c_str()) && mgr && !mgr->is_host())
        {
            // The server child list is the duplicate latch: spawn_item parents
            // inline, before the CObject exists for owner_already_holds_desired.
            if (CSE_Abstract* ase = xrr_server_entity(client_id))
                for (u16 child : ase->children)
                    if (CSE_Abstract* c = xrr_server_entity(child))
                        if (section == c->s_name.c_str())
                            return;

            Level().spawn_item(section.c_str(), owner->Position(),
                               owner->ai_location().level_vertex_id(), client_id);
            Msg("[xrRazom][possess] avatar %u minted a local %s (machine-local prop — "
                "the player's own bolt is never replicated)",
                client_id, section.c_str());
            return;
        }

        Msg("![xrRazom][possess] weapon arm for avatar %u (%s) found no inventory item — "
            "NOT minting one; the avatar's real inventory is the only source",
            client_id, section.c_str());
        return;
    }

    // An NPC's weapon is the host's item: it arrives at the host's id with the
    // creature's rows or as an item fact, never as a local mint.
    Msg("![xrRazom][Client] mirror weapon NOT minted for NPC %u (%s) — empty-handed until "
        "the host's item lands", client_id, section.c_str());
}

bool MirrorRegistry::owner_already_holds_desired(u16 client_id) const
{
    auto wit = m_weapons.find(client_id);
    if (wit == m_weapons.end() || wit->second.section.empty()) return false;
    if (!g_pGameLevel) return false;
    CInventoryOwner* io = smart_cast<CInventoryOwner*>(Level().Objects.net_Find(client_id));
    if (!io) return false;
    return find_desired_item(wit->second, io) != nullptr;
}

void MirrorRegistry::queue_arm(u16 client_id)
{
    for (auto& e : m_pending_slot_activations)
        if (e.client_id == client_id)
        {
            e.spawned     = false;
            e.deadline_ms = Device.dwTimeGlobal + ACTIVATE_TIMEOUT_MS;
            return;
        }
    m_pending_slot_activations.push_back({ client_id, false, Device.dwTimeGlobal + ACTIVATE_TIMEOUT_MS });
}

void MirrorRegistry::rearm(u16 client_id)
{
    if (m_weapons.find(client_id) == m_weapons.end()) return;
    if (reconcile_active_weapon(client_id)) return;
    // Re-queueing mid-arm would clear `spawned` and re-mint.
    for (const auto& e : m_pending_slot_activations)
        if (e.client_id == client_id) return;
    queue_arm(client_id);
}

void MirrorRegistry::cancel_pending_arm(u16 client_id)
{
    m_pending_slot_activations.erase(
        std::remove_if(m_pending_slot_activations.begin(), m_pending_slot_activations.end(),
            [client_id](const PendingSlotActivate& e) { return e.client_id == client_id; }),
        m_pending_slot_activations.end());
    m_pending_weapon_changes.erase(
        std::remove_if(m_pending_weapon_changes.begin(), m_pending_weapon_changes.end(),
            [client_id](const PendingWeaponChange& e) { return e.id == client_id; }),
        m_pending_weapon_changes.end());
}

void MirrorRegistry::ensure_weapon(u16 client_id, u8 slot, pcstr section, u8 addon_state,
                                   u16 item_id)
{
    if (!g_pGameLevel) return;

    CInventoryOwner* io = smart_cast<CInventoryOwner*>(Level().Objects.net_Find(client_id));
    if (!io) return;

    if (slot == 0)
    {
        m_weapons.erase(client_id);
        io->inventory().Activate(0);
        return;
    }

    if (!section || !section[0]) return;

    // Must agree with a known id, or a swap between two same-section weapons is
    // silently ignored.
    const bool id_known = (item_id != 0 && item_id != u16(-1));

    // Already drawn: an addon change applies in place, so the draw animation
    // doesn't replay.
    if (CInventoryItem* held = drawn_in_slot(io, slot))
        if (0 == xr_strcmp(held->object().cNameSect().c_str(), section)
            && (!id_known || held->object().ID() == item_id))
        {
            m_weapons.erase(client_id);
            apply_addons(held, addon_state);
            return;
        }

    MirrorWeapon& w = m_weapons[client_id];
    w.section     = section;
    w.slot        = slot;
    w.addon_state = addon_state;
    w.item_id     = id_known ? item_id : u16(-1);

    if (!reconcile_active_weapon(client_id))
        queue_arm(client_id);
}

void MirrorRegistry::drain_pending_slot_activations()
{
    if (!g_pGameLevel || m_pending_slot_activations.empty()) return;

    auto it = std::remove_if(m_pending_slot_activations.begin(), m_pending_slot_activations.end(),
        [this](PendingSlotActivate& e)
        {
            if (!Level().Objects.net_Find(e.client_id))
                return true;

            if (reconcile_active_weapon(e.client_id))
                return true;

            // Activate() doesn't update GetActiveSlot() within the calling frame, so
            // a held weapon is only waiting on activation.
            const bool held = owner_already_holds_desired(e.client_id);

            const bool held_or_coming = held || xrr_avatar_gear_pending(e.client_id);

            if (!e.spawned && mirror_is_avatar(e.client_id) && !held_or_coming)
            {
                spawn_weapon_entity(e.client_id);
                e.spawned     = true;
                e.deadline_ms = Device.dwTimeGlobal + ACTIVATE_TIMEOUT_MS;
            }
            else if (Device.dwTimeGlobal > e.deadline_ms)
            {
                if (!e.spawned && !held)
                {
                    spawn_weapon_entity(e.client_id);
                    e.spawned     = true;
                    e.deadline_ms = Device.dwTimeGlobal + ACTIVATE_TIMEOUT_MS;
                }
                else
                {
                    pcstr want = "?";
                    if (auto wit = m_weapons.find(e.client_id); wit != m_weapons.end())
                        want = wit->second.section.c_str();
                    int   in_inv   = -1;    // -1 = owner unresolved
                    u32   act_slot = 0;
                    pcstr act_sec  = "";
                    if (CInventoryOwner* io = smart_cast<CInventoryOwner*>(Level().Objects.net_Find(e.client_id)))
                    {
                        in_inv = 0;
                        for (CInventoryItem* item : io->inventory().m_all)
                            if (item && 0 == xr_strcmp(want, item->object().cNameSect().c_str()))
                            {
                                in_inv = 1;
                                break;
                            }
                        act_slot = io->inventory().GetActiveSlot();
                        if (CInventoryItem* act = io->inventory().ActiveItem())
                            act_sec = act->object().cNameSect().c_str();
                    }
                    Msg("![xrRazom][Client] mirror weapon arm timeout: client=%u want=%s in_inv=%d act_slot=%u act=%s",
                        e.client_id, want, in_inv, act_slot, act_sec);
                    return true;
                }
            }
            return false;
        });

    m_pending_slot_activations.erase(it, m_pending_slot_activations.end());
}

void MirrorRegistry::apply_weapon_change(u16 id, u8 slot, pcstr section)
{
    if (resolve_obj(id))
        ensure_weapon(id, slot, section);
    else
        defer_weapon_change(id, slot, section);
}

void MirrorRegistry::defer_weapon_change(u16 id, u8 slot, pcstr section)
{
    for (auto& e : m_pending_weapon_changes)
    {
        if (e.id == id)
        {
            e.slot    = slot;
            e.section = section ? section : "";
            return;
        }
    }
    m_pending_weapon_changes.push_back({ id, slot, section ? section : "" });
}

void MirrorRegistry::drain_pending_weapon_changes()
{
    if (!g_pGameLevel || m_pending_weapon_changes.empty()) return;

    auto it = std::remove_if(m_pending_weapon_changes.begin(), m_pending_weapon_changes.end(),
        [this](PendingWeaponChange& e)
        {
            if (resolve_obj(e.id))
            {
                ensure_weapon(e.id, e.slot, e.section.c_str());
                return true;
            }
            return false;
        });

    m_pending_weapon_changes.erase(it, m_pending_weapon_changes.end());
}
