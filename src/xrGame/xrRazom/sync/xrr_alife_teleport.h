#pragma once
#include "xrCore/xrCore.h"

struct XrrReader;
class  XrrNetManager;

// alife():teleport_object of a world fixture (a car, a hidden box, a level changer).
// The host moves its copy and every peer repeats the move; a peer asks the host rather
// than moving a shared fixture itself. Items, creatures, squads and helicopters ride
// their own channels and are never sent.

// Host: the engine move plus the broadcast. False, with nothing done, for anything but a
// world fixture or outside a host session.
bool xrr_alife_teleport_host(u16 id, u16 gvid, u32 lvid, const Fvector& pos);

// A peer sends to the host, the host to every peer.
void xrr_alife_teleport_send(XrrNetManager* mgr, u16 id, pcstr section, u16 gvid, u32 lvid,
                             const Fvector& pos);

void xrr_handle_alife_teleport(XrrReader& rd);

// Host: id is inside xrr_alife_teleport_host's engine call.
bool xrr_alife_teleport_moving(u16 id);

// Host, this transition: the local actor's car was carried to its own slot, so the
// engine's holder stamp leaves it there instead of at the actor's destination.
void xrr_alife_teleport_keep_holder();
