#pragma once
#include <steam/isteamnetworkingsockets.h>

struct XrrReader;

// ── Outbound sends (peer → host) ────────────────────────────────────────────

void xrr_request_trader_stock(u16 local_npc_id);
void xrr_send_trader_buy(u32 npc_host_id, pcstr section, float condition, u16 ammo_count, u8 remaining_uses);
void xrr_send_trader_sell(u32 npc_host_id, pcstr section, float condition, u16 ammo_count, u8 remaining_uses);

// ── Trader stock request/response ────────────────────────────────────────────

// Host-side: serialize NPC's CInventory into a TRADER_STOCK_RESP message and
// send to the requesting peer.
void xrr_send_trader_stock(HSteamNetConnection peer, u32 npc_host_id);

// Peer-side: receives TRADER_STOCK_RESP — reconciles items into the local NPC's
// CInventory. If open_trade_ui is true, schedules the deferred trade UI open.
void xrr_receive_trader_stock(XrrReader& rd, bool open_trade_ui = true);

// Peer-side: applies a single item add/remove delta to the local NPC's inventory.
struct XrrStrView;
void xrr_apply_trader_delta(u32 npc_host_id, u8 action, XrrStrView section,
                            float condition, u16 ammo_count, u8 remaining_uses,
                            u32 new_money);

// ── Deferred trade UI open ──────────────────────────────────────────────────

// Schedule trade UI opening after items spawn into the NPC mirror.
void xrr_schedule_trade_open(u16 local_npc_id);

// Called every frame from XrrNetManager::update.
void xrr_tick_trade_open();

// ── Host-side transaction processing ─────────────────────────────────────────

// Peer bought an item from the NPC — host removes it and broadcasts delta.
void xrr_host_process_buy(u32 npc_host_id, const char* section,
                          float condition, u16 ammo_count, u8 remaining_uses,
                          HSteamNetConnection buyer);

// Peer sold an item to the NPC — host spawns it and broadcasts delta.
void xrr_host_process_sell(u32 npc_host_id, const char* section,
                           float condition, u16 ammo_count, u8 remaining_uses,
                           HSteamNetConnection seller);

// Host player traded locally — broadcast delta for a single item.
void xrr_host_broadcast_trade_delta(u32 npc_host_id, bool removed,
                                    const char* section, float condition,
                                    u16 ammo_count, u8 remaining_uses);

// ── Trade transfer notification (called from TransferItem) ──────────────────

// Detects trade context (live NPC ↔ actor) and broadcasts delta.
void xrr_notify_trade_transfer(u16 from_id, u16 to_id, u16 item_id);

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

// ── Cleanup ──────────────────────────────────────────────────────────────────
void xrr_trade_sync_clear();
