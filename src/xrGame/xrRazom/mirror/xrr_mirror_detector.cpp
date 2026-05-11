#include "stdafx.h"
#include "pch_script.h"
#include "xrr_mirror_registry.h"
#include "../net/xrr_net_manager.h"
#include "Level.h"
#include "GameObject.h"
#include "script_attachment_manager.h"
#include "../Include/xrRender/Kinematics.h"
#include "../Include/xrRender/KinematicsAnimated.h"
#include "ai/stalker/ai_stalker.h"
#include "stalker_animation_manager.h"

void MirrorRegistry::ensure_detector(u16 client_id, pcstr section)
{
    if (!g_pGameLevel) return;

    xr_string new_sec = section ? section : "";

    auto it = m_detector_sections.find(client_id);
    xr_string cur_sec = (it != m_detector_sections.end()) ? it->second : "";

    if (new_sec == cur_sec) return;
    m_detector_sections[client_id] = new_sec;

    CObject* obj = Level().Objects.net_Find(client_id);
    CGameObject* proxy_go = smart_cast<CGameObject*>(obj);
    CAI_Stalker* stalker = smart_cast<CAI_Stalker*>(obj);

    if (!cur_sec.empty() && proxy_go)
        proxy_go->remove_child("xrr_detector", true);

    if (!new_sec.empty() && proxy_go && pSettings->line_exist(new_sec.c_str(), "visual"))
    {
        pcstr ogf = pSettings->r_string(new_sec.c_str(), "visual");
        script_attachment* att = xr_new<script_attachment>("xrr_detector", ogf);

        pcstr sec = new_sec.c_str();

        pcstr bone = "bip01_l_hand";
        if (pSettings->line_exist(sec, "attach_bone_name"))
            bone = pSettings->r_string(sec, "attach_bone_name");

        if (IKinematics* K = smart_cast<IKinematics*>(proxy_go->Visual()))
        {
            u16 bid = K->LL_BoneID(bone);
            if (bid != BI_NONE)
                att->SetParentBone(bid);
        }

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

        proxy_go->add_attachment("xrr_detector", att);
    }

    if (stalker)
    {
        if (!new_sec.empty())
        {
            IKinematicsAnimated* KA = smart_cast<IKinematicsAnimated*>(obj->Visual());
            if (KA)
            {
                bool is_pda = (new_sec.find("pda") != xr_string::npos);
                pcstr motion_name = is_pda
                    ? "norm_torso_pda_idle_1"
                    : "norm_torso_0+detector_idle_1";
                MotionID m = KA->ID_Cycle_Safe(motion_name);
                if (m.valid())
                    stalker->animation().set_torso_override(m);
            }
        }
        else
        {
            stalker->animation().clear_torso_override();
        }
    }
}

void MirrorRegistry::release_detector(u16 client_id)
{
    auto it = m_detector_sections.find(client_id);
    if (it == m_detector_sections.end())
        return;

    if (!it->second.empty() && g_pGameLevel)
    {
        if (CObject* obj = Level().Objects.net_Find(client_id))
        {
            if (CGameObject* go = smart_cast<CGameObject*>(obj))
                go->remove_child("xrr_detector", true);
            if (CAI_Stalker* stalker = smart_cast<CAI_Stalker*>(obj))
                stalker->animation().clear_torso_override();
        }
    }

    m_detector_sections.erase(it);
}
