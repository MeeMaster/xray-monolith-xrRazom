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

// Wire form of a captured blob:
//   u16 count, then [pstor_lua_str(key)][pstor_value(value)]*
// count=0 when the game/Lua isn't up, the id has no se_object entry, or every key
// was stripped. The u16 count is always present, so the field is self-delimiting.
//
// The direct-to-wire writer is file-static now — JOIN_WORLD_ITEMS carries the
// blob inside XrrItemSnapshot instead, so every caller goes through the blob
// capture below.

// Apply: read what the capture below produced and re-store each key under
// new_item_id via se_save_var. Consumes exactly the bytes the writer produced.
// The alife server entity for new_item_id must already exist — se_save_var needs
// alife_object(new_item_id) — which holds right after spawn, before the online
// object materialises.
//
// Pass new_item_id == u16(-1) to DRAIN without applying. No caller does this
// today — the mode existed for JOIN_WORLD_ITEMS' inline blob, which is gone —
// but it stays because a wire reader that cannot skip its own field is a trap.
void xrr_read_item_se_data(XrrReader& rd, u16 new_item_id);

// Same wire form, REPLACE semantics: drops every data key of se_object[id],
// then applies the reader's keys through the additive path above. The runtime
// mutation channel needs this — a key the host deleted must die on the peer,
// which re-storing the survivors can never express. Creation/join callers
// deliberately stay on the additive reader: their table is virgin, so the
// result is identical.
//
// The clear stops at the same line the capture does: the table itself and its
// "name" key survive, because that is what a host-side delete leaves behind and
// mod binders index the table unguarded. A count-0 blob is the "host has no
// data keys left" case; the clear still runs.
void xrr_apply_se_blob_replace(XrrReader& rd, u16 id);

// Capture the item's se_object blob as the exact bytes described above
// (u16 count + entries). Empty when the item has no se_object data. For
// callers that carry the blob as opaque bytes (XrrItemSnapshot, PeerDb sidecar /
// restore bundle). Re-apply with an XrrReader over the bytes → xrr_read_item_se_data.
xr_vector<u8> xrr_capture_item_se_blob(u16 item_id);

// True when a blob can actually be stored: Lua is up and
// alife_storage_manager.get_state().se_object is a live table. A seed applied at
// world-create can land before that holds, and se_save_var would then write into
// a state the save load replaces — so the seed's join path queues blobs and asks
// this before flushing. Cheap enough to poll per tick.
bool xrr_se_data_ready();

// True while xrr_read_item_se_data is re-storing REMOTE state through
// se_save_var. The se_save_var wrap's dirty-mark asks this and drops: applying
// what a peer/host just sent must never be voiced back as a local change.
// Design: docs/plans/xrr_parts_ownership.md.
bool xrr_se_apply_in_progress();

// Mint this item's per-part condition table if it has none, by running the
// game's own evaluator. Ownership decides who may call it: the owner of the
// item, at the moment somebody LOOKS at it — which is vanilla's own lazy
// semantics and, critically, the only moment the item's condition is settled.
//
// It is deliberately NOT part of blob capture. A capture is world state going
// out, and the loot broadcast for a fresh corpse fires while death_manager's
// condition is still landing; parts mods roll from the live condition and
// several (Weapon Parts Overhaul) freeze the first roll forever, so a mint
// taken there produces a permanently pristine weapon. The host's stand-in for
// a peer's look is the SOLICITED container / trade snapshot.
void xrr_mint_parts_on_look(u16 item_id);

// Flag-gated blob field on a net wire (XrrWriter/XrrReader):
//   w_u8(has) [w_u16(len) bytes]?
// Shared by XrrItemSnapshot, PLAYER_INVENTORY, and the LOAD_LEVEL restore bundle.
void xrr_write_se_blob_field(XrrWriter& w, const xr_vector<u8>& blob);
bool xrr_read_se_blob_field(XrrReader& rd, xr_vector<u8>& out);   // false on overrun
