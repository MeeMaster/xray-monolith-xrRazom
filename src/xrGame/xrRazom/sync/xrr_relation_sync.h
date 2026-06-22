#pragma once

#include <steam/steamnetworkingtypes.h>

class XrrReader;
struct lua_State;

// Host-side: send the proxy's community goodwill to the owning peer (goodwill is
// host-authoritative — combat cascade + quest rewards land on the proxy).
void xrr_send_relation_sync(u16 proxy_id);

// Peer-side: apply community goodwill to local actor. No longer carries rank/rep.
void xrr_handle_relation_sync(XrrReader& rd);

// Apply a quest-reward community-goodwill blob ("comm:delta,comm:delta") onto
// every connected peer's proxy (the canonical goodwill store) and push each down.
void xrr_proxy_apply_quest_goodwill(pcstr gw_blob);

// PEER_PROGRESS: peer-authored rank/rep. peer→host report (persist into PeerDb +
// mirror onto proxy) or host→peer restore (seed the recreated actor on spawn).
void xrr_handle_peer_progress(XrrReader& rd, HSteamNetConnection sender);

// PEER_STATS: peer-authored PDA game_statistics counts. peer→host report (persist the
// opaque blob into PeerDb) or host→peer restore (apply onto game_statistics on spawn —
// the Lua applier SETs counts, so it can't re-award rank/rep).
void xrr_handle_peer_stats(XrrReader& rd, HSteamNetConnection sender, lua_State* L);

// PEER_CONDITION: peer-authored survival condition (satiety/thirst/sleep). peer→host
// report (persist the opaque blob into PeerDb) or host→peer restore (apply onto the
// recreated actor on spawn — faithful: SET the levels, checkpoints re-baseline).
void xrr_handle_peer_condition(XrrReader& rd, HSteamNetConnection sender, lua_State* L);

// Peer-side: mirror the local actor's rank/rep onto its alife server entity, which
// the PDA ranking leaderboard reads (the peer never saves, so it'd stay stale).
void xrr_sync_actor_se_progress(s32 rank, s32 rep);

// PEER_DISGUISE (host-side): a peer reported a disguise community change. Re-apply
// the reported community onto that peer's proxy so host-run NPCs treat it correctly,
// and record it as a RUNTIME-ONLY PeerPlayerData::disguise_faction (never persisted).
void xrr_handle_peer_disguise(XrrReader& rd, HSteamNetConnection sender);

// Apply a bare disguise community (e.g. "dolg") onto an online proxy/dummy object,
// the C++ equivalent of CScriptGameObject::SetCharacterCommunity("actor_<comm>").
// Used on (re)spawn to re-assert a still-active disguise. No-op if the object isn't
// online or isn't an inventory-owner entity.
void xrr_apply_disguise_community(u16 obj_id, pcstr bare_community);
