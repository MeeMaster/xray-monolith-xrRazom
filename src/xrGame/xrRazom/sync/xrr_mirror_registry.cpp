#include "stdafx.h"
#include "pch_script.h"
#include "../net/xrr_net_manager.h"
#include "../core/xrr_buf.h"
#include "../core/xrr_engine_bridge.h"
#include "xrr_ai_flags.h"
#include "ai/stalker/ai_stalker.h"
#include "stalker_movement_manager_smart_cover.h"
#include "stalker_animation_manager.h"
#include "Inventory.h"
#include "inventory_item.h"
#include "Weapon.h"
#include "WeaponMagazined.h"
#include "Torch.h"
#include "attachment_owner.h"
#include "attachable_item.h"
#include "ai_space.h"
#include "alife_simulator.h"
#include "alife_registry_container.h"
#include "alife_object_registry.h"
#include "CustomMonster.h"
#include "InventoryOwner.h"
#include "ai_object_location.h"
#include "Level.h"
#include "xrServer.h"
#include "xrMessages.h"
#include "xrServer_Objects_Abstract.h"
#include "xrServer_Objects_ALife_Monsters.h"
#include "ai_monster_space.h"
#include "Missile.h"
#include "Explosive.h"
#include "Hit.h"
#include "Actor.h"
#include "script_attachment_manager.h"
#include "xrr_player_lean.h"
#include <algorithm>
#include <cstring>

// ── Mirror registry ──────────────────────────────────────────────────────────
// xrr_is_mirror_npc() is the canonical check used in engine hooks (shedule_Update,
// UpdateCL) to suppress AI and enable the sync path for peer mirror entities.
// We deliberately do NOT use Local()/Remote() flags — those gate dormant vanilla
// MP paths (net_Export R_ASSERT, net_Relevant, MakeUpdatePackets) that must not
// activate in Anomaly's single-player context.

// Slot-activation deadline. Each tick may strip late-arriving default supplies AND
// retry the placement until our_item appears in m_all and lands as ActiveItem(),
// which can take several ticks during a fresh proxy spawn on a slow load.
static constexpr u32 ACTIVATE_TIMEOUT_MS = 6000u;

bool XrrNetManager::is_mirror_client(u16 client_id) const
{
    return m_mirror_client_ids.count(client_id) != 0;
}

void XrrNetManager::register_mirror(u32 host_id, u16 client_id)
{
    m_mirror_client_ids.insert(client_id);
    m_mirror_map[host_id] = client_id;
}

void XrrNetManager::unregister_mirror(u32 host_id)
{
    auto it = m_mirror_map.find(host_id);
    if (it != m_mirror_map.end())
    {
        u16 client_id = it->second;
        release_mirror_weapon(client_id);  // release dummy weapon before erasing
        release_mirror_torch(client_id);   // release dummy torch (player-dummy proxies)
        m_mirror_client_ids.erase(client_id);
        m_mirror_map.erase(it);
        m_mirror_last_flags.erase(client_id);
        m_mirror_last_body_state.erase(client_id);
        m_mirror_last_mental_state.erase(client_id);
        m_rising_credit.erase(client_id);
    }
}

void XrrNetManager::clear_mirror_map()
{
    // Release all mirror weapon alife entities before clearing the registry.
    // A bare clear() discards IDs without releasing, leaving weapon items live and
    // parented to their stalker when level teardown fires setDestroy — that causes
    // "incorrect destroy sequence" errors and a crash during level unload.
    // This teardown path always runs while the level is still up (disconnect fires
    // before level destruction), so release_mirror_weapon's alife guards succeed.
    {
        xr_vector<u16> clients;
        clients.reserve(m_mirror_weapons.size());
        for (const auto& kv : m_mirror_weapons)
            clients.push_back(kv.first);
        for (u16 cid : clients)
            release_mirror_weapon(cid);
    }

    // Release all mirror torches before clearing — same alife-release reasoning
    // as mirror weapons above.
    {
        xr_vector<u16> clients;
        clients.reserve(m_mirror_torches.size());
        for (const auto& kv : m_mirror_torches)
            clients.push_back(kv.first);
        for (u16 cid : clients)
            release_mirror_torch(cid);
    }

    m_mirror_client_ids.clear();
    m_mirror_map.clear();
    m_mirror_last_flags.clear();
    m_mirror_last_body_state.clear();
    m_mirror_last_mental_state.clear();
    m_rising_credit.clear();
    m_mirror_weapons.clear();
    m_mirror_detector_sections.clear();
    m_mirror_torches.clear();
    m_pending_activations.clear();
    m_pending_torch_switches.clear();
}

// Bridge function — called from vanilla engine files (CustomMonster.cpp, ai_stalker.cpp).
// Kept out of xrr_net_manager.h so engine files include only xrr_engine_bridge.h.
bool xrr_is_mirror_npc(u16 id)
{
    XrrNetManager* mgr = XrrNetManager::get();
    return mgr && mgr->is_mirror_client(id);
}

