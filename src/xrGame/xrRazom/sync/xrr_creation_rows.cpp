#include "stdafx.h"
#include "xrr_creation_rows.h"
#include "xrr_host_row.h"
#include "xrr_world_rows.h"
#include "xrr_world_seed.h"
#include "xrr_item_facts.h"
#include "xrr_item_facts_host.h"
#include "xrr_entity_release.h"
#include "xrr_possession.h"
#include "../net/xrr_net_manager.h"
#include "../net/xrr_net_rpc.h"
#include "../core/xrr_buf.h"
#include "../core/xrr_engine_bridge.h"
#include "Level.h"
#include "xrServer.h"
#include "xrMessages.h"
#include "ai_space.h"
#include "alife_simulator.h"
#include "alife_object_registry.h"
#include "xrServer_Objects_ALife.h"
#include "xrServer_Objects_ALife_Items.h"
#include "xrServer_Objects_ALife_Monsters.h"

// Host

namespace
{
    struct PendingCreation { u16 id; shared_str section; };
    // Pushed from the main thread and the game thread, which never overlap; drained on main.
    xr_vector<PendingCreation> s_pending;

    // A restock or a box fill is hundreds of roots in one host frame.
    constexpr u32 ROOTS_PER_TICK = 128;
    constexpr u32 BATCH_BYTES    = 128 * 1024;
    // Below GNS's 512 KB reliable limit: a send over it closes the peer's connection.
    constexpr u32 ENTRY_MAX_BYTES = 480 * 1024;

    bool entry_fits(const XrrWriter& entry, CSE_ALifeDynamicObject* top)
    {
        if (entry.buf.size() <= ENTRY_MAX_BYTES) return true;
        Msg("![xrRazom][creation] id=%u sec=%s is %u B, over the message cap — not sent",
            u32(top->ID), top->s_name.c_str(), u32(entry.buf.size()));
        return false;
    }

    struct DrainStats
    {
        u32 roots = 0, rows = 0, bytes = 0;
        u32 creature = 0, offline_creature = 0, player = 0, other_channel = 0, unsaved = 0,
            withheld = 0, elsewhere = 0, gone = 0;
        u32 second = 0;
    };
    DrainStats s_stats;

    XrrNetManager* host_session()
    {
        XrrNetManager* mgr = XrrNetManager::get();
        return (mgr && mgr->is_session_active() && mgr->is_host()) ? mgr : nullptr;
    }

    // Climbs through ancestors created in the same pass, so a box and its contents go
    // as one subtree.
    CSE_ALifeDynamicObject* top_of(const CALifeSimulator* alife, CSE_ALifeDynamicObject* se,
                                   const xr_set<u16>& pending)
    {
        while (se->ID_Parent != u16(-1) && pending.count(se->ID_Parent))
        {
            CSE_ALifeDynamicObject* p = alife->objects().object(se->ID_Parent, true);
            if (!p || p->cast_creature_abstract()) break;
            se = p;
        }
        return se;
    }

    // nullptr: send. Peers hold what the cut gives them, by the same rule.
    pcstr skip_reason(const CALifeSimulator* alife, CSE_ALifeDynamicObject* top, u32& exclude_conn,
                      DrainStats& st)
    {
        if (top->cast_creature_abstract() || smart_cast<CSE_ALifeOnlineOfflineGroup*>(top))
        { ++st.creature; return "creature"; }

        CSE_ALifeDynamicObject* root = top;
        while (root->ID_Parent != u16(-1) && !root->cast_creature_abstract())
        {
            root = alife->objects().object(root->ID_Parent, true);
            if (!root) { ++st.gone; return "parent gone"; }
        }
        if (root->cast_creature_abstract())
        {
            // Player inventories ride ITEM_SPAWN's actor-relative parent.
            if (root->ID == 0 || xrr_is_player_dummy(static_cast<u16>(root->ID)))
            { ++st.player; return "player held"; }
            // Its next online edge carries its subtree.
            if (!root->m_bOnline) { ++st.offline_creature; return "offline creature"; }
        }
        else if (xrr_world_rows_skips_root(root) || root->redundant())
        { ++st.other_channel; return "other channel"; }

        // The cut never gave a peer an unsaved root, so its contents have nowhere to land.
        for (CSE_ALifeDynamicObject* o : { top, root })
            if (!o->can_save() && !smart_cast<CSE_ALifeCustomZone*>(o) && !o->cast_creature_abstract())
            { ++st.unsaved; return "unsaved"; }

        if (smart_cast<CSE_ALifeItem*>(top))
        {
            if (xrr_item_withheld_from_peers(top->s_name.c_str(), top->ID_Parent))
            { ++st.withheld; return "withheld"; }
            if (!xrr_world_item_route(static_cast<u16>(top->ID), exclude_conn))
            { ++st.elsewhere; return "announced elsewhere"; }
        }
        return nullptr;
    }

