#pragma once

// World: a-life and server-entity seams, create / release / online gates, the peer
// world build, scheduler views, destroyables and explosives, zones and physics.

class CObject;
class CGameObject;
class CPhysicsShell;
class CSE_Abstract;
class CSE_ALifeCreatureActor;
struct SHit;

// xrr_is_remote_authored_or_corpse plus a rate-limited log line for the refused write.
bool xrr_script_health_write_refused(u16 id);

// In a session: obj's server entity is gone, or names another section. A destroy
// releases the server half inline and the CObject outlives it until the destroy
// pass, so id-keyed script mdata reads nil in that window.
bool xrr_server_entity_lost(const CObject* obj);

// -1.f when there is nothing to add (peer, solo, peerless host). Cheap per call.
float xrr_nearest_peer_dist_sq(const Fvector& pos);

// Returns host_actor_dist unchanged with no session.
float xrr_nearest_actor_distance(const Fvector& obj_pos, float host_actor_dist);

// Host only. For a CWeapon pass the OWNER's id.
bool xrr_peer_wants_crow_id(u16 id);

void xrr_stat_sched_bubble_hit();

// fwd is unit-length in XZ, zero when facing is unknown. Mirrors XrrNetManager::PeerView.
struct XrrPeerAnchor { Fvector pos; Fvector fwd; bool scoped; };

// Host-only, 0 elsewhere. For engine passes centred on the host camera alone —
// CalculateBonesThread would otherwise give an NPC near a remote peer no bone updates.
u32 xrr_peer_anchors(XrrPeerAnchor* out, u32 max_count);

// True on a connected peer: the caller must suppress its local health/break/fuse
// logic, whether or not the hit was forwarded.
bool xrr_send_peer_destroyable_hit(u16 target_id, const SHit& hit);

// Call on the fatal alive→dead transition only.
void xrr_on_destroyable_destroyed(u16 object_id, const Fvector& hit_dir);

void xrr_on_explosive_exploded(u16 object_id, u16 initiator_id,
                               const Fvector& pos, const Fvector& normal);

// Defined in the engine .cpp files that see the full types. True = right type, done.
bool xrr_is_explosive_item(CObject* obj);
bool xrr_force_destroy_object(CObject* obj, const Fvector& hit_dir);
bool xrr_force_break_object(CObject* obj);
bool xrr_force_explode_object(CObject* obj, u16 initiator_id,
                              const Fvector& pos, const Fvector& normal);
bool xrr_hide_explosive_object(CObject* obj);
bool xrr_force_kill_lamp(CObject* obj);

// True while the peer replays a host explosion: CExplosive must skip fragment
// hits and the blast wave, the host already applied the damage.
bool xrr_is_peer_explosion();

// Call for every alife object about to be released: alife_release bypasses
// CActor::OnItemDrop.
void xrr_on_alife_actor_item_release(u16 item_id, u16 parent_id);

// The true teardown seam, not the offline switch. Takes the CSE so the creature
// test works while the entity is offline.
void xrr_on_alife_entity_release(CSE_Abstract* se);

// A new entity entered the registry (not a load). Host: queued for its creation row,
// which is written once the minting code has finished the entity.
void xrr_on_alife_object_added(u16 id);

// The a-life offline switch, for every object: items, world objects and creatures.
void xrr_on_alife_object_offline(u16 id);
// The a-life online switch, after the creature's children came online with it.
void xrr_on_alife_npc_online(u16 id);
// A squad's online flag or membership changed; a-life or main thread.
void xrr_on_alife_squad_changed(u16 squad_id);

void xrr_on_object_net_spawn(CGameObject* obj);

void xrr_on_server_item_reject(u16 item_id, u16 parent_id);
// Fires BEFORE Process_event_ownership writes the new parent.
void xrr_on_world_item_taken(u16 item_id, u16 new_parent);
// Takes the pre-destroy parent: ID_Parent already reads 0xffff by then.
void xrr_on_server_object_destroy(u16 object_id, u16 parent_at_destroy);

void xrr_on_item_shell_frozen(CPhysicsShell* shell, bool frozen);

void xrr_on_campfire_toggle(u16 campfire_id, bool turned_on);

// Call after m_eZoneState is assigned and after the event queue drain, so the
// broadcast order is the applied order.
void xrr_on_zone_state_switch(CGameObject* zone, u8 old_state, u8 new_state);

void xrr_on_phys_impulse(u16 target_id, const Fvector& hit_pos,
                         const Fvector& dir, float impulse, u16 bone_id);

// A host prop on a peer or a car another machine drives: skip local collision damage.
bool xrr_is_peer_kinematic_prop(u16 id);

// Call from CALifeGraphRegistry::update() as the actor CSE first registers, before
// setup_current_level() reads its vertex. True if it relocated the actor.
bool xrr_relocate_join_actor(CSE_ALifeCreatureActor* actor);

// 0xffff = none leased; fall through to the vanilla mint.
u16 xrr_lease_draw();

bool xrr_client_alife_create_blocked(const char* what);
// Peer, inside the chain window: queues a parented create for its container PUT. Returns se.
CSE_Abstract* xrr_note_client_alife_create(CSE_Abstract* se);

// Gate the luabind THUNKS only, never the C++ symbols: xrr_release_entity's
// engine callers are host-directed applies that must always run.
bool xrr_peer_release_blocked_se(CSE_Abstract* se, const char* what);
bool xrr_peer_release_blocked(u16 id, const char* what);

// Peer, luabind thunks only: a script write to the switch flags of a host creature, a
// host squad or an avatar. xrRazom pins those flags from C++, which never meets this.
bool xrr_peer_switch_write_refused(const CSE_Abstract* se, const char* what);
// Peer, luabind thunks only: alife():kill_entity or se:kill on a host creature.
bool xrr_peer_kill_entity_refused(const CSE_Abstract* se, const char* what);
// Peer, game_object:kill only: a host creature or another player's avatar. The host's
// deaths reach a peer through Die(), which never meets this.
bool xrr_peer_script_kill_refused(const CObject* obj);

// alife():teleport_object's luabind thunk; true = handled, skip the engine call. A world
// fixture's move: the host makes it and tells the peers, a peer asks the host.
bool xrr_alife_teleport_routed(u16 id, u16 gvid, u32 lvid, const Fvector& pos);

// Only answers by id: the caller restricts it to creature CSEs other than the
// local actor.
bool xrr_peer_blocks_online(u16 id);

// Peer: true while a destroyed copy of `id` (or a child) still holds a client slot,
// for up to 5 s. An online then would land on a duplicate id.
bool xrr_peer_online_waits(u16 id);

// Peer: a ground item the last cut built on this level, never online since, whose
// client_data a failed switch-online must not clear. False on the host.
bool xrr_peer_keeps_row_client_data(u16 id);

// spawn_new_objects(), between fill_new_spawns and spawn_new_spawns: keep only the
// actor's spawn, prepare the id space, move the clock, arm the build flag. No-op
// unless a peer build holds a complete cut.
void xrr_peer_build_begin(xr_vector<u16>& spawns);   // ALife::_SPAWN_ID
// spawn_new_objects(), after spawn_new_spawns: registers the host's rows, then
// closes the build.
void xrr_peer_build_end();
// True between begin and end: the [spawn] and trader supply paths create nothing.
bool xrr_peer_world_build_active();
