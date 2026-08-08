#include "stdafx.h"
#include "xrr_world_seed.h"
#include "xrr_world_objects.h"   // xrr_is_sleep_deployable_section
#include "xrr_mirror_map.h"      // xrr_adopt_host_id
#include "xrr_join_chunk.h"
#include "../net/xrr_net_rpc.h"
#include "../net/xrr_net_manager.h"
#include "../core/xrr_buf.h"
#include "../core/xrr_engine_bridge.h"  // xrr_is_peer_session
#include "Level.h"
#include "xrServer.h"
#include "xrMessages.h"
#include "ai_space.h"
#include "alife_simulator.h"
#include "alife_object_registry.h"
#include "xrServer_Objects_ALife.h"
#include "xrServer_Objects_ALife_Items.h"
#include "xrServer_Objects_ALife_Monsters.h"
#include <chrono>

// ── Filter ─────────────────────────────────────────────────────────────────

bool xrr_is_static_world_seed_se(CSE_Abstract* se)
{
    if (!se || se->ID_Parent != u16(-1)) return false;
    if (se->m_tSpawnID != ALife::_SPAWN_ID(-1)) return false;      // all.spawn content
    CSE_ALifeObject* ao = smart_cast<CSE_ALifeObject*>(se);
    // flCanSave read directly, never via can_save(): the PHSkeleton classes
    // override that virtual to need_save() (a different flag on a different
    // member), so it cannot answer "is this one of our cleared-flag sync
    // artifacts" — same direct read peer_owned_anchor uses.
    if (!ao || !ao->m_flags.test(CSE_ALifeObject::flCanSave)) return false;
    if (smart_cast<CSE_ALifeItem*>(se)) return false;              // world-items channel
    if (smart_cast<CSE_ALifeCreatureAbstract*>(se)) return false;  // mirror channel
    if (smart_cast<CSE_ALifeHelicopter*>(se)) return false;        // heli channel
    if (smart_cast<CSE_ALifeOnlineOfflineGroup*>(se)) return false;// squad channel
    if (xrr_is_sleep_deployable_section(se->s_name.c_str())) return false;  // stash channel owns beds
    return true;
}

// ── Host-side send ─────────────────────────────────────────────────────────
// Entry: u16 id, u16 spawn_len + Spawn_Write(TRUE) blob, u16 update_len +
// UPDATE_Write blob — the CALifeObjectRegistry::save pair, so every subclass
// field (anomaly shape, car config, level-changer story id) rides with zero
// per-class code. The id is duplicated ahead of the blobs so the peer can run
// its identity checks before creating anything.

// Per-burst reset marker (real chunk counts never approach it): a stale stash
// from an aborted world build must not leak into the next one, and a burst
// with zero entries still has to clear it.
static constexpr u16 XRR_SEED_BEGIN = 0xFFFF;

