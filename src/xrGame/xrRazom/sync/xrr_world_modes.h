#pragma once

struct lua_State;

// The host's boolean new-game modes (campfire, survival, agony, warfare) as the
// WORLD_CREATE bitmask. They ride the world-create bundle so a peer holds them
// before the actor binder's on_game_load, where several vanilla readers decide.

// Host: what the host's own vanilla Is*Mode() predicates answer.
u8 xrr_world_modes_read(lua_State* L);

// Peer, at the world step: sets m_data to the host's modes, forces the unmirrored
// ones off, and clears the [character_creation] keys that would shadow either.
void xrr_world_modes_apply(lua_State* L, u8 modes);

// One axr_main.config [character_creation] write; value < 0 clears the key.
struct XrrNewGameKey
{
    pcstr key;
    s8    value;
};

void xrr_new_game_config_write(lua_State* L, const XrrNewGameKey* keys, size_t count, bool save);
