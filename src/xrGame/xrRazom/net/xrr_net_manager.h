#pragma once
#include "../player/xrr_player_manager.h"
#include "xrr_net_sockets.h"
#include "xrr_net_rpc.h"
#include "../sync/xrr_ai_broadcast.h"
#include "../sync/xrr_player_sync.h"  // XrrPlayerSyncState (m_player_sync)
#include <steam/isteamnetworkingsockets.h>
#include <atomic>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <unordered_set>

struct lua_State;

// Facade exposed to Lua as SteamGameManager().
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
    pcstr               get_nickname()       const;
    void                set_nickname(pcstr name);
    u64                 get_my_snetid()      const;
    XrrPlayerManager*   get_player_manager()       { return &m_players; }
    XrrServer*          get_server()               { return &m_server; }
    XrrClient*          get_client()               { return &m_client; }

    static void         script_register(lua_State* L);
    static XrrNetManager* get() noexcept           { return s_instance; }

    void set_game_loaded(bool loaded);
    void set_max_players(int n);
    void set_friendly_fire(bool enabled);
    bool friendly_fire() const { return m_friendly_fire; }
    void set_section_mismatch_check(bool enabled);
    void set_transfer_to_another_lvl(bool enabled);
    void set_draw_network_stats(bool enabled);
    void set_draw_player_marks(bool marks, bool names);

    void on_request();      // client signals host it is ready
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
    void rpc_script_action(pcstr mod, pcstr fn, pcstr args,
                           bool exec_on_self, u64 netid = 0);  // routed through allowlist
    void rpc_animation(pcstr anim, pcstr section,
                       bool exec_on_self, float duration, pcstr sound = nullptr);
    void rpc_interact(u16 obj_id, u8 type, bool state);
    void rpc_drop(u16 obj_id, u16 target_id);
    void rpc_get_task(pcstr task, u32 giver_id, u16 stage);
    void rpc_forced_task_state(pcstr task_id, u8 state);
    void rpc_quest_spawner(u16 se_id);
    void rpc_entity_spawned(u16 se_id, u64 netid = 0);
    void rpc_emission_psy(bool is_psy, bool active);
    void rpc_custom_sound(pcstr name, const Fvector& pos, u16 se_id);
    void rpc_time_changed();
    void rpc_weather_changed(bool changed);
    void rpc_info_portion(pcstr name);  // broadcast single new info portion to all peers
    void request_entity_despawn(u16 se_id);
    void block_info_portion(pcstr name);

    // A-Life entity mirroring — join-time bulk and runtime delta
    void begin_online_bulk(u64 netid);
    void add_online_entity(u64 netid, u32 host_id, pcstr section,
                           float x, float y, float z, u16 gvid, u32 lvid, u8 alive,
                           pcstr weapon_section, u8 active_slot,
                           pcstr visual_name, pcstr character_name,
                           u8 body_state, u8 mental_state, u8 movement_type,
                           u8 flags, u8 planner_state, u8 invulnerable = 0);
    void flush_online_bulk(u64 netid);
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

    // Mirror registry — peer-side.
    // register_mirror: called from Lua immediately after alife_create_from_host returns.
    //   Populates m_mirror_client_ids so xrr_is_mirror_npc() returns true for the entity,
    //   suppressing AI and enabling the sync path in UpdateCL / shedule_Update.
    //   Do NOT use Local()/Remote() for this — those gate dormant vanilla MP logic.
    bool                        is_mirror_client(u16 client_id) const;
    void                        register_mirror(u32 host_id, u16 client_id);
    void                        unregister_mirror(u32 host_id);
    void                        clear_mirror_map();
    // host_id → client_id lookup for the AI state-stream handler (S4).
    u16                         mirror_client_id(u32 host_id) const;
    // client_id → host_id reverse lookup (returns 0 if not found).
    u32                         mirror_host_id(u16 client_id) const;
    // Refill mirror weapon magazine when depleted (peer-side fire sync helper)
    void                        refill_mirror_weapon(class CAI_Stalker* st);
    // Mirror weapon state management (peer-side)
    void                        ensure_mirror_weapon(u16 client_id, u8 slot, pcstr section, u8 addon_state = 0);
    void                        release_mirror_weapon(u16 client_id);
    void                        ensure_mirror_detector(u16 client_id, pcstr section);
    void                        release_mirror_detector(u16 client_id);
    // Mirror flashlight (slot-10 device_torch on a CAI_Stalker proxy). Spawns
    // the item on first enable; toggles via CTorch::Switch thereafter.
    void                        ensure_mirror_torch(u16 client_id, pcstr section, bool on);
    void                        release_mirror_torch(u16 client_id);
    // True when a CObject id matches one of the spawned mirror torches. Used
    // by Lua-binding guards (alife release / enable_attachable_item) to
    // protect network-owned torches from sr_light's per-tick strip routine.
    bool                        is_mirror_torch_item(u16 id) const;
    void send_load_level(u64 peer_netid, pcstr level_name, u32 lvid, u32 gvid,
                         float x, float y, float z);
    void send_show_start(u64 peer_netid, pcstr level_name, u32 lvid, u32 gvid,
                         float x, float y, float z);
    void send_client_ready(pcstr visual, pcstr faction, float x, float y, float z, u32 lvid, u32 gvid);

    // Pending join target — survives Lua VM restart (set on SHOW_START/LOAD_LEVEL receive).
    // Consumed by update() which calls _G.xrr_do_pending_join once game_loaded is true.
    void   set_pending_join(pcstr level, u32 lvid, u32 gvid, float x, float y, float z);
    void   clear_pending_join();
    bool   has_pending_join() const;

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

    // Host → peer: relay a hit on a player-dummy proxy to the owning peer's actor.
    // Takes unpacked hit params so callers don't need to include Hit.h.
    // No-op if proxy_host_id is not a registered dummy.
    void    relay_npc_hit_to_peer(u32 attacker_host_id, u32 proxy_host_id,
                                  float power, Fvector dir,
                                  u16 bone_id, u8 hit_type, float impulse);
    // Reverse lookup: player dummy host_id → owning peer's netid (0 if not found).
    u64     player_dummy_peer_netid(u32 host_id) const;

    // Generic send helpers — also used by grenade and player-sync send paths.
    void    send_rpc_all(XrrMsgType type, const xr_vector<u8>& payload);
    void    send_to_host_unreliable(XrrMsgType type, const xr_vector<u8>& payload);
    void    send_to_host_reliable(XrrMsgType type, const xr_vector<u8>& payload);
    void    relay_player_state_to_all_except(HSteamNetConnection exclude, const xr_vector<u8>& full_raw_packet);

    ~XrrNetManager(); // public: luabind_delete.h requires accessible dtor

