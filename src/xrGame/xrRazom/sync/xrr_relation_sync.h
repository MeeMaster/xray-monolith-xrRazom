#pragma once

#include <steam/steamnetworkingtypes.h>

class XrrReader;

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

// Peer-side: mirror the local actor's rank/rep onto its alife server entity, which
// the PDA ranking leaderboard reads (the peer never saves, so it'd stay stale).
void xrr_sync_actor_se_progress(s32 rank, s32 rep);
