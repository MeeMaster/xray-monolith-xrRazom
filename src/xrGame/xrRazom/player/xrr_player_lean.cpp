#include "stdafx.h"
#include "pch_script.h"
#include "xrr_player_lean.h"
#include "CustomMonster.h"
#include "ai/stalker/ai_stalker.h"
#include "stalker_movement_manager_smart_cover.h"
#include "ai_monster_space.h"
#include "../Include/xrRender/Kinematics.h"
#include "../xrEngine/bone.h"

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
    // Apply pitch contribution only when the proxy is in danger (weapon armed),
    // so the body bends to aim. In free state pitch stays on the model XFORM.
    if (CAI_Stalker* st = smart_cast<CAI_Stalker*>(M))
    {
        if (st->movement().mental_state() == MonsterSpace::eMentalStateDanger)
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

    // Idempotent — if our callback is already installed on spine0, assume the
    // whole set is in place. Lets retry-on-PLAYER_STATE be a cheap pointer compare.
    if (K->LL_GetBoneInstance(spine0).callback() == Spin0Cb) return;

    K->LL_GetBoneInstance(spine0  ).set_callback(bctCustom, Spin0Cb,    M);
    K->LL_GetBoneInstance(spine1  ).set_callback(bctCustom, Spin1Cb,    M);
    K->LL_GetBoneInstance(shoulder).set_callback(bctCustom, ShoulderCb, M);
}
