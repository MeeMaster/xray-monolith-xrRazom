#include "stdafx.h"
#include "pch_script.h"
#include "xrr_mirror_registry.h"
#include "../net/xrr_net_manager.h"
#include "../core/xrr_buf.h"
#include "../sync/xrr_entity_release.h"
#include "../sync/xrr_item_snapshot.h"   // XrrItemSnapshot (baked fallback spawn)
#include "../sync/xrr_container_sync.h"  // xrr_spawn_item_with_snapshot, xrr_defer_item_props
#include "../sync/xrr_possession.h"      // xrr_avatar_gear_pending (Wave 2 Stage 1)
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

// Pending-arm deadline. Each tick the drain re-tries reconcile_active_weapon, waiting for
// the desired weapon to appear in the NPC's inventory — either from the NPC-inventory
// snapshot (join/corpse NPCs) or a fallback spawn (runtime NPCs). The wait covers the
// snapshot landing + the weapon CObject coming online, which can span several ticks on a
// dense join wave. Only past this deadline (with no snapshot coming) do we fallback-spawn.
static constexpr u32 ACTIVATE_TIMEOUT_MS = 6000u;
// Covers the host's deferred snapshot broadcast (settle poll, ≤3 s) plus wire
// latency, while staying under ACTIVATE_TIMEOUT_MS so the last resort still
// fires for a snapshot that never lands.
static constexpr u32 NPC_SNAPSHOT_EXPECT_MS = 5000u;

// Deadline for replaying a WEAPON_CHANGE that beat its mirror into existence. On a
// level transition the peer is still loading when the host fires these, so the gap
// to mapping + online can span a load screen — keep the bound generous, but drop
// the entry eventually so an NPC that went offline host-side doesn't leak.
static constexpr u32 WEAPON_CHANGE_RETRY_TIMEOUT_MS = 15000u;

// ── Mirror weapon magazine refill (peer-side fire sync) ───────────────────────

// CInventoryOwner, not CAI_Stalker: the actor-class peer avatar replays shots
// through the same channel (handle_actor_shots → fire_mirror_shells).
void MirrorRegistry::refill_weapon(CInventoryOwner* st, bool force)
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
    // This is a visual-only sync: mirror bullets don't deal damage (SendHitAllowed guard).
    // No log here: fire_mirror_shells force-calls this per shell (hot path) — a Msg would spam.
    w->RefillMagazineForMirror();
}

// ── Mirror weapon state management (peer-side) ─────────────────────────────────

void MirrorRegistry::release_weapon(u16 client_id)
{
    auto it = m_weapons.find(client_id);
    if (it == m_weapons.end()) return;

    u16 item_id = it->second.item_id;

    // Level().Server exists even in singleplayer (local server for A-Life)
    // but we guard for safety during level transitions.
    // Validate the alife object registry too: the mirror weapon may have been
    // released elsewhere (e.g. NPC AI dropping a bolt). xrr_release_entity sends
    // GE_DESTROY for the online weapon — the engine detaches + destroys its addon
    // children first, then frees the CSE/id. A raw alife->release() here would
    // orphan the live CObject and recycle its id under it.
    if (g_pGameLevel && Level().Server && ai().get_alife()
        && ai().get_alife()->objects().object(item_id, true))
    {
        xrr_release_entity(item_id);
        Msg("[xrRazom][Client] release_weapon: client_id=%u item_id=%u", client_id, item_id);
    }
    m_weapons.erase(it);
}

