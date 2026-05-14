#pragma once
#include "../player/xrr_player_manager.h"
#include "../player/xrr_peer_db.h"
#include "xrr_net_sockets.h"
#include "xrr_net_rpc.h"
#include "../ai/xrr_ai_broadcast.h"
#include "../mirror/xrr_mirror_registry.h"
#include "../sync/xrr_online_bulk.h"
#include "../player/xrr_player_sync.h"  // XrrPlayerSyncState (m_player_sync)
#include "../sync/xrr_physics_sync.h"  // XrrPhysBroadcast (m_phys_broadcast)
#include <steam/isteamnetworkingsockets.h>
#include <atomic>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <unordered_set>

struct lua_State;

// Facade exposed to Lua as XrrNet() (legacy alias: SteamGameManager()).
// Owns all networking subsystems. Lifetime matches the engine session.
// XrrPlayerManager pointer returned by get_player_manager() is valid for
// the entire lifetime of this object — never store it past session end.
class XrrNetManager
{
public:
    static XrrNetManager* instance();
    static void           destroy();
    static void           init_gns();   // idempotent — safe to call at engine start

    // Lua API — GameManager
    bool                is_host()            const { return m_is_host; }
    bool                is_session_active()  const { return m_is_host || m_client.is_connected(); }
    bool                has_active_peers()   const { return m_client.is_connected() || !m_players.peers().empty(); }
    // True when peer-side join sync has fully landed (Phase A bulk applied;
    // JOIN_PRE_COMPLETE received). Returns true unconditionally for solo
    // (no session) and host (no bulk to wait for) — peers gate on the actual
    // flag. Used by C++ subsystems (XrrPdaSync etc.) that should defer work
    // until the host's snapshot is in place.
    bool                is_join_complete()   const noexcept;
    pcstr               get_nickname()       const;
    void                set_nickname(pcstr name);
    u64                 get_my_snetid()      const;
    XrrPlayerManager*   get_player_manager()       { return &m_players; }
    XrrServer*          get_server()               { return &m_server; }
    XrrClient*          get_client()               { return &m_client; }
    XrrPeerDb&          peer_db()                  { return m_peer_db; }
    const XrrPeerDb&    peer_db() const            { return m_peer_db; }
    bool                has_peer_data_lua(pcstr nickname) const;

    static void         script_register(lua_State* L);
    static XrrNetManager* get() noexcept           { return s_instance; }

    void set_game_loaded(bool loaded);
    bool is_game_loaded() const { return m_game_loaded; }
    void set_max_players(int n);
    void set_friendly_fire(bool enabled);
    bool friendly_fire() const { return m_friendly_fire; }
    void set_draw_player_marks(bool marks, bool names);

    void start_host(u16 virtual_port = 0);
    void join_host(u64 host_steam64, u16 virtual_port = 0);
    void start_host_lan(u16 port = 27015);
    void join_host_lan(pcstr addr_port);
    void connect(pcstr input);

    // Graceful teardown of the current session.
    // Peer: closes connection to host (GNS signals close immediately vs TCP timeout).
    // Host: closes listen socket so no new peers connect.
    // Both: destroys poll group, clears session-scoped state (mirrors, pending join,
    //       flags).  Preserves user-scoped state (LAN id, nickname).
    // Idempotent: safe to call when not connected / not hosting.
    void end_session();

