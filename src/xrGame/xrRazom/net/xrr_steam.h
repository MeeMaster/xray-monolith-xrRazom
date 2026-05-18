#pragma once

// Engine-facing transport lifecycle hooks. The real implementation lives in
// xrr_transport: it tries Steam SDK first (full P2P/SDR/Friends), then falls
// back to standalone GameNetworkingSockets (LAN/direct-IP only).
//
// xrr_steam_ready() is the legacy "Steam-specifically-came-up" predicate,
// kept so callers can gate Friends/Presence/SDR-only paths. For "any transport
// is up at all", consume xrr::transport::mode() directly.

void xrr_steam_init();
void xrr_steam_shutdown();
void xrr_steam_tick();      // safe no-op until xrr_steam_init has run
bool xrr_steam_ready();