// Wave 6 §1 duty 4 — see the header for why this is not release_weapon.
u16 MirrorRegistry::forget_weapon_item(u16 item_id)
{
    for (auto it = m_weapons.begin(); it != m_weapons.end(); ++it)
    {
        // MirrorWeapon::item_id defaults to 0, not 0xffff — an entry still at 0
        // has never been bound to an entity by reconcile_active_weapon, so it
        // names nothing and must not be matched by a query for id 0.
        if (it->second.item_id == 0 || it->second.item_id != item_id) continue;
        const u16 cid = it->first;
        Msg("[xrRazom][possess] forget_weapon_item: client_id=%u item_id=%u (%s) moved out by the "
            "verb — tracking dropped, entity NOT destroyed",
            cid, item_id, it->second.section.c_str());
        m_weapons.erase(it);
        return cid;
    }
    return u16(-1);
}

// Wave 6 stage 3: resolve a tracked entry against the owner's online items,
// id-keyed. Once reconcile has bound item_id, only that exact object satisfies
// the entry — a bare section match could claim a DIFFERENT copy of the same
// section (the rebind hazard named at forget_weapon_item; an avatar with a real
// inventory can hold two of one section). The section search remains as the
// binding step for unbound entries (0 = never bound, u16(-1) = reset on a
// section change) and as the re-bind when the bound entity itself left the
// inventory (a snapshot re-apply releases old ids and spawns new ones — a
// strict id match there would leave the mirror unarmed until the next
// WEAPON_CHANGE).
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

// Make the desired weapon (m_weapons[client_id]) the active item, using an item ALREADY
// in the NPC's inventory — placed there by the NPC-inventory snapshot, or by a
// fallback spawn. This is the vanilla model: weapons live in the inventory; "switching
// weapons" is just Activate(slot) / strapped_mode, never create/destroy. Returns true once
// our weapon is the active item (or holstered); false if it isn't in the inventory yet.
bool MirrorRegistry::reconcile_active_weapon(u16 client_id)
{
    auto wit = m_weapons.find(client_id);
    if (wit == m_weapons.end()) return true;        // nothing desired

    if (!g_pGameLevel) return false;
    CObject* obj = Level().Objects.net_Find(client_id);
    if (!obj) return false;
    CInventoryOwner* io = smart_cast<CInventoryOwner*>(obj);
    if (!io) return false;

    const u8 slot = wit->second.slot;

    // slot 0 = holstered: nothing active. The weapon stays in inventory (vanilla).
    if (slot == 0)
    {
        io->inventory().Activate(0);
        return true;
    }
    if (wit->second.section.empty()) return true;

    // Find the desired weapon already in the inventory — id-keyed via
    // find_desired_item (stage 3), section only as the binding/re-bind step.
    // Snapshot- or fallback-spawned.
    CInventoryItem* found = find_desired_item(wit->second, io);
    if (!found) return false;                        // not in inventory yet

    // Force it into the active slot and activate. strict_placement writes m_slots[slot]
    // directly, so it wins regardless of BaseSlot — no destructive slot-strip needed
    // (mirrors carry no default supplies post-0093b546).
    io->inventory().Slot(slot, found, /*bNotActivate*/true, /*strict_placement*/true);
    io->inventory().Activate(slot);

    if (CWeapon* wpn = smart_cast<CWeapon*>(found))
    {
        wpn->SetAddonsState(wit->second.addon_state);
        wpn->InitAddons();              // re-load addon-derived params (e.g. GL launch speed)
        wpn->UpdateAddonsVisibility();  // refresh world-model bones (silencer/scope/GL)
    }
    wit->second.item_id = found->object().ID();

    if (io->inventory().GetActiveSlot() == slot)
    {
        CInventoryItem* active = io->inventory().ActiveItem();
        if (active && active->object().ID() == wit->second.item_id)
            return true;
    }
    return false;
}

