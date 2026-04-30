#pragma once

// Shared helper functions for mirror NPC and player dummy state application.
// Extracted from xrr_mirror_apply.cpp for reuse by xrr_player_sync.cpp.

class XrrNetManager;
class CCustomMonster;
class CAI_Stalker;

#include "../net/xrr_net_rpc.h"  // for AiStateMask
#include "xrCore/_vector3d.h"    // for Fvector

// Apply NET deque update for interpolation. timestamp_ms is the wall-clock
// instant the snapshot represents in the receiver's clock space (already
// translated from the sender's clock by the caller). Used as
// CCustomMonster::net_update::dwTimeStamp; regular spacing here is what lets
// the engine's interpolator render smoothly.
// Called from both NPC mirror sync and player dummy sync.
void apply_net_update(CCustomMonster* mon, u16 mask,
    const Fvector& pos, float body_yaw, float torso_yaw, float torso_pitch, float torso_roll, float health,
    u32 timestamp_ms);

// Apply strapped mode to weapon.
void apply_strapped_mode(CAI_Stalker* st, u8 flags, u8 slot, u16 client_id);

// Apply firing state for NPC mirrors (edge-based FLAG_FIRING / FLAG_RELOAD).
// Player proxies use CProxyStalker::apply_fire() instead.
void apply_firing_state(XrrNetManager* mgr, CAI_Stalker* st, u8 flags, u16 client_id, u32 host_id, u8 shot_delta = 0);

// Apply stalker flags for NPC mirrors (body/movement/mental state, strap, firing).
// Player proxies use CProxyStalker::apply_flags() instead.
void apply_stalker_flags(XrrNetManager* mgr, CAI_Stalker* st, u8 flags, u8 slot, u8 vtier, u16 client_id, u32 host_id, u8 shot_delta = 0);