    void collect_subtree(const CALifeSimulator* alife, CSE_ALifeDynamicObject* se, xr_set<u16>& out)
    {
        out.insert(static_cast<u16>(se->ID));
        for (const ALife::_OBJECT_ID c : se->children)
            if (CSE_ALifeDynamicObject* child = alife->objects().object(c, true))
                collect_subtree(alife, child, out);
    }

    struct Batch
    {
        XrrWriter body;
        u16       entries = 0;

        void flush(XrrNetManager* mgr)
        {
            if (!entries) return;
            XrrWriter w;
            w.w_u16(XRR_FIXTURE_DELTA);
            w.w_u16(entries);
            w.buf.insert(w.buf.end(), body.buf.begin(), body.buf.end());
            // A peer not yet cut gets these in its cut.
            mgr->send_rpc_world(XrrMsgType::WORLD_FIXTURE, w.buf);
            body.buf.clear();
            entries = 0;
        }
    };

    void send_single(XrrNetManager* mgr, const XrrWriter& entry, u32 exclude_conn)
    {
        XrrWriter w;
        w.w_u16(XRR_FIXTURE_DELTA);
        w.w_u16(1);
        w.buf.insert(w.buf.end(), entry.buf.begin(), entry.buf.end());
        const HSteamNetConnection skip = exclude_conn ? static_cast<HSteamNetConnection>(exclude_conn)
                                                      : k_HSteamNetConnection_Invalid;
        mgr->send_rpc_world(XrrMsgType::WORLD_FIXTURE, w.buf, skip);
    }

    void log_stats_once_a_second()
    {
        const u32 second = Device.dwTimeGlobal / 1000;
        if (second == s_stats.second) return;
        const DrainStats& s = s_stats;
        if (s.roots || s.creature || s.offline_creature || s.player || s.other_channel || s.unsaved
            || s.withheld || s.elsewhere || s.gone)
            Msg("[xrRazom][creation] sent %u roots (%u rows, %u B); skipped: creature %u, offline creature %u, "
                "player-held %u, other channel %u, unsaved %u, withheld %u, announced elsewhere %u, parent gone %u",
                s.roots, s.rows, s.bytes, s.creature, s.offline_creature, s.player, s.other_channel,
                s.unsaved, s.withheld, s.elsewhere, s.gone);
        s_stats = DrainStats{};
        s_stats.second = second;
    }
}

void xrr_on_alife_object_added(u16 id)
{
    XrrNetManager* mgr = host_session();
    if (!mgr || !mgr->has_active_peers()) return;
    const CALifeSimulator* alife = ai().get_alife();
    CSE_Abstract* se = alife ? alife->objects().object(id, true) : nullptr;
    if (se)
        s_pending.push_back({ id, se->s_name });
}

void xrr_creation_rows_forget(u16 id)
{
    if (s_pending.empty()) return;
    s_pending.erase(std::remove_if(s_pending.begin(), s_pending.end(),
                                   [id](const PendingCreation& p) { return p.id == id; }),
                    s_pending.end());
}

bool xrr_creation_rows_pending(u16 id)
{
    for (const PendingCreation& p : s_pending)
        if (p.id == id) return true;
    return false;
}

void xrr_creation_rows_forget_subtree(CSE_ALifeDynamicObject* root)
{
    if (s_pending.empty() || !root) return;
    const CALifeSimulator* alife = ai().get_alife();
    if (!alife) return;
    xr_set<u16> ids;
    collect_subtree(alife, root, ids);
    s_pending.erase(std::remove_if(s_pending.begin(), s_pending.end(),
                                   [&ids](const PendingCreation& p) { return ids.count(p.id) != 0; }),
                    s_pending.end());
}

