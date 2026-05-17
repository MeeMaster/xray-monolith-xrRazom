#pragma once
#include "xrCore/_vector3d.h"
#include "xrCore/_stl_extensions.h"
#include <cstring>

inline bool xrr_is_synced_inventory_item(pcstr sec)
{
    if (!sec || !sec[0]) return false;
    auto starts = [&](pcstr p) { return std::strncmp(sec, p, std::strlen(p)) == 0; };
    return starts("wpn_")     || starts("grenade_")
        || starts("outfit_")  || starts("helm_")
        || starts("detector_")|| starts("af_")
        || starts("ammo_");
}

struct PeerInventoryItem
{
    xr_string section;
    u16       count;          // stack size (ammo boxes), 1 for normal items
    float     condition;      // [0..1]
    u16       ammo_elapsed;   // loaded magazine (weapons only, 0 otherwise)
    u8        addon_state;    // scope/silencer/GL bitfield
    u8        slot;           // inventory slot (0xFF = ruck/unslotted)
    u8        place;          // eItemPlace: 0=undefined, 1=slot, 2=belt, 3=ruck
    xr_vector<xr_string> upgrades; // installed upgrade section names
};

struct PeerRelationEntry
{
    u16 npc_id;
    s32 goodwill;
};

struct PeerCommunityGoodwill
{
    u8  community_index;
    s32 goodwill;
};

struct PeerPlayerData
{
    // Identity (immutable after first join; primary key is lowercase nickname)
    xr_string  nickname;
    u64        netid{ 0 };
    xr_string  faction;

    // Equipment (from PLAYER_EQUIPPED)
    xr_string  visual;
    xr_string  armor_section;
    xr_string  helmet_section;
    xr_string  detector_section;
    xr_string  torch_section;
    xr_string  weapon_section;
    u8         active_slot{ 0 };
    u8         addon_state{ 0 };
    s8         fire_mode{ 0 };
    u8         gl_mode{ 0 };

    // Position (from PLAYER_STATE)
    xr_string  last_level;
    Fvector    last_pos{ 0, 0, 0 };
    float      last_yaw{ 0 };
    float      last_aim_yaw{ 0 };

    // Vitals (from PLAYER_STATE)
    float      health{ 1.f };
    float      radiation{ 0.f };

    // Inventory (first-join snapshot + host-side delta tracking)
    xr_vector<PeerInventoryItem> inventory;
    u32        money{ 0 };

    // Consumable quickslots (section names, max 4)
    xr_string  quick_slots[4];

    // Reputation / rank (from peer's actual state)
    s32        reputation{ 0 };
    s32        rank{ 0 };

    // Relation snapshot (persists across reconnect / level transition)
    xr_vector<PeerRelationEntry>     relation_personal;   // NPCs' personal goodwill toward proxy
    xr_vector<PeerCommunityGoodwill> relation_community;  // community goodwill toward proxy

    // Lifecycle
    bool       connected{ false };
    bool       has_character{ false };
    u32        proxy_host_id{ 0 };
};