private:
    XrrNetManager();

    lua_State*          m_L{ nullptr };      // cached from first update() call — used by tick()
    bool                m_is_host{ false };

    // Pending join target — persists across Lua VM restarts.
    xr_string           m_pending_join_level;
    u32                 m_pending_join_lvid{ 0 };
    u32                 m_pending_join_gvid{ 0 };
    float               m_pending_join_x{ 0.f };
    float               m_pending_join_y{ 0.f };
    float               m_pending_join_z{ 0.f };
    bool                m_is_lan{ false };
    int                 m_max_players{ 4 };
    bool                m_game_loaded{ false };
    bool                m_friendly_fire{ false };  // PvP toggle, MCM-driven
    u64                 m_lan_id{ 0 };   // random per-instance ID — unique per process, used as peer identity
    xr_string           m_nickname;      // cached at construction — safe to read from poll thread
    XrrPlayerManager    m_players;
    XrrServer           m_server;
    XrrClient           m_client;
    XrrRpcDispatcher    m_rpc;
    XrrAiBroadcast      m_ai_broadcast;
    HSteamNetPollGroup  m_poll_group{ k_HSteamNetPollGroup_Invalid };

    xr_vector<xr_string> m_blocked_info_portions;

    // Online-bulk accumulator (host-side, send path) — used by begin/add/flush_online_bulk.
    // m_online_bulk_netid is the *target* peer being filled; written into each chunk's header
    // so a chunked send doesn't lose track of who it's for.
    static constexpr u16 XRR_ONLINE_BULK_CHUNK_ENTITIES = 30;
    XrrWriter            m_online_bulk_writer;
    u16                  m_online_bulk_count{ 0 };

    // Peer-side mirror registry.
    // m_mirror_client_ids: queried by xrr_is_mirror_npc() from engine hooks.
    // m_mirror_map: host_id → client_id, for the AI state-stream handler.
    std::unordered_set<u16>       m_mirror_client_ids;
    std::unordered_map<u32, u16>  m_mirror_map;
