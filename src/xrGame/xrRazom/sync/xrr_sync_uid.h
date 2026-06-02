#pragma once

// ── Host-authoritative, never-recycled NPC identity (sync-uid) ───────────────
//
// The host's raw alife server id (u16) is recycled on release() and handed to an
// unrelated future entity (PerformIDgen / vfFreeID). A peer that still maps the
// old id then mis-handles the new one — a stale release destroys a live mirror,
// a per-tick state packet drives the wrong NPC. That is the "random missing /
// extra mirror NPC" class the lifecycle rework removes.
//
// The sync-uid is a monotonic u32 minted ONCE per host entity and NEVER reused
// within a session, so it is a stable wire key the peer can trust across host-id
// recycling. The peer keys its MirrorRegistry on the uid DIRECTLY (uid → client),
// never uid→host_id→client — two uids can share one recycled host_id, so only
// direct keying keeps "release A" from ever touching B.
//
// HOST-SIDE ONLY state (the peer never mints). One DLL serves both roles, so the
// functions exist on both sides; only the host calls the minting path. uid 0 =
// "none". Implemented in mirror/xrr_mirror_registry.cpp alongside the other
// host-side free helpers (xrr_nearest_actor_distance).

// host alife server id (carried as u32 on the wire) → sync-uid. Mints on first
// use and is stable thereafter for the life of that host entity.
u32  xrr_uid_for_host_id(u32 host_id);

// sync-uid → host alife server id. Returns 0 when the uid is unknown (e.g. the
// host entity was already released). Used by host-side inbound handlers that
// receive a uid from a peer (PEER_NPC_KILLED / PEER_NPC_HIT in a later stage).
u32  xrr_host_id_for_uid(u32 uid);

// Forget the host_id ↔ uid pair. Called when the host entity is genuinely gone
// for peers (today: the ENTITY_RELEASED broadcast in xrr_on_alife_npc_offline).
// A later uid minted for a recycled host_id is therefore always distinct.
void xrr_release_uid_for_host_id(u32 host_id);

// Session / level teardown: drop all pairs and reset the counter.
void xrr_sync_uid_reset();
