#include "stdafx.h"
#include "pch_script.h"
#include "xrr_mirror_map.h"
#include "xrr_entity_release.h"
#include "ai_space.h"
#include "alife_simulator.h"
#include "alife_object_registry.h"
#include "xrServer_Objects_ALife.h"
#include "Level.h"
#include "xrServer.h"                    // xrr_id_is_free probe (Wave 1 adopt)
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
    xr_map<u16, xr_string>    s_diag_adopted;   // id → section we adopted it for
}

void xrr_diag_note_released_id(u16 id, bool was_online)
{
    s_diag_released[id] = { Device.dwTimeGlobal, was_online };
}

void xrr_diag_clear_released_ids() { s_diag_released.clear(); s_diag_adopted.clear(); }

bool xrr_diag_is_adopted(u16 id, xr_string& sec_out)
{
    auto it = s_diag_adopted.find(id);
    if (it == s_diag_adopted.end()) return false;
    sec_out = it->second;
    return true;
}

u16 xrr_host_to_local_item_id(u32 host_id)
{
    auto it = s_host_to_local.find(host_id);
    return (it != s_host_to_local.end()) ? it->second : u16(-1);
}

u32 xrr_local_to_host_item_id(u16 local_id)
{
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
        // §3.4 fallback, loud by design: measures how often shared identity
        // cannot be established (pickup leak, release gaps). Diagnose the
        // occupant: an alife entity (section + spawn id tell which class of
        // squatter), or a bare generator reservation with no entity (lease
        // pool / free-list oddity) — the two need different fixes.
        const CALifeSimulator* alife_c = ai().get_alife();
        CSE_Abstract* occ = alife_c
            ? alife_c->objects().object(static_cast<u16>(host_id), true)
            : nullptr;
        if (occ)
            Msg("![xrRazom][idspace] host_id=%u taken locally (%s) — occupant %s spawn_id=%d — falling back to mapped mirror",
                host_id, what ? what : "?", occ->s_name.c_str(),
                occ->m_tSpawnID == ALife::_SPAWN_ID(-1) ? -1 : int(occ->m_tSpawnID));
        else
            Msg("![xrRazom][idspace] host_id=%u taken locally (%s) — reserved, NO entity (lease pool?) — falling back to mapped mirror",
                host_id, what ? what : "?");
        return u16(-1);
    }

    // XRR_DIAG: remember every id we hand out, so the release tap in
    // xrr_on_alife_entity_release can catch whoever destroys it afterwards.
    // The ADOPT-OVER-RELEASED note stays because the correlation is total (all
    // 12 vanishing container items adopted ids the ghost drain had just freed)
    // even though `was_online=0` killed the queued-destroy explanation.
    s_diag_adopted[static_cast<u16>(host_id)] = (what ? what : "?");
    {
        auto it = s_diag_released.find(static_cast<u16>(host_id));
        if (it != s_diag_released.end())
            Msg("![xrRazom][diag] ADOPT-OVER-RELEASED id=%u (%s) — released %u ms ago, "
                "was_online=%d", host_id, what ? what : "?",
                Device.dwTimeGlobal - it->second.when_ms, it->second.was_online ? 1 : 0);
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
    s_diag_released.clear();   // XRR_DIAG — per-world-entry, like the map itself
}

void xrr_mirror_map_release_all()
{
    if (s_host_to_local.empty()) return;

    const CALifeSimulator* alife_c = ai().get_alife();
    if (!alife_c)
    {
        xrr_mirror_map_clear();
        return;
    }
    u32 destroyed = 0;
    for (const auto& kv : s_host_to_local)
    {
        const u16 cid = kv.second;
        if (!alife_c->objects().object(cid, true)) continue;
        xrr_release_entity(cid);   // online → GE_DESTROY, offline → release
        ++destroyed;
    }

    if (destroyed)
        Msg("[xrRazom] mirror_map_release_all: released %u entries", destroyed);

    xrr_mirror_map_clear();
}

// ── ID translation ───────────────────────────────────────────────────────

CObject* xrr_resolve_host_id(u16 host_id)
{
    if (!g_pGameLevel) return nullptr;
    // Map-first: host and peer id pools overlap, so a mapped mirror means the
    // host's id refers to that runtime object — an identity net_Find first
    // would hit an unrelated local object at the same id (feeds PHYS_STATE_BULK,
    // DESTROYABLE_DESTROY, EXPLOSIVE_EXPLODE, telekinesis). Same order as
    // artifact_sync's resolve_artifact_id.
    const u16 local_id = xrr_host_to_local_item_id(host_id);
    if (local_id != u16(-1))
        return Level().Objects.net_Find(local_id);
    return Level().Objects.net_Find(host_id);
}

u16 xrr_wire_id_from_local(u16 local_id)
{
    const u32 host_id = xrr_local_to_host_item_id(local_id);
    return (host_id != 0) ? static_cast<u16>(host_id) : local_id;
}
