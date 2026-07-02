#pragma once
#include "xrCore/_types.h"
#include "../core/xrr_engine_bridge.h"  // MonsterEffectType + ability-effect senders (engine-facing)

// Advance in-flight gravi waves — call once per frame from XrrNetManager::update().
void xrr_tick_gravi_waves();

// Clean up any active ability effects on local actor (call on disconnect/death).
void xrr_cleanup_monster_ability_effects();
