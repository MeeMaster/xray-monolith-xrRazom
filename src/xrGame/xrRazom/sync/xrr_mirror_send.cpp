#include "stdafx.h"
#include "pch_script.h"
#include "../net/xrr_net_manager.h"
#include "../core/xrr_buf.h"
#include "../core/xrr_engine_bridge.h"
#include "../core/xrr_lua_call.h"
#include "xrr_pstor_serialize.h"
#include "Level.h"
#include "ai/stalker/ai_stalker.h"
#include "ai_object_location.h"
#include "Inventory.h"
#include "Actor.h"
#include "Weapon.h"
#include "ai_space.h"
#include "alife_simulator.h"
#include "alife_object_registry.h"
#include "xrServer_Objects_ALife_Monsters.h"
#include "CustomMonster.h"
#include "stalker_movement_manager_smart_cover.h"
#include "stalker_movement_manager_base.h"
#include "ai_monster_space.h"
#include "../../xrEngine/xr_object_list.h"
#include "xrr_ai_flags.h"
#include "InventoryOwner.h"          // TranslateName for proxy character name
#include "alife_simulator.h"
#include "xrServer.h"
#include "xrserver_objects_alife.h"
#include "xrServer_Objects_Abstract.h"  // CSE_Visual::set_visual
#include "xrr_player_sync.h"          // xrr_player_sync_send_full for proxy spawn
#include "xrMessages.h"               // GE_DESTROY, M_EVENT for online entity destroy
#include <algorithm>
#include <cstring>

// ── A-Life entity mirroring sends ─────────────────────────────────────────────
// Host → peers: bulk sync of online entities, runtime deltas (weapon change,
// inventory), and Layer 3 script animation replication.

void XrrNetManager::begin_online_bulk(u64 netid)
{
    m_online_bulk_writer = XrrWriter{};
    m_online_bulk_writer.w_u16(0);              // count placeholder — patched in flush
    m_online_bulk_writer.w_u64(get_my_snetid()); // host identity — read by peer to key player dummy
    m_online_bulk_netid  = netid;
    m_online_bulk_count  = 0;
}

void XrrNetManager::add_online_entity(u64 netid, u32 host_id, pcstr section,
                                       float x, float y, float z, u16 gvid, u32 lvid, u8 alive,
                                       pcstr weapon_section, u8 active_slot,
                                       pcstr visual_name, pcstr character_name,
                                       u8 body_state, u8 mental_state, u8 movement_type,
                                       u8 flags, u8 planner_state, u8 invulnerable)
{
    m_online_bulk_writer.w_u32(host_id);
    m_online_bulk_writer.w_str(section);
    m_online_bulk_writer.w_f32(x);
    m_online_bulk_writer.w_f32(y);
    m_online_bulk_writer.w_f32(z);
    m_online_bulk_writer.w_u16(gvid);
    m_online_bulk_writer.w_u32(lvid);
    m_online_bulk_writer.w_u8(alive);
    m_online_bulk_writer.w_str(weapon_section);
    m_online_bulk_writer.w_u8(active_slot);
    m_online_bulk_writer.w_str(visual_name);
    m_online_bulk_writer.w_str(character_name);
    // Initial AI state for spawn-time animation sync
    m_online_bulk_writer.w_u8(body_state);
    m_online_bulk_writer.w_u8(mental_state);
    m_online_bulk_writer.w_u8(movement_type);
    m_online_bulk_writer.w_u8(flags);
    m_online_bulk_writer.w_u8(planner_state);
    m_online_bulk_writer.w_u8(invulnerable);
    ++m_online_bulk_count;

    // Mid-accumulation flush when chunk threshold reached
    if (m_online_bulk_count >= XRR_ONLINE_BULK_CHUNK_ENTITIES) {
        pstor_patch_u16(m_online_bulk_writer.buf, 0, m_online_bulk_count);
        send_rpc_to(m_online_bulk_netid, XrrMsgType::ALIFE_ONLINE_BULK, m_online_bulk_writer.buf);
        Msg("[xrRazom] AlifeOnlineBulk mid-flush: %u entities → peer %llu", m_online_bulk_count, m_online_bulk_netid);
        m_online_bulk_writer = XrrWriter{};
        m_online_bulk_writer.w_u16(0);              // count placeholder for next chunk
        m_online_bulk_writer.w_u64(get_my_snetid()); // host identity repeated for each chunk
        m_online_bulk_count = 0;
    }
}

