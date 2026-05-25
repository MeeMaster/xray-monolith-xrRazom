#pragma once

#include "actor_defs.h"   // ACTOR_DEFS::net_update_A, InterpData (transitively SPHNetState)

class CProxyStalker;
class CPHMovementControl;

// CRemotePhysSync — predicted-state physics sync helper for peer player
// proxies (CProxyStalker).  Lifted from vanilla MP's remote-CActor pipeline
// (Actor_Network.cpp PH_B/I/A_CrPr + CalculateInterpolationParams +
// make_Interpolation) and adapted to live as a member of CProxyStalker rather
// than as methods on CActor.
//
// Wire-driven sample arrives via on_net_physic() — pushes onto m_NET_A,
// registers the owner with Level()'s pObjects4CrPr list, and flips
// m_bNeed_CrPr so the next CLevel::make_NetCorrectionPrediction picks it up.
//
// Per physics-step (called from CProxyStalker::PH_B/I/A_CrPr overrides):
//   1. ph_b_crpr() — set body to received NET state + feed peer's commanded
//      acceleration via Calculate (Path C, now in its proper phase).  Body
//      then advances naturally through the prediction ODE steps and pushes
//      host props it contacts.
//   2. ph_i_crpr() — capture RecalculatedState (post-prediction body pose).
//   3. ph_a_crpr() — capture PredictedState (lookahead pose), restore the
//      body to RecalculatedState, build interpolation curves.
//
// Per render-frame (called from CProxyStalker::UpdateCL):
//   make_interpolation() — sample the curve at current time → SetPosition +
//   SetVelocity on the body.  control_force from ph_b_crpr is no longer
//   active here (it only fires during the prediction phase), so SetVelocity
//   doesn't fight any other drive.
class CRemotePhysSync
{
public:
    explicit CRemotePhysSync(CProxyStalker* owner);

    // Receiver-side: push a new physics sample.  Triggers Level
    // CrPr registration so the next physics tick runs the prediction
    // pipeline on this owner.
    //
    // lag_ms is the one-way network latency estimate (≈ GNS ping / 2).
    // It's fed straight to CalcNumSteps → m_dwNumSteps prediction steps,
    // so peer's reported state can "catch up" to current host time.
    // Match vanilla MP M_CL_UPDATE handler semantics.  Pass 0 on LAN
    // (no prediction) or when ping data isn't available.
    void on_net_physic(const SPHNetState& state,
                       const Fvector&     p_accel,
                       const Fvector&     cam_dir,
                       u32                server_timestamp,
                       u32                lag_ms);

    // CGameObject virtual-hook delegates.
    void ph_b_crpr();
    void ph_i_crpr();
    void ph_a_crpr();

    // Per-frame curve sampling.  No-op until two NET_A samples have arrived
    // (so the curve has both control points).
    void make_interpolation();

    bool active() const { return m_bInterpolate; }

    // Latest peer-commanded acceleration + camera direction, as fed by the
    // most recent on_net_physic().  Consumed per render frame by
    // CProxyStalker::UpdateCL to mirror vanilla CActor::g_Physics — keeps
    // SetAcceleration / SetMaximumVelocity fresh on the character body so
    // the stalker animation pipeline's movement.speed(direction) read
    // reflects peer's commanded intent every frame, not just at NET-sample
    // boundaries.
    void get_drive_inputs(Fvector& accel_out, Fvector& cam_out) const
    {
        accel_out = m_p_accel;
        cam_out   = m_cam_dir;
    }

private:
    void calculate_interpolation_params();

    CProxyStalker*       m_owner;
    CPHMovementControl*  m_mc;            // cached movement controller

    // Latest commanded-accel + cam-dir.  Updated on every on_net_physic;
    // consumed in ph_b_crpr to drive the prediction-phase control_force.
    Fvector              m_p_accel { 0, 0, 0 };
    Fvector              m_cam_dir { 1, 0, 0 };

    // Verbatim from CActor (Actor.h:608-638), minus orientation lerp fields
    // and dead-body branch — the stalker animation pipeline already drives
    // the proxy's body/torso yaw via NET_Last in CAI_Stalker::UpdateCL.
    xr_deque<ACTOR_DEFS::net_update_A> m_NET_A;

    SPHNetState           m_LastState;
    SPHNetState           m_RecalculatedState;
    SPHNetState           m_PredictedState;

    ACTOR_DEFS::InterpData m_IStart;
    ACTOR_DEFS::InterpData m_IRec;
    ACTOR_DEFS::InterpData m_IEnd;

    float m_SCoeff[3][4];   // cubic Bézier coefficients
    float m_HCoeff[3][4];   // cubic Hermite coefficients

    u32  m_dwIStartTime       = 0;
    u32  m_dwIEndTime         = 0;
    u32  m_dwILastUpdateTime  = 0;
    bool m_bInInterpolation   = false;
    bool m_bInterpolate       = false;
};
