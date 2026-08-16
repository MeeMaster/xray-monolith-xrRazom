#include "stdafx.h"
#include "xrr_transport.h"

// steam_api.h is the only file that pulls in the inline SteamAPI_Init wrapper
// with its interface-version check string; we use that only here.
#include <steam/steam_api.h>
#include <steam/isteamuser.h>
#include <steam/isteamfriends.h>

#include <algorithm>
#include <cstdio>
#include <random>

// Exported by GameNetworkingSockets.dll. Not declared anywhere in the
// partner-SDK headers, so we forward-declare the C signatures directly.
extern "C" {
    __declspec(dllimport) bool GameNetworkingSockets_Init(
        const SteamNetworkingIdentity* pIdentity, SteamNetworkingErrMsg& errMsg);
    __declspec(dllimport) void GameNetworkingSockets_Kill();
}

namespace
{
    xrr::transport::Mode g_mode = xrr::transport::Mode::None;
    u64                   g_lan_id = 0;
    bool                  g_lan_id_loaded = false;

    // LAN ID must round-trip through Lua unchanged, so we cap it to 48 bits
    // (< 2^53 mantissa). Persisted in xrrazom_lan_id.bin so a peer's identity
    // is stable across runs.
    u64 load_or_create_lan_id()
    {
        string_path path;
        xr_strcpy(path, FS.get_path("$app_data_root$")->m_Path);
        xr_strcat(path, "xrrazom_lan_id.bin");

        static const u64 k_id_mask = 0x0000FFFFFFFFFFFFull;

        FILE* f = fopen(path, "rb");
        if (f)
        {
            u64 id = 0;
            fread(&id, sizeof(id), 1, f);
            fclose(f);
            if (id != 0 && id <= k_id_mask) return id;
        }

        std::random_device rd;
        std::mt19937_64    gen(rd());
        u64 id = (gen() & k_id_mask) | 1ull;  // |1 ensures nonzero

        f = fopen(path, "wb");
        if (f)
        {
            fwrite(&id, sizeof(id), 1, f);
            fclose(f);
        }
        return id;
    }

    void ensure_lan_id()
    {
        if (!g_lan_id_loaded)
        {
            g_lan_id = load_or_create_lan_id();
            g_lan_id_loaded = true;
        }
    }

    pcstr steam_init_result_name(ESteamAPIInitResult r)
    {
        switch (r)
        {
            case k_ESteamAPIInitResult_OK:              return "OK";
            case k_ESteamAPIInitResult_FailedGeneric:   return "FailedGeneric";
            case k_ESteamAPIInitResult_NoSteamClient:   return "NoSteamClient";
            case k_ESteamAPIInitResult_VersionMismatch: return "VersionMismatch";
        }
        return "Unknown";
    }

    // Steamworks resolves steam_appid.txt relative to the *current working
    // directory*, not the exe folder — a shortcut with the wrong "Start in",
    // MO2 or a debugger launch silently breaks Steam mode. Log both so the
    // failure is diagnosable from the log alone.
    void log_steam_appid_context()
    {
        string_path cwd{};
        GetCurrentDirectoryA(sizeof(cwd), cwd);

        string_path appid{};
        xr_strcpy(appid, cwd);
        xr_strcat(appid, "\\steam_appid.txt");

        char env[32]{};
        const DWORD env_len = GetEnvironmentVariableA("SteamAppId", env, sizeof(env));

        Msg("[xrRazom] steam init context: cwd=\"%s\" steam_appid.txt=%s SteamAppId=%s",
            cwd,
            GetFileAttributesA(appid) != INVALID_FILE_ATTRIBUTES ? "found" : "MISSING",
            env_len ? env : "(unset)");
    }
}

