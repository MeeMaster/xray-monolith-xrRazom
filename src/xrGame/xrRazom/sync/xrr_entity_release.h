#pragma once

// Online-safe teardown for a networked alife entity (host or peer side).
//
//   online  → GE_DESTROY event: the engine detaches inventory children via
//             GE_OWNERSHIP_REJECT, destroys children-first, then frees the CSE
//             and recycles the server id.
//   offline → CALifeSimulator::release (recursively releases children).
//   no CSE  → xrr_force_destroy_object fallback for an orphaned client object.
//
// NEVER call CALifeSimulator::release() directly on a possibly-online entity:
// release() only tears down the server CSE and frees the id (vfFreeID) while the
// live client CObject keeps running — orphaning it and recycling its id under a
// live object, which corrupts the object/id space and surfaces as a crash in
// unrelated code (e.g. physics collision on the MT thread).
void xrr_release_entity(u16 id);

// Authoritative id → server-entity resolve: the alife registry first (the
// common case), then xrServer's entity table for the engine's few live
// non-alife items — the CInventoryOwner::spawn_supplies NPC bolt is the one
// known population (server entity + client object, no registry entry). The
// registry is a subset of the entity table, so for registered items the two
// return the same object; ID_Parent on the result is the synchronously
// rewritten authoritative parent either way.
class CSE_Abstract;
CSE_Abstract* xrr_server_entity(u16 id);
