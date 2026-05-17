#include "stdafx.h"
#include "xrr_steam.h"
#include "xrr_net_manager.h"

// Modern Steamworks made SteamAPI_Init() an inline wrapper around
// SteamInternal_SteamAPI_Init that injects an interface-version check string
// built from the interface headers. Only steam_api.h has that definition, so
// we include it here. Other translation units stick to the minimal subset
// (steam_api_common.h + isteamfriends.h + isteamuser.h) to avoid pulling in
// all 25 interface headers project-wide.
#include <steam/steam_api.h>

static bool g_steam_ready = false;

bool xrr_steam_ready() { return g_steam_ready; }

void xrr_steam_init()
{
    if (g_steam_ready) return;

    if (!SteamAPI_Init())
    {
        Msg("[xrRazom] SteamAPI_Init failed — Friends/Presence/Overlay-Join unavailable. "
            "Game continues in LAN / manual-Steam64 mode.");
        return;
    }
    g_steam_ready = true;
    Msg("[xrRazom] SteamAPI_Init OK (appid in steam_appid.txt)");

    // Cold-start overlay-join: when Steam launches Anomaly from a friend's "Join
    // Game" click, the host's steam64 lands in Core.Params as "+connect <id>".
    // xrRazom isn't ready to connect yet (Lua + actor binder must come up first),
    // so we stash the id on XrrNetManager. The main-thread drain in
    // XrrNetManager::update consumes it once the session machinery is alive.
    if (Core.Params)
    {
        if (const char* p = strstr(Core.Params, "+connect "))
        {
            u64 id = strtoull(p + 9, nullptr, 10);
            if (id)
            {
                Msg("[xrRazom] cold-start +connect detected, host steam64=%llu", id);
                XrrNetManager::instance()->set_pending_join_steam64(id);
            }
        }
    }
}

void xrr_steam_tick()
{
    if (!g_steam_ready) return;
    SteamAPI_RunCallbacks();
}

void xrr_steam_shutdown()
{
    if (!g_steam_ready) return;
    SteamAPI_Shutdown();
    g_steam_ready = false;
}