bool xrr_is_player_dummy(u16 id)
{
    XrrNetManager* mgr = XrrNetManager::get();
    return mgr && mgr->is_player_dummy_local(id);
}

bool xrr_friendly_fire()
{
    XrrNetManager* mgr = XrrNetManager::get();
    return mgr && mgr->friendly_fire();
}

bool XrrNetManager::is_mirror_torch_item(u16 id) const
{
    for (const auto& kv : m_mirror_torches)
        if (kv.second.item_id == id) return true;
    return false;
}

bool xrr_is_mirror_torch_item(u16 id)
{
    XrrNetManager* mgr = XrrNetManager::get();
    return mgr && mgr->is_mirror_torch_item(id);
}

u16 XrrNetManager::mirror_client_id(u32 host_id) const
{
    auto it = m_mirror_map.find(host_id);
    return (it != m_mirror_map.end()) ? it->second : u16(-1);
}

u32 XrrNetManager::mirror_host_id(u16 client_id) const
{
    for (const auto& kv : m_mirror_map)
    {
        if (kv.second == client_id)
            return kv.first;
    }
    return u32(0);  // not found — entity IDs start from 1
}

// ── Mirror weapon magazine refill (peer-side fire sync) ───────────────────────

void XrrNetManager::refill_mirror_weapon(CAI_Stalker* st)
{
    if (!st) return;

    CWeaponMagazined* w = smart_cast<CWeaponMagazined*>(st->inventory().ActiveItem());
    if (!w) return;

    // If magazine has enough ammo, no refill needed
    if (w->GetAmmoElapsed() >= 5) return;

    // Refill magazine to full — prevents VERIFY(m_magazine.size()) failure in FireTrace
    // This is a visual-only sync: mirror bullets don't deal damage (SendHitAllowed guard)
    w->RefillMagazineForMirror();

    Msg("[xrRazom][fire] MAGAZINE REFILL mirror=%s ammo=%d/%d",
        st->Name(), w->GetAmmoElapsed(), w->GetAmmoMagSize());
}

// ── Mirror weapon state management (peer-side) ─────────────────────────────────

void XrrNetManager::release_mirror_weapon(u16 client_id)
{
    auto it = m_mirror_weapons.find(client_id);
    if (it == m_mirror_weapons.end()) return;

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
        a->release(se, true);
        Msg("[xrRazom][Client] release_mirror_weapon: client_id=%u item_id=%u", client_id, item_id);
    }
    m_mirror_weapons.erase(it);
}

void XrrNetManager::ensure_mirror_weapon(u16 client_id, u8 slot, pcstr section, u8 addon_state)
{
    if (!g_pGameLevel) return;

    CObject* obj = Level().Objects.net_Find(client_id);
    if (!obj) return;

    CInventoryOwner* io = smart_cast<CInventoryOwner*>(obj);
    if (!io) return;

    // slot 0 = NO_ACTIVE_SLOT → deactivate. Mark the cached entry as inactive
    // so a subsequent equip with the same {section, slot} doesn't hit the
    // same-slot+section "true no-op" early return below and skip re-activation.
    if (slot == 0)
    {
        io->inventory().Activate(0);
        if (auto it = m_mirror_weapons.find(client_id); it != m_mirror_weapons.end())
            it->second.slot = 0;
        return;
    }

    // No weapon section → nothing to spawn
    if (!section || !section[0]) return;

    // Re-activation after deactivate (slot 0): cached entry's slot was zeroed
    // by the slot==0 branch above. Same section, weapon entity still alive in
    // the proxy inventory — just queue an activation and restore the slot. No
    // release/respawn churn.
    auto it = m_mirror_weapons.find(client_id);
    if (it != m_mirror_weapons.end()
        && it->second.slot == 0
        && it->second.section == section)
    {
        it->second.slot = slot;
        it->second.addon_state = addon_state;
        m_pending_activations.push_back({ client_id, slot, Device.dwTimeGlobal + ACTIVATE_TIMEOUT_MS });
        return;
    }

    // Same slot+section: either a true no-op or an addon-only change (e.g. user
    // attached a scope without switching weapons). Update in place — no re-spawn.
    if (it != m_mirror_weapons.end()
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
        m_pending_activations.push_back({ client_id, slot, Device.dwTimeGlobal + ACTIVATE_TIMEOUT_MS });
        return;
    }

    // Release old dummy if present
    release_mirror_weapon(client_id);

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
        Msg("![xrRazom][Client] ensure_mirror_weapon: spawn_item(%s) failed for client_id=%u",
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
        Msg("![xrRazom][Client] ensure_mirror_weapon: Process_spawn failed for client_id=%u", client_id);
        return;
    }

    m_mirror_weapons[client_id] = { section, se->ID, slot, addon_state };
    m_pending_activations.push_back({ client_id, slot, Device.dwTimeGlobal + ACTIVATE_TIMEOUT_MS });
}