namespace xrr::transport
{

bool init()
{
    if (g_mode != Mode::None) return true;

    SteamErrMsg               steam_err{};
    const ESteamAPIInitResult steam_res = SteamAPI_InitEx(&steam_err);
    if (steam_res == k_ESteamAPIInitResult_OK)
    {
        g_mode = Mode::Steam;
        Msg("[xrRazom] transport=Steam (steam_api64.dll, full P2P/SDR/Friends)");
        return true;
    }

    Msg("[xrRazom] SteamAPI_Init failed (%s): %s", steam_init_result_name(steam_res), steam_err);
    log_steam_appid_context();
    Msg("[xrRazom] falling back to standalone GameNetworkingSockets");

    SteamNetworkingErrMsg err{};
    if (!GameNetworkingSockets_Init(nullptr, err))
    {
        Msg("![xrRazom] GameNetworkingSockets_Init failed: %s — co-op networking disabled this run", err);
        g_mode = Mode::None;
        return false;
    }

    ensure_lan_id();
    Msg("[xrRazom] transport=GNS (GameNetworkingSockets.dll, LAN/direct-IP only) self_id=%llu", g_lan_id);
    g_mode = Mode::Gns;
    return true;
}

void shutdown()
{
    switch (g_mode)
    {
        case Mode::Steam: SteamAPI_Shutdown();             break;
        case Mode::Gns:   GameNetworkingSockets_Kill();    break;
        case Mode::None:                                   break;
    }
    g_mode = Mode::None;
}

void tick()
{
    switch (g_mode)
    {
        case Mode::Steam:
            SteamAPI_RunCallbacks();
            break;
        case Mode::Gns:
            // Standalone GNS has no SteamAPI pipe — pump the interface directly.
            if (auto* s = SteamNetworkingSockets_LibV12()) s->RunCallbacks();
            break;
        case Mode::None:
            break;
    }
}

Mode mode()        { return g_mode; }
bool has_friends() { return g_mode == Mode::Steam; }
bool has_relay()   { return g_mode == Mode::Steam; }
bool has_p2p()     { return g_mode == Mode::Steam; }

u64 self_id()
{
    if (g_mode == Mode::Steam)
    {
        if (auto* u = ::SteamUser())
        {
            u64 id = u->GetSteamID().ConvertToUint64();
            if (id != 0) return id;
        }
    }
    return lan_id();
}

u64 lan_id()
{
    ensure_lan_id();
    return g_lan_id;
}

pcstr nickname()
{
    if (g_mode == Mode::Steam)
    {
        if (auto* f = ::SteamFriends()) return f->GetPersonaName();
    }
    return "Player";
}

ISteamNetworkingSockets* sockets()
{
    switch (g_mode)
    {
        case Mode::Steam: return SteamNetworkingSockets_SteamAPI();
        case Mode::Gns:   return SteamNetworkingSockets_LibV12();
        case Mode::None:  return nullptr;
    }
    return nullptr;
}

ISteamNetworkingUtils* utils()
{
    switch (g_mode)
    {
        case Mode::Steam: return SteamNetworkingUtils_SteamAPI();
        case Mode::Gns:   return SteamNetworkingUtils_LibV4();
        case Mode::None:  return nullptr;
    }
    return nullptr;
}

ISteamNetworkingMessages* messages()
{
    switch (g_mode)
    {
        case Mode::Steam: return SteamNetworkingMessages_SteamAPI();
        case Mode::Gns:   return SteamNetworkingMessages_LibV2();
        case Mode::None:  return nullptr;
    }
    return nullptr;
}

} // namespace xrr::transport

// ── Console command "xrr_net_sim" — GNS built-in network-condition simulator ──
// Drives the fake-network global config (steamnetworkingtypes.h "Simulating
// network conditions"): applied at the UDP layer of THIS process only, live —
// existing connections pick the values up immediately.
//
//   xrr_net_sim                                   → print current values
//   xrr_net_sim off                               → clear everything
//   xrr_net_sim <lag> [loss] [reorder] [rtime]
//     lag      ms added EACH WAY (send + recv) → RTT grows by ~2×lag
//     loss     % of packets dropped each way (default 0)
//     reorder  % of packets held back each way (jitter source, default 0)
//     rtime    extra ms a held-back packet is delayed (default 20)
//
// e.g. "xrr_net_sim 50 2 5" on one machine ≈ a 100 ms-ping peer with 2% loss
// and 5% of packets jittered +20 ms. Registered in console_commands.cpp.

namespace
{
    int   g_sim_lag_ms      = 0;
    float g_sim_loss_pct    = 0.f;
    float g_sim_reorder_pct = 0.f;
    int   g_sim_reorder_ms  = 20;
}

void xrr_net_sim_cmd(const char* args)
{
    ISteamNetworkingUtils* u = xrr::transport::utils();
    if (!u)
    {
        Msg("![xrRazom][netsim] transport not initialized yet");
        return;
    }

    if (args && *args)
    {
        if (0 == xr_strcmp(args, "off"))
        {
            g_sim_lag_ms = 0; g_sim_loss_pct = 0.f;
            g_sim_reorder_pct = 0.f; g_sim_reorder_ms = 20;
        }
        else
        {
            int lag = 0, rtime = 20;
            float loss = 0.f, reorder = 0.f;
            if (sscanf(args, "%d %f %f %d", &lag, &loss, &reorder, &rtime) < 1)
            {
                Msg("![xrRazom][netsim] usage: xrr_net_sim <lag_ms> [loss_pct] [reorder_pct] [reorder_ms] | off");
                return;
            }
            g_sim_lag_ms      = std::max(lag, 0);
            g_sim_loss_pct    = std::min(std::max(loss, 0.f), 100.f);
            g_sim_reorder_pct = std::min(std::max(reorder, 0.f), 100.f);
            g_sim_reorder_ms  = std::max(rtime, 0);
        }

        u->SetGlobalConfigValueInt32(k_ESteamNetworkingConfig_FakePacketLag_Send, g_sim_lag_ms);
        u->SetGlobalConfigValueInt32(k_ESteamNetworkingConfig_FakePacketLag_Recv, g_sim_lag_ms);
        u->SetGlobalConfigValueFloat(k_ESteamNetworkingConfig_FakePacketLoss_Send, g_sim_loss_pct);
        u->SetGlobalConfigValueFloat(k_ESteamNetworkingConfig_FakePacketLoss_Recv, g_sim_loss_pct);
        u->SetGlobalConfigValueFloat(k_ESteamNetworkingConfig_FakePacketReorder_Send, g_sim_reorder_pct);
        u->SetGlobalConfigValueFloat(k_ESteamNetworkingConfig_FakePacketReorder_Recv, g_sim_reorder_pct);
        u->SetGlobalConfigValueInt32(k_ESteamNetworkingConfig_FakePacketReorder_Time, g_sim_reorder_ms);
    }

    Msg("[xrRazom][netsim] lag=%d ms each way (RTT +%d ms), loss=%.1f%%, reorder=%.1f%% (+%d ms) — this process only",
        g_sim_lag_ms, g_sim_lag_ms * 2, g_sim_loss_pct, g_sim_reorder_pct, g_sim_reorder_ms);
}
