#include "stdafx.h"
#include "pch_script.h"
#include "xrr_peer_avatar.h"
#include "../core/xrr_engine_bridge.h"
#include "../net/xrr_net_rpc.h"          // AiStateMask bits
#include "../net/xrr_net_manager.h"      // mirrors().ensure_weapon
#include "../ai/xrr_ai_flags.h"          // FLAG_SAFE / FLAG_AIM / FLAG_STRAPPED
#include "Weapon.h"                      // xrr_set_zoom_state (avatar zoom pose)
#include "WeaponMagazined.h"             // CWeaponMagazined: IsTriStateReload, xrr_play_reload_sound
#include "WeaponMagazinedWGrenade.h"     // SetGrenadeLauncherMode (GL mode sync)
#include "WeaponKnife.h"                 // knife melee swing edge replay
#include "WeaponBinoculars.h"            // lowered-binoc non-combat pose gate
#include "Missile.h"                     // throw / wind-up state puppet
#include "HudItem.h"                     // animation_slot for the device torso selector
#include "actor_anim_defs.h"             // STorsoWpn moving-state indices
#include "../mirror/xrr_mirror_registry.h"
#include "../Include/xrRender/Kinematics.h"          // IKinematics::LL_BoneID (strap bones)
#include "../Include/xrRender/KinematicsAnimated.h"  // play_use_anim one-shot
#include "ai_object_location.h"          // ai_location() vertex ids (grenade enqueue)
#include "Level.h"
#include "map_manager.h"
#include "xrMessages.h"
#include "actorcondition.h"
#include "Hit.h"
#include "CharacterPhysicsSupport.h"
#include "PHMovementControl.h"
#include "ai_space.h"
#include "script_engine.h"               // avatar_on_* raises
#include "script_game_object.h"          // lua_game_object() arguments of those raises
#include "../../../xrEngine/CameraBase.h"
#include "../../../xrPhysics/iPHWorld.h"   // physics_world(): CalcNumSteps / StepsNum
#include "../../../xrPhysics/PhysicsCommon.h"  // fixed_step (interp-window diagnostic)

extern float g_cl_lvInterp;  // net_cl_interpolation (Level.cpp) — adaptive-mode pin below

BOOL CXrrPeerAvatar::net_Spawn(CSE_Abstract* DC)
{
    // Structural invariant: never THE player. Stripped before CActor::net_Spawn
    // reads the flags — g_actor, Level().SetEntity and the alife graph actor
    // all test M_SPAWN_OBJECT_ASPLAYER.
    DC->s_flags.set(M_SPAWN_OBJECT_ASPLAYER, FALSE);

    if (!inherited::net_Spawn(DC))
        return FALSE;

    // CActor::net_Spawn adds the "you are here" PDA spots for every actor
    // (IsGameTypeSingle is always true here). The avatar is not this client's
    // player — peer map presence is the squad-registry/map-spot channel's job.
    Level().MapManager().RemoveMapLocation("actor_location", ID());
    Level().MapManager().RemoveMapLocation("actor_location_p", ID());

    // Kick an initial idle cycle so the avatar never renders the bind pose:
    // the remote branch of shedule_Update only calls g_SetAnimation once
    // NET.size() (first PLAYER_STATE packet), leaving a brief T-pose window
    // after spawn. Vanilla precedent: CActor::ChangeVisual runs the same
    // g_SetAnimation(mstate_real) right after a visual swap. mstate_real is 0
    // here → standing idle (relaxed empty-hand set, no active item yet).
    g_SetAnimation(mstate_real);

    return TRUE;
}

void CXrrPeerAvatar::cam_Set(EActorCameras /*style*/)
{
    // Whatever the caller asks for (CActor::net_Spawn asks eacFirstEye), the
    // avatar always runs the look-at camera: renderable_Render picks the full
    // third-person body branch only when cam_active != eacFirstEye.
    CCameraBase* old_cam = cam_Active();
    cam_active = eacLookAt;
    old_cam->OnDeactivate();
    cam_Active()->OnActivate(old_cam);
}

// ── avatar_on_* script callbacks ────────────────────────────────────────────
// The actor_on_* counterparts for a remote player's body, raised through the
// xrr_avatar_on_* globals in xrr_callbacks.script. The actor_on_* originals
// stay local-player-only: footstep is gated on ID 0 (step_manager.cpp), jump
// runs only in the local controls path, land is gated on xrr_is_player_dummy
// (Actor_Movement.cpp).

void xrr_on_avatar_footstep(CGameObject* avatar, pcstr material, float power)
{
    CActor* actor = smart_cast<CActor*>(avatar);
    if (!actor) return;
    ::luabind::functor<void> funct;
    if (ai().script_engine().functor("_G.xrr_avatar_on_footstep", funct))
        funct(avatar->lua_game_object(), material, power, actor->MovingState());
}

static void raise_avatar_jump(CXrrPeerAvatar* avatar)
{
    ::luabind::functor<void> funct;
    if (ai().script_engine().functor("_G.xrr_avatar_on_jump", funct))
        funct(avatar->lua_game_object());
}

static void raise_avatar_land(CXrrPeerAvatar* avatar, float speed)
{
    ::luabind::functor<void> funct;
    if (ai().script_engine().functor("_G.xrr_avatar_on_land", funct))
        funct(avatar->lua_game_object(), speed);
}

// ── Stage 1: PLAYER_STATE → native remote-actor pipeline ────────────────────

