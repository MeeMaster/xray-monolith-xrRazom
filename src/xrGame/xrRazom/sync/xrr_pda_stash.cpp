#include "stdafx.h"
#include "pch_script.h"
#include "xrr_pda_sync.h"
#include "xrr_pda_detail.h"
#include "xrr_news_i18n.h"
#include "../core/xrr_section_placement.h"   // the stash entry's section+placement
#include "xrr_container_sync.h"
#include "xrr_entity_release.h"
#include "xrr_mirror_map.h"   // xrr_adopt_host_id
#include "xrr_join_chunk.h"   // JoinBulkChunker (XRR_BULK_CHUNK_BYTES flush)
#include "../net/xrr_net_manager.h"
#include "../net/xrr_net_rpc.h"
#include "../core/xrr_buf.h"
#include "xrr_pstor_serialize.h"
#include "Level.h"
#include "map_manager.h"
#include "map_location.h"
#include "ai_space.h"
#include "script_engine.h"
#include "alife_simulator.h"
#include "alife_object_registry.h"
#include "xrServer_Objects_ALife.h"          // CSE_ALifeInventoryBox, CSE_ALifeObject::flCanSave
#include "xrServer_Objects_ALife_Monsters.h"
#include <cstring>
#include <unordered_map>
#include <unordered_set>
#include <string>

namespace XrrPdaSync
{
namespace
{
    constexpr const char* TREASURE_SPOTS[] = {
        "treasure",
        "treasure_unique",
        "treasure_searched",
        "treasure_all",
        "treasure_all_opened",
        // Deployed tents / sleeping bags. This channel materializes them by
        // position, so a bed far from the other player still appears. Excluded
        // from world-object sync (xrr_is_world_object_se) to avoid a double-spawn.
        "ui_pda2_actor_sleep_location",
    };

    // ui_pda2_actor_sleep_location covers both our deployed beds and ~14 vanilla
    // static sleep zones. Only beds may sync: a static zone already exists on
    // both sides, and syncing it stamps a duplicate marker on a phantom anchor.
    bool is_bed_section(pcstr sec)
    {
        return sec && (0 == std::strcmp(sec, "ph_sleepbag")
                    || 0 == std::strcmp(sec, "ph_tent"));
    }

    // True when `spot` is the sleep-location type but `id` is NOT a deployed bed
    // (i.e. a static sleep zone). Such (spot,id) pairs stay out of the stash sync.
    bool sleep_spot_on_nonbed(pcstr spot, u16 id)
    {
        if (!spot || 0 != std::strcmp(spot, "ui_pda2_actor_sleep_location"))
            return false;
        const CALifeSimulator* alife = ai().get_alife();
        CSE_Abstract* se = alife ? alife->objects().object(id, true) : nullptr;
        return !(se && is_bed_section(se->s_name.c_str()));
    }

    struct StashMeta
    {
        std::string section;
        Fvector pos { 0.f, 0.f, 0.f };
        u32   lvid = 0;
        u16   gvid = 0;
        // Locale-ref parts (xrr_news_i18n): raw ID hints stay IDs, composed
        // hints decompile against the translation journal, everything else is
        // literal fallback — the peer rebuilds the label in its own locale.
        xr_vector<XrrNewsPart> hint_parts;
    };
    std::unordered_map<u32, std::unordered_map<std::string, StashMeta>> s_host_known;
    bool s_host_scanned = false;

    std::unordered_map<u32, std::unordered_map<std::string, u16>> s_tracked;
    // Anchors THIS peer initiated the removal of. stash_peer_removed erases the
    // s_tracked entry, so apply_remove needs this to still tear the box down.
    std::unordered_set<u32> s_pending_removal;

    // The display name lives on the host's CMapLocation hint — the only source
    // that always matches, since the Lua call that set it may have passed no
    // text. GetHintRaw, NOT GetHint: raw keeps string-ID hints as IDs, which the
    // peer translates natively at display time.
    std::string read_live_spot_hint_raw(u16 id, pcstr spot)
    {
        if (!spot || !*spot) return std::string();
        const shared_str spot_ss(spot);
        if (CMapLocation* ml = Level().MapManager().GetMapLocation(spot_ss, id))
            if (LPCSTR h = ml->GetHintRaw())
                return std::string(h);
        return std::string();
    }

