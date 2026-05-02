#pragma once
#include "xrCore/_types.h"

// AI_FLAGS byte — wire format shared by xrr_ai_broadcast, xrr_mirror_apply, xrr_mirror_registry.
// Encoder: xrr_ai_broadcast.cpp  Decoders: xrr_mirror_apply.cpp, xrr_mirror_registry.cpp
enum AiFlagBit : u8
{
    FLAG_CROUCH    = 0x01,
    FLAG_RUN       = 0x02,
    FLAG_SPRINT    = 0x04,
    // bits 0x08+0x10 encode mental_state as a 2-bit field:
    //   00 = Free, 01 = Danger, 10 = Panic  (11 unused)
    FLAG_MENTAL_LO = 0x08,
    FLAG_MENTAL_HI = 0x10,
    // Weapon visually slung on back (CWeapon::strapped_mode).
    FLAG_STRAPPED  = 0x20,
    // Host NPC is currently firing (active weapon IsWorking() == true)
    FLAG_FIRING    = 0x40,
    // Active weapon is in eReload state (player and NPC).
    FLAG_RELOAD    = 0x80,
};

// Monster-only flags — set only by derive_flags_monster(),
// read only in the !is_stalker branch of apply path.
// Reuse stalker-only bits (safe: encode/decode paths are type-branched).
static const u8 FLAG_MONSTER_MELEE       = 0x01;  // any melee attack animation
static const u8 FLAG_MONSTER_TURN_LEFT   = 0x02;  // turning left (from current animation)
static const u8 FLAG_MONSTER_TURN_RIGHT  = 0x04;  // turning right (from current animation)
// 2-bit bloodsucker visibility field (partial / no_visibility / full):
static const u8 FLAG_MONSTER_VIS_PARTIAL = 0x08;  // partial_visibility (shimmer)
static const u8 FLAG_MONSTER_VIS_NONE    = 0x10;  // no_visibility (fully cloaked)
static const u8 FLAG_MONSTER_JUMP        = 0x20;  // CControlJump active (airborne jump attack)
static const u8 FLAG_MONSTER_JUMP_GROUND = 0x40;  // CControlJump in ground/landing phase
