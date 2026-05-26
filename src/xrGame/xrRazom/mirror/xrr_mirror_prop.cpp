#include "stdafx.h"
#include "pch_script.h"
#include "xrr_mirror_registry.h"
#include "../net/xrr_net_manager.h"
#include "attachable_item.h"
#include "Inventory.h"
#include "inventory_item.h"
#include "InventoryOwner.h"
#include "ai/stalker/ai_stalker.h"
#include "ai_space.h"
#include "alife_simulator.h"
#include "alife_object_registry.h"
#include "CustomMonster.h"
#include "ai_object_location.h"
#include "Level.h"
#include "xrServer.h"
#include "xrMessages.h"
#include "xrServer_Objects_Abstract.h"
#include <algorithm>

// Spawn-to-online race deadline.  Mirrors xrr_mirror_torch's ACTIVATE_TIMEOUT_MS:
// CObject for a freshly-Process_spawn'd item typically comes online within 1-2
// ticks; cap retries at 6s so a wedged spawn drops out of the queue eventually.
static constexpr u32 PROP_ATTACH_TIMEOUT_MS = 6000u;

// Verbose per-call trace.  Flip to true when debugging missed attach/detach
// events end-to-end (host bridge → wire → peer apply → CAttachableItem::enable).
// Error-prefix lines (`![xrRazom][prop]`) stay always on regardless of this flag.
bool g_xrr_trace_prop_sync = false;

// ── Mirror cosmetic prop (peer-side) ─────────────────────────────────────────
// Mirrors host's state_mgr_animation {a="<section>"}/{d="<section>"} directive
// (campfire guitar/harmonica, vodka bottle, raised binoculars, hand radio) so
// the visual prop appears on the mirror NPC's hand bone during the synced
// animation.  Single tracked slot per mirror — re-attaching a different
// section releases the previous prop first.
//
// Spawn pattern follows xrr_mirror_torch.cpp::ensure_torch: alife->spawn_item +
// Process_spawn, then attach via CAttachableItem::enable(true).  No Slot()
// placement — props are pure cosmetics with no inventory-slot semantics
// (they don't show up in the NPC's primary/secondary slots).

static CInventoryItem* find_inventory_item_by_section(CAI_Stalker* st, pcstr section)
{
    if (!st || !section) return nullptr;
    for (const auto& it : st->inventory().m_all)
    {
        if (it && xr_strcmp(it->object().cNameSect().c_str(), section) == 0)
            return it;
    }
    return nullptr;
}

static u16 spawn_local_prop(u16 client_id, pcstr section)
{
    if (!g_pGameLevel || !Level().Server) return u16(-1);

    CObject* obj = Level().Objects.net_Find(client_id);
    if (!obj) return u16(-1);

    CCustomMonster* monster = smart_cast<CCustomMonster*>(obj);
    if (!monster) return u16(-1);

    CALifeSimulator* a = const_cast<CALifeSimulator*>(ai().get_alife());
    if (!a) return u16(-1);

    const Fvector& pos = monster->Position();
    u32 lvid = monster->ai_location().level_vertex_id();
    u16 gvid = monster->ai_location().game_vertex_id();

    NET_Packet packet;
    packet.w_begin(M_SPAWN);
    packet.w_stringZ(section);

    CSE_Abstract* item = a->spawn_item(section, pos, lvid, gvid, client_id, false);
    if (!item)
    {
        Msg("![xrRazom][prop] spawn_item(%s) failed for client_id=%u", section, client_id);
        return u16(-1);
    }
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
        Msg("![xrRazom][prop] Process_spawn failed for client_id=%u section=%s",
            client_id, section);
        return u16(-1);
    }
    return se->ID;
}

// Returns true when the work is done (applied or impossible — wrong class);
// false when the CObject for `item_id` isn't online yet and the caller should
// retry on a later tick.
static bool apply_attach_when_online_returns_done(u16 item_id, bool attach)
{
    CObject* item_obj = Level().Objects.net_Find(item_id);
    if (!item_obj) return false;

    if (auto* attachable = smart_cast<CAttachableItem*>(item_obj))
    {
        if (g_xrr_trace_prop_sync)
            Msg("[xrRazom][prop] apply_attach: item=%u current_enabled=%d target=%d",
                (unsigned)item_id, (int)attachable->enabled(), (int)attach);
        if (attachable->enabled() != attach)
            attachable->enable(attach);
        return true;
    }
    Msg("![xrRazom][prop] apply_attach: item=%u not CAttachableItem", (unsigned)item_id);
    return true;  // wrong class — no retry will help
}

