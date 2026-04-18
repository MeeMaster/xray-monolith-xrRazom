// Minimal isteamfriends.h stub — only GetPersonaName() is used by xrRazom.
// TODO: replace with the real Steamworks SDK header when steam_api64.lib is added.
#pragma once
#include "steamtypes.h"

class ISteamFriends
{
public:
    virtual ~ISteamFriends() {}
    virtual const char* GetPersonaName() = 0;
};

// Returns nullptr until the Steamworks SDK is properly wired in.
inline ISteamFriends* SteamFriends() { return nullptr; }
