#include "stdafx.h"
#include "xrr_world_seed.h"
#include "xrr_world_objects.h"   // xrr_is_sleep_deployable_section
#include "xrr_mirror_map.h"      // xrr_adopt_host_id
#include "xrr_join_chunk.h"
#include "xrr_item_se_data.h"    // se_object blob rider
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
    if (xrr_is_break_spawn_debris(se)) return false;                // world-object channel owns debris
    return true;
}

// Debris minted by CPHDestroyable::GenSpawnReplace when a prop breaks. It is
// runtime, parentless and flCanSave-true, so it passes every other test here —
// but it belongs to the world-object channel, whose immediate add_online +
// mark_interesting physics tracking is what a piece born already-moving needs.
// The discriminator is the engine's own: GenSpawnReplace stamps source_id with
// the destroyed object's id (PHDestroyable.cpp), and CSE_PHSkeleton's ctor
// leaves it u16(-1) otherwise (xrServer_Objects.cpp) — the field is even
// commented "for break only". Nothing else in the engine sets it.
bool xrr_is_break_spawn_debris(CSE_Abstract* se)
{
    CSE_PHSkeleton* phs = smart_cast<CSE_PHSkeleton*>(se);
    return phs && phs->source_id != u16(-1);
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

// Runtime-delta marker in the same count field: the entries after it apply on
// arrival rather than joining the world-create stash. Same entry format, so one
// writer and one apply loop serve both paths.
static constexpr u16 XRR_SEED_DELTA = 0xFFFE;

// One entry: u16 id, u16 spawn_len + Spawn_Write(TRUE), u16 update_len +
// UPDATE_Write, then the flag-gated se_object blob. The engine packets carry
// every subclass field (lamp light data, anomaly shape, car config); the blob
// carries the Lua-side per-object state the packets cannot see.
static u32 write_seed_entry(XrrWriter& w, CSE_ALifeDynamicObject* se)
{
    NET_Packet pkt;
    se->Spawn_Write(pkt, TRUE);

    w.w_u16(se->ID);
    w.w_u16(u16(pkt.B.count));
    w.w_raw(pkt.B.data, u16(pkt.B.count));
    u32 bytes = 6 + pkt.B.count;

    pkt.w_begin(M_UPDATE);
    se->UPDATE_Write(pkt);
    w.w_u16(u16(pkt.B.count));
    w.w_raw(pkt.B.data, u16(pkt.B.count));
    bytes += pkt.B.count;

    const size_t before = w.buf.size();
    xrr_write_se_blob_field(w, xrr_capture_item_se_blob(static_cast<u16>(se->ID)));
    bytes += u32(w.buf.size() - before);

    return bytes;
}

// Host-side: ids peers already hold, via the join walk or an earlier delta.
static xr_set<u16> s_host_seeded;

void xrr_world_seed_forget(u16 id) { s_host_seeded.erase(id); }

void xrr_world_seed_clear() { s_host_seeded.clear(); }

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

        c.next_entry();
        bytes += write_seed_entry(c.w, se);
        s_host_seeded.insert(static_cast<u16>(se->ID));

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
        if (logged < 256)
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

void xrr_send_world_seed_delta(CSE_Abstract* se)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_session_active() || !mgr->is_host()) return;

    // Hosting starts before the host's own world finishes onlining its fixtures,
    // so without this every seeded fixture that comes online during load pays a
    // Spawn_Write + blob capture and broadcasts to nobody. Skipped ids are not
    // recorded either: the join walk sends and records them when a peer arrives.
    if (!mgr->has_active_peers()) return;

    CSE_ALifeDynamicObject* dyn = smart_cast<CSE_ALifeDynamicObject*>(se);
    if (!dyn) return;

    // Already theirs — this is a re-online of a fixture the join seed carried,
    // not a new one. Without this every bubble transition over the ~1k seeded
    // fixtures would re-broadcast a full CSE packet.
    if (!s_host_seeded.insert(static_cast<u16>(dyn->ID)).second) return;

    XrrWriter w;
    w.w_u16(XRR_SEED_DELTA);
    write_seed_entry(w, dyn);
    // Deliberately NOT send_rpc_all: that filters on is_ready, which a peer only
    // reaches after its world build. A fixture created inside a peer's join
    // window would be dropped for it and then suppressed forever by the
    // s_host_seeded insert above — missing for the whole session. The peer-side
    // no-world stash fallback exists precisely to absorb this case, and this is
    // what lets it be reached.
    mgr->send_rpc_all_incl_joining(XrrMsgType::JOIN_WORLD_SEED, w.buf);

    Msg("[xrRazom][worldseed] delta -> peers: id=%u sec=%s (%u bytes)",
        u32(dyn->ID), dyn->s_name.c_str(), u32(w.buf.size()));
}

