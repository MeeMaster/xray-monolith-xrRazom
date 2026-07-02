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

// Replay host-owned NPC weapon fire.  Called from dispatch_typed() on NPC_SHOTS:
// reliable, host→all, per-tick coalesced shell counts.  Each mirror stalker fires
// exactly `shells` bullets through the magazined fire machine.  Sole driver of
// mirror bullet fire — supersedes the FLAG_FIRING/shot_delta reconstruction.
// Wire: u16 count, count × { u32 host_id, u8 shells }.
void xrr_apply_npc_shots(XrrReader& rd);

// Clear per-session monster ability edge-detection state.
void xrr_clear_monster_ability_state();

// Erase one mirror's ability edge-detection state. Called from the
// MirrorRegistry teardown paths (remove_client / move_to_dead) so a recycled
// client_id can't inherit a stale ability edge (misfired StopParticles on a
// fresh CBurer).
void xrr_erase_monster_ability_state(u16 client_id);
