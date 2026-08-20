#pragma once

// Peer-side host-ID adoption, ID resolution, and the ID diagnostics.
//
// The host↔peer translation map this file is named after is gone: every
// mirror class adopts the host's ID at mint, so a wire ID and the peer's local
// ID are the same number. What survives is the machinery that keeps adoption
// honest — a failed probe still mints a fresh ID, but nothing records it, so
// the entity ends up visible and identity-less, and the alarm is its only trace.

// Decide whether a mirror mint can adopt the host's ID outright. Returns
// host_id on a peer session when the ID is free in the local generator (pass it
// to spawn_item's xrr_requested_id), 0xffff otherwise. Probes first — the
// requested-ID path asserts on a taken ID.
u16 xrr_adopt_host_id(u32 host_id, const char* what);

// Record an id the peer just released, and whether its client object was still
// live (an ONLINE release frees the id server-side now and destroys the object a
// frame later). xrr_adopt_host_id then reports adoptions landing on such an id —
// the mechanism behind container items created at join and gone by first open.
// Purely observational; it does NOT decline the adoption.
void xrr_diag_note_released_id(u16 id, bool was_online);

// Per-world-entry teardown: print the ADOPT-OVER-RELEASED census and re-arm.
void xrr_diag_clear_released_ids();

// Close the previous world entry's adopt-fallback tally and re-arm. Called once
// per entry from the STATIC_LIVE_SET handler, ahead of the adopt-heavy join
// sweeps; the alarm fires from inside xrr_adopt_host_id past its threshold.
void xrr_adopt_fallback_new_entry();

// Resolve a wire (host) id to the local CObject*, or nullptr. A direct net_Find:
// adoption means the wire id IS the local id. It keeps a name because that
// equality is what physics_sync, destroyable_sync and telekinesis_sync depend
// on, so anything breaking it has one place to say so. The outbound direction
// needs no counterpart — a peer writes its own id.
class CObject;
CObject* xrr_resolve_host_id(u16 host_id);
