#include "stdafx.h"
#include "pch_script.h"
#include "xrr_player_lean.h"
#include "xrr_proxy_stalker.h"
#include "CustomMonster.h"
#include "ai/stalker/ai_stalker.h"
#include "stalker_movement_manager_smart_cover.h"
#include "ai_monster_space.h"
#include "../Include/xrRender/Kinematics.h"
#include "../xrEngine/bone.h"
#include <unordered_set>

// IDs whose spine callbacks are already attached. Hot RPC paths consult
// this before doing the smart_cast + LL_BoneID work. Invalidated by lifecycle
// hooks (mirror remove, player-dummy release) and visual-swap sites.
static std::unordered_set<u16> s_installed_ids;

// Roll (Q/E lean) factors mirror the actor's r_*_factor in ActorAnimation.cpp.
static const float r_spin0_factor    = 0.3f;
static const float r_spin1_factor    = 0.3f;
static const float r_shoulder_factor = 0.2f;

// Pitch factors for danger (weapon armed): upper body aims with the weapon,
// matching the actor's spine factors in ActorAnimation.cpp. In free mental
// state these stay 0 — only the head pitches via the existing stalker sight
// pipeline (m_head.current.pitch → head bone animation), which is what the
// user sees today.
static const float p_spin0_factor    = 0.0f;
static const float p_spin1_factor    = 0.2f;
static const float p_shoulder_factor = 0.7f;

static void _BCL XrrPlayerBoneCallback(CBoneInstance* B, float r_factor, float p_factor)
{
    CCustomMonster* M = static_cast<CCustomMonster*>(B->callback_param());
    if (!M) return;

    const float roll = angle_normalize_signed(M->NET_Last.o_torso.roll) * r_factor;

    float pitch = 0.f;
    // Apply the body pitch (aim) only when the proxy holds a ready weapon: the spine/
    // shoulder bends with the look to aim. In relaxed states (fists / lowered / slung /
    // PDA) it stays 0 — body upright, only the head pitches via the sight head bone —
    // so a steep look-down no longer wrenches the shoulder/arm. mental_state() is dead
    // here (the proxy's set_mental_state sync was removed, pinning it at Danger);
    // CProxyStalker::body_should_aim() carries the live FLAG_MENTAL_LO signal.
    if (CProxyStalker* px = smart_cast<CProxyStalker*>(M))
    {
        if (px->body_should_aim())
            pitch = angle_normalize_signed(M->NET_Last.o_torso.pitch) * p_factor;
    }

    if (fis_zero(roll) && fis_zero(pitch)) return;

    Fmatrix spin;
    spin.setXYZ(-pitch, 0.f, roll);
    Fvector c = B->mTransform.c;
    B->mTransform.mulA_43(spin);
    B->mTransform.c = c;
}

static void _BCL Spin0Cb   (CBoneInstance* B) { XrrPlayerBoneCallback(B, r_spin0_factor,    p_spin0_factor);    }
static void _BCL Spin1Cb   (CBoneInstance* B) { XrrPlayerBoneCallback(B, r_spin1_factor,    p_spin1_factor);    }
static void _BCL ShoulderCb(CBoneInstance* B) { XrrPlayerBoneCallback(B, r_shoulder_factor, p_shoulder_factor); }

void xrr_install_player_lean(CObject* proxy)
{
    if (!proxy) return;

    // Hot-path short-circuit: skip the smart_cast + LL_BoneID work when we
    // know the callbacks are already attached for this entity. Invalidated
    // by xrr_invalidate_player_lean on visual swap / destruction.
    if (s_installed_ids.count(proxy->ID())) return;

    CCustomMonster* M = smart_cast<CCustomMonster*>(proxy);
    if (!M) return;

    // Visual may not be loaded yet — host's spawn_peer_proxy returns before the
    // alife brings the proxy online, so the first install (called from
    // register_player_dummy) hits a null Visual() and silently bails. The
    // PLAYER_STATE handler retries every packet until the kinematics is ready.
    IKinematics* K = smart_cast<IKinematics*>(proxy->Visual());
    if (!K) return;

    const u16 spine0   = K->LL_BoneID("bip01_spine");
    const u16 spine1   = K->LL_BoneID("bip01_spine1");
    const u16 shoulder = K->LL_BoneID("bip01_spine2");
    if (spine0 == BI_NONE || spine1 == BI_NONE || shoulder == BI_NONE) return;

    // Safety net: even when the static set is bypassed (e.g. a missed
    // invalidate after an unexpected kinematics rebuild), the callback
    // pointer compare keeps the call idempotent.
    if (K->LL_GetBoneInstance(spine0).callback() == Spin0Cb)
    {
        s_installed_ids.insert(proxy->ID());
        return;
    }

    K->LL_GetBoneInstance(spine0  ).set_callback(bctCustom, Spin0Cb,    M);
    K->LL_GetBoneInstance(spine1  ).set_callback(bctCustom, Spin1Cb,    M);
    K->LL_GetBoneInstance(shoulder).set_callback(bctCustom, ShoulderCb, M);

    s_installed_ids.insert(proxy->ID());
}

void xrr_invalidate_player_lean(u16 id)
{
    s_installed_ids.erase(id);
}