void CXrrPeerAvatar::apply_player_state(u16 mask,
                                        const Fvector& pos, float body_yaw,
                                        float torso_yaw, float torso_pitch, float torso_roll,
                                        float health, u32 mstate_bits, u8 flags, u8 active_slot,
                                        bool have_vel, const Fvector& vel,
                                        bool have_phys, const Fquaternion& phys_quat,
                                        const Fvector& phys_lin_vel, u32 lag_ms)
{
    // Monotonic LOCAL timestamp — same policy as the proxy path: the sender's
    // clock never enters the buffers.
    u32 ts = Level().timeServer();
    if (!NET.empty() && ts <= NET.back().dwTimeStamp)
        ts = NET.back().dwTimeStamp + 1;

    // Wire yaw conventions (xrr_player_sync.cpp sender): body_yaw = -r_model_yaw
    // and torso_yaw = the camera's raw `yaw` member —
    // both are the NEGATION of the actor-native r_model_yaw / r_torso.yaw
    // (GetWorldYaw() returns -yaw; XFORM is built with rotateY(-r_model_yaw)).
    // The proxy consumed heading-convention angles directly; the native path
    // needs r_* convention. Pitch ships in r_torso convention already
    // (GetWorldPitch() returns +pitch).
    //
    // torso_yaw is the sender's raw camera accumulator and, unlike body_yaw
    // (angle_normalize_signed'd in derive_body_yaw), never wraps — a peer
    // spinning the camera in one direction sends ever-growing values (e.g.
    // -540deg after 1.5 turns).
    // angle_lerp() (xrCore/vector.h) only corrects a single +/-2*PI wrap, so
    // once this drifts 2+ full turns from IStart.o_torso.yaw (kept bounded by
    // PH_B_CrPr's angle_normalize) the interpolation's shortest-path picks up
    // a large near-multiple-of-2*PI residual and snaps the torso through it
    // every frame. Normalize here so o_torso.yaw always stays in the same
    // bounded domain IStart uses.
    net_update N;
    N.dwTimeStamp   = ts;
    N.p_pos         = (mask & AI_POS)      ? pos          : Position();
    N.o_model       = (mask & AI_YAW)      ? -body_yaw    : r_model_yaw;
    N.o_torso.yaw   = (mask & AI_AIM)      ? angle_normalize_signed(-torso_yaw) : unaffected_r_torso.yaw;
    N.o_torso.pitch = (mask & AI_AIM)      ? torso_pitch  : unaffected_r_torso.pitch;
    N.o_torso.roll  = (mask & PLAYER_LEAN) ? torso_roll   : unaffected_r_torso.roll;
    N.mstate        = (mask & AI_FLAGS)    ? mstate_bits : mstate_real;
    N.fHealth       = GetfHealth();
    if (have_vel)
    {
        N.p_velocity = vel;
        N.p_accel    = vel;
    }

    // Mirror CActorMP::net_Import's remote-branch torso block: keep camera +
    // unaffected torso in lockstep so g_sv_Orientate and the torso-twist bone
    // callbacks read the peer's aim.
    unaffected_r_torso.yaw   = N.o_torso.yaw;
    unaffected_r_torso.pitch = N.o_torso.pitch;
    unaffected_r_torso.roll  = N.o_torso.roll;
    cam_Active()->yaw   = -N.o_torso.yaw;
    cam_Active()->pitch =  N.o_torso.pitch;

    process_packet(N);

    // Refresh NET_Last immediately. Vanilla only refreshes it inside the CrPr
    // pass (PH_B_CrPr: NET_Last = NET.back()), which arms exclusively off the
    // PLAYER_PHYS slice. The steady-state stream carries PHYS on every packet,
    // so that pass covers it — but xrr_player_sync_send_full's join-seed
    // absolute deliberately omits PHYS, and without this the avatar would hold
    // a stale NET_Last.o_model (torso tracking, legs frozen) until the first
    // steady-state packet. N is built with current-value fallbacks for absent
    // fields, so this is exactly what PH_B_CrPr would assign, up to one frame
    // earlier.
    NET_Last = N;

    // Immediate mstate so shedule_Update's g_SetAnimation selects the right
    // clips even before the first CrPr pass copies NET_Last.mstate over.
    if (mask & AI_FLAGS)
    {
        mstate_wishful = mstate_real = mstate_bits;

        // Sender-side ground contact clears mcJump|mcFall at once
        // (Actor_Movement.cpp:97); its mcLanding bits appear only above contact
        // speed 4 and last 0.1 s, too short for the 60 ms stream to sample.
        const u32 airborne     = mcJump | mcFall;
        const u32 prev_mstate  = m_xrr_wire_mstate;
        m_xrr_wire_mstate      = mstate_bits;
        const bool jumped      = (mstate_bits & mcJump) && !(prev_mstate & mcJump);
        const bool landed      = (prev_mstate & airborne) && !(mstate_bits & airborne);

        // Weapon-strapped (the actor holstered to fists while the last-held
        // weapon is strappable — resolve_avatar_weapon case 3). Drives both the
        // deactivate carve-out below and the back-sling visual further down.
        const bool want_strap = (flags & FLAG_STRAPPED) != 0;

        // Vanilla remote-actor contract (CActor::net_Import_Base:372-385): the
        // active slot rides every state update — THIS drives draw/holster/
        // switch; PLAYER_EQUIPPED's ensure_weapon only guarantees the item
        // exists in the inventory. Wire slot 0 == NO_ACTIVE_SLOT (holstered).
        // Deviation from vanilla MP: Activate() for the holster too (animated
        // hide via CInventory::Update's deactivate handshake) instead of the
        // instant SetActiveSlot pop — cosmetic; the state machine is the same.
        //
        // Strapped is the exception: the wire slot is NO_ACTIVE_SLOT (the actor
        // holstered to fists), but the strappable weapon must stay the ActiveItem
        // so it can sling on the back (strapped_mode + g_WeaponBones below) — the
        // mirror-NPC model exactly (a mirror keeps its weapon active in-slot and
        // slings via strapped_mode). PLAYER_EQUIPPED keeps the item in its last-held
        // slot (resolve_avatar_weapon case 3 sends that slot, not 0); skip the
        // deactivate so the per-tick STATE stream doesn't clobber it back to fists.
        if (!want_strap && inventory().GetActiveSlot() != u16(active_slot))
            inventory().Activate(active_slot);

        // Safemode (weapon lowered, B key) — g_SetAnimation reads m_bSafemode
        // to pick TW->safemode over the ready pose. Direct member write:
        // CActor::set_safemode reaches the global g_player_hud and fires the
        // eOnWeaponLowered/Raised Lua callbacks — local-player-only machinery.
        m_bSafemode = (flags & FLAG_SAFE) != 0;

        // Weapon-strapped posture. Bookkeeping half (m_xrr_strapped) is read by
        // the xr_meet patch's "lower your weapon" NPC-greet check via
        // xrr_weapon_strapped(). Visual half: the ANIMATED holster/draw gesture
        // (apply_strap_transition) — plays TW->holster, THEN slings via
        // strapped_mode; the g_WeaponBones override re-parents the slung weapon to
        // the LTX strap bones (bip01_spine1/2). Animate-first-then-sling matches
        // vanilla CObjectActionStrapping — a bare strapped_mode(true) teleports
        // the weapon to the back with no holster gesture.
        m_xrr_strapped = want_strap;
        apply_strap_transition(want_strap);

        // Zoom / ADS (RMB) — g_SetAnimation reads ActiveItem's IsZoomed() to
        // pick TW->zoom (and the zoomed attack pose while firing). Flag-only
        // write: OnZoomIn/OnZoomOut carry screen-DOF / NV-effector /
        // g_player_hud side effects. Engine paths (holster's OnZoomOut) may
        // clear it — the per-tick STATE stream re-asserts. The sender never
        // sets FLAG_AIM together with FLAG_SAFE (safemode wins there).
        if (CWeapon* w = smart_cast<CWeapon*>(inventory().ActiveItem()))
            w->xrr_set_zoom_state((flags & FLAG_AIM) != 0);

        // Grenade/bolt wind-up no longer rides this sampled stream — the
        // eThrowStart/eThrow edges arrive on the reliable, ordered
        // WPN_STATE_EDGE (CMissile::SwitchState relay → apply_weapon_edge),
        // so the avatar's missile machine tracks the sender's in real time
        // instead of reconstructing it from a FLAG_RELOAD repurpose.

        // Landing speed is not on the wire; m_xrr_wire_speed still holds the
        // previous packet's body speed here, i.e. the last airborne one.
        if (jumped)
            raise_avatar_jump(this);
        if (landed)
            raise_avatar_land(this, m_xrr_wire_speed);
    }

    // Owner-authoritative health; clamp above zero — death arrives exclusively
    // on the reliable PLAYER_DIED edge (apply_death), same as the proxy.
    if ((mask & AI_HEALTH) && g_Alive())
        SetfHealth(_max(health, EPS));

    if (have_phys && (mask & AI_POS))
    {
        net_update_A N_A;
        N_A.State.position          = pos;
        // Collapse previous to current on receive (PHYS_STATE_BULK invariant):
        // set_State divides (pos - prev) by fixed_step, so the ~60ms-old wire
        // prev would inflate the tangent and sink the body into terrain.
        N_A.State.previous_position = pos;
        N_A.State.linear_vel        = phys_lin_vel;
        N_A.State.angular_vel.set(0.f, 0.f, 0.f);
        N_A.State.force.set(0.f, 0.f, 0.f);
        N_A.State.torque.set(0.f, 0.f, 0.f);
        N_A.State.quaternion          = phys_quat;
        N_A.State.previous_quaternion = phys_quat;
        N_A.State.enabled             = true;
        // True peer body speed for the make_Interpolation velocity backstop.
        // NEVER use N.p_velocity for this: the wire "vel" field is
        // CActor::GetMovementSpeed() = NET_SavedAccel — the commanded control
        // ACCELERATION (~10x the speed; Calculate derives max velocity as
        // |accel|/10) kept on the wire for the Calculate drive.
        m_xrr_wire_speed = phys_lin_vel.magnitude();
        // NET_A push + m_bInterpolate + Objects4CrPr registration — from here
        // PH_B/I/A_CrPr and make_Interpolation drive position natively.
        postprocess_packet(N_A);

        // Second missing link from the same M_CL_UPDATE handler: UpdateDeltaUpd
        // is the ONLY writer of lvInterpSteps. Without this feed co-op ran with
        // lvInterpSteps == 0 — make_Interpolation's blend window (ConstTime)
        // collapsed to under one physics step and make_NetCorrectionPrediction
        // ran zero forward-lead steps, so every network correction was a
        // near-snap: invisible on LAN, visible send-rate stutter at 100 ms
        // ping. With g_cl_lvInterp at its 0.1 default the window is a fixed
        // ~100 ms.
        Level().UpdateDeltaUpd(Level().timeServer());
        // Adaptive mode (net_cl_interpolation 0) derives ONE process-wide
        // update spacing; with 2+ avatars streaming, interleaved arrivals
        // halve the measured delta and floor lvInterpSteps at 3 — quietly
        // reintroducing the near-snap this feed exists to fix. Co-op pins the
        // default fixed window instead (also neutralizes UpdateDeltaUpd's
        // huge first-call delta, which only the adaptive branch consumes);
        // >0 (fixed window) and <0 (interpolation off) behave vanilla.
        if (g_cl_lvInterp == 0.f)
            Level().SetInterpolationSteps(u32(iCeil(0.1f / fixed_step)));
        {
            static u32 s_logged_steps = u32(-1);
            const u32 steps = Level().GetInterpolationSteps();
            if (steps != s_logged_steps)
            {
                s_logged_steps = steps;
                Msg("[xrRazom][avatar-interp] lvInterpSteps=%u (fixed_step=%.0f ms, blend window ~%u ms)",
                    steps, fixed_step * 1000.f, u32((steps + 1) * fixed_step * 1000.f));
            }
        }

        // The missing link postprocess_packet does NOT provide: in vanilla MP
        // the M_CL_UPDATE handler (Level_network_messages.cpp) calls
        // SetNumCrSteps — the ONLY setter of m_bNeed_CrPr. Without it,
        // CLevel::OnFrame never runs make_NetCorrectionPrediction, PH_B/I/A_CrPr
        // never fire, and NET_Last / m_bInInterpolation starve (frozen body).
        // Floor of 1 ensures at least one ODE step even on sub-ms LAN, so the
        // ground contact clamp on Y velocity runs before m_RecalculatedState
        // capture (same floor the retired proxy-era CrPr arming used).
        u32 num_steps = physics_world()->CalcNumSteps(lag_ms);
        if (num_steps < 1) num_steps = 1;
        Level().SetNumCrSteps(num_steps);
        CrPr_SetActivated(false);
        if (physics_world()->StepsNum() >= num_steps)
            CrPr_SetActivationStep(u32(physics_world()->StepsNum()) - num_steps);
        else
            CrPr_SetActivationStep(0);
    }
    else if (mask & AI_POS)
    {
        // Phys-less packet (join-seed full state ships AI_POS without
        // PLAYER_PHYS): the spline path only runs when CrPr is fed — hard-place.
        character_physics_support()->movement()->SetPosition(pos);
        Position().set(pos);
    }
}

