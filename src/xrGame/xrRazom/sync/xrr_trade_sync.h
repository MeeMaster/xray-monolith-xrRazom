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
void xrr_send_trader_stock(HSteamNetConnection peer, u32 npc_host_id);

// Peer-side: consumes one TRADER_STOCK_RESP chunk; on the final chunk (flags
// bit0) reconciles the reassembled stock into the local NPC's CInventory and
// returns true (false while more chunks are pending). open_trade_ui is
// honoured only on the final chunk.
bool xrr_receive_trader_stock(XrrReader& rd, bool open_trade_ui = true);

// Peer-side: applies a single item add/remove delta to the local NPC's inventory.
void xrr_apply_trader_delta(u32 npc_host_id, u8 action, const XrrItemSnapshot& snap,
                            u32 new_money);

// ── Deferred trade UI open ──────────────────────────────────────────────────

// Schedule trade UI opening after items spawn into the NPC mirror.
void xrr_schedule_trade_open(u16 local_npc_id);

// Called every frame from XrrNetManager::update.
void xrr_tick_trade_open();

// ── Host-side transaction processing ─────────────────────────────────────────

// Peer bought an item from the NPC — host removes it and broadcasts delta.
void xrr_host_process_buy(u32 npc_host_id, const XrrItemSnapshot& snap,
                          HSteamNetConnection buyer);

// Peer sold an item to the NPC — host spawns it and broadcasts delta.
void xrr_host_process_sell(u32 npc_host_id, const XrrItemSnapshot& snap,
                           HSteamNetConnection seller);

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

// ── Host: restock detection (buy_supplies hook) ────────────────────────────

// Called before buy_supplies — snapshots current inventory item IDs.
void xrr_host_restock_snapshot(u16 npc_id);

// Called after buy_supplies — schedules a deferred diff against the snapshot.
void xrr_host_restock_schedule(u16 npc_id);

// Called every frame from XrrNetManager::update — processes deferred diffs
// and broadcasts TRADER_DELTA for any new items.
void xrr_tick_restock_diffs();

// True if a restock diff is scheduled for this NPC (buy_supplies just spawned
// items that haven't materialized in CInventory yet).
bool xrr_host_restock_pending(u16 npc_id);

// Defer the TRADER_STOCK_RESP for this NPC until its restock diff processes.
// The diff broadcast excludes `requester` — it receives the complete stock
// instead (delta + full-stock to the same peer would double-spawn: the peer's
// reconcile can't see delta items still materializing in its mirror).
void xrr_host_defer_stock_send(u16 npc_id, HSteamNetConnection requester);

// ── Cleanup ──────────────────────────────────────────────────────────────────
void xrr_trade_sync_clear();