void XrrNetManager::flush_online_bulk(u64 netid)
{
    // Guard: mid-accumulation flush may have already drained the last chunk
    if (m_online_bulk_count == 0) return;

    pstor_patch_u16(m_online_bulk_writer.buf, 0, m_online_bulk_count);
    send_rpc_to(m_online_bulk_netid, XrrMsgType::ALIFE_ONLINE_BULK, m_online_bulk_writer.buf);
    Msg("[xrRazom] AlifeOnlineBulk: %u entities → peer %llu", m_online_bulk_count, m_online_bulk_netid);
}

void XrrNetManager::rpc_alife_entity_online(u32 host_id, pcstr section,
                                             float x, float y, float z, u16 gvid, u32 lvid, u8 alive,
                                             pcstr weapon_section, u8 active_slot,
                                             pcstr visual_name, pcstr character_name,
                                             u8 body_state, u8 mental_state, u8 movement_type,
                                             u8 flags, u8 planner_state, u8 invulnerable)
{
    XrrWriter w;
    w.w_u32(host_id);
    w.w_str(section);
    w.w_f32(x); w.w_f32(y); w.w_f32(z);
    w.w_u16(gvid);
    w.w_u32(lvid);
    w.w_u8(alive);
    w.w_str(weapon_section);
    w.w_u8(active_slot);
    w.w_str(visual_name);
    w.w_str(character_name);
    // Initial AI state
    w.w_u8(body_state);
    w.w_u8(mental_state);
    w.w_u8(movement_type);
    w.w_u8(flags);
    w.w_u8(planner_state);
    w.w_u8(invulnerable);
    send_rpc_all(XrrMsgType::ALIFE_ENTITY_ONLINE, w.buf);
}

void XrrNetManager::rpc_entity_released(u32 host_id)
{
    XrrWriter w;
    w.w_u32(host_id);
    send_rpc_all(XrrMsgType::ENTITY_RELEASED, w.buf);
}

void XrrNetManager::rpc_npc_died(u32 host_id)
{
    XrrWriter w;
    w.w_u32(host_id);
    send_rpc_all(XrrMsgType::NPC_DIED, w.buf);
}

void XrrNetManager::rpc_peer_npc_killed(u32 host_id)
{
    XrrWriter w;
    w.w_u64(get_my_snetid());  // sender netid → host resolves peer's proxy for kill attribution
    w.w_u32(host_id);
    if (!m_is_host && m_client.is_connected())
        m_rpc.send_reliable(m_client.connection(), XrrMsgType::PEER_NPC_KILLED, w.buf);
}

void XrrNetManager::send_npc_weapon_change(u32 host_id, pcstr section, u8 slot)
{
    XrrWriter w;
    w.w_u32(host_id);
    w.w_str(section);
    w.w_u8(slot);
    send_rpc_all(XrrMsgType::ALIFE_NPC_WEAPON_CHANGE, w.buf);
}

void XrrNetManager::send_npc_inventory(u64 peer_netid, u32 host_id, u16 client_id, const char* items_data)
{
    XrrWriter w;
    w.w_u32(host_id);
    w.w_u16(client_id);
    w.w_str(items_data);  // JSON-like string: "section1:count1:cond1,section2:count2:cond2,..."
    send_rpc_to(peer_netid, XrrMsgType::ALIFE_NPC_INVENTORY, w.buf);
}

// ── Peer-side inventory queue ─────────────────────────────────────────────────
// On receive, the mirror's CObject may not be online yet (ALIFE_ONLINE_BULK
// schedules pending spawns drained over several ticks). Queue here, drain in
// XrrNetManager::update() once Level().Objects.net_Find can resolve the mirror.