    // Lua API — RPC outbound
    void send_peer_anim(pcstr motion, u8 flags, float duration, pcstr sound, pcstr item_section);
    void rpc_peer_anim(pcstr motion, float duration, pcstr sound);
    void rpc_peer_anim_loop(pcstr motion, float duration, pcstr sound);
    void rpc_peer_anim_item(pcstr motion, float duration, pcstr sound, pcstr item);
    void rpc_peer_anim_loop_item(pcstr motion, float duration, pcstr sound, pcstr item);
    void rpc_peer_anim_cancel();
    void rpc_interact(u16 obj_id, u8 type, bool state);
    void rpc_get_task(pcstr task, u32 giver_id, u16 stage, u32 target_id);
    void rpc_forced_task_state(pcstr task_id, u8 state);
    void rpc_quest_spawner(u16 se_id);
    void rpc_entity_spawned(u16 se_id, u64 netid = 0);
    void rpc_emission_psy(bool is_psy, bool active);
    void rpc_anomaly_zones_sync();
    void rpc_artifact_paths_sync();
    void rpc_custom_sound(pcstr name, const Fvector& pos, u16 se_id);
    void rpc_time_changed();
    void rpc_weather_changed(bool changed);
    void rpc_info_portion(pcstr name);  // broadcast single new info portion to all peers
    void rpc_player_item_drop(pcstr section, float x, float y, float z, u32 lvid, u16 gvid, float condition);
    void rpc_player_item_pickup(pcstr section, float x, float y, float z,
                                u32 host_item_id = 0);
    void request_entity_despawn(u16 se_id);
    void block_info_portion(pcstr name);

    // Container sync (kind: 0 = inventory box, 1 = corpse)
    void request_container_contents(u16 id, u8 kind = 0);
    void send_container_contents(HSteamNetConnection peer_conn, u16 id, u8 kind = 0);
    void broadcast_container_contents(u16 id, u8 kind = 0);
    void mark_container_synced(u16 box_id)    { m_synced_containers.insert(box_id); }
    bool is_container_synced(u16 box_id) const { return m_synced_containers.count(box_id) > 0; }

    // NPC interaction lock
    void request_npc_lock(u16 local_npc_id);
    void send_npc_unlock(u32 npc_host_id);
    u32  pending_npc_lock_host_id() const  { return m_pending_npc_lock_host_id; }
    u16  pending_npc_lock_local_id() const { return m_pending_npc_lock_local_id; }
    void clear_pending_npc_lock()          { m_pending_npc_lock_host_id = 0; m_pending_npc_lock_local_id = u16(-1); }

    // Trader sync
    void request_trader_stock(u16 local_npc_id);
    void send_trader_buy(u32 npc_host_id, pcstr section, float condition, u16 ammo_count, u8 remaining_uses);
    void send_trader_sell(u32 npc_host_id, pcstr section, float condition, u16 ammo_count, u8 remaining_uses);

    // ALIFE_ONLINE_BULK accumulator — join-time bulk send (host) +
    // inbound source netid (peer). See xrr_online_bulk.h.
    OnlineBulkAccumulator&       online_bulk()       { return m_online_bulk; }
    const OnlineBulkAccumulator& online_bulk() const { return m_online_bulk; }

    // A-Life entity mirroring — runtime delta
    void rpc_alife_entity_online(u32 host_id, pcstr section,
                                 float x, float y, float z, u16 gvid, u32 lvid, u8 alive,
                                 pcstr weapon_section, u8 active_slot,
                                 pcstr visual_name, pcstr character_name,
                                 u8 body_state, u8 mental_state, u8 movement_type,
                                 u8 flags, u8 planner_state, u8 invulnerable = 0);
    void rpc_entity_released(u32 host_id);
    // Host → all peers: NPC died — peer plays death animation + ragdoll on mirror.
    // Distinct from ENTITY_RELEASED, which silently despawns (used for player-proxy
    // disconnects). NPC death must visually ragdoll, so peer calls CEntityAlive::Die
    // on the mirror instead of releasing the server entity.
    void rpc_npc_died(u32 host_id);
    void rpc_peer_npc_killed(u32 host_id);
    void send_npc_weapon_change(u32 host_id, pcstr section, u8 slot);
    // Send full inventory for a mirrored NPC (items: section, count, condition)
    void send_npc_inventory(u64 peer_netid, u32 host_id, u16 client_id, const char* items_data);
    // Send grenade throw event to all peers (host → all peers)
    // target_pos: the intended destination, not the physics result
    void send_grenade_throw(u32 thrower_id, pcstr section, Fvector origin, Fvector vel);
    // Send player grenade throw event. Sender is the local actor; receiver
    // resolves the player dummy via sender_netid (same scheme as PLAYER_STATE).
    void send_player_grenade_throw(pcstr section, Fvector origin, Fvector vel);

