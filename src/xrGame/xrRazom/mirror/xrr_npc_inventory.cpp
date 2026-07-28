#include "stdafx.h"
#include "pch_script.h"
#include "xrr_npc_inventory_queue.h"
#include "xrr_mirror_registry.h"
#include "../sync/xrr_sync_uid.h"   // xrr_uid_for_host_id — never-recycled NPC identity
#include "../net/xrr_net_manager.h"
#include "../core/xrr_buf.h"
#include "../sync/xrr_container_sync.h"
#include "../sync/xrr_entity_release.h"
#include "../sync/xrr_item_snapshot.h"
#include "../sync/xrr_mirror_map.h"   // adopt-by-id + fallback record (Wave 2 Stage 3)
#include "Level.h"
#include "../../xrEngine/xr_object_list.h"
#include "InventoryOwner.h"
#include "Inventory.h"
#include "Inventory_item.h"
#include "PhysicsShellHolder.h"
#include "GameObject.h"
#include "ai_space.h"
#include "ai_object_location.h"
#include "alife_simulator.h"
#include "alife_object_registry.h"

static constexpr u32 INVENTORY_QUEUE_TIMEOUT_MS = 5000;

void XrrNetManager::send_npc_inventory(u64 peer_netid, u32 host_id, u16 client_id,
                                       const xr_vector<u8>& payload)
{
    XrrWriter w;
    w.w_u32(xrr_uid_for_host_id(host_id));   // never-recycled identity (peer keys queue on this)
    w.w_u16(client_id);
    w.w_raw(payload.data(), static_cast<u16>(payload.size()));
    send_rpc_to(peer_netid, XrrMsgType::ALIFE_NPC_INVENTORY, w.buf);
}

void XrrNpcInventoryQueue::queue(u32 sync_uid, xr_vector<u8> payload)
{
    Entry e;
    e.sync_uid    = sync_uid;
    e.payload     = std::move(payload);
    e.deadline_ms = Device.dwTimeGlobal + INVENTORY_QUEUE_TIMEOUT_MS;
    m_entries.push_back(std::move(e));
}

// Parse N item snapshots out of the payload and apply to a mirror NPC.
//
// Wave 6 stage 0: this function logged NOTHING, on success or failure. The one
// number that matters is `to_release`: the channel is join-only and mirrors
// spawn empty (0093b546 suppresses default supplies + the random loadout), so
// it is EXPECTED to be zero. Any non-zero value is the reachable case for the
// release-before-spawn ordering hazard (§6.4 T7) — and it is also the only
// evidence that would show a corpse mirror being the target of a SECOND payload
// (§8), which is what would make the ordering matter. Measured here, absorbed by
// the unified reconcile in stage 6.
static void apply_inventory_payload(CObject* obj, u16 client_id, u32 sync_uid,
                                    const xr_vector<u8>& payload)
{
    if (payload.empty()) return;

    CInventoryOwner* io = smart_cast<CInventoryOwner*>(obj);
    if (!io)
    {
        Msg("![xrRazom][Client] inventory apply: uid=%u client=%u is not a CInventoryOwner — dropped",
            sync_uid, client_id);
        return;
    }

    // --- Clear non-outfit/non-helmet items (same pattern as drain_pending_mirror_setups) ---
    xr_vector<u16> to_release;
    for (CInventoryItem* item : io->inventory().m_all)
    {
        if (!item) continue;
        pcstr sec = item->object().cNameSect().c_str();
        // Leave a registry-owned device_torch alone — it's managed by the mirror
        // torch registry (AI_TORCH), not the snapshot, and may already be spawned
        // when this apply runs (state-stream and snapshot arrival order isn't fixed).
        // Releasing it here would dangle the m_torches entry until the next self-heal.
        if (std::strcmp(sec, "device_torch") == 0) continue;
        if (std::strncmp(sec, "outfit_", 7) != 0 && std::strncmp(sec, "helm_", 5) != 0)
            to_release.push_back(item->object().ID());
    }

    // IDs collected first → synchronous GE_DESTROY can't invalidate m_all.
    // xrr_release_entity routes online items through GE_DESTROY; a raw
    // alife->release on this online mirror NPC's items would orphan the live
    // CObjects and recycle their ids under them.
    for (u16 id : to_release)
    {
        xrr_mirror_map_erase_local(id);   // stale translation must not outlive the entity
        xrr_release_entity(id);
    }

    CALifeSimulator* alife = const_cast<CALifeSimulator*>(ai().get_alife());
    if (!alife)
    {
        Msg("![xrRazom][Client] inventory apply: uid=%u client=%u — no alife, %u item(s) already "
            "released with nothing spawned back", sync_uid, client_id,
            static_cast<u32>(to_release.size()));
        return;
    }

    // --- Parse snapshots and spawn ---
    CGameObject* go = smart_cast<CGameObject*>(obj);
    Fvector pos  = obj->Position();
    u32     lvid = go ? go->ai_location().level_vertex_id() : 0;
    u16     gvid = go ? go->ai_location().game_vertex_id() : 0;

    XrrReader rd(payload.data(), payload.size());
    const u16 count = rd.r_u16();
    if (!rd.good())
    {
        Msg("![xrRazom][Client] inventory apply: uid=%u client=%u — malformed payload (%u bytes), "
            "%u item(s) already released", sync_uid, client_id,
            static_cast<u32>(payload.size()), static_cast<u32>(to_release.size()));
        return;
    }

    u32 spawned = 0, adopted = 0, skipped = 0;

    for (u16 i = 0; i < count; ++i)
    {
        XrrItemSnapshot snap;
        if (!snap.read(rd)) break;
        if (snap.section.empty()) { ++skipped; continue; }

        // device_torch is owned exclusively by the mirror torch registry, driven by
        // the AI_TORCH bit on ALIFE_NPC_STATE_BULK (ensure_torch/release_torch). NPCs
        // have no default torch — it's a runtime sr_light creation — so it belongs on
        // the per-tick state channel, not the join-only snapshot. Skipping it here
        // avoids a second, unattached torch fighting the registry-owned one.
        if (std::strcmp(snap.section.c_str(), "device_torch") == 0) { ++skipped; continue; }

        // Baked spawn (unified with the container/corpse path): the snapshot's
        // condition/addons/upgrades ride the spawn packet onto the CSE instead
        // of waiting for the deferred apply.
        //
        // Wave 2 Stage 3: adopt the shared id the snapshot now carries. This
        // channel stays snapshot-driven (§6) — it just stops throwing identity
        // away. Without it, the items an NPC mirror carries are minted at fresh
        // local ids with NO mirror_map record, and "no record" is precisely what
        // XrrItemSnapshot::from_item reads as "identity holds" — so the peer
        // would name a local id as shared when it loots this NPC's corpse, the
        // host would fail to resolve it, and the take would be refused while the
        // peer kept the item. That dupe is what the Stage 3 gate caught on
        // corpse 63788. A failed probe records the translation instead, which
        // makes from_item correctly report 0xFFFF for that item.
        const u16 adopt = xrr_adopt_host_id(snap.item_id, snap.section.c_str());
        CSE_Abstract* se = xrr_spawn_item_with_snapshot(alife, snap, pos, lvid, gvid,
                                                        client_id, adopt);
        if (se)
        {
            ++spawned;
            if (snap.item_id != u16(-1) && se->ID != snap.item_id)
                xrr_mirror_map_record(snap.item_id, static_cast<u16>(se->ID));
            else if (adopt != u16(-1))
                ++adopted;
            xrr_defer_item_props(se->ID, std::move(snap));
        }
    }

    // to_release is the finding — see the header comment. Everything else is
    // context for reading it: a non-zero release next to a low `spawned` is a
    // mirror that lost items it never got back.
    Msg("[xrRazom][Client] inventory apply: uid=%u client=%u listed=%u released=%u spawned=%u "
        "adopted=%u skipped=%u", sync_uid, client_id, static_cast<u32>(count),
        static_cast<u32>(to_release.size()), spawned, adopted, skipped);

    // The clear+respawn above destroys and re-creates the NPC's items, including its
    // active weapon. Re-assert the desired active weapon from the repopulated inventory so
    // it doesn't sit holstered/invisible. No-op if no weapon is desired for this mirror yet
    // (ensure_weapon reconciles once the AI-state weapon arrives). This is the seam that
    // makes the inventory snapshot and the weapon sync cooperate instead of fight.
    if (XrrNetManager* mgr = XrrNetManager::get())
        mgr->mirrors().rearm(client_id);
}