// Fallback only: spawn the desired weapon into the NPC's inventory. Used for runtime NPCs
// that never receive an NPC-inventory snapshot (join/corpse NPCs get the weapon from
// the snapshot instead). Spawns as a child of the NPC; it lands in m_all when it comes
// online, and reconcile_active_weapon then activates it. Does NOT activate or track here.
void MirrorRegistry::spawn_weapon_entity(u16 client_id)
{
    auto wit = m_weapons.find(client_id);
    if (wit == m_weapons.end() || wit->second.section.empty()) return;
    if (!g_pGameLevel) return;

    // CGameObject, not CCustomMonster: player avatars (CXrrPeerAvatar) are
    // CActor-derived — a SIBLING of CCustomMonster — and get their weapon only
    // through PLAYER_EQUIPPED → ensure_weapon → this fallback (no NPC-inventory
    // snapshot). The old cast silently dropped them empty-handed. Everything
    // used below (Position, ai_location, parenting by id) lives on CGameObject.
    CGameObject* owner = smart_cast<CGameObject*>(Level().Objects.net_Find(client_id));
    if (!owner) return;

    CALifeSimulator* a = const_cast<CALifeSimulator*>(ai().get_alife());
    if (!a) return;

    // Desired weapon as a snapshot (copies section: spawn may rehash m_weapons).
    // Baseline is all the equip channels carry — section + addon bitfield.
    XrrItemSnapshot snap;
    snap.section     = wit->second.section.c_str();
    snap.addon_state = wit->second.addon_state;

    // A host-side peer avatar is NEVER fallback-spawned into: its weapon is a
    // real entity in its real inventory (Wave 2 Stage 1,
    // xrr_materialize_avatar_inventory), so minting here would be a second
    // copy with no shared identity — XrrItemSnapshot::from_item would claim an
    // identity it doesn't have. If materialisation missed the weapon the
    // avatar shows empty hands instead — cosmetic, host-side only, and the
    // arm-timeout diagnostic below still names it.
    // Stage 5b: the same applies to peer-side avatar mirrors once their
    // inventory is replicated for real (join/materialization dump + live
    // ITEM_MOVE facts).
    XrrNetManager* mgr = XrrNetManager::get();
    const bool is_avatar = mgr && (mgr->is_host() ? mgr->is_player_dummy(client_id)
                                                  : mgr->is_player_dummy_local(client_id));

    const Fvector& pos  = owner->Position();
    u32            lvid = owner->ai_location().level_vertex_id();
    u16            gvid = owner->ai_location().game_vertex_id();

    if (is_avatar)
    {
        // The bolt is the one hand item that has no shared identity to claim.
        // Every stalker mints its own in CInventoryOwner::spawn_supplies, and a
        // player's is machine-local the same way — it is never in the join facts,
        // so waiting for the avatar's replicated inventory waits forever and the
        // avatar stands empty-handed through every bolt the player draws. Mint
        // it exactly as the engine does: a non-alife child, cosmetic on this
        // machine only. It is NOT free — spawn_item goes through PerformIDgen,
        // which on a peer draws a host-leased id (xrServer.h:183) — so it is
        // minted once per avatar and tracked below like any other arm.
        //
        // PEER SIDE ONLY. On the host the avatar's inventory is the
        // authoritative one that xrr_materialize_avatar_inventory reconciles
        // against and that a corpse hands out when looted; a bolt with no
        // ITEM_MOVE and no PeerDb entry behind it does not belong there. The
        // host has never needed it — its avatar arm has not failed on a bolt.
        //
        // Both sections: the engine hardcodes "bolt", but a new game hands the
        // player either that or "bolt_bullet", and vanilla's own scripts test
        // the pair together (itms_manager, ui_mm_faction_select, the azazel /
        // warfare loadouts). Any other bolt-like section keeps the refusal below,
        // which is today's behaviour.
        const bool bolt = snap.section == "bolt" || snap.section == "bolt_bullet";
        if (bolt && mgr && !mgr->is_host())
        {
            // queue_arm clears `spawned` on a re-arm, so a second PLAYER_EQUIPPED
            // arriving before this mint reaches the inventory would mint again
            // and leave a permanent duplicate in the avatar's hands. The server
            // entity's child list is the latch owner_already_holds_desired
            // cannot be yet: spawn_item's packet is processed inline
            // (psNET_direct_connect), so the child is parented before the
            // CObject exists.
            if (CSE_Abstract* ase = xrr_server_entity(client_id))
                for (u16 child : ase->children)
                    if (CSE_Abstract* c = xrr_server_entity(child))
                        if (snap.section == c->s_name.c_str())
                            return;

            Level().spawn_item(snap.section.c_str(), pos, lvid, client_id);
            Msg("[xrRazom][possess] avatar %u minted a local %s (machine-local prop — "
                "the player's own bolt is never replicated)",
                client_id, snap.section.c_str());
            return;
        }

        Msg("![xrRazom][possess] weapon arm for avatar %u (%s) found no inventory item — "
            "NOT minting one; the avatar's real inventory is the only source",
            client_id, snap.section.c_str());
        return;
    }

    // Baked spawn — same online-parent packet dance as before, plus the snapshot
    // fields written to the CSE, so the weapon materialises AND persists
    // fully-formed. The old naked spawn left the CSE at section defaults: a
    // weapon looted off a dead avatar reverted to naked on the host's save-load.
    CSE_Abstract* se = xrr_spawn_item_with_snapshot(a, snap, pos, lvid, gvid, client_id);
    if (!se)
    {
        Msg("![xrRazom][Client] mirror weapon fallback spawn(%s) failed for client=%u",
            snap.section.c_str(), client_id);
        return;
    }

    // Post-online apply for the client-only fields (magazine fill, GL round,
    // uses, upgrade install) + the se blob onto the CSE. Near-no-op for the
    // minimal (non-host) snapshot.
    xrr_defer_item_props(se->ID, snap);

    Msg("[xrRazom][Client] mirror weapon fallback spawned %s -> id=%u parent=%u",
        snap.section.c_str(), se->ID, client_id);
}