    // Peer-side mirror registry. State, weapon/torch/detector helpers, and
    // per-tick drain queues live in sync/xrr_mirror_registry.h. Engine bridges
    // (xrr_is_mirror_npc, xrr_friendly_fire, xrr_is_mirror_torch_item) call
    // through this accessor.
    MirrorRegistry&       mirrors()       { return m_mirrors; }
    const MirrorRegistry& mirrors() const { return m_mirrors; }

    void send_load_level(u64 peer_netid, pcstr level_name, u32 lvid, u32 gvid,
                         float x, float y, float z, pcstr faction,
                         const PeerPlayerData* pd = nullptr);
    void send_show_start(u64 peer_netid, pcstr level_name, u32 lvid, u32 gvid,
                         float x, float y, float z);
    void send_client_ready(pcstr visual, pcstr faction, float x, float y, float z, u32 lvid, u32 gvid);
    void send_request_inventory_all();
    void send_inventory_restore(u64 peer_netid, const PeerPlayerData& pd);

    // Engine hook called from CActor::net_Spawn (local actor only). Sends
    // CLIENT_READY if peer + no pending join. No-op
    // for solo, host, or when the gates fail. Replaces the Lua block in
    // xrr_callbacks.script's actor_on_first_update — fires at level-load
    // completion so host's bulk has the full RTT window to arrive before
    // the actor's first update tick runs.
    void on_local_actor_net_spawned();
    void try_restore_pending_inventory();
    void try_deferred_equip();
    void set_pending_restore(xr_vector<PeerInventoryItem>&& inv, u32 money,
                             pcstr armor = nullptr, pcstr weapon = nullptr, u8 slot = 0,
                             pcstr helmet = nullptr);
    void set_pending_quickslots(const xr_string slots[4]);
    void clear_pending_restore();

    // Pending join target — survives Lua VM restart (set on SHOW_START/LOAD_LEVEL receive).
    // Consumed by xrr_override_actor_level() in Level_start.cpp (net_start2 hook).
    void   set_pending_join(pcstr level, u32 lvid, u32 gvid, float x, float y, float z);
    void   clear_pending_join();
    bool   has_pending_join() const;
    u32    pending_join_gvid() const { return m_pending_join_gvid; }
    u32    pending_join_lvid() const { return m_pending_join_lvid; }
    float  pending_join_x()    const { return m_pending_join_x; }
    float  pending_join_y()    const { return m_pending_join_y; }
    float  pending_join_z()    const { return m_pending_join_z; }

    // ID translation — delegates to XrrPlayerManager
    u16 get_local_id_by_server_id(u16 server_id) const;
    u16 get_server_id_by_local_id(u16 local_id)  const;

    // Called every game tick from xrEngine update — drains RPC queue, dispatches to Lua
    void update(lua_State* L);
    void tick();  // Lua-callable: uses m_L cached from last update() call

    // Layer 3: replicate NPC play_cycle / add_animation to peer mirrors.
    void send_npc_script_anim(u32 host_id, LPCSTR anim, u8 flags);
    void send_npc_script_anim_clear(u32 host_id);

    // Called by XrrAiBroadcast to fan out the state-stream packet unreliably.
    void send_rpc_all_unreliable(XrrMsgType type, const xr_vector<u8>& payload);

    // Player dummy NPC management (for remote player avatars). Maps
    // peer_netid ↔ host_id ↔ client_id so PLAYER_STATE/PLAYER_EQUIPPED can find
    // the proxy stalker on host and peer sides.
    void    register_player_dummy(u64 peer_netid, u32 host_id, u16 client_id);
    void    release_player_dummy(u64 peer_netid);
    bool    is_player_dummy(u32 host_id) const;
    // Local-id variant: true when the LOCAL CObject id refers to a player-dummy
    // mirror. Symmetric across host (client_id == host_id) and peer (client_id
    // assigned locally, distinct from host_id).
    bool    is_player_dummy_local(u16 local_id) const;
    u16     player_dummy_client_id(u64 peer_netid) const;
    u32     player_dummy_host_id(u64 peer_netid) const;

