#include "stdafx.h"
#include "xrr_proxy_stalker.h"
#include "xrr_proxy_anim.h"
#include "stalker_animation_manager.h"
#include "../Include/xrRender/KinematicsAnimated.h"
#include "../Include/xrRender/Kinematics.h"
#include "script_attachment_manager.h"
#include "GameObject.h"

void CProxyStalker::play_peer_anim(pcstr motion, u8 flags, float duration_sec, pcstr item_section)
{
    IKinematicsAnimated* K = smart_cast<IKinematicsAnimated*>(Visual());
    if (!K) return;

    if (flags & 0x08)
    {
        cancel_peer_anim();
        return;
    }

    MotionID m = K->ID_Cycle_Safe(motion);
    if (!m.valid())
    {
        Msg("![xrRazom] play_peer_anim: unknown motion '%s' on proxy id=%u", motion, ID());
        return;
    }

    m_anim_flags       = flags;
    m_anim_deadline_ms = Device.dwTimeGlobal + u32(duration_sec * 1000.f);

    if (flags & 0x04)
    {
        u32 len = std::min(xr_strlen(motion), u32(63));
        std::memcpy(m_anim_name, motion, len);
        m_anim_name[len] = '\0';
    }
    else
    {
        m_anim_name[0] = '\0';
    }

    bool hand_usage = (flags & 0x01) != 0;
    animation().add_script_animation(motion, hand_usage, false);

    if (m_has_item_prop)
    {
        if (CGameObject* go = smart_cast<CGameObject*>(this))
            go->remove_child("xrr_item_prop", true);
        m_has_item_prop = false;
    }

    if (item_section && item_section[0] && pSettings->line_exist(item_section, "visual"))
    {
        pcstr ogf = pSettings->r_string(item_section, "visual");
        script_attachment* att = xr_new<script_attachment>("xrr_item_prop", ogf);

        pcstr bone = "bip01_r_hand";
        if (pSettings->line_exist(item_section, "attach_bone_name"))
            bone = pSettings->r_string(item_section, "attach_bone_name");

        if (IKinematics* K2 = smart_cast<IKinematics*>(Visual()))
        {
            u16 bid = K2->LL_BoneID(bone);
            if (bid != BI_NONE)
                att->SetParentBone(bid);
        }

        if (pSettings->line_exist(item_section, "xrr_hand_offset_pos"))
            att->SetPosition(pSettings->r_fvector3(item_section, "xrr_hand_offset_pos"));
        else if (pSettings->line_exist(item_section, "attach_position_offset"))
            att->SetPosition(pSettings->r_fvector3(item_section, "attach_position_offset"));

        if (pSettings->line_exist(item_section, "xrr_hand_offset_rot"))
            att->SetRotation(pSettings->r_fvector3(item_section, "xrr_hand_offset_rot"));
        else if (pSettings->line_exist(item_section, "attach_angle_offset"))
        {
            Fvector a = pSettings->r_fvector3(item_section, "attach_angle_offset");
            a.mul(180.f / PI);
            att->SetRotation(a);
        }

        if (CGameObject* go = smart_cast<CGameObject*>(this))
        {
            go->add_attachment("xrr_item_prop", att);
            m_has_item_prop = true;
        }
    }
}

void CProxyStalker::cancel_peer_anim()
{
    if (m_anim_deadline_ms == 0) return;

    if (m_has_item_prop)
    {
        if (CGameObject* go = smart_cast<CGameObject*>(this))
            go->remove_child("xrr_item_prop", true);
        m_has_item_prop = false;
    }

    m_anim_deadline_ms = 0;
    m_anim_flags       = 0;
    m_anim_name[0]     = '\0';
    animation().clear_script_animations();

    // The script layer reset the stalker channels; force the actor driver to
    // replay legs/torso/head from scratch so no channel resumes frozen.
    if (m_actor_anim)
        m_actor_anim->invalidate_cache();
}
