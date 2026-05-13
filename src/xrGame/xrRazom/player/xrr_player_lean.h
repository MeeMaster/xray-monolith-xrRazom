#pragma once

// Proxy-bone override callbacks.
//
// xrr_install_player_lean  — upper-body roll/pitch driven from NET torso data.
//   Applied to bip01_spine / spine1 / spine2. Retried on every PLAYER_STATE
//   and ALIFE_NPC_STATE_BULK because set_visual_name rebuilds IKinematics and
//   clears all bone callbacks. Idempotent via spine0 callback pointer check.

class CObject;

void xrr_install_player_lean(CObject* proxy);
