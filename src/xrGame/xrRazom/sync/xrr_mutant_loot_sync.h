#pragma once
#include <steam/steamnetworkingtypes.h>

struct XrrUp;
struct XrrDown;

// MUTANT_LOOT — host-authoritative loot from a dead mutant.

// Sub-action byte for MUTANT_LOOT.
enum XrrMutantLootSub : u8
{
    XRR_MLOOT_REQUEST = 0x00,  // peer → host
    XRR_MLOOT_STATE   = 0x01,  // host → requesting peer
    XRR_MLOOT_CLOSE   = 0x02,  // peer → host
    XRR_MLOOT_LOOTED  = 0x03,  // host → all peers
};

// peer → host: asks for the open-lock and the stored loot. Returns false for a
// corpse that isn't mirrored; the caller keeps vanilla's local path.
bool xrr_mutant_loot_send_request(u16 corpse_id);

// peer → host on UI close: sends the remaining table and releases the lock. The
// caller stages the table Lua-side first, for xrr_get_mutant_close_table to return.
void xrr_mutant_loot_send_close(u16 corpse_id, bool more_loot);

// host → peers: the looted flag changed outside a peer's own loot UI.
void xrr_mutant_loot_send_looted_edge(u16 host_corpse_id, bool looted);

// Inbound: REQUEST and CLOSE on the host, STATE and LOOTED on a peer.
void xrr_handle_mutant_loot(XrrUp& up);
void xrr_handle_mutant_loot(XrrDown& down);