    // Queue an initial weapon for a peer-proxy stalker that's still pending online.
    // Consumed by xrr_on_object_net_spawn when the proxy comes online.
    void    register_proxy_spawn_weapon(u16 proxy_id, u8 slot, pcstr section);
    // Pop and return queued weapon for proxy_id (returns true if one existed).
    bool    consume_proxy_spawn_weapon(u16 proxy_id, u8& out_slot, xr_string& out_section);

    // Join-time bulk: walks Level().Objects, sends ALIFE_ONLINE_BULK + per-stalker
    // ALIFE_NPC_INVENTORY to a single peer. Replaces Lua emit_online_entities_to_peer
    // and send_inventories_to_peer. Called from Lua OnClientReady.
    void    emit_join_sync_to(u64 peer_netid);

    // Spawn / release the peer's host-side avatar (proxy stalker). Replaces the
    // alife_create + RegisterPlayerDummy + RegisterProxySpawnWeapon + SendPlayerSyncFull
    // sequence formerly in Lua OnClientReady, and the alife_release + SendEntityReleased
    // + ReleasePlayerDummy sequence in OnPlayerDisconnected.
    void    spawn_peer_proxy(u64 peer_netid, pcstr nickname, pcstr visual,
                             pcstr faction, pcstr weapon_section, u8 active_slot,
                             float x, float y, float z, u32 lvid, u32 gvid);
    void    release_peer_proxy(u64 peer_netid);

    // Host-side: called from CALifeUpdateManager::change_level() before the engine
    // processes the level transition. Broadcasts LOAD_LEVEL to all peers, collects
    // stale proxy host IDs for post-transition release, resets broadcast state.
    void    on_host_level_change(u16 target_gvid, u32 target_lvid,
                                 const Fvector& target_pos);

    // Host-side: called from Level_network_messages.cpp before M_LOAD_GAME /
    // M_RELOAD_GAME processing. Loads the target save's .xrr_peers sidecar,
    // sends LOAD_LEVEL (with inventory) to peers with data in the sidecar,
    // sends SESSION_RESET (reason=1) to peers without data, and resets state.
    void    on_host_save_load(pcstr save_name);

    // Peer-side: send PEER_LEVEL_REQUEST to host when the peer enters a level
    // changer. Suppresses local transition — host will respond with LOAD_LEVEL.
    void    send_peer_level_request(u16 gvid, u32 lvid,
                                     const Fvector& pos, const Fvector& angles);

    // Host-side: handle incoming PEER_LEVEL_REQUEST by injecting M_CHANGE_LEVEL
    // into the local engine pipeline (triggers on_host_level_change naturally).
    void    handle_peer_level_request(u16 gvid, u32 lvid,
                                      const Fvector& pos, const Fvector& angles);

    void    set_host_directed_level_change(bool v) { m_host_directed_level_change = v; }
    bool    host_directed_level_change()     const { return m_host_directed_level_change; }

    // Peer-side: set when same-level reload requires disconnect + fresh start.
    // Checked by main_menu:Update after engine restart; triggers StartGame.
    void    set_pending_auto_rejoin(bool v)  { m_pending_auto_rejoin = v; }
    bool    consume_pending_auto_rejoin()    { bool v = m_pending_auto_rejoin; m_pending_auto_rejoin = false; return v; }

    // Clear per-level sync caches shared between host and peer.
    // Called from on_host_level_change (host) and handle_load_level (peer).
    void    clear_level_sync_state();

    // Save current mirror client IDs for deferred alife release in
    // set_game_loaded(true). Must be called BEFORE mirrors().clear().
    void    collect_stale_mirrors();

