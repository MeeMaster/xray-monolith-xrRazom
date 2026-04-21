#pragma once

// Typed-value tags for JOIN_ACTOR_PSTOR (0x17) wire format.
// Must match between xrr_player_manager.cpp (writer) and xrr_net_rpc.cpp (reader).
// u8 is provided by stdafx.h in every including TU.
enum : u8
{
    PSTOR_NIL    = 0,
    PSTOR_BOOL   = 1,
    PSTOR_NUMBER = 2,
    PSTOR_STRING = 3,
    PSTOR_TABLE  = 4,
};
