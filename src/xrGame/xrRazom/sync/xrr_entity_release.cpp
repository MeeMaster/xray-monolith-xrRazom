#include "stdafx.h"
#include "pch_script.h"
#include "xrr_entity_release.h"
#include "xrr_mirror_map.h"       // xrr_diag_note_released_id (XRR_DIAG tap)
#include "xrr_world_seed.h"       // xrr_is_static_world_seed_se (host-owned test)
#include "../core/xrr_engine_bridge.h"  // xrr_on_alife_actor_item_release
#include "ai_space.h"
#include "alife_simulator.h"
#include "alife_object_registry.h"
#include "xrServer_Objects_ALife.h"
#include "Level.h"
#include "../../xrEngine/xr_object_list.h"   // Level().Objects.net_Find (was_online probe)
#include "xrServer.h"
#include "xrMessages.h"
#include "GameObject.h"
#include "InventoryOwner.h"
#include "Inventory.h"
#include "Inventory_item.h"

CSE_Abstract* xrr_server_entity(u16 id)
{
    if (ai().get_alife())
        if (CSE_Abstract* se = ai().alife().objects().object(id, true))
            return se;
    if (g_pGameLevel && Level().Server)
        return Level().Server->ID_to_entity(id);
    return nullptr;
}

// ── Cause discriminator (Wave 6 stage 0) ─────────────────────────────────────
// See the header. Two rolling frame buckets rather than a map with timestamps:
// the answer is only ever needed for this frame and the last, and a bulk release
// pass must not be able to grow the storage.
namespace
{
    u32          s_rel_frame = 0;
    xr_set<u16>  s_rel_now;    // ids xrRazom released on s_rel_frame
    xr_set<u16>  s_rel_prev;   // ... on the frame before that

    void rel_roll()
    {
        const u32 f = Device.dwFrame;
        if (s_rel_frame == f) return;
        if (s_rel_frame + 1 == f)
        {
            s_rel_prev.swap(s_rel_now);   // last frame becomes the previous one
            s_rel_now.clear();
        }
        else
        {
            s_rel_prev.clear();           // a gap: nothing is in flight any more
            s_rel_now.clear();
        }
        s_rel_frame = f;
    }
}

bool xrr_release_in_flight(u16 id)
{
    rel_roll();
    return s_rel_now.count(id) != 0 || s_rel_prev.count(id) != 0;
}

// ── Peer-side release/destroy ownership gate ─────────────────────────────────
// The create seam's rule, mirrored on the release side (see the header).
// A mod sweep names ids by the hundred, so the log names the first few of a
// frame and counts the rest.
namespace
{
    constexpr u32 BLK_NAMED = 3;

    u32 s_blk_frame = 0;
    u32 s_blk_count = 0;

    void blk_roll()
    {
        const u32 f = Device.dwFrame;
        if (s_blk_frame == f) return;
        if (s_blk_count > BLK_NAMED)
            Msg("![xrRazom][release] ... %u further blocks that frame", s_blk_count - BLK_NAMED);
        s_blk_frame = f;
        s_blk_count = 0;
    }

    // The rule itself, silent — shared by the gate and the Lua predicate.
    bool host_owns(CSE_Abstract* se)
    {
        if (!se)                      return false;
        if (se->ID_Parent == 0)       return false;  // the peer's own inventory
        if (se->ID_Parent != u16(-1)) return true;   // inside something that is not the peer's actor

        // Parentless is where "the host owns it" stops being derivable from
        // parentage: a world entity here is the host's only if the host actually
        // voiced it to this machine. Each arm below is the channel's own
        // ownership test, so this adds no second source of truth.
        //
        // Everything else parentless is this machine's own — most often a
        // leftover in the peer's save that the host cleaned up in an earlier
        // session, whose local cleanup script must keep working. Those scripts
        // are typically one-shot (they set an info portion whether or not the
        // release took), so blocking one strands the entity for that save.
        //
        // Not covered, deliberately: host-dropped ground items and helicopters.
        // The peer keeps no id set for either, and minting one would be a new
        // id-keyed registry with the recycled-id hazard that costs more than the
        // class is worth — the one destructive ground-item sweep
        // (release_item_manager) is gated in xrr_patch_client.
        // The creature arm asks _or_corpse: ownership of the body and its loot
        // outlives the mirror's life, and a peer-side sweep over corpses is the
        // realistic caller here.
        return xrr_is_static_world_seed_se(se)      // host world fixtures (seed cargo)
            || xrr_is_mirror_or_corpse(u16(se->ID)) // host-driven creature, alive or dead
            || xrr_is_player_dummy(u16(se->ID));    // a peer avatar
    }
}