void xrr_creation_rows_host_tick()
{
    log_stats_once_a_second();
    if (s_pending.empty()) return;

    XrrNetManager* mgr = host_session();
    const CALifeSimulator* alife = ai().get_alife();
    if (!mgr || !mgr->has_active_peers() || !alife || !g_pGameLevel)
    {
        s_pending.clear();
        return;
    }
    // A peer between connect and its cut gets these in the cut.
    if (mgr->ready_conns(k_HSteamNetConnection_Invalid, XrrReach::World).empty())
    {
        s_pending.clear();
        return;
    }

    xr_set<u16> pending_ids;
    for (const PendingCreation& p : s_pending)
        pending_ids.insert(p.id);

    xr_set<u16> written;
    Batch batch;
    size_t i = 0;
    u32 roots = 0;
    for (; i < s_pending.size() && roots < ROOTS_PER_TICK; ++i)
    {
        const PendingCreation& p = s_pending[i];
        if (written.count(p.id)) continue;
        CSE_ALifeDynamicObject* se = alife->objects().object(p.id, true);
        if (!se || se->s_name != p.section) continue;

        CSE_ALifeDynamicObject* top = top_of(alife, se, pending_ids);
        if (written.count(static_cast<u16>(top->ID))) continue;
        collect_subtree(alife, top, written);

        u32 exclude_conn = 0;
        if (skip_reason(alife, top, exclude_conn, s_stats)) continue;

        XrrWriter entry;
        const u16 rows = xrr_write_creation_rows(entry, top, /*refresh*/ true);
        if (!rows) { ++s_stats.unsaved; continue; }
        if (!entry_fits(entry, top)) continue;
        xrr_world_seed_note_cut(top);

        if (exclude_conn)
            send_single(mgr, entry, exclude_conn);
        else
        {
            if (batch.body.buf.size() + entry.buf.size() > BATCH_BYTES)
                batch.flush(mgr);
            batch.body.buf.insert(batch.body.buf.end(), entry.buf.begin(), entry.buf.end());
            ++batch.entries;
        }
        ++roots;
        s_stats.rows  += rows;
        s_stats.bytes += u32(entry.buf.size());
    }
    batch.flush(mgr);
    s_stats.roots += roots;

    s_pending.erase(s_pending.begin(), s_pending.begin() + i);
    if (!written.empty() && !s_pending.empty())
        s_pending.erase(std::remove_if(s_pending.begin(), s_pending.end(),
                                       [&written](const PendingCreation& p) { return written.count(p.id) != 0; }),
                        s_pending.end());
}

bool xrr_creation_rows_send_now(CSE_ALifeDynamicObject* top)
{
    XrrNetManager* mgr = host_session();
    if (!mgr || !top) return false;
    // Called from inside net_Spawn: a re-save now would run the binder's save before
    // its net_spawn, so the row goes as the server entity holds it.
    XrrWriter entry;
    const u16 rows = xrr_write_creation_rows(entry, top, /*refresh*/ false);
    if (!rows || !entry_fits(entry, top)) return false;
    send_single(mgr, entry, 0);
    xrr_creation_rows_forget_subtree(top);
    Msg("[xrRazom][creation] fixture -> peers: id=%u sec=%s, %u rows (%u B)",
        u32(top->ID), top->s_name.c_str(), u32(rows), u32(entry.buf.size()));
    return true;
}

void xrr_creation_rows_clear()
{
    s_pending.clear();
}

// Peer

namespace
{
    struct ParkedEntry
    {
        u16           id;
        xr_vector<u8> bytes;   // u16 n_rows + rows
        u32           since_ms;
    };
    xr_vector<ParkedEntry> s_parked;

    // An entry still waiting after this is lost for good: its id stays held here.
    constexpr u32 PARK_MS = 10000;

    u32 s_noop_lines = 0, s_drop_lines = 0, s_gap_lines = 0;
    u32 s_lines_second = 0;

