#pragma once

// Originator-grenade link — the ONE host_id ↔ peer-local-id translation the
// shared ID space cannot turn into identity.
//
// A peer throws a grenade as its OWN local entity (CMissile::Throw runs
// locally, with local physics) before the host knows the throw happened. The
// host then mints its own authoritative copy and echoes PLAYER_GRENADE_LINK.
// From that moment the host drives the flight (PHYS_STATE_BULK, TELE_GRAB)
// naming ITS id, while the originator holds the same grenade under a different
// one. Neither side can adopt the other's id: both entities already exist.
//
// Every other mirror class adopts the host id at mint time (Wave 1), so this
// table is the whole surviving translation surface — a few entries, each alive
// for the ~3 s of one grenade flight.
//
// Absent is u16(-1) in BOTH directions (the old mirror_map used 0xFFFF one way
// and 0 the other, which is how a "no mapping" answer got read as id 0).

void xrr_grenade_link_record     (u32 host_id, u16 local_id);
void xrr_grenade_link_erase_local(u16 local_id);
u16  xrr_grenade_link_to_local   (u32 host_id);    // 0xFFFF when not linked
u16  xrr_grenade_link_to_host    (u16 local_id);   // 0xFFFF when not linked
void xrr_grenade_link_clear      ();
