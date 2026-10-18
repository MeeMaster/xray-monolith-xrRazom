#include "stdafx.h"
#include "xrr_world_seed.h"
#include "xrr_world_objects.h"
#include "xrr_mirror_map.h"
#include "xrr_item_se_data.h"
#include "xrr_entity_release.h"
#include "../player/xrr_player_sync.h"
#include "../net/xrr_net_rpc.h"
#include "../net/xrr_net_manager.h"
#include "../core/xrr_buf.h"
#include "../core/xrr_engine_bridge.h"
#include "../ai/xrr_ai_broadcast.h"
#include "Level.h"
#include "xrServer.h"
#include "xrMessages.h"
#include "ai_space.h"
#include "alife_simulator.h"
#include "alife_object_registry.h"
#include "xrServer_Objects_ALife.h"
#include "xrServer_Objects_ALife_Items.h"
#include "xrServer_Objects_ALife_Monsters.h"

static bool owned_by_another_channel(CSE_Abstract* se)
{
    if (smart_cast<CSE_ALifeItem*>(se)) return true;               // world-items channel
    if (smart_cast<CSE_ALifeCreatureAbstract*>(se)) return true;   // mirror channel
    if (smart_cast<CSE_ALifeHelicopter*>(se)) return true;         // heli channel
    if (smart_cast<CSE_ALifeOnlineOfflineGroup*>(se)) return true; // squad channel
    if (xrr_is_sleep_deployable_section(se->s_name.c_str())) return true;  // stash channel owns beds
    if (xrr_is_break_spawn_debris(se)) return true;                // world-object channel owns debris
    return false;
}

bool xrr_is_static_world_seed_se(CSE_Abstract* se)
{
    if (!se || se->ID_Parent != u16(-1)) return false;
    if (se->m_tSpawnID != ALife::_SPAWN_ID(-1)) return false;      // all.spawn content
    CSE_ALifeObject* ao = smart_cast<CSE_ALifeObject*>(se);
    // flCanSave directly, never can_save(): PHSkeleton overrides it with need_save().
    // Cleared, it marks xrRazom's own peer-side mints; zones are exempt because
    // mods spawn them non-saved.
    if (!ao) return false;
    if (!ao->m_flags.test(CSE_ALifeObject::flCanSave) && !smart_cast<CSE_ALifeCustomZone*>(se))
        return false;
    return !owned_by_another_channel(se);
}

// Unlike the seed, all.spawn statics are in scope: a mod can hang se_object
// state on them. Actor and avatars are out: their store is per-machine.
bool xrr_is_world_fixture_se(CSE_Abstract* se)
{
    if (!se || se->ID_Parent != u16(-1)) return false;
    if (se->ID == 0 || xrr_is_player_dummy(u16(se->ID))) return false;
    return !owned_by_another_channel(se);
}

// Destroy debris (GenSpawnReplace) and live split copies (SpawnCopy) carry a
// source_id; a save load clears it, so only unsaved pieces match.
bool xrr_is_break_spawn_debris(CSE_Abstract* se)
{
    CSE_PHSkeleton* phs = smart_cast<CSE_PHSkeleton*>(se);
    return phs && phs->source_id != u16(-1);
}

// Host-side send

// WORLD_FIXTURE sub-actions, by leading u16 sentinel. Both share one reliable
// stream, so a mutation can't overtake its fixture's creation.
static constexpr u16 XRR_SEED_DELTA     = 0xFFFE;
static constexpr u16 XRR_SEED_SE_MUTATE = 0xFFFD;

// Entry: u16 id, u16 spawn_len + Spawn_Write(TRUE), u16 update_len +
// UPDATE_Write, then the flag-gated se_object blob.
static void write_seed_entry(XrrWriter& w, CSE_ALifeDynamicObject* se)
{
    NET_Packet pkt;
    se->Spawn_Write(pkt, TRUE);

    w.w_u16(se->ID);
    w.w_u16(u16(pkt.B.count));
    w.w_raw(pkt.B.data, u16(pkt.B.count));

    pkt.w_begin(M_UPDATE);
    se->UPDATE_Write(pkt);
    w.w_u16(u16(pkt.B.count));
    w.w_raw(pkt.B.data, u16(pkt.B.count));

    xrr_write_se_blob_field(w, xrr_capture_item_se_blob(static_cast<u16>(se->ID)));
}

