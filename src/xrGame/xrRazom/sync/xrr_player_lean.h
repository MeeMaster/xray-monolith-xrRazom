#pragma once

// Stalker-mirror upper-body bone callbacks.
//
// Two contributions, both applied to bip01_spine / spine1 / spine2:
//   • roll  — torso lean (Q/E peek). Player dummies only — AI broadcast never
//             sets PLAYER_LEAN, so NET_Last.o_torso.roll stays 0 for AI mirrors.
//   • pitch — danger-state aim pitch. Any CAI_Stalker mirror in eMentalStateDanger
//             tilts the upper body to aim, instead of only rotating the head.
//
// Visual swaps via set_visual_name rebuild the IKinematics — call sites retry
// after every PLAYER_STATE / ALIFE_NPC_STATE_BULK so the install self-heals.
// Idempotent: early-return when our callback is already on spine0.

class CObject;

void xrr_install_player_lean(CObject* proxy);
