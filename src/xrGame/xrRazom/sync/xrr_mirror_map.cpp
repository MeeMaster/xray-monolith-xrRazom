#include "stdafx.h"
#include "pch_script.h"
#include "xrr_mirror_map.h"
#include "xrr_grenade_link.h"            // the one surviving by-design translation
#include "ai_space.h"
#include "alife_simulator.h"
#include "alife_object_registry.h"
#include "xrServer_Objects_ALife.h"
#include "Level.h"
#include "xrServer.h"                    // xrr_id_is_free probe (Wave 1 adopt)
#include "xrr_entity_release.h"          // xrr_server_entity (occupant diagnosis)
#include "../core/xrr_id_space.h"        // peer_pool_holds (occupant diagnosis)
#include "../core/xrr_engine_bridge.h"  // xrr_is_peer_session
#include "../../xrEngine/xr_object_list.h"

static xr_map<u32, u16> s_host_to_local;
static xr_map<u16, u32> s_local_to_host;

// ── XRR_DIAG — TEMPORARY (Stage 3, box-2011 CTD) ────────────────────────────
// See xrr_mirror_map.h. Ids the peer released this world-entry, with the time
// and whether the client object was still live (an ONLINE release frees the id
// server-side NOW and destroys the client object a frame later — so the adopt
// probe below can succeed on an id whose destroy is still in flight).
namespace {
    struct DiagReleased { u32 when_ms; bool was_online; };
    xr_map<u16, DiagReleased> s_diag_released;

    // Wave 6 stage 0 (A4): the tap is now armed from xrr_release_entity itself,
    // so it finally covers the three paths this wave is about — the container
    // surplus loop, the NPC-inventory clear, and every delta release — instead
    // of only the ghost-static drain. That makes the EMIT side scale with a bulk
    // operation, which is precisely the shape that froze a peer for ~3 minutes
    // during the Stage 4 gate. So the report is hard-capped per world entry and
    // the remainder is counted, never printed: a diagnostic whose cost scales
    // with the operation it observes is a performance defect in that operation.
    constexpr u32 ADOPT_OVER_RELEASED_MAX_LINES = 4;
    u32 s_aor_logged = 0;
    u32 s_aor_total  = 0;
}

void xrr_diag_note_released_id(u16 id, bool was_online)
{
    s_diag_released[id] = { Device.dwTimeGlobal, was_online };
}

void xrr_diag_clear_released_ids() { s_diag_released.clear(); }

// ── Divergence alarm ─────────────────────────────────────────────────────────
// Adopt fallbacks per world entry. After the [spawn]-children sweep the
// steady state is zero-to-a-handful; a burst means the identical-build
// precondition broke (mod / all.spawn mismatch, or an allocation-order
// change) — which otherwise looks exactly like a healthy session, just with
// every identity silently degraded to a mapped mirror.
namespace
{
    u32  s_fallbacks_this_entry = 0;
    bool s_divergence_warned    = false;
    constexpr u32 FALLBACK_ALARM_AT = 32;
}

void xrr_adopt_fallback_new_entry()
{
    if (s_fallbacks_this_entry)
        Msg("[xrRazom][idspace] adopt fallbacks last world entry: %u",
            s_fallbacks_this_entry);
    s_fallbacks_this_entry = 0;
    s_divergence_warned    = false;
}

static void note_adopt_fallback()
{
    if (++s_fallbacks_this_entry < FALLBACK_ALARM_AT || s_divergence_warned)
        return;
    s_divergence_warned = true;
    Msg("![xrRazom][idspace] WORLD-BUILD DIVERGENT: %u shared-identity refusals "
        "this world entry — host and peer worlds do not line up (mod or "
        "all.spawn mismatch, or an allocation-order change)",
        s_fallbacks_this_entry);
}

// ── MAP-DIVERGENCE alarm (Wave 3 / stage 4a) ─────────────────────────────────
// The claim Wave 4 deletes the map on is "every record it holds is identity
// (N → N), so no caller ever needed the translation". These two probes measure
// that claim at the only moment it matters — when a caller actually CONSULTS
// the map — and fire only on a record whose two ids differ. Identity records
// and absent ids are silent: they are the expected state, and there are
// thousands of them.
//
// The grenade link is excluded because it is a translation BY DESIGN (see
// xrr_grenade_link.h) and is already routed off the map; counting it would
// bury the signal this alarm exists to find.
namespace
{
    constexpr u32 DIVERGENCE_MAX_LINES = 8;
    u32 s_div_logged = 0;
    u32 s_div_total  = 0;

