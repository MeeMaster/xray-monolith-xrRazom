#pragma once

// NPC-mirror spine-bone lean callbacks. Mirror-only: peer avatars get their
// spine-bend natively from CActor's r_torso bone chain.
//
// xrr_install_mirror_lean  — upper-body roll driven from NET torso data.
//   Applied to bip01_spine / spine1 / spine2. Retried on every
//   ALIFE_NPC_STATE_BULK because set_visual_name rebuilds IKinematics and
//   clears all bone callbacks. Idempotent via spine0 callback pointer check.

class CObject;

void xrr_install_mirror_lean(CObject* mon);

// Drop the installed-state entry for an entity. Call before paths that
// rebuild the entity's IKinematics (visual swap) or on destruction so the
// next install actually runs.
void xrr_invalidate_mirror_lean(u16 id);
