#pragma once

// Vehicles: the AI helicopter, cars, their mounted guns and seats.

class CGameObject;
class CActor;
class CHelicopter;
class CHolderCustom;
class CCar;
struct SHit;

// AI helicopter sync

void xrr_on_heli_spawn(CHelicopter* heli);

void xrr_on_heli_destroy(u16 id);

// CHelicopter::UpdateCL on a peer, in place of the heli's own simulation.
void xrr_heli_mirror_update_cl(CHelicopter* heli);

// Only the local actor's hits are forwarded; the caller drops the rest.
void xrr_send_peer_heli_hit(u16 id, const SHit& hit);

// Host: the death and explosion edges, both on HELI_LIFECYCLE so they stay ordered.
void xrr_on_heli_die(CHelicopter* heli);
void xrr_on_heli_explode(CHelicopter* heli);

// Mounted gun sync: every online car that has a weapon, in every role.
void xrr_on_car_weapon_spawn(u16 id);

// A car's driver only: its passengers neither aim the gun nor simulate the car.
bool xrr_local_actor_mans(CHolderCustom* holder);
// This machine's shots from the car's gun deal damage: its own actor mans it, or on the
// host nobody drives the car. True with no session.
bool xrr_car_gun_authority(CHolderCustom* holder);
// CCar::Initiator(): the seated player, else the car.
u16 xrr_car_gun_shooter(CGameObject* car);

// Vehicle seat sync: every CActor attach/detach edge; non-car holders are ignored.
// seat: 0 the driver's, k passenger seat k.
void xrr_on_vehicle_attached(CActor* actor, CHolderCustom* holder, int seat);
void xrr_on_vehicle_detached(CActor* actor, CHolderCustom* holder, int seat);
// The seat a loaded actor resumes in car_id; 0 (the driver's) when none was saved. Only the
// local actor in a session has one.
int xrr_saved_vehicle_seat(CActor* actor, u16 car_id);
// Every car's net_Spawn, once its shell exists; session or not, so a later host finds it.
void xrr_vehicle_on_car_spawned(CCar* car);
// Every car's net_Destroy: no avatar may wait for that id any longer.
void xrr_on_car_destroyed(u16 id, bool has_weapon);
// Every damage level a car, wheel or door reaches. Host only; the peers get the healths.
void xrr_vehicle_on_car_damage(u16 car_id);
// This machine replays the car: its contacts are not its own crash, and its rpm and gear
// come from the stream.
bool xrr_vehicle_is_kinematic(u16 id);
