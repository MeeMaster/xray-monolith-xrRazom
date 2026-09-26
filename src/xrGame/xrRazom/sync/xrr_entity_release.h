#pragma once

// Online-safe teardown for a networked alife entity (host or peer side).
//
//   online  → GE_DESTROY event: the engine detaches inventory children via
//             GE_OWNERSHIP_REJECT, destroys children-first, then frees the CSE
//             and recycles the server id.
//   offline → CALifeSimulator::release (recursively releases children).
//   no CSE  → xrr_destroy_client_object fallback for an orphaned client object.
//
// NEVER call CALifeSimulator::release() directly on a possibly-online entity:
// release() only tears down the server CSE and frees the id (vfFreeID) while the
// live client CObject keeps running — orphaning it and recycling its id under a
// live object, which corrupts the object/id space and surfaces as a crash in
// unrelated code (e.g. physics collision on the MT thread).
void xrr_release_entity(u16 id);

// Destroy a client object: through GE_DESTROY while its server entity exists,
// locally (detach, hide, setDestroy) for an orphan without one.
void xrr_destroy_client_object(u16 id);

// Authoritative id → server-entity resolve: the alife registry first (the
// common case), then xrServer's entity table for the engine's few live
// non-alife items — the CInventoryOwner::spawn_supplies NPC bolt is the one
// known population (server entity + client object, no registry entry). The
// registry is a subset of the entity table, so for registered items the two
// return the same object; ID_Parent on the result is the synchronously
// rewritten authoritative parent either way.
class CSE_Abstract;
CSE_Abstract* xrr_server_entity(u16 id);

// The peer-side ownership rule, silent: true when `id` belongs to the host
// rather than to this machine. Also declared in xrr_engine_bridge.h for the
// engine seams; here for the sync modules that ask it directly. Returns false
// outside a peer session, so it doubles as the session gate.
bool xrr_is_host_owned_entity(u16 id);

// True when xrRazom itself initiated a destroy for `id` on this frame or the
// previous one: the actor seams skip what a dying entity must not do, and the
// drop bridge must not answer a release with a DROP intent.
//
// Two frames because on a peer GE_* events are processed inline -- the reject
// normally fires inside xrr_release_entity -- but a deferred broadcast can
// land a frame later. Bounded to two frames of ids by construction, so a large
// surplus-release burst cannot grow it without bound.
bool xrr_release_in_flight(u16 id);
