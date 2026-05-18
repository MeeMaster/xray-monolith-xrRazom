#pragma once
#include "xrCore/_stl_extensions.h"

struct XrrWriter;
struct XrrReader;
class CInventoryItem;

// Serializable snapshot of a single inventory item — wire format used by
// CONTAINER_CONTENTS, CONTAINER_DELTA, TRADER_STOCK_RESP, TRADER_DELTA,
// TRADER_BUY, TRADER_SELL, and ALIFE_NPC_INVENTORY.
//
// Captures everything needed to re-create an item on the peer with the same
// attached state the host sees: condition, magazine count, food uses, weapon
// addons (scope/silencer/GL bitfield), and installed upgrades.
//
// ammo_count is the box-stack size for CWeaponAmmo (m_boxCurr).
// ammo_elapsed is the loaded-magazine count for CWeaponMagazined (iAmmoElapsed).
// They're never both meaningful on the same item — only one is set per snapshot.
struct XrrItemSnapshot
{
    xr_string            section;
    float                condition      { 1.0f };
    u16                  ammo_count     { 0 };
    u16                  ammo_elapsed   { 0 };
    u8                   remaining_uses { 0 };
    u8                   addon_state    { 0 };
    xr_vector<xr_string> upgrades;

    // Wire layout:
    //   w_str(section) w_f32(condition) w_u16(ammo_count) w_u16(ammo_elapsed)
    //   w_u8(remaining_uses) w_u8(addon_state) w_u8(upg_count) [w_str(upgrade)]*
    void write(XrrWriter& w) const;

    // Returns false if the reader ran out of bytes mid-snapshot.
    bool read(XrrReader& r);

    // Captures from a live item. Returns a default snapshot (empty section)
    // when itm == nullptr — callers writing fixed-length lists can include
    // placeholders without special-casing.
    static XrrItemSnapshot from_item(CInventoryItem* itm);

    // Restores onto a live item. Applies in order: condition, ammo, uses,
    // addon_state (+InitAddons), upgrades. Upgrades are installed via the
    // alife inventory_upgrade_manager so they propagate to the server entity.
    void apply_to(CInventoryItem* itm) const;
};
