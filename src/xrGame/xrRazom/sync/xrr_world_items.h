#pragma once
#include <steam/steamnetworkingtypes.h>

struct XrrReader;

// Host-side: called from xrServer::Process_event_reject after ID_Parent is set
// to 0xffff. Broadcasts WORLD_ITEM_SPAWN when the entity is an item.
void xrr_on_world_item_reject(u16 item_id, u16 parent_id);

// Host-side: called from xrServer::Process_event_ownership after ID_Parent is
// set to the new parent. Broadcasts WORLD_ITEM_REMOVE when the entity was a
// ground item.
void xrr_on_world_item_taken(u16 item_id);

// Host-side: called from alife_switch_manager::remove_online before
// Perform_destroy. Broadcasts WORLD_ITEM_REMOVE for independent items going
// offline.
void xrr_on_world_item_offline(u16 item_id);

// Host-side: called from xrServer::Process_event_destroy before entity_Destroy.
// Broadcasts WORLD_ITEM_REMOVE for independent ground items.
void xrr_on_world_item_destroy(u16 item_id);

// Host-side: called from xrr_on_object_net_spawn when an independent item comes
// online (covers alife():create, crate loot, etc.). Broadcasts WORLD_ITEM_SPAWN.
void xrr_on_world_item_online(u16 item_id);

// Host-side join bulk: sends all online ground items to a joining peer.
void xrr_send_join_world_items(u32 conn_as_u32, u64 netid);

// Host-side join bulk: sends every independent CSE_ALifeItemExplosive ID the
// host has in alife.  Peer reconciles its own alife against this list and
// releases any explosive not in it (host-authoritative for barrels and
// related props).  Also sent on level transitions.
void xrr_send_join_explosives_auth(HSteamNetConnection conn, u64 netid);

// Peer-side handlers (called from dispatch).
void xrr_handle_world_item_spawn(XrrReader& rd);
void xrr_handle_world_item_remove(XrrReader& rd);
void xrr_handle_world_item_link_local(XrrReader& rd);
void xrr_handle_join_world_items(XrrReader& rd);
void xrr_handle_join_explosives_auth(XrrReader& rd);

// Suppress WORLD_ITEM_SPAWN / WORLD_ITEM_REMOVE for a short window when the
// item was already broadcast via another path (e.g. reject hook already sent
// SPAWN before net_Spawn fires, or PLAYER_ITEM_DROP/PICKUP from a specific
// peer).
void xrr_suppress_world_item(u16 item_id, u32 sender_conn_or_zero = 0);
bool xrr_is_world_item_suppressed(u16 item_id, u32 conn = 0);

// Peer-side: per-frame update — applies deferred position fixups for spawned items.
void xrr_world_items_update();

// Peer-side: clear tracking map + release entities (session end only).
void xrr_world_items_clear();

// Peer-side: clear tracking maps without releasing entities (level transition).
// Entities go offline naturally during level unload — releasing mid-frame crashes.
void xrr_world_items_reset_maps();

// Peer-side ID translation for physics sync.
// Translates dynamically-spawned item IDs between host and peer address spaces.
u16 xrr_host_to_local_item_id(u32 host_id);  // returns 0xFFFF if not found
u32 xrr_local_to_host_item_id(u16 local_id);  // returns 0 if not found