bool xrr_is_host_owned_entity(u16 id)
{
    if (!xrr_is_peer_session()) return false;
    return host_owns(xrr_server_entity(id));
}

// The mutate side of the same rule. A box the host owns has its count streamed
// back on the next state push, so a peer's write is undone — but the aggregation
// that made it also releases the boxes it merged, and those releases ARE refused
// above. Half-applied is the worst of the three outcomes: the peer sees rounds
// that exist nowhere else until the push lands.
//
// ⚠ A leaf gate only. Where a caller pairs the write with a create into the
// peer's own inventory (utils_item.transfer_amount does, though nothing in the
// live script set calls it), refusing here leaves the create — the peer gains
// what the host keeps. That shape needs the whole transfer routed to the host,
// not this.
bool xrr_script_ammo_write_refused(u16 id)
{
    if (!xrr_is_host_owned_entity(id)) return false;
    static u32 s_last_ms = 0;
    if (Device.dwTimeGlobal - s_last_ms >= 1000)
    {
        s_last_ms = Device.dwTimeGlobal;
        Msg("[xrRazom] script ammo write on %u refused: its count is streamed from the owner", id);
    }
    return true;
}

bool xrr_peer_release_blocked_se(CSE_Abstract* se, const char* what)
{
    if (!xrr_is_peer_session()) return false;
    if (!host_owns(se))         return false;

    blk_roll();
    if (++s_blk_count <= BLK_NAMED)
        Msg("![xrRazom][release] %s blocked on peer: id=%u sec=%s parent=%u",
            what ? what : "release", se->ID, se->s_name.c_str(), se->ID_Parent);
    return true;
}

bool xrr_peer_release_blocked(u16 id, const char* what)
{
    if (!xrr_is_peer_session()) return false;
    // A missing server entity is nothing the host can own — the orphan-destroy
    // fallback below must stay reachable.
    return xrr_peer_release_blocked_se(xrr_server_entity(id), what);
}

