#pragma once

// xrr_mirror_apply.h
// Mirror NPC state application — extracted from xrr_net_rpc.cpp to keep dispatch logic clean.
// Handles ALIFE_NPC_STATE_BULK and ALIFE_NPC_SCRIPT_ANIM message types.

struct lua_State;
class XrrReader;

// Apply NPC state bulk update (position, yaw, health, flags, planner state, weapon state).
// Called from dispatch_typed() on ALIFE_NPC_STATE_BULK message.
void xrr_apply_npc_state_bulk(lua_State* L, XrrReader& rd);

// Apply NPC script animation (play cycle or add script animation).
// Called from dispatch_typed() on ALIFE_NPC_SCRIPT_ANIM message.
void xrr_apply_npc_script_anim(XrrReader& rd);

// Clear per-session monster ability edge-detection state.
void xrr_clear_monster_ability_state();
