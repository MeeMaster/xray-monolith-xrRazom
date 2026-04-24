#include "stdafx.h"
#include "xrr_net_init.h"
#include "xrr_net_manager.h"

void xrr_net_global_init()
{
    // GNS (open-source, no SteamAPI_Init dependency) — initialize now so the
    // global callback and service thread are live before any connect attempt.
    // SDR warm-up stays deferred to start_host() (needs SteamAPI alive).
    XrrNetManager::init_gns();
    Msg("[xrRazom] net global init");
}

void xrr_net_global_shutdown()
{
    XrrNetManager::destroy();
}
