#pragma once

#include "xrCore/_vector3d.h"      // Fvector
#include "xrCore/_stl_extensions.h" // xr_string

class XrrNetManager;

// Local actor's last-broadcast snapshot. Owned by XrrNetManager::m_player_sync so it's
// reset cleanly on end_session and persists for the session's lifetime; mutated only
// from xrr_player_sync.cpp.
struct XrrPlayerSyncState
{
    // Outbound delta-compression baseline (PLAYER_STATE)
    Fvector pos {0, 0, 0};
    float   body_yaw    { 0 };
    float   torso_yaw   { 0 };
    float   torso_pitch { 0 };
    float   health      { 0 };
    float   radiation   { 0 };
    u8      flags       { 0 };
    u8      slot        { 0xFF };
    u8      vtier       { 0 };
    u32     tick_count  { 0 };
    bool    baseline_valid{ false };  // first send forces full snapshot

    // Addon-poll baseline (PLAYER_EQUIPPED — fired only on scope/silencer/GL change
    // while the same weapon stays active; section/slot transitions are caught by the
    // Lua poller).
    u8        last_addon_state { 0 };
    xr_string last_weapon_sec;
    u8        last_slot { 0 };
};

// Per-tick send: read local actor state, send PLAYER_STATE delta if changed.
void xrr_player_sync_tick(XrrNetManager* mgr);

// Per-tick poll: detect addon attach/detach on the active weapon, send PLAYER_EQUIPPED.
void xrr_player_sync_poll_addon(XrrNetManager* mgr);

// Force-send full PLAYER_STATE snapshot to a specific peer (join-time).
void xrr_player_sync_send_full(XrrNetManager* mgr, u64 to_netid);

// Send PLAYER_EQUIPPED with current addon state (read internally from the local actor).
// Routes via the host (broadcast to peers) or to-host (peers only). Lua entrypoint.
void xrr_player_sync_send_equipped(XrrNetManager* mgr,
                                   pcstr visual, pcstr armor_section,
                                   pcstr weapon_section, u8 slot);

// Reset baseline (on session end / level transition).
void xrr_player_sync_reset();
