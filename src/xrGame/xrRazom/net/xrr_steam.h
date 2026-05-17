#pragma once

// Steamworks SDK init / shutdown / per-tick callback drain for xrRazom.
// Independent of GNS init — GNS continues to run in standalone/opensource mode.
// Failure of SteamAPI_Init is non-fatal: xrr_steam_ready() stays false and the
// rest of xrRazom (LAN + manual-Steam64 join) keeps working unchanged.

void xrr_steam_init();
void xrr_steam_shutdown();
void xrr_steam_tick();      // safe no-op until xrr_steam_init has run
bool xrr_steam_ready();