// ── Peer-side stash ────────────────────────────────────────────────────────

namespace
{
    xr_vector<u8> s_stash_bytes;
    u32           s_stash_count = 0;

    // se_object blobs a world-create apply could not store yet. se_save_var
    // writes into alife_storage_manager's state, which is not reliably up at
    // that seam — flushed from tick() once xrr_se_data_ready() holds.
    struct PendingBlob { u16 id; xr_vector<u8> blob; };
    xr_vector<PendingBlob> s_pending_blobs;

    // Entries whose id is still held by peer-local content the host does not
    // have. That content is a ghost by definition, and the id-space sweep frees
    // it — but the sweep runs seconds AFTER world-create, so the seed's first
    // pass sees the id occupied and must not overwrite it. Re-probed from tick()
    // until the id frees. Reordering the seed behind the sweep is not an option:
    // it has to precede the world scripts that read treasure caches.
    struct PendingRetry { xr_vector<u8> bytes; u32 first_frame; bool bring_online; };
    xr_vector<PendingRetry> s_pending_retries;

    // Generous: the observed sweep lag is ~8 s, and the only cost of waiting is
    // one queue slot. Past this the id is genuinely someone else's.
    constexpr u32 XRR_SEED_RETRY_FRAMES = 3000;

    struct SeedApplyStats { u32 applied = 0, present = 0, taken = 0, bad = 0, blobs = 0, deferred = 0; };

    void store_seed_blob(u16 id, xr_vector<u8>&& blob, bool defer, SeedApplyStats& st)
    {
        if (blob.empty()) return;
        if (defer || !xrr_se_data_ready())
        {
            s_pending_blobs.push_back({ id, std::move(blob) });
            ++st.deferred;
            return;
        }
        XrrReader br(blob.data(), blob.size());
        xrr_read_item_se_data(br, id);
        ++st.blobs;
    }