    // false once the per-entry budget is spent (the cap notice prints once).
    bool divergence_budget()
    {
        ++s_div_total;
        if (s_div_logged < DIVERGENCE_MAX_LINES) { ++s_div_logged; return true; }
        if (s_div_logged == DIVERGENCE_MAX_LINES)
        {
            ++s_div_logged;
            Msg("![xrRazom][idspace] MAP-DIVERGENCE: capped at %u lines this world entry "
                "— the rest are counted only (census on clear)", DIVERGENCE_MAX_LINES);
        }
        return false;
    }

    void probe_host(u32 host_id, const char* tag)
    {
        auto it = s_host_to_local.find(host_id);
        if (it == s_host_to_local.end() || it->second == u16(host_id)) return;
        if (xrr_grenade_link_to_local(host_id) != u16(-1))            return;
        if (!divergence_budget()) return;
        Msg("![xrRazom][idspace] MAP-DIVERGENCE (%s): host_id=%u — map says local=%u, "
            "identity says %u (#%u this world entry)",
            tag ? tag : "?", host_id, it->second, host_id, s_div_total);
    }

    void probe_local(u16 local_id, const char* tag)
    {
        auto it = s_local_to_host.find(local_id);
        if (it == s_local_to_host.end() || it->second == u32(local_id)) return;
        if (xrr_grenade_link_to_host(local_id) != u16(-1))             return;
        if (!divergence_budget()) return;
        Msg("![xrRazom][idspace] MAP-DIVERGENCE (%s): local_id=%u — map says host=%u, "
            "identity says %u (#%u this world entry)",
            tag ? tag : "?", local_id, it->second, local_id, s_div_total);
    }
}

u16 xrr_host_to_local_item_id(u32 host_id)
{
    probe_host(host_id, "host_to_local");
    auto it = s_host_to_local.find(host_id);
    return (it != s_host_to_local.end()) ? it->second : u16(-1);
}

u32 xrr_local_to_host_item_id(u16 local_id)
{
    probe_local(local_id, "local_to_host");
    auto it = s_local_to_host.find(local_id);
    return (it != s_local_to_host.end()) ? it->second : 0;
}

u16 xrr_adopt_host_id(u32 host_id, const char* what)
{
    if (!xrr_is_peer_session())      return u16(-1);
    if (host_id >= u32(u16(-1)))     return u16(-1);
    xrServer* srv = g_pGameLevel ? Level().Server : nullptr;
    if (!srv)                        return u16(-1);
    if (!srv->xrr_id_is_free(static_cast<u16>(host_id)))
    {
        note_adopt_fallback();
        // §3.4 fallback, loud by design: measures how often shared identity
        // cannot be established (pickup leak, release gaps). Diagnose the
        // occupant: an alife entity (section + spawn id tell which class of
        // squatter), or a bare generator reservation with no entity (lease
        // pool / free-list oddity) — the two need different fixes.
        // xrr_server_entity, not the alife registry: a non-alife occupant (the
        // engine NPC bolt class) used to be misreported as "reserved, NO
        // entity", which sent the 2026-07-27 bolt investigation in the wrong
        // direction twice.
        CSE_Abstract* occ = xrr_server_entity(static_cast<u16>(host_id));
        if (occ)
            // parent is the discriminator when spawn_id is -1: it says WHICH
            // world-creation path minted the squatter (a level object's [spawn]
            // custom data vs a creature's loadout), which is what decides where
            // the suppressing guard belongs.
            Msg("![xrRazom][idspace] host_id=%u taken locally (%s) — occupant %s spawn_id=%d parent=%u — falling back to mapped mirror",
                host_id, what ? what : "?", occ->s_name.c_str(),
                occ->m_tSpawnID == ALife::_SPAWN_ID(-1) ? -1 : int(occ->m_tSpawnID),
                u32(occ->ID_Parent));
        else
            // Pool membership is the discriminator for a bare reservation:
            // IN-POOL means the host handed us this id in the current lease
            // (it freed the entity that used to hold it and re-leased the
            // number, yet some channel still names it — the 2026-07-27
            // bolt-band question); NOT-pool means mid-destroy or a foreign
            // reservation.
            Msg("![xrRazom][idspace] host_id=%u taken locally (%s) — reserved, NO entity (%s) — falling back to mapped mirror",
                host_id, what ? what : "?",
                xrr::idspace::peer_pool_holds(static_cast<u16>(host_id))
                    ? "IN LEASE POOL" : "not pool — mid-destroy?");
        return u16(-1);
    }

    // XRR_DIAG: adopting an id the peer released moments ago is the crash class
    // behind the Stage 3 box-2011 CTD, and it is the ordering constraint every
    // reconcile's spawn-before-destroy pass depends on. Kept as a live detector;
    // the correlation was total (all 12 vanishing container items adopted ids the
    // ghost drain had just freed) even though `was_online=0` killed the
    // queued-destroy explanation.
    {
        auto it = s_diag_released.find(static_cast<u16>(host_id));
        if (it != s_diag_released.end())
        {
            ++s_aor_total;
            if (s_aor_logged < ADOPT_OVER_RELEASED_MAX_LINES)
            {
                ++s_aor_logged;
                // `(%s)` is the INCOMING item's section — whatever this caller
                // passed — never the occupant's. The occupant is gone by
                // definition: that is what "released" means here.
                Msg("![xrRazom][diag] ADOPT-OVER-RELEASED id=%u (%s) — released %u ms ago, "
                    "was_online=%d (#%u this world entry)", host_id, what ? what : "?",
                    Device.dwTimeGlobal - it->second.when_ms,
                    it->second.was_online ? 1 : 0, s_aor_total);
            }
            else if (s_aor_logged == ADOPT_OVER_RELEASED_MAX_LINES)
            {
                ++s_aor_logged;   // print the cap notice exactly once
                Msg("![xrRazom][diag] ADOPT-OVER-RELEASED: capped at %u lines this world entry — "
                    "the rest are counted only (census on clear)",
                    ADOPT_OVER_RELEASED_MAX_LINES);
            }
        }
    }

    return static_cast<u16>(host_id);
}