// ── Mirror detector attachment + arm pose (peer-side) ────────────────────────
// Two independent effects both managed here:
//
//   1. MESH ATTACHMENT — script_attachment on bip01_l_hand showing the detector
//      world model.  Only created/destroyed when the section actually changes.
//
//   2. ARM POSE — bone callbacks on bip01_l_upperarm + bip01_l_forearm that
//      raise the left arm into a "holding" pose (see xrr_player_lean.cpp for
//      tunable constants).  Re-applied on EVERY call so that a visual (outfit)
//      swap — which rebuilds IKinematics and silently clears all callbacks —
//      self-heals without needing a separate retry site.
//
// RENDERING TOGGLE
//   Set XRR_DETECTOR_RENDER = true to re-enable once pose work is ready.
//   The RPC wire (PLAYER_EQUIPPED detector_sec field) and change-detection in
//   xrr_player_sync_poll_equipped remain active regardless — the section is
//   tracked in m_mirror_detector_sections even when rendering is off, so
//   enabling the flag later requires no structural changes.
static constexpr bool XRR_DETECTOR_RENDER = false;

void XrrNetManager::ensure_mirror_detector(u16 client_id, pcstr section)
{
    if (!g_pGameLevel) return;

    xr_string new_sec = section ? section : "";

    auto it = m_mirror_detector_sections.find(client_id);
    xr_string cur_sec = (it != m_mirror_detector_sections.end()) ? it->second : "";

    // Always track section state — the RPC and change-detection stay hot even
    // while rendering is disabled so enabling XRR_DETECTOR_RENDER later needs
    // no structural change.
    if (new_sec != cur_sec)
        m_mirror_detector_sections[client_id] = new_sec;

    if (!XRR_DETECTOR_RENDER) return;

    CObject* obj = Level().Objects.net_Find(client_id);
    CGameObject* proxy_go = smart_cast<CGameObject*>(obj);

    // ── Mesh attachment: only swap when section actually changes ──────────────
    if (new_sec != cur_sec)
    {
        if (!cur_sec.empty() && proxy_go)
            proxy_go->remove_child("xrr_detector", true);

        if (!new_sec.empty() && proxy_go)
        {
            if (!pSettings->line_exist(new_sec.c_str(), "visual"))
            {
                Msg("![xrRazom][Client] ensure_mirror_detector: no 'visual' key for section '%s'", new_sec.c_str());
            }
            else
            {
                pcstr ogf_path = pSettings->r_string(new_sec.c_str(), "visual");
                script_attachment* att = xr_new<script_attachment>("xrr_detector", ogf_path);

                if (IKinematics* K = smart_cast<IKinematics*>(proxy_go->Visual()))
                {
                    u16 lhand = K->LL_BoneID("bip01_l_hand");
                    if (lhand != BI_NONE)
                        att->SetParentBone(lhand);
                }

                // Per-section mesh pose (no rebuild needed — edit LTX, rejoin):
                //   xrr_hand_offset_pos = x, y, z  ; bone-space translation (metres)
                //   xrr_hand_offset_rot = H, P, B  ; heading/pitch/bank (radians)
                if (pSettings->line_exist(new_sec.c_str(), "xrr_hand_offset_pos"))
                    att->SetPosition(pSettings->r_fvector3(new_sec.c_str(), "xrr_hand_offset_pos"));
                if (pSettings->line_exist(new_sec.c_str(), "xrr_hand_offset_rot"))
                    att->SetRotation(pSettings->r_fvector3(new_sec.c_str(), "xrr_hand_offset_rot"));

                proxy_go->add_attachment("xrr_detector", att);
            }
        }
    }

    // ── Arm pose: always (re)apply ────────────────────────────────────────────
    // Called unconditionally so a visual swap (outfit change) that rebuilt
    // IKinematics and cleared callbacks is healed without a separate retry site.
    // xrr_install_detector_arm is idempotent when callbacks are already in place.
    if (!new_sec.empty())
        xrr_install_detector_arm(obj);
    else
        xrr_uninstall_detector_arm(obj);
}

void XrrNetManager::release_mirror_detector(u16 client_id)
{
    auto it = m_mirror_detector_sections.find(client_id);
    if (it == m_mirror_detector_sections.end())
        return;

    if (!it->second.empty() && g_pGameLevel)
    {
        if (CObject* obj = Level().Objects.net_Find(client_id))
        {
            if (CGameObject* go = smart_cast<CGameObject*>(obj))
                go->remove_child("xrr_detector", true);
            xrr_uninstall_detector_arm(obj);
        }
    }

    m_mirror_detector_sections.erase(it);
}

