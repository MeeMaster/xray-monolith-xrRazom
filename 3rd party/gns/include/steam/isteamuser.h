// Minimal isteamuser.h stub — only GetSteamID() is used by xrRazom.
// TODO: replace with the real Steamworks SDK header when steam_api64.lib is added.
#pragma once
#include "steamtypes.h"
#include "steamclientpublic.h"

class ISteamUser
{
public:
    virtual ~ISteamUser() {}
    virtual CSteamID GetSteamID() = 0;
};

// Returns nullptr until the Steamworks SDK is properly wired in.
inline ISteamUser* SteamUser() { return nullptr; }
