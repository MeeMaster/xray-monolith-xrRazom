#include "stdafx.h"
#include "pch_script.h"
#include "xrr_mirror_map.h"
#include "ai_space.h"
#include "alife_simulator.h"
#include "alife_object_registry.h"
#include "xrServer_Objects_ALife.h"
#include "Level.h"
#include "xrServer.h"                    // xrr_id_is_free probe
#include "xrr_entity_release.h"          // xrr_server_entity (occupant diagnosis)
#include "xrr_container_sync.h"          // xrr_force_destroy_object (stale-CObject guard)
#include "../core/xrr_id_space.h"        // peer_pool_holds (occupant diagnosis)
#include "../core/xrr_engine_bridge.h"  // xrr_is_peer_session
#include "../../xrEngine/xr_object_list.h"

// ── XRR_DIAG — TEMPORARY ────────────────────────────────────────────────────
// Ids the peer released this world entry. An ONLINE release frees the id
// server-side NOW and destroys the client object a frame later, so the adopt
// probe can succeed on an id whose destroy is still in flight.
namespace {
    struct DiagReleased { u32 when_ms; bool was_online; };
    xr_map<u16, DiagReleased> s_diag_released;

    // The tap sits in xrr_release_entity, so it also sees bulk paths (container
    // surplus, NPC-inventory clear) where an uncapped report would scale with
    // the operation and stall the peer. The remainder is counted, never printed.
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
// Steady state is zero-to-a-handful fallbacks per world entry. A burst means
// the identical-build precondition broke, which otherwise looks exactly like a
// healthy session — just with every identity silently degraded.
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
        // Loud by design: the fresh mint is recorded nowhere else, so the entity
        // ends up present and visible but identity-less and this is its only
        // trace. An alife occupant and a bare generator reservation need
        // different fixes, hence the two arms.
        //
        // xrr_server_entity, not the alife registry: a non-alife occupant (the
        // engine NPC bolt class) would misreport as "reserved, NO entity".
        CSE_Abstract* occ = xrr_server_entity(static_cast<u16>(host_id));
        if (occ)
            // parent discriminates when spawn_id is -1 — it names which
            // world-creation path minted the squatter, which is what decides
            // where the suppressing guard belongs.
            Msg("![xrRazom][idspace] host_id=%u taken locally (%s) — occupant %s spawn_id=%d parent=%u — minting identity-less",
                host_id, what ? what : "?", occ->s_name.c_str(),
                occ->m_tSpawnID == ALife::_SPAWN_ID(-1) ? -1 : int(occ->m_tSpawnID),
                u32(occ->ID_Parent));
        else
            // IN-POOL means the host re-leased this number to us yet some
            // channel still names it; NOT-pool means mid-destroy or a foreign
            // reservation.
            Msg("![xrRazom][idspace] host_id=%u taken locally (%s) — reserved, NO entity (%s) — minting identity-less",
                host_id, what ? what : "?",
                xrr::idspace::peer_pool_holds(static_cast<u16>(host_id))
                    ? "IN LEASE POOL" : "not pool — mid-destroy?");
        return u16(-1);
    }

    // XRR_DIAG: adopting an id the peer released moments ago is a crash class,
    // and the ordering constraint every reconcile's spawn-before-destroy pass
    // depends on. Kept as a live detector.
    {
        auto it = s_diag_released.find(static_cast<u16>(host_id));
        if (it != s_diag_released.end())
        {
            ++s_aor_total;
            if (s_aor_logged < ADOPT_OVER_RELEASED_MAX_LINES)
            {
                ++s_aor_logged;
                // `(%s)` is the INCOMING section, never the occupant's — the
                // occupant is gone by definition of "released".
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

    // An ONLINE release frees the id inside Level().Send but only queues the
    // CObject's GE_DESTROY, which nothing applies until the next ClientReceive.
    // The id being free above is proof any object still wearing it is that
    // leftover, and while it stays exportable net_Export hands Process_update an
    // update shaped like the old class to read as the adopted one — the "Beer
    // from the creator" size-mismatch fatal. Tearing it down here makes the id
    // free on the client half too, at the one place every adopt passes through.
    // No-ops on an absent or already-doomed object.
    xrr_force_destroy_object(static_cast<u16>(host_id));

    return static_cast<u16>(host_id);
}

// ── ID resolution ────────────────────────────────────────────────────────

CObject* xrr_resolve_host_id(u16 host_id)
{
    if (!g_pGameLevel) return nullptr;
    return Level().Objects.net_Find(host_id);
}