public:
    // Per-mirror last flags for fire/reload edge detection. Direct access from
    // xrr_mirror_apply.cpp, cleared on player-dummy release.
    std::unordered_map<u16, u8>   m_mirror_last_flags;
    // Shots fired by a RISING edge not yet confirmed by MIDBURST. Used to
    // suppress FALLBACK duplicates when the ammo decrement arrives after FALLING.
    std::unordered_map<u16, u8>   m_rising_credit;
    // Per-mirror last applied body/mental state so apply_stalker_flags can
    // skip redundant set_* calls that would restart the animation cycle.
    // movement_type isn't cached — it's receiver-derived per-frame from NET
    // deque velocity in CAI_Stalker::UpdateCL.
    std::unordered_map<u16, u8>   m_mirror_last_body_state;
    std::unordered_map<u16, u8>   m_mirror_last_mental_state;
    // Send path: target peer for the in-progress online bulk.
    u64                           m_online_bulk_netid{ 0 };
    // Receive path: host snetid from the most recently received bulk header. Read by
    // drain_pending_mirror_spawns / xrr_rpc_alife.cpp to key player-dummy registration.
    u64                           m_inbound_bulk_source_netid{ 0 };
private:

    // Mirror weapon state (peer-side) — tracks dummy weapons attached to mirror NPCs.
    struct MirrorWeapon {
        xr_string section;
        u16       item_id{ 0 };
        u8        slot{ 0 };
        u8        addon_state{ 0 };  // m_flagsAddOnState bitfield (scope/silencer/GL)
    };
    std::unordered_map<u16, MirrorWeapon> m_mirror_weapons;

    // Mirror detector attachment state (client_id → active detector section, "" = none).
    std::unordered_map<u16, xr_string>    m_mirror_detector_sections;

    // Mirror flashlight state (peer-side) — tracks torch item spawned on the
    // proxy stalker so toggles are O(1) (Switch on existing item) and section
    // changes (rare — flashlight upgrade) trigger a release+respawn.
    struct MirrorTorch {
        xr_string section;
        u16       item_id{ u16(-1) };
        bool      on{ false };
    };
    std::unordered_map<u16, MirrorTorch>  m_mirror_torches;

public:
    // Player-sync state — outbound delta baseline + addon-poll baseline. Defined in
    // xrr_player_sync.h. Owned here so reset is tied to session lifecycle (end_session).
    XrrPlayerSyncState m_player_sync;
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

    // Pending inventory packets — queued on receive when the mirror is not yet
    // online. Drained per-tick; entries past deadline_ms are dropped with a warn.
    struct PendingInventory {
        u32       host_id{ 0 };
        xr_string items_data;
        u32       deadline_ms{ 0 };
    };
    xr_vector<PendingInventory> m_pending_inventories;
    void                        drain_pending_inventories(lua_State* L);
public:
    // Called from xrr_rpc_alife.cpp on ALIFE_NPC_INVENTORY receive.
    void                        queue_npc_inventory(u32 host_id, pcstr items_data);