static constexpr u32 INVENTORY_QUEUE_TIMEOUT_MS = 5000;

void XrrNetManager::queue_npc_inventory(u32 host_id, pcstr items_data)
{
    PendingInventory e;
    e.host_id     = host_id;
    e.items_data  = items_data ? items_data : "";
    e.deadline_ms = Device.dwTimeGlobal + INVENTORY_QUEUE_TIMEOUT_MS;
    m_pending_inventories.push_back(std::move(e));
}

void XrrNetManager::drain_pending_inventories(lua_State* L)
{
    if (m_pending_inventories.empty()) return;
    if (!g_pGameLevel || !L) return;

    auto it = m_pending_inventories.begin();
    while (it != m_pending_inventories.end())
    {
        const u16 client_id = mirror_client_id(it->host_id);
        const bool mirror_online =
            (client_id != u16(-1)) && (Level().Objects.net_Find(client_id) != nullptr);

        if (mirror_online)
        {
            lua_pushnumber (L, it->host_id);
            lua_pushnumber (L, client_id);
            lua_pushlstring(L, it->items_data.c_str(), it->items_data.length());
            xrr_lua_call_safe(L, "OnNpcInventory", 3);
            it = m_pending_inventories.erase(it);
            continue;
        }

        if (Device.dwTimeGlobal >= it->deadline_ms)
        {
            Msg("![xrRazom][Client] inventory queue timeout: host_id=%u (mirror never came online)",
                it->host_id);
            it = m_pending_inventories.erase(it);
            continue;
        }

        ++it;
    }
}

void XrrNetManager::send_grenade_throw(u32 thrower_id, pcstr section, Fvector origin, Fvector vel)
{
    XrrWriter w;
    w.w_u32(thrower_id);
    w.w_str(section);
    w.w_f32(origin.x); w.w_f32(origin.y); w.w_f32(origin.z);
    w.w_f32(vel.x);    w.w_f32(vel.y);    w.w_f32(vel.z);
    send_rpc_all(XrrMsgType::GRENADE_THROW, w.buf);
}

void XrrNetManager::send_player_grenade_throw(pcstr section, Fvector origin, Fvector vel)
{
    XrrWriter w;
    w.w_u64(get_my_snetid());
    w.w_str(section);
    w.w_f32(origin.x); w.w_f32(origin.y); w.w_f32(origin.z);
    w.w_f32(vel.x);    w.w_f32(vel.y);    w.w_f32(vel.z);
    if (is_host())
        send_rpc_all(XrrMsgType::PLAYER_GRENADE_THROW, w.buf);
    else
        send_to_host_reliable(XrrMsgType::PLAYER_GRENADE_THROW, w.buf);
}

void xrr_send_player_grenade_throw(pcstr section,
                                   float ox, float oy, float oz,
                                   float vx, float vy, float vz)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_session_active()) return;
    if (!section || !section[0]) return;
    mgr->send_player_grenade_throw(section,
                                   Fvector{ox, oy, oz},
                                   Fvector{vx, vy, vz});
}

// Engine-bridge free function — called from Missile.cpp via xrr_engine_bridge.h
void xrr_send_grenade_throw(u32 thrower_id, pcstr section)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr) return;
    if (mgr->is_mirror_client(u16(thrower_id))) return;  // skip mirrors
    CObject* obj = Level().Objects.net_Find(thrower_id);
    CAI_Stalker* st = smart_cast<CAI_Stalker*>(obj);
    if (!st) return;
    // Send computed origin + velocity — already valid from host AI throw decision.
    // Peer uses these directly; no need to recompute throw params on the mirror stalker.
    mgr->send_grenade_throw(thrower_id, section, st->computed_throw_position(), st->throw_velocity());
}

// ── Layer 3: NPC script animation replication ────────────────────────────────

