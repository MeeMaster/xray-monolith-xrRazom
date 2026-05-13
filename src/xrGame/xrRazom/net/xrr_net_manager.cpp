#include "stdafx.h"
#include "pch_script.h"
#include "xrr_net_manager.h"
#include "xrr_net_handshake.h"
#include "xrr_net_rpc.h"
#include "../core/xrr_lua_call.h"
#include "../player/xrr_player_sync.h"
#include "../player/xrr_player_lean.h"
#include "../sync/xrr_pda_sync.h"
#include "../sync/xrr_container_sync.h"
#include "../sync/xrr_world_items.h"
#include "../sync/xrr_destroyable_sync.h"
#include "../sync/xrr_npc_lock.h"
#include "../sync/xrr_trade_sync.h"
#include "../sync/xrr_artifact_sync.h"
#include "../sync/xrr_telekinesis_sync.h"
#include "../sync/xrr_physics_sync.h"
#include "../mirror/xrr_mirror_apply.h"
#include "xrr_rpc_monster_ability.h"
#include "Level.h"
#include "Actor.h"
#include "Inventory.h"
#include "InventoryOwner.h"
#include "Weapon.h"
#include "actor_defs.h"
#include "ai_object_location.h"
#include "CustomMonster.h"  // smart_cast + invulnerable() for set_friendly_fire apply
#include "ai_space.h"
#include "alife_simulator.h"
#include "alife_object_registry.h"
#include "xrServer.h"
#include "xrMessages.h"
#include "xrServer_Objects_ALife_Items.h"
#include "map_manager.h"
#include "map_location.h"
#include "script_engine.h"
#include "xrServer_Objects_ALife_Monsters.h"
#include "../core/xrr_buf.h"
#include <steam/isteamuser.h>
#include <steam/isteamfriends.h>
#include <steam/isteamnetworkingsockets.h>
#include <steam/isteamnetworkingutils.h>
#include <steam/steamnetworkingtypes.h>
#include <algorithm>
#include <random>
#include <chrono>

XrrNetManager* XrrNetManager::s_instance = nullptr;

// Defined in MainMenu.cpp — restores seqFrame/pause if menu was open before first peer.
extern void xrr_net_unpause_for_multiplayer();
extern string_path g_last_saved_game;

// Standalone GNS requires one-time init after SteamAPI_Init().
// Called lazily from start_host/start_host_lan, not at engine startup.
extern "C" bool GameNetworkingSockets_Init(const SteamNetworkingIdentity*, SteamNetworkingErrMsg*);
static void ensure_gns_initialized()
{
    static bool s_done = false;
    if (s_done) return;
    SteamNetworkingErrMsg errMsg;
    if (GameNetworkingSockets_Init(nullptr, &errMsg))
        Msg("[xrRazom] GameNetworkingSockets_Init OK");
    else
        Msg("[xrRazom] GameNetworkingSockets_Init FAILED: %s", errMsg);
    s_done = true;
}

// ── Singleton ─────────────────────────────────────────────────────────────────

void XrrNetManager::init_gns()
{
    ensure_gns_initialized();
    // Registered here (member context) so we can access private s_on_connection_changed.
    // Delivered via RunCallbacks() — poll_loop() covers the main-menu case.
    SteamNetworkingUtils()->SetGlobalConfigValuePtr(
        k_ESteamNetworkingConfig_Callback_ConnectionStatusChanged,
        reinterpret_cast<void*>(&XrrNetManager::s_on_connection_changed));
}

XrrNetManager* XrrNetManager::instance()
{
    if (!s_instance) s_instance = new XrrNetManager();
    return s_instance;
}

void XrrNetManager::destroy()
{
    delete s_instance;
    s_instance = nullptr;
}

static u64 load_or_create_lan_id()
{
    string_path path;
    xr_strcpy(path, FS.get_path("$app_data_root$")->m_Path);
    xr_strcat(path, "xrrazom_lan_id.bin");

    // IDs must fit in a 53-bit double mantissa so they round-trip through Lua unchanged.
    // Mask to 48 bits (max 281474976710656, well within 2^53 = 9007199254740992).
    static const u64 k_id_mask = 0x0000FFFFFFFFFFFFull;

    FILE* f = fopen(path, "rb");
    if (f)
    {
        u64 id = 0;
        fread(&id, sizeof(id), 1, f);
        fclose(f);
        if (id != 0 && id <= k_id_mask) return id;
    }

    std::random_device rd;
    std::mt19937_64    gen(rd());
    u64 id = (gen() & k_id_mask) | 1ull; // |1 ensures nonzero

    f = fopen(path, "wb");
    if (f)
    {
        fwrite(&id, sizeof(id), 1, f);
        fclose(f);
    }
    return id;
}

XrrNetManager::XrrNetManager()
{
    m_lan_id = load_or_create_lan_id();
    Msg("[xrRazom] LAN peer ID: %llu", m_lan_id);

    auto* f    = SteamFriends();
    m_nickname = f ? f->GetPersonaName() : "Player";

    m_gns_poll_running = true;
    m_gns_poll_thread  = std::thread(&XrrNetManager::poll_loop, this);
}

XrrNetManager::~XrrNetManager()
{
    m_gns_poll_running = false;
    if (m_gns_poll_thread.joinable())
        m_gns_poll_thread.join();
}

