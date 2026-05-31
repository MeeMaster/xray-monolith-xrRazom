#include "stdafx.h"
#include "pch_script.h"
#include "xrr_item_snapshot.h"
#include "xrr_item_se_data.h"
#include "../core/xrr_buf.h"
#include "Inventory_item.h"
#include "WeaponAmmo.h"
#include "Weapon.h"
#include "WeaponMagazined.h"
#include "eatable_item.h"
#include "GameObject.h"
#include "ai_space.h"
#include "alife_simulator.h"
#include "inventory_upgrade_manager.h"

void XrrItemSnapshot::write(XrrWriter& w) const
{
    w.w_str(section.c_str());
    w.w_f32(condition);
    w.w_u16(ammo_count);
    w.w_u16(ammo_elapsed);
    w.w_u8(remaining_uses);
    w.w_u8(addon_state);
    const u8 upg_count = upgrades.size() < 255
        ? static_cast<u8>(upgrades.size())
        : u8(255);
    w.w_u8(upg_count);
    for (u8 i = 0; i < upg_count; ++i)
        w.w_str(upgrades[i].c_str());

    // Opaque per-item se_object blob — flag-gated so non-Lua items cost 1 byte.
    if (se_data_blob.empty())
        w.w_u8(0);
    else
    {
        w.w_u8(1);
        w.w_u16(static_cast<u16>(se_data_blob.size()));
        w.buf.insert(w.buf.end(), se_data_blob.begin(), se_data_blob.end());
    }
}

bool XrrItemSnapshot::read(XrrReader& r)
{
    XrrStrView sec = r.r_str();
    if (!r.good()) return false;
    section.assign(sec.ptr, sec.len);

    condition      = r.r_f32();
    ammo_count     = r.r_u16();
    ammo_elapsed   = r.r_u16();
    remaining_uses = r.r_u8();
    addon_state    = r.r_u8();
    const u8 upg_count = r.r_u8();
    if (!r.good()) return false;

    upgrades.clear();
    upgrades.reserve(upg_count);
    for (u8 i = 0; i < upg_count; ++i)
    {
        XrrStrView upg = r.r_str();
        if (!r.good()) return false;
        upgrades.emplace_back(upg.ptr, upg.len);
    }

    se_data_blob.clear();
    const u8 has_se_data = r.r_u8();
    if (!r.good()) return false;
    if (has_se_data)
    {
        const u16 len = r.r_u16();
        if (!r.good()) return false;
        XrrStrView raw = r.r_str_raw(len);
        if (!r.good()) return false;
        const u8* b = reinterpret_cast<const u8*>(raw.ptr);
        se_data_blob.assign(b, b + raw.len);
    }
    return true;
}

XrrItemSnapshot XrrItemSnapshot::from_item(CInventoryItem* itm)
{
    XrrItemSnapshot s;
    if (!itm) return s;

    CGameObject& go = itm->object();
    s.section   = go.cNameSect().c_str();
    s.condition = itm->GetCondition();

    if (CWeaponAmmo* ammo = smart_cast<CWeaponAmmo*>(&go))
        s.ammo_count = ammo->m_boxCurr;

    if (CWeaponMagazined* mag = smart_cast<CWeaponMagazined*>(&go))
        s.ammo_elapsed = static_cast<u16>(mag->GetAmmoElapsed());

    if (CEatableItem* eat = itm->cast_eatable_item())
        s.remaining_uses = eat->GetRemainingUses();

    if (CWeapon* wpn = smart_cast<CWeapon*>(&go))
        s.addon_state = wpn->GetAddonsState();

    const CInventoryItem::Upgrades_type& upgs = itm->upgardes();
    s.upgrades.reserve(upgs.size());
    for (size_t i = 0; i < upgs.size(); ++i)
        s.upgrades.emplace_back(upgs[i].c_str());

    // Capture the per-item Lua se_object blob (parts/PDA-info/disguise/…) now —
    // serialization needs a lua_State, which write() doesn't have. Store only
    // when there's real data (writer emits a 2-byte count==0 for none).
    {
        XrrWriter w;
        xrr_write_item_se_data(w, static_cast<u16>(go.ID()));
        const bool has_data = w.buf.size() > 2 || (w.buf.size() >= 2 && (w.buf[0] | (w.buf[1] << 8)) != 0);
        if (has_data)
            s.se_data_blob = std::move(w.buf);
    }

    return s;
}

void XrrItemSnapshot::apply_to(CInventoryItem* itm) const
{
    if (!itm) return;

    CGameObject& go = itm->object();

    if (itm->GetCondition() != condition)
        itm->SetCondition(condition);

    if (ammo_count > 0)
    {
        if (CWeaponAmmo* ammo = smart_cast<CWeaponAmmo*>(&go))
        {
            if (ammo->m_boxCurr != ammo_count)
                ammo->m_boxCurr = ammo_count;
        }
    }

    if (CWeaponMagazined* mag = smart_cast<CWeaponMagazined*>(&go))
    {
        if (static_cast<u16>(mag->GetAmmoElapsed()) != ammo_elapsed)
            mag->SetAmmoElapsed(static_cast<int>(ammo_elapsed));
    }

    if (remaining_uses > 0)
    {
        if (CEatableItem* eat = itm->cast_eatable_item())
        {
            if (eat->GetRemainingUses() != remaining_uses)
                eat->SetRemainingUses(remaining_uses);
        }
    }

    // Only re-init addons when the bitfield actually changes. Calling
    // InitAddons() unconditionally races the physics worker thread — geoms
    // for the kept item can be re-registered while ODE is iterating, leaving
    // dxGeomUserData::ph_ref_object pointing at freed memory and crashing
    // the next contact-mark callback. The vanilla engine never re-calls
    // InitAddons() outside of Weapon::Load + actual addon changes.
    if (CWeapon* wpn = smart_cast<CWeapon*>(&go))
    {
        if (wpn->GetAddonsState() != addon_state)
        {
            wpn->SetAddonsState(addon_state);
            wpn->InitAddons();
        }
    }

    if (!upgrades.empty() && ai().get_alife())
    {
        auto& umgr = ai().alife().inventory_upgrade_manager();
        for (const xr_string& upg_str : upgrades)
        {
            shared_str upg(upg_str.c_str());
            if (!itm->has_upgrade(upg))
                umgr.upgrade_install(*itm, upg, true);
        }
    }
}

void XrrItemSnapshot::apply_se_data_to_cse(u16 item_id) const
{
    if (se_data_blob.empty()) return;
    XrrReader rd(se_data_blob.data(), se_data_blob.size());
    xrr_read_item_se_data(rd, item_id);
}