void MirrorRegistry::ensure_prop(u16 client_id, pcstr section, bool attached)
{
    if (g_xrr_trace_prop_sync)
        Msg("[xrRazom][prop] ensure_prop client=%u sec=%s attached=%d",
            (unsigned)client_id, section ? section : "(null)", (int)attached);
    if (!g_pGameLevel || !section || !section[0]) return;

    CObject* obj = Level().Objects.net_Find(client_id);
    if (!obj) return;

    CAI_Stalker* st = smart_cast<CAI_Stalker*>(obj);
    if (!st) return;

    auto it = m_props.find(client_id);
    const bool have_entry = (it != m_props.end());

    if (!attached)
    {
        // Detach path — disable + release.  If we own a tracked entry, prefer
        // it; otherwise fall back to inventory lookup by section (covers props
        // that already existed in the mirror's inventory at attach time).
        if (have_entry)
        {
            apply_attach_when_online_returns_done(it->second.item_id, false);
            // Release the local cosmetic via alife — same chokepoint as
            // release_torch + release_weapon use.
            if (Level().Server)
            {
                const CALifeSimulator* ca = ai().get_alife();
                if (ca)
                {
                    CSE_Abstract* se = ca->objects().object(it->second.item_id, true);
                    if (se)
                    {
                        CALifeSimulator* a = const_cast<CALifeSimulator*>(ca);
                        a->release(se, true);
                    }
                }
            }
            m_props.erase(it);
        }
        else if (CInventoryItem* itm = find_inventory_item_by_section(st, section))
        {
            // Pre-existing inventory item — only disable, don't release
            // (it belongs to the NPC's natural inventory, not us).
            if (auto* attachable = smart_cast<CAttachableItem*>(itm))
                attachable->enable(false);
        }
        return;
    }

    // Attach path.  If we already track a prop for this mirror, drop it
    // (new section or duplicate) before spawning a fresh one.
    if (have_entry)
    {
        // Same section already attached → idempotent re-attach.
        if (it->second.section == section)
        {
            if (!apply_attach_when_online_returns_done(it->second.item_id, true))
                m_pending_prop_attaches.push_back(
                    { client_id, it->second.item_id,
                      Device.dwTimeGlobal + PROP_ATTACH_TIMEOUT_MS });
            return;
        }
        // Different section — release the old before spawning the new.
        release_prop(client_id);
    }

    // Existing inventory item with matching section → just enable, no spawn.
    if (CInventoryItem* itm = find_inventory_item_by_section(st, section))
    {
        if (g_xrr_trace_prop_sync)
            Msg("[xrRazom][prop] ensure_prop: existing inventory item=%u, enabling",
                (unsigned)itm->object().ID());
        if (auto* attachable = smart_cast<CAttachableItem*>(itm))
            attachable->enable(true);
        return;
    }

    // Spawn a local cosmetic and track it.
    u16 item_id = spawn_local_prop(client_id, section);
    if (item_id == u16(-1)) return;

    MirrorProp entry;
    entry.section = section;
    entry.item_id = item_id;
    m_props[client_id] = entry;
    if (g_xrr_trace_prop_sync)
        Msg("[xrRazom][prop] ensure_prop: spawned item=%u for client=%u sec=%s",
            (unsigned)item_id, (unsigned)client_id, section);

    // CObject for the just-spawned item typically isn't online same tick the
    // server's Process_spawn returned — defer the attach to per-tick drain
    // (drain_pending_prop_attaches), mirroring xrr_mirror_torch's pattern for
    // the same race.
    if (!apply_attach_when_online_returns_done(item_id, true))
        m_pending_prop_attaches.push_back(
            { client_id, item_id, Device.dwTimeGlobal + PROP_ATTACH_TIMEOUT_MS });
}

// Per-tick drain: retry enable(true) for items whose CObject hasn't come
// online yet.  Called from XrrNetManager::update alongside the torch drain.
void MirrorRegistry::drain_pending_prop_attaches()
{
    if (!g_pGameLevel || m_pending_prop_attaches.empty()) return;

    auto end_it = std::remove_if(
        m_pending_prop_attaches.begin(), m_pending_prop_attaches.end(),
        [this](PendingPropAttach& e)
        {
            // Mirror prop entry gone (release_prop ran from a detach we already
            // processed) — drop this pending request.
            auto pit = m_props.find(e.client_id);
            if (pit == m_props.end() || pit->second.item_id != e.item_id)
                return true;

            if (apply_attach_when_online_returns_done(e.item_id, true))
                return true;

            if (Device.dwTimeGlobal > e.deadline_ms)
            {
                Msg("![xrRazom][prop] drain: item=%u never came online for client=%u",
                    (unsigned)e.item_id, (unsigned)e.client_id);
                return true;
            }
            return false;
        });

    m_pending_prop_attaches.erase(end_it, m_pending_prop_attaches.end());
}

void MirrorRegistry::release_prop(u16 client_id)
{
    auto it = m_props.find(client_id);
    if (it == m_props.end()) return;

    u16 item_id = it->second.item_id;
    if (g_pGameLevel && Level().Server)
    {
        // Detach first: CAttachableItem::enable(false) routes through
        // owner->detach() which removes the item from the parent
        // CAttachmentOwner::m_attached_objects vector. Without this,
        // a subsequent alife->release destroys the item CObject while
        // the parent still holds a dangling pointer, and
        // CAttachmentOwner::net_Destroy hits R_ASSERT(empty()) on
        // level unload or session teardown.
        if (CObject* item_obj = Level().Objects.net_Find(item_id))
        {
            if (auto* attachable = smart_cast<CAttachableItem*>(item_obj))
            {
                if (attachable->enabled())
                    attachable->enable(false);
            }
        }

        const CALifeSimulator* ca = ai().get_alife();
        if (ca)
        {
            CSE_Abstract* se = ca->objects().object(item_id, true);
            if (se)
            {
                CALifeSimulator* a = const_cast<CALifeSimulator*>(ca);
                a->release(se, true);
            }
        }
    }
    m_props.erase(it);
}