    // Discard stale entity lists — used when the peer does a fresh start
    // instead of reloading from autosave (IDs would collide with new alife).
    void    clear_stale_entity_lists()
            { m_stale_proxy_host_ids.clear(); m_stale_mirror_client_ids.clear(); }

    // Clear all player dummy tracking maps (peer side, on level transition).
    void    clear_player_dummy_maps();

    // Host → peer: relay a hit on a player-dummy proxy to the owning peer's actor.
    // Takes unpacked hit params so callers don't need to include Hit.h.
    // No-op if proxy_host_id is not a registered dummy.
    void    relay_npc_hit_to_peer(u32 attacker_host_id, u32 proxy_host_id,
                                  float power, Fvector dir,
                                  u16 bone_id, u8 hit_type, float impulse);
    // Reverse lookup: player dummy host_id → owning peer's netid (0 if not found).
    u64     player_dummy_peer_netid(u32 host_id) const;
    const std::unordered_set<u32>& player_dummy_host_ids() const { return m_player_dummy_host_ids; }

    // Generic send helpers — also used by grenade and player-sync send paths.
    void    send_rpc_all(XrrMsgType type, const xr_vector<u8>& payload);
    void    send_rpc_to(u64 netid, XrrMsgType type, const xr_vector<u8>& payload);
    void    send_rpc_to_conn(HSteamNetConnection conn, XrrMsgType type, const xr_vector<u8>& payload);
    void    send_to_host_unreliable(XrrMsgType type, const xr_vector<u8>& payload);
    void    send_to_host_reliable(XrrMsgType type, const xr_vector<u8>& payload);
    void    relay_player_state_to_all_except(HSteamNetConnection exclude, const xr_vector<u8>& full_raw_packet);
    // Reliable broadcast to all peers except `exclude` (typically the originator).
    // Generalisation of relay_player_state_to_all_except used by host-fanout
    // RPCs that re-broadcast peer-originated deltas (e.g. PDA spot deltas).
    void    send_rpc_all_except(HSteamNetConnection exclude, XrrMsgType type, const xr_vector<u8>& payload);

    // PDA / map-spot real-time deltas. Host-only; broadcast reliable to all peers.
    // Lua-bound — called by xrr_pda_sync host wrappers.
    void    send_map_spot_role_add   (u32 server_id, pcstr spot_type);
    void    send_map_spot_role_remove(u32 server_id, pcstr spot_type);
    void    send_map_spot_faction_add   (u32 squad_srv, u32 commander_srv, u8 faction_id);
    void    send_map_spot_faction_remove(u32 squad_srv);
    void    send_map_spot_sterrain_add   (u32 server_id, pcstr spot_type);
    void    send_map_spot_sterrain_remove(u32 server_id, pcstr spot_type);
    void    send_map_spot_stash_add      (u32 server_id, pcstr spot_type, pcstr section,
                                          float x, float y, float z, u32 lvid, u16 gvid,
                                          pcstr hint);
    void    send_map_spot_stash_remove   (u32 server_id, pcstr spot_type, pcstr item_section = nullptr);
    void    send_peer_stash_remove       (u32 host_id, pcstr spot_type);
    // Peer → host: forward a deploy request (backpack, tent, sleepbag, etc.).
    // Host handler creates the alife item at the supplied coords and places
    // `spot_type` on it; the existing host wrapper then broadcasts STASH_ADD
    // to all peers.
    void    send_peer_stash_deploy       (pcstr section, float x, float y, float z,
                                          u32 lvid, u16 gvid, pcstr hint,
                                          pcstr spot_type, pcstr item_section);

    // PDA notification broadcast — host → all peers.
    void    rpc_game_news(pcstr caption, pcstr text, pcstr texture,
                          u32 delay, u32 show_time, u8 type);

    // Peer-delegated save/load.
    void    send_peer_quicksave_request();
    void    send_peer_load_last_save_request();
    void    broadcast_game_saved(pcstr save_name);
    bool    check_peer_save_load_cooldown();

