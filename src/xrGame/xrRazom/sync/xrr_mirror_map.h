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

// XRR_DIAG — TEMPORARY (Stage 3, box-2011 CTD). Record an id the peer just
// released, and whether its client object was still live at the time (an
// ONLINE release goes through GE_DESTROY: the server frees the id immediately,
// the client object dies a frame later). xrr_adopt_host_id then reports any
// adoption that lands on such an id, which is the suspected mechanism behind
// container items that are created at join and silently gone by first open.
// Purely observational — it does NOT decline the adoption.
// REMOVE once the class is settled, and NOT in the same build as the fix.
void xrr_diag_note_released_id(u16 id, bool was_online);
void xrr_diag_clear_released_ids();

// XRR_DIAG — TEMPORARY. True when `id` was handed out by xrr_adopt_host_id this
// world-entry. The release tap in xrr_on_alife_entity_release uses it to catch
// whoever destroys an adopted entity behind our back — the 12 container items
// that exist at join and are gone by the first box open.
bool xrr_diag_is_adopted(u16 id, xr_string& sec_out);
void xrr_mirror_map_erase_host(u32 host_id);
void xrr_mirror_map_erase_local(u16 local_id);
bool xrr_mirror_map_has_host  (u32 host_id);
void xrr_mirror_map_clear     ();

// Session-end teardown: releases every mapped alife entity (GE_DESTROY for
// online entries, alife->release for offline ones) and clears the map.
// Safe to call from both world-items and world-objects clear paths — second
// caller is a no-op because the map is empty.
void xrr_mirror_map_release_all();

// ── ID translation helpers (canonical bridge between the two address spaces)
//
// Wire IDs in xrRazom messages are HOST-canonical: a payload that names
// `object_id = N` refers to whatever entity has ID N in host's alife.  On
// peer that may resolve directly (identity-mapped) or via the mirror table
// (host runtime-spawned, peer holds a different local id).

// Peer-side resolve of a wire (host) id to the local CObject*.  Tries
// direct net_Find first (identity case — covers all.spawn-resident props),
// then falls back to mirror-map translation.  Returns nullptr if neither
// path resolves.
class CObject;
CObject* xrr_resolve_host_id(u16 host_id);

// Peer-side wire-id for outbound messages.  Translates a peer-local id
// into the host's id space if mapped; otherwise returns the input
// unchanged (covers identity-mapped objects where the two ids agree).
// Use this whenever peer sends a u16 object id host will dispatch on.
u16 xrr_wire_id_from_local(u16 local_id);
