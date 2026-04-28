#include "stdafx.h"
#include "pch_script.h"
#include "../net/xrr_net_manager.h"
#include "xrr_player_lean.h"
#include "Level.h"
#include "GameObject.h"
#include "script_attachment_manager.h"
#include "../Include/xrRender/Kinematics.h"

// ── Mirror detector attachment + arm pose (peer-side) ────────────────────────
// Two independent effects both managed here:
//
//   1. MESH ATTACHMENT — script_attachment on bip01_l_hand showing the detector
//      world model.  Only created/destroyed when the section actually changes.
//
//   2. ARM POSE — bone callbacks on bip01_l_upperarm + bip01_l_forearm that
//      raise the left arm into a "holding" pose (see xrr_player_lean.cpp for
//      tunable constants).  Re-applied on EVERY call so that a visual (outfit)
//      swap — which rebuilds IKinematics and silently clears all callbacks —
//      self-heals without needing a separate retry site.
//
// RENDERING TOGGLE
//   Set XRR_DETECTOR_RENDER = true to re-enable once pose work is ready.
//   The RPC wire (PLAYER_EQUIPPED detector_sec field) and change-detection in
//   xrr_player_sync_poll_equipped remain active regardless — the section is
//   tracked in m_mirror_detector_sections even when rendering is off, so
//   enabling the flag later requires no structural changes.
static constexpr bool XRR_DETECTOR_RENDER = false;

void XrrNetManager::ensure_mirror_detector(u16 client_id, pcstr section)
{
    if (!g_pGameLevel) return;

    xr_string new_sec = section ? section : "";

    auto it = m_mirror_detector_sections.find(client_id);
    xr_string cur_sec = (it != m_mirror_detector_sections.end()) ? it->second : "";

    // Always track section state — the RPC and change-detection stay hot even
    // while rendering is disabled so enabling XRR_DETECTOR_RENDER later needs
    // no structural change.
    if (new_sec != cur_sec)
        m_mirror_detector_sections[client_id] = new_sec;

    if (!XRR_DETECTOR_RENDER) return;

    CObject* obj = Level().Objects.net_Find(client_id);
    CGameObject* proxy_go = smart_cast<CGameObject*>(obj);

    // ── Mesh attachment: only swap when section actually changes ──────────────
    if (new_sec != cur_sec)
    {
        if (!cur_sec.empty() && proxy_go)
            proxy_go->remove_child("xrr_detector", true);

        if (!new_sec.empty() && proxy_go)
        {
            if (!pSettings->line_exist(new_sec.c_str(), "visual"))
            {
                Msg("![xrRazom][Client] ensure_mirror_detector: no 'visual' key for section '%s'", new_sec.c_str());
            }
            else
            {
                pcstr ogf_path = pSettings->r_string(new_sec.c_str(), "visual");
                script_attachment* att = xr_new<script_attachment>("xrr_detector", ogf_path);

                if (IKinematics* K = smart_cast<IKinematics*>(proxy_go->Visual()))
                {
                    u16 lhand = K->LL_BoneID("bip01_l_hand");
                    if (lhand != BI_NONE)
                        att->SetParentBone(lhand);
                }

                // Per-section mesh pose (no rebuild needed — edit LTX, rejoin):
                //   xrr_hand_offset_pos = x, y, z  ; bone-space translation (metres)
                //   xrr_hand_offset_rot = H, P, B  ; heading/pitch/bank (radians)
                if (pSettings->line_exist(new_sec.c_str(), "xrr_hand_offset_pos"))
                    att->SetPosition(pSettings->r_fvector3(new_sec.c_str(), "xrr_hand_offset_pos"));
                if (pSettings->line_exist(new_sec.c_str(), "xrr_hand_offset_rot"))
                    att->SetRotation(pSettings->r_fvector3(new_sec.c_str(), "xrr_hand_offset_rot"));

                proxy_go->add_attachment("xrr_detector", att);
            }
        }
    }

    // ── Arm pose: always (re)apply ────────────────────────────────────────────
    // Called unconditionally so a visual swap (outfit change) that rebuilt
    // IKinematics and cleared callbacks is healed without a separate retry site.
    // xrr_install_detector_arm is idempotent when callbacks are already in place.
    if (!new_sec.empty())
        xrr_install_detector_arm(obj);
    else
        xrr_uninstall_detector_arm(obj);
}

void XrrNetManager::release_mirror_detector(u16 client_id)
{
    auto it = m_mirror_detector_sections.find(client_id);
    if (it == m_mirror_detector_sections.end())
        return;

    if (!it->second.empty() && g_pGameLevel)
    {
        if (CObject* obj = Level().Objects.net_Find(client_id))
        {
            if (CGameObject* go = smart_cast<CGameObject*>(obj))
                go->remove_child("xrr_detector", true);
            xrr_uninstall_detector_arm(obj);
        }
    }

    m_mirror_detector_sections.erase(it);
}