void XrrNetManager::send_npc_script_anim(u32 host_id, LPCSTR anim, u8 flags)
{
    if (!anim || !anim[0]) return;
    u8 name_len = static_cast<u8>(std::min(std::strlen(anim), size_t(255)));
    XrrWriter w;
    w.w_u32(host_id);
    w.w_u8(flags);
    w.w_u8(name_len);
    w.w_raw(anim, name_len);
    send_rpc_all(XrrMsgType::ALIFE_NPC_SCRIPT_ANIM, w.buf);
}

void XrrNetManager::send_npc_script_anim_clear(u32 host_id)
{
    XrrWriter w;
    w.w_u32(host_id);
    w.w_u8(0xFFu);  // sentinel: clear all script animations
    w.w_u8(0u);     // name_len = 0
    send_rpc_all(XrrMsgType::ALIFE_NPC_SCRIPT_ANIM, w.buf);
}

// ── Proxy spawn weapon queue ──────────────────────────────────────────────────
// Lua OnClientReady registers the peer's initial weapon here while the proxy
// stalker is still pending online. xrr_on_object_net_spawn consumes it the moment
// Level().Objects.net_Find can resolve the proxy.

void XrrNetManager::register_proxy_spawn_weapon(u16 proxy_id, u8 slot, pcstr section)
{
    if (!section || slot == 0) return;
    m_proxy_spawn_weapons[proxy_id] = ProxySpawnWeapon{ slot, xr_string(section) };
}

bool XrrNetManager::consume_proxy_spawn_weapon(u16 proxy_id, u8& out_slot, xr_string& out_section)
{
    auto it = m_proxy_spawn_weapons.find(proxy_id);
    if (it == m_proxy_spawn_weapons.end()) return false;
    out_slot    = it->second.slot;
    out_section = it->second.section;
    m_proxy_spawn_weapons.erase(it);
    return true;
}

// ── Engine bridge: object came online ─────────────────────────────────────────
// Replaces RegisterScriptCallback("game_object_on_net_spawn", on_entity_net_spawn)
// from xrr_net_server.script. Three filtering paths:
//   1. queued proxy weapon → equip via ensure_mirror_weapon, do not broadcast
//   2. peer-proxy stalker  → already known to the peer, do not broadcast
//   3. real NPC / monster  → broadcast ALIFE_ENTITY_ONLINE so peers mirror

void xrr_on_object_net_spawn(CGameObject* obj)
{
    if (!obj) return;

    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_session_active() || !mgr->is_host()) return;

    if (smart_cast<CActor*>(obj)) return;
    CCustomMonster* mon = smart_cast<CCustomMonster*>(obj);
    if (!mon) return;

    const u16 host_id = obj->ID();

    // Path 1: peer-proxy with queued initial weapon — equip and stop.
    {
        u8        qslot = 0;
        xr_string qsec;
        if (mgr->consume_proxy_spawn_weapon(host_id, qslot, qsec))
        {
            mgr->ensure_mirror_weapon(host_id, qslot, qsec.c_str());
            return;
        }
    }

    // Path 2: peer proxy without queued weapon — never broadcast.
    if (mgr->is_player_dummy(host_id)) return;

    // Path 3: regular NPC — collect data and broadcast.
    const Fvector& pos = mon->Position();
    u32 lvid = mon->ai_location().level_vertex_id();
    u16 gvid = mon->ai_location().game_vertex_id();

    pcstr section_name = obj->cNameSect().c_str();

    pcstr   weapon_sec  = "";
    u8      active_slot = 0;
    pcstr   visual_name = "";
    pcstr   char_name   = "";

    if (CAI_Stalker* stalker = smart_cast<CAI_Stalker*>(obj))
    {
        if (PIItem item = stalker->inventory().ActiveItem())
            weapon_sec = item->object().cNameSect().c_str();
        active_slot = static_cast<u8>(stalker->inventory().GetActiveSlot());
        visual_name = obj->cNameVisual().c_str();

        if (const CALifeSimulator* alife = ai().get_alife())
        {
            CSE_Abstract* se = alife->objects().object(host_id, true);
            if (auto* trader = smart_cast<CSE_ALifeTraderAbstract*>(se))
                char_name = trader->m_character_name.c_str();
        }
    }

    mgr->rpc_alife_entity_online(host_id, section_name,
                                 pos.x, pos.y, pos.z,
                                 gvid, lvid, /*alive=*/1,
                                 weapon_sec, active_slot,
                                 visual_name, char_name,
                                 /*body_state*/0, /*mental_state*/0, /*movement_type*/0,
                                 /*flags*/0, /*planner_state*/0);
}

