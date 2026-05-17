#pragma once

// Proxy-bone override callbacks.
//
// xrr_install_player_lean  — upper-body roll/pitch driven from NET torso data.
//   Applied to bip01_spine / spine1 / spine2. Retried on every PLAYER_STATE
//   and ALIFE_NPC_STATE_BULK because set_visual_name rebuilds IKinematics and
//   clears all bone callbacks. Idempotent via spine0 callback pointer check.

class CObject;

void xrr_install_player_lean(CObject* proxy);

// Drop the installed-state entry for an entity. Call before paths that
// rebuild the entity's IKinematics (visual swap) or on destruction so the
// next install actually runs.
void xrr_invalidate_player_lean(u16 id);
