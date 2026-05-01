#pragma once

// Proxy-bone override callbacks.
//
// xrr_install_player_lean  — upper-body roll/pitch driven from NET torso data.
//   Applied to bip01_spine / spine1 / spine2. Retried on every PLAYER_STATE
//   and ALIFE_NPC_STATE_BULK because set_visual_name rebuilds IKinematics and
//   clears all bone callbacks. Idempotent via spine0 callback pointer check.
//
// xrr_install_detector_arm — left-arm raise for "detector active" state.
// xrr_uninstall_detector_arm — restores left-arm bones to animation control.
//   Applied to bip01_l_upperarm + bip01_l_forearm. Called from
//   ensure_mirror_detector on every PLAYER_EQUIPPED (section-change OR visual-
//   swap) so the arm pose self-heals after outfit swaps.  Idempotent via
//   upperarm callback pointer check.
//
// ADDING A NEW BONE OVERRIDE (e.g. "PDA held", "drinking"):
//   1. Write static callback(s) in xrr_player_lean.cpp with tunable constants.
//   2. Write install/uninstall following the detector-arm pattern below.
//   3. Declare here.
//   4. Call install from the relevant ensure_mirror_* function; call uninstall
//      when the state ends.

class CObject;

void xrr_install_player_lean(CObject* proxy);

void xrr_install_detector_arm(CObject* proxy);
void xrr_uninstall_detector_arm(CObject* proxy);
