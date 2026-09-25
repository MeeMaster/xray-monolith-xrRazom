#pragma once
#include "xrr_item_snapshot.h"

// Peer-to-peer "Send To" inventory gift — RMB context-menu feature.
// A gift moves the one shared entity between avatars, same id everywhere; the
// giver never destroys its copy, the returning ITEM_MOVE takes it. Only a host
// giver whose own transfer failed destroys. xrr_item_intent_gift_section has
// no entity behind it (item id 0xFFFF): the recipient spawns fresh.

// True for ~2 s after xrr_mark_send_to_peer_transfer: the drop bridge skips the
// world-spawn channel while the reparent takes the item out of the actor.
bool xrr_is_send_to_peer_transfer(u16 item_id);
void xrr_mark_send_to_peer_transfer(u16 item_id);

// An id ITEM_MOVE already re-parented here is refreshed from `snap`; any other,
// or 0xFFFF, is spawned into Actor()->inventory(). out_id gets the local id.
bool xrr_spawn_gift_into_actor(const XrrItemSnapshot& snap, u16* out_id = nullptr);

// Spawn a fresh default item of `section` into the local actor's inventory via
// the same working client-spawn (xrr_spawn_item_with_snapshot with the real
// actor id). The Bar gladiator arena uses this to deliver the match loadout on
// the PEER: the vanilla bar_arena_teleport loadout uses alife_create(...,AC_ID),
// which errors on a client ("alife():object invalid id specified" — clients
// can't allocate a-life ids). Lua: xrr_spawn_actor_item(section).
//
// Returns the spawned entity id, or -1 on failure. Lua callers must test
// `~= -1`, not truthiness: 0 is a valid id AND truthy in Lua. The id is what
// lets the peer-side alife_create_item shim (xrr_patch_client) hand back a real
// server object the way vanilla does.
int xrr_spawn_section_into_actor(const char* section);
