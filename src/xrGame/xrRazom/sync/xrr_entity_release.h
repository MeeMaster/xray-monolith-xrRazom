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

// Wave 6 stage 0 -- the cause discriminator for s_pending_peer_destroys.
//
// True when xrRazom ITSELF initiated a destroy for `id` on this frame or the
// previous one. The peer-destroy queue is fed from Process_event_reject, which
// records the item and its old parent but NOT who detached it -- and that is the
// one thing the 2026-07-28 gate could not resolve. The 17 releases it measured
// were all peer-side fallback-spawned mirror weapons ejected ~1 s after being
// minted, with release_weapon firing for none of them; whether the detach came
// from our own GE_DESTROY cascade or from the corpse's re-enabled brain
// (move_to_dead erases the mirror registration, so xrr_is_mirror_npc goes false
// and CAI_Stalker::Think resumes running brain().update()) decides whether that
// churn is ours to delete or the engine's to work with.
//
// Two frames, because on a peer the GE_* events are processed inline -- the
// reject normally fires INSIDE xrr_release_entity -- but a deferred broadcast
// can land a frame later. Bounded to two frames of ids by construction, so a
// 1293-item surplus loop cannot grow it without bound.
bool xrr_release_in_flight(u16 id);