// Host-side: ids peers already hold, from a cut or an earlier delta.
// Saveable fixtures only: a non-saved one vanishes at the next world rebuild
// with no release hook, and its stale id would suppress the next tenant's delta.
static xr_set<u16> s_host_seeded;

struct SeSentState
{
    u32 crc;
    u32 shape_crc;   // blob minus number magnitudes
    u32 ms;
};
static xr_set<u16>              s_se_dirty;
static xr_map<u16, SeSentState> s_se_last_sent;
static u32                      s_se_last_flush_ms = 0;

// Caps one id at 2 messages/s however hard its mod writes.
static constexpr u32 XRR_SE_FLUSH_MS = 500;

// Heartbeat for a blob that only drifts numerically (the receiver re-derives
// it); a shape change (key/string/bool) ships on the next flush regardless.
static constexpr u32 XRR_SE_ANALOG_MS = 10000;

void xrr_world_seed_forget(u16 id)
{
    s_host_seeded.erase(id);
    // A stale crc would suppress the first mutation of the id's next tenant.
    s_se_dirty.erase(id);
    s_se_last_sent.erase(id);
}

void xrr_world_seed_clear()
{
    s_host_seeded.clear();
    s_se_dirty.clear();
    s_se_last_sent.clear();
}

void xrr_world_seed_note_cut(CSE_ALifeDynamicObject* se)
{
    if (xrr_is_static_world_seed_se(se) && se->m_flags.test(CSE_ALifeObject::flCanSave))
        s_host_seeded.insert(static_cast<u16>(se->ID));
}

void xrr_mark_se_object_dirty(u16 id)
{
    // Storing a received blob goes through se_save_var too.
    if (xrr_se_apply_in_progress()) return;

    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_session_active()) return;

    const CALifeSimulator* alife = ai().get_alife();
    if (!alife) return;
    CSE_Abstract* se = alife->objects().object(id, true);
    if (!se) return;

    if (smart_cast<CSE_ALifeItem*>(se))
    {
        xrr_enqueue_parts_resync(id);
        return;
    }
    if (mgr->is_host() && xrr_is_world_fixture_se(se))
        s_se_dirty.insert(id);
}

void xrr_send_world_seed_delta(CSE_Abstract* se)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_session_active() || !mgr->is_host()) return;

    // Skips the host's own load-time online burst, unrecorded: each peer's cut carries these.
    if (!mgr->has_active_peers()) return;

    CSE_ALifeDynamicObject* dyn = smart_cast<CSE_ALifeDynamicObject*>(se);
    if (!dyn) return;

    // A re-online of a fixture peers already hold, not a new one. An unrecorded
    // zone can't re-online: a restrictor never switches offline.
    if (dyn->m_flags.test(CSE_ALifeObject::flCanSave)
        && !s_host_seeded.insert(static_cast<u16>(dyn->ID)).second) return;

    XrrWriter w;
    w.w_u16(XRR_SEED_DELTA);
    write_seed_entry(w, dyn);
    // A peer not yet cut gets this fixture in its cut.
    mgr->send_rpc_world(XrrMsgType::WORLD_FIXTURE, w.buf);

    Msg("[xrRazom][worldseed] delta -> peers: id=%u sec=%s (%u bytes)",
        u32(dyn->ID), dyn->s_name.c_str(), u32(w.buf.size()));
}

// Peer side

namespace
{
    // Blobs stored once xrr_se_data_ready(): a build's item m_data riders, and a
    // delta's blob that landed before the storage manager was up.
    struct PendingBlob { u16 id; xr_vector<u8> blob; };
    xr_vector<PendingBlob> s_pending_blobs;