// True when the desired weapon is already in this owner's inventory — i.e. the
// arm is an activation problem, never a materialisation one. Wave 6 stage 3:
// applies to EVERY mirror class, no longer avatars only (renamed from
// avatar_already_holds_desired), and the lookup is id-keyed via
// find_desired_item.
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

void MirrorRegistry::note_snapshot_expected(u16 client_id)
{
    m_snapshot_expected[client_id] = Device.dwTimeGlobal + NPC_SNAPSHOT_EXPECT_MS;
}

bool MirrorRegistry::snapshot_expected(u16 client_id)
{
    auto it = m_snapshot_expected.find(client_id);
    if (it == m_snapshot_expected.end()) return false;
    if (Device.dwTimeGlobal >= it->second)
    {
        m_snapshot_expected.erase(it);
        return false;
    }
    return true;
}

void MirrorRegistry::rearm(u16 client_id)
{
    if (m_weapons.find(client_id) == m_weapons.end()) return;   // nothing desired yet
    if (reconcile_active_weapon(client_id)) return;
    queue_arm(client_id);
}

void MirrorRegistry::ensure_weapon(u16 client_id, u8 slot, pcstr section, u8 addon_state,
                                   u16 item_id)
{
    if (!g_pGameLevel) return;

    // Stage 5c: PLAYER_EQUIPPED names the instance now. `bound` is the id we
    // must activate; every no-op / addon-only shortcut below has to agree with
    // it, or a swap between two same-section weapons is silently ignored.
    const bool id_known = (item_id != 0 && item_id != u16(-1));

    CObject* obj = Level().Objects.net_Find(client_id);
    if (!obj) return;
    CInventoryOwner* io = smart_cast<CInventoryOwner*>(obj);
    if (!io) return;

    // Holster: slot 0 = NO_ACTIVE_SLOT. Deactivate; the weapon stays in inventory so a
    // later re-draw just re-activates it (vanilla — no destroy/respawn).
    if (slot == 0)
    {
        io->inventory().Activate(0);
        if (auto it = m_weapons.find(client_id); it != m_weapons.end())
            it->second.slot = 0;
        return;
    }

    if (!section || !section[0]) return;

    auto it = m_weapons.find(client_id);

    // True no-op: same weapon already desired and active.
    if (it != m_weapons.end()
        && it->second.slot == slot
        && it->second.section == section
        && it->second.addon_state == addon_state
        && it->second.item_id != u16(-1)
        && (!id_known || it->second.item_id == item_id))
        return;

    // Addon-only change on the same active weapon (e.g. scope attached): apply in place,
    // no re-activation (avoids replaying the draw animation).
    if (it != m_weapons.end()
        && it->second.slot == slot
        && it->second.section == section
        && it->second.item_id != u16(-1)
        && (!id_known || it->second.item_id == item_id))
    {
        it->second.addon_state = addon_state;
        if (CObject* item_obj = Level().Objects.net_Find(it->second.item_id))
            if (CWeapon* wpn = smart_cast<CWeapon*>(item_obj))
            {
                wpn->SetAddonsState(addon_state);
                wpn->InitAddons();
                wpn->UpdateAddonsVisibility();
                return;
            }
        // item not online → fall through to reconcile/queue
    }

    // Record the desired weapon. Reset the cached item_id on a section change so reconcile
    // re-finds the right item; keep it otherwise (re-draw after a holster).
    const bool section_changed = (it == m_weapons.end()) || (it->second.section != section);
    MirrorWeapon& w = m_weapons[client_id];
    w.section     = section;
    w.slot        = slot;
    w.addon_state = addon_state;
    // A named instance binds directly — find_desired_item then matches that
    // exact object and only falls back to the section if it is not in the
    // inventory (yet). An unnamed one keeps the old reset-on-section-change.
    if (id_known)             w.item_id = item_id;
    else if (section_changed) w.item_id = u16(-1);

    // Arm from an item already in inventory (the snapshot's weapon). No spawn, and the
    // previously-active weapon is LEFT in inventory (vanilla slot switch — never destroyed).
    // If the weapon isn't present yet, queue a pending arm: the drain waits for the
    // snapshot and only fallback-spawns for runtime NPCs that get no snapshot.
    if (!reconcile_active_weapon(client_id))
        queue_arm(client_id);
}

