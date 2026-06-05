#include "stdafx.h"
#include "pch_script.h"
#include "actor_defs.h"                 // mc* movement flags (ACTOR_DEFS)
using namespace ACTOR_DEFS;             // before actor_anim_defs.h (uses bare DAMAGE_FX_COUNT)
#include "actor_anim_defs.h"            // SActorMotions / SActorState / STorsoWpn / SAnimState
#include "xrr_proxy_anim.h"
#include "xrr_proxy_stalker.h"
#include "stalker_animation_manager.h"  // animation().global()/device_torso()
#include "Inventory.h"
#include "Weapon.h"
#include "WeaponKnife.h"
#include "Missile.h"
#include "artefact.h"
#include "Pda.h"
#include "../core/xrr_engine_bridge.h"
#include "ai/stalker/ai_stalker.h"
#include "../Include/xrRender/Kinematics.h"
#include "../xrEngine/motion.h"   // CMotionDef, esmSyncPart

// Engine injection point (declared in xrr_engine_bridge.h). For player-proxy
// stalkers, drive the body with the ported actor selector and report "handled"
// so CStalkerAnimationManager::update_impl skips its own body selection. Every
// other stalker (NPC mirrors, host NPCs) is left on the vanilla path.
bool xrr_proxy_drive_body_anim(CAI_Stalker* stalker)
{
    if (!stalker || !stalker->is_proxy_player())
        return false;
    static_cast<CProxyStalker*>(stalker)->drive_body_anim();
    return true;
}

// xrGame globals reused from the actor animation system (see ActorAnimation.cpp).
extern bool isActorAccelerated(u32 mstate, bool ZoomMode);
CBlend* PlayMotionByParts(IKinematicsAnimated* sa, MotionID motion_ID, BOOL bMixIn,
                          PlayCallback Callback, LPVOID CallbackParam);

// Relaxed/lowered torso overlay for animation slot N (0 = unarmed/fists, else the
// active weapon's animation_slot()): norm_torso_<N>_idle_1 / walk_1 / run_1. A
// torso bone-part clip, so it overlays the (relaxed) legs while they locomote.
// Unifies the weaponless and lowered-weapon (safe mode) poses — same naming, slot 0
// for empty hands. Returns invalid if the clip is absent (caller falls back).
static MotionID relaxed_torso_motion(IKinematicsAnimated* ka, u32 slot, STorsoWpn::eMovingState idx)
{
    pcstr act = (idx == STorsoWpn::eRun)  ? "run_1"
              : (idx == STorsoWpn::eWalk) ? "walk_1" : "idle_1";
    char nm[48];
    xr_sprintf(nm, sizeof(nm), "norm_torso_%u_%s", slot, act);
    return ka->ID_Cycle_Safe(nm);
}

// Relaxed locomotion legs (norm_walk_<dir>_1 / norm_run_<dir>_1) — the _1 siblings of
// the ready _0 gait, matching the relaxed torso. Standing-idle uses norm_idle_1
// (handled in the leg defaults). Returns invalid for non-ground-move states or if the
// clip is absent, leaving the ready _0 leg already selected.
static MotionID relaxed_legs_motion(IKinematicsAnimated* ka, u32 mstate, bool accelerated)
{
    pcstr dir = (mstate & mcFwd)     ? "fwd_1"
              : (mstate & mcBack)    ? "back_1"
              : (mstate & mcLStrafe) ? "ls_1"
              : (mstate & mcRStrafe) ? "rs_1" : nullptr;
    if (!dir) return MotionID();
    char nm[48];
    xr_sprintf(nm, sizeof(nm), "norm_%s_%s", accelerated ? "run" : "walk", dir);
    return ka->ID_Cycle_Safe(nm);
}

XrrProxyActorAnim::XrrProxyActorAnim(CProxyStalker* owner)
    : m_owner(owner)
{
}

XrrProxyActorAnim::~XrrProxyActorAnim()
{
    xr_delete(m_anims);
}

