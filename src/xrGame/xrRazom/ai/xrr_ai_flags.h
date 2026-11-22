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
    FLAG_RELOAD    = 0x80,  // player-proxy path only: an NPC's reload is an NPC_STATE_EDGE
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

// Action codes for MONSTER_CONTROL_EDGE (the `action` byte).  Only JUMP_BEGIN,
// ROT_JUMP_BEGIN and FAKE_DEATH_BEGIN carry a meaningful `arg`; the rest send arg=0.
enum MonsterControlEdge : u8
{
    MCE_JUMP_BEGIN       = 0,  // arg = entry_state (cur<<4)|prev (EStateAnimJump)
    MCE_JUMP_GROUND      = 1,
    MCE_JUMP_END         = 2,
    MCE_ROT_JUMP_BEGIN   = 3,  // arg = flags: bit0 right, bit1 eStopAtOnce, bit2 eRotateOnce
    MCE_ROT_JUMP_END     = 4,
    MCE_PSY_HIT_BEGIN    = 5,
    MCE_PSY_HIT_END      = 6,
    MCE_THREATEN_BEGIN   = 7,
    MCE_THREATEN_END     = 8,
    MCE_FAKE_DEATH_BEGIN = 9,  // arg = zombie anim_triple_death variant index (0..3)
    MCE_FAKE_DEATH_END   = 10,
};

// Sub-action of NPC_STATE_EDGE, after the u16 host id.
enum NpcStateEdge : u8
{
    NSE_WEAPON_STATE = 0,  // into or out of a reload: u8 EWeaponStates being entered, u8 reload substate
    NSE_INVULNERABLE = 1,  // u8 0/1
};

// Delta-mask bits for ALIFE_NPC_STATE_BULK entries.
// Only fields whose bit is set are present in the wire payload after (host_id, mask).
enum AiStateMask : u16
{
    AI_POS          = 0x0001,  // position changed > threshold
    AI_YAW          = 0x0002,  // body (model) yaw changed
    AI_AIM          = 0x0004,  // torso yaw or pitch changed
    AI_HEALTH       = 0x0008,  // health changed
    AI_FLAGS        = 0x0010,  // NPC bulk: body_state_flags / active_slot / velocity_tier (3 bytes).
                               // PLAYER_STATE: flags / slot / u32 mstate (actor Moving() bitfield).
    AI_TORCH         = 0x0020, // stalker-only: head-torch lit (u8 0/1), in every stalker entry.
                               // The peer lights the mirror's own torch, the host's item.
    AI_WEAPON_STATE  = 0x0100, // PLAYER_STATE only: weapon state machine + reload substate
    PLAYER_RADIATION = 0x0200, // player-specific: radiation level (f32)
    PLAYER_LEAN      = 0x0400, // player-specific: torso roll (Q/E peek lean) — f32 radians
    PLAYER_VEL       = 0x2000, // player-specific: commanded acceleration despite the name
                               // (NET_SavedAccel, f32×3)
    PLAYER_PHYS      = 0x4000, // player-specific: SPHNetState linear_vel (f32×3) + quaternion
                               // (f32×4); position comes from AI_POS.
    AI_AIM_TARGET    = 0x8000, // u16 host_id (0xFFFF = clear; the host actor as XRR_PARENT_HOST_ACTOR).
                               // Stalker: the CSightAction target, edge only; overrides head/aim,
                               // not body yaw. Monster: the current enemy, in every entry.
};

// AI_AIM_TARGET sentinel: the receiving peer's own avatar, which has no local object
// there; the host substitutes it per receiver. 0xFFFF stays "no object target".
constexpr u16 XRR_AIM_TARGET_SELF = 0xFFFE;
