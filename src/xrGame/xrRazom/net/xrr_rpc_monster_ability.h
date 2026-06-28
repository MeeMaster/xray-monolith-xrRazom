#pragma once
#include "xrCore/_types.h"

// Monster ability effect types (wire-encoded as u8).
enum MonsterEffectType : u8
{
    ME_GRAVI_HIT        = 0x01,
    ME_PSY_START        = 0x02,
    ME_PSY_END          = 0x03,
    ME_VAMPIRE_START    = 0x04,
    ME_VAMPIRE_END      = 0x05,
    ME_PSYDOG_AURA_ON   = 0x06,
    ME_PSYDOG_AURA_OFF  = 0x07,
    ME_GRAVI_PREPARE     = 0x08,
    ME_GRAVI_PREPARE_END = 0x09,
    ME_STOMP_HIT         = 0x0A,  // pseudogigant stomp: camera shake + PPE on peer
    ME_POLTER_FLAME      = 0x0B,  // poltergeist flame: create flame particles at position
    ME_POLTER_DEATH      = 0x0C,  // poltergeist death: play death particles at position
    ME_POLTER_DETECT     = 0x0D,  // poltergeist detection: per-peer screen tint factor (param1=0..1)
};

// Host → specific peer: send a monster ability effect to the peer owning the
// given proxy. source_host_id is the monster performing the ability (peer uses
// it to look up the mirror for particles/sounds). No-op if proxy_host_id is
// not a registered player dummy.
void xrr_send_monster_ability_effect(u32 proxy_host_id,
                                     u32 source_host_id,
                                     u8  effect_type,
                                     u8  intensity,
                                     float param1,
                                     float dir_x, float dir_y, float dir_z);

// Broadcast a monster ability effect to ALL peers (visual-only, no proxy routing).
void xrr_broadcast_monster_ability_effect(u32 source_host_id,
                                          u8  effect_type,
                                          u8  intensity,
                                          float param1,
                                          float dir_x, float dir_y, float dir_z);

// Advance in-flight gravi waves — call once per frame from XrrNetManager::update().
void xrr_tick_gravi_waves();

// Clean up any active ability effects on local actor (call on disconnect/death).
void xrr_cleanup_monster_ability_effects();