void XrrProxyActorAnim::legs_play_callback(CBlend* B)
{
    XrrProxyActorAnim* self = static_cast<XrrProxyActorAnim*>(B->CallbackParam);
    if (self) self->m_current_legs.invalidate();
}

void XrrProxyActorAnim::invalidate_cache()
{
    m_current_legs.invalidate();
    m_current_torso.invalidate();
    m_current_head.invalidate();
    m_legs_blend  = nullptr;
    m_torso_blend = nullptr;
}

void XrrProxyActorAnim::set_item_torso(MotionID m)
{
    m_item_torso = m;
    m_current_torso.invalidate();   // force the overlay to (re)play this frame
}

void XrrProxyActorAnim::clear_item_torso()
{
    if (!m_item_torso.valid()) return;
    m_item_torso.invalidate();
    m_current_torso.invalidate();   // revert torso to the weapon/idle selection
    m_torso_blend = nullptr;
}

void XrrProxyActorAnim::ensure_anims()
{
    IRenderVisual* v = m_owner->Visual();
    if (v == m_built_for) return;

    IKinematicsAnimated* ka = smart_cast<IKinematicsAnimated*>(v);
    if (!ka) { m_built_for = nullptr; return; }

    if (!m_anims)
        m_anims = xr_new<SActorMotions>();
    m_anims->Create(ka);
    m_built_for = v;
    // Fresh motion set — drop the per-channel cache so everything replays.
    m_current_legs.invalidate();
    m_current_torso.invalidate();
    m_current_head.invalidate();
    m_legs_blend = nullptr;
    m_torso_blend = nullptr;
}

void XrrProxyActorAnim::take_over_once()
{
    if (m_took_over) return;
    m_took_over = true;
    // The stalker manager's global/head/torso/legs pairs may hold blends from
    // before the proxy switched to this driver; release them so only our
    // PlayCycle / PlayMotionByParts blends drive the skeleton.
    CStalkerAnimationManager& am = m_owner->animation();
    am.global().reset();
    am.head().reset();
    am.torso().reset();
    am.legs().reset();
}