void CXrrPeerAvatar::UpdateCL()
{
    inherited::UpdateCL();
    // Sample the interpolation spline per render frame — shedule_Update alone
    // runs it at scheduler cadence, which reads as stepped motion.
    make_Interpolation();

    // Anchor Position()/XFORM to the physics body every render frame — the
    // retired proxy's translate_over(body_pos) tail (xrr_remote_phys_sync.cpp
    // make_interpolation), restored. Vanilla only refreshes Position() from the
    // body in g_Physics at scheduler cadence, and PH_B_CrPr captures
    // IStart.Pos = Position() BEFORE that refresh (then restores the old value,
    // Actor_Network.cpp:958/1002) — so a scheduler-stale Position() widens
    // (IEnd − IStart) by the staleness and inflates make_Interpolation's
    // SpeedVector by the same ratio (measured 2-6x at walk, hundreds of m/s on
    // catch-up gaps). Collision damage to props is ~½·μ·v², so this anchor is
    // what keeps the avatar from fracturing wooden boxes on contact. Also
    // removes the avatar's visual position lag between scheduler ticks.
    if (g_Alive())
    {
        Fvector body_pos;
        character_physics_support()->movement()->GetPosition(body_pos);
        Position().set(body_pos);
    }

    // Advance the animated holster/draw gesture (re-assert eHiding/eShowing each
    // tick, sling/idle when the window elapses). Proxy parity.
    update_strap_transition();

    // Use-item prop teardown (play_use_anim armed the deadline).
    if (m_xrr_prop_end_ms && Device.dwTimeGlobal > m_xrr_prop_end_ms)
    {
        m_xrr_prop_end_ms = 0;
        if (auto* mgr = XrrNetManager::get())
            mgr->mirrors().ensure_prop(ID(), nullptr, false);
    }

    // Use-anim release at the wire duration — the clips are looped/non-
    // stop-at-end, so the blend end callback never clears the one-shot hold
    // (see m_xrr_use_end_ms in the header).
    //
    // Released unconditionally: on an avatar this hold is the ONLY thing that
    // can raise m_bAnimTorsoPlayed. The drop anim is the sole other writer and
    // it is unreachable here — b_DropActivated is set from local keyboard input
    // alone, and CActor::shedule_Update forces f_DropPower to zero whenever it
    // is clear. Matching m_current_torso against our own motion first, as a
    // "did someone take the torso over" test, instead strands the latch for the
    // life of the avatar: anything that presets M_torso ahead of the latch-gated
    // selection (the wounded/gesture full-body override, a ladder climb) writes
    // m_current_torso, this test then fails, and every torso re-selection stays
    // gated off with the torso pinned on whatever pose was current.
    if (m_xrr_use_end_ms && Device.dwTimeGlobal > m_xrr_use_end_ms)
    {
        m_xrr_use_end_ms = 0;
        m_bAnimTorsoPlayed = FALSE;   // g_SetAnimation re-selects next pass
        m_xrr_use_motion = MotionID();
    }

    // Full-body gesture release at the wire duration — xrr_full_body_motion()
    // then returns invalid and g_SetAnimation's own per-part diffing
    // (m_current_legs/torso/head) naturally transitions back to the real
    // pose next pass; no manual cache invalidation needed (unlike the
    // retired proxy driver, these ARE the live cache).
    if (m_xrr_full_body_end_ms && Device.dwTimeGlobal > m_xrr_full_body_end_ms)
    {
        m_xrr_full_body_end_ms = 0;
        m_xrr_full_body_motion = MotionID();
    }
}

void CXrrPeerAvatar::make_Interpolation()
{
    inherited::make_Interpolation();

    // Only while a spline sample just wrote SetVelocity (the END branch
    // set_States the body with the sane predicted linear_vel instead).
    if (!m_bInInterpolation)
        return;

    // Cap = the peer's TRUE reported body speed (PHYS slice linear_vel,
    // cached in apply_player_state — NOT NET_Last.p_velocity, which carries
    // the control acceleration) + 25% headroom + a small absolute floor so
    // residual gravity/settling never counts as a "ram". With the UpdateCL
    // body anchor keeping IStart fresh, this backstop only fires on catch-up
    // teleports (join seed, blocked-body divergence).
    CPHMovementControl* mc = character_physics_support()->movement();
    Fvector v = mc->GetVelocity();
    const float vm  = v.magnitude();
    const float cap = m_xrr_wire_speed * 1.25f + 0.5f;
    if (vm > cap)
    {
        v.mul(cap / vm);
        mc->SetVelocity(v);
    }
}

