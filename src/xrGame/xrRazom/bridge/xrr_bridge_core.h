#pragma once

// Core predicates: the session's role, and whether an object is a mirror, an avatar
// or authored on another machine.

class CEntity;
class CObject;
class CSE_Abstract;
class CActor;

bool xrr_is_peer_session();

// This process hosts a session, with or without peers. False in solo: gate a
// path that must also run solo on !xrr_is_peer_session() instead.
bool xrr_is_host_session();

bool xrr_session_active();

// A host's session stays active while peerless; this needs a connected peer.
bool xrr_has_active_peers();

// A remote player's avatar, by the session's registry: false once the session ends.
bool xrr_is_player_dummy(u16 id);

// Use the predicates below instead of Local()/Remote(): those gate dormant
// vanilla MP paths.

// A peer's world from its a-life load until its level objects are removed:
// past the session's end, so nothing un-gates a mirror its driver left.
bool xrr_peer_world();

// Peer world, and entity alive outside a host-driven Die(). For creature-class code,
// whose class already says "the host's".
bool xrr_peer_world_live(const CEntity* entity);

// The host's creature on a peer, by class: CCustomMonster or CAI_Crow, alive or
// dead. Must stay equal to xrr_creature_is_mirrored.
bool xrr_is_npc_mirror(const CObject* obj);

// The record of a creature the host mirrors: not an actor, an a-life phantom or
// a peer task shadow.
bool xrr_is_host_creature_se(const CSE_Abstract* se);

// A live mirror NPC or an avatar: its hits, throws, shots and condition are
// authored on another machine. The avatar term is the class, so it holds until
// the object is destroyed, past the session's end.
bool xrr_is_remote_authored(const CObject* obj);
// Also a dead mirror.
bool xrr_is_remote_authored_or_corpse(const CObject* obj);
bool xrr_is_remote_authored_or_corpse_se(const CSE_Abstract* se);
// By id: the object when online, else its server entity.
bool xrr_is_remote_authored_or_corpse_at(u16 id);

// Every CActor but the local player's: avatars, live or leaving.
bool xrr_is_remote_actor(const CActor* actor);