void xrr_release_entity(u16 id)
{
    // Recorded BEFORE anything is sent: on a peer Level().Send dispatches into
    // the in-process xrServer inline, so Process_event_destroy -- and the
    // GE_OWNERSHIP_REJECT it fires at the item's parent -- runs inside the calls
    // below. Noting the id afterwards would mark it too late to be seen by the
    // very reject it caused.
    rel_roll();
    s_rel_now.insert(id);

    // XRR_DIAG (Wave 6 stage 0, A4): arm the adopt-side ADOPT-OVER-RELEASED tap
    // HERE, not just at the two ghost-static drain sites — those cover statics
    // only, leaving the detector blind to the container surplus loop, the
    // NPC-inventory clear, and every delta release. `was_online` mirrors the
    // ghost drain's own test: an ONLINE release goes out as GE_DESTROY, which
    // frees the id server-side now but destroys the CObject a frame later, so
    // an adoption in between can land on an id whose destroy is still in
    // flight. Purely observational — every branch below is unchanged.
    xrr_diag_note_released_id(id, g_pGameLevel && Level().Objects.net_Find(id) != nullptr);

    if (ai().get_alife())
    {
        CSE_Abstract* se = ai().alife().objects().object(id, true);
        if (se)
        {
            CSE_ALifeObject* ao = smart_cast<CSE_ALifeObject*>(se);
            if (ao && ao->m_bOnline && g_pGameLevel)
            {
                // The peer's actor-owned REMOVE has to leave HERE, with ID_Parent
                // still intact. The dispatch below rejects the item from its holder
                // before Process_event_destroy reaches CALifeSimulatorBase::release,
                // so that seam's copy of this hook always reads 0xFFFF and refuses
                // (alife_simulator_script.cpp says as much). The Lua binding used to
                // be the early catch, but _G.alife_release routes an in-session
                // release through this function instead, which left the peer's
                // workshop/cooking/disassembly consumption unreported: the item died
                // locally and came back on the next PeerDb restore.
                // Peer only — the host's copy of this fact is broadcast by
                // xrr_on_world_item_destroy, which Process_event_destroy calls with
                // the parent it captured before the reject.
                if (!xrr_is_host())
                    xrr_on_alife_actor_item_release(id, se->ID_Parent);

                // Online: route through the engine event pipeline so the CObject
                // is destroyed too (children-first via GE_OWNERSHIP_REJECT), and
                // the id is freed only once nothing references it.
                NET_Packet P;
                P.w_begin(M_EVENT);
                P.w_u32(Level().timeServer());
                P.w_u16(GE_DESTROY);
                P.w_u16(id);
                Level().Send(P, net_flags(TRUE, TRUE));
                return;
            }
            // Offline: no client CObject exists; release() recursively frees the
            // server entity + children.
            const_cast<CALifeSimulator*>(ai().get_alife())->release(se, true);
            return;
        }
    }
    // Live non-alife entity (the CInventoryOwner::spawn_supplies NPC bolt
    // class): the registry misses but the server entity is real and its client
    // object is live by construction. GE_DESTROY handles it end-to-end —
    // Process_event_destroy's alife release is registry-guarded
    // (xrServer_process_event_destroy.cpp:122) and entity_Destroy frees the id.
    // Falling through to the orphan destroy below would kill the client object
    // but leak the server entity + id.
    if (g_pGameLevel && Level().Server && Level().Server->ID_to_entity(id))
    {
        NET_Packet P;
        P.w_begin(M_EVENT);
        P.w_u32(Level().timeServer());
        P.w_u16(GE_DESTROY);
        P.w_u16(id);
        Level().Send(P, net_flags(TRUE, TRUE));
        return;
    }
    // Orphan: a client CObject with no server entity (e.g. id already freed).
    xrr_destroy_client_object(id);
}

void xrr_destroy_client_object(u16 id)
{
    if (!g_pGameLevel) return;
    CObject* obj = Level().Objects.net_Find(id);
    if (!obj) return;

    // An object already flagged for destruction has GE_DESTROY queued; re-tearing
    // it down operates on a half-freed object and crashes when the stale events
    // are processed.
    if (obj->getDestroy()) return;

    // If a server entity exists, the normal event pipeline works.
    CSE_Abstract* se = (ai().get_alife())
        ? ai().alife().objects().object(id, true)
        : nullptr;

    if (se)
    {
        CObject* parent = obj->H_Parent();
        if (parent)
        {
            NET_Packet R;
            R.w_begin(M_EVENT);
            R.w_u32(Level().timeServer());
            R.w_u16(GE_OWNERSHIP_REJECT);
            R.w_u16(parent->ID());
            R.w_u16(id);
            Level().Send(R, net_flags(TRUE, TRUE));
        }
        NET_Packet P;
        P.w_begin(M_EVENT);
        P.w_u32(Level().timeServer());
        P.w_u16(GE_DESTROY);
        P.w_u16(id);
        Level().Send(P, net_flags(TRUE, TRUE));
        return;
    }

    // Orphan: a game_object with no server entity — the event pipeline can't
    // process GE_DESTROY, so detach and queue for deferred destruction.
    Msg("[xrRazom] force_destroy_object: orphan path id=%u", id);

    if (obj->H_Parent())
    {
        // Remove from the parent's CInventory to prevent dangling pointers;
        // just_before_destroy skips gameplay fx, dont_create_shell skips physics.
        CInventoryOwner* io = smart_cast<CInventoryOwner*>(obj->H_Parent());
        CInventoryItem*  ii = smart_cast<CInventoryItem*>(obj);
        CGameObject*     go = smart_cast<CGameObject*>(obj);
        if (io && ii && go && ii->m_pInventory)
            io->inventory().DropItem(go, true, true);

        obj->H_SetParent(NULL, true);
    }

    obj->setVisible(FALSE);
    obj->setEnabled(FALSE);
    obj->setDestroy(TRUE);
}
