#pragma once
#include <steam/steamnetworkingtypes.h>

struct lua_State;
class  XrrNetManager;
class  XrrReader;

// PEER_PSTOR (§5 of docs/plans/xrr_actor_pstor_ownership.md): the peer's own
// non-essential actor-pstor keys, persisted host-side in PeerDb and echoed
// back at rejoin. Peer side: a 5 s C++ diff of the pstor table (the only
// capture that sees direct st.pstor[k]=v writers), disarmed until the join
// RESTORE seeds the baseline. Host side: opaque byte storage under caps.
//
// Caps — host-enforced in the handler, mirrored peer-side at capture, so a
// misbehaving peer can't bloat the sidecar (rationale at xrr_peer_data.h).
constexpr u32 XRR_PEER_PSTOR_KEY_MAX   = 64;
constexpr u32 XRR_PEER_PSTOR_VALUE_MAX = 4096;
constexpr u32 XRR_PEER_PSTOR_COUNT_MAX = 256;
constexpr u32 XRR_PEER_PSTOR_TOTAL_MAX = 64 * 1024;

// Peer: 5 s diff reporter (no-op on the host / while disarmed).
void xrr_peer_pstor_tick(XrrNetManager* mgr, lua_State* L);

// Peer: immediate report — clean leave (end_session, link still up).
void xrr_peer_pstor_flush(XrrNetManager* mgr, lua_State* L, pcstr reason);

// Peer: flush + disarm at level-transition start (LOAD_LEVEL receipt). The
// rejoin's RESTORE re-seeds the baseline and re-arms; without the disarm the
// fresh VM's near-empty pstor would diff as a mass delete (§5.6).
void xrr_peer_pstor_on_level_change(lua_State* L);

// Both directions of PEER_PSTOR (dispatch_one).
void xrr_peer_pstor_handle(XrrReader& rd, HSteamNetConnection sender, lua_State* L);

// Host: emit the stored bucket to a joining peer (sync_join_all, Phase A,
// right after JOIN_ACTOR_PSTOR). Always ends with a count==0 terminator chunk
// so the peer arms even on an empty bucket.
void xrr_peer_pstor_send_restore(HSteamNetConnection conn, u64 netid);

// Merge-apply for host-delivered essentials (§6). Task-id table values merge
// field-wise into the live pstor — host fields win, the peer's own fields
// survive, and fields the host dropped since its last delivery are removed
// (tracked by the host-provenance baseline). Everything else replaces via the
// plain apply. Shared by JOIN_ACTOR_PSTOR and the TASK_UPDATE rider.
bool xrr_pstor_apply_host_value(lua_State* L, const char* key, size_t klen, XrrReader& rd);

// end_session: disarm + drop baselines.
void xrr_peer_pstor_reset();
