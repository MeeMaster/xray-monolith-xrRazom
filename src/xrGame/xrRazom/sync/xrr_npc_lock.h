#pragma once
#include <steam/steam_api_common.h>
#include <steam/isteamnetworkingsockets.h>
#include "xrCore/_stl_extensions.h"  // xr_vector

// Host-side NPC interaction lock.
// Prevents two players from talking to the same NPC simultaneously.
// Covers both trade and quest dialog.

bool xrr_npc_lock_try(u32 npc_host_id, HSteamNetConnection holder);
void xrr_npc_lock_release(u32 npc_host_id);
// Releases every lock held by `holder` and returns the freed NPC host ids so the
// caller can finish the unlock (re-enable talk, clear busy, notify peers) for a
// peer that dropped without sending NPC_UNLOCK.
xr_vector<u32> xrr_npc_lock_release_all(HSteamNetConnection holder);
bool xrr_npc_lock_is_held(u32 npc_host_id);
bool xrr_npc_lock_is_held_by(u32 npc_host_id, HSteamNetConnection holder);

// Host-side full unlock for a single NPC: drops the lock, re-enables talk/trade
// and clears the busy flag on the host's copy, and broadcasts NPC_UNLOCK so all
// remaining peers re-enable talk on their mirror. Used when a peer disconnects
// mid-dialog and can no longer send the unlock itself.
void xrr_host_force_unlock_npc(u32 npc_host_id);

// Called every frame from XrrNetManager::update — auto-releases stale locks.
void xrr_npc_lock_tick();

// Called from end_session — clears all locks.
void xrr_npc_lock_clear();

// What the holder opened the lock FOR. A trade lock releases when the trade
// window closes; a dialog's lock must outlive the trade window nested inside it
// (closing trade from a conversation leaves you still talking).
enum XrrLockPurpose : u8 { XRR_LOCK_TALK, XRR_LOCK_TRADE };

// ── Peer-side pending lock state ────────────────────────────────────────────
// Set by xrr_request_npc_lock when the peer sends an NPC_LOCK request. The peer
// has one interaction at a time, so "pending" doubles as "held": the entry
// survives the grant and is what xrr_send_npc_unlock later names.

void xrr_request_npc_lock(u16 local_npc_id, XrrLockPurpose purpose = XRR_LOCK_TALK);
void xrr_send_npc_unlock(u32 npc_host_id);
u32  xrr_pending_npc_lock_host_id();
u16  xrr_pending_npc_lock_local_id();
XrrLockPurpose xrr_pending_npc_lock_purpose();
void xrr_clear_pending_npc_lock();

// ── Local "busy NPC" set (all machines) ─────────────────────────────────────
// Tracks which NPCs are locked on THIS machine (by local_id).
// Immune to Anomaly scripts re-enabling talk. Used for hint + use suppression.

void xrr_npc_busy_add(u16 local_id);
void xrr_npc_busy_remove(u16 local_id);
bool xrr_npc_is_busy(u16 local_id);

// ── Per-NPC capability sync (NPC_FLAGS) ─────────────────────────────────────
// Host-computed facts a mirror cannot derive, because the schemes producing them
// never run on it. See the NPC_FLAGS entry in xrr_net_rpc.h.
enum XrrNpcFlag : u8
{
    XRR_NPC_TALKABLE = 1 << 0,   // xr_meet `use` vs the nearest peer proxy
    XRR_NPC_TRADER   = 1 << 1,   // the NPC's logic section has a `trade` line
};

void xrr_npc_flags_set(u16 npc_id, bool talkable, bool trader);  // host: Lua-fed, sends on change
u8   xrr_npc_flags_get(u16 npc_id);                 // host: snapshot writers (default: talkable)
void xrr_npc_flags_forget(u16 npc_id);              // host: entity released (NOT offlined — flags outlive that)
void xrr_npc_flags_apply(u16 npc_id, u8 flags);     // peer: inbound edge / spawn entry
bool xrr_npc_is_trader(u16 local_id);               // peer: replicated XRR_NPC_TRADER bit

// ── Trade-initiated interaction lock ────────────────────────────────────────
// The lock used to be taken only by the talk path, so the host refused a stock
// request from anyone not in a dialog — which is every mod that trades without
// one. Trade is now its own way in to the same lock, on both machines, through
// the single CUIGameSP::StartTrade chokepoint.

// True = do NOT open the trade window: a lock request is in flight (its grant
// re-enters the open), or the NPC is taken by someone else.
bool xrr_trade_acquire_lock(u16 npc_local_id);

// Trade window opened / closed (Lua: ActorMenu_on_mode_changed). Close releases
// the lock only if this machine took it FOR the trade AND a window actually
// opened — a dialog's lock is left alone, and so is one whose window is still in
// flight (closing your own inventory mid-handshake must not cancel it).
void xrr_trade_ui_opened();
void xrr_on_trade_ui_closed();

// Peer: our trade lock was granted. Until it lands the host has locked nothing
// on our behalf, so the watchdog below has nothing to reclaim.
void xrr_trade_lock_granted();

// Called every frame from XrrNetManager::update — reclaims a trade lock whose
// window neither opened nor is still coming. The close hook cannot cover this:
// the trade window is Anomaly's Lua one, so release depends on a third-party
// script reaching change_last_mode(0), and a trade open can be vetoed with no
// window at all (ui_inventory's init_mode always sets flags.ret but only calls
// start() when the actor is alive and the keybind passes). Level change and
// actor death strand a lock the same way.
void xrr_trade_lock_tick();

// Host: forget a trade lock we no longer hold (the timeout force-released it),
// so the eventual window close cannot release whoever inherited the NPC.
void xrr_host_forget_trade_lock(u16 npc_id);

// Peer: the host says this NPC is unlocked — drop our claim on it. The host
// self-heals a stale lock on its timeout; the peer has none, and would otherwise
// refuse every further F-press on that NPC.
void xrr_peer_forget_lock(u32 npc_host_id);