    // Lua toggle: suppress auto-broadcast from _give_news for the next call.
    void    set_news_broadcast(bool enabled) { m_news_broadcast = enabled; }
    bool    news_broadcast() const           { return m_news_broadcast; }

    ~XrrNetManager(); // public: luabind_delete.h requires accessible dtor

private:
    XrrNetManager();

    lua_State*          m_L{ nullptr };      // cached from first update() call — used by tick()
    bool                m_is_host{ false };

    // Set when peer receives LOAD_LEVEL from host. Cleared in change_level()
    // after the intercept is skipped. Prevents the peer from re-intercepting
    // the host-directed transition as a new level-changer request.
    bool                m_host_directed_level_change{ false };
    u32                 m_peer_save_load_cooldown_ms{ 0 };

    // Pending join target — persists across Lua VM restarts.
    xr_string           m_pending_join_level;
    u32                 m_pending_join_lvid{ 0 };
    u32                 m_pending_join_gvid{ 0 };
    float               m_pending_join_x{ 0.f };
    float               m_pending_join_y{ 0.f };
    float               m_pending_join_z{ 0.f };

    // Pending inventory restore — populated from LOAD_LEVEL for returning peers.
    // Consumed by try_restore_pending_inventory() on first update after game_loaded.
    xr_vector<PeerInventoryItem> m_pending_restore_inventory;
    u32                          m_pending_restore_money{ 0 };

    // Deferred equip — after items arrive via Process_spawn (next frame).
    xr_string m_pending_equip_armor;
    xr_string m_pending_equip_weapon;
    xr_string m_pending_equip_helmet;
    u8        m_pending_equip_slot{ 0 };
    int       m_pending_equip_frames{ 0 };   // countdown; 0 = inactive
    int       m_pending_holster_frames{ 0 }; // persistent holster window for late Process_spawn arrivals

    // Generic slot/belt assignments from inventory snapshot — restored in try_deferred_equip.
    struct PendingSlotAssignment { xr_string section; u8 slot; u8 place; };
    xr_vector<PendingSlotAssignment> m_pending_slot_assignments;

    // Deferred quickslots — set AFTER actor spawns so CActor::load doesn't overwrite.
    xr_string m_pending_quickslots[4];
    bool      m_has_pending_quickslots{ false };

    bool                m_is_lan{ false };
    int                 m_max_players{ 4 };
    bool                m_game_loaded{ false };
    bool                m_pending_auto_rejoin{ false };
    // Peer-side: flips true when JOIN_PRE_COMPLETE arrives. Read via
    // is_join_complete() (which short-circuits to true for solo / host).
    // Reset to false in end_session.
    bool                m_join_complete{ false };
public:
    void                mark_join_complete() noexcept { m_join_complete = true; }
private:
    bool                m_friendly_fire{ false };  // PvP toggle, MCM-driven
    bool                m_news_broadcast{ true };  // Lua-toggled: auto-broadcast give_game_news
    u64                 m_lan_id{ 0 };   // random per-instance ID — unique per process, used as peer identity
    xr_string           m_nickname;      // cached at construction — safe to read from poll thread
    XrrPlayerManager    m_players;
    XrrPeerDb           m_peer_db;
    XrrServer           m_server;
    XrrClient           m_client;
    XrrRpcDispatcher    m_rpc;
    XrrAiBroadcast      m_ai_broadcast;
    XrrPhysBroadcast    m_phys_broadcast;
    HSteamNetPollGroup  m_poll_group{ k_HSteamNetPollGroup_Invalid };

    xr_vector<xr_string> m_blocked_info_portions;

    // Peer-side: boxes whose full contents have been received (join-time or on-open).
    // Deltas keep them current, so CONTAINER_REQUEST is skipped for cached boxes.
    xr_set<u16>         m_synced_containers;

    // Peer-side: pending NPC lock state for dialog intercept.
    u32                 m_pending_npc_lock_host_id{ 0 };
    u16                 m_pending_npc_lock_local_id{ u16(-1) };