    // Fixture deltas wait here until the world has settled (a light whose CObject
    // is born before that stays dark all session) and their id is free of a
    // local squatter. Past the deadline the id genuinely belongs to someone else.
    struct PendingDelta { u16 id; xr_vector<u8> bytes; u32 first_frame; bool squatter_released; };
    xr_vector<PendingDelta> s_pending_deltas;
    u32 s_postload_frames = 0;
    constexpr u32 XRR_SEED_SETTLE_FRAMES = 120;   // ~2 s past precache
    constexpr u32 XRR_SEED_RETRY_FRAMES  = 3000;

    // Every received mutation waits here for its fixture; newest blob per id wins.
    struct PendingMutation { u16 id; shared_str section; xr_vector<u8> blob; u32 first_frame; };
    xr_vector<PendingMutation> s_pending_mutations;

    void queue_se_mutation(u16 id, const shared_str& section, xr_vector<u8>&& blob)
    {
        for (PendingMutation& pm : s_pending_mutations)
        {
            if (pm.id != id) continue;
            pm.section = section;
            pm.blob    = std::move(blob);
            return;
        }
        PendingMutation pm;
        pm.id          = id;
        pm.section     = section;
        pm.blob        = std::move(blob);
        pm.first_frame = 0;
        s_pending_mutations.push_back(std::move(pm));
    }

    void store_blob(u16 id, xr_vector<u8>&& blob)
    {
        if (blob.empty()) return;
        if (!xrr_se_data_ready())
        {
            s_pending_blobs.push_back({ id, std::move(blob) });
            return;
        }
        XrrReader br(blob.data(), blob.size());
        xrr_read_item_se_data(br, id);
    }

    enum class DeltaResult { Done, Wait };

    // Every field, blob included, is read before any return.
    DeltaResult apply_delta(const xr_vector<u8>& bytes, bool& squatter_released)
    {
        const CALifeSimulator* alife_c = ai().get_alife();
        xrServer* srv = g_pGameLevel ? Level().Server : nullptr;
        if (!alife_c || !srv) return DeltaResult::Wait;
        CALifeSimulator* alife = const_cast<CALifeSimulator*>(alife_c);

        XrrReader rd(bytes.data(), bytes.size());
        const u16 id        = rd.r_u16();
        const u16 spawn_len = rd.r_u16();
        XrrStrView spawn    = rd.r_str_raw(spawn_len);
        const u16 upd_len   = rd.r_u16();
        XrrStrView upd      = rd.r_str_raw(upd_len);
        xr_vector<u8> blob;
        const bool blob_ok  = xrr_read_se_blob_field(rd, blob);

        NET_Packet pkt;
        if (!rd.good() || !blob_ok || !spawn_len
            || spawn_len > sizeof(pkt.B.data) || upd_len > sizeof(pkt.B.data))
        {
            Msg("![xrRazom][worldseed] delta id=%u malformed — dropped", u32(id));
            return DeltaResult::Done;
        }
        pkt.B.count = spawn_len;
        std::memcpy(pkt.B.data, spawn.ptr, spawn_len);
        u16 pkt_id;
        pkt.r_begin(pkt_id);
        if (pkt_id != M_SPAWN) return DeltaResult::Done;
        string128 section;
        pkt.r_stringZ(section);

        // Already present with this section: the host's blob still lands.
        if (CSE_Abstract* existing = alife_c->objects().object(id, true))
        {
            if (0 == xr_strcmp(existing->s_name.c_str(), section))
            {
                store_blob(id, std::move(blob));
                return DeltaResult::Done;
            }
            // An online squatter frees its id a destroy round later; one the peer must
            // keep drops the delta.
            if (!squatter_released)
            {
                if (!xrr_release_squatter(id, section, "worldseed")) return DeltaResult::Done;
                squatter_released = true;
            }
            return DeltaResult::Wait;
        }

        // Probe first: PerformIDgen on a taken id asserts.
        if (xrr_adopt_host_id(id, section) == u16(-1)) return DeltaResult::Wait;

        CSE_Abstract* se = F_entity_Create(section);
        CSE_ALifeDynamicObject* dyn = smart_cast<CSE_ALifeDynamicObject*>(se);
        if (!dyn)
        {
            Msg("![xrRazom][worldseed] can't create entity '%s' (id=%u)", section, u32(id));
            if (se) F_entity_Destroy(se);
            return DeltaResult::Done;
        }
        dyn->Spawn_Read(pkt);

        NET_Packet upkt;
        upkt.B.count = upd_len;
        std::memcpy(upkt.B.data, upd.ptr, upd_len);
        u16 upkt_id;
        upkt.r_begin(upkt_id);
        if (upkt_id != M_UPDATE)
        {
            F_entity_Destroy(se);
            return DeltaResult::Done;
        }
        dyn->UPDATE_Read(upkt);

        srv->PerformIDgen(id);   // safe: probed free above, same tick, nothing allocates between
        alife->register_object(dyn, true);
        dyn->m_bALifeControl = true;

        // Blob after registration: se_save_var resolves alife_object(id).
        store_blob(id, std::move(blob));
        if (!dyn->m_bOnline)
            alife->add_online(dyn, true);

        Msg("[xrRazom][worldseed] delta applied: id=%u sec=%s", u32(id), section);
        return DeltaResult::Done;
    }