// ── Engine bridge: entity died ────────────────────────────────────────────────
// Replaces RegisterScriptCallback("npc_on_death_callback", on_npc_death) from
// xrr_net_server.script. Fires for every CEntityAlive::Die — actor death is
// excluded so vanilla single-player flow is untouched.

void xrr_on_entity_die(CGameObject* victim)
{
    if (!victim) return;
    if (smart_cast<CActor*>(victim)) return;

    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_session_active() || !mgr->is_host()) return;

    // Player dummy death is driven by PLAYER_DIED, not NPC_DIED — skip to avoid
    // double-Die() on peers when the proxy is killed via the PLAYER_DIED handler.
    if (mgr->is_player_dummy_local(victim->ID())) return;

    mgr->rpc_npc_died(victim->ID());
}

// ── Join-time bulk: online entities + inventories → single peer ───────────────
// Replaces the Lua emit_online_entities_to_peer + send_inventories_to_peer pair
// from xrr_net_server.script. Walks Level().Objects directly so there's no
// per-entity Lua round-trip. Inventory packets are sent immediately after the
// entity bulk; the peer's drain_pending_inventories holds them until each
// mirror is online.

namespace {

constexpr u8 PLANNER_PLAYER_DUMMY = 254;  // marker so peer treats this as player avatar
constexpr u8 PLANNER_NPC          = 255;  // generic NPC (real planner state filled by AI broadcast)

// Per-faction proxy sections, defined in
// xrRazom/gamedata/configs/mod_system_xrr_proxy.ltx (DLTX overlay).
// Each variant inherits sim_default_stalker_0 with character_profile = actor_<faction>
// so the proxy spawns with the peer's truthful community (`actor_<faction>`) and
// empty <supplies>. The unsuffixed fallback uses character_profile=default
// (community = stalker) for peers whose faction is unknown / pre-select.
constexpr pcstr PROXY_SECTION_FALLBACK = "stalker_xrr_proxy";

// Whitelist mirrors xrr_proxy LTX variants. Returns a pcstr backed by a thread-unsafe
// static buffer — fine because all callers run on the host's main game thread. Faction
// names match ui_mm_faction_select.script's table_faction keys (without "actor_" prefix).
pcstr proxy_section_for_faction(pcstr faction)
{
    if (!faction || !faction[0]) return PROXY_SECTION_FALLBACK;

    // Accept db.actor:character_community() ("actor_stalker") and the bare key ("stalker").
    if (std::strncmp(faction, "actor_", 6) == 0) faction += 6;

    static const char* const k_known[] = {
        "stalker", "bandit", "dolg", "freedom", "csky", "ecolog",
        "army", "monolith", "renegade", "killer", "greh", "isg", "zombied"
    };
    for (const char* k : k_known)
    {
        if (std::strcmp(faction, k) == 0)
        {
            static char s_buf[64];
            std::snprintf(s_buf, sizeof(s_buf), "stalker_xrr_proxy_%s", k);
            return s_buf;
        }
    }
    return PROXY_SECTION_FALLBACK;
}

// Inventory section filter: weapon, grenade, outfit, helmet, detector, artifact, ammo.
// Matches Lua's serialize_inventory regex set.
bool is_synced_inventory_item(pcstr sec)
{
    if (!sec || !sec[0]) return false;
    auto starts = [&](pcstr p) { return std::strncmp(sec, p, std::strlen(p)) == 0; };
    return starts("wpn_")     || starts("grenade_")
        || starts("outfit_")  || starts("helm_")
        || starts("detector_")|| starts("af_")
        || starts("ammo_");
}

// Compose "section:1:cond" or "section:1" depending on condition.
// Count is always 1 — Lua never emitted real ammo box counts (binding doesn't exist),
// and apply_mirror_inventory ignores the field (one create() per entry).
void append_inventory_entry(xr_string& out, pcstr section, float condition)
{
    if (!out.empty()) out += ',';
    out += section;
    out += ":1";
    if (condition < 0.99f)
    {
        char buf[16];
        std::snprintf(buf, sizeof(buf), ":%.3f", condition);
        out += buf;
    }
}

// Stalker initial AI state for ALIFE_ONLINE_BULK. State stream corrects within ~33ms,
// so accuracy here only matters for the first frame of pose rendering on the peer.
void derive_stalker_initial_state(CAI_Stalker* s, u8& body, u8& mental, u8& movement, u8& flags)
{
    body     = static_cast<u8>(s->movement().body_state());
    mental   = static_cast<u8>(s->movement().mental_state());
    movement = static_cast<u8>(s->movement().movement_type());

    flags = 0;
    if (auto* w = smart_cast<CWeapon*>(s->inventory().ActiveItem()))
    {
        if (w->strapped_mode()) flags |= FLAG_STRAPPED;
        if (w->IsWorking())     flags |= FLAG_FIRING;
    }
}

void serialize_inventory_to_string(CInventoryOwner* owner, xr_string& out)
{
    out.clear();
    if (!owner) return;
    for (PIItem item : owner->inventory().m_all)
    {
        if (!item) continue;
        pcstr sec = item->object().cNameSect().c_str();
        if (!is_synced_inventory_item(sec)) continue;
        append_inventory_entry(out, sec, item->GetCondition());
    }
}

} // namespace

