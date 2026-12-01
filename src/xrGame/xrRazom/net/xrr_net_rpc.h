#pragma once
#include <deque>
#include <mutex>
#include <vector>
#include "xrr_transport.h"

struct lua_State;

// Values follow table row order: an in-build contract, never persisted or seen by Lua.
enum class XrrMsgType : u8
{
#define XRR_MSG(name, jf, dir, reach, scope, short_name) name,
#include "xrr_msg_table.h"
#undef XRR_MSG
};

// A row's declared direction: UP = peer → host, DOWN = host → peer.
enum class XrrDir : u8 { UP, DOWN, ANY };

// Which peers a fan-out reaches. World adds peers holding a row-built world that
// are not ready yet; Connected adds every peer still joining. None: a row the host
// never fans out.
enum class XrrReach : u8 { Ready, World, Connected, None };

// The row's reach column.
XrrReach xrr_msg_reach(XrrMsgType type);

// Hash of the slot table's row order, carried in HELLO.
u32 xrr_msg_table_fingerprint();

extern int g_xrr_rpc_stats;

struct XrrRawMessage
{
    HSteamNetConnection     sender;
    xr_vector<u8>           data;
    u32                     recv_ms = 0;    // GetTickCount() clock, when the transport received it
    u32                     seq     = 0;    // arrival order, 1-based; 0 = never queued
};

// Ms since the transport received the message being dispatched, socket buffer and
// inbound queue alike; 0 for a synthesised dispatch (HELLO). Main-thread only,
// meaningful inside a handler.
u32 xrr_msg_queue_wait_ms();

// Drop every queued message that preceded the one being dispatched: the queue has no
// level generation, so LOAD_LEVEL uses this to keep the old world's backlog out of the next.
// keep_world: a ChangeLevel keeps its world, so the rows scoped WORLD survive.
void xrr_msg_queue_drop_preceding(bool keep_world);

// A reliable send refused with a full send buffer lost its message for good, so the link ends:
// the host closes that peer, a peer loses its host. Every other result is the caller's.
void xrr_reliable_send_refused(HSteamNetConnection conn, u8 type_byte, EResult res);

// -xrr_test only, peer: "<TYPE> [netid]" sends a minimal TYPE to the host naming a sender that
// is not this peer (default a bogus netid), for the host's xrr_sent_by refusal.
void xrr_test_forge_sender_cmd(pcstr args);

// -xrr_test only, peer: sends one PEER_LIVE now, beside the peer's own.
void xrr_test_send_peer_live_cmd();

// -xrr_test only, peer: "<frames|0>" holds the non-join-flow dispatch, so what the host sends
// stays queued until LOAD_LEVEL moves the drop watermark, the frame cap passes, or "0".
void xrr_test_hold_dispatch_cmd(pcstr args);

// -xrr_test only, either role: "<TYPE> [count] [skip] [peer netid|any] [result] | off" passes skip
// reliable sends of TYPE, then fails the next count (one per connection of a fan-out) after RPC-out
// counted them, to the given peer only; reported as `result` (25: buffer full), else just false.
void xrr_test_fail_send_cmd(pcstr args);

// -xrr_test only, host: "<frames|0>" defers every inbound CLIENT_READY with the m_data-prime
// deferral, until "0" or the frame cap counted from the first one held.
void xrr_test_hold_client_ready_cmd(pcstr args);
// True while that hold stands; logs the frame cap's release.
bool xrr_test_holds_client_ready();

// Both queue ends currently run on the main thread; the mutex is kept for a poll-thread producer.
class XrrRpcDispatcher
{
public:
    void enqueue(HSteamNetConnection sender, const void* data, u32 size, u32 recv_ms);
    void dispatch_pending(lua_State* L);
    // Runs before the game-loaded gate so the peer can join from the main menu.
    void dispatch_pending_join(lua_State* L);
    void flush();
    // Queued and budget-deferred alike.
    void purge_type(XrrMsgType type);
    u32  queue_size() const { std::lock_guard<std::mutex> lk(m_mutex); return (u32)m_queue.size() + (u32)m_deferred.size(); }

    // Read-only, in arrival order and above the drop watermark: the first queued
    // WORLD_CREATE, LOAD_LEVEL or SESSION_RESET, its payload copied out without
    // the type byte. False when none is queued.
    bool peek_boot_message(XrrMsgType& type, xr_vector<u8>& payload) const;

    // Removes, in the same order and above the watermark, every WORLD_ROWS ahead
    // of the first WORLD_CREATE, LOAD_LEVEL or SESSION_RESET: what follows one of
    // those belongs to the next boot.
    void take_boot_cut(xr_vector<XrrRawMessage>& out);

    // A boot aborted for a newer LOAD_LEVEL: front goes back ahead of the queue,
    // what preceded that LOAD_LEVEL is dropped, and the menu's join pump runs.
    void requeue_superseded_boot(xr_vector<XrrRawMessage>& front);

    // seq 0 marks a synthesised dispatch (HELLO), which is never a drop watermark.
    void dispatch_one(lua_State* L, HSteamNetConnection sender, const xr_vector<u8>& raw,
                      u32 recv_ms = 0, u32 seq = 0);

    // A failed reliable send is a DROP, not a retry: an edge-triggered sender must
    // re-arm on false instead of trusting its own bookkeeping.
    static bool send_reliable(HSteamNetConnection conn, XrrMsgType type,
                              const xr_vector<u8>& payload);
    // no_nagle: send now instead of waiting to coalesce with later messages.
    static void send_unreliable(HSteamNetConnection conn, XrrMsgType type,
                                const xr_vector<u8>& payload, bool no_nagle = false);
    // True with no recipient or when any took it: a listed peer's send fails only while its
    // connection closes or when the failure closes it, so a retry would re-deliver to the rest.
    static bool broadcast_reliable(const xr_vector<HSteamNetConnection>& peers,
                                   XrrMsgType type, const xr_vector<u8>& payload);
    static void broadcast_unreliable(const xr_vector<HSteamNetConnection>& peers,
                                     XrrMsgType type, const xr_vector<u8>& payload);

private:
    static bool send_reliable_pkt(HSteamNetConnection conn, XrrMsgType type,
                                  const xr_vector<u8>& pkt, u32 payload_bytes);

    mutable std::mutex          m_mutex;
    std::deque<XrrRawMessage>   m_queue;
    u32                         m_next_seq{ 0 };   // guarded by m_mutex; stamps XrrRawMessage::seq
    // Guarded by m_mutex. Set when a join-flow candidate lands, so dispatch_pending_join
    // can skip the swap-and-resplice in steady state.
    bool                        m_join_flow_pending{ false };

    // Left over from the previous frame's budget-limited dispatch.
    xr_vector<XrrRawMessage>    m_deferred;
};