// ── Mirror flashlight (peer-side) ────────────────────────────────────────────
// Spawns a CTorch on the proxy stalker the first time the peer's actor turns
// theirs on, and toggles via CTorch::Switch thereafter.
//
// Vanilla NPC torches work because the torch is in default supplies and goes
// through the standard inventory pickup chain on spawn:
//
//   net_Spawn → OnH_A_Chield → inventory().Take → routes by BaseSlot →
//   CInventory::Slot → CTorch::OnMoveToSlot → CAttachmentOwner::attach()
//
// Last step makes the torch a renderable child of the parent's torch_def_bone
// (the "head torch" model that visibly appears) AND lets CTorch::UpdateCL
// position light_render correctly via the parent's bone transforms.
//
// Spawning AFTER the stalker is online doesn't reliably auto-route through
// Slot — so we drive Slot() ourselves once the CObject is online, ensuring
// OnMoveToSlot/attach fire.
//
// Section change (rare — flashlight upgrade) triggers release+respawn so the
// new section's light params are loaded.

// Apply Slot placement + attach + Switch to a tracked mirror torch. Returns
// true if the CObject was online and the chain ran (or was already in the
// target state); false if the CObject hasn't come online yet — caller defers.
static bool xrr_apply_mirror_torch(CObject* parent_obj, u16 item_id, bool on)
{
    CObject* torch_obj = Level().Objects.net_Find(item_id);
    if (!torch_obj) return false;

    CTorch* torch = smart_cast<CTorch*>(torch_obj);
    if (!torch) return true;  // wrong class — nothing useful to retry

    CInventoryOwner* io = smart_cast<CInventoryOwner*>(parent_obj);

    // Drive Slot placement so the inventory tracks the torch in TORCH_SLOT —
    // dynamically-spawned children skip the auto-routing that vanilla supplies
    // get, so we do it explicitly. bNotActivate keeps the torch out of the
    // active item slot; strict_placement bypasses CanPutInSlot.
    if (io && !io->inventory().InSlot(torch))
        io->inventory().Slot(TORCH_SLOT, torch, /*bNotActivate*/true, /*strict_placement*/true);

    // enable(true) is the call vanilla NPC scripts make via
    // :enable_attachable_item(true). It flips m_enabled (so can_attach passes)
    // AND recursively invokes owner->attach(this), routing the torch's XFORM
    // through AttachmentCallback against the parent's bone (`bip01_head` per
    // device_torch ltx). Without it, attach silently no-ops and the torch
    // renders at its spawn coordinates instead of the head.
    if (CAttachableItem* attachable = smart_cast<CAttachableItem*>(torch))
    {
        if (!attachable->enabled())
            attachable->enable(true);
    }

    torch->Switch(on);
    return true;
}

void XrrNetManager::ensure_mirror_torch(u16 client_id, pcstr section, bool on)
{
    if (!g_pGameLevel) return;

    CObject* obj = Level().Objects.net_Find(client_id);
    if (!obj) return;
    if (!smart_cast<CInventoryOwner*>(obj)) return;

    xr_string new_sec = section ? section : "";

    auto it = m_mirror_torches.find(client_id);
    bool have_entry = (it != m_mirror_torches.end());

    // Self-heal: if the tracked CObject went offline for any reason, drop the
    // stale entry so the on-toggle path falls through to a fresh respawn
    // instead of forever deferring against a dead id.
    if (have_entry && !Level().Objects.net_Find(it->second.item_id))
    {
        release_mirror_torch(client_id);
        have_entry = false;
        it = m_mirror_torches.end();
    }

    // Off + nothing tracked → noop.
    if (!on && !have_entry) return;

    // Off with a tracked torch → flip the switch in place, keep the item alive
    // so the next on-toggle is a single Switch(true) without respawn churn.
    if (!on && have_entry)
    {
        if (!xrr_apply_mirror_torch(obj, it->second.item_id, false))
            m_pending_torch_switches.push_back({ client_id, false, Device.dwTimeGlobal + ACTIVATE_TIMEOUT_MS });
        it->second.on = false;
        return;
    }

    // Section change (rare — flashlight upgrade) → respawn with new params.
    if (have_entry && it->second.section != new_sec)
    {
        release_mirror_torch(client_id);
        have_entry = false;
        it = m_mirror_torches.end();
    }

    // Same section, already tracked → just flip the switch.
    if (have_entry)
    {
        if (!xrr_apply_mirror_torch(obj, it->second.item_id, true))
            m_pending_torch_switches.push_back({ client_id, true, Device.dwTimeGlobal + ACTIVATE_TIMEOUT_MS });
        it->second.on = true;
        return;
    }

    // Fresh spawn requested with no section → nothing to spawn.
    if (new_sec.empty()) return;

    CALifeSimulator* a = const_cast<CALifeSimulator*>(ai().get_alife());
    if (!a) return;
    if (!Level().Server) return;

    CCustomMonster* monster = smart_cast<CCustomMonster*>(obj);
    if (!monster) return;

    const Fvector& pos = monster->Position();
    u32 lvid = monster->ai_location().level_vertex_id();
    u16 gvid = monster->ai_location().game_vertex_id();

    // Mirror the ensure_mirror_weapon spawn pattern: alife->spawn_item, then
    // Process_spawn so the server entity registry picks it up.
    NET_Packet packet;
    packet.w_begin(M_SPAWN);
    packet.w_stringZ(new_sec.c_str());

    CSE_Abstract* item = a->spawn_item(new_sec.c_str(), pos, lvid, gvid, client_id, false);
    if (!item)
    {
        Msg("![xrRazom][Client] ensure_mirror_torch: spawn_item(%s) failed for client_id=%u",
            new_sec.c_str(), client_id);
        return;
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
        Msg("![xrRazom][Client] ensure_mirror_torch: Process_spawn failed for client_id=%u", client_id);
        return;
    }

    MirrorTorch entry;
    entry.section = new_sec;
    entry.item_id = se->ID;
    entry.on      = true;
    m_mirror_torches[client_id] = entry;

    // CObject usually isn't online the same tick Process_spawn returned;
    // defer the apply to drain_pending_torch_switches.
    if (!xrr_apply_mirror_torch(obj, se->ID, true))
        m_pending_torch_switches.push_back({ client_id, true, Device.dwTimeGlobal + ACTIVATE_TIMEOUT_MS });
}