void XrrNetManager::emit_join_sync_to(u64 peer_netid)
{
    if (!is_host() || !is_session_active() || !g_pGameLevel) return;

    CObjectList& list = Level().Objects;
    const u32    n    = list.o_count();

    // ── Phase 1: ALIFE_ONLINE_BULK ───────────────────────────────────────────
    begin_online_bulk(peer_netid);
    u32 bulk_count = 0;

    for (u32 i = 0; i < n; ++i)
    {
        CObject* o = list.o_get_by_iterator(i);
        if (!o) continue;
        if (smart_cast<CActor*>(o)) continue;

        CCustomMonster* mon = smart_cast<CCustomMonster*>(o);
        if (!mon) continue;

        const u16 host_id = o->ID();
        if (is_player_dummy(host_id)) continue;  // peer's own proxy — never echo back

        const Fvector& pos     = mon->Position();
        const u32      lvid    = mon->ai_location().level_vertex_id();
        const u16      gvid    = mon->ai_location().game_vertex_id();
        const u8       alive   = mon->g_Alive() ? 1 : 0;
        pcstr          section = o->cNameSect().c_str();

        pcstr weapon_sec  = "";
        u8    active_slot = 0;
        pcstr visual_name = "";
        pcstr char_name   = "";
        u8    body_state = 0, mental_state = 0, movement_type = 0, flags = 0;
        u8    planner_state  = PLANNER_NPC;
        u8    invulnerable   = mon->invulnerable() ? 1 : 0;

        if (CAI_Stalker* st = smart_cast<CAI_Stalker*>(o))
        {
            if (PIItem item = st->inventory().ActiveItem())
                weapon_sec = item->object().cNameSect().c_str();
            active_slot = static_cast<u8>(st->inventory().GetActiveSlot());
            visual_name = o->cNameVisual().c_str();

            if (const CALifeSimulator* alife = ai().get_alife())
            {
                CSE_Abstract* se = alife->objects().object(host_id, true);
                if (auto* trader = smart_cast<CSE_ALifeTraderAbstract*>(se))
                    char_name = trader->m_character_name.c_str();
            }

            derive_stalker_initial_state(st, body_state, mental_state, movement_type, flags);
        }

        add_online_entity(peer_netid, host_id, section,
                          pos.x, pos.y, pos.z, gvid, lvid, alive,
                          weapon_sec, active_slot,
                          visual_name, char_name,
                          body_state, mental_state, movement_type, flags, planner_state,
                          invulnerable);
        ++bulk_count;
    }

    // Host actor as a player-dummy proxy entry so the peer sees the host avatar.
    if (CActor* a = smart_cast<CActor*>(Level().CurrentEntity()))
    {
        if (a->g_Alive())
        {
            const Fvector& pos  = a->Position();
            const u32      lvid = a->ai_location().level_vertex_id();
            const u16      gvid = a->ai_location().game_vertex_id();

            pcstr visual_name = a->cNameVisual().c_str();
            pcstr weapon_sec  = "";
            u8    active_slot = static_cast<u8>(a->inventory().GetActiveSlot());
            if (PIItem item = a->inventory().ActiveItem())
                weapon_sec = item->object().cNameSect().c_str();

            // Use the host's own nickname rather than the actor CSE's
            // m_character_name — the latter is the actor section's default
            // ("Marked One" etc.), not the player's chosen handle.
            pcstr char_name = get_nickname();

            // Host actor's community is "actor_<faction>" (set by faction-select).
            // Pick the matching proxy section so peer mirror's community lines up
            // with what host-side NPCs already see.
            pcstr host_faction = "";
            if (auto* iown = smart_cast<CInventoryOwner*>(a))
                host_faction = *iown->CharacterInfo().Community().id();

            add_online_entity(peer_netid, a->ID(), proxy_section_for_faction(host_faction),
                              pos.x, pos.y, pos.z, gvid, lvid, /*alive=*/1,
                              weapon_sec, active_slot,
                              visual_name, char_name,
                              /*body*/1, /*mental*/1, /*movement*/2,
                              /*flags*/0, PLANNER_PLAYER_DUMMY);
            ++bulk_count;
        }
    }

    flush_online_bulk(peer_netid);
    Msg("[xrRazom][Server] EmitJoinSync: %u entities → peer %llu", bulk_count, peer_netid);

    // ── Phase 2: per-stalker inventory ───────────────────────────────────────
    // Sent immediately; the peer queues each packet until its mirror is online
    // (drain_pending_inventories runs every tick).
    u32 inv_count = 0;
    for (u32 i = 0; i < n; ++i)
    {
        CObject* o = list.o_get_by_iterator(i);
        if (!o) continue;
        if (smart_cast<CActor*>(o)) continue;

        CAI_Stalker* st = smart_cast<CAI_Stalker*>(o);
        if (!st) continue;

        const u16 host_id = o->ID();
        if (is_player_dummy(host_id)) continue;

        xr_string items;
        serialize_inventory_to_string(static_cast<CInventoryOwner*>(st), items);
        if (items.empty()) continue;

        // client_id is unknown to the host (peer assigns it on receive); send 0
        // and let the peer resolve via mirror_client_id(host_id).
        send_npc_inventory(peer_netid, host_id, /*client_id*/0, items.c_str());
        ++inv_count;
    }
    Msg("[xrRazom][Server] EmitJoinSync: inventory for %u stalkers → peer %llu", inv_count, peer_netid);
}