    // An old path's creation is a gap only if no row for it lands soon after: the
    // host's online-edge ITEM_SPAWN can precede the row within a frame.
    struct OpenGap { u16 id; shared_str section; pcstr path; u32 since_ms; };
    xr_vector<OpenGap> s_gaps;
    constexpr u32 GAP_GRACE_MS = 2000;
    u32 s_late_rows = 0;

    void close_gap(u16 id)
    {
        for (auto it = s_gaps.begin(); it != s_gaps.end(); ++it)
        {
            if (it->id != id) continue;
            s_gaps.erase(it);
            ++s_late_rows;
            return;
        }
    }

    bool line_budget(u32& lines)
    {
        const u32 second = Device.dwTimeGlobal / 1000;
        if (second != s_lines_second)
        {
            s_lines_second = second;
            s_noop_lines = s_drop_lines = s_gap_lines = 0;
        }
        return lines++ < 8;
    }

    enum class Apply : u8 { Done, Wait };

    bool read_rows(XrrReader& rd, xr_vector<XrrHostRow>& rows)
    {
        const u16 n = rd.r_u16();
        // A row is at least 7 bytes: a garbage count must not size the allocation.
        if (!n || n > rd.remaining() / 7) return false;
        rows.resize(n);
        for (XrrHostRow& r : rows)
            if (!xrr_host_row_read(rd, r)) return false;
        return true;
    }

    bool parked_holds(u16 id)
    {
        for (const ParkedEntry& p : s_parked)
            if (p.id == id) return true;
        return false;
    }

    // Item children, parent first, under an offline root this peer holds; register_object
    // attaches an inventory item to its parent's record. A child already held stays as it is.
    u32 register_children(CALifeSimulator* a, const xr_vector<XrrHostRow>& rows, xr_set<u16>& kept)
    {
        u32 dropped = 0;
        for (size_t i = 1; i < rows.size(); ++i)
        {
            if (xrr_server_entity(rows[i].id))
            {
                kept.insert(rows[i].id);
                continue;
            }
            CSE_ALifeDynamicObject* child = xrr_host_row_create(rows[i]);
            pcstr why = !child ? "unreadable"
                      : !kept.count(static_cast<u16>(child->ID_Parent)) ? "parent not registered"
                      : xrr_host_row_claim_id(a, child);
            if (why)
            {
                if (line_budget(s_drop_lines))
                    Msg("![xrRazom][creation] child row id=%u %s not registered — %s",
                        u32(rows[i].id), child ? child->s_name.c_str() : "?", why);
                if (child) xrr_host_row_discard(child);
                ++dropped;
                continue;
            }
            xrr_host_row_register(a, child);
            kept.insert(static_cast<u16>(child->ID));
            xrr_host_row_store_blob(static_cast<u16>(child->ID), rows[i].blob);
        }
        return dropped;
    }

    // Vanilla's spawn into an online parent: one packet, never registered first and
    // onlined later (a parent going offline in between asserts on the unknown child).
    bool spawn_online(CALifeSimulator* a, CSE_ALifeDynamicObject* row_entity)
    {
        NET_Packet packet;
        row_entity->Spawn_Write(packet, FALSE);
        xrr_host_row_discard(row_entity);
        u16 type;
        packet.r_begin(type);
        ClientID cid;
        cid.set(0xffff);
        return a->server().Process_spawn(packet, cid) != nullptr;
    }

    // A peer loading a level holds every entry, and their wait clocks with them.
    bool world_ready()
    {
        return ai().get_alife() && g_pGameLevel && !Device.dwPrecacheFrame && xrr::worldseed::peer_settled();
    }