void xrr_send_world_seed(HSteamNetConnection conn, u64 netid)
{
    const CALifeSimulator* alife = ai().get_alife();
    if (!alife) return;

    // Dynamic anomalies pass the filter (runtime mints, identical CSE classes
    // to permanently seeded zones like the radiation fields) but are owned end
    // to end by the anomaly channel — ANOMALY_ZONES_SYNC spawns them on the
    // peer at adopted host ids and re-rolls them per emission. Exclude by id,
    // from the same table that channel syncs; a class split cannot separate
    // the two (zone_radioactive and zone_mine share ZS_* classes).
    xr_vector<u16> dyn_ids;
    if (XrrNetManager* mgr = XrrNetManager::get())
        mgr->collect_dyn_anomaly_ids(dyn_ids);
    xr_set<u16> excluded;
    for (u16 id : dyn_ids)
        excluded.insert(id);

    {
        XrrWriter begin;
        begin.w_u16(XRR_SEED_BEGIN);
        XrrRpcDispatcher::send_reliable(conn, XrrMsgType::JOIN_WORLD_SEED, begin.buf);
    }

    xr_map<shared_str, u32> census;
    u32 bytes = 0;
    u32 dyn_excluded = 0;

    JoinBulkChunker c(conn, XrrMsgType::JOIN_WORLD_SEED);
    for (const auto& kv : alife->objects().objects())
    {
        CSE_ALifeDynamicObject* se = kv.second;
        if (!xrr_is_static_world_seed_se(se)) continue;
        if (excluded.count(se->ID)) { ++dyn_excluded; continue; }

        NET_Packet pkt;
        se->Spawn_Write(pkt, TRUE);

        c.next_entry();
        c.w.w_u16(se->ID);
        c.w.w_u16(u16(pkt.B.count));
        c.w.w_raw(pkt.B.data, u16(pkt.B.count));
        bytes += 6 + pkt.B.count;

        pkt.w_begin(M_UPDATE);
        se->UPDATE_Write(pkt);
        c.w.w_u16(u16(pkt.B.count));
        c.w.w_raw(pkt.B.data, u16(pkt.B.count));
        bytes += pkt.B.count;

        ++census[se->s_name];
    }
    const u32 total = c.finish();

    // Census histogram (gate 1): the check is the section families, not an
    // exact total — an aged host save legitimately seeds more.
    Msg("[xrRazom][worldseed] seed -> peer %llu: %u entries, %u bytes, %u chunks (%u dyn-anomaly ids excluded)",
        netid, total, bytes, c.chunks(), dyn_excluded);
    u32 logged = 0, rest_secs = 0, rest_objs = 0;
    for (const auto& kv : census)
    {
        if (logged < 48)
        {
            Msg("[xrRazom][worldseed]   %4u x %s", kv.second, kv.first.c_str());
            ++logged;
        }
        else
        {
            ++rest_secs;
            rest_objs += kv.second;
        }
    }
    if (rest_secs)
        Msg("[xrRazom][worldseed]   ... +%u sections / %u objects more", rest_secs, rest_objs);
}

// ── Peer-side stash ────────────────────────────────────────────────────────

namespace
{
    xr_vector<u8> s_stash_bytes;
    u32           s_stash_count = 0;
}

void xrr::worldseed::peer_stash_chunk(XrrReader& rd)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || mgr->is_host()) return;

    const u16 count = rd.r_u16();
    if (!rd.good()) return;

    if (count == XRR_SEED_BEGIN)
    {
        if (!s_stash_bytes.empty())
            Msg("[xrRazom][worldseed] stash: dropping %u stale entries (new burst)", s_stash_count);
        s_stash_bytes.clear();
        s_stash_count = 0;
        return;
    }
    if (!count) return;

    s_stash_bytes.insert(s_stash_bytes.end(), rd.p, rd.end);
    s_stash_count += count;
}

void xrr::worldseed::peer_drop_stashed_seed()
{
    if (!s_stash_bytes.empty())
        Msg("[xrRazom][worldseed] stash: dropping %u entries (session end)", s_stash_count);
    s_stash_bytes.clear();
    s_stash_count = 0;
}

// ── Peer-side apply ────────────────────────────────────────────────────────
// The vanilla clone-from-CSE path: F_entity_Create from the section read off
// the packet head, Spawn_Read + UPDATE_Read (mirrors CALifeObjectRegistry::
// get_object), then register into the local registries. Objects land OFFLINE
// at the host's gvid; the peer's own a-life onlines them by proximity exactly
// like all.spawn content (no add_online at load time — a load-time spawn never
// renders, see engine notes).