// Post-apply settle window (Wave 6 stage 3): how long an applied snapshot still
// counts as "pending" while its spawned items come online. Same value and
// rationale as the avatar side's GEAR_INFLIGHT_MS (xrr_possession.cpp), and
// safely below the arm's ACTIVATE_TIMEOUT_MS (6000): rearm refreshes the arm
// deadline at apply time, so the deadline cannot lapse inside this window.
static constexpr u32 SETTLE_MS = 3000u;

bool XrrNpcInventoryQueue::has_pending(u32 sync_uid) const
{
    for (const Entry& e : m_entries)
        if (e.sync_uid == sync_uid) return true;
    auto it = m_settling.find(sync_uid);
    return it != m_settling.end() && Device.dwTimeGlobal < it->second;
}

void XrrNpcInventoryQueue::drain(const MirrorRegistry& mirrors)
{
    if (m_entries.empty()) return;
    if (!g_pGameLevel) return;

    // Per-frame apply budget. apply_inventory_payload spawns every item in
    // the NPC's inventory (5-15 items typical); an unthrottled dense join
    // (dozens of stalkers at once) can exhaust the heap mid-spawn. A few NPCs
    // per frame lets the allocator catch up at the cost of a fraction of a
    // second before the full join-bulk materializes.
    static constexpr u32 MAX_APPLIES_PER_FRAME = 2;
    u32 applied = 0;

    auto it = m_entries.begin();
    while (it != m_entries.end())
    {
        // The sync-uid map persists across death (move_to_dead keeps it), so a
        // single uid lookup resolves both live and corpse-on-join mirrors — no
        // separate dead-table path needed.
        const u16 cid = mirrors.client_id_by_uid(it->sync_uid);
        CObject* obj = (cid != u16(-1))
            ? Level().Objects.net_Find(cid)
            : nullptr;

        if (obj)
        {
            if (applied >= MAX_APPLIES_PER_FRAME)
            {
                ++it;             // defer the rest to the next frame
                continue;
            }
            apply_inventory_payload(obj, cid, it->sync_uid, it->payload);
            // Wave 6 stage 3: the applied items come online frames from now.
            // Keep has_pending() true through that window so the weapon arm
            // waits for them instead of minting a duplicate (see the header).
            m_settling[it->sync_uid] = Device.dwTimeGlobal + SETTLE_MS;
            ++applied;
            it = m_entries.erase(it);
            continue;
        }

        if (Device.dwTimeGlobal >= it->deadline_ms)
        {
            Msg("![xrRazom][Client] inventory queue timeout: uid=%u (mirror never came online)",
                it->sync_uid);
            it = m_entries.erase(it);
            continue;
        }

        ++it;
    }
}