    // Decompile a stash hint into locale-ref parts. seam_hint is what the Lua
    // add passed (composed moments ago — the translation journal is fresh);
    // when empty, fall back to the raw live hint off the map location.
    void capture_hint_parts(u16 id, pcstr spot, pcstr seam_hint,
                            xr_vector<XrrNewsPart>& out)
    {
        std::string src = (seam_hint && *seam_hint) ? seam_hint
                                                    : read_live_spot_hint_raw(id, spot);
        XrrNewsI18n::decompile(src.c_str(), out);
    }

    // Pin a stash spot to a real local box. A level-static treasure already
    // exists at the same all.spawn id — identity-link it, section-guarded so a
    // coincidental object at that id is not grabbed. A player-deployed stash /
    // tent / sleepbag exists only host-side and is materialized here.
    u16 resolve_or_spawn_stash_anchor(u32 host_id, pcstr section,
                                      float x, float y, float z,
                                      u32 lvid, u16 gvid, bool& spawned_fresh)
    {
        spawned_fresh = false;
        const CALifeSimulator* alife_ro = ai().get_alife();
        if (!alife_ro) return u16(-1);

        // Identity-link an existing matching box (static world treasure).
        if (CSE_Abstract* ex = alife_ro->objects().object(static_cast<u16>(host_id), true))
        {
            if (section && *section
                && xr_strcmp(ex->s_name.c_str(), section) == 0
                && smart_cast<CSE_ALifeInventoryBox*>(ex))
                return static_cast<u16>(host_id);
        }

        if (!section || !*section) return u16(-1);

        // Spawn OFFLINE at the host's id — the peer's a-life onlines it by
        // proximity. Never identity-less: an anchor at a divergent id poisons
        // every id-keyed sync naming it. Refused instead; the next join re-resolves.
        CALifeSimulator* alife = const_cast<CALifeSimulator*>(alife_ro);
        Fvector pos; pos.set(x, y, z);
        const u16 adopt = xrr_adopt_host_id(host_id, section);
        if (adopt == u16(-1))
        {
            Msg("![xrRazom][PDA] stash box host=%u sec=%s — id taken locally, anchor refused",
                host_id, section);
            return u16(-1);
        }
        CSE_Abstract* se = alife->spawn_item(section, pos, lvid, gvid, u16(-1), true, adopt);
        if (!se)
        {
            Msg("![xrRazom][PDA] stash box spawn failed host=%u sec=%s", host_id, section);
            return u16(-1);
        }
        // Host-authoritative: never serialize into the peer's save — re-replicated
        // from the host on every join (matches mirror/proxy flCanSave handling;
        // flCanSave excludes the box AND its child item subtree from save).
        if (auto* ao = smart_cast<CSE_ALifeObject*>(se))
            ao->m_flags.set(CSE_ALifeObject::flCanSave, FALSE);

        spawned_fresh = true;
        Msg("[xrRazom][PDA] stash box materialized id=%u sec=%s", host_id, section);
        return static_cast<u16>(se->ID);
    }

    // flCanSave doubles as the "we materialized this box" record: deployables
    // get FALSE, an identity-linked static world box keeps the engine default.
    // Destroying a static one cascades GE_DESTROY over every child and overflows
    // M_EVENT_PACK — a crash, so a remove must only drop its marker.
    bool peer_owned_anchor(u16 id)
    {
        const CALifeSimulator* alife = ai().get_alife();
        CSE_Abstract* se = alife ? alife->objects().object(id, true) : nullptr;
        CSE_ALifeObject* ao = smart_cast<CSE_ALifeObject*>(se);
        return ao && !ao->m_flags.test(CSE_ALifeObject::flCanSave);
    }

    // ── Apply helpers ───────────────────────────────────────────────────────

