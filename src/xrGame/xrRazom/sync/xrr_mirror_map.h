#pragma once

// Peer-side host-ID adoption: an object the host originated exists here at the
// host's id or not at all, so a wire ID and a local ID are the same number.

// On a peer, host_id when it is free locally (pass it as spawn_item's
// xrr_requested_id); else 0xffff. Probes first: that path asserts on a taken ID.
u16 xrr_adopt_host_id(u32 host_id);

enum class XrrIdClaim : u8
{
    Claimed,   // adopted: spawn at the id this frame
    Wait,      // still being freed; a site with a park retries, any other refuses
    Refused,   // the id holds this peer's own actor or items, a mirror or an avatar
};

// Frees the host's id for a host-originated object: a stale local occupant is
// released, a leased id withdrawn, then the id is adopted. A site keeps its own
// same-section link before this, so it never meets the copy it would create.
// spawns_online: also wait for the old client object to leave.
XrrIdClaim xrr_claim_host_id(u16 id, pcstr section, pcstr site, bool spawns_online);

// A direct net_Find: adoption means the wire id IS the local id.
class CObject;
CObject* xrr_resolve_host_id(u16 host_id);
