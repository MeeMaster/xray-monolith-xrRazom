#pragma once
#include "xrr_player_manager.h"
#include "xrr_net_sockets.h"
#include "xrr_net_rpc.h"
#include <steam/isteamnetworkingsockets.h>
#include <atomic>
#include <mutex>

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

    // Lua API — GameManager
    bool                is_host()            const { return m_is_host; }
    pcstr               get_nickname()       const;
    u64                 get_my_snetid()      const;
    XrrPlayerManager*   get_player_manager()       { return &m_players; }
    XrrServer*          get_server()               { return &m_server; }
    XrrClient*          get_client()               { return &m_client; }

    static void         script_register(lua_State* L);
    static XrrNetManager* get() noexcept           { return s_instance; }

    void set_game_loaded(bool loaded);
    void set_max_players(int n);
    void set_friendly_fire(bool enabled);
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
    void request_entity_despawn(u16 se_id);
    void block_info_portion(pcstr name);

    // ID translation — delegates to XrrPlayerManager
    u16 get_local_id_by_server_id(u16 server_id) const;
    u16 get_server_id_by_local_id(u16 local_id)  const;

    // Called every game tick from xrEngine update — drains RPC queue, dispatches to Lua
    void update(lua_State* L);

    ~XrrNetManager() = default; // public: luabind_delete.h requires accessible dtor

private:
    XrrNetManager();

    bool                m_is_host{ false };
    int                 m_max_players{ 4 };
    bool                m_game_loaded{ false };
    XrrPlayerManager    m_players;
    XrrServer           m_server;
    XrrClient           m_client;
    XrrRpcDispatcher    m_rpc;
    HSteamNetPollGroup  m_poll_group{ k_HSteamNetPollGroup_Invalid };

    xr_vector<xr_string> m_blocked_info_portions;

    // Pending main-thread Lua notifications (set from GNS callback thread).
    std::atomic<bool>  m_pending_client_connected{ false };
    std::mutex         m_pending_disc_mutex;
    xr_vector<u64>     m_pending_disconnects;

    void send_rpc_all(XrrMsgType type, const xr_vector<u8>& payload);
    void send_rpc_to(u64 netid, XrrMsgType type, const xr_vector<u8>& payload);
    void send_hello(HSteamNetConnection conn);

    static void s_on_connection_changed(SteamNetConnectionStatusChangedCallback_t* info);
    void        on_connection_changed(SteamNetConnectionStatusChangedCallback_t* info);

    static XrrNetManager* s_instance;
};
