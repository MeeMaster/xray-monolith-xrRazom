#pragma once

// Track B possession primitives (Wave 2 Stage 0 — xrr_track_b_possession.md).
//
// Host-only. An item that exists in the shared world is one host-id entity
// from mint to genuine destruction; possession changes are parent transfers
// of that entity via the vanilla event pipeline, never destroy + re-mint.

class CSE_Abstract;
struct XrrItemSnapshot;

// Transfer a live online item between parents through the vanilla events the
// script layer already uses (§1.2):
//   ground → owner   Game().SendPickUpEvent            (GE_OWNERSHIP_TAKE)
//   owner  → owner   GE_TRADE_SELL + GE_TRADE_BUY      (transfer_item)
//   owner  → world   GE_OWNERSHIP_REJECT + GE_CHANGE_POS (drop_item_and_teleport)
//
// new_parent == 0xffff → world; world_pos is then mandatory.
// `refresh` (mandatory on any transfer OUT of an avatar per §4.5) is applied
// to the CSE + live object BEFORE the move becomes visible.
// Owns the flCanSave discipline (§1.2/§4.6): destination avatar → FALSE, any
// other destination → TRUE; logs a pre-state mismatch (missed toggle
// elsewhere) and never returns with the flag off-policy.
bool xrr_transfer_item(u16 item_id, u16 new_parent, const Fvector* world_pos,
                       const XrrItemSnapshot* refresh);

// Promotion (§1.4): a pool-drawn peer-local item enters the shared world.
// `id` is reserved in the host generator via some peer's lease but names no
// entity — FreeID + immediately re-reserve it through the requested-id spawn
// (synchronous on the host main tick; nothing can interleave), and consume it
// from the lease record. Falls back to a fresh possession mint (loud log)
// when the id is in no lease. Spawns a parentless world item at pos; snapshot
// baked; caller still runs xrr_defer_item_props for the post-online fields.
CSE_Abstract* xrr_promote_leased_id(u16 id, const XrrItemSnapshot& snap,
                                    const Fvector& pos, u32 lvid, u16 gvid);