private:

    // Deferred slot activation retry queue.
    struct PendingSlotActivate {
        u16 client_id{ 0 };
        u8  slot{ 0 };
        u32 deadline_ms{ 0 };
    };
    xr_vector<PendingSlotActivate> m_pending_activations;
    void drain_pending_slot_activations();
    void drain_pending_grenades();

    // Deferred torch Switch retry — the alife item spawned by ensure_mirror_torch
    // takes a few frames to come online; we must reapply Switch(on) once the
    // CTorch CObject exists.
    struct PendingTorchSwitch {
        u16  client_id{ 0 };
        bool on{ false };
        u32  deadline_ms{ 0 };
    };
    xr_vector<PendingTorchSwitch> m_pending_torch_switches;
    void drain_pending_torch_switches();

    // Deferred mirror spawn/setup queues (replaces Lua OnAlifeOnlineBulk path).
    // Public for direct access from xrr_net_rpc.cpp.
public:
    struct PendingMirrorSpawn {
        u32       host_id{ 0 };
        xr_string  section;
        float     x{ 0.f }, y{ 0.f }, z{ 0.f };
        u16       gvid{ 0 };
        u32       lvid{ 0 };
        u8        alive{ 0 };
        xr_string  weap_sec;
        u8        weap_slot{ 0 };
        xr_string  visual;
        xr_string  char_name;
        u8        body_state{ 0 };
        u8        mental_state{ 0 };
        u8        movement_type{ 0 };
        u8        flags{ 0 };
        u8        planner_state{ 0 };
        u8        invulnerable{ 0 };
    };
    struct PendingMirrorSetup {
        u16       client_id{ 0 };
        u8        weap_slot{ 0 };
        xr_string  weap_sec;
        xr_string  visual;
        u8        body_state{ 0 };
        u8        mental_state{ 0 };
        u8        movement_type{ 0 };
        u8        flags{ 0 };
        u8        planner_state{ 0 };
        u8        invulnerable{ 0 };
        u8        alive{ 1 };          // 0 = corpse-on-join: ragdoll the mirror after setup
        u32       deadline_ms{ 0 };
    };
    xr_vector<PendingMirrorSpawn> m_pending_mirror_spawns;
    xr_vector<PendingMirrorSetup> m_pending_mirror_setups;

    // Pending peer grenades — spawned after receiving GRENADE_THROW from host
    struct PendingPeerGrenade {
        xr_string section;
        Fvector   pos;      // computed throw origin from mirror stalker
        Fvector   vel;      // computed throw velocity from update_throw_params()
        u32       lvid;
        u16       gvid;
        u16       entity_id{ 0 };   // 0 = not spawned yet
        u16       initiator_id{ u16(-1) };  // mirror stalker (proxy/NPC) — gates explosion damage
        u32       deadline_ms{ 0 };
    };
    xr_vector<PendingPeerGrenade> m_pending_peer_grenades;

private:
    void drain_pending_mirror_spawns();
    void drain_pending_mirror_setups();

    // Pending main-thread Lua notifications (set from GNS callback thread).
    std::atomic<bool>  m_pending_client_connected{ false };
    std::mutex         m_pending_disc_mutex;
    xr_vector<u64>     m_pending_disconnects;
    bool               m_had_peers{ false };

    // Background poll thread — calls RunCallbacks() so GNS delivers state changes
    // even when no game level is running (e.g. peer at main menu).
    std::thread              m_gns_poll_thread;
    std::atomic<bool>        m_gns_poll_running{ false };
    std::atomic<u32>         m_pending_hello_conn{ k_HSteamNetConnection_Invalid };
    void                     poll_loop();

    void send_rpc_to(u64 netid, XrrMsgType type, const xr_vector<u8>& payload);

    static void s_on_connection_changed(SteamNetConnectionStatusChangedCallback_t* info);
    void        on_connection_changed(SteamNetConnectionStatusChangedCallback_t* info);

    static XrrNetManager* s_instance;
};
