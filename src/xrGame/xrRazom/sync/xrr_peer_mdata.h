#pragma once
#include "xrr_peer_pstor.h"

struct lua_State;
struct PeerPlayerData;
struct XrrWriter;
class  XrrNetManager;
class  XrrReader;

// The peer m_data channel (docs/plans/xrr_peer_mdata_sweep.md). A peer never
// saves, so vanilla never fires save_state / load_state for it and every
// m_data-backed mod starts empty. The manifest in xrr_peer_mdata.script bounds
// what travels; PEER_PSTOR sub 0x02 carries it up as per-key deltas and
// WORLD_CREATE hands the assembled blob back at the next join.
//
// A manifest key's value dwarfs a pstor key's (the experience-framework key
// alone is ~4.5 KB), so this bucket runs its own per-key cap. Key, count and
// bucket-total caps are the pstor ones.
constexpr u32 XRR_PEER_MDATA_VALUE_MAX = 32 * 1024;

// Upper bound on the ASSEMBLED blob, which is not the bucket total: the
// concatenation adds a tag, a length and the key itself per entry. Bounding the
// WORLD_CREATE block with the value-sum cap instead would reject a legitimately
// full bucket and take the whole gear bundle with it.
constexpr u32 XRR_PEER_MDATA_BLOB_MAX =
    XRR_PEER_PSTOR_TOTAL_MAX + XRR_PEER_PSTOR_COUNT_MAX * (XRR_PEER_PSTOR_KEY_MAX + 8) + 256;

// Peer: one sweep of every manifest key, encoded off the live m_data and
// diffed against what the host holds. No save_state fire on this path at any
// cadence — the fire runs at boundaries only (xrr_peer_mdata_send), since it
// scales with online-NPC count. No-op until the channel arms.
void xrr_peer_mdata_tick(XrrNetManager* mgr, lua_State* L);

// Peer: a boundary — fire save_state, then sweep, so the copy-class keys
// (rebuilt inside save_state, invisible to a live read) reach the host too.
// A skipped boundary says so in the log; only `final` (end_session, the
// session's last chance) earns the error prefix, since the level-change call
// is structurally unarmed at both the join-side and leave-side ChangeLevel.
void xrr_peer_mdata_send(XrrNetManager* mgr, lua_State* L, pcstr reason, bool final = false);

// Peer: the boundary above, then disarm + drop the cache. The rejoin's
// WORLD_CREATE blob re-seeds both: the new VM's m_data is a fresh skeleton
// until it lands, and sweeping that would delete the host's every key.
void xrr_peer_mdata_on_level_change(XrrNetManager* mgr, lua_State* L);

// Peer: overlay the blob and fire load_state. The blob rides the LOAD_LEVEL
// gear bundle and XrrPendingRestore calls this at world-create, ahead of the
// gear (no actor yet, so no boundary fire first). `at` is the host game time of
// the newest store behind the bytes (0 = unknown), travelling beside the block
// on WORLD_CREATE and used only to log how old the restored state is. Seeds the
// sweep cache with the host's own key set, so the first sweep after arming can
// delete a key that went absent while the channel was down. False when nothing
// applied; the channel then stays disarmed and the host keeps its copy.
bool xrr_peer_mdata_apply(lua_State* L, const xr_vector<u8>& blob, u64 at);

// Peer: the world-ready one-shot behind a world-create apply — the save_state
// prime, then the arm. Called every tick behind the caller's world-live gate.
void xrr_peer_mdata_fire_if_ready(XrrNetManager* mgr, lua_State* L);

// Host: store one peer delta (PEER_PSTOR sub 0x02).
void xrr_peer_mdata_handle(XrrNetManager* mgr, XrrReader& rd, HSteamNetConnection sender);

// Host: concatenate a peer's stored keys into the WORLD_CREATE blob. An empty
// map writes nothing — the peer's apply reads a zero-length blob as its first
// session. The store time travels beside the block, not inside it.
void xrr_peer_mdata_assemble(const PeerPlayerData& pd, XrrWriter& out);

// Split an assembled blob back into its per-key bytes. The sidecar's pre-v14
// migration and the peer's apply-time seed.
bool xrr_peer_mdata_split_blob(const xr_vector<u8>& bytes, XrrPstorByteMap& out);

// end_session: disarm + drop the cache. Called by xrr_peer_pstor_reset.
void xrr_peer_mdata_reset();
