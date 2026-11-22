#pragma once
#include <steam/steamnetworkingtypes.h>

struct XrrReader;
struct XrrUp;
struct XrrHost;

// AI helicopters as host-authoritative kinematic mirrors. A heli reaches the peer as
// a row and comes and goes with its level there as on the host (it never switches
// offline by distance); the host streams pose and damage state and sends the death and
// explosion edges, the peer renders the interpolated transform with its own brain
// suppressed and forwards its hits to the host.

void xrr_heli_host_tick(XrrHost& host, u32 dt_ms);

// Host, at CLIENT_READY: the death edge of every heli already dead.
void xrr_heli_send_join(HSteamNetConnection conn);

void xrr_handle_heli_state(XrrReader& rd);
void xrr_handle_heli_lifecycle(XrrReader& rd);
void xrr_handle_peer_heli_hit(XrrUp& up);

// Peer: the heli's id was released; its streamed state must not reach a recycled id.
void xrr_heli_forget(u16 id);

// False until a snapshot has arrived; the caller then keeps the last XFORM.
bool xrr_heli_get_mirror_state(u16 id, Fmatrix& out_xform,
                               bool& out_has_enemy, Fvector& out_enemy_pos,
                               bool& out_flaming);

// A mask: 1 = death, 2 = explode, 0 = none. Clears on read.
u8 xrr_heli_consume_lifecycle(u16 id);
