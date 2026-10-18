#pragma once

// Peer-side host-ID adoption: every mirror adopts the host's ID at mint, so a
// wire ID and a local ID are the same number.

// On a peer, host_id when it is free locally (pass it as spawn_item's
// xrr_requested_id); else 0xffff. Probes first: that path asserts on a taken ID.
u16 xrr_adopt_host_id(u32 host_id, const char* what);

// A direct net_Find: adoption means the wire id IS the local id.
class CObject;
CObject* xrr_resolve_host_id(u16 host_id);
