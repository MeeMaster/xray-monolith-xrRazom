#pragma once
#include <mutex>
#include <queue>
#include <vector>
#include <steam/isteamnetworkingsockets.h>

struct lua_State;

enum class XrrMsgType : u8
{
    HELLO              = 0x00,
    INTERACT           = 0x01,
    ENTITY_SPAWNED     = 0x02,
    TASK_UPDATE        = 0x03,
    SOUND              = 0x04,
    ANIMATION          = 0x05,
    EMISSION           = 0x06,
    DROP_ITEM          = 0x07,
    CHAT               = 0x08,
    QUEST_SPAWN        = 0x09,
    DESPAWN_REQUEST    = 0x0A,
    TIME_SYNC          = 0x0B,
    WEATHER_SYNC       = 0x0C,
    TASK_SYNC_WITH     = 0x0D,
    EMISSION_SYNC_WITH = 0x0E,
    FORCED_TASK        = 0x0F,
    JOIN_TASK_BULK     = 0x10,
    JOIN_MAP_SPOTS     = 0x11,
    JOIN_ECONOMY       = 0x12,
    LOAD_LEVEL         = 0x13,  // level transition (no UI): reconnect or in-game zone change
    CLIENT_READY       = 0x14,
    SHOW_START         = 0x15,  // initial join only: set target level + show faction UI
    JOIN_ENTITIES_BULK = 0x16,  // join-time loot state: inv boxes / corpses the host already looted
    JOIN_ACTOR_PSTOR   = 0x17,  // join-time actor pstor sync (full, strip list applied)
    JOIN_INFO_PORTIONS   = 0x18,  // join-time info-portion list from host's ALife registry
    ALIFE_ONLINE_BULK    = 0x19,  // join-time snapshot of online stalkers/monsters on host level
    ALIFE_ENTITY_ONLINE  = 0x1A,  // runtime: entity went online on host level → create mirror on client
    ENTITY_RELEASED      = 0x1B,  // runtime: entity died/released on host → release mirror on client
    PEER_NPC_KILLED      = 0x1C,  // peer → host: peer killed an NPC (host_id), host triggers death
};

struct XrrRawMessage
{
    HSteamNetConnection     sender;
    xr_vector<u8>           data;
};

// Thread-safe inbound message queue.
// enqueue() is called from the GNS poll thread.
// dispatch_pending() is called from the main game tick — dispatches to Lua callbacks.
class XrrRpcDispatcher
{
public:
    void enqueue(HSteamNetConnection sender, const void* data, u32 size);
    void dispatch_pending(lua_State* L);

    // Called from dispatch_pending — exposed for XrrNetManager to call directly for HELLO
    void dispatch_one(lua_State* L, HSteamNetConnection sender, const xr_vector<u8>& raw);

    // Outbound helpers — called from XrrNetManager RPC methods
    static void send_reliable(HSteamNetConnection conn, XrrMsgType type,
                              const xr_vector<u8>& payload);
    static void broadcast_reliable(const xr_vector<HSteamNetConnection>& peers,
                                   XrrMsgType type, const xr_vector<u8>& payload);

private:
    std::mutex                  m_mutex;
    std::queue<XrrRawMessage>   m_queue;

};
