#pragma once
// PLAYER_NAME_CHANGE: a host-validated mid-session rename, applied atomically to
// identity (XrrPeerDb key), routing (PeerInfo) and display (CInventoryOwner + CSE).

#include <steam/steamnetworkingtypes.h>

struct XrrUp;
struct XrrDown;

// Sub-action byte for PLAYER_NAME_CHANGE.
enum XrrNameChangeSub : u8
{
    XRR_NAME_REQUEST = 0x00,  // peer → host
    XRR_NAME_NOTIFY  = 0x01,  // host → all
    XRR_NAME_REJECT  = 0x02,  // host → requester
};

// REJECT reason codes (cross into Lua as plain numbers — keep in step with the
// REJECT_REASON_STR table in xrr_net_client.script).
enum XrrNameChangeReason : u8
{
    XRR_NAME_TAKEN_ACTIVE  = 0,  // an active peer already uses the name
    XRR_NAME_TAKEN_HOST    = 1,  // the host uses the name
    XRR_NAME_TAKEN_OFFLINE = 2,  // an offline peer_db entry owns the name
    XRR_NAME_INVALID       = 3,  // empty after sanitize
    XRR_NAME_OK            = 0xFF,  // internal: validation passed (never on the wire)
};

// Called by the xrr_player_name applier; no-op off a session. The host applies at
// once and fires the Lua result synchronously; a peer's REQUEST gets NOTIFY/REJECT.
void xrr_request_name_change(pcstr new_name);

// Host: REQUEST. Peer: NOTIFY and REJECT.
void xrr_handle_player_name_change(XrrUp& up);
void xrr_handle_player_name_change(XrrDown& down);

// The one canonical form of a player name, at every source and on the host's
// checks; empty when nothing printable is left.
xr_string xrr_sanitize_player_name(pcstr raw);