    void apply_add(u32 host_id, pcstr spot, pcstr section,
                   float x, float y, float z, u32 lvid, u16 gvid, pcstr hint)
    {
        if (!spot || !*spot) return;

        const shared_str spot_ss(spot);

        auto& slots = s_tracked[host_id];
        auto existing = slots.find(spot);
        if (existing != slots.end())
        {
            // The anchor existing is not enough: a static box keeps its all.spawn
            // id across a world reload, so a stale entry still resolves while its
            // map location died. The spot must still be placed for dedupe to hold.
            CSE_Abstract* anchor_se = ai().get_alife()
                ? ai().alife().objects().object(existing->second, true)
                : nullptr;
            if (anchor_se && Level().MapManager().HasMapLocation(spot_ss, existing->second))
            {
                // The only branch that can swallow an add with a stale anchor —
                // the logged section exposes a recycled id (it won't be a box).
                Msg("[xrRazom][PDA] apply_stash_add: dedupe host=%u spot=%s anchor=%u sec=%s",
                    host_id, spot, existing->second, anchor_se->s_name.c_str());
                return;
            }
        }

        bool spawned_fresh = false;
        const u16 anchor_id = resolve_or_spawn_stash_anchor(host_id, section, x, y, z, lvid, gvid, spawned_fresh);
        if (anchor_id == u16(-1))
        {
            Msg("[xrRazom][PDA] apply_stash_add: unresolved host=%u section=%s", host_id, section ? section : "");
            return;
        }

        if (!Level().MapManager().HasMapLocation(spot_ss, anchor_id))
        {
            pcstr label = (hint && *hint) ? hint : "";
            if (!label[0])
            {
                if (ai().get_alife())
                    if (CSE_Abstract* se = ai().alife().objects().object(anchor_id, true))
                        label = se->s_name.c_str();
            }
            RemoteApplyScope scope;
            CMapLocation* ml = Level().MapManager().AddMapLocation(spot_ss, anchor_id);
            if (ml)
            {
                // A materialized box is flCanSave=FALSE, so its spot must not
                // persist either or a reload dangles a marker on a dead box.
                // An identity-linked static box keeps its spot serializable.
                ml->SetSerializable(!spawned_fresh);
                ml->SetHint(label);
            }
            Msg("[xrRazom][PDA] apply_stash_add: placed host=%u anchor=%u spot=%s label=%s",
                host_id, anchor_id, spot, label);
        }
        else
        {
            // Idempotent re-add. Logged so a bulk entry with no apply line at all
            // reads unambiguously as "never processed".
            Msg("[xrRazom][PDA] apply_stash_add: refresh host=%u anchor=%u spot=%s fresh=%d",
                host_id, anchor_id, spot, spawned_fresh ? 1 : 0);
        }
        slots[spot] = anchor_id;
    }

    void apply_remove(u32 host_id, pcstr spot, pcstr item_section)
    {
        if (!spot || !*spot) return;

        auto it = s_tracked.find(host_id);
        if (it != s_tracked.end())
        {
            auto sit = it->second.find(spot);
            if (sit != it->second.end())
            {
                const u16 anchor_id = sit->second;
                const shared_str spot_ss(spot);
                if (Level().MapManager().HasMapLocation(spot_ss, anchor_id))
                {
                    RemoteApplyScope scope;
                    Level().MapManager().RemoveMapLocation(spot_ss, anchor_id);
                }
                const bool is_deployed = peer_owned_anchor(anchor_id);
                // xrr_release_entity, not xrr_destroy_client_object: deployed
                // stash boxes spawn OFFLINE, and force_destroy no-ops without a
                // live CObject — leaking the CSE, which onlines a ghost box later.
                if (is_deployed)
                    xrr_release_entity(anchor_id);
                Msg("[xrRazom][PDA] apply_stash_remove: %s host=%u anchor=%u spot=%s",
                    is_deployed ? "removed+released" : "marker removed (box kept)",
                    host_id, anchor_id, spot);
                it->second.erase(sit);
                if (it->second.empty()) s_tracked.erase(it);
            }
        }

        // Initiating peer: stash_peer_removed already erased its s_tracked entry,
        // so the loop above could not destroy the box.
        auto pit = s_pending_removal.find(host_id);
        if (pit != s_pending_removal.end())
        {
            const u16 anchor = static_cast<u16>(host_id);
            s_pending_removal.erase(pit);

            if (peer_owned_anchor(anchor))
            {
                xrr_release_entity(anchor);   // offline-safe (see apply loop above)
                Msg("[xrRazom][PDA] apply_stash_remove: initiator destroyed id=%u spot=%s",
                    host_id, spot);
            }

            // item_section is the backpack the host handed back for THIS peer's
            // own teardown — only the initiator gets it.
            if (item_section && *item_section)
            {
                luabind::functor<void> fn;
                if (ai().script_engine().functor("xrr_give_actor_item", fn))
                {
                    fn(item_section);
                    Msg("[xrRazom][PDA] stash backpack returned: section=%s", item_section);
                }
            }
        }
    }