// Port of CActor::g_SetAnimation (ActorAnimation.cpp) — CLIP selection only.
// Stripped of: HUD / CurrentViewEntity / OnMovementChanged / camera-bob / DEBUG /
// weapon-drop / m_bAnimTorsoPlayed / CStepManager / IsFocused branches.
// Adaptations: IsZoomAimingMode()/W->IsZoomed() -> synced m_aim; orientation
// twist + lean keep coming from the sight bone callbacks + xrr_player_lean.
void XrrProxyActorAnim::drive()
{
    if (!m_owner->g_Alive()) return;
    ensure_anims();
    if (!m_built_for) return;
    take_over_once();

    IKinematicsAnimated* ka = smart_cast<IKinematicsAnimated*>(m_built_for);
    if (!ka) return;

    const u32 mstate = m_mstate;

    // Relaxed body posture: the proxy is not holding a ready weapon — empty hands,
    // browsing the PDA, or a weapon that's slung (strapped) or lowered (safe mode,
    // B key). Drives the straight/feet-together standing-idle legs (norm_idle_1) and
    // pairs with the relaxed-arms torso below. A detector/binoculars device pose or a
    // knife/grenade/artefact in hand keeps the weapon-ready stance.
    bool relaxed_posture;
    {
        XrrDeviceTorso& dt = m_owner->animation().device_torso();
        if (dt.is_active())
            relaxed_posture = (dt.type == XrrDeviceTorso::ePDA);
        else
        {
            CInventoryItem* ai = m_owner->inventory().ActiveItem();
            CWeapon* aw = smart_cast<CWeapon*>(ai);
            if (aw)
                relaxed_posture = aw->strapped_mode() || m_safemode;
            else
                relaxed_posture = (ai == nullptr);
        }
    }

    STorsoWpn::eMovingState moving_idx = STorsoWpn::eIdle;
    SActorState* ST = nullptr;
    if (mstate & mcCrouch)      ST = &m_anims->m_crouch;
    else if (mstate & mcClimb)  ST = &m_anims->m_climb;
    else                        ST = &m_anims->m_normal;

    const bool bAccelerated = isActorAccelerated(mstate, m_aim);
    SAnimState* AS = bAccelerated ? &ST->m_run : &ST->m_walk;
    if (mstate & mcAnyMove)
        moving_idx = bAccelerated ? STorsoWpn::eRun : STorsoWpn::eWalk;

    MotionID M_legs, M_torso, M_head;
    bool is_standing = false;

    // ── Legs ────────────────────────────────────────────────────────────────
    if (mstate & mcLanding)        M_legs = ST->landing[0];
    else if (mstate & mcLanding2)  M_legs = ST->landing[1];
    else if ((mstate & mcTurn) && !(mstate & mcClimb)) M_legs = ST->legs_turn;
    else if (mstate & mcFall)      M_legs = ST->jump_idle;
    else if (mstate & mcJump)      M_legs = ST->jump_begin;
    else if (mstate & mcFwd)       M_legs = AS->legs_fwd;
    else if (mstate & mcBack)      M_legs = AS->legs_back;
    else if (mstate & mcLStrafe)   M_legs = AS->legs_ls;
    else if (mstate & mcRStrafe)   M_legs = AS->legs_rs;
    else is_standing = true;

    if (mstate & mcSprint)
    {
        const bool jump = (mstate & (mcFall | mcLanding | mcLanding2 | mcJump)) != 0;
        SActorSprintState& sp = m_anims->m_sprint;
        if (mstate & mcFwd)          M_legs = jump ? sp.legs_jump_fwd : sp.legs_fwd;
        else if (mstate & mcLStrafe) M_legs = jump ? sp.legs_jump_ls  : sp.legs_ls;
        else if (mstate & mcRStrafe) M_legs = jump ? sp.legs_jump_rs  : sp.legs_rs;
        moving_idx = STorsoWpn::eSprint;
    }

    // Relaxed gait: while relaxed (fists / lowered or slung weapon) and walking or
    // running on flat ground in the normal stance, swap the ready _0 legs for the
    // matching relaxed _1 legs (norm_walk_fwd_1 / norm_run_*_1) so they align with the
    // relaxed torso. Standing idle uses norm_idle_1 in the leg defaults below;
    // crouch / climb / sprint / jump keep their own gait.
    if (relaxed_posture
        && !(mstate & (mcCrouch | mcClimb | mcSprint | mcJump | mcFall | mcLanding | mcLanding2 | mcTurn)))
    {
        MotionID rl = relaxed_legs_motion(ka, mstate, bAccelerated);
        if (rl) M_legs = rl;
    }

    // ── Torso ───────────────────────────────────────────────────────────────
    // Layer 0: use-item overlay (consumables) — a torso-bone-part clip that plays
    // on the torso while legs/head keep locomoting. Top priority: item use holsters
    // the weapon/device anyway. (Full-body item anims go through the script channel,
    // not here — see play_peer_anim.)
    if (m_item_torso.valid())
        M_torso = m_item_torso;

    // Climb torso rides the leg cycle.
    if (!M_torso && (mstate & mcClimb))
    {
        if (mstate & mcFwd)          M_torso = AS->legs_fwd;
        else if (mstate & mcBack)    M_torso = AS->legs_back;
        else if (mstate & mcLStrafe) M_torso = AS->legs_ls;
        else if (mstate & mcRStrafe) M_torso = AS->legs_rs;
    }

    // Layer 1: XrrDeviceTorso (detector / PDA) owns the torso when active.
    if (!M_torso)
    {
        XrrDeviceTorso& dt = m_owner->animation().device_torso();
        if (dt.is_active())
        {
            CInventoryItem* ai = m_owner->inventory().ActiveItem();
            CWeapon*  dw = smart_cast<CWeapon*>(ai);
            CMissile* dm = smart_cast<CMissile*>(ai);
            const MonsterSpace::EBodyState    body = (mstate & mcCrouch)
                ? MonsterSpace::eBodyStateCrouch : MonsterSpace::eBodyStateStand;
            const MonsterSpace::EMovementType move = is_standing
                ? MonsterSpace::eMovementTypeStand
                : (bAccelerated ? MonsterSpace::eMovementTypeRun : MonsterSpace::eMovementTypeWalk);
            const u32 slot = dw ? dw->animation_slot() : (dm ? dm->animation_slot() : 0u);
            MotionID m = dt.select(ka, body, move, MonsterSpace::eMentalStateDanger,
                                   dw, dm, m_aim, slot);
            if (m) M_torso = m;
        }
    }

    // Layer 2: active item state machine (weapon / missile / artefact / PDA).
    if (!M_torso)
    {
        CInventoryItem* _i = m_owner->inventory().ActiveItem();
        CWeapon*   W = smart_cast<CWeapon*>(_i);
        CMissile*  M = smart_cast<CMissile*>(_i);
        CArtefact* A = smart_cast<CArtefact*>(_i);
        CPda*      P = smart_cast<CPda*>(_i);

        // Weapon on the back (strapped) → relaxed, no-weapon torso (falls to
        // the no-active-item branch below, like the real actor with weapon slung).
        if (W && W->strapped_mode())
            W = nullptr;

        if (W)
        {
            VERIFY(W->animation_slot() <= _total_anim_slots_);
            STorsoWpn* TW = &ST->m_torso[W->animation_slot() - 1];
            const bool R3 = W->IsTriStateReload();

            if (smart_cast<CWeaponKnife*>(W))
            {
                switch (W->GetState())
                {
                case CWeapon::eIdle:   M_torso = TW->moving[moving_idx]; break;
                case CWeapon::eFire:
                    if (is_standing) M_torso = M_legs = M_head = TW->all_attack_0;
                    else             M_torso = TW->attack_zoom;
                    break;
                case CWeapon::eFire2:
                    if (is_standing) M_torso = M_legs = M_head = TW->all_attack_1;
                    else             M_torso = TW->fire_idle;
                    break;
                case CWeapon::eReload:  M_torso = TW->reload;  break;
                case CWeapon::eShowing: M_torso = TW->draw;    break;
                case CWeapon::eHiding:  M_torso = TW->holster; break;
                default:                M_torso = TW->moving[moving_idx]; break;
                }
            }
            else
            {
                switch (W->GetState())
                {
                // Safe mode (B key): weapon lowered, not pointing. Standing uses the
                // norm_torso_<slot>_{idle,walk,run}_1 overlay (OMF added the walk/run
                // lowered variants vanilla lacked). Crouched has no torso-overlay lowered
                // set, so it stays on the ready clip here — crouched idle is replaced by
                // the full-body cr_idle_<slot>_1 below; crouched moving keeps the ready pose.
                case CWeapon::eIdle:
                    if (m_aim)
                        M_torso = TW->zoom;
                    else if (m_safemode && moving_idx != STorsoWpn::eSprint && !(mstate & mcCrouch))
                    {
                        MotionID m = relaxed_torso_motion(ka, W->animation_slot(), moving_idx);
                        M_torso = m ? m : TW->safemode;
                    }
                    else
                        M_torso = TW->moving[moving_idx];
                    break;
                case CWeapon::eFire:  M_torso = m_aim ? TW->attack_zoom : TW->attack; break;
                case CWeapon::eFire2: M_torso = m_aim ? TW->attack_zoom : TW->attack; break;
                case CWeapon::eReload:
                    if (!R3) M_torso = TW->reload;
                    else
                    {
                        switch (W->GetReloadState())
                        {
                        case CWeapon::eSubstateReloadBegin:     M_torso = TW->reload;   break;
                        case CWeapon::eSubstateReloadInProcess: M_torso = TW->reload_1; break;
                        case CWeapon::eSubstateReloadEnd:       M_torso = TW->reload_2; break;
                        default:                                M_torso = TW->reload;   break;
                        }
                    }
                    break;
                case CWeapon::eShowing: M_torso = TW->draw;    break;
                case CWeapon::eHiding:  M_torso = TW->holster; break;
                default:                M_torso = TW->moving[moving_idx]; break;
                }
            }
            if (!M_torso)
                M_torso = ST->m_torso[4].moving[moving_idx]; // binoc/no-clip fallback
        }
        else if (M)
        {
            STorsoWpn* TW = &ST->m_torso[M->animation_slot() - 1];
            if (is_standing)
            {
                switch (M->GetState())
                {
                case CMissile::eShowing:    M_torso = TW->draw;    break;
                case CMissile::eHiding:     M_torso = TW->holster; break;
                case CMissile::eIdle:       M_torso = TW->moving[moving_idx]; break;
                case CMissile::eThrowStart: M_torso = M_legs = M_head = TW->all_attack_0; break;
                case CMissile::eReady:      M_torso = M_legs = M_head = TW->all_attack_1; break;
                case CMissile::eThrow:      M_torso = M_legs = M_head = TW->all_attack_2; break;
                case CMissile::eThrowEnd:   M_torso = M_legs = M_head = TW->all_attack_2; break;
                default:                    M_torso = TW->draw;    break;
                }
            }
            else
            {
                switch (M->GetState())
                {
                case CMissile::eShowing:    M_torso = TW->draw;       break;
                case CMissile::eHiding:     M_torso = TW->holster;    break;
                case CMissile::eIdle:       M_torso = TW->moving[moving_idx]; break;
                case CMissile::eThrowStart: M_torso = TW->attack_zoom; break;
                case CMissile::eReady:      M_torso = TW->fire_idle;   break;
                case CMissile::eThrow:      M_torso = TW->fire_end;    break;
                case CMissile::eThrowEnd:   M_torso = TW->fire_end;    break;
                default:                    M_torso = TW->draw;       break;
                }
            }
        }
        else if (A)
        {
            STorsoWpn* TW = &ST->m_torso[A->animation_slot() - 1];
            switch (A->GetState())
            {
            case CArtefact::eIdle:       M_torso = TW->moving[moving_idx]; break;
            case CArtefact::eShowing:    M_torso = TW->draw;    break;
            case CArtefact::eHiding:     M_torso = TW->holster; break;
            case CArtefact::eActivating: M_torso = TW->zoom;    break;
            default:                     M_torso = TW->moving[moving_idx];
            }
        }
        else if (P)
        {
            STorsoWpn* TW = &ST->m_torso[P->animation_slot() - 1];
            switch (P->GetState())
            {
            case CPda::eIdle:    M_torso = P->m_bZoomed ? TW->zoom
                                     : (moving_idx == STorsoWpn::eSprint ? ST->m_torso[0].moving[moving_idx]
                                                                         : ST->m_torso[4].moving[moving_idx]); break;
            case CPda::eShowing: M_torso = TW->draw;    break;
            case CPda::eHiding:  M_torso = TW->holster; break;
            default:             M_torso = ST->m_torso[4].moving[moving_idx]; break;
            }
        }
        else
        {
            // No active item (fists / slung weapon) — relaxed arms. Standing uses the
            // unarmed lowered overlay (norm_torso_0_*_1) over the relaxed legs. Crouched
            // has no torso-overlay lowered set: idle becomes the full-body cr_idle_0_1
            // below, moving falls back to the ready no-weapon set. Sprint = escape pose.
            if (moving_idx == STorsoWpn::eSprint)
                M_torso = ST->m_torso[0].moving[moving_idx];
            else if (mstate & mcCrouch)
                M_torso = ST->m_torso[4].moving[moving_idx];
            else
            {
                MotionID m = relaxed_torso_motion(ka, 0, moving_idx);
                M_torso = m ? m : ST->m_torso[4].moving[moving_idx];
            }
        }
    }

    // Crouched relaxed idle: the OMF has no crouched-moving lowered set and no crouch
    // torso-overlay — the only "safe" crouch pose is the full-body cr_idle_<slot>_1
    // (a stalker crouched-idle clip, slot 0 = fists). Drive all three channels from it
    // when standing, relaxed, and no device/use-item owns the torso; crouched movement
    // keeps the ready cr_* clips selected above. Self-correcting: if the clip wasn't
    // authored full-body, apply it as a torso overlay and let the legs use cr_idle_1.
    if (relaxed_posture && (mstate & mcCrouch) && is_standing
        && !m_item_torso.valid() && !m_owner->animation().device_torso().is_active())
    {
        u32 slot = 0;
        if (CWeapon* w = smart_cast<CWeapon*>(m_owner->inventory().ActiveItem()))
            if (!w->strapped_mode())
                slot = w->animation_slot();
        char nm[48];
        xr_sprintf(nm, sizeof(nm), "cr_idle_%u_1", slot);
        if (MotionID m = ka->ID_Cycle_Safe(nm))
        {
            CMotionDef* md = ka->LL_GetMotionDef(m);
            if (md && md->bone_or_part == u16(-1))   // BI_NONE → full-body crouched idle
                M_legs = M_torso = M_head = m;
            else
                M_torso = m;                          // torso-only: legs use cr_idle_1 default
        }
    }

    // ── Defaults ────────────────────────────────────────────────────────────
    if (!M_legs)
    {
        if ((mstate & mcCrouch) && !isActorAccelerated(mstate, m_aim))
            M_legs = ka->ID_Cycle("cr_idle_1");
        else if (relaxed_posture)
        {
            // Straight, feet together (vs norm_idle_0's ready stance: knees bent,
            // one foot forward). Standing-idle only — walk/run set M_legs above.
            MotionID m = ka->ID_Cycle_Safe("norm_idle_1");
            M_legs = m ? m : ST->legs_idle;
        }
        else
            M_legs = ST->legs_idle;
    }
    if (!M_head)
        M_head = ST->m_head_idle;
    if (!M_torso)
        M_torso = ST->m_torso_idle;

    // ── Play (diffed, like the actor) ───────────────────────────────────────
    if (m_current_torso != M_torso)
    {
        m_torso_blend = ka->PlayCycle(M_torso);
        m_current_torso = M_torso;
    }

    if (m_current_head != M_head)
    {
        if (M_head) ka->PlayCycle(M_head);
        m_current_head = M_head;
    }

    if (m_current_legs != M_legs)
    {
        float pos = 0.f;
        if ((mstate & mcAnyMove) && (m_mstate_prev & mcAnyMove) && m_legs_blend
            && !fis_zero(m_legs_blend->timeTotal))
            pos = fmod(m_legs_blend->timeCurrent, m_legs_blend->timeTotal) / m_legs_blend->timeTotal;

        m_legs_blend = PlayMotionByParts(ka, M_legs, TRUE, legs_play_callback, this);

        if (!(m_mstate_prev & mcAnyMove) && (mstate & mcAnyMove))
            pos = 0.5f;
        if (m_legs_blend)
            m_legs_blend->timeCurrent = m_legs_blend->timeTotal * pos;

        m_current_legs = M_legs;
    }

    m_mstate_prev = mstate;

    // ── Torso/legs time-sync for sync-part motions (g_SetAnimation tail) ─────
    if (!m_torso_blend || !m_legs_blend) return;
    CMotionDef* mt = ka->LL_GetMotionDef(m_current_torso);
    if (!mt || !(mt->flags & esmSyncPart)) return;
    CMotionDef* ml = ka->LL_GetMotionDef(m_current_legs);
    if (!ml || !(ml->flags & esmSyncPart)) return;
    if (!fis_zero(m_legs_blend->timeTotal))
        m_torso_blend->timeCurrent =
            m_legs_blend->timeCurrent / m_legs_blend->timeTotal * m_torso_blend->timeTotal;
}
