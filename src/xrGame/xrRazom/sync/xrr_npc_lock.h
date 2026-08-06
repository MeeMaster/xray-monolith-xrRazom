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

// ── Peer-side pending lock state ────────────────────────────────────────────
// Set by xrr_request_npc_lock when the peer sends an NPC_LOCK request.
// Read by trader sync to correlate the lock with the trade request.

void xrr_request_npc_lock(u16 local_npc_id);
void xrr_send_npc_unlock(u32 npc_host_id);
u32  xrr_pending_npc_lock_host_id();
u16  xrr_pending_npc_lock_local_id();
void xrr_clear_pending_npc_lock();

// ── Local "busy NPC" set (all machines) ─────────────────────────────────────
// Tracks which NPCs are locked on THIS machine (by local_id).
// Immune to Anomaly scripts re-enabling talk. Used for hint + use suppression.

void xrr_npc_busy_add(u16 local_id);
void xrr_npc_busy_remove(u16 local_id);
bool xrr_npc_is_busy(u16 local_id);

// ── Peer-talkable sync (NPC_TALKABLE) ───────────────────────────────────────
// Host-computed "would vanilla let a peer talk to this NPC" verdict (xr_meet
// use condlist vs the nearest peer proxy — see xrr_patch_meet.script). Host
// stores it and broadcasts flips; peers store the received value and gate the
// talk hint + F-use through xrr_npc_talk_allowed (xrr_engine_bridge.h).

void xrr_npc_talkable_set(u16 npc_id, bool talkable);   // host: Lua-fed, sends on change
u8   xrr_npc_talkable_get(u16 npc_id);                  // host: snapshot writers (default 1)
void xrr_npc_talkable_forget(u16 npc_id);               // host: entity released/offlined
void xrr_npc_talkable_apply(u16 npc_id, u8 talkable);   // peer: inbound edge / spawn entry
