#pragma once

class XrrReader;

// Host-side: send the proxy's community goodwill + rep/rank to the owning peer.
void xrr_send_relation_sync(u16 proxy_id);

// Peer-side: apply community goodwill + rep/rank to local actor.
void xrr_handle_relation_sync(XrrReader& rd);
