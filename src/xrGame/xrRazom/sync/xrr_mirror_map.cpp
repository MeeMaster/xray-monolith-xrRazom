#include "stdafx.h"
#include "pch_script.h"
#include "xrr_mirror_map.h"
#include "xrr_grenade_link.h"            // the one surviving by-design translation
#include "ai_space.h"
#include "alife_simulator.h"
#include "alife_object_registry.h"
#include "xrServer_Objects_ALife.h"
#include "Level.h"
#include "xrServer.h"                    // xrr_id_is_free probe
#include "xrr_entity_release.h"          // xrr_server_entity (occupant diagnosis)
#include "../core/xrr_id_space.h"        // peer_pool_holds (occupant diagnosis)
#include "../core/xrr_engine_bridge.h"  // xrr_is_peer_session
#include "../../xrEngine/xr_object_list.h"

// ── XRR_DIAG — TEMPORARY (Stage 3, box-2011 CTD) ────────────────────────────
// See xrr_mirror_map.h. Ids the peer released this world-entry, with the time
// and whether the client object was still live (an ONLINE release frees the id
// server-side NOW and destroys the client object a frame later — so the adopt
// probe below can succeed on an id whose destroy is still in flight).
namespace {
    struct DiagReleased { u32 when_ms; bool was_online; };
    xr_map<u16, DiagReleased> s_diag_released;

    // The tap is armed from xrr_release_entity itself, so it covers bulk release
    // paths (container surplus loop, NPC-inventory clear, delta release) where an
    // uncapped report would scale with the operation and stall the peer — so the
    // report is hard-capped per world entry; the remainder is counted, never
    // printed.
    constexpr u32 ADOPT_OVER_RELEASED_MAX_LINES = 4;
    u32 s_aor_logged = 0;
    u32 s_aor_total  = 0;
}

void xrr_diag_note_released_id(u16 id, bool was_online)
{
    s_diag_released[id] = { Device.dwTimeGlobal, was_online };
}

void xrr_diag_clear_released_ids()
{
    if (s_aor_total)
        Msg("[xrRazom][diag] ADOPT-OVER-RELEASED census: %u adoption(s) landed on an id this "
            "peer had released, across %u tracked releases this world entry",
            s_aor_total, static_cast<u32>(s_diag_released.size()));
    s_diag_released.clear();
    s_aor_logged = 0;
    s_aor_total  = 0;
}

// ── Divergence alarm ─────────────────────────────────────────────────────────
// Adopt fallbacks per world entry. After the [spawn]-children sweep the
// steady state is zero-to-a-handful; a burst means the identical-build
// precondition broke (mod / all.spawn mismatch, or an allocation-order
// change) — which otherwise looks exactly like a healthy session, just with
// every identity silently degraded to an identity-less local mint.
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

u16 xrr_adopt_host_id(u32 host_id, const char* what)
{
    if (!xrr_is_peer_session())      return u16(-1);
    if (host_id >= u32(u16(-1)))     return u16(-1);
    xrServer* srv = g_pGameLevel ? Level().Server : nullptr;
    if (!srv)                        return u16(-1);
    if (!srv->xrr_id_is_free(static_cast<u16>(host_id)))
    {
        note_adopt_fallback();
        // §3.4 fallback, loud by design: measures how often shared identity cannot
        // be established (pickup leak, release gaps). The fresh mint is recorded
        // nowhere else — the entity is present and visible but identity-less, and
        // this line is the only trace of it. Diagnose the occupant: an alife
        // entity (section + spawn id tell which class of squatter), or a bare
        // generator reservation with no entity (lease pool / free-list oddity) —
        // the two need different fixes.
        // xrr_server_entity, not the alife registry: a non-alife occupant (the
        // engine NPC bolt class) would otherwise misreport as "reserved, NO entity".
        CSE_Abstract* occ = xrr_server_entity(static_cast<u16>(host_id));
        if (occ)
            // parent is the discriminator when spawn_id is -1: it says WHICH
            // world-creation path minted the squatter (a level object's [spawn]
            // custom data vs a creature's loadout), which is what decides where
            // the suppressing guard belongs.
            Msg("![xrRazom][idspace] host_id=%u taken locally (%s) — occupant %s spawn_id=%d parent=%u — minting identity-less",
                host_id, what ? what : "?", occ->s_name.c_str(),
                occ->m_tSpawnID == ALife::_SPAWN_ID(-1) ? -1 : int(occ->m_tSpawnID),
                u32(occ->ID_Parent));
        else
            // Pool membership is the discriminator for a bare reservation:
            // IN-POOL means the host handed us this id in the current lease
            // (it freed the entity that used to hold it and re-leased the
            // number, yet some channel still names it); NOT-pool means
            // mid-destroy or a foreign reservation.
            Msg("![xrRazom][idspace] host_id=%u taken locally (%s) — reserved, NO entity (%s) — minting identity-less",
                host_id, what ? what : "?",
                xrr::idspace::peer_pool_holds(static_cast<u16>(host_id))
                    ? "IN LEASE POOL" : "not pool — mid-destroy?");
        return u16(-1);
    }

    // XRR_DIAG: adopting an id the peer released moments ago is the crash class
    // behind the Stage 3 box-2011 CTD, and it is the ordering constraint every
    // reconcile's spawn-before-destroy pass depends on. Kept as a live detector.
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

// ── ID resolution ────────────────────────────────────────────────────────
//
// Both are identity. Link-before-identity, not the reverse: an originator's
// in-flight grenade is the peer's OWN entity at its OWN id, so the host's id
// for it can name an unrelated local object. Every other class is identity by
// construction — the host id is adopted at mint.

CObject* xrr_resolve_host_id(u16 host_id)
{
    if (!g_pGameLevel) return nullptr;
    const u16 linked = xrr_grenade_link_to_local(host_id);
    if (linked != u16(-1))
        return Level().Objects.net_Find(linked);
    return Level().Objects.net_Find(host_id);
}

u16 xrr_wire_id_from_local(u16 local_id)
{
    const u16 linked = xrr_grenade_link_to_host(local_id);
    return (linked != u16(-1)) ? linked : local_id;
}
