#pragma once
#include "xrCore/_types.h"

// The AI_FLAGS wire byte.
enum AiFlagBit : u8
{
    FLAG_CROUCH    = 0x01,
    FLAG_AIM       = 0x02,  // player-proxy path only
    FLAG_SAFE      = 0x04,  // player-proxy path only: weapon lowered
    // mental_state as a 2-bit field: 00 Free, 01 Danger, 10 Panic.
    FLAG_MENTAL_LO = 0x08,
    FLAG_MENTAL_HI = 0x10,
    FLAG_STRAPPED  = 0x20,
    FLAG_FIRING    = 0x40,
    FLAG_RELOAD    = 0x80,
};

// A bit in the player proxy's trailing MovingState() word: EMoveCommand stops at
// 1<<14 and engine consumers test specific mcX bits, so the top half is inert there.
static const u32 XRR_MSTATE_WOUNDED = (1ul << 31);
// The sender sits in a car: its AI_POS is the seat, never a place for a body.
static const u32 XRR_MSTATE_SEATED  = (1ul << 30);

// Monster flags reuse stalker bits; the encode/decode paths are type-branched.
// Bloodsucker visibility: neither bit set = fully visible.
static const u8 FLAG_MONSTER_VIS_PARTIAL = 0x08;
static const u8 FLAG_MONSTER_VIS_NONE    = 0x10;
