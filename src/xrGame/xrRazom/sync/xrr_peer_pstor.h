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

// ── Stage 2: the m_data surrogate (§7) ───────────────────────────────────────
// A peer never saves, so vanilla never fires save_state/load_state for it and
// every m_data-backed mod starts empty. These fire the same registry from
// xrr_peer_mdata.script, outside the save path, and carry a manifest-filtered
// blob through PeerDb. Blob cap is XRR_PEER_PSTOR_TOTAL_MAX.

// Peer: fire save_state, keep the manifest keys, report the blob. Clean leave
// and level-transition start only — the registry fire scales with online-NPC
// count (stage-0 results §5) and is never put on a timer. No-op until the
// channel is armed: harvesting before the restore applies would overwrite the
// host's copy with un-restored state, and a skipped boundary harvest says so in
// the log — as an error only when `final`
// marks this the session's last chance (end_session), since the level-change
// call is structurally unarmed at both the join-side and leave-side ChangeLevel.
void xrr_peer_mdata_send(XrrNetManager* mgr, lua_State* L, pcstr reason, bool final = false);

// Peer: the fire-free rotation (§7c) — one manifest key per 5 s tick is
// re-encoded straight out of the live m_data and diffed against its cached
// bytes; a change re-ships the whole blob, concatenated from the caches. No
// save_state fire on this path at any cadence, and per-tick cost is
// O(largest single key) rather than O(manifest). Bounds crash / unwrapped-quit
// loss to one rotation (manifest_count × 5 s) instead of one boundary.
void xrr_peer_mdata_tick(XrrNetManager* mgr, lua_State* L);

// Peer: overlay the blob and fire load_state. The blob rides the LOAD_LEVEL
// gear bundle and XrrPendingRestore calls this ahead of the gear on both of its
// paths: at world-create (no actor yet, so no harvest first) and post-online
// (live_world — harvest first, and the channel arms right here). Returns false
// when nothing applied; the harvest then stays disarmed.
bool xrr_peer_mdata_apply(lua_State* L, const xr_vector<u8>& blob, bool live_world);

// Peer: the world-ready one-shot behind a world-create apply — the save_state
// prime the rotation reads back, then the harvest arm. Called every tick behind
// the caller's world-live gate.
void xrr_peer_mdata_fire_if_ready(XrrNetManager* mgr, lua_State* L);