    // Shared by the world-create stash apply and the runtime delta — one entry
    // format, one clone-from-CSE path.
    //
    // Every field of an entry, blob included, is read BEFORE any validation
    // branch: the loop rejects entries with `continue`, and a branch taken
    // before the blob field was consumed would leave the reader mid-entry and
    // desync every entry behind it.
    void apply_seed_entries(XrrReader& rd, bool bring_online, bool defer_blobs,
                            SeedApplyStats& st, bool allow_retry)
    {
        const CALifeSimulator* alife_c = ai().get_alife();
        xrServer* srv = g_pGameLevel ? Level().Server : nullptr;
        if (!alife_c || !srv)
        {
            Msg("![xrRazom][worldseed] apply: no alife/server");
            ++st.bad;
            return;
        }
        CALifeSimulator* alife = const_cast<CALifeSimulator*>(alife_c);

        while (rd.good() && rd.p < rd.end)
        {
            const u8* entry_begin = rd.p;   // for the retry queue — see PendingRetry

            const u16 id        = rd.r_u16();
            const u16 spawn_len = rd.r_u16();
            XrrStrView spawn    = rd.r_str_raw(spawn_len);
            const u16 upd_len   = rd.r_u16();
            XrrStrView upd      = rd.r_str_raw(upd_len);
            xr_vector<u8> blob;
            const bool blob_ok  = xrr_read_se_blob_field(rd, blob);
            if (!rd.good() || !blob_ok) { ++st.bad; break; }

            const u8* entry_end = rd.p;
            auto queue_retry = [&]()
            {
                if (!allow_retry) return;
                // Field-by-field, not brace-init: xr_vector's braced forms bind to
                // the explicit count ctor and silently produce the wrong buffer.
                PendingRetry pr;
                pr.bytes.assign(entry_begin, entry_end);
                pr.first_frame   = Device.dwFrame;
                pr.bring_online  = bring_online;
                s_pending_retries.push_back(std::move(pr));
            };

            NET_Packet pkt;
            if (!spawn_len || spawn_len > sizeof(pkt.B.data) || upd_len > sizeof(pkt.B.data))
            {
                ++st.bad;
                continue;
            }
            pkt.B.count = spawn_len;
            std::memcpy(pkt.B.data, spawn.ptr, spawn_len);

            u16 pkt_id;
            pkt.r_begin(pkt_id);
            if (pkt_id != M_SPAWN) { ++st.bad; continue; }
            string128 section;
            pkt.r_stringZ(section);

            // Idempotent re-apply: this id already holds this section locally.
            // The blob still lands — the host is authoritative for it, and a
            // second seam re-storing the same keys is a no-op.
            if (CSE_Abstract* existing = alife_c->objects().object(id, true))
            {
                if (0 == xr_strcmp(existing->s_name.c_str(), section))
                {
                    ++st.present;
                    store_seed_blob(id, std::move(blob), defer_blobs, st);
                    continue;
                }
                Msg("![xrRazom][worldseed] id=%u wears %s locally (wire %s) — %s",
                    u32(id), existing->s_name.c_str(), section,
                    allow_retry ? "queued for retry" : "skipped");
                ++st.taken;
                queue_retry();
                continue;   // deliberately no blob: that id is a different entity
            }

            // Probe-first adoption, skip-on-taken. Never PerformIDgen blind (a
            // taken id is an R_ASSERT CTD) and never mint identity-less — a
            // fixture at the wrong id poisons the id-keyed syncs the seed exists
            // for, and a fresh mint squats on a number the host will hand out.
            // Any hit here means world divergence; xrr_adopt_host_id's census is
            // the alarm for that.
            if (xrr_adopt_host_id(id, section) == u16(-1)) { ++st.taken; queue_retry(); continue; }

            CSE_Abstract* se = F_entity_Create(section);
            if (!se)
            {
                Msg("![xrRazom][worldseed] can't create entity '%s' (id=%u)", section, u32(id));
                ++st.bad;
                continue;
            }
            CSE_ALifeDynamicObject* dyn = smart_cast<CSE_ALifeDynamicObject*>(se);
            if (!dyn)
            {
                F_entity_Destroy(se);
                ++st.bad;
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
                ++st.bad;
                continue;
            }
            dyn->UPDATE_Read(upkt);

            srv->PerformIDgen(id);   // safe: probed free above, same tick, nothing allocates between
            alife->register_object(dyn, true);
            dyn->m_bALifeControl = true;

            // Blob after registration: se_save_var resolves alife_object(id).
            store_seed_blob(id, std::move(blob), defer_blobs, st);

            // Runtime only. At world-create the peer's own a-life onlines by
            // proximity, and a load-time spawn never registers with the renderer
            // (see engine notes) — mid-session neither applies, and the placer
            // may be standing next to it.
            if (bring_online && !dyn->m_bOnline)
                alife->add_online(dyn, true);

            ++st.applied;
        }
    }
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
    if (count == XRR_SEED_DELTA)
    {
        // JOIN_WORLD_SEED is on the menu-time join-flow whitelist, and the host
        // keeps playing while a peer joins — so a delta can land before this peer
        // has a world. Fall back to the stash: identical entry format, and
        // world-create applies it with the rest of the seed.
        if (!g_pGameLevel || !Level().Server)
        {
            s_stash_bytes.insert(s_stash_bytes.end(), rd.p, rd.end);
            ++s_stash_count;
            Msg("[xrRazom][worldseed] delta stashed — no world yet (join window)");
            return;
        }

        // Mid-session: the world exists and Lua is up, so apply straight through
        // — including the blob, and online now rather than waiting for the peer's
        // own a-life proximity switch (the placer may be standing right there).
        SeedApplyStats st;
        apply_seed_entries(rd, /*bring_online*/ true, /*defer_blobs*/ false, st,
                           /*allow_retry*/ true);
        Msg("[xrRazom][worldseed] delta applied: %u (present=%u taken=%u bad=%u)",
            st.applied, st.present, st.taken, st.bad);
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

    // Un-flushed blobs die with the session too: their ids belong to a world
    // that is going away, and id pools recycle.
    if (!s_pending_blobs.empty())
        Msg("[xrRazom][worldseed] stash: dropping %u pending blobs (session end)",
            u32(s_pending_blobs.size()));
    s_pending_blobs.clear();

    if (!s_pending_retries.empty())
        Msg("[xrRazom][worldseed] stash: dropping %u pending retries (session end)",
            u32(s_pending_retries.size()));
    s_pending_retries.clear();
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

    const auto t0 = std::chrono::steady_clock::now();
    SeedApplyStats st;

    XrrReader rd(bytes.data(), bytes.size());
    // defer_blobs: this seam runs at world-create, ahead of the storage manager
    // being reliably loaded — tick() flushes them once it is.
    apply_seed_entries(rd, /*bring_online*/ false, /*defer_blobs*/ true, st,
                       /*allow_retry*/ true);

    const u32 ms = u32(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - t0).count());
    Msg("[xrRazom][worldseed] seed applied: %u/%u (present=%u taken=%u bad=%u) "
        "blobs=%u deferred=%u in %u ms",
        st.applied, announced, st.present, st.taken, st.bad, st.blobs, st.deferred, ms);
}

