#pragma once
#include "xrCore/_stl_extensions.h"   // xr_vector

struct XrrWriter;
struct XrrReader;

// ── Per-item Lua-side state rider ────────────────────────────────────────────
// A whole class of per-item state lives only in Lua, in
// alife_storage_manager.get_state().se_object[item_id] (written via se_save_var,
// read via se_load_var) — keyed by object id and serialized only into the local
// save. Examples: "parts" (weapon/armor component condition, item_parts.script),
// "info" (NPC-PDA decode blob, ui_pda_npc_tab.script), "unpatched" (armor
// disguise patch state, gameplay_disguise.script). The engine item sync is blind
// to it, so cross-player transfer (which respawns the item under a NEW id)
// orphans the data and the receiver sees defaults.
//
// This is a GENERIC carrier: it serializes the entire se_object[id] sub-table
// (minus a small strip-list of machine-local keys) so any current/future mod key
// rides along with no per-feature code. Values are serialized with the shared
// pstor serializer (nested tables supported).

// Capture: write the item's se_object[id] sub-table into w as
//   u16 count, then [pstor_lua_str(key)][pstor_value(value)]*
// Writes count=0 when the game/Lua isn't up, the id has no se_object entry, or
// every key was stripped. Always emits at least the u16 count, so the field is
// present and self-delimiting on the wire.
void xrr_write_item_se_data(XrrWriter& w, u16 item_id);

// Apply: read what xrr_write_item_se_data wrote and re-store each key under
// new_item_id via se_save_var. Consumes exactly the bytes the writer produced
// (so it stays wire-aligned even mid-stream, e.g. JOIN_WORLD_ITEMS). The alife
// server entity for new_item_id must already exist — se_save_var needs
// alife_object(new_item_id) — which holds right after spawn, before the online
// object materialises.
//
// Pass new_item_id == u16(-1) to DRAIN the blob without applying (e.g. an item
// that was skipped or identity-linked and has no fresh id to store under).
void xrr_read_item_se_data(XrrReader& rd, u16 new_item_id);

// Capture the item's se_object blob as the exact bytes xrr_write_item_se_data
// emits (u16 count + entries). Empty when the item has no se_object data. For
// callers that carry the blob as opaque bytes (XrrItemSnapshot, PeerDb sidecar /
// restore bundle). Re-apply with an XrrReader over the bytes → xrr_read_item_se_data.
xr_vector<u8> xrr_capture_item_se_blob(u16 item_id);

// Flag-gated blob field on a net wire (XrrWriter/XrrReader):
//   w_u8(has) [w_u16(len) bytes]?
// Shared by XrrItemSnapshot, PLAYER_INVENTORY, and the LOAD_LEVEL restore bundle.
void xrr_write_se_blob_field(XrrWriter& w, const xr_vector<u8>& blob);
bool xrr_read_se_blob_field(XrrReader& rd, xr_vector<u8>& out);   // false on overrun