void XrrNetManager::poll_loop()
{
    while (m_gns_poll_running.load(std::memory_order_relaxed))
    {
        if (auto* sockets = SteamNetworkingSockets())
            sockets->RunCallbacks();

        // Drain hello — set by on_connection_changed, sent here outside the callback.
        u32 conn = m_pending_hello_conn.exchange(k_HSteamNetConnection_Invalid);
        if (conn != k_HSteamNetConnection_Invalid)
        {
            xrr_send_hello(static_cast<HSteamNetConnection>(conn),
                           get_my_snetid(), m_nickname.c_str());
            Msg("[xrRazom] Connected to host, HELLO sent");
            m_pending_client_connected = true;
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
}

// ── Steam accessors ───────────────────────────────────────────────────────────

u64 XrrNetManager::get_my_snetid() const
{
    if (!m_is_lan)
    {
        auto* u = SteamUser();
        if (u)
        {
            u64 id = u->GetSteamID().ConvertToUint64();
            if (id != 0) return id;
        }
    }
    return m_lan_id;
}

pcstr XrrNetManager::get_nickname() const
{
    return m_nickname.c_str();
}

void XrrNetManager::set_nickname(pcstr name)
{
    m_nickname = (name && *name) ? name : "Player";
}

bool XrrNetManager::has_peer_data_lua(pcstr nickname) const
{
    const PeerPlayerData* pd = m_peer_db.find(nickname);
    return pd && pd->has_character;
}

// ── Settings (plain setters — no GNS side effects per RE findings) ────────────

void XrrNetManager::set_game_loaded(bool loaded)
{
    bool was = m_game_loaded;
    m_game_loaded = loaded;
    Msg("[xrRazom] set_game_loaded(%s)  was=%s  queue=%u  is_host=%d",
        loaded ? "true" : "false", was ? "true" : "false",
        (u32)m_rpc.queue_size(), (int)m_is_host);
    if (loaded)
    {
        CActor* actor = Actor();
        u32 money = actor ? actor->get_money() : 0;
        Msg("[xrRazom] set_game_loaded(true): actor money=%u, pending_restore_money=%u, pending_inv=%u",
            money, m_pending_restore_money, (u32)m_pending_restore_inventory.size());

        // Release stale proxy entities. Normally offline after a level transition;
        // may still be online during same-level save reloads.
        if (!m_stale_proxy_host_ids.empty())
        {
            if (const CALifeSimulator* ca = ai().get_alife())
            {
                CALifeSimulator* a = const_cast<CALifeSimulator*>(ca);
                for (u32 hid : m_stale_proxy_host_ids)
                {
                    CSE_Abstract* se = ca->objects().object(static_cast<u16>(hid), true);
                    if (!se) continue;
                    CSE_ALifeObject* ao = smart_cast<CSE_ALifeObject*>(se);
                    if (ao && ao->m_bOnline && g_pGameLevel)
                    {
                        NET_Packet P;
                        P.w_begin(M_EVENT);
                        P.w_u32(Level().timeServer());
                        P.w_u16(GE_DESTROY);
                        P.w_u16(static_cast<u16>(hid));
                        Level().Send(P, net_flags(TRUE, TRUE));
                        Msg("[xrRazom] GE_DESTROY stale online proxy id=%u", hid);
                    }
                    else
                    {
                        a->release(se, true);
                        Msg("[xrRazom] Released stale proxy id=%u", hid);
                    }
                }
            }
            m_stale_proxy_host_ids.clear();
        }

        // Release stale mirror NPC entities + their children (peer-side).
        // Children = default loadout items the engine spawns from the NPC's
        // section config. If not released they orphan in the alife DB, get
        // saved in autosave, and accumulate across transitions → OOM.
        if (!m_stale_mirror_client_ids.empty())
        {
            if (const CALifeSimulator* ca = ai().get_alife())
            {
                CALifeSimulator* a = const_cast<CALifeSimulator*>(ca);
                for (u16 cid : m_stale_mirror_client_ids)
                {
                    CSE_Abstract* se = ca->objects().object(cid, true);
                    if (!se) continue;
                    CSE_ALifeObject* ao = smart_cast<CSE_ALifeObject*>(se);
                    if (ao && ao->m_bOnline && g_pGameLevel)
                    {
                        NET_Packet P;
                        P.w_begin(M_EVENT);
                        P.w_u32(Level().timeServer());
                        P.w_u16(GE_DESTROY);
                        P.w_u16(cid);
                        Level().Send(P, net_flags(TRUE, TRUE));
                        Msg("[xrRazom] GE_DESTROY stale online mirror id=%u", cid);
                    }
                    else
                    {
                        const xr_vector<u16> children_copy = se->children;
                        for (u16 child_id : children_copy)
                        {
                            CSE_Abstract* child_se = ca->objects().object(child_id, true);
                            if (child_se) a->release(child_se, true);
                        }
                        a->release(se, true);
                        Msg("[xrRazom] Released stale mirror id=%u children=%u",
                            cid, (u32)children_copy.size());
                    }
                }
            }
            m_stale_mirror_client_ids.clear();
        }
    }
    if (!loaded)
    {
        clear_pending_join();
        m_ai_broadcast.reset();   // drop cached state so first tick after load does a full send
        m_phys_broadcast.reset(); // drop tracked physics objects
        xrr_player_sync_reset();  // reset baseline so next tick sends a full heartbeat, not a delta
    }
}
void XrrNetManager::collect_stale_mirrors()
{
    const auto& ids = m_mirrors.client_ids();
    m_stale_mirror_client_ids.reserve(m_stale_mirror_client_ids.size() + ids.size());
    for (u16 id : ids)
        m_stale_mirror_client_ids.push_back(id);
}

void XrrNetManager::set_max_players(int n)            { m_max_players = n; }
void XrrNetManager::set_friendly_fire(bool enabled)
{
    if (m_friendly_fire == enabled) return;
    m_friendly_fire = enabled;
    Msg("[xrRazom] friendly_fire = %s", enabled ? "on" : "off");

    // Apply to currently-spawned player dummies. invulnerable() is the only knob;
    // FF on makes dummies vulnerable, FF off restores invulnerability. Setter's
    // own guard already ignores false-writes when FF is off, so we set explicitly
    // to override regardless of cached state.
    if (!g_pGameLevel) return;
    CObjectList& list = Level().Objects;
    const u32    n    = list.o_count();
    for (u32 i = 0; i < n; ++i)
    {
        CObject* o = list.o_get_by_iterator(i);
        if (!o) continue;
        if (!is_player_dummy_local(o->ID())) continue;
        if (auto* mon = smart_cast<CCustomMonster*>(o))
            mon->invulnerable(!enabled);
    }
}
void XrrNetManager::set_draw_player_marks(bool, bool) {}

// ── ID translation ────────────────────────────────────────────────────────────

u16 XrrNetManager::get_local_id_by_server_id(u16 server_id) const
{
    return m_players.local_id(server_id);
}

u16 XrrNetManager::get_server_id_by_local_id(u16 local_id) const
{
    return m_players.server_id(local_id);
}

// ── Tick ──────────────────────────────────────────────────────────────────────

void XrrNetManager::update(lua_State* L)
{
    if (!m_L && L) m_L = L;

    // RunCallbacks() is owned by poll_loop() — calling it here concurrently is unsafe.
    // Drain peer disconnects queued from the GNS callback thread.
    xr_vector<u64> discs;
    {
        std::lock_guard<std::mutex> lk(m_pending_disc_mutex);
        std::swap(discs, m_pending_disconnects);
    }
    for (u64 netid : discs)
    {
        xr_string nick = m_players.peer_nickname(netid);

        // Release any NPC locks held by this peer.
        for (const auto& p : m_players.peers())
        {
            if (p.netid == netid)
            {
                xrr_npc_lock_release_all(p.conn);
                break;
            }
        }

        m_peer_db.mark_disconnected(nick.c_str());
        m_players.remove_peer(netid);
        if (L)
        {
            lua_pushnumber(L, static_cast<lua_Number>(netid));
            lua_pushstring(L, nick.c_str());
            xrr_lua_call_safe(L, "OnPlayerDisconnected", 2);
        }
    }

    // Notify Lua when client connection is established.
    if (m_pending_client_connected.exchange(false) && L)
    {
        lua_pushboolean(L, false);
        xrr_lua_call_safe(L, "OnConnected", 1);
    }

    // Peer: host closed connection — run full session cleanup on main thread.
    // SESSION_RESET may have already run Lua cleanup, but the C++ state still
    // needs resetting. end_session() is idempotent for already-closed connections.
    if (m_pending_session_lost.exchange(false))
    {
        Msg("[xrRazom] session lost — running end_session on main thread");
        end_session();
        if (m_L)
            xrr_lua_call_safe(m_L, "OnSessionLost", 0);
        return;
    }

    // Pull inbound GNS messages — server side (all clients via poll group).
    if (m_poll_group != k_HSteamNetPollGroup_Invalid)
    {
        SteamNetworkingMessage_t* msgs[64];
        int n = SteamNetworkingSockets()->ReceiveMessagesOnPollGroup(m_poll_group, msgs, 64);
        for (int i = 0; i < n; ++i)
        {
            auto* msg = msgs[i];
            if (msg->m_cbSize > 0)
            {
                const u8 type_byte = *static_cast<const u8*>(msg->m_pData);
                if (static_cast<XrrMsgType>(type_byte) == XrrMsgType::HELLO)
                {
                    const auto* p = static_cast<const u8*>(msg->m_pData);
                    xr_vector<u8> raw;
                    raw.assign(p, p + msg->m_cbSize);
                    xrr_on_hello_received(L, msg->m_conn, raw, *this);
                }
                else
                    m_rpc.enqueue(msg->m_conn, msg->m_pData, static_cast<u32>(msg->m_cbSize));
            }
            msg->Release();
        }
    }

    // Pull inbound GNS messages — client side (from host).
    // Drain fully: loop until the buffer isn't full, so join sentinels
    // (JOIN_PRE_COMPLETE) aren't stuck behind a backlog.
    if (m_client.is_connected())
    {
        for (;;)
        {
            SteamNetworkingMessage_t* msgs[64];
            int n = SteamNetworkingSockets()->ReceiveMessagesOnConnection(
                m_client.connection(), msgs, 64);
            for (int i = 0; i < n; ++i)
            {
                m_rpc.enqueue(msgs[i]->m_conn,
                              msgs[i]->m_pData,
                              static_cast<u32>(msgs[i]->m_cbSize));
                msgs[i]->Release();
            }
            if (n < 64) break;
        }
    }

    // Join-flow messages (SHOW_START, LOAD_LEVEL, SESSION_RESET) must be
    // processable from the main menu where m_game_loaded is false.
    // Drain them before the game-loaded gate so the peer can receive
    // the host's level info and show faction UI.
    m_rpc.dispatch_pending_join(L);

    // Gate: hold gameplay messages while the level is loading.
    if (m_game_loaded)
    {
        // One-shot: restore inventory received in LOAD_LEVEL for returning peers.
        if (!m_pending_restore_inventory.empty() || m_pending_restore_money > 0
            || m_has_pending_quickslots)
            try_restore_pending_inventory();

        // Deferred equip: items need a frame to arrive via Process_spawn.
        if (m_pending_equip_frames > 0 || m_pending_holster_frames > 0)
            try_deferred_equip();

        m_rpc.dispatch_pending(L);
        m_mirrors.drain_pending_mirror_spawns();
        m_mirrors.drain_pending_mirror_setups();
        m_mirrors.drain_pending_slot_activations();
        m_mirrors.drain_pending_torch_switches();
        m_mirrors.drain_pending_grenades();
        drain_pending_inventories();
        xrr_player_sync_poll_equipped(this);
        xrr_player_quickslots_poll(this);
        xrr_tick_gravi_waves();
        xrr_tick_container_refresh();
        xrr_tick_pending_item_props();
        xrr_world_items_update();
        xrr_npc_lock_tick();
        xrr_tick_trade_open();
        xrr_tick_pending_trader_stock();
        xrr_tick_restock_diffs();
    }

    // Host-side AI state broadcast — run after RPC dispatch so any new mirror registrations
    // from ALIFE_ENTITY_ONLINE are processed before the next harvest iteration.
    if (m_is_host && m_game_loaded && !m_players.peers().empty())
    {
        m_ai_broadcast.on_host_tick(Device.dwTimeDelta, this);
        m_phys_broadcast.on_host_tick(Device.dwTimeDelta, this);
        xrr_artifact_pos_host_tick(Device.dwTimeDelta, this);
    }

    // Peer-side physics scan — detect objects the peer pushed so host can replicate.
    if (!m_is_host && m_game_loaded && m_client.is_connected())
    {
        m_phys_broadcast.on_peer_tick(Device.dwTimeDelta, this);
        xrr_tele_peer_frame_update(Device.fTimeDelta);
    }

    // Player state sync — both host and peers send their own state.
    if (m_game_loaded && (m_is_host || m_client.is_connected()))
        xrr_player_sync_tick(this);

    // Peer-side inventory snapshot heartbeat (30 s).
    if (m_game_loaded && !m_is_host && m_client.is_connected())
        xrr_player_inventory_tick(this);

    // PDA / map-spot sync per-tick (faction render, retry queues, host flush).
    // Skeleton today; commit 2 fills in the bodies.
    XrrPdaSync::update();

    // Unpause game if menu was already open when the first peer connected.
    bool has_peers = !m_players.peers().empty();
    if (m_is_host && !m_had_peers && has_peers)
        xrr_net_unpause_for_multiplayer();
    m_had_peers = has_peers;
}

void XrrNetManager::tick()
{
    lua_State* L = ai().script_engine().lua();
    if (L) update(L);
}

// ── block_info_portion (host-only guard, no wire message) ─────────────────────

void XrrNetManager::block_info_portion(pcstr name)
{
    m_blocked_info_portions.emplace_back(name);
}

// ── Pending join ──────────────────────────────────────────────────────────────

void XrrNetManager::set_pending_join(pcstr level, u32 lvid, u32 gvid, float x, float y, float z)
{
    m_pending_join_level = level ? level : "";
    m_pending_join_lvid  = lvid;
    m_pending_join_gvid  = gvid;
    m_pending_join_x     = x;
    m_pending_join_y     = y;
    m_pending_join_z     = z;
}

void XrrNetManager::clear_pending_join()
{
    m_pending_join_level.clear();
    m_pending_join_lvid = 0;
    m_pending_join_gvid = 0;
    m_pending_join_x = m_pending_join_y = m_pending_join_z = 0.f;
}

bool XrrNetManager::has_pending_join() const
{
    return !m_pending_join_level.empty();
}

// ── Pending inventory restore ────────────────────────────────────────────────

void XrrNetManager::set_pending_restore(xr_vector<PeerInventoryItem>&& inv, u32 money,
                                        pcstr armor, pcstr weapon, u8 slot, pcstr helmet)
{
    m_pending_restore_inventory = std::move(inv);
    m_pending_restore_money     = money;
    m_pending_equip_armor       = armor  ? armor  : "";
    m_pending_equip_weapon      = weapon ? weapon : "";
    m_pending_equip_helmet      = helmet ? helmet : "";
    m_pending_equip_slot        = slot;
}

void XrrNetManager::set_pending_quickslots(const xr_string slots[4])
{
    for (int i = 0; i < 4; ++i)
        m_pending_quickslots[i] = slots[i];
    m_has_pending_quickslots = true;
}

void XrrNetManager::clear_pending_restore()
{
    m_pending_restore_inventory.clear();
    m_pending_restore_money = 0;
    m_pending_equip_armor.clear();
    m_pending_equip_weapon.clear();
    m_pending_equip_helmet.clear();
    m_pending_equip_slot  = 0;
    m_pending_equip_frames  = 0;
    m_pending_holster_frames = 0;
    m_pending_slot_assignments.clear();
    for (int i = 0; i < 4; ++i)
        m_pending_quickslots[i].clear();
    m_has_pending_quickslots = false;
}

void XrrNetManager::try_restore_pending_inventory()
{
    if (m_pending_restore_inventory.empty() && m_pending_restore_money == 0)
        return;

    CActor* actor = Actor();
    if (!actor || !actor->g_Alive()) return;
    if (!ai().get_alife()) return;

    CALifeSimulatorBase* alife = const_cast<CALifeSimulator*>(ai().get_alife());
    const Fvector& pos = actor->Position();
    u32 lvid = actor->ai_location().level_vertex_id();
    GameGraph::_GRAPH_ID gvid = actor->ai_location().game_vertex_id();
    u16 parent_id = actor->ID();

    if (m_pending_restore_money > 0)
    {
        actor->set_money(m_pending_restore_money, false);
        Msg("[xrRazom] Inventory restore: set money to %u", m_pending_restore_money);
    }

    u32 spawned = 0;
    for (const auto& item : m_pending_restore_inventory)
    {
        // Actor is online — must use Process_spawn path (same as Lua alife():create)
        NET_Packet packet;
        packet.w_begin(M_SPAWN);
        packet.w_stringZ(item.section.c_str());

        CSE_Abstract* tmp = alife->spawn_item(
            item.section.c_str(), pos, lvid, gvid, parent_id, false);
        if (!tmp) continue;

        if (CSE_ALifeInventoryItem* ii = tmp->cast_inventory_item())
        {
            ii->m_fCondition = item.condition;
            for (const auto& upg : item.upgrades)
                ii->add_upgrade(upg.c_str());
        }

        if (CSE_ALifeItemAmmo* ammo_se = tmp->cast_item_ammo())
            ammo_se->a_elapsed = item.count;
        else if (CSE_ALifeItemWeapon* wpn_se = tmp->cast_item_weapon())
        {
            wpn_se->a_elapsed = item.ammo_elapsed;
            wpn_se->m_addon_flags.assign(item.addon_state);
        }

        tmp->Spawn_Write(packet, FALSE);
        alife->server().FreeID(tmp->ID, 0);
        F_entity_Destroy(tmp);

        ClientID clientID;
        clientID.set(0xffff);

        u16 dummy;
        packet.r_begin(dummy);
        VERIFY(dummy == M_SPAWN);

        CSE_Abstract* se = alife->server().Process_spawn(packet, clientID);
        if (se) ++spawned;
    }

    Msg("[xrRazom] Inventory restore: spawned %u items from %u entries",
        spawned, (u32)m_pending_restore_inventory.size());

    m_pending_slot_assignments.clear();
    for (const auto& item : m_pending_restore_inventory)
    {
        if (item.place == 1 || item.place == 2) // eItemPlaceSlot or eItemPlaceBelt
            m_pending_slot_assignments.push_back({item.section, item.slot, item.place});
    }
    if (!m_pending_slot_assignments.empty())
        Msg("[xrRazom] Saved %u slot/belt assignments for deferred equip",
            (u32)m_pending_slot_assignments.size());

    m_pending_restore_inventory.clear();
    m_pending_restore_money = 0;

    // Apply deferred quickslots — must happen AFTER actor spawn so CActor::load
    // (which reads from save/user.ltx) doesn't overwrite our values.
    if (m_has_pending_quickslots)
    {
        for (int i = 0; i < 4; ++i)
        {
            xr_strcpy(ACTOR_DEFS::g_quick_use_slots[i],
                       sizeof(ACTOR_DEFS::g_quick_use_slots[i]),
                       m_pending_quickslots[i].c_str());
            m_pending_quickslots[i].clear();
        }
        m_has_pending_quickslots = false;
        Msg("[xrRazom] Quickslots restored: [%s] [%s] [%s] [%s]",
            ACTOR_DEFS::g_quick_use_slots[0], ACTOR_DEFS::g_quick_use_slots[1],
            ACTOR_DEFS::g_quick_use_slots[2], ACTOR_DEFS::g_quick_use_slots[3]);
    }

    // Always start deferred equip countdown — even with empty weapon/armor/helmet
    // the un-slot window needs to run to undo Process_spawn auto-equip.
    m_pending_equip_frames = 3;
}

void XrrNetManager::try_deferred_equip()
{
    // ── Persistent weapon un-slot window ─────────────────────────────────────
    // Items arrive via Process_spawn over many frames. Each weapon triggers
    // CInventory::Slot auto-slot + auto-activate (SelectBestWeapon). Un-slot
    // late-arriving weapons from slots that have no saved assignment.
    if (m_pending_holster_frames > 0)
    {
        --m_pending_holster_frames;
        CActor* actor = Actor();
        if (actor && actor->g_Alive())
        {
            CInventory& inv = actor->inventory();
            for (u16 s = KNIFE_SLOT; s <= inv.LastSlot(); ++s)
            {
                bool has_assignment = false;
                for (const auto& a : m_pending_slot_assignments)
                    if (a.place == 1 && a.slot == s) { has_assignment = true; break; }
                if (has_assignment) continue;

                PIItem si = inv.ItemFromSlot(s);
                if (!si) continue;
                if (smart_cast<CWeapon*>(&si->object()))
                {
                    inv.Ruck(si);
                    Msg("[xrRazom] Holster window: moved %s from slot %u to ruck",
                        si->object().cNameSect().c_str(), s);
                }
            }
        }
        if (m_pending_holster_frames == 0)
        {
            m_pending_slot_assignments.clear();
            m_pending_equip_slot = 0;
            // Trigger immediate inventory snapshot so host PeerDb gets correct
            // place/slot values for all items (including backpack, belt artifacts).
            m_player_sync.inv_send_accum_ms = 30000;
        }
    }

    // ── One-shot equip pass (fires once at frame countdown == 0) ─────────────
    if (m_pending_equip_frames <= 0) return;
    if (--m_pending_equip_frames > 0) return;

    CActor* actor = Actor();
    if (!actor || !actor->g_Alive()) return;

    CInventory& inv = actor->inventory();

    // Phase 1: Un-slot all items from all slots → ruck (deterministic state).
    u32 cleared = 0;
    for (u16 s = KNIFE_SLOT; s <= inv.LastSlot(); ++s)
    {
        PIItem si = inv.ItemFromSlot(s);
        if (si)
        {
            inv.Ruck(si);
            ++cleared;
        }
    }

    // Phase 2a: Slot items first — outfit must be equipped before belt (BeltWidth
    // depends on outfit), so all slot assignments run before any belt assignment.
    u32 slotted = 0, belted = 0;
    for (const auto& a : m_pending_slot_assignments)
    {
        if (a.place != 1) continue; // eItemPlaceSlot only
        for (PIItem pi : inv.m_all)
        {
            if (!pi) continue;
            if (a.section != pi->object().cNameSect().c_str()) continue;
            if (pi->CurrPlace() == eItemPlaceSlot) continue;
            bool activate = (a.slot == m_pending_equip_slot);
            if (inv.Slot(a.slot, pi, !activate))
            {
                ++slotted;
                Msg("[xrRazom] Deferred equip: slotted %s → slot %u%s",
                    a.section.c_str(), a.slot, activate ? " (active)" : "");
            }
            break;
        }
    }

    // Phase 2b: Belt items — outfit is now equipped so BeltWidth() is valid.
    for (const auto& a : m_pending_slot_assignments)
    {
        if (a.place != 2) continue; // eItemPlaceBelt only
        for (PIItem pi : inv.m_all)
        {
            if (!pi) continue;
            if (a.section != pi->object().cNameSect().c_str()) continue;
            if (pi->CurrPlace() == eItemPlaceBelt) continue;
            if (inv.Belt(pi))
            {
                ++belted;
                Msg("[xrRazom] Deferred equip: belted %s", a.section.c_str());
            }
            break;
        }
    }

    m_pending_holster_frames = 15;

    Msg("[xrRazom] Deferred equip: cleared %u slots, slotted %u, belted %u (active_slot=%u, assignments=%u)",
        cleared, slotted, belted, m_pending_equip_slot, (u32)m_pending_slot_assignments.size());

    m_pending_equip_armor.clear();
    m_pending_equip_weapon.clear();
    m_pending_equip_helmet.clear();
}

// ── Player dummy NPC management ───────────────────────────────────────────────

void XrrNetManager::register_player_dummy(u64 peer_netid, u32 host_id, u16 client_id)
{
    m_player_dummy_host_ids.insert(host_id);
    m_player_dummy_client_ids.insert(client_id);
    m_netid_to_dummy_host_id[peer_netid]   = host_id;
    m_netid_to_dummy_client_id[peer_netid] = client_id;
    // Mirror infrastructure reuse: makes xrr_is_mirror_npc() return true so AI brain is suppressed,
    // and populates the ID translation table so get_local_id_by_server_id() works on both sides.
    m_mirrors.add(host_id, client_id);
    m_players.register_id(static_cast<u16>(host_id), client_id);

    // Install spine-bone callbacks on the proxy so torso roll (Q/E lean) from
    // PLAYER_LEAN reaches the rendered skeleton — stalker NPCs have no native
    // lean. Idempotent; re-installed after every visual swap in PLAYER_EQUIPPED.
    if (g_pGameLevel)
        xrr_install_player_lean(Level().Objects.net_Find(client_id));

    // PDA / minimap marker so the peer's proxy is visible on the map.
    if (g_pGameLevel)
    {
        CMapLocation* ml = Level().MapManager().AddMapLocation("green_location", client_id);
        if (ml)
        {
            if (const CALifeSimulator* ca = ai().get_alife())
            {
                if (CSE_Abstract* se = ca->objects().object(client_id, true))
                {
                    if (auto* trader = smart_cast<CSE_ALifeTraderAbstract*>(se))
                        ml->SetHint(trader->m_character_name.c_str());
                }
            }
        }
    }

    Msg("[xrRazom][player-sync] register dummy peer=%llu host=%u client=%u", peer_netid, host_id, client_id);
}

void XrrNetManager::release_player_dummy(u64 peer_netid)
{
    auto it_host = m_netid_to_dummy_host_id.find(peer_netid);
    if (it_host != m_netid_to_dummy_host_id.end())
    {
        u32 host_id = it_host->second;
        m_player_dummy_host_ids.erase(host_id);
        m_mirrors.remove(host_id);
        m_players.unregister_server_id(static_cast<u16>(host_id));
        m_netid_to_dummy_host_id.erase(it_host);
    }
    auto it_client = m_netid_to_dummy_client_id.find(peer_netid);
    if (it_client != m_netid_to_dummy_client_id.end())
    {
        u16 client_id = it_client->second;
        if (g_pGameLevel)
            Level().MapManager().RemoveMapLocation("green_location", client_id);
        m_player_dummy_client_ids.erase(client_id);
        // Edge-detection caches and mirror weapon/torch are already purged by
        // m_mirrors.remove() above (when it_host was found, which it always is
        // — host/client pairs are populated atomically). Detector cleanup is
        // dummy-specific (m_mirrors.remove handles weapon+torch only).
        m_mirrors.release_detector(client_id);
    }
    m_netid_to_dummy_client_id.erase(peer_netid);
    Msg("[xrRazom][player-sync] release dummy peer=%llu", peer_netid);
}

bool XrrNetManager::is_player_dummy(u32 host_id) const
{
    return m_player_dummy_host_ids.count(host_id) > 0;
}

bool XrrNetManager::is_player_dummy_local(u16 local_id) const
{
    return m_player_dummy_client_ids.count(local_id) > 0;
}

u16 XrrNetManager::player_dummy_client_id(u64 peer_netid) const
{
    auto it = m_netid_to_dummy_client_id.find(peer_netid);
    return (it != m_netid_to_dummy_client_id.end()) ? it->second : u16(-1);
}

u32 XrrNetManager::player_dummy_host_id(u64 peer_netid) const
{
    auto it = m_netid_to_dummy_host_id.find(peer_netid);
    return (it != m_netid_to_dummy_host_id.end()) ? it->second : 0;
}

void XrrNetManager::clear_player_dummy_maps()
{
    m_player_dummy_host_ids.clear();
    m_player_dummy_client_ids.clear();
    m_netid_to_dummy_host_id.clear();
    m_netid_to_dummy_client_id.clear();
    m_proxy_spawn_weapons.clear();
}

void XrrNetManager::send_to_host_unreliable(XrrMsgType type, const xr_vector<u8>& payload)
{
    if (!m_client.is_connected()) return;

    xr_vector<u8> pkt;
    pkt.push_back(static_cast<u8>(type));
    pkt.insert(pkt.end(), payload.begin(), payload.end());

    SteamNetworkingSockets()->SendMessageToConnection(
        m_client.connection(),
        pkt.data(), pkt.size(),
        k_nSteamNetworkingSend_Unreliable,
        nullptr);
}

void XrrNetManager::send_to_host_reliable(XrrMsgType type, const xr_vector<u8>& payload)
{
    if (!m_client.is_connected()) return;

    xr_vector<u8> pkt;
    pkt.push_back(static_cast<u8>(type));
    pkt.insert(pkt.end(), payload.begin(), payload.end());

    SteamNetworkingSockets()->SendMessageToConnection(
        m_client.connection(),
        pkt.data(), pkt.size(),
        k_nSteamNetworkingSend_Reliable,
        nullptr);
}

void XrrNetManager::relay_player_state_to_all_except(HSteamNetConnection exclude, const xr_vector<u8>& full_raw_packet)
{
    for (const auto& peer : m_players.peers())
    {
        if (peer.conn == exclude) continue;
        SteamNetworkingSockets()->SendMessageToConnection(
            peer.conn,
            full_raw_packet.data(), full_raw_packet.size(),
            k_nSteamNetworkingSend_Unreliable,
            nullptr);
    }
}

void XrrNetManager::send_rpc_all_except(HSteamNetConnection exclude, XrrMsgType type, const xr_vector<u8>& payload)
{
    if (m_players.peers().empty()) return;
    xr_vector<HSteamNetConnection> conns;
    conns.reserve(m_players.peers().size());
    for (const auto& p : m_players.peers())
        if (p.conn != exclude) conns.push_back(p.conn);
    if (conns.empty()) return;
    m_rpc.broadcast_reliable(conns, type, payload);
}

bool XrrNetManager::is_join_complete() const noexcept
{
    if (!is_session_active()) return true;  // solo: no gate
    if (m_is_host)            return true;  // host: no bulk to wait for
    return m_join_complete;
}

// ── Hosting / joining ─────────────────────────────────────────────────────────

void XrrNetManager::start_host(u16 virtual_port)
{
    ensure_gns_initialized();
    m_is_host = true;
    m_poll_group = SteamNetworkingSockets()->CreatePollGroup();
    // Warm up SDR here — SteamAPI is live by the time Lua calls StartHost().
    SteamNetworkingUtils()->InitRelayNetworkAccess();
    m_server.open_listen_socket(virtual_port, &XrrNetManager::s_on_connection_changed);
    Msg("[xrRazom] Listen socket opened on virtual port %u", virtual_port);
    XrrPdaSync::on_session_start(true);

    if (m_peer_db.empty() && g_last_saved_game[0])
        m_peer_db.load(g_last_saved_game);
}

void XrrNetManager::join_host(u64 host_steam64, u16 virtual_port)
{
    ensure_gns_initialized();
    m_is_host = false;
    SteamNetworkingIdentity id;
    id.SetSteamID64(host_steam64);
    m_client.connect(id, virtual_port, &XrrNetManager::s_on_connection_changed);
    Msg("[xrRazom] Connecting to host steam64=%llu port=%u", host_steam64, virtual_port);
    XrrPdaSync::on_session_start(false);
}

void XrrNetManager::start_host_lan(u16 port)
{
    ensure_gns_initialized();
    m_is_host = true;
    m_is_lan  = true;
    m_poll_group = SteamNetworkingSockets()->CreatePollGroup();
    bool ok = m_server.open_listen_socket_ip(port, &XrrNetManager::s_on_connection_changed);
    Msg("[xrRazom] LAN listen socket on port %u: %s (handle=%u)",
        port, ok ? "OK" : "FAILED", m_server.socket());
    XrrPdaSync::on_session_start(true);

    if (m_peer_db.empty() && g_last_saved_game[0])
        m_peer_db.load(g_last_saved_game);
}

void XrrNetManager::join_host_lan(pcstr addr_port)
{
    ensure_gns_initialized();
    m_client.disconnect();
    m_is_host = false;
    m_is_lan  = true;
    bool ok = m_client.connect_ip(addr_port, &XrrNetManager::s_on_connection_changed);
    Msg("[xrRazom] Connecting to LAN host at %s: %s (handle=%u)",
        addr_port, ok ? "OK" : "FAILED", m_client.connection());
    XrrPdaSync::on_session_start(false);
}

void XrrNetManager::end_session()
{
    Msg("[xrRazom] end_session: is_host=%d is_lan=%d client_connected=%d",
        m_is_host, m_is_lan, m_client.is_connected());

    // Notify connected peers that the session is ending before closing sockets.
    if (m_is_host && !m_players.peers().empty())
    {
        xr_vector<HSteamNetConnection> conns;
        for (const auto& p : m_players.peers())
            conns.push_back(p.conn);
        XrrRpcDispatcher::broadcast_reliable(conns, XrrMsgType::SESSION_RESET, xr_vector<u8>{ 0 });
        Msg("[xrRazom] SESSION_RESET sent to %u peers", (u32)conns.size());
    }

    // Notify Lua before tearing down state — lets scripts run cleanup while
    // alife / level objects are still valid.
    if (m_L)
        xrr_lua_call_safe(m_L, "OnSessionEnd", 0);

    if (m_is_host)
    {
        for (const auto& p : m_players.peers())
            SteamNetworkingSockets()->CloseConnection(p.conn, 0, "session_end", true);
        // poll_loop() calls RunCallbacks() every 50 ms — give it time to flush
        // the close frames over the listen socket's UDP transport before we tear
        // that transport down.
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        m_server.close_listen_socket();
    }
    else
    {
        m_client.disconnect();
    }

    // Destroy poll group — created on start_host/start_host_lan, never torn down elsewhere.
    if (m_poll_group != k_HSteamNetPollGroup_Invalid)
    {
        SteamNetworkingSockets()->DestroyPollGroup(m_poll_group);
        m_poll_group = k_HSteamNetPollGroup_Invalid;
    }

    // Clear session-scoped state so a subsequent StartHost/JoinHost begins fresh.
    // We deliberately keep: m_lan_id (persisted identity), m_nickname (user config),
    // m_blocked_info_portions (may be reloaded from user config anyway).

    // Destroy mirror NPCs + player proxies while the level is still alive.
    // Without this, level teardown discovers orphaned parent→child relationships
    // and logs hundreds of "setDestroy / incorrect destroy sequence" warnings,
    // making shutdown visibly slow.
    if (!m_mirrors.client_ids().empty())
    {
        const CALifeSimulator* ca = ai().get_alife();
        CALifeSimulator* a = ca ? const_cast<CALifeSimulator*>(ca) : nullptr;
        u32 destroyed = 0;
        for (u16 cid : m_mirrors.client_ids())
        {
            CSE_Abstract* se = ca ? ca->objects().object(cid, true) : nullptr;
            if (!se) continue;
            CSE_ALifeObject* ao = smart_cast<CSE_ALifeObject*>(se);
            if (ao && ao->m_bOnline && g_pGameLevel)
            {
                NET_Packet P;
                P.w_begin(M_EVENT);
                P.w_u32(Level().timeServer());
                P.w_u16(GE_DESTROY);
                P.w_u16(cid);
                Level().Send(P, net_flags(TRUE, TRUE));
            }
            else if (a)
            {
                const xr_vector<u16> children_copy = se->children;
                for (u16 child_id : children_copy)
                {
                    CSE_Abstract* child_se = ca->objects().object(child_id, true);
                    if (child_se) a->release(child_se, true);
                }
                a->release(se, true);
            }
            ++destroyed;
        }
        if (destroyed)
            Msg("[xrRazom] end_session: destroyed %u mirror/proxy entities", destroyed);
    }
    m_mirrors.clear();
    xrr_clear_monster_ability_state();
    clear_pending_join();
    m_is_host       = false;
    m_is_lan        = false;
    m_game_loaded   = false;
    m_join_complete = false;
    m_had_peers     = false;
    clear_pending_restore();
    m_synced_containers.clear();
    m_pending_npc_lock_host_id  = 0;
    m_pending_npc_lock_local_id = u16(-1);
    xrr_world_items_clear();
    xrr_artifact_sync_clear();
    xrr_npc_lock_clear();
    xrr_trade_sync_clear();
    xrr_destroyed_clear();
    xrr_physics_sync_reset();
    XrrPdaSync::on_session_end();

    // Player manager — clears peers, ready-peers, and ID translation table.
    m_players.reset();

    // Peer persistence DB — wipe all saved peer state for this session.
    m_peer_db.clear();

    // Player dummy tracking — wipe host↔client ID maps.
    clear_player_dummy_maps();
    m_stale_proxy_host_ids.clear();
    m_stale_mirror_client_ids.clear();
    m_pending_inventories.clear();

    {
        std::lock_guard<std::mutex> lk(m_pending_disc_mutex);
        m_pending_disconnects.clear();
    }
    m_pending_client_connected.store(false);
    m_pending_session_lost.store(false);

    // Reset accumulator for bulk writer so a stray Flush doesn't re-emit stale entries.
    m_online_bulk.reset();

    // Discard any stale messages still in the inbound queue.
    m_rpc.flush();

    // Reset player-sync baseline so the next session starts with a fresh full send.
    xrr_player_sync_reset();
}

void XrrNetManager::connect(pcstr input)
{
    if (strchr(input, '.'))
    {
        // CUIMessageBox::GetHost() reformats "IP:PORT" as "IP/port=PORT".
        // Normalize back to "IP:PORT" before parsing.
        char buf[64];
        xr_strcpy(buf, sizeof(buf), input);
        if (char* slash = strstr(buf, "/port="))
        {
            *slash = ':';
            memmove(slash + 1, slash + 6, strlen(slash + 6) + 1);
        }
        if (!strchr(buf, ':'))
            xr_strcat(buf, sizeof(buf), ":27015");
        join_host_lan(buf);
    }
    else
    {
        const u64 steam64 = strtoull(input, nullptr, 10);
        if (steam64) join_host(steam64);
    }
}

// ── GNS connection state callback ─────────────────────────────────────────────

void XrrNetManager::s_on_connection_changed(SteamNetConnectionStatusChangedCallback_t* info)
{
    if (s_instance) s_instance->on_connection_changed(info);
}

void XrrNetManager::on_connection_changed(SteamNetConnectionStatusChangedCallback_t* info)
{
    const auto newState = info->m_info.m_eState;
    const auto oldState = info->m_eOldState;
    const HSteamNetConnection conn = info->m_hConn;
    Msg("[xrRazom] on_connection_changed: %d->%d conn=%u is_host=%d",
        (int)oldState, (int)newState, conn, (int)m_is_host);

    if (m_is_host)
    {
        if (newState == k_ESteamNetworkingConnectionState_Connecting)
        {
            SteamNetworkingSockets()->AcceptConnection(conn);
            if (m_poll_group != k_HSteamNetPollGroup_Invalid)
                SteamNetworkingSockets()->SetConnectionPollGroup(conn, m_poll_group);
        }
        else if (newState == k_ESteamNetworkingConnectionState_ClosedByPeer ||
                 newState == k_ESteamNetworkingConnectionState_ProblemDetectedLocally)
        {
            for (const auto& p : m_players.peers())
            {
                if (p.conn == conn)
                {
                    Msg("[xrRazom] Peer disconnected: netid=%llu", p.netid);
                    std::lock_guard<std::mutex> lk(m_pending_disc_mutex);
                    m_pending_disconnects.push_back(p.netid);
                    break;
                }
            }
            SteamNetworkingSockets()->CloseConnection(conn, 0, nullptr, false);
        }
    }
    else
    {
        if (newState == k_ESteamNetworkingConnectionState_Connected &&
            (oldState == k_ESteamNetworkingConnectionState_FindingRoute ||
             oldState == k_ESteamNetworkingConnectionState_Connecting))
        {
            // Queue HELLO — sent from poll_loop() outside the GNS callback context.
            m_pending_hello_conn = static_cast<u32>(conn);
        }
        else if (newState == k_ESteamNetworkingConnectionState_ClosedByPeer ||
                 newState == k_ESteamNetworkingConnectionState_ProblemDetectedLocally)
        {
            Msg("[xrRazom] Disconnected from host");
            m_client.assign_connection(k_HSteamNetConnection_Invalid);
            m_pending_session_lost.store(true);
        }
    }
}
