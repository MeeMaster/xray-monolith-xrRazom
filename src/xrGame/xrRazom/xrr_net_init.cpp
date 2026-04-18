#include "stdafx.h"
#include "xrr_net_init.h"
#include "xrr_net_manager.h"

void xrr_net_global_init()
{
    // SDR warm-up is deferred to start_host() so it fires after SteamAPI_Init(),
    // which happens inside xrGame well after this engine-startup call.
    Msg("[xrRazom] net global init — SDR warm-up deferred to host start");
}

void xrr_net_global_shutdown()
{
    XrrNetManager::destroy();
}
