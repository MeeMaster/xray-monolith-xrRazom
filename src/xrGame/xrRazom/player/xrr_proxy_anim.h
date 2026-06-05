#pragma once
#include "../Include/xrRender/animation_motion.h"   // MotionID (by-value cache members)

// SActorMotions is included only in the .cpp — its actor_anim_defs.h definition
// uses bare ACTOR_DEFS symbols (DAMAGE_FX_COUNT) that require `using namespace
// ACTOR_DEFS` in scope, which a header must not impose. Hold it by pointer here.
struct SActorMotions;
class CProxyStalker;
class IRenderVisual;
class CBlend;

// XrrProxyActorAnim — drives a player-proxy's body animation with a port of
// CActor::g_SetAnimation instead of the stalker movement/animation manager.
//
// Why: the stalker manager locomotes along its own heading and only knows a
// 2-bit speed tier, so strafe/back/turn render as forward and per-field
// hysteresis is needed to stop clip-reset flicker. The proxy wears the actor's
// own visual, which already carries the full g_SetAnimation clip vocabulary
// (verified 47/47 HARD clips present), so re-running the actor selector
// reproduces exactly what the real player shows — driven by the full mstate
// bitfield carried on PLAYER_STATE's AI_FLAGS slice.
//
// Scope: CLIP selection only (legs + torso + head via PlayCycle /
// PlayMotionByParts). Head/torso aim TWIST and Q/E lean keep coming from the
// existing sight-driven bone callbacks (installed in CStalkerAnimationManager::
// reload, independent of the play path) and xrr_player_lean — this module does
// not touch bones. Layered UNDER PEER_ANIM (play_script wins) and yields the
// torso channel to XrrDeviceTorso (detector/PDA).
class XrrProxyActorAnim
{
public:
    explicit XrrProxyActorAnim(CProxyStalker* owner);
    ~XrrProxyActorAnim();

    // Latest synced inputs (stashed from apply_flags on PLAYER_STATE receipt).
    void set_mstate(u32 mstate) { m_mstate = mstate; }
    void set_aim(bool aim)      { m_aim = aim; }
    // Weapon lowered (B key) — synced FLAG_SAFE bit, mirrors the actor's
    // m_bSafemode. Selects the weapon's relaxed _torso_X_idle_1 torso pose and
    // (with no ready weapon) the straight/feet-together standing-idle legs.
    void set_safemode(bool s)   { m_safemode = s; }

    // Visual swap (outfit change) rebuilds IKinematics → the cached SActorMotions
    // MotionIDs are stale. Drop them so the next drive() rebuilds.
    void invalidate_visual()    { m_built_for = nullptr; }

    // Drop the per-channel cache so the next drive() replays legs/torso/head from
    // scratch. Called when a PEER_ANIM (play_script) relinquishes the body — the
    // script layer reset the stalker channels, so our cache no longer reflects the
    // skeleton and a diffed replay would otherwise leave a channel frozen.
    void invalidate_cache();

    // Use-item torso overlay (consumables: medkit/bandage/drink/...). The motion is
    // a torso-bone-part clip, so it plays on the torso while legs/head keep
    // locomoting from mstate — unlike the full-body PEER_ANIM script channel
    // (guitar/harmonica/eat) which freezes the legs. Set by play_peer_anim for
    // torso-part motions; held until cleared (PEER_ANIM deadline → cancel_peer_anim).
    void set_item_torso(MotionID m);
    void clear_item_torso();

    // Per-frame body driver, invoked from update_impl via xrr_proxy_drive_body_anim.
    void drive();

private:
    void ensure_anims();          // lazy (re)build SActorMotions from current Visual()
    void take_over_once();        // reset the stalker pairs so no stalker blend competes

    // Mirrors CActor's legs_play_callback: invalidate the legs cache on blend end
    // so a finished one-shot (turn/jump) or loop boundary reselects next frame.
    static void legs_play_callback(CBlend* B);

    CProxyStalker* m_owner;

    SActorMotions* m_anims     { nullptr };   // heap (heavy struct); built in ensure_anims
    IRenderVisual* m_built_for { nullptr };
    bool           m_took_over { false };

    // Mirror of the actor's per-channel cache (g_SetAnimation diffs on these).
    MotionID m_current_legs;
    MotionID m_current_torso;
    MotionID m_current_head;

    // Active use-item torso overlay (invalid = none). Top-priority torso source.
    MotionID m_item_torso;
    CBlend*  m_legs_blend  { nullptr };
    CBlend*  m_torso_blend { nullptr };

    u32  m_mstate      { 0 };
    u32  m_mstate_prev { 0 };   // for the legs anyMove-transition phase seed
    bool m_aim         { false };
    bool m_safemode    { false };   // synced FLAG_SAFE — weapon lowered (B key)
};