void XrrNetManager::drain_pending_torch_switches()
{
    if (!g_pGameLevel || m_pending_torch_switches.empty()) return;

    auto it = std::remove_if(m_pending_torch_switches.begin(), m_pending_torch_switches.end(),
        [this](PendingTorchSwitch& entry)
        {
            auto mit = m_mirror_torches.find(entry.client_id);
            if (mit == m_mirror_torches.end())
                return true;  // mirror torch released — drop the request

            CObject* parent_obj = Level().Objects.net_Find(entry.client_id);
            if (parent_obj && xrr_apply_mirror_torch(parent_obj, mit->second.item_id, entry.on))
            {
                mit->second.on = entry.on;
                return true;
            }

            if (Device.dwTimeGlobal > entry.deadline_ms)
            {
                Msg("![xrRazom][torch] drain: item=%u never came online for client=%u",
                    (unsigned)mit->second.item_id, entry.client_id);
                return true;
            }
            return false;  // keep waiting
        });

    m_pending_torch_switches.erase(it, m_pending_torch_switches.end());
}

void XrrNetManager::release_mirror_torch(u16 client_id)
{
    auto it = m_mirror_torches.find(client_id);
    if (it == m_mirror_torches.end()) return;

    u16 item_id = it->second.item_id;
    if (g_pGameLevel && Level().Server)
    {
        // objects() is protected on the non-const overload; resolve through the
        // const accessor (matches release_mirror_weapon's pattern), then drop
        // const for release().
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
    m_mirror_torches.erase(it);
}

void XrrNetManager::drain_pending_slot_activations()
{
    if (!g_pGameLevel || m_pending_activations.empty()) return;

    auto it = std::remove_if(m_pending_activations.begin(), m_pending_activations.end(),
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
            auto wit = m_mirror_weapons.find(entry.client_id);
            if (wit != m_mirror_weapons.end() && wit->second.slot == entry.slot)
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
                if (wit != m_mirror_weapons.end())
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

    m_pending_activations.erase(it, m_pending_activations.end());
}

// ── Mirror spawn/setup (replaces Lua OnAlifeOnlineBulk path) ─────────────────

void XrrNetManager::drain_pending_mirror_spawns()
{
    if (!g_pGameLevel || m_pending_mirror_spawns.empty()) return;

    CALifeSimulator* a = const_cast<CALifeSimulator*>(ai().get_alife());
    if (!a) return;

    auto it = std::remove_if(m_pending_mirror_spawns.begin(), m_pending_mirror_spawns.end(),
        [this, a](PendingMirrorSpawn& entry)
        {
            // Already mirrored?
            if (mirror_client_id(entry.host_id) != u16(-1))
                return true;

            Fvector pos{ entry.x, entry.y, entry.z };
            CSE_Abstract* se = a->spawn_item(entry.section.c_str(), pos, entry.lvid, entry.gvid, u16(-1), true);
            if (!se)
            {
                Msg("![xrRazom][Client] MirrorSpawn failed: host=%u sec=%s", entry.host_id, entry.section.c_str());
                return true;
            }

            // Set visual if provided
            if (!entry.visual.empty())
            {
                if (auto* visual = smart_cast<CSE_Visual*>(se))
                    visual->set_visual(entry.visual.c_str());
            }

            // Set character name if provided. Both fields must be written:
            // CInventoryOwner::load (called during net_Spawn) reassigns
            // m_game_name = TranslateName(m_character_name_str.c_str()), which
            // clobbers a m_character_name-only assignment with TranslateName("").
            // Match spawn_peer_proxy's pattern: raw key in *_str, translated in
            // the display field.
            if (!entry.char_name.empty())
            {
                if (auto* trader = smart_cast<CSE_ALifeTraderAbstract*>(se))
                {
                    trader->m_character_name_str = entry.char_name;
                    trader->m_character_name     = TranslateName(entry.char_name.c_str());
                }
            }

            u16 client_id = static_cast<u16>(se->ID);

            // planner_state == 254 marks this as a player dummy (host's actor representation)
            if (entry.planner_state == 254)
            {
                // Source netid is captured from the bulk header by the receive handler.
                u64 host_netid = m_inbound_bulk_source_netid;
                register_player_dummy(host_netid, entry.host_id, client_id);
                Msg("[xrRazom][Client] PlayerDummySpawn: host_netid=%llu host=%u → client=%u sec=%s",
                    host_netid, entry.host_id, client_id, entry.section.c_str());
            }
            else
            {
                register_mirror(entry.host_id, client_id);
            }

            // Push setup entry for deferred CObject work
            PendingMirrorSetup setup;
            setup.client_id     = client_id;
            setup.weap_slot     = entry.weap_slot;
            setup.weap_sec      = entry.weap_sec;
            setup.visual        = entry.visual;
            setup.body_state    = entry.body_state;
            setup.mental_state  = entry.mental_state;
            setup.movement_type = entry.movement_type;
            setup.flags         = entry.flags;
            setup.planner_state = entry.planner_state;
            setup.invulnerable  = entry.invulnerable;
            setup.deadline_ms   = Device.dwTimeGlobal + 3000u;
            m_pending_mirror_setups.push_back(std::move(setup));

            Msg("[xrRazom][Client] MirrorSpawn: host=%u → client=%u sec=%s",
                entry.host_id, client_id, entry.section.c_str());
            return true;
        });

    m_pending_mirror_spawns.erase(it, m_pending_mirror_spawns.end());
}

void XrrNetManager::drain_pending_mirror_setups()
{
    if (!g_pGameLevel || m_pending_mirror_setups.empty()) return;

    CALifeSimulator* a = const_cast<CALifeSimulator*>(ai().get_alife());
    if (!a) return;

    auto it = std::remove_if(m_pending_mirror_setups.begin(), m_pending_mirror_setups.end(),
        [this, a](PendingMirrorSetup& entry)
        {
            CObject* obj = Level().Objects.net_Find(entry.client_id);
            if (!obj)
            {
                if (Device.dwTimeGlobal > entry.deadline_ms)
                {
                    Msg("![xrRazom][Client] MirrorSetup timeout: client=%u", entry.client_id);
                    return true;
                }
                return false;  // keep waiting
            }

            // Discard any weapon spawned by an earlier ensure_mirror_weapon call (e.g. from
            // a PLAYER_EQUIPPED that arrived while the CObject was just coming online).
            // If we skip this, the inventory cleanup below releases that item while
            // m_mirror_weapons still holds a stale {sec, slot} entry, causing ensure_mirror_weapon
            // to hit the "same slot+section → no-op" guard and never re-spawn the weapon.
            release_mirror_weapon(entry.client_id);
            // Same reasoning for any torch spawned by an early PLAYER_EQUIPPED:
            // the inventory cleanup below would release the alife item while
            // m_mirror_torches still tracks it, causing the next ensure call to
            // believe the torch is alive and skip the respawn.
            release_mirror_torch(entry.client_id);

            // Inventory cleanup: release non-outfit/non-helmet items
            CInventoryOwner* io = smart_cast<CInventoryOwner*>(obj);
            if (io)
            {
                xr_vector<u16> to_release;
                for (auto it_item = io->inventory().m_all.begin();
                     it_item != io->inventory().m_all.end(); ++it_item)
                {
                    CInventoryItem* item = *it_item;
                    pcstr sec = item->object().cNameSect().c_str();
                    // Keep outfit and helmet
                    if (std::strncmp(sec, "outfit_", 7) != 0 && std::strncmp(sec, "helm_", 5) != 0)
                        to_release.push_back(item->object().ID());
                }
                for (u16 item_id : to_release)
                {
                    // objects() is protected for non-const; use const version via const_cast
                    const CALifeSimulator* ca = ai().get_alife();
                    CSE_Abstract* item_se = ca->objects().object(item_id, true);
                    if (item_se) a->release(item_se, true);
                }
            }

            // Attach mirror weapon
            if (!entry.weap_sec.empty() && entry.weap_slot > 0)
                ensure_mirror_weapon(entry.client_id, entry.weap_slot, entry.weap_sec.c_str());

            // Apply initial AI state for stalkers
            CAI_Stalker* st = smart_cast<CAI_Stalker*>(obj);
            if (st)
            {
                using namespace MonsterSpace;

                // Decode body state from flags
                EBodyState body = (entry.flags & FLAG_CROUCH) ? eBodyStateCrouch : eBodyStateStand;

                // entry.movement_type is the raw EMovementType enum value the host
                // wrote in derive_stalker_initial_state (xrr_mirror_send.cpp): Walk=0,
                // Run=1, Stand=2. The previous "vtier" decoding here mismapped every
                // case (Walk→Stand, Run→Walk, Stand→Run) and was only invisible
                // because CAI_Stalker::UpdateCL used to override movement_type every
                // frame from NET position deltas.
                EMovementType mtype = static_cast<EMovementType>(entry.movement_type);
                if (mtype != eMovementTypeWalk && mtype != eMovementTypeRun
                    && mtype != eMovementTypeStand)
                    mtype = eMovementTypeStand;

                // Decode mental state from flags bits
                u8 mental_bits = entry.flags & (FLAG_MENTAL_LO | FLAG_MENTAL_HI);
                EMentalState mental;
                if (mental_bits == FLAG_MENTAL_LO)
                    mental = eMentalStateDanger;
                else if (mental_bits == FLAG_MENTAL_HI)
                    mental = eMentalStatePanic;
                else
                    mental = eMentalStateFree;

                // Apply initial body/movement/mental state. Body and mental
                // are deduped via caches on XrrNetManager so the runtime
                // AI_FLAGS path (apply_stalker_flags) doesn't re-issue them.
                // movement_type is set once here for the initial pose; the
                // receiver-side speed-derive in CAI_Stalker::UpdateCL takes
                // over from the next frame onward, classifying tier from the
                // NET-deque velocity window.
                st->movement().set_body_state(body);
                m_mirror_last_body_state[entry.client_id] = static_cast<u8>(body);
                st->movement().set_movement_type(mtype);

                // Apply mental state — guard Free+Crouch (invalid combination)
                if (!(mental == eMentalStateFree && body == eBodyStateCrouch))
                {
                    st->movement().set_mental_state(mental);
                    m_mirror_last_mental_state[entry.client_id] = static_cast<u8>(mental);
                }

                // Apply planner state for Layer 2 animations.
                // 254 is the player-dummy sentinel; skip it (not a valid anim state).
                if (entry.planner_state != u8(-1) && entry.planner_state != 254)
                    st->animation().set_mirror_planner_state(static_cast<u32>(entry.planner_state));

                // Player dummies are driven by PLAYER_STATE health from the sender;
                // they must not take peer-local damage (host godmode wouldn't apply
                // here, NPCs/anomalies could otherwise kill the proxy). Set early so
                // the proxy is shielded before the first PLAYER_STATE arrives.
                // The PLAYER_STATE handler also re-asserts this idempotently.
                if (entry.planner_state == 254 && !xrr_friendly_fire())
                    st->invulnerable(true);

                // Apply invulnerability for regular NPC mirrors (quest NPCs, etc.).
                // Player dummies already handled above; this path covers planner != 254.
                if (entry.planner_state != 254 && entry.invulnerable)
                    st->invulnerable(true);
            }

            Msg("[xrRazom][Client] MirrorSetup done: client=%u", entry.client_id);
            return true;
        });

    m_pending_mirror_setups.erase(it, m_pending_mirror_setups.end());
}

// ── Peer grenade throw handling ───────────────────────────────────────────────
// Host sends GRENADE_THROW with target position. Peer reconstructs trajectory
// from mirror stalker's position, spawns grenade, activates physics shell.

void XrrNetManager::drain_pending_grenades()
{
    if (!g_pGameLevel || m_pending_peer_grenades.empty()) return;

    CALifeSimulator* a = const_cast<CALifeSimulator*>(ai().get_alife());
    if (!a) return;

    auto it = std::remove_if(m_pending_peer_grenades.begin(), m_pending_peer_grenades.end(),
        [this, a](PendingPeerGrenade& e)
        {
            // Phase 1: spawn the grenade entity
            if (e.entity_id == 0)
            {
                CSE_Abstract* se = a->spawn_item(e.section.c_str(), e.pos, e.lvid, e.gvid, u16(-1), true);
                if (!se)
                {
                    Msg("![xrRazom] PeerGrenade spawn failed: sec=%s", e.section.c_str());
                    return true;
                }
                e.entity_id = se->ID;
                e.deadline_ms = Device.dwTimeGlobal + 500u;
                return false;  // keep waiting for CObject
            }

            // Phase 2: activate physics shell once CObject is available
            CObject* obj = Level().Objects.net_Find(e.entity_id);
            if (!obj)
            {
                if (Device.dwTimeGlobal > e.deadline_ms)
                {
                    Msg("![xrRazom] PeerGrenade timeout: entity=%u sec=%s", e.entity_id, e.section.c_str());
                    return true;
                }
                return false;  // keep waiting
            }

            CMissile* missile = smart_cast<CMissile*>(obj);
            if (missile)
            {
                missile->peer_activate_throw(e.pos, e.vel);
                // Attribute the explosion to the mirror stalker so
                // CExplosive::Explode's xrr_is_mirror_npc(Initiator()) gate
                // suppresses frag bullets + blast-wave hits. Without an
                // initiator, Initiator() falls back to the grenade's own ID
                // and the gate misses.
                if (CExplosive* explosive = smart_cast<CExplosive*>(obj))
                    explosive->SetInitiator(e.initiator_id);
            }
            return true;  // done
        });

    m_pending_peer_grenades.erase(it, m_pending_peer_grenades.end());
}

// ── PEER_NPC_HIT send (peer side) ─────────────────────────────────────────────
// Called from CEntityAlive::Hit for every hit that lands on any entity. Guards
// ensure we only fire when running as a peer (non-host) that just hit a mirror NPC
// with the local actor as the attacker.

void xrr_send_peer_npc_hit(u16 target_client_id, const SHit& hit)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || mgr->is_host() || !mgr->is_session_active()) return;

    // Must be a mirror NPC — not a player dummy (those are peer avatars, not NPCs).
    if (!mgr->is_mirror_client(target_client_id)) return;
    if (mgr->is_player_dummy_local(target_client_id)) return;

    // Attacker must be the local actor (not another NPC or an explosion).
    if (!g_pGameLevel) return;
    CObject* local_actor = Level().CurrentEntity();
    if (!local_actor || hit.who != local_actor) return;

    // Resolve the host's authoritative NPC id.
    const u32 target_host_id = mgr->mirror_host_id(target_client_id);
    if (target_host_id == 0) return;

    XrrWriter w;
    w.w_u64(mgr->get_my_snetid());          // sender netid → host resolves peer proxy
    w.w_u16(static_cast<u16>(target_host_id));
    w.w_f32(hit.power);
    w.w_f32(hit.dir.x); w.w_f32(hit.dir.y); w.w_f32(hit.dir.z);
    w.w_u16(hit.boneID);
    w.w_u8(static_cast<u8>(hit.hit_type));
    w.w_f32(hit.impulse);

    mgr->send_to_host_reliable(XrrMsgType::PEER_NPC_HIT, w.buf);
}