void CXrrPeerAvatar::apply_weapon_state(u8 weapon_state, u8 substate)
{
    CWeapon* w = smart_cast<CWeapon*>(inventory().ActiveItem());
    if (!w) return;

    // CWeapon narrows OnStateSwitch to protected; call it through its public
    // CHudItem base (the exact path the engine's own GE_WPN_STATE_CHANGE receive
    // takes via CHudItem::OnEvent). Virtual dispatch still runs the real override.
    CHudItem* hi = static_cast<CHudItem*>(w);

    // Don't drive the active item's state while a slot switch is in flight —
    // eReload would pin the outgoing weapon and stall the hide (same wedge
    // the proxy guards against).
    if (inventory().GetActiveSlot() != inventory().GetNextActiveSlot()) return;

    if (weapon_state == CWeapon::eReload)
    {
        const u32 old = w->GetState();

        // Substate drives the third-person reload phase (g_SetAnimation reads
        // GetReloadState() → begin/process/end torso motion). Set it on every
        // delta, before any OnStateSwitch, matching vanilla's m_sub_state-then-
        // SwitchState order.
        w->SetReloadState(substate);

        // Fire the reload side effects only on the transition INTO reload —
        // substate deltas and heartbeat re-sends re-enter here with old==eReload
        // and must not re-trigger the sound/anim.
        if (old != CWeapon::eReload)
        {
            CWeaponMagazined* wm = smart_cast<CWeaponMagazined*>(w);
            if (wm && wm->IsTriStateReload())
            {
                // Tri-state shotgun: CWeaponShotgun::OnStateSwitch is an ammo-state
                // machine (branches on m_magazine.size()/HaveCartridgeInInventory,
                // which the avatar weapon doesn't faithfully carry) whose
                // switch2_AddCartgidge fires a LOCAL-player eWeaponNoAmmoAvailable
                // callback per shell, and its audio is per-substate (sndOpen/
                // sndAddCartridge/sndClose), not the magazine sndReload. OnStateSwitch
                // does not subsume the shim here — keep the raw-state puppet + one
                // positional reload sound. The body reload phase is synced via
                // SetReloadState above (rule 2: don't force parity that isn't there).
                wm->xrr_play_reload_sound();
                w->SetState(CWeapon::eReload);
            }
            else
            {
                // Magazine weapon: hand the transition to vanilla's own machinery.
                // CWeaponMagazined::OnStateSwitch → switch2_Reload plays the reload
                // sound (PlayReloadSound, positional, once) + reload anim trigger +
                // SetPending — exactly the side effects the hand-rolled shim
                // reproduced. The safemode tail it now reaches is
                // ParentIsLocalActor-gated in Weapon.cpp so it can't clear the
                // observer's safemode.
                hi->OnStateSwitch(CWeapon::eReload, old);
            }

            // NPC-mirror parity (apply_firing_state's reload-edge top-up): the
            // avatar never runs the owner's ammo economy, so force the magazine
            // full on the reload edge. Load-bearing for launcher classes
            // (RPG7/RG6/SSRS/underbarrel overrides): RefillMagazineForMirror
            // also re-spawns the fake rocket, whose GE_OWNERSHIP_TAKE attach is
            // ASYNC — fire_mirror_shells' same-tick refill spawns a rocket the
            // immediate FireStart can't see (getRocketCount()==0 → the shot is
            // silently skipped: the M79 fired-every-other-grenade bug), and the
            // magazine path's autonomous ReloadMagazine only refills when the
            // avatar's mirrored inventory happens to carry matching ammo (the
            // RPG-7 empty-tube-after-reload bug). Refilling HERE, seconds before
            // the next ACTOR_SHOTS, closes both. With the mag already full, the
            // magazine path's anim-end ReloadMagazine no-ops (same ammo type →
            // no unload, full mag → no top-up loop) instead of consuming
            // mirrored inventory ammo.
            if (auto* mgr = XrrNetManager::get())
                mgr->mirrors().refill_weapon(this, /*force=*/true);
        }
    }
    else if (w->GetState() == CWeapon::eReload)
    {
        // Sender left the reload — route the release through OnStateSwitch(eIdle) so
        // switch2_Idle clears the pending flag the magazine begin-edge set. eIdle
        // skips the safemode tail (GetState()!=eIdle is false) and the m_pendingShot
        // autofire is H_Parent()==Actor()-gated, so no local-player side effects.
        // Only from eReload: an ACTOR_SHOTS replay may already own eFire this tick.
        hi->OnStateSwitch(CWeapon::eIdle, CWeapon::eReload);
    }
}

