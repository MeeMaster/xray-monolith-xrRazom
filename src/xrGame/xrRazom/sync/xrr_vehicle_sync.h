#pragma once
#include <steam/steamnetworkingtypes.h>

struct XrrReader;
class  XrrNetManager;

// Car occupancy. Every machine attaches its own actor through vanilla at once; the
// host's CCar::Owner() is the truth and its VEHICLE_SEAT edges seat each remote
// player's avatar everywhere else. A seated player told another one holds the car,
// or refused it, ejects itself.

// conn Invalid: a peer sends to the host, the host to every peer.
void xrr_vehicle_seat_send(XrrNetManager* mgr, HSteamNetConnection conn, u16 car_id, u64 occupant);

void xrr_handle_vehicle_seat(XrrReader& rd, HSteamNetConnection sender);

// Both sides, every live frame: seats and unseats avatars to match the last edges.
void xrr_vehicle_seat_tick(XrrNetManager* mgr);

void xrr_vehicle_send_join(HSteamNetConnection conn);

// Host: before the avatar is released.
void xrr_vehicle_on_peer_departed(XrrNetManager* mgr, u64 netid);

void xrr_vehicle_sync_reset();