    void drain_pending_deltas()
    {
        if (s_pending_deltas.empty() || s_postload_frames <= XRR_SEED_SETTLE_FRAMES) return;

        const u32 now = Device.dwFrame;
        auto w = s_pending_deltas.begin();
        for (auto d = s_pending_deltas.begin(); d != s_pending_deltas.end(); ++d)
        {
            if (apply_delta(d->bytes, d->squatter_released) == DeltaResult::Done) continue;
            if (!d->first_frame) d->first_frame = now;
            if (now - d->first_frame > XRR_SEED_RETRY_FRAMES)
            {
                Msg("![xrRazom][worldseed] delta gave up: id=%u still held after %u frames",
                    u32(d->id), XRR_SEED_RETRY_FRAMES);
                continue;
            }
            if (w != d) *w = std::move(*d);
            ++w;
        }
        s_pending_deltas.erase(w, s_pending_deltas.end());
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
            // se_save_var silently no-ops on a fixture released since the apply.
            if (!alife->objects().object(pb.id, true)) { ++orphan; continue; }
            XrrReader br(pb.blob.data(), pb.blob.size());
            xrr_read_item_se_data(br, pb.id);
            ++stored;
        }

        Msg("[xrRazom][worldseed] deferred blobs flushed: %u stored, %u orphaned",
            stored, orphan);
        s_pending_blobs.clear();
    }

    void drain_pending_mutations()
    {
        if (s_pending_mutations.empty()) return;
        // Gates the whole pass so the deadline below only ever counts time spent
        // waiting for the fixture itself.
        if (!g_pGameLevel || !xrr_se_data_ready()) return;
        const CALifeSimulator* alife = ai().get_alife();
        if (!alife) return;

        const u32 now = Device.dwFrame;
        auto w = s_pending_mutations.begin();
        for (auto m = s_pending_mutations.begin(); m != s_pending_mutations.end(); ++m)
        {
            // Section fingerprint: never land on the next tenant of a recycled id.
            CSE_Abstract* se = alife->objects().object(m->id, true);
            if (se && 0 == xr_strcmp(se->s_name.c_str(), m->section.c_str()))
            {
                XrrReader br(m->blob.data(), m->blob.size());
                xrr_apply_se_blob_replace(br, m->id);
                Msg("[xrRazom][sestore] mutate applied: id=%u sec=%s",
                    u32(m->id), m->section.c_str());
                continue;
            }

            if (!m->first_frame) m->first_frame = now;
            if (now - m->first_frame > XRR_SEED_RETRY_FRAMES)
            {
                Msg("![xrRazom][sestore] mutation gave up: id=%u sec=%s never arrived",
                    u32(m->id), m->section.c_str());
                continue;
            }
            if (w != m) *w = std::move(*m);
            ++w;
        }
        s_pending_mutations.erase(w, s_pending_mutations.end());
    }

    // Host: coalesced broadcast of the se_save_var dirty set.
    void flush_se_mutations()
    {
        if (s_se_dirty.empty()) return;

        XrrNetManager* mgr = XrrNetManager::get();
        if (!mgr || !mgr->is_session_active() || !mgr->is_host()) { s_se_dirty.clear(); return; }
        // Nobody listening: each later peer's cut carries current state.
        if (!mgr->has_active_peers()) { s_se_dirty.clear(); return; }

        const u32 now = Device.dwTimeGlobal;
        if (now - s_se_last_flush_ms < XRR_SE_FLUSH_MS) return;
        s_se_last_flush_ms = now;

        const CALifeSimulator* alife = ai().get_alife();
        if (!alife) { s_se_dirty.clear(); return; }

        // Cleared up front so a failed send's re-armed ids wait for the next flush.
        xr_vector<u16> dirty;
        dirty.assign(s_se_dirty.begin(), s_se_dirty.end());
        s_se_dirty.clear();

        XrrWriter              body;
        xr_vector<u16>         staged_ids;
        xr_vector<SeSentState> staged_state;

        // crcs commit only on a successful send: the channel is edge-triggered, and
        // a write-once mod never writes again to recover a dropped state.
        auto emit = [&]()
        {
            if (staged_ids.empty()) return;

            XrrWriter w;
            w.w_u16(XRR_SEED_SE_MUTATE);
            w.w_u16(u16(staged_ids.size()));
            w.buf.insert(w.buf.end(), body.buf.begin(), body.buf.end());
            // A peer not yet cut gets the current blobs in its cut.
            const bool sent = mgr->send_rpc_world(XrrMsgType::WORLD_FIXTURE, w.buf);

            if (sent)
            {
                for (size_t i = 0; i < staged_ids.size(); ++i)
                    s_se_last_sent[staged_ids[i]] = staged_state[i];
                Msg("[xrRazom][sestore] mutate -> peers: %u ids (%u bytes)",
                    u32(staged_ids.size()), u32(w.buf.size()));
            }
            else
            {
                for (u16 id : staged_ids)
                    s_se_dirty.insert(id);
                Msg("![xrRazom][sestore] mutate send failed: %u ids re-armed for the next flush",
                    u32(staged_ids.size()));
            }

            staged_ids.clear();
            staged_state.clear();
            body.buf.clear();
        };

        for (u16 id : dirty)
        {
            CSE_Abstract* se = alife->objects().object(id, true);
            if (!se) continue;                          // gone — the release voice already spoke
            if (!xrr_is_world_fixture_se(se)) continue;

            // A saveable fixture peers don't hold yet carries its blob in the creation
            // delta or its cut; a mutation now would only wait for it and expire.
            if (xrr_is_static_world_seed_se(se) && !s_host_seeded.count(id)
                && smart_cast<CSE_ALifeObject*>(se)->m_flags.test(CSE_ALifeObject::flCanSave))
                continue;

            xr_vector<u8> blob = xrr_capture_item_se_blob(id);
            const u32 crc = blob.empty() ? 0 : crc32(blob.data(), u32(blob.size()));
            auto it = s_se_last_sent.find(id);
            if (it != s_se_last_sent.end() && it->second.crc == crc) continue;

            const u32 shape_crc = xrr_se_blob_shape_crc(blob);
            if (it != s_se_last_sent.end() && it->second.shape_crc == shape_crc
                && now - it->second.ms < XRR_SE_ANALOG_MS)
            {
                // Re-arm, not drop: the set clears per flush.
                s_se_dirty.insert(id);
                continue;
            }

            // Flush before the write so one oversized entry still ships whole.
            if (body.buf.size() > XRR_BULK_CHUNK_BYTES - 256)
                emit();

            staged_ids.push_back(id);
            staged_state.push_back({ crc, shape_crc, now });
            body.w_u16(id);
            body.w_str(se->s_name.c_str());
            xrr_write_se_blob_field(body, blob);
        }
        emit();
    }
}