void CXrrPeerAvatar::apply_weapon_edge(u8 weapon_state, u8 substate, u8 aux)
{
    // Don't drive state while a slot switch is in flight — the incoming item
    // must finish showing first (same wedge guard apply_weapon_state applies).
    if (inventory().GetActiveSlot() != inventory().GetNextActiveSlot()) return;

    // Grenade/bolt throw edge (CMissile::SwitchState relay). Branch on the
    // sentinel BEFORE any state compare: CMissile and CWeapon extend the same
    // base enum, so eThrowStart/eThrow collide numerically with eFire/eReload —
    // a missile edge landing while a weapon is (still) in hand must be dropped,
    // never puppet a reload. Replay through the avatar missile's own native
    // machine, the same OnStateSwitch receive path vanilla's GE_WPN_STATE_CHANGE
    // takes: eThrowStart plays the wind-up (OnAnimationEnd advances to the
    // eReady hold on its own, tracking the sender's timeline), eThrow plays the
    // swing from its start. The projectile still spawns exclusively from
    // PLAYER_GRENADE_THROW — drive_throw_pose degrades to a fallback that
    // no-ops when this edge already runs the swing.
    if (substate == XRR_WSE_SUB_MISSILE)
    {
        CMissile* mis = smart_cast<CMissile*>(inventory().ActiveItem());
        if (!mis) return;   // equip not applied yet — GRENADE_THROW fallback covers
        const u32 cur = mis->GetState();
        if (weapon_state == CMissile::eThrowStart)
        {
            // Normalize a stale post-throw tail (eShowing/eThrowEnd) so the
            // wind-up starts clean — the same reset the retired FLAG_RELOAD
            // rising edge applied.
            if (cur != CMissile::eIdle)
                mis->OnStateSwitch(CMissile::eIdle, cur);
            mis->OnStateSwitch(CMissile::eThrowStart, CMissile::eIdle);
        }
        else if (weapon_state == CMissile::eThrow && cur != CMissile::eThrow)
        {
            // From eReady (charged release) or eThrowStart (quick throw whose
            // wind-up is still finishing under jitter) — vanilla's own
            // eReady→eThrow order; State(eThrow) restarts the anim regardless.
            mis->OnStateSwitch(CMissile::eThrow, cur);
        }
        return;
    }

    CWeapon* w = smart_cast<CWeapon*>(inventory().ActiveItem());
    if (!w) return;

    switch (weapon_state)
    {
    case CWeapon::eReload:
    case CWeapon::eIdle:
        // Reuse the landed reload / leave-reload machinery verbatim (tri-state
        // shotgun shim vs magazine OnStateSwitch, begin-edge sound). Only the
        // trigger moved here from the AI_WEAPON_STATE tick.
        apply_weapon_state(weapon_state, substate);
        break;

    case CWeapon::eSwitch:
        // GL toggle, carried as an ABSOLUTE: aux = the sender's POST-flip
        // m_bGrenadeMode (the sender relays from OnStateSwitch's SwitchMode()
        // success branch, so an edge exists iff the sender actually flipped).
        // Prefer vanilla's own entry — OnStateSwitch → SwitchMode →
        // PerformSwitchGL + positional sndSwitch + switch anim — but SwitchMode's
        // idle-gate (eIdle && !IsPending) silently drops the flip when the avatar
        // is mid fire-replay / reload-puppet; in that case fall back to the
        // silent SetGrenadeLauncherMode absolute (the same call apply_equipped
        // uses) so the barrel mode NEVER stays inverted until the next equip —
        // the pre-proto-38 failure ("avatar fires the rifle barrel instead of
        // the GL"). Idempotent: an already-converged edge no-ops. No-op cast
        // for a non-GL weapon.
        if (auto* glw = smart_cast<CWeaponMagazinedWGrenade*>(w))
        {
            const bool want = (aux != 0);
            if (glw->GetGrenadeLauncherMode() == want) break;
            if (w->GetState() == CWeapon::eIdle && !w->IsPending())
                static_cast<CHudItem*>(w)->OnStateSwitch(CWeapon::eSwitch, w->GetState());
            if (glw->GetGrenadeLauncherMode() != want)
                glw->SetGrenadeLauncherMode(want);
        }
        break;

    case CWeapon::eBore:
        // Idle fidget: CHudItem::OnStateSwitch(eBore) plays anm_bore via the
        // non-HUD motion path (sndBore is HUD-gated → silent off-HUD) and
        // auto-advances to idle on OnAnimationEnd. Free once the channel exists.
        static_cast<CHudItem*>(w)->OnStateSwitch(CWeapon::eBore, w->GetState());
        break;

    case CWeapon::eFire:
    case CWeapon::eFire2:
        // Knife melee swing (eFire = light, eFire2 = heavy) — the only weapon
        // whose fire edges relay (sender allowlist in CWeapon::SwitchState);
        // ranged fire stays on the per-shell ACTOR_SHOTS replay, which a knife
        // never feeds (no OnShot). Drive the knife's native machine:
        // switch2_Attacking plays anm_attack/anm_attack2 through the non-HUD
        // motion path, g_SetAnimation reads GetState() → the all_attack_0/1
        // body clips, and OnAnimationEnd returns to eIdle on its own (both
        // sides measure the same HUD motion length — the missile-throw model).
        // The mark-driven KnifeStrike is damage-less here: SendHitAllowed is
        // false for a CActor that isn't CurrentControlEntity, so MakeShot is
        // swing sound + visual only; the real hit rides the hit-relay channel
        // (exactly the ACTOR_SHOTS bullet model). Normalize a still-running
        // previous swing first so switch2_Attacking's pending gate can't
        // swallow a back-to-back stab arriving under jitter compression.
        if (smart_cast<CWeaponKnife*>(w))
        {
            CHudItem* hi = static_cast<CHudItem*>(w);
            const u32 cur = w->GetState();
            if (cur == CWeapon::eFire || cur == CWeapon::eFire2)
                hi->OnStateSwitch(CWeapon::eIdle, cur);
            hi->OnStateSwitch(weapon_state, w->GetState());
        }
        break;
    }
}

void CXrrPeerAvatar::apply_equipped(pcstr visual, pcstr weapon, u8 active_slot, u8 addon_state,
                                    u8 fire_mode, u8 gl_mode, pcstr detector,
                                    pcstr torch_sec, u8 torch_on, u16 weapon_item_id,
                                    u16 outfit_item_id, u16 helmet_item_id)
{
    // Visual: full-body swap — the vanilla remote-player way (xrMPE's
    // ApplySkinModel is the same call; it re-kicks g_SetAnimation internally).
    // The wire visual is the only source: CCustomOutfit::ApplySkinModel skips
    // avatars, so slotting the outfit below never swaps the model.
    if (visual && visual[0] && xr_strcmp(cNameVisual().c_str(), visual) != 0)
        ChangeVisual(visual);

    m_xrr_gear_known     = true;
    m_xrr_want_outfit_id = outfit_item_id;
    m_xrr_want_helmet_id = helmet_item_id;
    reconcile_worn_gear();

    // Weapon: the class-agnostic mirror weapon channel spawns or re-activates
    // the item in this avatar's inventory and applies the addon state.
    if (auto* mgr = XrrNetManager::get())
        mgr->mirrors().ensure_weapon(ID(), active_slot, weapon ? weapon : "", addon_state,
                                     weapon_item_id);

    // Detector / binoculars / PDA-in-hand section. ensure_detector's
    // mesh-attach half (script_attachment on bip01_l_hand, offsets from
    // mod_system_xrr_attachments.ltx) is class-agnostic — CGameObject renders
    // attachments in renderable_Render; its stalker XrrDeviceTorso half no-ops
    // on actors. The join-time deferred drain already routed this to avatars;
    // this is the live-channel counterpart.
    if (auto* mgr = XrrNetManager::get())
        mgr->mirrors().ensure_detector(ID(), detector ? detector : "");

    note_detector_section(detector);

    // Head torch: same ensure_torch the proxy's apply_equipped drove and the
    // deferred join drain already calls for dummies. Its Slot(TORCH_SLOT) →
    // enable(true) → Switch chain is the vanilla MP remote-actor receive path
    // (CTorch::net_Import + slot routing) driven by hand — can_be_attached()'s
    // actor branch requires the Slot placement to precede the attach, which
    // xrr_apply_mirror_torch's ordering already satisfies.
    if (auto* mgr = XrrNetManager::get())
        mgr->mirrors().ensure_torch(ID(), torch_sec ? torch_sec : "", torch_on != 0);

    // Fire mode + underbarrel GL mode on the active weapon (proxy parity).
    // Mid slot-switch the ActiveItem may still be the outgoing weapon — the
    // sender re-ships PLAYER_EQUIPPED on any mode change, so this converges.
    // GL mode is what makes the ACTOR_SHOTS replay's Action(kWPN_FIRE) resolve
    // to a real local LaunchGrenade instead of the rifle barrel
    // (PerformSwitchGL also attaches the underbarrel rocket).
    if (CWeaponMagazined* w = smart_cast<CWeaponMagazined*>(inventory().ActiveItem()))
    {
        w->SetFireMode(static_cast<int>(fire_mode));
        if (auto* glw = smart_cast<CWeaponMagazinedWGrenade*>(w))
        {
            // GL mode as a SILENT idempotent absolute (SetGrenadeLauncherMode →
            // PerformSwitchGL, guarded internally on mode != m_bGrenadeMode). This
            // is the join-seed value (late join in GL mode) and a reconcile
            // backstop for any live eSwitch edge SwitchMode's idle-gate dropped on
            // a busy avatar weapon. LIVE GL toggles now ride the reliable
            // WPN_STATE_EDGE (eSwitch → OnStateSwitch → SwitchMode → flip +
            // positional sndSwitch); poll_equipped no longer resends PLAYER_EQUIPPED
            // on a pure toggle, so this fires only at join / on other equip changes,
            // where it's a no-op when the edge already converged. The audible flip
            // feedback moved to the edge, so this apply stays silent — a delayed
            // reconcile "clunk" would be worse than a silent correction.
            glw->SetGrenadeLauncherMode(gl_mode != 0);
        }
    }
}

void CXrrPeerAvatar::OnItemTake(CInventoryItem* inventory_item)
{
    inherited::OnItemTake(inventory_item);
    reconcile_worn_gear();
}