    // A row parked until the world settles is not missing; the grace runs only past that.
    void report_gaps()
    {
        if (s_gaps.empty()) return;
        const u32 now = Device.dwTimeGlobal;
        if (!world_ready())
        {
            for (OpenGap& g : s_gaps) g.since_ms = now;
            return;
        }
        const CALifeSimulator* alife = ai().get_alife();
        for (auto it = s_gaps.begin(); it != s_gaps.end();)
        {
            if (parked_holds(it->id)) it->since_ms = now;
            if (now - it->since_ms < GAP_GRACE_MS) { ++it; continue; }
            // A copy outside the registry (an item spawned into a monster) or one already
            // gone is the class rows leave to ITEM_SPAWN by design.
            const CSE_ALifeObject* se = alife
                ? smart_cast<const CSE_ALifeObject*>(alife->objects().object(it->id, true)) : nullptr;
            if (se && se->s_name == it->section && line_budget(s_gap_lines))
                Msg("![xrRazom][creation] gap: %s created id=%u sec=%s (saveable %d) — no creation row "
                    "brought it; %u rows so far landed after their old path",
                    it->path, u32(it->id), it->section.c_str(),
                    se->m_flags.test(CSE_ALifeObject::flCanSave) ? 1 : 0, s_late_rows);
            it = s_gaps.erase(it);
        }
    }

    Apply apply_entry(const xr_vector<u8>& bytes)
    {
        CALifeSimulator* a = const_cast<CALifeSimulator*>(ai().get_alife());
        const CALifeSimulator* ca = a;

        XrrReader rd(bytes.data(), bytes.size());
        xr_vector<XrrHostRow> rows;
        if (!read_rows(rd, rows)) return Apply::Done;   // checked at receipt

        CSE_ALifeDynamicObject* root = xrr_host_row_create(rows[0]);
        if (!root)
        {
            Msg("![xrRazom][creation] row id=%u unreadable — dropped", u32(rows[0].id));
            return Apply::Done;
        }
        const u16 id = static_cast<u16>(root->ID);
        const shared_str section = root->s_name;
        const u16 parent_of_row = static_cast<u16>(root->ID_Parent);

        // The peer's own newer prediction, or a duplicate announcement: never overwritten.
        // A fixture's se_object state is still the host's; an item's may be the peer's newer one.
        if (CSE_Abstract* existing = xrr_server_entity(id))
        {
            if (existing->s_name == section)
            {
                close_gap(id);
                if (!smart_cast<CSE_ALifeItem*>(existing))
                    xrr_host_row_store_blob(id, rows[0].blob);
                const u16 held_parent = existing->ID_Parent;
                xrr_host_row_discard(root);
                // A root an older path made first (a map spot's stash box) still lacks the
                // contents. Only an offline one takes them as records.
                const auto* held = smart_cast<CSE_ALifeDynamicObject*>(ca->objects().object(id, true));
                u32 dropped = 0;
                xr_set<u16> kept;
                kept.insert(id);
                if (rows.size() > 1 && held && !held->m_bOnline)
                    dropped = register_children(a, rows, kept);
                if (held_parent != parent_of_row)
                    Msg("![xrRazom][creation] id=%u sec=%s held under parent %u, the host's is %u",
                        u32(id), section.c_str(), u32(held_parent), u32(parent_of_row));
                else if (line_budget(s_noop_lines))
                    Msg("[xrRazom][creation] id=%u sec=%s already held — kept; %u of %u children held (%u dropped)",
                        u32(id), section.c_str(), u32(kept.size() - 1), u32(rows.size() - 1), dropped);
                return Apply::Done;
            }
        }

        const u16 parent = static_cast<u16>(root->ID_Parent);
        CSE_ALifeDynamicObject* prec = parent != u16(-1) ? ca->objects().object(parent, true) : nullptr;
        if (parent != u16(-1) && !prec)
        {
            xrr_host_row_discard(root);
            if (parked_holds(parent)) return Apply::Wait;
            if (line_budget(s_drop_lines))
                Msg("[xrRazom][creation] id=%u sec=%s dropped — parent %u not held here",
                    u32(id), section.c_str(), u32(parent));
            return Apply::Done;
        }

        const bool live_parent = prec && prec->m_bOnline;
        if (live_parent)
            for (const XrrHostRow& r : rows)
                if (!xrr_client_slots_clear(r.id))
                {
                    xrr_host_row_discard(root);
                    return Apply::Wait;
                }

        if (pcstr why = xrr_host_row_claim_id(a, root))
        {
            xrr_host_row_discard(root);
            if (xrr_host_row_claim_waits(why)) return Apply::Wait;
            Msg("![xrRazom][creation] id=%u sec=%s not taken — %s", u32(id), section.c_str(), why);
            return Apply::Done;
        }

        if (live_parent)
        {
            if (!spawn_online(a, root))
            {
                Msg("![xrRazom][creation] id=%u sec=%s spawn into online parent %u FAILED",
                    u32(id), section.c_str(), u32(parent));
                return Apply::Done;
            }
            xrr_host_row_store_blob(id, rows[0].blob);
            u32 children = 0;
            for (size_t i = 1; i < rows.size(); ++i)
            {
                CSE_ALifeDynamicObject* child = xrr_host_row_create(rows[i]);
                pcstr why = !child ? "unreadable" : xrr_host_row_claim_id(a, child);
                if (!why && !spawn_online(a, child)) why = "spawn failed";
                else if (why && child) xrr_host_row_discard(child);
                if (why)
                {
                    if (line_budget(s_drop_lines))
                        Msg("![xrRazom][creation] child row id=%u of %u not spawned — %s",
                            u32(rows[i].id), u32(id), why);
                    continue;
                }
                xrr_host_row_store_blob(rows[i].id, rows[i].blob);
                ++children;
            }
            Msg("[xrRazom][creation] created online: id=%u sec=%s into %u, %u children",
                u32(id), section.c_str(), u32(parent), children);
            return Apply::Done;
        }

        xrr_host_row_register(a, root);
        xrr_host_row_store_blob(id, rows[0].blob);
        if (parent == u16(-1) && !smart_cast<CSE_ALifeItem*>(root))
            xrr_world_rows_note_owned(id, section);
        xr_set<u16> kept;
        kept.insert(id);
        const u32 dropped = register_children(a, rows, kept);
        Msg("[xrRazom][creation] created: id=%u sec=%s parent=%u, %u children (%u dropped)",
            u32(id), section.c_str(), u32(parent), u32(kept.size() - 1), dropped);
        return Apply::Done;
    }
}

