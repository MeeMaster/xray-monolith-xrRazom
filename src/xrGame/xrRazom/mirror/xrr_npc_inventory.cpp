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

extern CSE_Abstract* CALifeSimulator__spawn_item2(
    CALifeSimulator* self, LPCSTR section, const Fvector& position,
    u32 level_vertex_id, GameGraph::_GRAPH_ID game_vertex_id,
    ALife::_OBJECT_ID id_parent);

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
static void apply_inventory_payload(CObject* obj, u16 client_id, const xr_vector<u8>& payload)
{
    if (payload.empty()) return;

    CInventoryOwner* io = smart_cast<CInventoryOwner*>(obj);
    if (!io) return;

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
        xrr_release_entity(id);

    CALifeSimulator* alife = const_cast<CALifeSimulator*>(ai().get_alife());
    if (!alife) return;

    // --- Parse snapshots and spawn ---
    CGameObject* go = smart_cast<CGameObject*>(obj);
    Fvector pos  = obj->Position();
    u32     lvid = go ? go->ai_location().level_vertex_id() : 0;
    u16     gvid = go ? go->ai_location().game_vertex_id() : 0;

    XrrReader rd(payload.data(), payload.size());
    const u16 count = rd.r_u16();
    if (!rd.good()) return;

    for (u16 i = 0; i < count; ++i)
    {
        XrrItemSnapshot snap;
        if (!snap.read(rd)) break;
        if (snap.section.empty()) continue;

        // device_torch is owned exclusively by the mirror torch registry, driven by
        // the AI_TORCH bit on ALIFE_NPC_STATE_BULK (ensure_torch/release_torch). NPCs
        // have no default torch — it's a runtime sr_light creation — so it belongs on
        // the per-tick state channel, not the join-only snapshot. Skipping it here
        // avoids a second, unattached torch fighting the registry-owned one.
        if (std::strcmp(snap.section.c_str(), "device_torch") == 0) continue;

        CSE_Abstract* se = CALifeSimulator__spawn_item2(
            alife, snap.section.c_str(), pos, lvid, gvid, client_id);
        if (se)
            xrr_defer_item_props(se->ID, std::move(snap));
    }

    // The clear+respawn above destroys and re-creates the NPC's items, including its
    // active weapon. Re-assert the desired active weapon from the repopulated inventory so
    // it doesn't sit holstered/invisible. No-op if no weapon is desired for this mirror yet
    // (ensure_weapon reconciles once the AI-state weapon arrives). This is the seam that
    // makes the inventory snapshot and the weapon sync cooperate instead of fight.
    if (XrrNetManager* mgr = XrrNetManager::get())
        mgr->mirrors().rearm(client_id);
}

void XrrNpcInventoryQueue::drain(const MirrorRegistry& mirrors)
{
    if (m_entries.empty()) return;
    if (!g_pGameLevel) return;

    // Per-frame apply budget. apply_inventory_payload spawns every item in
    // the NPC's inventory (5-15 items typical, weapons + ammo + upgrades).
    // Dense join scenarios (33 stalkers in EmitJoinSync) used to flood this
    // path and exhaust the heap mid-spawn (Windows error 8 from one specific
    // emplace_back inside XrrItemSnapshot::read). Throttling to a few NPCs
    // per frame lets the allocator catch up; the visible cost is a fraction
    // of a second longer for the full join-bulk to materialize.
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
            apply_inventory_payload(obj, cid, it->payload);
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
