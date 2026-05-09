#include "stdafx.h"
#include "xrr_peer_db.h"
#include "../net/xrr_net_rpc.h"  // AiStateMask
#include <algorithm>
#include <cctype>

xr_string XrrPeerDb::to_lower(const xr_string& s)
{
    xr_string out(s);
    for (auto& c : out)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

PeerPlayerData* XrrPeerDb::find(pcstr nickname)
{
    if (!nickname || !nickname[0]) return nullptr;
    auto it = m_db.find(to_lower(xr_string(nickname)));
    return it != m_db.end() ? &it->second : nullptr;
}

const PeerPlayerData* XrrPeerDb::find(pcstr nickname) const
{
    if (!nickname || !nickname[0]) return nullptr;
    auto it = m_db.find(to_lower(xr_string(nickname)));
    return it != m_db.end() ? &it->second : nullptr;
}

bool XrrPeerDb::has(pcstr nickname) const
{
    if (!nickname || !nickname[0]) return false;
    return m_db.count(to_lower(xr_string(nickname))) > 0;
}

PeerPlayerData& XrrPeerDb::ensure(pcstr nickname, u64 netid)
{
    xr_string key = to_lower(xr_string(nickname));
    auto it = m_db.find(key);
    if (it != m_db.end())
    {
        it->second.netid     = netid;
        it->second.connected = true;
        return it->second;
    }
    PeerPlayerData pd;
    pd.nickname  = nickname;
    pd.netid     = netid;
    pd.connected = true;
    auto res = m_db.emplace(key, std::move(pd));
    return res.first->second;
}

void XrrPeerDb::mark_disconnected(pcstr nickname)
{
    PeerPlayerData* pd = find(nickname);
    if (!pd) return;
    pd->connected     = false;
    pd->proxy_host_id = 0;
}

// ── Write-through ────────────────────────────────────────────────────────────

void XrrPeerDb::capture_player_state(pcstr nickname, u16 mask,
                                     const Fvector& pos, float yaw, float aim_yaw,
                                     float health, float radiation)
{
    PeerPlayerData* pd = find(nickname);
    if (!pd) return;

    if (mask & AI_POS)    pd->last_pos   = pos;
    if (mask & AI_YAW)    pd->last_yaw   = yaw;
    if (mask & AI_AIM)    pd->last_aim_yaw = aim_yaw;
    if (mask & AI_HEALTH) pd->health     = health;
    if (mask & PLAYER_RADIATION) pd->radiation = radiation;
}

// Patch inventory item's place/slot to match equipment state.
// If section is non-empty, mark it as slotted; if empty, mark old occupant as rucked.
static void patch_inv_place(xr_vector<PeerInventoryItem>& inv,
                            pcstr section, u8 target_slot,
                            pcstr old_section)
{
    if (old_section && old_section[0] && (!section || !section[0] || xr_strcmp(old_section, section) != 0))
    {
        for (auto& it : inv)
            if (it.section == old_section && it.place == 1 && it.slot == target_slot)
            { it.place = 3; it.slot = 0xFF; break; }
    }
    if (section && section[0])
    {
        for (auto& it : inv)
            if (it.section == section && it.place != 1)
            { it.place = 1; it.slot = target_slot; break; }
    }
}

void XrrPeerDb::capture_player_equipped(pcstr nickname,
                                        pcstr visual, pcstr armor, pcstr helmet,
                                        pcstr weapon,
                                        u8 slot, u8 addon, s8 fire_mode, u8 gl_mode,
                                        u32 money)
{
    PeerPlayerData* pd = find(nickname);
    if (!pd) return;

    if (visual && visual[0])  pd->visual         = visual;

    if (armor)
    {
        patch_inv_place(pd->inventory, armor, 7 /*OUTFIT_SLOT*/, pd->armor_section.c_str());
        pd->armor_section = armor;
    }
    if (helmet)
    {
        patch_inv_place(pd->inventory, helmet, 12 /*HELMET_SLOT*/, pd->helmet_section.c_str());
        pd->helmet_section = helmet;
    }
    // Weapon place is NOT patched here — active_item toggles on holster/draw
    // without the weapon leaving its slot. The 30s snapshot captures it correctly.
    if (weapon)               pd->weapon_section  = weapon;

    pd->active_slot = slot;
    pd->addon_state = addon;
    pd->fire_mode   = fire_mode;
    pd->gl_mode     = gl_mode;
    pd->money       = money;
    Msg("[xrRazom][PeerDb] capture_equipped nick=%s armor=%s helmet=%s weapon=%s slot=%u money=%u",
        nickname, armor ? armor : "", helmet ? helmet : "", weapon ? weapon : "", slot, money);
}

// ── Quickslots ───────────────────────────────────────────────────────────────

void XrrPeerDb::capture_quickslots(pcstr nickname, const xr_string slots[4])
{
    PeerPlayerData* pd = find(nickname);
    if (!pd) return;
    for (int i = 0; i < 4; ++i)
        pd->quick_slots[i] = slots[i];
}

// ── Inventory ────────────────────────────────────────────────────────────────

void XrrPeerDb::store_inventory(pcstr nickname, u32 money,
                                const xr_vector<PeerInventoryItem>& items)
{
    PeerPlayerData* pd = find(nickname);
    if (!pd) return;
    pd->inventory = items;
    pd->money     = money;
    Msg("[xrRazom][PeerDb] store_inventory nick=%s items=%u money=%u",
        nickname, (u32)items.size(), money);
}

void XrrPeerDb::on_item_dropped(pcstr nickname, pcstr section)
{
    PeerPlayerData* pd = find(nickname);
    if (!pd || !section || !section[0]) return;

    for (auto it = pd->inventory.begin(); it != pd->inventory.end(); ++it)
    {
        if (it->section == section)
        {
            if (it->count > 1)
                --it->count;
            else
                pd->inventory.erase(it);
            return;
        }
    }
}

void XrrPeerDb::on_item_picked_up(pcstr nickname, pcstr section, float condition)
{
    PeerPlayerData* pd = find(nickname);
    if (!pd || !section || !section[0]) return;

    PeerInventoryItem item;
    item.section      = section;
    item.count        = 1;
    item.condition    = condition;
    item.ammo_elapsed = 0;
    item.addon_state  = 0;
    pd->inventory.push_back(std::move(item));
}

void XrrPeerDb::on_trader_buy(pcstr nickname, pcstr section, float condition)
{
    on_item_picked_up(nickname, section, condition);
}

void XrrPeerDb::on_trader_sell(pcstr nickname, pcstr section)
{
    on_item_dropped(nickname, section);
}

// ── Lifecycle ────────────────────────────────────────────────────────────────

void XrrPeerDb::clear()
{
    m_db.clear();
}