// ── Deferred work drained per tick ─────────────────────────────────────────

namespace
{
    void drain_pending_retries()
    {
        if (s_pending_retries.empty()) return;

        const CALifeSimulator* alife = ai().get_alife();
        if (!alife || !g_pGameLevel || !Level().Server) return;

        const u32 now = Device.dwFrame;
        auto w = s_pending_retries.begin();
        for (auto r = s_pending_retries.begin(); r != s_pending_retries.end(); ++r)
        {
            if (r->bytes.size() < 2) continue;              // malformed — drop
            u16 id;
            std::memcpy(&id, r->bytes.data(), 2);           // entry starts with the id

            // Probe rather than re-running the apply: a still-occupied id would
            // otherwise log its "wears X locally" line on every single tick.
            if (alife->objects().object(id, true))
            {
                if (now - r->first_frame <= XRR_SEED_RETRY_FRAMES)
                {
                    if (w != r) *w = std::move(*r);
                    ++w;
                }
                else
                {
                    Msg("![xrRazom][worldseed] retry gave up: id=%u still held after %u frames",
                        u32(id), XRR_SEED_RETRY_FRAMES);
                }
                continue;
            }

            SeedApplyStats st;
            XrrReader rr(r->bytes.data(), r->bytes.size());
            apply_seed_entries(rr, r->bring_online, /*defer_blobs*/ false, st,
                               /*allow_retry*/ false);      // no re-queue: the id was free
            Msg("[xrRazom][worldseed] retry applied: id=%u (applied=%u taken=%u bad=%u blobs=%u)",
                u32(id), st.applied, st.taken, st.bad, st.blobs);
        }
        s_pending_retries.erase(w, s_pending_retries.end());
    }

    void flush_pending_blobs()
    {
        if (s_pending_blobs.empty()) return;
        if (!xrr_se_data_ready()) return;

        const CALifeSimulator* alife = ai().get_alife();
        if (!alife) return;

        u32 stored = 0, orphan = 0;
        for (PendingBlob& pb : s_pending_blobs)
        {
            // The fixture can have been released between apply and flush; se_save_var
            // needs alife_object(id) to resolve or it silently no-ops.
            if (!alife->objects().object(pb.id, true)) { ++orphan; continue; }
            XrrReader br(pb.blob.data(), pb.blob.size());
            xrr_read_item_se_data(br, pb.id);
            ++stored;
        }

        Msg("[xrRazom][worldseed] deferred blobs flushed: %u stored, %u orphaned",
            stored, orphan);
        s_pending_blobs.clear();
    }
}

void xrr::worldseed::forget_pending_retry(u16 id)
{
    for (auto it = s_pending_retries.begin(); it != s_pending_retries.end(); ++it)
    {
        if (it->bytes.size() < 2) continue;
        u16 pending_id;
        std::memcpy(&pending_id, it->bytes.data(), 2);
        if (pending_id != id) continue;

        Msg("[xrRazom][worldseed] retry dropped: id=%u released by host before it landed", u32(id));
        s_pending_retries.erase(it);
        return;
    }
}

void xrr::worldseed::tick()
{
    // Retries first: a fixture that lands this tick can still defer its blob,
    // and the flush below (or the next tick's) picks it up.
    drain_pending_retries();
    flush_pending_blobs();
}
