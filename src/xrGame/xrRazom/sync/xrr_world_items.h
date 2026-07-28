#pragma once
#include <steam/steamnetworkingtypes.h>

struct XrrReader;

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
// joiner's own avatar is skipped — the peer owns its own inventory).
void xrr_send_join_player_items(u32 conn_as_u32, u64 joiner_netid);

// Mid-session: a freshly materialized avatar inventory to every OTHER ready
// peer. Called after xrr_materialize_avatar_inventory.
void xrr_broadcast_avatar_items(u16 avatar_id, u64 owner_netid);

// Host-side join bulk: sends every independent CSE_ALifeItemExplosive ID the
// host has in alife.  Peer reconciles its own alife against this list and
// releases any explosive not in it (host-authoritative for barrels and
// related props).  Also sent on level transitions.
void xrr_send_join_explosives_auth(HSteamNetConnection conn, u64 netid);

// Peer-side handlers (called from dispatch).
void xrr_handle_item_spawn(XrrReader& rd);
void xrr_handle_item_move(XrrReader& rd);
void xrr_handle_item_remove(XrrReader& rd);
void xrr_handle_join_world_items(XrrReader& rd);
void xrr_handle_join_explosives_auth(XrrReader& rd);

// Suppress ITEM_SPAWN / ITEM_MOVE / ITEM_REMOVE for a short window when the
// item was already broadcast via another path (e.g. reject hook already sent
// SPAWN before net_Spawn fires, or PLAYER_ITEM_DROP/PICKUP from a specific
// peer).
void xrr_suppress_world_item(u16 item_id, u32 sender_conn_or_zero = 0);
bool xrr_is_world_item_suppressed(u16 item_id, u32 conn = 0);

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
void xrr_queue_world_item_fixup(u16 local_id, const Fvector& pos);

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
// hottest ids and a free-standing recycled occupant gets wrongfully released
// (four live xrr_squad_beacon, measured 2026-07-28 stage 2 gate — the entries
// were the ex-mirror weapons/torches that stage 2 now leaves to the engine's
// teardown). Same two-phase pattern as the mirror/dummy id maps.
void xrr_world_items_drop_stale_peer_destroys();
