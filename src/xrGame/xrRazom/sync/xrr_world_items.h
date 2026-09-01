#pragma once
#include <steam/steamnetworkingtypes.h>
#include "xrr_item_snapshot.h"

struct XrrReader;
class CSE_Abstract;

// ITEM_SPAWN / ITEM_STATE payload capture from a server entity. Prefers the
// live object when one exists (richer — remaining_uses, canonical GL magazines)
// and falls back to the CSE, which still carries upgrades, GL state and the
// se_object blob.
XrrItemSnapshot xrr_item_snapshot_of_se(CSE_Abstract* se);

// Host-side: called from xrServer::Process_event_reject after ID_Parent is set
// to 0xffff. Broadcasts ITEM_SPAWN (one frame deferred) when the entity ends up
// a free-standing item.
void xrr_on_world_item_reject(u16 item_id, u16 parent_id);

// Host-side: called from xrServer::Process_event_ownership BEFORE ID_Parent is
// set to the new parent (the item is momentarily free-standing there).
// Broadcasts ITEM_MOVE(new_parent) — a pickup is a parent change, not a
// removal (Wave 6 stage 5a, plan §7.2.1).
void xrr_on_world_item_taken(u16 item_id, u16 new_parent);

// Host-side: called from alife_switch_manager::remove_online before
// Perform_destroy. Broadcasts ITEM_REMOVE(OFFLINE) for independent items going
// offline — the peer keeps both the entity and the id.
void xrr_on_world_item_offline(u16 item_id);

// Host-side: called from xrServer::Process_event_destroy before entity_Destroy.
// parent_at_destroy is the PRE-destroy parent (the engine rejects an inventory
// item from its holder before this hook, so the entity's own ID_Parent always
// reads 0xffff here). Broadcasts ITEM_REMOVE(DESTROY) for genuinely
// free-standing ground items (parent_at_destroy == 0xffff) — and for items
// destroyed inside the host actor / a player avatar, the one holder class with
// no owning reconcile channel (a pickup ITEM_MOVE parks live entities there).
// Items destroyed inside NPCs/corpses/boxes emit NOTHING — their reconciles
// own them. Avatar TEARDOWN cascades are excluded (the mirror dies on every
// peer with its children via ENTITY_RELEASED).
void xrr_on_world_item_destroy(u16 item_id, u16 parent_at_destroy);

// Host-side: called from xrr_on_object_net_spawn when an independent item comes
// online (covers alife():create, crate loot, etc.). Broadcasts ITEM_SPAWN.
void xrr_on_world_item_online(u16 item_id);

// ── Stage 5c ────────────────────────────────────────────────────────────────

// Host → all: an existing item's FIELDS changed (ITEM_STATE). The values are
// read from the entity itself (live object first, CSE otherwise), so every
// caller only has to name WHICH fields it touched — one writer, no per-site
// transcription of the field list. exclude_conn != 0 skips that one peer (the
// owner of the change, which already has it).
void xrr_broadcast_item_state(u16 item_id, u16 field_mask, u32 exclude_conn = 0);

// Host-side creation seam (§3.2): an item entity was just CREATED with a
// parent. Both engine mint sites call it (xrServer::Process_spawn for online
// parents, CALifeSimulatorBase::spawn_item for offline ones). Free-standing
// creations (parent 0xFFFF) are ignored — they ride the online hook above.
// The emit is deferred one frame: the two callers create the entity before the
// caller bakes its fields, and the fact must carry the settled state.
void xrr_on_item_created_in_parent(u16 item_id, u16 parent_id);

// How many un-drained creation-seam entries this parent gained this frame,
// i.e. how many items just spawned into it. CSE-accurate the instant
// alife():create returns, long before the items' CObjects reach the holder —
// which is what a caller deciding "did loot just appear here, and how much?"
// needs.
u32 xrr_creations_pending_for_parent(u16 parent_id);

// Host-side alife-release seam (stage 5c): an item was released through
// alife():release / alife_release rather than GE_DESTROY, so the destroy hook
// never sees it. Broadcasts ITEM_REMOVE(DESTROY) when it died inside a holder
// every peer mirrors (player avatar, box, corpse). `parent_id` is the ORIGINAL
// parent — the Lua binding fires this before the unparenting.
void xrr_on_host_alife_item_release(u16 item_id, u16 parent_id);

// Host-side container arrival (§3.3): a PRE-EXISTING item entity arrived in a
// box / corpse through a path no verb or creation seam covered (script
// stuffing, an unload spill re-parenting into the container). Broadcasts
// ITEM_MOVE. Callers own the "is this ours to announce?" filtering
// (xrr_on_box_item_added / xrr_on_npc_item_added).
void xrr_on_container_item_arrived(u16 container_id, u16 item_id);

// Host-side: tag a runtime-planted explosive (mine _blow) so it syncs through the
// world-item channel despite the level-static explosive exclusion in is_ground_item_se.
// Called from the mine-plant flow right after alife_create (before the mine onlines).
void xrr_mark_planted_explosive(u16 id);

// Host-side join bulk: sends all online ground items to a joining peer.
void xrr_send_join_world_items(u32 conn_as_u32, u64 netid);

// ── Player-inventory replication (stage 5b — the vanilla-MP model) ──────────
// Every held item of every player reaches every peer as an
// ITEM_SPAWN(parent = player) fact, so avatar mirrors carry real entities at
// shared ids and gifts/drops re-parent instead of destroy+re-mint.

