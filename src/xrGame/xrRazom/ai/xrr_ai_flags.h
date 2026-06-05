#pragma once
#include "xrCore/_types.h"

// AI_FLAGS byte — wire format shared by xrr_ai_broadcast, xrr_mirror_apply, xrr_mirror_registry.
// Encoder: xrr_ai_broadcast.cpp  Decoders: xrr_mirror_apply.cpp, xrr_mirror_registry.cpp
enum AiFlagBit : u8
{
    FLAG_CROUCH    = 0x01,
    FLAG_RUN       = 0x02,  // NPC AI path only — never written by derive_player_flags()
    FLAG_SPRINT    = 0x04,  // NPC AI path only — never written by derive_player_flags()
    // Player-proxy path repurposes these two bits (derive_player_flags() never writes FLAG_RUN/FLAG_SPRINT):
    FLAG_AIM       = 0x02,  // player is zoomed/RMB-aiming (weapon in hand, scoped)
    FLAG_SAFE      = 0x04,  // player weapon lowered / safe mode (B key) — proxy-only
    // Intentional aliases: same value, mutually exclusive encode paths.
    // If either is renumbered the assert below fires.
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

static_assert(u8(FLAG_AIM) == u8(FLAG_RUN),     "FLAG_AIM and FLAG_RUN must share the same bit");
static_assert(u8(FLAG_SAFE) == u8(FLAG_SPRINT),  "FLAG_SAFE and FLAG_SPRINT must share the same bit");

// Monster-only flags — set only by derive_flags_monster(),
// read only in the !is_stalker branch of apply path.
// Reuse stalker-only bits (safe: encode/decode paths are type-branched).
static const u8 FLAG_MONSTER_MELEE       = 0x01;  // any melee attack animation
// 2-bit bloodsucker visibility field (partial / no_visibility / full):
static const u8 FLAG_MONSTER_VIS_PARTIAL = 0x08;  // partial_visibility (shimmer)
static const u8 FLAG_MONSTER_VIS_NONE    = 0x10;  // no_visibility (fully cloaked)
static const u8 FLAG_MONSTER_JUMP        = 0x20;  // CControlJump active (airborne jump attack)
static const u8 FLAG_MONSTER_JUMP_GROUND = 0x40;  // CControlJump in ground/landing phase

// Monster ability enum — occupies the `slot` byte for monsters in the AI_FLAGS field.
// Monsters don't use inventory slots (always 0xFF), so we repurpose that byte.
// Mutually exclusive: a monster runs one special ability at a time.
enum MonsterAbility : u8
{
    MA_NONE               = 0x00,
    MA_BURER_SHIELD       = 0x01,
    MA_BURER_GRAVI_PREP   = 0x02,
    MA_BURER_GRAVI_FIRE   = 0x03,
    MA_CONTROLLER_PSY_0   = 0x04,  // prepare
    MA_CONTROLLER_PSY_1   = 0x05,  // start (death_glide_start)
    MA_CONTROLLER_PSY_2   = 0x06,  // pull (hit)
    MA_CONTROLLER_PSY_3   = 0x07,  // end (death_glide_end)
    // Direct SetCurAnim(eAnimThreaten) growl/howl by bloodsucker, dog,
    // pseudodog, flesh — NOT the CControlThreaten com (that's MONSTER_THREATEN_*
    // since 2026-05-26 and never sets eAnimThreaten as cur_anim).  Detected
    // host-side by cur_anim polling; replicated peer-side via
    // set_override_animation(eAnimThreaten).
    MA_THREATEN_ANIM      = 0x08,
    MA_BLOODSUCKER_VAMPIRE = 0x09,
    MA_BURER_ANTIAIM      = 0x0A,
    MA_RUN_ATTACK         = 0x0B,  // eControlRunAttack lunge (bloodsucker, boar, pseudogigant)
    MA_ROTATION_JUMP_L    = 0x0C,  // eControlRotationJump dodge left
    MA_ROTATION_JUMP_R    = 0x0D,  // eControlRotationJump dodge right
    MA_GIGANT_STOMP       = 0x0E,  // eControlThreaten ground stomp (pseudogigant)
    MA_POLTER_FLAME       = 0x0F,  // poltergeist flame thrower active
    MA_BURER_TELE         = 0x10,  // burer telekinesis active (hold phase)
    MA_POLTER_TELE        = 0x11,  // poltergeist telekinesis active
    // CStateMonsterAttackOnRun fires set_override_animation(eAnimAttackOnRun{L|R})
    // from update_attack() when in good_attack_angle + good_attack_dist range.
    // Host's override polled in derive_monster_ability; peer replicates via
    // set_override_animation in apply_monster_ability — same shape as
    // MA_THREATEN_ANIM.
    MA_ATTACK_ON_RUN_L    = 0x12,  // attack-on-run swing leftward
    MA_ATTACK_ON_RUN_R    = 0x13,  // attack-on-run swing rightward
};
