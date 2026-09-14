#include "stdafx.h"
#include "pch_script.h"
#include "xrr_item_join.h"
#include "xrr_item_facts_host.h"
#include "xrr_item_facts_peer.h"
#include "xrr_container_sync.h"  // xrr_defer_item_props
#include "xrr_join_chunk.h"      // JoinBulkChunker (JOIN_WORLD_ITEMS chunking)
#include "xrr_possession.h"      // xrr_section_is_anim_prop
#include "../net/xrr_net_manager.h"
#include "../core/xrr_buf.h"
#include "Level.h"
#include "ai_space.h"
#include "alife_simulator.h"
#include "alife_object_registry.h"
#include "xrServer_Objects_ALife_Items.h"

// The three senders run from the host's join flow; one gate.
static const CALifeSimulator* host_alife()
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host() || !g_pGameLevel) return nullptr;
    return ai().get_alife();
}

// ── Join bulk: world items ──────────────────────────────────────────────────
// The ADDITIVE half of the world channel: links or spawns, never releases —
// destructive ground reconciliation is class-split across STATIC_LIVE_SET /
// JOIN_EXPLOSIVES_AUTH / ITEM_REMOVE. With no surplus sweep to run, every chunk
// is a complete statement, hence no FINAL flag and no terminator.
// Wire: one XrrItemSnapshot + XrrItemPlacement per entry.
void xrr_send_join_world_items(HSteamNetConnection conn, u64 netid)
{
    const CALifeSimulator* alife = host_alife();
    if (!alife) return;

    JoinBulkChunker c(conn, XrrMsgType::JOIN_WORLD_ITEMS);
    u32 diag_lines = 0;

    const auto& objects = alife->objects().objects();
    for (const auto& kv : objects)
    {
        CSE_ALifeDynamicObject* obj = kv.second;
        if (!obj || !obj->m_bOnline) continue;
        // The channel's own membership predicate, not an open-coded class test: a
        // level-static explosive barrel is a genuine CSE_ALifeItem the peer owns.
        if (!xrr_item_rides_world_channel(obj)) continue;

        // A use-animation prop standing in the world is a leftover from an old
        // save, and items_anm_dummy has no cform — shipping one hands every peer a
        // crash inherited from the host's save.
        if (xrr_section_is_anim_prop(obj->s_name.c_str())) continue;

        c.next_entry();
        const XrrItemSnapshot snap = xrr_item_snapshot_of_se(obj);
        snap.write(c.w);

        XrrItemPlacement pl;
        pl.pos   = obj->o_Position;
        pl.angle = obj->o_Angle;
        pl.fixed = xrr_item_is_fixed(static_cast<u16>(obj->ID));
        pl.lvid  = obj->m_tNodeID;
        pl.gvid  = obj->m_tGraphID;
        pl.write(c.w);

        if ((snap.remaining_uses > 0 || snap.gl_grenades > 0) && diag_lines < 20)
        {
            ++diag_lines;
            Msg("[xrRazom][diag] join-item OUT id=%u sec=%s uses=%u gl=0x%02X "
                "ammo=%u/%u", snap.item_id, snap.section.c_str(),
                snap.remaining_uses, snap.gl_grenades,
                snap.ammo_elapsed, snap.ammo_count);
        }
    }

    const u32 total = c.finish();
    Msg("[xrRazom] JoinWorldItems: %u items in %u chunk(s) -> peer %llu",
        total, c.chunks(), netid);
}

// ── Join bulk: player inventories ───────────────────────────────────────────
// Vanilla MP's model: every client gets every other player's full inventory, one
// ITEM_SPAWN(parent = the player's id) per held item. Real entities at shared
// ids, which is what lets a gift or a drop re-parent an entity everyone owns.

// One ITEM_SPAWN payload per held item of `player_id`, via the same writer the
// runtime emitters use. Its placement carries the ITEM's own CSE position, not
// the player's — unread by the receiver for a parented fact either way.
// device_torch is skipped: the mirror torch registry seats its own peer-local one.
static u32 build_player_item_facts(const CALifeSimulator* alife, u16 player_id,
                                   xr_vector<xr_vector<u8>>& out)
{
    CSE_Abstract* pse = alife->objects().object(player_id, true);
    if (!pse) return 0;

    const u16 parent_wire = player_id == 0 ? XRR_PARENT_HOST_ACTOR : player_id;

    u32 n = 0;
    for (u16 child_id : pse->children)
    {
        CSE_Abstract* cse = alife->objects().object(child_id, true);
        if (!cse || !smart_cast<CSE_ALifeItem*>(cse)) continue;
        if (xr_strcmp(cse->s_name.c_str(), "device_torch") == 0) continue;

        XrrWriter w;
        xrr_write_item_spawn(w, cse, parent_wire);
        out.push_back(std::move(w.buf));
        ++n;
    }
    return n;
}

// Join: every player's held items to the joining peer — the host actor plus every
// avatar EXCEPT the joiner's own, which is just its own inventory reflected back.
void xrr_send_join_player_items(HSteamNetConnection conn, u64 joiner_netid)
{
    const CALifeSimulator* alife = host_alife();
    if (!alife) return;
    XrrNetManager* mgr = XrrNetManager::get();

    xr_vector<u16> players;
    if (CObject* actor = Level().CurrentEntity())
        players.push_back(static_cast<u16>(actor->ID()));
    for (const auto& p : mgr->get_player_manager()->peers())
    {
        if (p.netid == joiner_netid) continue;
        const u32 avatar_h = mgr->dummies().host_id(p.netid);
        if (avatar_h) players.push_back(static_cast<u16>(avatar_h));
    }

    u32 total = 0;
    for (u16 pid : players)
    {
        xr_vector<xr_vector<u8>> facts;
        const u32 n = build_player_item_facts(alife, pid, facts);
        for (auto& buf : facts)
            XrrRpcDispatcher::send_reliable(conn, XrrMsgType::ITEM_SPAWN, buf);
        total += n;
    }
    Msg("[xrRazom] JoinPlayerItems: %u items across %u players -> peer %llu",
        total, static_cast<u32>(players.size()), joiner_netid);
}

