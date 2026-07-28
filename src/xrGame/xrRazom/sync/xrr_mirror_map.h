#pragma once

// Shared host_id ↔ peer-local id translation for all dynamic visual mirrors
// (items, generic physics objects, debris, lamps, vehicles, ...).
//
// Three peer-side states recorded uniformly:
//   • identity     — peer's all.spawn copy IS the host's object (map records N → N)
//   • mirrored     — host runtime-spawned; peer alife allocated a fresh local id
//   • absent       — not in the map at all (either never seen or already released)
//
// `xrr_local_to_host_item_id` keeps the historical name so existing callers
// (physics sync's `resolve_object`, artifact sync, etc.) compile unchanged.

u16  xrr_host_to_local_item_id(u32 host_id);   // returns 0xFFFF when no mapping
u32  xrr_local_to_host_item_id(u16 local_id);  // returns 0     when no mapping

void xrr_mirror_map_record    (u32 host_id, u16 local_id);

// Shared ID space (Wave 1, §3.3.4): decide whether a mirror mint can adopt the
// host's ID outright. Returns host_id when this is a peer session and the ID
// is free in the local generator (pass it to spawn_item's xrr_requested_id);
// 0xffff otherwise (mint fresh + keep the mirror_map fallback record). Probes
// first — the requested-ID path asserts on a taken ID.
u16 xrr_adopt_host_id(u32 host_id, const char* what);

// XRR_DIAG (Stage 3, box-2011 CTD). Record an id the peer just released, and
// whether its client object was still live at the time (an ONLINE release goes
// through GE_DESTROY: the server frees the id immediately, the client object
// dies a frame later). xrr_adopt_host_id then reports any adoption that lands on
// such an id — the mechanism behind container items that are created at join and
// silently gone by first open, and the ordering constraint every reconcile's
// spawn-before-destroy pass depends on. Purely observational; it does NOT decline
// the adoption.
void xrr_diag_note_released_id(u16 id, bool was_online);
void xrr_diag_clear_released_ids();

// Divergence alarm: close the previous world entry's adopt-fallback tally and
// re-arm. Called once per entry from the STATIC_LIVE_SET handler, ahead of the
// adopt-heavy join sweeps; the alarm itself fires from inside
// xrr_adopt_host_id when the per-entry count crosses its threshold.
void xrr_adopt_fallback_new_entry();
void xrr_mirror_map_erase_host(u32 host_id);
void xrr_mirror_map_erase_local(u16 local_id);
bool xrr_mirror_map_has_host  (u32 host_id);
void xrr_mirror_map_clear     ();

// Session-end teardown: releases every mapped alife entity (GE_DESTROY for
// online entries, alife->release for offline ones) and clears the map.
// Safe to call from both world-items and world-objects clear paths — second
// caller is a no-op because the map is empty.

// ── ID translation helpers (canonical bridge between the two address spaces)
//
// Wire IDs in xrRazom messages are HOST-canonical: a payload that names
// `object_id = N` refers to whatever entity has ID N in host's alife.  On
// peer that may resolve directly (identity-mapped) or via the mirror table
// (host runtime-spawned, peer holds a different local id).

// Peer-side resolve of a wire (host) id to the local CObject*.
//
// **Stage 4a: these two no longer consult the map for the answer.** Every
// mirror class adopts the host id at mint time (Wave 1), so the answer is the
// id itself; the single exception is an originator's in-flight grenade, which
// resolves through xrr_grenade_link.h. The map is still consulted — but only
// to raise the MAP-DIVERGENCE alarm when it holds a record whose two ids
// differ, which is the measurement Wave 4's deletion is gated on.
class CObject;
CObject* xrr_resolve_host_id(u16 host_id);

// Peer-side wire-id for outbound messages: the object's own id, except for a
// linked originator grenade, which must go out under the HOST's id because
// that is the entity the host is simulating.  Use this whenever peer sends a
// u16 object id host will dispatch on.
u16 xrr_wire_id_from_local(u16 local_id);
