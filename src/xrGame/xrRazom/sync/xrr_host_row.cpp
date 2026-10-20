#include "stdafx.h"
#include "xrr_host_row.h"
#include "xrr_entity_release.h"
#include "xrr_item_se_data.h"
#include "xrr_mirror_map.h"
#include "../core/xrr_id_space.h"
#include "Level.h"
#include "xrServer.h"
#include "xrMessages.h"
#include "ai_space.h"
#include "alife_simulator.h"
#include "alife_object_registry.h"
#include "alife_story_registry.h"
#include "xrServer_Objects_ALife.h"

namespace
{
    struct RowHeader { string128 section; u16 id = u16(-1); u16 parent = u16(-1); };

    // Spawn_Read rewinds the spawn packet itself; the header is read only to look.
    bool load_row(const XrrHostRow& r, NET_Packet& spawn, NET_Packet& update, RowHeader& h)
    {
        if (!r.spawn.len || r.spawn.len > sizeof(spawn.B.data) || r.update.len > sizeof(update.B.data))
            return false;
        spawn.B.count = r.spawn.len;
        std::memcpy(spawn.B.data, r.spawn.ptr, r.spawn.len);
        update.B.count = r.update.len;
        std::memcpy(update.B.data, r.update.ptr, r.update.len);

        u16 type;
        spawn.r_begin(type);
        if (type != M_SPAWN) return false;
        spawn.r_stringZ(h.section);
        string256 name_replace;
        spawn.r_stringZ(name_replace);
        u8 b;
        spawn.r_u8(b);
        spawn.r_u8(b);
        Fvector v;
        spawn.r_vec3(v);
        spawn.r_vec3(v);
        u16 respawn;
        spawn.r_u16(respawn);
        spawn.r_u16(h.id);
        spawn.r_u16(h.parent);

        update.r_begin(type);
        return type == M_UPDATE;
    }
}

bool xrr_host_row_read(XrrReader& rd, XrrHostRow& r)
{
    r.id     = rd.r_u16();
    r.spawn  = rd.r_str_raw(rd.r_u16());
    r.update = rd.r_str_raw(rd.r_u16());
    return xrr_read_se_blob_field(rd, r.blob) && rd.good();
}

CSE_ALifeDynamicObject* xrr_host_row_create(const XrrHostRow& r)
{
    NET_Packet spawn, update;
    RowHeader h;
    if (!load_row(r, spawn, update, h)) return nullptr;
    CSE_Abstract* se = F_entity_Create(h.section);
    auto* dyn = smart_cast<CSE_ALifeDynamicObject*>(se);
    if (!dyn)
    {
        if (se) F_entity_Destroy(se);
        return nullptr;
    }
    dyn->Spawn_Read(spawn);
    dyn->UPDATE_Read(update);
    return dyn;
}

bool xrr_host_row_read_in_place(const XrrHostRow& r, CSE_ALifeDynamicObject* se)
{
    NET_Packet spawn, update;
    RowHeader h;
    if (!load_row(r, spawn, update, h) || xr_strcmp(h.section, se->s_name.c_str())
        || h.id != se->ID || h.parent != se->ID_Parent)
        return false;
    const ALife::_STORY_ID story = se->m_story_id;
    const GameGraph::_GRAPH_ID graph = se->m_tGraphID;
    se->Spawn_Read(spawn);
    se->UPDATE_Read(update);
    se->m_story_id = story;
    se->m_tGraphID = graph;
    return true;
}

void xrr_host_row_discard(CSE_ALifeDynamicObject* se)
{
    CSE_Abstract* abs = se;
    F_entity_Destroy(abs);
}

void xrr_host_row_store_blob(u16 id, const xr_vector<u8>& blob)
{
    if (blob.empty()) return;
    XrrReader br(blob.data(), blob.size());
    xrr_read_item_se_data(br, id);
}

static constexpr pcstr CLAIM_NO_SERVER = "no server";
static constexpr pcstr CLAIM_RELEASING = "the occupant is still releasing";

bool xrr_host_row_claim_waits(pcstr why)
{
    return why == CLAIM_NO_SERVER || why == CLAIM_RELEASING;
}

pcstr xrr_host_row_claim_id(CALifeSimulator* a, CSE_ALifeDynamicObject* obj)
{
    xrServer* srv = g_pGameLevel ? Level().Server : nullptr;
    if (!srv) return CLAIM_NO_SERVER;

    const u16 id = static_cast<u16>(obj->ID);
    if (!srv->xrr_id_is_free(id))
    {
        CSE_Abstract* occ = xrr_server_entity(id);
        if (occ)
        {
            if (xrr_is_own_actor_or_item(id, occ)) return "the id holds this peer's own";
            if (!xrr_release_squatter(id, obj->s_name.c_str(), "host row")) return "the occupant is kept";
        }
        else if (xrr::idspace::peer_pool_holds(id))
            xrr::idspace::peer_pool_withdraw(id);
    }
    // Also destroys a stray client object an online release left at the id.
    if (xrr_adopt_host_id(id, obj->s_name.c_str()) != id) return CLAIM_RELEASING;

    const CALifeSimulator* ca = a;
    if (obj->m_story_id != INVALID_STORY_ID && ca->story_objects().object(obj->m_story_id, true))
    {
        Msg("![xrRazom][rows] row id=%u sec=%s: story id %u already held here — registered without it",
            u32(id), obj->s_name.c_str(), u32(obj->m_story_id));
        obj->m_story_id = INVALID_STORY_ID;
    }
    return nullptr;
}

void xrr_host_row_register(CALifeSimulator* a, CSE_ALifeDynamicObject* obj)
{
    Level().Server->PerformIDgen(static_cast<u16>(obj->ID));
    a->register_object(obj, true);
    obj->m_bALifeControl = true;
}
