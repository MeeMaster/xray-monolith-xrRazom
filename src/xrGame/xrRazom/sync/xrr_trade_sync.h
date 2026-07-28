#pragma once
#include <steam/steam_api_common.h>
#include <steam/isteamnetworkingsockets.h>

struct XrrReader;
struct XrrItemSnapshot;

// ── Outbound sends (peer → host) ────────────────────────────────────────────

void xrr_request_trader_stock(u16 local_npc_id);
void xrr_send_trader_buy(u32 npc_host_id, const XrrItemSnapshot& snap);
void xrr_send_trader_sell(u32 npc_host_id, const XrrItemSnapshot& snap);

// ── Trader stock request/response ────────────────────────────────────────────

// Host-side: serialize NPC's CInventory into a TRADER_STOCK_RESP message and
// send to the requesting peer.
//
// `corrective` (Wave 2 Stage 4) sets flags bit1: this send is the recovery for
// an id-addressed intent the host could not honour, so the peer must reconcile
// it even inside the duplicate-response cooldown — the whole point is that the
// peer's mirror is known to be wrong. Same role the container channel's
// corrective contents send plays for TAKE/detach/unload.
void xrr_send_trader_stock(HSteamNetConnection peer, u32 npc_host_id,
                           bool corrective = false);

// Peer-side: consumes one TRADER_STOCK_RESP chunk; on the final chunk (flags
// bit0) reconciles the reassembled stock into the local NPC's CInventory and
// returns true (false while more chunks are pending). open_trade_ui is
// honoured only on the final chunk. flags bit1 (corrective) makes that
// reconcile run even inside STOCK_RECONCILE_COOLDOWN_MS.
bool xrr_receive_trader_stock(XrrReader& rd, bool open_trade_ui = true);

// Peer-side: applies a single item add/remove delta to the local NPC's inventory.
// taker_avatar (stage 5b): on a remove, the avatar the item moved into
// (0xFFFF = unknown) — the peer re-parents its trader-mirror copy into that
// avatar's mirror instead of destroying it.
void xrr_apply_trader_delta(u32 npc_host_id, u8 action, const XrrItemSnapshot& snap,
                            u32 new_money, u16 taker_avatar = u16(-1));

// ── Deferred trade UI open ──────────────────────────────────────────────────

// Schedule trade UI opening after items spawn into the NPC mirror.
void xrr_schedule_trade_open(u16 local_npc_id);

// Called every frame from XrrNetManager::update.
void xrr_tick_trade_open();

// ── Host-side transaction processing ─────────────────────────────────────────

// Peer bought an item from the NPC.
//
// Wave 2 Stage 4: the snapshot names the SHARED id, so the host resolves the
// NPC's own entity by id and TRANSFERS it into the buyer's avatar — a trade buy
// and a container take become the same operation. `buyer_avatar_id` is that
// avatar (u16(-1) when it has not materialised yet, which degrades to the
// pre-Stage-4 destroy rather than being mistaken for something else — the
// on_host/can_move split Stage 3 established). A named id the host cannot
// honour earns a corrective stock send, never a fuzzy guess; the
// section+condition matcher is reachable only through item_id == 0xFFFF.
void xrr_host_process_buy(u32 npc_host_id, const XrrItemSnapshot& snap,
                          HSteamNetConnection buyer, u16 buyer_avatar_id = u16(-1));

// Peer sold an item to the NPC — host transfers the avatar-held entity into the
// NPC (or promotes a never-shared peer-local id into one at the NPC), and
// broadcasts the delta carrying the id it actually used.
void xrr_host_process_sell(u32 npc_host_id, const XrrItemSnapshot& snap,
                           HSteamNetConnection seller, u16 seller_avatar_id = u16(-1));

// Host player traded locally — broadcast delta for a single item.
void xrr_host_broadcast_trade_delta(u32 npc_host_id, bool removed,
                                    const XrrItemSnapshot& snap);

// ── Trade transfer notification (called from TransferItem) ──────────────────

// Detects trade context (live NPC ↔ actor) and broadcasts delta.
void xrr_notify_trade_transfer(u16 from_id, u16 to_id, u16 item_id);

// True for ~2 s after xrr_notify_trade_transfer marked item_id as in-trade.
// Used by xrr_on_actor_item_drop/take to skip the world-item spawn channel
// (PLAYER_ITEM_DROP/PICKUP) — otherwise the actor's OnItemDrop fires during
// the trader transfer and host spawns a ground ghost under the seller.
// INV_ITEM_OP REMOVE/ADD still fires so PeerDb stays correct.
bool xrr_is_trade_transfer(u16 item_id);

// ── Open-pending flag for StartTrade re-entry ───────────────────────────────

void xrr_trade_set_open_pending(bool v);
bool xrr_trade_is_open_pending();
void xrr_trade_set_stock_pending(bool v);
bool xrr_trade_is_stock_pending();
bool xrr_trade_is_synced(u32 host_id);

// ── Deferred trader stock (mirror NPCs that spawn after stock message) ───────

// Called every frame — applies pending stock once mirror NPCs appear.
void xrr_tick_pending_trader_stock();

// ── Host: restock resync (buy_supplies hook) ───────────────────────────────
//
// A restock REPLACES the trader's stock: buy_supplies → CPurchaseList::process
// destroys the existing ruck (purchase_list.cpp:20) before spawning the new one
// (:68). So peers are brought up to date with a full corrective stock resend,
// not a stream of add-deltas — an add-only diff leaves every destroyed item on
// the peer forever, which is what the Stage 4 gate caught.

// Called after buy_supplies — schedules the deferred resync.
void xrr_host_restock_schedule(u16 npc_id);

// Called every frame from XrrNetManager::update — resends the full stock
// (corrective) to every peer holding a mirror of that trader.
void xrr_tick_restock_diffs();

// True if a restock resync is scheduled for this NPC (buy_supplies just spawned
// items that haven't materialized in CInventory yet).
bool xrr_host_restock_pending(u16 npc_id);

// Defer the TRADER_STOCK_RESP for this NPC until its restock resync processes,
// so a first-time requester gets the post-restock stock in one send instead of
// a pre-restock snapshot it would have to reconcile twice.
void xrr_host_defer_stock_send(u16 npc_id, HSteamNetConnection requester);

// Peer dropped: forget it as a stock recipient / parked requester. Connection
// handles are recycled, so a stale entry would send a new peer the stock of a
// trader it never opened.
void xrr_trade_forget_peer(HSteamNetConnection conn);

// ── Cleanup ──────────────────────────────────────────────────────────────────
void xrr_trade_sync_clear();