// ── PEER_ACTOR_HIT send (peer side, PvP) ──────────────────────────────────────
// Called from CEntityAlive::Hit alongside xrr_send_peer_npc_hit. Mirror function
// for player-dummy targets: when the peer's local actor lands a hit on the host's
// player-dummy on the peer's machine AND FF is on, relays the hit to the host so
// the host applies authoritative damage to its own actor.

void xrr_send_peer_actor_hit(u16 target_client_id, const SHit& hit)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || mgr->is_host() || !mgr->is_session_active()) return;

    // FF/PvP gate — when off, peer projectiles never propagate to host actor.
    if (!xrr_friendly_fire()) return;

    // Target must be a player dummy on this peer (host's avatar, in our case).
    if (!mgr->is_player_dummy_local(target_client_id)) return;

    // Attacker must be the local actor (not another NPC, not a hit relay).
    if (!g_pGameLevel) return;
    CObject* local_actor = Level().CurrentEntity();
    if (!local_actor || hit.who != local_actor) return;

    XrrWriter w;
    w.w_u64(mgr->get_my_snetid());          // sender netid → host identifies which peer hit it
    w.w_f32(hit.power);
    w.w_f32(hit.dir.x); w.w_f32(hit.dir.y); w.w_f32(hit.dir.z);
    w.w_u16(hit.boneID);
    w.w_u8(static_cast<u8>(hit.hit_type));
    w.w_f32(hit.impulse);

    mgr->send_to_host_reliable(XrrMsgType::PEER_ACTOR_HIT, w.buf);
}