    void host_discovery_sweep()
    {
        if (s_host_scanned) return;
        s_host_scanned = true;
        if (!ai().get_alife()) return;

        // Walk Locations() once instead of probing HasMapLocation per
        // (object x spot type): same hit set, O(locations) instead of a
        // multi-second freeze on a mature save at first join.
        xr_vector<shared_str> spot_ss;
        for (const char* spot : TREASURE_SPOTS)
            spot_ss.emplace_back(spot);
        const shared_str sleep_spot_ss("ui_pda2_actor_sleep_location");

        u32 found = 0;
        for (const SLocationKey& lk : Level().MapManager().Locations())
        {
            bool is_treasure = false;
            for (const shared_str& ss : spot_ss)
                if (ss == lk.spot_type) { is_treasure = true; break; }
            if (!is_treasure) continue;

            const u16 id = lk.object_id;
            CSE_ALifeDynamicObject* se = ai().alife().objects().object(id, true);
            if (!se) continue;

            // Skip vanilla static sleep zones — only deployed beds sync.
            if (lk.spot_type == sleep_spot_ss && !is_bed_section(se->s_name.c_str()))
                continue;

            pcstr spot = lk.spot_type.c_str();
            auto& slots = s_host_known[static_cast<u32>(id)];
            if (slots.count(spot)) continue;

            StashMeta meta;
            meta.section = se->s_name.c_str();
            meta.pos = se->o_Position;
            meta.lvid = se->m_tNodeID;
            meta.gvid = se->m_tGraphID;
            // Raw live hint: ID hints localize on the peer; text
            // composed before the journal existed stays literal.
            capture_hint_parts(id, spot, nullptr, meta.hint_parts);
            slots.emplace(spot, std::move(meta));
            ++found;
        }
        if (found > 0)
            Msg("[xrRazom][PDA] stash discovery sweep: backfilled %u entries", found);
    }
}

// ── Public API (declared in xrr_pda_sync.h) ─────────────────────────────────

bool is_stash_spot(pcstr spot_type)
{
    if (!spot_type) return false;
    for (const char* s : TREASURE_SPOTS)
        if (std::strcmp(s, spot_type) == 0) return true;
    return false;
}

void recv_delta_stash_add(u32 host_id, pcstr spot, pcstr section,
                          float x, float y, float z, u32 lvid, u16 gvid, pcstr hint)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || mgr->is_host()) return;
    apply_add(host_id, spot, section, x, y, z, lvid, gvid, hint);
}

void recv_delta_stash_remove(u32 host_id, pcstr spot, pcstr item_section)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr) return;

    if (mgr->is_host())
    {
        const u16 uid = static_cast<u16>(host_id);
        const shared_str spot_ss(spot);

        xr_string bp_section;
        {
            luabind::functor<pcstr> fn;
            if (ai().script_engine().functor("xrr_on_stash_cleaned", fn))
            {
                pcstr s = fn(host_id);
                if (s && *s) bp_section = s;
            }
        }

        if (Level().MapManager().HasMapLocation(spot_ss, uid))
        {
            RemoteApplyScope scope;
            Level().MapManager().RemoveMapLocation(spot_ss, uid);
        }
        // Only destroy player-deployed stashes (backpack/tent). World stash
        // boxes are permanent level objects and must not be destroyed.
        if (!bp_section.empty())
            xrr_release_entity(uid);   // offline-safe (deployed box may be out of the host's bubble)

        auto it = s_host_known.find(host_id);
        if (it != s_host_known.end())
        {
            it->second.erase(spot);
            if (it->second.empty()) s_host_known.erase(it);
        }

        send_stash_remove(host_id, spot,
            bp_section.empty() ? nullptr : bp_section.c_str());

        Msg("[xrRazom][PDA] host: peer removed stash host_id=%u spot=%s item=%s",
            host_id, spot, bp_section.c_str());
        return;
    }
    apply_remove(host_id, spot, item_section);
}

void recv_join_stash_spot(u32 host_id, pcstr spot, pcstr section,
                          float x, float y, float z, u32 lvid, u16 gvid, pcstr hint)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || mgr->is_host()) return;
    apply_add(host_id, spot, section, x, y, z, lvid, gvid, hint);
}