void CXrrPeerAvatar::reconcile_worn_gear()
{
    if (!m_xrr_gear_known) return;
    // Outfit first: slotting it rucks a helmet the outfit does not allow.
    reconcile_worn_slot(OUTFIT_SLOT, m_xrr_want_outfit_id);
    reconcile_worn_slot(HELMET_SLOT, m_xrr_want_helmet_id);
}

void CXrrPeerAvatar::reconcile_worn_slot(u16 slot, u16 want_id)
{
    PIItem current = inventory().ItemFromSlot(slot);
    if ((current ? current->object().ID() : u16(-1)) == want_id) return;

    PIItem wanted = nullptr;
    if (want_id != u16(-1))
    {
        for (PIItem item : inventory().m_all)
        {
            if (item && item->object().ID() == want_id)
            {
                wanted = item;
                break;
            }
        }
        if (!wanted) return;   // not arrived yet — OnItemTake retries when it does
    }

    // A strict Slot() overwrites m_slots without moving the occupant
    // (Inventory.cpp:381), which would leave it in no container at all.
    if (current)
        inventory().Ruck(current);
    if (wanted)
        inventory().Slot(slot, wanted, /*bNotActivate*/true, /*strict_placement*/true);
}

void CXrrPeerAvatar::note_detector_section(pcstr detector)
{
    xr_string new_sec = detector ? detector : "";
    if (new_sec == m_xrr_detector_sec) return;
    m_xrr_detector_sec = new_sec;

    IKinematicsAnimated* ka = smart_cast<IKinematicsAnimated*>(Visual());
    if (!ka) { m_xrr_device_torso.reset(); return; }

    // Same section→type mapping as ensure_detector's stalker half. Binoculars
    // are a real CWeapon on the avatar's weapon channel — the native
    // binocular pose (m_torso slot + zoom via FLAG_AIM) already covers them,
    // so they deactivate the device torso like an empty section does.
    if (new_sec.empty() || new_sec.find("binoc") != xr_string::npos)
    {
        m_xrr_device_torso.deactivate(ka);   // plays the holster phase, then eNone
        return;
    }

    XrrDeviceTorso::EType t = (new_sec.find("pda") != xr_string::npos)
        ? XrrDeviceTorso::ePDA : XrrDeviceTorso::eDetector;
    m_xrr_device_torso.activate(t, ka);
}

MotionID CXrrPeerAvatar::xrr_device_torso_motion(u32 mstate_rl, u32 moving_idx)
{
    if (!m_xrr_device_torso.is_active()) return MotionID();

    IKinematicsAnimated* ka = smart_cast<IKinematicsAnimated*>(Visual());
    if (!ka) return MotionID();

    // Map native actor state onto the selector's stalker-shaped inputs — the
    // same values the sender's derive_player_flags/proxy pipeline produced:
    // armed & not lowered ⇔ Danger, weapon IsZoomed ⇔ the proxy's Aim1 zoom.
    CWeapon*  w  = smart_cast<CWeapon*>(inventory().ActiveItem());
    CMissile* ms = smart_cast<CMissile*>(inventory().ActiveItem());

    using namespace MonsterSpace;
    EBodyState body = (mstate_rl & mcCrouch) ? eBodyStateCrouch : eBodyStateStand;
    EMovementType move =
          (moving_idx == u32(STorsoWpn::eIdle)) ? eMovementTypeStand
        : (moving_idx == u32(STorsoWpn::eWalk)) ? eMovementTypeWalk
                                                : eMovementTypeRun;
    EMentalState mental = ((w || ms) && !m_bSafemode) ? eMentalStateDanger
                                                      : eMentalStateFree;
    const bool zoomed = w && w->IsZoomed();

    u32 anim_slot = 0;   // 0 = empty hands, same as the stalker driver's object_slot()
    if (CHudItem* hi = smart_cast<CHudItem*>(inventory().ActiveItem()))
        anim_slot = hi->animation_slot();

    return m_xrr_device_torso.select(ka, body, move, mental, w, ms, zoomed, anim_slot);
}

bool CXrrPeerAvatar::xrr_torso_pitch_active()
{
    // Same "danger" criterion as xrr_device_torso_motion's eMentalState pick
    // — weaponless or safemode (lowered) peers keep a neutral spine/shoulder
    // regardless of camera pitch, matching the retired stalker proxy. A slung
    // (strapped) weapon stays the ActiveItem so it renders on the back, but the
    // peer isn't aiming — treat it as weaponless (neutral spine), matching the
    // empty-hand pose g_SetAnimation now selects for strapped.
    CInventoryItem* active = inventory().ActiveItem();
    CWeapon*        w      = smart_cast<CWeapon*>(active);
    if (w && w->strapped_mode())
        return false;
    // Lowered binoculars pose as non-combat (relaxed legs + lowered slot-13
    // torso — g_SetAnimation's xrr_binoc_lowered gate): keep the spine neutral
    // like PDA/weaponless. Zoomed glassing re-enables the pitch bend.
    if (w && !w->IsZoomed() && smart_cast<CWeaponBinoculars*>(w))
        return false;
    return (w || smart_cast<CMissile*>(active)) && !m_bSafemode;
}

void CXrrPeerAvatar::g_WeaponBones(int& L, int& R1, int& R2)
{
    // Vanilla CActor::g_WeaponBones returns the fixed hand bones with no strap
    // branch. Add the CAI_Stalker → CObjectHandler::weapon_bones back-sling: when
    // the active weapon is strapped (set from FLAG_STRAPPED in apply_player_state),
    // return the weapon's LTX strap bones so its render transform re-parents to the
    // back — same mapping CObjectHandler uses (b0/b1 → R1/R2, b2 == b1 → L).
    CWeapon* w = smart_cast<CWeapon*>(inventory().ActiveItem());
    if (w && w->strapped_mode())
    {
        if (IKinematics* K = smart_cast<IKinematics*>(Visual()))
        {
            // Cache the resolved bone IDs per weapon (LL_BoneID is a string
            // lookup; this runs every render frame) — the mutable m_strap_*
            // cache in CObjectHandler (object_handler.h:38-40), ported.
            if (w->ID() != m_xrr_strap_object_id)
            {
                m_xrr_strap_bone0     = K->LL_BoneID(w->strap_bone0());
                m_xrr_strap_bone1     = K->LL_BoneID(w->strap_bone1());
                m_xrr_strap_object_id = w->ID();
            }

            // CObjectHandler assumes stalker skeletons always carry the strap
            // bone (no fallback — it THROW3s / attaches to BI_NONE otherwise).
            // The avatar's outfit-driven OMF skeleton normally has them
            // (bip01_spine1/2 — CActor itself binds those, Actor_Network.cpp:889),
            // but a custom rig might not: fall back to the hand bones rather than
            // parent the weapon to BI_NONE.
            if (m_xrr_strap_bone0 != BI_NONE && m_xrr_strap_bone1 != BI_NONE)
            {
                R1 = m_xrr_strap_bone0;
                R2 = m_xrr_strap_bone1;
                L  = m_xrr_strap_bone1;   // CObjectHandler::weapon_bones: b2 = b1
                return;
            }
        }
    }

    // Not strapped (or strap bone missing) → vanilla hand-bone path.
    inherited::g_WeaponBones(L, R1, R2);
}

