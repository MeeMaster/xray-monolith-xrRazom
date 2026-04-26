#pragma once

// Thin bridge between vanilla engine code and xrRazom networking.
// Engine files include only this header — they see no xrRazom internals.

// Called from CInventoryOwner::OnReceiveInfo when the actor acquires a new
// info portion (via dialog, task completion, or direct Lua give_info_portion).
// No-op when no host session is active.
void xrr_on_actor_info_portion(const char* info_id);

// Returns true when the given entity id is a peer-mirror NPC spawned by xrRazom.
// Use this instead of Local()/Remote() flags — those gate dormant vanilla MP paths
// and must not be repurposed for xrRazom mirror detection.
bool xrr_is_mirror_npc(u16 id);

// Returns the EMovementType the last AI_FLAGS sync applied to the mirror with
// this client_id, cast to u8. Returns 0xFF when no AI_FLAGS has been received
// yet for this mirror (caller treats as "unknown"). Used by CAI_Stalker::UpdateCL
// to decide whether to run the position-derived movement_type fallback for
// scripted NPCs whose host-side velocity is suppressed.
u8 xrr_mirror_last_movement_type(u16 client_id);

// Called from CMissile::activate_physic_shell when an NPC throws a grenade.
// Reads throw_target() from the CAI_Stalker to send intended throw destination, not physics result.
// No-op when there are no peers or when the thrower is a mirror NPC.
void xrr_send_grenade_throw(u32 thrower_id, pcstr section);

class CGameObject;

// Called from CGameObject::net_Spawn after the engine brings the object online.
// On the host, broadcasts ALIFE_ENTITY_ONLINE for stalkers/monsters so peers can
// mirror them. Filters out the actor, peer-proxy stalkers, and proxies with a
// queued initial weapon (those are handled separately).
// No-op on non-host or outside an active session.
void xrr_on_object_net_spawn(CGameObject* obj);

// Called from CEntityAlive::Die for any dying entity.
// On the host, broadcasts ENTITY_RELEASED so peers release their mirror.
// Filters out the actor (handled by its own flow).
// No-op on non-host or outside an active session.
void xrr_on_entity_die(CGameObject* victim);