void xrr::worldseed::peer_apply_stashed_seed()
{
    if (s_stash_bytes.empty())
    {
        // Loud in a peer session: an empty stash at a seam means either a
        // genuinely empty seed or chunks that were not dispatched yet — the
        // silent variant of the latter cost a full test run. Quiet solo
        // (the seams run on every world create).
        if (xrr_is_peer_session())
            Msg("[xrRazom][worldseed] apply seam: stash empty");
        s_stash_count = 0;
        return;
    }

    xr_vector<u8> bytes;
    bytes.swap(s_stash_bytes);
    const u32 announced = s_stash_count;
    s_stash_count = 0;

    const CALifeSimulator* alife_c = ai().get_alife();
    xrServer* srv = g_pGameLevel ? Level().Server : nullptr;
    if (!alife_c || !srv)
    {
        Msg("![xrRazom][worldseed] apply: no alife/server — %u entries dropped", announced);
        return;
    }
    CALifeSimulator* alife = const_cast<CALifeSimulator*>(alife_c);

    const auto t0 = std::chrono::steady_clock::now();
    u32 applied = 0, present = 0, taken = 0, bad = 0;

    XrrReader rd(bytes.data(), bytes.size());
    while (rd.good() && rd.p < rd.end)
    {
        const u16 id        = rd.r_u16();
        const u16 spawn_len = rd.r_u16();
        XrrStrView spawn    = rd.r_str_raw(spawn_len);
        const u16 upd_len   = rd.r_u16();
        XrrStrView upd      = rd.r_str_raw(upd_len);
        if (!rd.good()) { ++bad; break; }

        NET_Packet pkt;
        if (!spawn_len || spawn_len > sizeof(pkt.B.data) || upd_len > sizeof(pkt.B.data))
        {
            ++bad;
            continue;
        }
        pkt.B.count = spawn_len;
        std::memcpy(pkt.B.data, spawn.ptr, spawn_len);

        u16 pkt_id;
        pkt.r_begin(pkt_id);
        if (pkt_id != M_SPAWN) { ++bad; continue; }
        string128 section;
        pkt.r_stringZ(section);

        // Idempotent re-apply: this id already holds this section locally.
        if (CSE_Abstract* existing = alife_c->objects().object(id, true))
        {
            if (0 == xr_strcmp(existing->s_name.c_str(), section)) { ++present; continue; }
            Msg("![xrRazom][worldseed] id=%u wears %s locally (wire %s) — skipped",
                u32(id), existing->s_name.c_str(), section);
            ++taken;
            continue;
        }

        // Probe-first adoption, skip-on-taken. Never PerformIDgen blind (a
        // taken id is an R_ASSERT CTD) and never mint identity-less — a
        // fixture at the wrong id poisons the id-keyed syncs the seed exists
        // for, and a fresh mint squats on a number the host will hand out.
        // Any hit here means world divergence; xrr_adopt_host_id's census is
        // the alarm for that.
        if (xrr_adopt_host_id(id, section) == u16(-1)) { ++taken; continue; }

        CSE_Abstract* se = F_entity_Create(section);
        if (!se)
        {
            Msg("![xrRazom][worldseed] can't create entity '%s' (id=%u)", section, u32(id));
            ++bad;
            continue;
        }
        CSE_ALifeDynamicObject* dyn = smart_cast<CSE_ALifeDynamicObject*>(se);
        if (!dyn)
        {
            F_entity_Destroy(se);
            ++bad;
            continue;
        }

        dyn->Spawn_Read(pkt);
        VERIFY(dyn->ID == id);

        NET_Packet upkt;
        upkt.B.count = upd_len;
        std::memcpy(upkt.B.data, upd.ptr, upd_len);
        u16 upkt_id;
        upkt.r_begin(upkt_id);
        if (upkt_id != M_UPDATE)
        {
            F_entity_Destroy(se);
            ++bad;
            continue;
        }
        dyn->UPDATE_Read(upkt);

        srv->PerformIDgen(id);   // safe: probed free above, same tick, nothing allocates between
        alife->register_object(dyn, true);
        dyn->m_bALifeControl = true;
        ++applied;
    }

    const u32 ms = u32(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - t0).count());
    Msg("[xrRazom][worldseed] seed applied: %u/%u (present=%u taken=%u bad=%u) in %u ms",
        applied, announced, present, taken, bad, ms);
}
