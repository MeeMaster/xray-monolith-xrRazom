#pragma once
#include <steam/steamnetworkingtypes.h>

struct XrrReader;
class  XrrNetManager;

// Car occupancy and motion. Every machine attaches its own actor through vanilla at
// once; the host's CCar::Owner() is the truth and its VEHICLE_SEAT edges seat each
// remote player's avatar everywhere else. A seated player told another one holds the
// car, or refused it, ejects itself.
// The machine whose actor drives a car simulates it; the host simulates the empty
// ones. Every other copy is frozen and replays that machine's VEHICLE_STATE stream.

// conn Invalid: a peer sends to the host, the host to every peer.
void xrr_vehicle_seat_send(XrrNetManager* mgr, HSteamNetConnection conn, u16 car_id, u64 occupant);

// Health lives on the host: it sends a car's healths on every damage level reached, and
// each copy applies the levels they reach.
class CCar;
// conn Invalid: to every peer.
void xrr_vehicle_damage_send(XrrNetManager* mgr, HSteamNetConnection conn, CCar* car);

void xrr_handle_vehicle_seat(XrrReader& rd, HSteamNetConnection sender);
void xrr_handle_vehicle_state(XrrReader& rd, HSteamNetConnection sender, const xr_vector<u8>& raw);
void xrr_handle_vehicle_damage(XrrReader& rd);

// Both sides, every live frame: seats and unseats avatars to match the last edges,
// keeps each car's authority, plays the frozen copies back and streams the rest.
void xrr_vehicle_tick(XrrNetManager* mgr);

// Each car's pose and damage, then who sits where.
void xrr_vehicle_send_join(HSteamNetConnection conn);

// Host: before the avatar is released.
void xrr_vehicle_on_peer_departed(XrrNetManager* mgr, u64 netid);

// Host, ahead of a transition's LOAD_LEVELs: moves the car that player sits in to where the
// player lands, and every peer's copy with it. False = the player sits in no car.
bool xrr_vehicle_carry(XrrNetManager* mgr, u64 netid, u16 gvid, u32 lvid, const Fvector& pos);

// This machine replays the car: its contacts are not its own crash.
bool xrr_vehicle_is_kinematic(u16 id);

// Host: the player on that connection has its avatar seated in the car.
bool xrr_vehicle_sender_holds(XrrNetManager* mgr, HSteamNetConnection sender, CCar* car);

void xrr_vehicle_sync_reset();