void MirrorRegistry::drain_pending_slot_activations()
{
    if (!g_pGameLevel || m_pending_slot_activations.empty()) return;

    XrrNetManager* mgr = XrrNetManager::get();

    auto it = std::remove_if(m_pending_slot_activations.begin(), m_pending_slot_activations.end(),
        [this, mgr](PendingSlotActivate& e)
        {
            if (!Level().Objects.net_Find(e.client_id))
                return true;                       // mirror gone

            // Arm from an item already in the NPC's inventory (snapshot- or fallback-
            // spawned). Succeeds once our weapon is the active item (or holstered).
            if (reconcile_active_weapon(e.client_id))
                return true;

            // Not armed yet — the desired weapon isn't in the inventory. Decide whether to
            // keep waiting for the NPC-inventory snapshot or fallback-spawn it.
            // Wave 6 stage 3: the owner already holding the desired weapon defers
            // the mint for EVERY mirror class — reconcile is just waiting on
            // activation (Activate() doesn't make GetActiveSlot() match within
            // the calling frame), and for a snapshot-fed mirror that window opens
            // exactly when npc_inventory_pending has already gone false. Minting
            // here would hand the owner a second copy of a weapon it already holds.
            const bool held = owner_already_holds_desired(e.client_id);

            // Wave 2 Stage 1: a peer avatar's real inventory arrives the same
            // way an NPC's snapshot does — asynchronously — so it gates the
            // fallback for exactly the same reason.
            const bool snapshot_coming = (mgr && mgr->npc_inventory_pending(e.client_id))
                                      || xrr_avatar_gear_pending(e.client_id)
                                      || snapshot_expected(e.client_id)
                                      || held;

            if (!e.spawned && !snapshot_coming)
            {
                // No snapshot will populate this weapon (runtime NPC) → spawn it now.
                // reconcile activates it on a later tick once it comes online.
                spawn_weapon_entity(e.client_id);
                e.spawned     = true;
                e.deadline_ms = Device.dwTimeGlobal + ACTIVATE_TIMEOUT_MS;
            }
            else if (Device.dwTimeGlobal > e.deadline_ms)
            {
                if (!e.spawned && !held)
                {
                    // Snapshot was expected but never delivered the weapon → last-resort spawn.
                    spawn_weapon_entity(e.client_id);
                    e.spawned     = true;
                    e.deadline_ms = Device.dwTimeGlobal + ACTIVATE_TIMEOUT_MS;
                }
                else
                {
                    // Stage 3: a HELD weapon that never activated falls through to
                    // the diagnostic instead of the last-resort mint — a stuck
                    // activation is an arm failure to report, not a reason to
                    // duplicate the item (in_inv=1 below names this leg).
                    // Diagnose which leg of the arm chain failed: item never
                    // reached m_all (spawn/ownership leg) vs present but never
                    // became the active item (activation leg).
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
            return false;                          // keep retrying
        });

    m_pending_slot_activations.erase(it, m_pending_slot_activations.end());
}

// ── WEAPON_CHANGE deferral (peer-side) ───────────────────────────────────────
// ALIFE_NPC_WEAPON_CHANGE is dispatched the instant it arrives, but the mirror it
// targets is only *queued* by ALIFE_ONLINE_BULK — the host↔client mapping isn't
// registered until drain_pending_mirror_spawns, and the CObject isn't online until
// the setup pass. On a level transition (peer mid-load) the change reliably beats
// both, so it must be held on host_id and replayed once the mirror is ready.

void MirrorRegistry::apply_weapon_change(u16 id, u8 slot, pcstr section)
{
    if (resolve_obj(id))
        ensure_weapon(id, slot, section);
    else
        defer_weapon_change(id, slot, section);
}

void MirrorRegistry::defer_weapon_change(u16 id, u8 slot, pcstr section)
{
    // Collapse to latest-per-mirror: a burst of changes while the mirror isn't
    // ready should converge on the host's final weapon, not replay churn.
    for (auto& e : m_pending_weapon_changes)
    {
        if (e.id == id)
        {
            e.slot        = slot;
            e.section     = section ? section : "";
            e.deadline_ms = Device.dwTimeGlobal + WEAPON_CHANGE_RETRY_TIMEOUT_MS;
            return;
        }
    }
    m_pending_weapon_changes.push_back({ id, slot, section ? section : "",
                                         Device.dwTimeGlobal + WEAPON_CHANGE_RETRY_TIMEOUT_MS });
}

void MirrorRegistry::drain_pending_weapon_changes()
{
    if (!g_pGameLevel || m_pending_weapon_changes.empty()) return;

    auto it = std::remove_if(m_pending_weapon_changes.begin(), m_pending_weapon_changes.end(),
        [this](PendingWeaponChange& e)
        {
            // Replay only once the mirror is registered AND online, so ensure_weapon's
            // own net_Find succeeds (it can't re-enter this queue — apply paths only
            // defer, and ensure_weapon never touches m_pending_weapon_changes).
            if (resolve_obj(e.id))
            {
                ensure_weapon(e.id, e.slot, e.section.c_str());
                return true;
            }
            if (Device.dwTimeGlobal > e.deadline_ms)
            {
                Msg("![xrRazom][Client] weapon-change retry timeout: id=%u section=%s slot=%u — mirror never came online",
                    e.id, e.section.empty() ? "<empty>" : e.section.c_str(), e.slot);
                return true;
            }
            return false;
        });

    m_pending_weapon_changes.erase(it, m_pending_weapon_changes.end());
}
