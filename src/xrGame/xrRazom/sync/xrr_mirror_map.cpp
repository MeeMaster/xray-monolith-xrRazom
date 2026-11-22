#include "stdafx.h"
#include "pch_script.h"
#include "xrr_mirror_map.h"
#include "ai_space.h"
#include "alife_simulator.h"
#include "alife_object_registry.h"
#include "xrServer_Objects_ALife.h"
#include "Level.h"
#include "xrServer.h"
#include "xrr_entity_release.h"
#include "../core/xrr_id_space.h"
#include "../core/xrr_engine_bridge.h"
#include "../../xrEngine/xr_object_list.h"

u16 xrr_adopt_host_id(u32 host_id)
{
    if (!xrr_is_peer_session())      return u16(-1);
    if (host_id >= u32(u16(-1)))     return u16(-1);
    xrServer* srv = g_pGameLevel ? Level().Server : nullptr;
    if (!srv)                        return u16(-1);
    if (!srv->xrr_id_is_free(static_cast<u16>(host_id))) return u16(-1);

    // An ONLINE release frees the id but only queues the old CObject's GE_DESTROY;
    // left exportable, it would be read as the adopted class (Process_update
    // size-mismatch fatal).
    xrr_destroy_client_object(static_cast<u16>(host_id));

    return static_cast<u16>(host_id);
}

namespace
{
    bool      s_test_hold = false;
    u16       s_test_hold_id = u16(-1);
    string128 s_test_hold_section = "";

    bool test_holds(u16 id, pcstr section)
    {
        return id == s_test_hold_id || (s_test_hold_section[0] && !xr_strcmp(s_test_hold_section, section));
    }
}

void xrr_test_claim_hold_cmd(pcstr args)
{
    string128 arg = "";
    if (args) sscanf(args, "%127s", arg);
    s_test_hold_id = u16(-1);
    s_test_hold_section[0] = 0;
    s_test_hold = arg[0] && xr_strcmp(arg, "off");
    if (!s_test_hold)
    {
        Msg("[xrRazom][test] claim hold off");
        return;
    }
    char* end = nullptr;
    const unsigned long number = strtoul(arg, &end, 10);
    if (!*end && number < 0xFFFF)
        s_test_hold_id = u16(number);
    else
        xr_strcpy(s_test_hold_section, arg);
    Msg("[xrRazom][test] claim hold on %s", arg);
}

void xrr_test_reserve_id_cmd(pcstr args, bool reserve)
{
    xrServer* srv = g_pGameLevel ? Level().Server : nullptr;
    const int value = args ? atoi(args) : -1;
    if (!xrr_is_peer_session() || !srv || value < 0 || value >= 0xFFFF)
    {
        Msg("![xrRazom][test] %s: needs a peer world and an id", reserve ? "reserve" : "free");
        return;
    }
    const u16 id = u16(value);
    // FreeID is unchecked: freeing a free id or one an entity wears corrupts the generator.
    const bool can = reserve ? srv->xrr_id_is_free(id)
                             : !srv->xrr_id_is_free(id) && !xrr_server_entity(id) && !xrr::idspace::peer_pool_holds(id);
    if (!can)
    {
        Msg("![xrRazom][test] %s id=%u refused", reserve ? "reserve" : "free", u32(id));
        return;
    }
    if (reserve) srv->PerformIDgen(id);
    else         srv->FreeID(id, 0);
    Msg("[xrRazom][test] id=%u %s", u32(id), reserve ? "reserved" : "freed");
}

XrrIdClaim xrr_claim_host_id(u16 id, pcstr section, pcstr site, bool spawns_online)
{
    if (id == u16(-1)) return XrrIdClaim::Refused;
    xrServer* srv = g_pGameLevel ? Level().Server : nullptr;
    if (!srv) return XrrIdClaim::Wait;

    if (!srv->xrr_id_is_free(id))
    {
        // Not the alife registry: a non-alife occupant (the NPC bolt) has a server entity.
        if (xrr_server_entity(id))
        {
            if (!xrr_release_squatter(id, section, site)) return XrrIdClaim::Refused;
        }
        else if (xrr::idspace::peer_pool_holds(id))
        {
            Msg("![xrRazom][idspace] %s: id=%u sec=%s — withdrawn from this peer's lease pool",
                site, u32(id), section);
            xrr::idspace::peer_pool_withdraw(id);
        }
        else
        {
            // An id is freed with its entity (xrServer::entity_Destroy), so no release
            // in flight can free this one: a wait would never end.
            Msg("![xrRazom][idspace] %s: id=%u sec=%s — reserved here with no entity and no lease, refused",
                site, u32(id), section);
            return XrrIdClaim::Refused;
        }
    }
    if (s_test_hold && test_holds(id, section)) return XrrIdClaim::Wait;
    // Adopting first destroys an orphan client object, which the slot test would wait on.
    if (xrr_adopt_host_id(id) != id) return XrrIdClaim::Wait;
    if (spawns_online && !xrr_client_slots_clear(id)) return XrrIdClaim::Wait;
    return XrrIdClaim::Claimed;
}

CObject* xrr_net_find(u16 id)
{
    if (!g_pGameLevel) return nullptr;
    return Level().Objects.net_Find(id);
}