// No post-join re-broadcast: every gear entity announces itself once through a
// creation seam. The JOIN dump above covers only what predates the peer's join.

// ── Join bulk apply: world items ────────────────────────────────────────────

// A join item's add_online is postponed past precache and drained a few per frame,
// while xrr_defer_item_props measures its deadline from the queue call, mid-load.
// The 2 s default would expire on EVERY entry, silently, before its object existed.
static constexpr u32 JOIN_ITEM_PROPS_DEADLINE_MS = 120000;

void xrr_handle_join_world_items(XrrReader& rd)
{
    const u16 count = rd.r_u16();
    u16 placed = 0, failed = 0, diag_lines = 0;

    for (u16 i = 0; i < count; ++i)
    {
        XrrItemSnapshot snap;
        // A short read costs alignment for every entry behind it, so abandon this
        // chunk; the rest of the bulk is self-contained and applies anyway.
        if (!snap.read(rd)) break;
        XrrItemPlacement pl;
        pl.read(rd);
        if (!rd.good() || snap.section.empty()) break;

        const u16 local_id = xrr_place_ground_item(snap, pl, /*join_bulk=*/true);
        if (local_id == u16(-1)) { ++failed; continue; }
        ++placed;

        // The post-online half: remaining_uses, the live GL magazine, the client
        // upgrade install + InitAddons, and the se_object blob onto the CSE
        // (which exists already — only its onlining is deferred).
        xrr_defer_item_props(local_id, snap, u16(-1), JOIN_ITEM_PROPS_DEADLINE_MS);

        if ((snap.remaining_uses > 0 || snap.gl_grenades > 0) && diag_lines < 8)
        {
            ++diag_lines;
            Msg("[xrRazom][diag] join-item IN host=%u local=%u sec=%s uses=%u gl=0x%02X "
                "ammo=%u/%u -> %s", snap.item_id, local_id, snap.section.c_str(),
                snap.remaining_uses, snap.gl_grenades, snap.ammo_elapsed, snap.ammo_count,
                local_id == snap.item_id ? "identity" : "re-minted");
        }
    }

    Msg("[xrRazom] JoinWorldItems: received %u items (placed=%u failed=%u)",
        count, placed, failed);
}

// ── Explosive-prop authoritative reconciliation ─────────────────────────────
// Sent at every join + level transition: the host snapshots every independent
// CSE_ALifeItemExplosive, the peer releases any local one not in it. Explosives
// are the class this exists for — the only CSE_ALifeItem subclass vanilla places
// loose in all.spawn (see xrr_item_rides_world_channel), so the only class where
// both sides load identical copies that can drift when the host removes one
// out-of-band. The set means "what the host has right now" — a runtime-planted
// mine gets no carve-out on either side.

void xrr_send_join_explosives_auth(HSteamNetConnection conn, u64 netid)
{
    const CALifeSimulator* alife = host_alife();
    if (!alife) return;

    XrrWriter ids_buf;
    u16 count = 0;

    const auto& objects = alife->objects().objects();
    for (const auto& kv : objects)
    {
        CSE_Abstract* se = kv.second;
        if (!se || se->ID_Parent != u16(-1)) continue;
        if (!smart_cast<CSE_ALifeItemExplosive*>(se)) continue;
        ids_buf.w_u16(static_cast<u16>(se->ID));
        ++count;
    }

    XrrWriter w;
    w.w_u16(count);
    if (count > 0)
        w.buf.insert(w.buf.end(), ids_buf.buf.begin(), ids_buf.buf.end());

    XrrRpcDispatcher::send_reliable(conn, XrrMsgType::JOIN_EXPLOSIVES_AUTH, w.buf);
    Msg("[xrRazom] JoinExplosivesAuth: %u IDs -> peer %llu", count, netid);
}

void xrr_handle_join_explosives_auth(XrrReader& rd)
{
    const u16 count = rd.r_u16();

    xr_set<u16> host_set;
    for (u16 i = 0; i < count; ++i)
        host_set.insert(rd.r_u16());

    if (!g_pGameLevel) return;

    const CALifeSimulator* alife = ai().get_alife();
    if (!alife) return;

    // Collect IDs to release in a separate pass — xrr_release_ground_item_copy
    // dispatches GE_DESTROY / alife->release(), either of which mutates the alife
    // object table we're iterating.
    xr_vector<u16> to_release;
    const auto& objects = alife->objects().objects();
    for (const auto& kv : objects)
    {
        CSE_Abstract* se = kv.second;
        if (!se || se->ID_Parent != u16(-1)) continue;
        if (!smart_cast<CSE_ALifeItemExplosive*>(se)) continue;
        const u16 id = static_cast<u16>(se->ID);
        // Ids are shared, so a mirror the host still has is already in host_set;
        // no separate mirror-skip is needed.
        if (host_set.count(id)) continue;
        to_release.push_back(id);
    }

    for (u16 id : to_release)
        xrr_release_ground_item_copy(id);

    Msg("[xrRazom] JoinExplosivesAuth: host set=%u local released=%u",
        static_cast<u32>(host_set.size()), static_cast<u32>(to_release.size()));
}
