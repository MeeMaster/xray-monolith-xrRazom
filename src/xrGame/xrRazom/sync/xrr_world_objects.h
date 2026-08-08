#pragma once
#include <steam/steamnetworkingtypes.h>

struct XrrReader;
class  CSE_Abstract;

// Host-authoritative replication for non-item dynamic visuals — anything
// CSE_PHSkeleton-derived that isn't a CSE_ALifeItem or CSE_ALifeCreatureAbstract
// (debris from destroyable hulls, generic CSE_ALifeObjectPhysic props, lamps,
// vehicles, ...). Parallel to xrr_world_items; shares the host_id↔local_id
// id resolver in xrr_mirror_map so physics sync / telekinesis / artifact
// sync resolve non-item mirrors transparently.

// True when the alife entity is a non-item, non-creature, CSE_PHSkeleton-
// derived independent dynamic visual.  Used by both the broadcast filter
// and the join-time auth walk.
bool xrr_is_world_object_se(CSE_Abstract* se);

// Deployed sleep placeables (sleeping bag / tent) — owned end to end by the
// stash channel; excluded from both this channel and the world seed.
bool xrr_is_sleep_deployable_section(pcstr sec);

// Host-side: called from xrr_on_object_net_spawn for non-item, non-monster
// dynamic visuals.  Broadcasts WORLD_OBJECT_SPAWN if the SE matches our
// filter; otherwise no-op.
void xrr_on_world_object_online(u16 object_id);

// Host-side: called from xrServer::Process_event_destroy for non-items.
// Broadcasts WORLD_OBJECT_REMOVE if the SE matches our filter.
void xrr_on_world_object_destroy(u16 object_id);

// Host-side: called from alife_switch_manager::remove_online for non-items.
// Broadcasts WORLD_OBJECT_REMOVE if the SE matches our filter (host's offline
// transition is authoritative for peer — peer releases its mirror).
void xrr_on_world_object_offline(u16 object_id);

// Host-side: chunked snapshot of every host-side non-item world object.
// Reuses XRR_BULK_CHUNK_BYTES.  Last chunk has count == 0 as terminator.
void xrr_send_join_objects_auth(HSteamNetConnection conn, u64 netid);

// Peer-side handlers (dispatched from xrr_rpc_alife.cpp).
void xrr_handle_world_object_spawn (XrrReader& rd);
void xrr_handle_world_object_remove(XrrReader& rd);
void xrr_handle_join_objects_auth  (XrrReader& rd);

// Per-frame tick — drains the deferred transform fixup queue.  Called from
// xrr_world_items_update so we don't need a second per-tick wiring site.
void xrr_world_objects_tick();

// Peer-side: clear partial-receive accumulator state, clear suppress map.
// Entity teardown is the engine's: session end kicks the peer to the menu and
// net_Stop/Unload destroys these mirrors, so this only drops bookkeeping
// (called by xrr_world_items_clear); this function does NOT touch the map.
void xrr_world_objects_clear();

// Peer-side: lightweight reset for level transitions.  Mirror map is cleared
// by xrr_world_items_reset_maps; this function only drops accumulator state.
void xrr_world_objects_reset_maps();
