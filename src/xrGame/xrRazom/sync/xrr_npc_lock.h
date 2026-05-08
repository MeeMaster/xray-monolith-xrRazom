#pragma once
#include <steam/isteamnetworkingsockets.h>

// Host-side NPC interaction lock.
// Prevents two players from talking to the same NPC simultaneously.
// Covers both trade and quest dialog.

bool xrr_npc_lock_try(u32 npc_host_id, HSteamNetConnection holder);
void xrr_npc_lock_release(u32 npc_host_id);
void xrr_npc_lock_release_all(HSteamNetConnection holder);
bool xrr_npc_lock_is_held(u32 npc_host_id);
bool xrr_npc_lock_is_held_by(u32 npc_host_id, HSteamNetConnection holder);

// Called every frame from XrrNetManager::update — auto-releases stale locks.
void xrr_npc_lock_tick();

// Called from end_session — clears all locks.
void xrr_npc_lock_clear();

// ── Local "busy NPC" set (all machines) ─────────────────────────────────────
// Tracks which NPCs are locked on THIS machine (by local_id).
// Immune to Anomaly scripts re-enabling talk. Used for hint + use suppression.

void xrr_npc_busy_add(u16 local_id);
void xrr_npc_busy_remove(u16 local_id);
bool xrr_npc_is_busy(u16 local_id);