// ── NPC_HIT_PEER send (host side) ─────────────────────────────────────────────
// Called from CCustomMonster::Hit before the invulnerability gate. Guards ensure
// we only fire on the host when an NPC hit lands on a player-dummy proxy.

void xrr_relay_npc_hit_to_peer(u16 target_local_id, const SHit& hit)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host() || !mgr->is_session_active()) return;

    // Target must be a player dummy (the peer's proxy stalker on the host).
    if (!mgr->is_player_dummy_local(target_local_id)) return;

    // PvP: actor→proxy hits relay only when FF is on. Otherwise drop them so
    // the host's actor can't damage another player. (NPC→proxy hits always
    // relay so vanilla NPCs still threaten remote players.)
    if (!g_pGameLevel) return;
    CObject* local_actor = Level().CurrentEntity();
    if (hit.who == local_actor && !xrr_friendly_fire()) return;

    // On the host, local_id == host_id for spawned objects.
    const u32 proxy_host_id    = static_cast<u32>(target_local_id);
    const u32 attacker_host_id = hit.who ? static_cast<u32>(hit.who->ID()) : 0u;

    mgr->relay_npc_hit_to_peer(attacker_host_id, proxy_host_id,
                                hit.power, hit.dir,
                                hit.boneID, static_cast<u8>(hit.hit_type),
                                hit.impulse);
}