void invalidate_stale_stash_anchors()
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || mgr->is_host()) return;
    for (auto it = s_tracked.begin(); it != s_tracked.end(); )
    {
        for (auto sit = it->second.begin(); sit != it->second.end(); )
        {
            if (!ai().get_alife() || !ai().alife().objects().object(sit->second, true))
            {
                // Case-3 diagnostics: pair with the later apply_stash_add line —
                // a "pruned" with no matching re-add afterwards is the lost stash.
                Msg("[xrRazom][PDA] stash anchor pruned: host=%u spot=%s anchor=%u",
                    it->first, sit->first.c_str(), sit->second);
                sit = it->second.erase(sit);
            }
            else
                ++sit;
        }
        if (it->second.empty())
            it = s_tracked.erase(it);
        else
            ++it;
    }
}

bool is_stash_anchor(u16 id)
{
    auto it = s_tracked.find(id);
    return it != s_tracked.end() && !it->second.empty();
}

void emit_stash_join_bulk(HSteamNetConnection conn, u64 netid)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host()) return;
    host_discovery_sweep();

    JoinBulkChunker c(conn, XrrMsgType::JOIN_STASH_SPOTS);
    for (const auto& kv : s_host_known)
    {
        const u32 host_id = kv.first;
        for (const auto& sv : kv.second)
        {
            const StashMeta& meta = sv.second;
            c.next_entry();
            c.w.w_u32(host_id);
            c.w.w_str(sv.first.c_str());
            XrrSectionPlacement place;
            place.section = XrrStrView{ meta.section.c_str(),
                                        u16(meta.section.size()) };
            place.pos  = meta.pos;
            place.lvid = meta.lvid;
            place.gvid = meta.gvid;
            place.write(c.w);
            XrrNewsI18n::write_parts(c.w, meta.hint_parts);
        }
    }

    const u32 total = c.finish();
    Msg("[xrRazom][PDA] SyncJoinStashSpots: %u stashes (%u chunks) -> peer %llu",
        total, c.chunks(), netid);
}

// ── Detail hooks (called by coordinator) ────────────────────────────────────

namespace detail
{
    void stash_clear()
    {
        s_host_known.clear();
        s_host_scanned = false;
        s_tracked.clear();
        s_pending_removal.clear();
    }

    void stash_host_added(u16 id, pcstr spot_type, pcstr hint)
    {
        // Static safe-house sleep zones share the sleep-location spot type but are
        // not deployed beds — keep them out of the stash channel (see is_bed_section).
        if (sleep_spot_on_nonbed(spot_type, id)) return;

        const u32 uid = static_cast<u32>(id);
        auto& slots = s_host_known[uid];
        if (slots.count(spot_type)) return;

        CSE_ALifeDynamicObject* se = nullptr;
        if (ai().get_alife())
            if (CSE_Abstract* abs = ai().alife().objects().object(id, true))
                se = smart_cast<CSE_ALifeDynamicObject*>(abs);

        StashMeta meta;
        if (se)
        {
            meta.section = se->s_name.c_str();
            meta.pos = se->o_Position;
            meta.lvid = se->m_tNodeID;
            meta.gvid = se->m_tGraphID;
        }
        // Quest stashes re-use an already-named spot and pass no text —
        // capture_hint_parts falls back to the raw live hint in that case.
        capture_hint_parts(id, spot_type, hint, meta.hint_parts);

        send_stash_add(uid, spot_type, meta.section.c_str(),
                       meta.pos.x, meta.pos.y, meta.pos.z, meta.lvid, meta.gvid,
                       meta.hint_parts);
        slots.emplace(spot_type, std::move(meta));
    }

    void stash_host_removed(u16 id, pcstr spot_type)
    {
        const u32 uid = static_cast<u32>(id);
        auto it = s_host_known.find(uid);
        if (it == s_host_known.end()) return;
        if (it->second.erase(spot_type) > 0)
            send_stash_remove(uid, spot_type);
        if (it->second.empty()) s_host_known.erase(it);
    }

    void stash_peer_removed(u16 id, pcstr spot_type)
    {
        if (!is_stash_anchor(id)) return;   // untracked prop — not ours to forward

        s_pending_removal.insert(id);
        send_peer_stash_remove(id, spot_type);

        auto it = s_tracked.find(id);
        it->second.erase(spot_type);
        if (it->second.empty()) s_tracked.erase(it);
        Msg("[xrRazom][PDA] peer: stash removed id=%u spot=%s", id, spot_type);
    }
}

}  // namespace XrrPdaSync