void xrr::worldseed::peer_handle_fixture(XrrReader& rd)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || mgr->is_host()) return;

    const u16 lead = rd.r_u16();
    if (!rd.good()) return;

    if (lead == XRR_SEED_DELTA)
    {
        PendingDelta pd;
        pd.id = rd.end - rd.p >= 2 ? u16(rd.p[0] | (rd.p[1] << 8)) : u16(-1);
        pd.bytes.assign(rd.p, rd.end);
        pd.first_frame = 0;
        pd.squatter_released = false;
        s_pending_deltas.push_back(std::move(pd));
        return;
    }
    if (lead == XRR_SEED_SE_MUTATE)
    {
        const u16 n = rd.r_u16();
        u16 taken = 0;
        bool truncated = false;
        for (u16 i = 0; i < n && rd.good(); ++i)
        {
            // Read every field before any reject, or the rest of the batch desyncs.
            const u16  id  = rd.r_u16();
            XrrStrView sec = rd.r_str();
            xr_vector<u8> blob;
            const bool blob_ok = xrr_read_se_blob_field(rd, blob);
            if (!rd.good() || !blob_ok) { truncated = true; break; }

            string128 secbuf;
            xrr_copy_strview(secbuf, sec);
            // Never applied here: a single apply site keeps a newer batch from
            // overtaking an older one the queue still holds.
            queue_se_mutation(id, shared_str(secbuf), std::move(blob));
            ++taken;
        }
        if (truncated)
            Msg("![xrRazom][sestore] mutate batch TRUNCATED: %u/%u entries read, "
                "%u dropped — sender and receiver disagree on the entry format",
                u32(taken), u32(n), u32(n - taken));
        Msg("[xrRazom][sestore] mutate rx: %u ids (%u pending)",
            u32(taken), u32(s_pending_mutations.size()));
        return;
    }
    Msg("![xrRazom][worldseed] rx: unknown sub-action 0x%04X — dropped", u32(lead));
}