void xrr::creationrows::peer_handle(XrrReader& rd)
{
    const u16 entries = rd.r_u16();
    for (u16 e = 0; e < entries && rd.good(); ++e)
    {
        const u8* start = rd.p;
        xr_vector<XrrHostRow> rows;
        if (!read_rows(rd, rows))
        {
            Msg("![xrRazom][creation] entry %u/%u malformed — the rest of the message dropped",
                u32(e + 1), u32(entries));
            return;
        }
        ParkedEntry pe;
        pe.id = rows[0].id;
        pe.bytes.assign(start, rd.p);
        pe.since_ms = 0;
        s_parked.push_back(std::move(pe));
    }
    peer_tick();
}

void xrr::creationrows::peer_forget(u16 id)
{
    for (auto it = s_parked.begin(); it != s_parked.end(); ++it)
    {
        if (it->id != id) continue;
        Msg("[xrRazom][creation] id=%u released by the host before it landed — dropped", u32(id));
        s_parked.erase(it);
        return;
    }
}

void xrr::creationrows::peer_drop_pending()
{
    if (!s_parked.empty())
        Msg("[xrRazom][creation] dropping %u parked entries", u32(s_parked.size()));
    s_parked.clear();
}

void xrr::creationrows::peer_tick()
{
    report_gaps();
    if (s_parked.empty() || !world_ready()) return;
    const u32 now = Device.dwTimeGlobal;
    // In arrival order: a parent's entry is applied before its child's.
    for (size_t i = 0; i < s_parked.size();)
    {
        ParkedEntry& pe = s_parked[i];
        if (apply_entry(pe.bytes) == Apply::Done)
        {
            s_parked.erase(s_parked.begin() + i);
            continue;
        }
        if (!pe.since_ms) pe.since_ms = now;
        if (now - pe.since_ms > PARK_MS)
        {
            Msg("![xrRazom][creation] id=%u still waiting after %u ms — dropped", u32(pe.id), PARK_MS);
            s_parked.erase(s_parked.begin() + i);
            continue;
        }
        ++i;
    }
}

void xrr::creationrows::peer_note_gap(u16 id, pcstr section, pcstr path)
{
    // The NPC bolt is never in the host's registry, so no row can carry it.
    if (xrr_section_is_bolt(section)) return;
    s_gaps.push_back({ id, shared_str(section), path, Device.dwTimeGlobal });
}
