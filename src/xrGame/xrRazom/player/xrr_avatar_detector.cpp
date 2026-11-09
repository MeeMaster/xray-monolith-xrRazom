#include "stdafx.h"
#include "pch_script.h"
#include "xrr_peer_avatar.h"
#include "script_attachment_manager.h"
#include "../Include/xrRender/Kinematics.h"
#include "script_light_inline.h"

namespace
{
    // A plain script_attachment never frees its light (a Lua-attached one
    // belongs to Lua); this one owns it, so it dies with the attachment.
    class XrrLitAttachment : public script_attachment
    {
    public:
        XrrLitAttachment(pcstr name, pcstr ogf) : script_attachment(name, ogf) {}
        ~XrrLitAttachment() override
        {
            AttachmentScriptLight* light = DetachLight();
            xr_delete(light);
        }
    };

    // Read the way CFlashlight reads light_section; nullptr when it names no usable light.
    pcstr item_light_section(pcstr sec)
    {
        if (!pSettings->line_exist(sec, "light_section")) return nullptr;
        pcstr ls = pSettings->r_string(sec, "light_section");
        if (!pSettings->section_exist(ls)) return nullptr;
        if (!pSettings->line_exist(ls, "color") && !pSettings->line_exist(ls, "color_r2")) return nullptr;
        if (!pSettings->line_exist(ls, "range") && !pSettings->line_exist(ls, "range_r2")) return nullptr;
        return ls;
    }

    Fcolor item_light_color(pcstr ls)
    {
        return pSettings->r_fcolor(ls, pSettings->line_exist(ls, "color_r2") ? "color_r2" : "color");
    }

    float item_light_range(pcstr ls)
    {
        return pSettings->r_float(ls, pSettings->line_exist(ls, "range_r2") ? "range_r2" : "range");
    }

    // Only the spot casts shadows: a long beam lighting through walls reads as broken,
    // and omni shadows are costly.
    AttachmentScriptLight* make_item_light(pcstr sec)
    {
        pcstr ls = item_light_section(sec);
        if (!ls) return nullptr;

        const int type = READ_IF_EXISTS(pSettings, r_s32, ls, "type", IRender_Light::POINT);
        if (type != IRender_Light::POINT && type != IRender_Light::SPOT) return nullptr;

        AttachmentScriptLight* light = xr_new<AttachmentScriptLight>();
        light->SetColor(item_light_color(ls));
        light->SetRange(item_light_range(ls));
        if (type == IRender_Light::SPOT)
        {
            light->SetType(IRender_Light::SPOT);
            light->SetCone(deg2rad(READ_IF_EXISTS(pSettings, r_float, ls, "spot_angle", 65.f)));
            if (pSettings->line_exist(ls, "spot_texture"))
                light->SetTexture(pSettings->r_string(ls, "spot_texture"));
            light->SetShadow(true);
        }
        return light;
    }
}

void CXrrPeerAvatar::ensure_detector(pcstr section, bool lit)
{
    const xr_string new_sec = section ? section : "";

    if (new_sec == m_xrr_detector_attach_sec)
    {
        if (script_attachment* att = get_attachment("xrr_detector"))
            if (AttachmentScriptLight* light = att->GetLight())
                light->Enable(lit);
        return;
    }

    Msg("[xrRazom][detector] client=%u '%s' -> '%s'",
        (unsigned)ID(), m_xrr_detector_attach_sec.c_str(), new_sec.c_str());

    if (!m_xrr_detector_attach_sec.empty())
        remove_child("xrr_detector", true);
    m_xrr_detector_attach_sec = new_sec;

    // Binoculars' model comes through the weapon channel.
    if (new_sec.empty() || XrrDeviceTorso::classify(new_sec.c_str()) == XrrDeviceTorso::eBinoculars
        || !pSettings->line_exist(new_sec.c_str(), "visual"))
        return;

    pcstr sec = new_sec.c_str();
    pcstr ogf = pSettings->r_string(sec, "visual");
    script_attachment* att = xr_new<XrrLitAttachment>("xrr_detector", ogf);

    pcstr bone = "bip01_l_hand";
    if (pSettings->line_exist(sec, "attach_bone_name"))
        bone = pSettings->r_string(sec, "attach_bone_name");

    u16 bid = BI_NONE;
    if (IKinematics* K = smart_cast<IKinematics*>(Visual()))
    {
        bid = K->LL_BoneID(bone);
        if (bid != BI_NONE)
            att->SetParentBone(bid);
    }
    Msg("[xrRazom][detector] attach client=%u ogf=%s bone=%s(%u)",
        (unsigned)ID(), ogf, bone, (unsigned)bid);

    if (pSettings->line_exist(sec, "xrr_hand_offset_pos"))
        att->SetPosition(pSettings->r_fvector3(sec, "xrr_hand_offset_pos"));
    else if (pSettings->line_exist(sec, "attach_position_offset"))
        att->SetPosition(pSettings->r_fvector3(sec, "attach_position_offset"));

    if (pSettings->line_exist(sec, "xrr_hand_offset_rot"))
        att->SetRotation(pSettings->r_fvector3(sec, "xrr_hand_offset_rot"));
    else if (pSettings->line_exist(sec, "attach_angle_offset"))
    {
        Fvector a = pSettings->r_fvector3(sec, "attach_angle_offset");
        a.mul(180.f / PI);
        att->SetRotation(a);
    }

    if (AttachmentScriptLight* light = make_item_light(sec))
    {
        light->Enable(lit);
        att->AttachLight(light);
    }

    add_attachment("xrr_detector", att);
}

// No shadow: every observer would pay one shadowed point light per wearer.
void CXrrPeerAvatar::reconcile_worn_light()
{
    IKinematics* K = smart_cast<IKinematics*>(Visual());
    m_xrr_worn_light_bone = K ? K->LL_BoneID("bip01_l_forearm") : BI_NONE;

    const u16 want = m_xrr_gear_known ? m_xrr_want_worn_light_id : u16(-1);
    if (want == m_xrr_worn_light_item) return;

    // Not arrived yet: the item's OnItemTake reconciles again.
    CInventoryItem* item = find_inventory_item(want);
    if (want != u16(-1) && !item && !m_xrr_worn_light) return;

    Msg("[xrRazom][worn-light] client=%u item %u -> %u%s",
        (unsigned)ID(), (unsigned)m_xrr_worn_light_item, (unsigned)want, item ? "" : " (not held yet)");
    m_xrr_worn_light.destroy();
    m_xrr_worn_light_item = item ? want : u16(-1);

    pcstr ls = item ? item_light_section(item->object().cNameSect().c_str()) : nullptr;
    if (!ls) return;

    m_xrr_worn_light = ::Render->light_create();
    m_xrr_worn_light->set_type(IRender_Light::POINT);
    m_xrr_worn_light->set_shadow(false);
    m_xrr_worn_light->set_color(item_light_color(ls));
    m_xrr_worn_light->set_range(item_light_range(ls));
    m_xrr_worn_light->set_active(true);
    update_worn_light();
}

void CXrrPeerAvatar::update_worn_light()
{
    if (!m_xrr_worn_light) return;

    Fvector pos;
    IKinematics* K = smart_cast<IKinematics*>(Visual());
    if (K && m_xrr_worn_light_bone < K->LL_BoneCount())
    {
        Fmatrix M;
        M.mul_43(XFORM(), K->LL_GetTransform(m_xrr_worn_light_bone));
        pos = M.c;
    }
    else
        Center(pos);
    m_xrr_worn_light->set_position(pos);
}