void xrr_mirror_map_record(u32 host_id, u16 local_id)
{
    s_host_to_local[host_id] = local_id;
    s_local_to_host[local_id] = host_id;
}

void xrr_mirror_map_erase_host(u32 host_id)
{
    auto it = s_host_to_local.find(host_id);
    if (it == s_host_to_local.end()) return;
    const u16 local_id = it->second;
    s_host_to_local.erase(it);
    s_local_to_host.erase(local_id);
}

void xrr_mirror_map_erase_local(u16 local_id)
{
    auto it = s_local_to_host.find(local_id);
    if (it == s_local_to_host.end()) return;
    const u32 host_id = it->second;
    s_local_to_host.erase(it);
    s_host_to_local.erase(host_id);
}

bool xrr_mirror_map_has_host(u32 host_id)
{
    return s_host_to_local.find(host_id) != s_host_to_local.end();
}

void xrr_mirror_map_clear()
{
    s_host_to_local.clear();
    s_local_to_host.clear();
    // XRR_DIAG — per-world-entry, like the map itself. The census is the only
    // place the capped remainder is ever reported, so it prints unconditionally
    // when non-zero.
    if (s_aor_total)
        Msg("[xrRazom][diag] ADOPT-OVER-RELEASED census: %u adoption(s) landed on an id this "
            "peer had released, across %u tracked releases this world entry",
            s_aor_total, static_cast<u32>(s_diag_released.size()));
    s_diag_released.clear();
    s_aor_logged = 0;
    s_aor_total  = 0;
    // Stage 4a gate line. Prints only when non-zero: zero is the expected
    // reading and the gate counts MAP-DIVERGENCE lines, not this one.
    if (s_div_total)
        Msg("![xrRazom][idspace] MAP-DIVERGENCE census: %u consult(s) hit a non-identity "
            "record this world entry", s_div_total);
    s_div_logged = 0;
    s_div_total  = 0;
}

// ── ID translation ───────────────────────────────────────────────────────

// Stage 4a: both helpers answer by IDENTITY. The mirror map is still written
// and still read by the item-side helpers above, but these two — the object
// resolvers feeding physics, destroyable, telekinesis and heli — no longer
// consult it for the answer, only for the divergence alarm.
//
// Link-before-identity, not the reverse: an originator's in-flight grenade is
// the peer's OWN entity at its OWN id, so the host's id for it can name an
// unrelated local object. Every other class is identity by construction (Wave 1
// adopts the host id at mint), which is exactly what the alarm measures.

CObject* xrr_resolve_host_id(u16 host_id)
{
    if (!g_pGameLevel) return nullptr;
    const u16 linked = xrr_grenade_link_to_local(host_id);
    if (linked != u16(-1))
        return Level().Objects.net_Find(linked);
    probe_host(host_id, "resolve");
    return Level().Objects.net_Find(host_id);
}

u16 xrr_wire_id_from_local(u16 local_id)
{
    const u16 linked = xrr_grenade_link_to_host(local_id);
    if (linked != u16(-1)) return linked;
    probe_local(local_id, "wire_id");
    return local_id;
}
