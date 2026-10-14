#pragma once
#include <steam/steamnetworkingtypes.h>

class XrrNetManager;
struct XrrReader;
struct SMapMark;

// MAP_MARK: the host owns the map-mark board (CMapMarkManager). A peer's edits are
// requests; the host applies them, stamping the owner from the connection, and sends
// the result to every peer. A joiner gets the whole board once it is ready.
enum class XrrMapMarkOp : u8 { UPSERT = 0, REMOVE = 1, SNAPSHOT = 2 };

// Host → all ready peers.
void xrr_map_mark_send_upsert(XrrNetManager* mgr, const SMapMark& m);
void xrr_map_mark_send_remove(XrrNetManager* mgr, u32 id);
// Host → one joiner, from sync_join_all.
void xrr_map_mark_send_snapshot(XrrNetManager* mgr, HSteamNetConnection conn);
// Peer → host. A new mark goes up with id 0.
void xrr_map_mark_send_request(XrrNetManager* mgr, const SMapMark& m, bool remove);

void xrr_map_mark_receive(XrrReader& rd, HSteamNetConnection sender);