// Join: the host actor's + every avatar's items to the joining peer (the
// joiner's own avatar is skipped — the peer owns its own inventory). Covers
// what existed BEFORE the peer joined; everything created after it rides the
// stage-5c creation seam (which is why the post-materialization broadcast that
// used to live here is gone — the seam fires per materialized item).
void xrr_send_join_player_items(u32 conn_as_u32, u64 joiner_netid);

// Host-side join bulk: sends every independent CSE_ALifeItemExplosive ID the
// host has in alife.  Peer reconciles its own alife against this list and
// releases any explosive not in it (host-authoritative for barrels and
// related props).  Also sent on level transitions.
void xrr_send_join_explosives_auth(HSteamNetConnection conn, u64 netid);

// Peer-side handlers (called from dispatch).
void xrr_handle_item_spawn(XrrReader& rd);
void xrr_handle_item_move(XrrReader& rd);
void xrr_handle_item_remove(XrrReader& rd);
void xrr_handle_item_state(XrrReader& rd);
void xrr_handle_join_world_items(XrrReader& rd);
void xrr_handle_join_explosives_auth(XrrReader& rd);

// Suppress ITEM_SPAWN / ITEM_MOVE / ITEM_REMOVE for a short window when the
// item was already broadcast via another path (e.g. reject hook already sent
// SPAWN before net_Spawn fires, or PLAYER_ITEM_DROP/PICKUP from a specific
// peer).
//
// `spawn_only` separates two things the flat map used to conflate. A default
// entry means peers were never told the item exists, so no fact about it may go
// out at all. A spawn-only entry means another channel ALREADY announced it —
// a thrown missile rides PLAYER_GRENADE_THROW — so its automatic ITEM_SPAWN
// would be a duplicate, but peers know the item and its moves and removes must
// still reach them. Conflating the two swallowed the ITEM_MOVE of a bolt picked
// up inside the throw's window, leaving the picker's copy on the ground.
//
// `spawn_seam` is set by the two ITEM_SPAWN emitters; every other seam leaves it
// false and therefore looks straight through spawn-only entries.
void xrr_suppress_world_item(u16 item_id, u32 sender_conn_or_zero = 0,
                             bool spawn_only = false);
bool xrr_is_world_item_suppressed(u16 item_id, u32 conn = 0,
                                  bool spawn_seam = false);

// HOST, Wave 6 stage 8: open the quest-consume window. For a short, self-closing
// interval, destroying an item that sits inside a PEER AVATAR is stated as
// ITEM_REMOVE(CONSUME) — a removal the owner obeys even for an item in its own
// hands — instead of the DESTROY it would refuse. Call once, immediately before
// running a task's on_complete effects.
//
// It cannot be a per-id mark: most quest families remove by id from inside
// vanilla's own Lua, so xrRazom never learns the id in time. Read the safety
// note at the definition before calling it from anywhere else — this is the one
// path that can destroy a player's item with no recourse.
void xrr_arm_quest_consume_window();

// Peer-side, Wave 6 §1 duty 2: exempt ONE id from s_pending_peer_destroys for
// this frame (and the next). xrr_on_world_item_reject's peer branch queues any
// item detached from a non-actor parent and the drain releases it a frame later
// precisely because it is now free-standing — which is exactly what a
// verb-issued detach looks like. xrr_move_item arms this before it sends
// GE_OWNERSHIP_REJECT / GE_TRADE_SELL, so its own move is not undone one frame
// later. Consumed on the first matching reject, so a genuine reject for the
// same id afterwards is still queued.
void xrr_exempt_peer_destroy(u16 local_id);

// Peer-side, Wave 6 §1 duty 5: queue the deferred physics placement for an item
// that is ALREADY online. spawn_ground_item gets this for free on its runtime
// path (:694) and the join bulk on its deferred-online one (:176-178); an item
// the verb moves takes neither, so its physics shell would keep the pose it had
// inside its old parent. Applies the same +0.15 lift as spawn_ground_item.
void xrr_queue_world_item_fixup(u16 local_id, const Fvector& pos,
                                const Fvector& angle);

// Peer: the host declared this item pinned in place. Applied from inside
// CGameObject::net_Spawn (xrr_on_object_net_spawn) so the body never simulates.
class CGameObject;
void xrr_note_item_spawns_fixed(u16 id);
void xrr_apply_item_spawn_fixed(CGameObject* go);

// Peer-side: per-frame update — applies deferred position fixups for spawned items.
void xrr_world_items_update();

// Peer-side: clear tracking map + release entities (session end only).
void xrr_world_items_clear();

// Peer-side: clear tracking maps without releasing entities (level transition).
// Entities go offline naturally during level unload — releasing mid-frame crashes.
void xrr_world_items_reset_maps();

// Peer-side, teardown phase 2 (on_level_objects_removed): drop every queued
// peer-destroy entry. reset_maps' purge runs at LOAD_LEVEL receipt — BEFORE the
// engine bulk-destroys the old world — so that destroy wave refills the queue
// and its entries survive into the NEW world, where fresh mints recycle the
// hottest ids and a free-standing recycled occupant gets wrongfully released.
// Same two-phase pattern as the mirror/dummy id maps.
void xrr_world_items_drop_stale_peer_destroys();