void xrr::worldseed::defer_blob(u16 id, xr_vector<u8>&& blob)
{
    s_pending_blobs.push_back({ id, std::move(blob) });
}

void xrr::worldseed::peer_drop_pending()
{
    if (!s_pending_blobs.empty())
        Msg("[xrRazom][worldseed] dropping %u pending blobs", u32(s_pending_blobs.size()));
    s_pending_blobs.clear();

    if (!s_pending_deltas.empty())
        Msg("[xrRazom][worldseed] dropping %u pending deltas", u32(s_pending_deltas.size()));
    s_pending_deltas.clear();

    if (!s_pending_mutations.empty())
        Msg("[xrRazom][sestore] dropping %u pending mutations", u32(s_pending_mutations.size()));
    s_pending_mutations.clear();
    s_postload_frames = 0;
}

void xrr::worldseed::forget_pending_delta(u16 id)
{
    for (auto it = s_pending_deltas.begin(); it != s_pending_deltas.end(); ++it)
    {
        if (it->id != id) continue;
        Msg("[xrRazom][worldseed] delta dropped: id=%u released by host before it landed", u32(id));
        s_pending_deltas.erase(it);
        return;
    }
}

void xrr::worldseed::forget_pending_mutation(u16 id)
{
    for (auto it = s_pending_mutations.begin(); it != s_pending_mutations.end(); ++it)
    {
        if (it->id != id) continue;
        Msg("[xrRazom][sestore] mutation dropped: id=%u released by host before it landed", u32(id));
        s_pending_mutations.erase(it);
        return;
    }
}

void xrr::worldseed::tick()
{
    if (g_pGameLevel && Device.dwPrecacheFrame == 0)
        ++s_postload_frames;
    else
        s_postload_frames = 0;

    // Deltas first, so a fixture landing this tick gets its blob flushed and its
    // queued mutation applied the same tick.
    drain_pending_deltas();
    flush_pending_blobs();
    drain_pending_mutations();

    flush_se_mutations();
}