    // ALIFE_ONLINE_BULK accumulator. State + send-path methods live in
    // xrr_online_bulk.h; the manager just owns the instance.
    OnlineBulkAccumulator         m_online_bulk{ *this };

    // Peer-side mirror registry. State + helpers live in xrr_mirror_registry.h.
    MirrorRegistry                m_mirrors{ *this };

public:
    // Player-sync state — outbound delta baseline + addon-poll baseline. Defined in
    // xrr_player_sync.h. Owned here so reset is tied to session lifecycle (end_session).
    XrrPlayerSyncState m_player_sync;

    bool has_pending_restore() const
    {
        return !m_pending_restore_inventory.empty() || m_pending_restore_money > 0
            || m_pending_equip_frames > 0 || m_pending_holster_frames > 0;
    }

    // Physics object sync — host-side broadcast loop. Tracked objects are synced at
    // 10 Hz; peer impulses and explosion blasts register objects into the tracked set.
    XrrPhysBroadcast&       phys_broadcast()       { return m_phys_broadcast; }
    const XrrPhysBroadcast& phys_broadcast() const { return m_phys_broadcast; }
private:

    // Player dummy tracking (host side: host_id set; peer side: client_id map)
    std::unordered_set<u32>               m_player_dummy_host_ids;
    // Mirrors host_ids by their local client_id so is_player_dummy_local can
    // resolve "is this CObject a player dummy" symmetrically on both sides.
    std::unordered_set<u16>               m_player_dummy_client_ids;
    std::unordered_map<u64, u32>          m_netid_to_dummy_host_id;
    std::unordered_map<u64, u16>          m_netid_to_dummy_client_id;

    // Initial-weapon queue: proxy_id → (slot, section). Set by Lua OnClientReady,
    // consumed when the proxy stalker comes online via xrr_on_object_net_spawn.
    struct ProxySpawnWeapon { u8 slot{ 0 }; xr_string section; };
    std::unordered_map<u16, ProxySpawnWeapon> m_proxy_spawn_weapons;

    // Stale proxy host IDs from on_host_level_change(). Released in
    // set_game_loaded(true) after the new level loads — they are offline by then.
    xr_vector<u32>  m_stale_proxy_host_ids;

    // Stale mirror client IDs — collected before mirrors().clear() so
    // deferred alife release can run in set_game_loaded(true) when the
    // entities are safely offline. Releasing online entities mid-frame
    // triggers CObject destruction during the update loop → hard crash.
    xr_vector<u16>  m_stale_mirror_client_ids;

    // Pending inventory packets — queued on receive when the mirror is not yet
    // online. Drained per-tick; entries past deadline_ms are dropped with a warn.
    struct PendingInventory {
        u32       host_id{ 0 };
        xr_string items_data;
        u32       deadline_ms{ 0 };
    };
    xr_vector<PendingInventory> m_pending_inventories;
    void                        drain_pending_inventories();
public:
    // Called from xrr_rpc_alife.cpp on ALIFE_NPC_INVENTORY receive.
    void                        queue_npc_inventory(u32 host_id, pcstr items_data);
private:

    // Pending main-thread Lua notifications (set from GNS callback thread).
    std::atomic<bool>  m_pending_client_connected{ false };
    std::atomic<bool>  m_pending_session_lost{ false };  // peer: host closed connection
    std::mutex         m_pending_disc_mutex;
    xr_vector<u64>     m_pending_disconnects;
    bool               m_had_peers{ false };

    // Background poll thread — calls RunCallbacks() so GNS delivers state changes
    // even when no game level is running (e.g. peer at main menu).
    std::thread              m_gns_poll_thread;
    std::atomic<bool>        m_gns_poll_running{ false };
    std::atomic<u32>         m_pending_hello_conn{ k_HSteamNetConnection_Invalid };
    void                     poll_loop();

    static void s_on_connection_changed(SteamNetConnectionStatusChangedCallback_t* info);
    void        on_connection_changed(SteamNetConnectionStatusChangedCallback_t* info);

    static XrrNetManager* s_instance;
};
