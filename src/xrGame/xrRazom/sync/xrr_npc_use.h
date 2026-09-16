#pragma once

struct XrrReader;

// PEER_NPC_USE — a peer's use-press on a live mirrored monster, run on the host.
// Peer half is the bridge entry point xrr_relay_mirror_npc_use (xrr_engine_bridge.h);
// wire shape and rationale in the .cpp.

void xrr_handle_peer_npc_use(XrrReader& rd);