// ── Peer proxy lifecycle (host side) ──────────────────────────────────────────
// Spawn: creates the server entity, sets nickname/visual on the CSE before it
// goes online, registers it as a player dummy, queues the initial weapon, and
// fires a full PLAYER_STATE so the peer doesn't wait up to ~2s for the heartbeat.
// Release: tears all of the above down on disconnect.

void XrrNetManager::spawn_peer_proxy(u64 peer_netid, pcstr nickname, pcstr visual,
                                     pcstr faction, pcstr weapon_section, u8 active_slot,
                                     float x, float y, float z, u32 lvid, u32 gvid)
{
    if (!is_host() || !is_session_active() || !g_pGameLevel) return;

    CALifeSimulator* alife = const_cast<CALifeSimulator*>(ai().get_alife());
    if (!alife) return;

    pcstr proxy_section = proxy_section_for_faction(faction);

    Fvector pos; pos.set(x, y, z);
    CSE_Abstract* se = alife->spawn_item(proxy_section, pos, lvid, gvid, ALife::_OBJECT_ID(-1));
    if (!se)
    {
        Msg("![xrRazom][Server] spawn_peer_proxy: alife create failed for peer %llu", peer_netid);
        return;
    }

    const u16 proxy_id = se->ID;

    // Set character name on the trader CSE so the host UI shows the peer's nickname.
    if (nickname && nickname[0])
    {
        if (auto* trader = smart_cast<CSE_ALifeTraderAbstract*>(se))
        {
            trader->m_character_name_str = nickname;
            trader->m_character_name     = TranslateName(nickname);
        }
    }

    // Set visual on the CSE before net_Spawn so the proxy comes online wearing
    // the peer's selected outfit instead of the section default.
    if (visual && visual[0])
    {
        if (auto* sev = smart_cast<CSE_Visual*>(se))
            sev->set_visual(visual, false);
    }

    register_player_dummy(peer_netid, proxy_id, proxy_id);

    if (weapon_section && weapon_section[0] && active_slot > 0)
        register_proxy_spawn_weapon(proxy_id, active_slot, weapon_section);

    // Push host's current actor state immediately — peer renders the host avatar
    // at the correct pose without waiting for the ~2s heartbeat.
    xrr_player_sync_send_full(this, peer_netid);

    Msg("[xrRazom][Server] Spawned peer proxy id=%u nick=%s section=%s for peer %llu",
        proxy_id, nickname ? nickname : "?", proxy_section, peer_netid);
}

