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

// ── Detector arm pose ─────────────────────────────────────────────────────────
// Overrides bip01_l_upperarm and bip01_l_forearm with a fixed rotation so the
// left arm appears to hold a detector instead of hanging in the combat idle.
//
// TUNING WORKFLOW
//   1. Change a constant below.
//   2. Rebuild (xrRazom DLL only — build.ps1, ~30 s).
//   3. Rejoin session → next PLAYER_EQUIPPED triggers ensure_mirror_detector
//      → xrr_install_detector_arm reinstalls callbacks with the new values.
//   4. Repeat until satisfied.
//
// COORDINATE SYSTEM  (bone-local, applied via mulA_43 = pre-multiply)
//   setXYZ(x, y, z): additive Euler in bone-local frame applied BEFORE the
//   animation's own transform.  Preserving .c keeps the bone pivot in place.
//
//   bip01_l_upperarm axes (stalker T-pose, arm pointing left):
//     +x pitches the arm forward  (arm swings toward the player's front)
//     -x pitches the arm backward
//     +y yaws  the arm upward     (arm rises toward ceiling)
//     +z rolls  the arm (twists around its length, tilts elbow in/out)
//
//   bip01_l_forearm axes (follows upperarm in T-pose):
//     +x bends  the elbow (palm approaches shoulder)
//     +y rotates forearm around its length: supinate (palm up) / pronate (palm down)
//     +z twists  sideways
//
// FIRST-PASS STARTING VALUES
//   Bump DET_ARM_X by ±0.3 until the arm reaches roughly forward.
//   Then DET_ARM_Y to raise/lower height.
//   Then DET_FORE_Y to rotate the palm so the detector screen faces the camera.

// bip01_l_upperarm — primary arm forward-raise.
// Tune these two first to get the arm into the right spatial position.
static const float DET_ARM_X  =  0.6f;  // forward pitch:  0.0=idle, ~1.0=reach forward
static const float DET_ARM_Y  =  0.3f;  // height:        positive=raise, negative=lower

// bip01_l_forearm — palm / detector orientation.
// Once the arm position looks right, adjust DET_FORE_Y to rotate the face of
// the detector toward the camera.
static const float DET_FORE_Y = -0.8f;  // forearm twist: positive=palm up, negative=palm down
static const float DET_FORE_X =  0.0f;  // elbow bend:    usually 0, positive=more bent

static void _BCL DetectorUpperarmCb(CBoneInstance* B)
{
    Fmatrix spin;
    spin.setXYZ(DET_ARM_X, DET_ARM_Y, 0.f);
    Fvector c = B->mTransform.c;
    B->mTransform.mulA_43(spin);
    B->mTransform.c = c;
}

static void _BCL DetectorForearmCb(CBoneInstance* B)
{
    Fmatrix spin;
    spin.setXYZ(DET_FORE_X, DET_FORE_Y, 0.f);
    Fvector c = B->mTransform.c;
    B->mTransform.mulA_43(spin);
    B->mTransform.c = c;
}

void xrr_install_detector_arm(CObject* proxy)
{
    if (!proxy) return;
    IKinematics* K = smart_cast<IKinematics*>(proxy->Visual());
    if (!K) return;

    const u16 upperarm = K->LL_BoneID("bip01_l_upperarm");
    const u16 forearm  = K->LL_BoneID("bip01_l_forearm");
    if (upperarm == BI_NONE || forearm == BI_NONE) return;

    // Idempotent: if our callback is already on upperarm, the whole set is live.
    // This makes retry-after-visual-swap a cheap pointer compare in the common case.
    if (K->LL_GetBoneInstance(upperarm).callback() == DetectorUpperarmCb) return;

    K->LL_GetBoneInstance(upperarm).set_callback(bctCustom, DetectorUpperarmCb, nullptr);
    K->LL_GetBoneInstance(forearm ).set_callback(bctCustom, DetectorForearmCb,  nullptr);
}

void xrr_uninstall_detector_arm(CObject* proxy)
{
    if (!proxy) return;
    IKinematics* K = smart_cast<IKinematics*>(proxy->Visual());
    if (!K) return;

    const u16 upperarm = K->LL_BoneID("bip01_l_upperarm");
    const u16 forearm  = K->LL_BoneID("bip01_l_forearm");

    // reset_callback() sets fn=null, param=null, type=bctDummy — returns bone to
    // pure animation control. Guard on BI_NONE so we never index out of range.
    if (upperarm != BI_NONE) K->LL_GetBoneInstance(upperarm).reset_callback();
    if (forearm  != BI_NONE) K->LL_GetBoneInstance(forearm ).reset_callback();
}
