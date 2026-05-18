#include "stdafx.h"
#include "xrr_steam.h"
#include "xrr_transport.h"
#include "xrr_net_manager.h"

// Engine-facing thin shim. The Steam SDK init/tick/shutdown lifecycle is now
// owned by xrr_transport, which also handles the standalone-GNS fallback when
// SteamAPI_Init fails. We keep this header so x_ray.cpp / device.cpp don't
// need to learn about the transport namespace.

void xrr_steam_init()
{
    xrr::transport::init();

    // Cold-start overlay-join: when Steam launches Anomaly from a friend's
    // "Join Game" click, the host's steam64 lands in Core.Params as
    // "+connect <id>". xrRazom isn't ready to connect yet (Lua + actor binder
    // must come up first), so we stash the id on XrrNetManager. The main-thread
    // drain in XrrNetManager::update consumes it once the session machinery is
    // alive. Only meaningful in Steam mode (no Steam overlay otherwise).
    if (xrr::transport::has_friends() && Core.Params)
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

void xrr_steam_tick()     { xrr::transport::tick(); }
void xrr_steam_shutdown() { xrr::transport::shutdown(); }
bool xrr_steam_ready()    { return xrr::transport::mode() == xrr::transport::Mode::Steam; }