void CXrrPeerAvatar::g_fireParams(const CHudItem* /*pHudItem*/, Fvector& P, Fvector& D)
{
    // CActor::g_fireParams fills P/D from g_player_hud / HUD().GetPick() — the
    // LOCAL player's first-person pick globals. On a remote avatar body that
    // made every replayed ACTOR_SHOTS shell FireTrace from the OBSERVER's own
    // camera ray. Use the held weapon's world-space fire bone instead
    // (UpdateFireDependencies' 3rd-person branch — the same origin the muzzle
    // flash/sound already use, and what CAI_Stalker::g_fireParams gives mirror
    // NPCs). The body tracks the sender's synced torso yaw/pitch, so the
    // barrel direction follows the real aim; bullets are visual-only anyway
    // (SendHitAllowed strips their damage).
    if (CWeapon* w = smart_cast<CWeapon*>(inventory().ActiveItem()))
    {
        P = w->get_LastFP();
        D = w->get_LastFD();
        if (!fis_zero(D.square_magnitude()))
            return;
    }
    // Defensive fallback (replay raced a slot switch): body transform.
    P = Position();
    D = Direction();
}

// ── Strapped-weapon holster/draw gesture ─────────────────────────────────────
// Vanilla CObjectActionStrapping animates first, then slings (sets strapped at
// the torso anim's end). Mirror that: on the FLAG_STRAPPED edge drive the
// weapon's GetState (raw SetState — keeps the weapon in hand/visible, only
// signals g_SetAnimation's torso selector to play TW->holster / TW->draw), then
// flip strapped_mode once the gesture window elapses. Window length is a fixed
// approximation of the clip.
static const u32 XRR_STRAP_HOLSTER_MS = 700;  // hand → (holster gesture) → back
static const u32 XRR_STRAP_DRAW_MS    = 600;  // back → (draw gesture) → hand

void CXrrPeerAvatar::apply_strap_transition(bool want_strapped)
{
    CWeapon* w = smart_cast<CWeapon*>(inventory().ActiveItem());
    if (!w)
    {
        m_strap_anim_kind = 0;
        return;
    }

    // Mid slot-switch: the active item is the OUTGOING weapon (hiding). Starting a
    // holster/draw gesture on it would re-pin it and stall the switch — defer. The
    // strap state is re-evaluated against the settled weapon on the next
    // PLAYER_STATE (this = the swap double-draw fix).
    if (inventory().GetActiveSlot() != inventory().GetNextActiveSlot())
        return;

    // Non-strappable weapon: never sling (would THROW3 in weapon_bones). Keep in hand.
    if (want_strapped && !w->can_be_strapped())
    {
        if (w->strapped_mode()) w->strapped_mode(false);
        m_strap_anim_kind = 0;
        return;
    }

    const bool is_strapped = w->strapped_mode();

    if (want_strapped && !is_strapped && m_strap_anim_kind != 1)
    {
        // Begin holstering: weapon stays in hand (strapped_mode still false), the
        // torso plays TW->holster. Slung to the back when the window elapses.
        w->SetState(CWeapon::eHiding);
        m_strap_anim_kind     = 1;
        m_strap_anim_until_ms = Device.dwTimeGlobal + XRR_STRAP_HOLSTER_MS;
    }
    else if (!want_strapped && (is_strapped || m_strap_anim_kind == 1))
    {
        if (is_strapped)
        {
            // Begin drawing: weapon back to hand bones now, torso plays TW->draw.
            w->strapped_mode(false);
            w->SetState(CWeapon::eShowing);
            m_strap_anim_kind     = 2;
            m_strap_anim_until_ms = Device.dwTimeGlobal + XRR_STRAP_DRAW_MS;
        }
        else
        {
            // Holster cancelled before it slung — drop straight back to idle.
            if (w->GetState() == CWeapon::eHiding) w->SetState(CWeapon::eIdle);
            m_strap_anim_kind = 0;
        }
    }
}

void CXrrPeerAvatar::update_strap_transition()
{
    if (m_strap_anim_kind == 0) return;

    CWeapon* w = smart_cast<CWeapon*>(inventory().ActiveItem());
    if (!w)
    {
        m_strap_anim_kind = 0;
        return;
    }

    // A real slot switch (Activate to a different slot) is in flight: the engine
    // owns hide-then-show of the outgoing weapon. Stand down — release the gesture
    // state to eIdle ONCE so the switch can proceed, then cancel (kind=0 →
    // subsequent ticks early-return, never re-pinning it). Re-asserting
    // eShowing/eHiding here every tick is exactly what wedges the switch (the
    // "stuck weapon" / double-draw). Strap is re-driven from FLAG_STRAPPED once
    // the switch settles.
    if (inventory().GetActiveSlot() != inventory().GetNextActiveSlot())
    {
        if (w->GetState() == CWeapon::eHiding || w->GetState() == CWeapon::eShowing)
            w->SetState(CWeapon::eIdle);
        m_strap_anim_kind = 0;
        return;
    }

    if (Device.dwTimeGlobal >= m_strap_anim_until_ms)
    {
        if (m_strap_anim_kind == 1)
            w->strapped_mode(true);   // gesture done → sling on the back
        w->SetState(CWeapon::eIdle);  // release the gesture state
        m_strap_anim_kind = 0;
        return;
    }

    // Re-assert the gesture state each tick so the torso keeps playing holster/
    // draw (raw SetState doesn't run the weapon's own machine, but its UpdateCL
    // may reset the state).
    const u32 desired = (m_strap_anim_kind == 1) ? u32(CWeapon::eHiding) : u32(CWeapon::eShowing);
    if (w->GetState() != desired)
        w->SetState(desired);
}

void CXrrPeerAvatar::apply_grenade_throw(pcstr section, u32 host_grenade_id,
                                         const Fvector& origin, const Fvector& velocity)
{
    auto* mgr = XrrNetManager::get();
    if (!mgr) return;

    PendingPeerGrenade e;
    e.section         = section;
    e.pos             = origin;
    e.vel             = velocity;
    e.lvid            = ai_location().level_vertex_id();
    e.gvid            = ai_location().game_vertex_id();
    e.entity_id       = 0;
    e.initiator_id    = ID();
    e.host_grenade_id = host_grenade_id;
    e.deadline_ms     = 0;
    mgr->mirrors().enqueue_grenade(std::move(e));

    drive_throw_pose(section);
}

void CXrrPeerAvatar::drive_throw_pose(pcstr section)
{
    // FALLBACK swing for the PLAYER_GRENADE_THROW projectile spawn. Live throws
    // animate via the WPN_STATE_EDGE missile relay (apply_weapon_edge):
    // eThrowStart/eThrow arrive when the sender's machine entered them, so by
    // the time the spawn message lands (sent at the release motion-mark,
    // mid-swing, same ordered reliable lane) the avatar's missile is normally
    // already in eThrow — restarting the anim here is what used to chop it.
    // State() plays the throw sound + arms the NPC motion_length timer;
    // OnAnimationEnd advances eThrow → eThrowEnd → eShowing → eIdle on its own,
    // and g_SetAnimation renders the swing from GetState() (all_attack_2
    // standing / fire_end moving). The eThrow motion mark still calls Throw(),
    // but CMissile::Throw and CBolt::Throw early-out for mirror-registry
    // members (dummies included) — the flying projectile is the
    // PendingPeerGrenade spawn, never a second local launch.
    if (inventory().GetActiveSlot() != inventory().GetNextActiveSlot()) return;

    CMissile* mis = smart_cast<CMissile*>(inventory().ActiveItem());
    if (!mis) return;
    pcstr held_sec = mis->cNameSect().c_str();
    if (!held_sec || !section || 0 != xr_strcmp(held_sec, section)) return;

    const u32 cur = mis->GetState();
    switch (cur)
    {
    case CMissile::eThrow:
    case CMissile::eThrowEnd:
    case CMissile::eShowing:
        // Edge machine already running (or finished) this throw's swing.
        return;
    case CMissile::eThrowStart:
    case CMissile::eReady:
        // Wind-up landed but the eThrow edge hasn't yet (jitter) — release
        // into the swing now, the projectile is spawning this tick.
        mis->OnStateSwitch(CMissile::eThrow, cur);
        return;
    default:
        // Cold: no edge ran (dropped by the slot-switch guard, or the missile
        // equip landed late). Original behavior — normalize, then swing.
        if (cur != CMissile::eIdle)
            mis->OnStateSwitch(CMissile::eIdle, cur);
        mis->OnStateSwitch(CMissile::eThrow, CMissile::eIdle);
    }
}

