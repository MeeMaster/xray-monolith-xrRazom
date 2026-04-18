// Minimal steam_api_common.h for GameNetworkingSockets standalone build.
// VALVE_CALLBACK_PACK_LARGE/SMALL come from steamtypes.h.
#pragma once

// Callback base IDs used by GNS callback structs.
const int k_iSteamNetworkingSocketsCallbacks = 1220;
const int k_iSteamNetworkingUtilsCallbacks   = 1280;

// These accessor macros are only referenced under #ifdef STEAMNETWORKINGSOCKETS_STEAMAPI,
// which is not defined in standalone builds. Defined here as no-ops for safety.
#define STEAM_DEFINE_USER_INTERFACE_ACCESSOR(type, name, version)
#define STEAM_DEFINE_GAMESERVER_INTERFACE_ACCESSOR(type, name, version)
