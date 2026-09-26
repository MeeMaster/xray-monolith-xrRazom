#pragma once
#include "xrr_item_facts.h"

// The host's emit side of the item-fact channel: the seams that notice
// something happened to an item entity, and the writers that state it. Every
// entry point here is a no-op off-host, outside a session, or with no world.

// ── Engine seams (also declared in core/xrr_engine_bridge.h) ────────────────

// Process_event_reject, after ID_Parent became 0xffff. States ITEM_SPAWN one
// frame later, if the entity is still free-standing by then — except one a
// player just had switched offline, which the offline hook already stated as a
// removal. Peer-side nothing: an ejected copy is the host's entity at the host's
// id, and the host's next fact re-homes it.
void xrr_on_world_item_reject(u16 item_id, u16 parent_id);

// Process_event_ownership, BEFORE ID_Parent becomes new_parent (the item reads
// free-standing there). A pickup is a parent change, not a removal.
void xrr_on_world_item_taken(u16 item_id, u16 new_parent);

// alife_switch_manager::remove_online, before Perform_destroy.
// ITEM_REMOVE(OFFLINE) for a free-standing item — the peer keeps the entity AND
// the id. An item switched offline out of a player's hands is a real removal
// instead: DESTROY, or CONSUME inside the quest-consume window.
void xrr_on_world_item_offline(u16 item_id);

// Process_event_destroy, before entity_Destroy. parent_at_destroy is the
// PRE-destroy parent: the engine rejects an inventory item from its holder
// first, so the entity's own ID_Parent always reads 0xffff here. States
// ITEM_REMOVE(DESTROY — or CONSUME inside the window) for a free-standing item
// and for one that died inside a holder every peer mirrors; a live NPC's
// inventory is the snapshot channel's.
void xrr_on_world_item_destroy(u16 item_id, u16 parent_at_destroy);

// Both engine mint sites (Process_spawn for an online parent,
// CALifeSimulatorBase::spawn_item for an offline one). A free-standing creation
// (parent 0xFFFF) is ignored — it rides the online hook. The emit waits a frame:
// both callers bake the entity's fields only after the mint returns.
void xrr_on_item_created_in_parent(u16 item_id, u16 parent_id);

// CScriptGameObject::UnloadMagazine / ForceUnloadMagazine, after the host
// unloaded a weapon. ITEM_STATE for the weapon, plus COUNT for every ammo item
// in the box / corpse it sits in.
void xrr_on_weapon_magazine_unloaded(CGameObject* wpn);

// ── Module seams ────────────────────────────────────────────────────────────

// From xrr_on_object_net_spawn: an independent item came online (alife():create,
// crate loot). States ITEM_SPAWN.
void xrr_on_world_item_online(u16 item_id);

// How many creation-seam entries this parent gained THIS frame. CSE-accurate the
// instant alife():create returns, long before the items' CObjects reach the
// holder — what a caller deciding "did loot just appear here, and how much?"
// needs.
u32 xrr_creations_pending_for_parent(u16 parent_id);

// alife():release / alife_release on a held item: no GE_DESTROY, so the destroy
// hook never sees it. States the same removal as the destroy hook's held arm
// when it died inside a holder every peer mirrors. `parent_id` is the ORIGINAL
// parent — the Lua binding fires before the unparenting.
void xrr_on_host_alife_item_release(u16 item_id, u16 parent_id);

// A PRE-EXISTING item arrived in a box / corpse through a path no verb or
// creation seam covered (script stuffing, an unload spill re-parenting into the
// container). States ITEM_MOVE; callers own the "is this ours to announce?"
// filtering (xrr_on_box_item_added / xrr_on_npc_item_added).
void xrr_on_container_item_arrived(u16 container_id, u16 item_id);

// ITEM_STATE, host → all: an existing item's FIELDS changed. The values are read
// from the entity itself (live object first, CSE otherwise), so an emit site only
// names WHICH fields it touched. exclude_conn != 0 skips that one peer, the owner
// of the change.
void xrr_broadcast_item_state(u16 item_id, u16 field_mask, u32 exclude_conn = 0);

// ITEM_STATE, host → all but the sender: a peer's own MUTATE, forwarded as
// received. Never re-read from the entity — the host's capture of an avatar-held
// item is a complete m_data set, and where the mirror did not take the peer's
// diff it would name none of the peer's entries, wiping them on every other
// machine.
void xrr_forward_item_state(u16 item_id, u16 field_mask, const XrrItemSnapshot& src,
                            u32 exclude_conn);

// ── Suppression ledger ──────────────────────────────────────────────────────
// Written by an intent handler that already has the result. A sender-scoped
// entry is POPPED by whichever emitter fires next for the id and becomes the
// recipient it excludes. A `spawn_only` entry (conn 0) means another channel
// announced the item — a thrown missile rides PLAYER_GRENADE_THROW — so the
// online hook swallows the duplicate ITEM_SPAWN; moves and removes still travel,
// or an item picked up inside the window is left on the picker's ground. The
// join bulk does not consult the ledger.
void xrr_suppress_world_item(u16 item_id, u32 sender_conn_or_zero = 0,
                             bool spawn_only = false);

// Open the quest-consume window: while it is open, destroying an AVATAR-held
// item is stated as ITEM_REMOVE(CONSUME), which also drops the host's own PeerDb
// record of the item. The window is self-closing and re-arming only extends it.
// It cannot be a per-id mark — most quest families remove by id from inside
// vanilla's own Lua, too late for xrRazom to learn the id. Read the safety note
// at the definition before calling it anywhere else: this is the one path that
// destroys a player's item with no recourse.
void xrr_arm_quest_consume_window();

// Tag a runtime-planted explosive (mine _blow) so it rides this channel despite
// the all.spawn exclusion in xrr_item_rides_world_channel. Called from the
// mine-plant flow right after alife_create, before the mine onlines.
void xrr_mark_planted_explosive(u16 id);

// ── For the join bulk ───────────────────────────────────────────────────────

// Channel membership, asked rather than open-coded so the bulk senders and the
// runtime seams agree; the definition carries why explosives are the exception.
bool xrr_item_rides_world_channel(CSE_Abstract* se);

// The whole ITEM_SPAWN payload — id, snapshot, parent_wire, placement. The
// caller has already encoded a parent of 0 as XRR_PARENT_HOST_ACTOR. One writer,
// shared by the runtime broadcaster and the join player-inventory dump.
void xrr_write_item_spawn(XrrWriter& w, CSE_Abstract* se, u16 parent_wire);

// The placement's `fixed` byte: every physics element of the live object is
// Fix()-ed here. False without a live shell.
bool xrr_item_is_fixed(u16 id);

// ── Eager box loot (host-side) ──────────────────────────────────────────────
// Queue a treasure box for loot generation when it comes online; drained on the
// next tick (never spawn children inside net_Spawn). Generates via the idempotent
// Lua xrr_ensure_box_loot so contents exist before any peer requests them.
void xrr_mark_box_pending_loot(u16 box_id);
void xrr_tick_pending_box_loot();

// ── Lifecycle ───────────────────────────────────────────────────────────────
void xrr_item_facts_host_tick();
void xrr_item_facts_host_clear(const char* reason);
