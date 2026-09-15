#pragma once
#include <steam/steamnetworkingtypes.h>

struct XrrReader;

// Join-bulk shapes for the item-fact channel: world items (ground), player
// inventories, and the explosives authoritative reconcile. Each sender calls
// through the host module's writer / the peer module's placer rather than
// re-encoding the payload — see xrr_item_facts_host.h / xrr_item_facts_peer.h.
void xrr_send_join_world_items(HSteamNetConnection conn, u64 netid);
void xrr_send_join_player_items(HSteamNetConnection conn, u64 joiner_netid);
void xrr_send_join_explosives_auth(HSteamNetConnection conn, u64 netid);
void xrr_handle_join_world_items(XrrReader& rd);
void xrr_handle_join_explosives_auth(XrrReader& rd);