// Torso bone-part index on the humanoid skeleton (partitions: 0=legs,
// 1=torso, 2=head — stable across stalker/actor visuals). A motion authored
// for this part (the xrr_use_* consumables, norm_torso_*) drives only the upper
// body, so it can overlay the torso while legs/head keep locomoting.
// Full-skeleton motions (bone_or_part == BI_NONE: guitar/harmonica/eat/sleep/
// dinamit) need the full-body override instead — playing them as a torso
// overlay would leave the legs/head independently locomoting through what
// should be a frozen pose.
static const u16 XRR_TORSO_PART = 1;

void CXrrPeerAvatar::play_use_anim(pcstr motion, u8 flags, float duration_sec,
                                   pcstr item_section)
{
    auto* mgr = XrrNetManager::get();

    // Cancel directive (sender aborted the loop/gesture) — drop the prop and
    // release whichever hold (torso overlay or full-body) is active so the
    // next g_SetAnimation pass re-selects.
    if (flags & 0x08)
    {
        if (mgr && m_xrr_prop_end_ms)
            mgr->mirrors().ensure_prop(ID(), nullptr, false);
        m_xrr_prop_end_ms = 0;
        m_bAnimTorsoPlayed = FALSE;
        m_xrr_use_end_ms = 0;
        m_xrr_use_motion = MotionID();
        m_xrr_full_body_end_ms = 0;
        m_xrr_full_body_motion = MotionID();
        Msg("[xrRazom][peer-anim] apply cancel on avatar %u", ID());
        return;
    }

    if (!motion || !motion[0] || !g_Alive())
    {
        Msg("![xrRazom][peer-anim] apply skipped on avatar %u - %s", ID(),
            (motion && motion[0]) ? "dead" : "empty motion");
        return;
    }

    IKinematicsAnimated* ka = smart_cast<IKinematicsAnimated*>(Visual());
    if (!ka)
    {
        Msg("![xrRazom][peer-anim] apply '%s' skipped on avatar %u - no animated visual",
            motion, ID());
        return;
    }

    // The avatar's OMF set doesn't carry every clip the stalker rig has (the
    // PEER_ANIM channel also ships stalker-only sleep/instrument motions) —
    // missing clips are skipped, the body just keeps its current pose. The
    // use-item sound still plays from the handler.
    MotionID m = ka->ID_Cycle_Safe(motion);
    if (!m.valid())
    {
        Msg("![xrRazom][peer-anim] apply '%s' skipped on avatar %u - clip not in its OMF set",
            motion, ID());
        return;
    }

    // Route by the motion's authored bone_or_part. Wire flag 0x10 overrides:
    // the sender picked a full-body-authored stock clip (e.g. stoya_kurit_in2)
    // that must still play as a torso overlay so the legs keep locomoting.
    const bool force_torso = (flags & 0x10) != 0;
    bool full_body = true;
    if (CMotionDef* md = ka->LL_GetMotionDef(m))
        full_body = (md->bone_or_part != XRR_TORSO_PART);
    if (force_torso)
        full_body = false;

    if (full_body)
    {
        // Duration-based, consulted by xrr_full_body_motion() every
        // g_SetAnimation pass — no manual PlayCycle here, the native
        // diff/callback bookkeeping (m_current_legs/torso/head) picks up the
        // change on its own next frame, same as xrr_device_torso_motion.
        // Clear a still-live torso overlay from a PRIOR call first — only one
        // hold should ever be active, and this override is about to write
        // m_current_torso, which would leave the latch with no owner left to
        // clear it (see the release in UpdateCL).
        m_bAnimTorsoPlayed = FALSE;
        m_xrr_use_end_ms = 0;
        m_xrr_use_motion = MotionID();

        m_xrr_full_body_motion = m;
        m_xrr_full_body_end_ms = Device.dwTimeGlobal + u32(duration_sec * 1000.f) + 200u;
    }
    else
    {
        // Clear a still-live full-body override from a PRIOR call first —
        // xrr_full_body_motion() is consulted BEFORE the torso selection
        // this branch relies on, so a stale override would silently block
        // this new torso-only anim from ever showing.
        m_xrr_full_body_end_ms = 0;
        m_xrr_full_body_motion = MotionID();

        // The actor's native one-shot torso mechanism (same as the drop
        // animation): m_bAnimTorsoPlayed holds g_SetAnimation's torso
        // selection on m_current_torso until the blend's
        // AnimTorsoPlayCallBack clears the flag.
        m_bAnimTorsoPlayed    = TRUE;
        m_current_torso       = m;
        m_current_torso_blend = force_torso
            // Partition override for the full-body-authored clip. Explicit
            // speed 1.f — this overload's default (0) MULTIPLIES the def
            // speed, which would freeze the clip on frame 0.
            ? ka->PlayCycle(XRR_TORSO_PART, m, TRUE, AnimTorsoPlayCallBack, this, 0, 1.f)
            : ka->PlayCycle(m, TRUE, AnimTorsoPlayCallBack, this);

        // Duration-based release (the clips are looped, the blend end
        // callback never fires for them — see UpdateCL). Small pad so a
        // stop-at-end clip's own callback wins when it exists.
        m_xrr_use_motion = m;
        m_xrr_use_end_ms = Device.dwTimeGlobal + u32(duration_sec * 1000.f) + 200u;
    }

    // Consumable/instrument prop in the hand for the anim's duration — the
    // shared pure-visual bone-attachment channel mirror NPCs use. Removed
    // in UpdateCL at the deadline; a follow-up use-anim just re-arms it.
    if (mgr && item_section && item_section[0])
    {
        mgr->mirrors().ensure_prop(ID(), item_section, true);
        m_xrr_prop_end_ms = Device.dwTimeGlobal + u32(duration_sec * 1000.f) + 250u;
    }

    Msg("[xrRazom][peer-anim] apply '%s' on avatar %u -> %s dur=%.2f item='%s'",
        motion, ID(), full_body ? "full-body" : "torso", duration_sec,
        item_section ? item_section : "");
}

MotionID CXrrPeerAvatar::xrr_full_body_motion()
{
    return m_xrr_full_body_end_ms ? m_xrr_full_body_motion : MotionID();
}

void CXrrPeerAvatar::Hit(SHit* pHDS)
{
    // Relay to the owning peer, then swallow — no inherited call.
    xrr_relay_npc_hit_to_peer(ID(), *pHDS);
    xrr_send_peer_actor_hit(ID(), *pHDS);
}

void CXrrPeerAvatar::apply_death()
{
    if (!g_Alive()) return;
    Die(this);
}

void CXrrPeerAvatar::Die(CObject* who)
{
    // Skip CActorMP::Die → CActor::Die: that path is written for THE player
    // (death camera, HideShownDialogs, start_tutorial("game_over") — all under
    // IsGameTypeSingle, which is always true here). CEntityAlive::Die still
    // runs the shared chain: death callback, GE_ASSIGN_KILLER, and the ragdoll
    // via character_physics_support()->in_Die().
    conditions().SetHealth(0.f);
    CEntityAlive::Die(who);
    mstate_wishful &= ~mcAnyMove;
    mstate_real    &= ~mcAnyMove;
}
