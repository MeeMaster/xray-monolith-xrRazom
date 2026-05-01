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

// Monster-only attack flag — set only by derive_flags_monster(),
// read only in the !is_stalker branch of apply path.
// Reuses stalker-only FLAG_CROUCH bit (safe: encode/decode paths are type-branched).
static const u8 FLAG_MONSTER_MELEE = 0x01;  // melee strike (m_state_attack)