void XrrNetManager::release_peer_proxy(u64 peer_netid)
{
    if (!is_host()) return;

    const u32 host_id = player_dummy_host_id(peer_netid);
    if (host_id == 0)
    {
        // No proxy was registered (peer disconnected before reaching CLIENT_READY).
        release_player_dummy(peer_netid);  // idempotent — clears any partial state
        return;
    }

    // Release the alife server entity. For online entities, alife->release(...)
    // is a no-op for our needs — the script-side alife:release() actually sends
    // a GE_DESTROY event (see CALifeSimulator__release in alife_simulator_script.cpp).
    // We replicate that hack here so the proxy actually leaves the world.
    if (const CALifeSimulator* ca = ai().get_alife())
    {
        if (CSE_Abstract* se = ca->objects().object(static_cast<u16>(host_id), true))
        {
            CSE_ALifeObject* alo = smart_cast<CSE_ALifeObject*>(se);
            if (alo && !alo->m_bOnline)
            {
                CALifeSimulator* a = const_cast<CALifeSimulator*>(ca);
                a->release(se, true);
            }
            else
            {
                // Destroy inventory children first. Forced GE_DESTROY on an online
                // stalker bypasses the death-and-drop path, so any items still parented
                // to the proxy (mirror weapons, knife, addons) would trigger
                // "incorrect destroy sequence" in setDestroy. Send GE_DESTROY for each
                // child up front. Iterate a copy because the children vector mutates
                // as releases are processed.
                const xr_vector<u16> children_copy = se->children;
                for (u16 child_id : children_copy)
                {
                    NET_Packet child_pk;
                    child_pk.w_begin(M_EVENT);
                    child_pk.w_u32(Level().timeServer());
                    child_pk.w_u16(GE_DESTROY);
                    child_pk.w_u16(child_id);
                    Level().Send(child_pk, net_flags(TRUE, TRUE));
                }

                NET_Packet packet;
                packet.w_begin(M_EVENT);
                packet.w_u32(Level().timeServer());
                packet.w_u16(GE_DESTROY);
                packet.w_u16(static_cast<u16>(host_id));
                Level().Send(packet, net_flags(TRUE, TRUE));
            }
        }
    }

    // Notify peers so their mirror copies of this proxy go away too.
    rpc_entity_released(host_id);

    // Drop the player-dummy registration and any queued initial weapon.
    release_player_dummy(peer_netid);
    m_proxy_spawn_weapons.erase(static_cast<u16>(host_id));

    Msg("[xrRazom][Server] Released peer proxy id=%u for peer %llu", host_id, peer_netid);
}
