#pragma once
#include "xrr_item_facts.h"

// The peer's apply side of the item-fact channel: the four handlers, the one
// copy each fact lands on, and the queues that hold a fact whose target is not
// here yet. Ids are the host's and adoption makes them the local ids too, so a
// fact names one entity on both machines — which is why a copy that cannot take
// a fact is kept rather than replaced.

struct XrrReader;
class  CGameObject;

void xrr_handle_item_spawn(XrrReader& rd);
void xrr_handle_item_move(XrrReader& rd);
void xrr_handle_item_remove(XrrReader& rd);
void xrr_handle_item_state(XrrReader& rd);

// The host declared this item pinned in place. Applied from inside
// CGameObject::net_Spawn (xrr_on_object_net_spawn) so the body never simulates —
// "let it fall, then pin it back" loses that race.
void xrr_apply_item_spawn_fixed(CGameObject* go);

// Queue the deferred physics pose for an item that is ALREADY online and has no
// fact carrying its pose — the console spike's own world moves. Every fact path
// poses through the placement arm. Applies the same anti-sink lift.
void xrr_queue_world_item_fixup(u16 local_id, const Fvector& pos, const Fvector& angle);

// Link-or-spawn a free-standing copy. Returns the local id (== snap.item_id
// wherever identity held), or 0xFFFF when the fact reached neither arm — a local
// copy that cannot take it is never answered with a second entity at a number
// the host can no longer name. The CALLER owns xrr_defer_item_props: the runtime
// fact and the join bulk measure its deadline from different places.
// join_bulk: add_online waits past precache, and a parented copy is not moved —
// the bulk is additive; parentage at join belongs to the container reconciles.
u16 xrr_place_ground_item(const XrrItemSnapshot& snap, const XrrItemPlacement& pl,
                          bool join_bulk);

// Release a free-standing copy. A raw host id may name an unrelated local
// entity, so only a free-standing item-class SE goes.
void xrr_release_ground_item_copy(u16 local_id);

void xrr_item_facts_peer_tick();
void xrr_item_facts_peer_clear(const char* reason);
