#pragma once
#include <steam/steam_api_common.h>
#include <steam/isteamnetworkingsockets.h>
#include "xrCore/_stl_extensions.h"

struct XrrReader;
struct XrrItemSnapshot;
class  CInventoryOwner;

// ── Outbound sends (peer → host) ────────────────────────────────────────────

// Sends CONTAINER_OPEN kind=Npc (stage 6 — the former TRADER_STOCK request).
void xrr_request_trader_stock(u16 local_npc_id);
void xrr_send_trader_buy(u32 npc_host_id, const XrrItemSnapshot& snap);
void xrr_send_trader_sell(u32 npc_host_id, const XrrItemSnapshot& snap);

// ── Npc-kind snapshot arrival (peer side, stage 6) ──────────────────────────

// Final-chunk hand-off from xrr_receive_container_snapshot.
// stock=true (trade-stock sets — the old TRADER_STOCK_RESP semantics):
// cooldown gate (bypassed by `corrective` — the recovery for an id-addressed
// intent the host could not honour, when the peer's mirror is KNOWN wrong),
// local resolve (sync-uid → mirror, else the shared all.spawn id — static
// CAI_Trader traders are never mirror-registered), queue on a miss, and the
// trade-UI stock-pending handling.
// stock=false (join full-list sets — the old ALIFE_NPC_INVENTORY semantics):
// queued UNCONDITIONALLY on the uid-keyed pending queue, whose drain gives
// the 2/frame throttle and the SETTLE window the mirror weapon arm waits on
// — an immediate apply here is what minted duplicate weapons at the commit-2
// gate. No cooldown, no synced-trader latch, no stock-pending consumption.
void xrr_npc_snapshot_arrived(u32 host_id, u32 sync_uid,
                              xr_vector<XrrItemSnapshot>&& items,
                              u32 money, const char* cfg, size_t cfg_len,
                              bool corrective, bool stock);

// One Npc snapshot application onto a live local object (immediate stock
// arrival or drained from the pending queue): trade profile, the unified
// reconcile (kind=Npc), weapon re-assert. `stock` additionally stamps the
// reconcile cooldown and the synced-trader latch — join full-list applies
// must do neither (the latch would suppress the first-open stock solicit,
// leaving the peer off the restock-recipient list while the host restocks).
void xrr_apply_npc_snapshot(u16 local_id, u32 host_id,
                            xr_vector<XrrItemSnapshot>& items,
                            u32 money, const char* cfg, size_t cfg_len,
                            bool stock);

// Surplus-release mechanic for a LIVE NPC's inventory, used by the unified
// reconcile's Npc release arm: synchronously detach (slot teardown + container
// filters + parent clear) BEFORE queueing the async GE_DESTROY — a freed-but-
// still-listed item is a UAF for the AI best-weapon evaluator.
void xrr_npc_detach_destroy_items(CInventoryOwner* owner, const xr_vector<u16>& ids);

// Remember peer as a recipient of this trader's stock (restock resync
// targeting) — called by xrr_send_container_snapshot for ruck-scope Npc sends.
void xrr_trade_note_stock_recipient(u16 npc_id, HSteamNetConnection peer);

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
// NPC (or promotes a never-shared peer-local id into one at the NPC). The
// ownership seam states the transfer as ITEM_MOVE; TRADER_DELTA is retired
// (5d, proto 67) — see the note above xrr_host_process_buy's implementation.
void xrr_host_process_sell(u32 npc_host_id, const XrrItemSnapshot& snap,
                           HSteamNetConnection seller, u16 seller_avatar_id = u16(-1));

// ── Trade transfer notification (called from TransferItem) ──────────────────

// Detects trade context (live NPC ↔ actor): marks the item as in-trade (so the
// drop/pickup channels skip it) and, on a peer, sends the buy/sell intent up.
void xrr_notify_trade_transfer(u16 from_id, u16 to_id, u16 item_id);

// True for ~2 s after xrr_notify_trade_transfer marked item_id as in-trade.
// Used by xrr_on_actor_item_drop/take to skip the world-item spawn channel
// (PLAYER_ITEM_DROP/PICKUP) — otherwise the actor's OnItemDrop fires during
// the trader transfer and host spawns a ground ghost under the seller.
// ITEM_INTENT REMOVE/ADD still fires so PeerDb stays correct.
bool xrr_is_trade_transfer(u16 item_id);

// ── Open-pending flag for StartTrade re-entry ───────────────────────────────

void xrr_trade_set_open_pending(bool v);
bool xrr_trade_is_open_pending();
void xrr_trade_set_stock_pending(bool v);
bool xrr_trade_is_stock_pending();
bool xrr_trade_is_synced(u32 host_id);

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

// Defer the stock snapshot for this NPC until its restock resync processes,
// so a first-time requester gets the post-restock stock in one send instead of
// a pre-restock snapshot it would have to reconcile twice.
void xrr_host_defer_stock_send(u16 npc_id, HSteamNetConnection requester);

// Peer dropped: forget it as a stock recipient / parked requester. Connection
// handles are recycled, so a stale entry would send a new peer the stock of a
// trader it never opened.
void xrr_trade_forget_peer(HSteamNetConnection conn);

// ── Cleanup ──────────────────────────────────────────────────────────────────
void xrr_trade_sync_clear();
