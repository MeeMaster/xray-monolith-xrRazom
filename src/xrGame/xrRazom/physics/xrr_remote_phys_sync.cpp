#include "stdafx.h"
#include "pch_script.h"
#include "xrr_remote_phys_sync.h"

#include "../player/xrr_proxy_stalker.h"
#include "Level.h"
#include "CharacterPhysicsSupport.h"
#include "PHMovementControl.h"

#include "../../../xrPhysics/iPHWorld.h"
#include "PHSynchronize.h"                        // xrServerEntities (in include path)
#include "../../../xrPhysics/PhysicsCommon.h"     // fixed_step

using namespace ACTOR_DEFS;

// Engine console var (Actor_Network.cpp:55).  0=Linear, 1=Bézier, 2=Hermite.
extern int g_cl_InterpolationType;

CRemotePhysSync::CRemotePhysSync(CProxyStalker* owner)
    : m_owner(owner)
    , m_mc(nullptr)
{
    std::memset(m_SCoeff, 0, sizeof(m_SCoeff));
    std::memset(m_HCoeff, 0, sizeof(m_HCoeff));
    m_LastState.enabled = false;
    m_RecalculatedState.enabled = false;
    m_PredictedState.enabled = false;
    m_IStart.Pos.set(0, 0, 0); m_IStart.Vel.set(0, 0, 0);
    m_IRec  = m_IStart;
    m_IEnd  = m_IStart;
}

void CRemotePhysSync::on_net_physic(const SPHNetState& state,
                                    const Fvector&     p_accel,
                                    const Fvector&     cam_dir,
                                    u32                server_timestamp)
{
    net_update_A N_A;
    N_A.dwTimeStamp = server_timestamp;
    N_A.State       = state;

    // Out-of-order or duplicate-timestamp handling — same policy as vanilla
    // CActor::net_Import_Physic (Actor_Network.cpp:483-495).
    if (!m_NET_A.empty() && N_A.dwTimeStamp < m_NET_A.back().dwTimeStamp) return;
    if (!m_NET_A.empty() && N_A.dwTimeStamp == m_NET_A.back().dwTimeStamp)
    {
        m_NET_A.back() = N_A;
    }
    else
    {
        m_NET_A.push_back(N_A);
        if (m_NET_A.size() > 5) m_NET_A.pop_front();
    }

    if (!m_NET_A.empty())
        m_bInterpolate = true;

    m_p_accel = p_accel;
    m_cam_dir = cam_dir;

    // Register for Level's predicted-state pipeline.  Vanilla MP's
    // CActor::net_Import_Physic_proceed (Actor_Network.cpp:505-510) only does
    // AddObject_To_Objects4CrPr + reset CrPr flags — the M_CL_UPDATE handler
    // (Level_network_messages.cpp:197-201) is what calls SetNumCrSteps and
    // sets the activation step.  We don't have a true network ping/lag here,
    // so feed a constant dTime ≈ our send period (50 Hz); CalcNumSteps turns
    // that into ~4 prediction steps which is enough for control_force to
    // push host props through ODE contact.  Without SetNumCrSteps,
    // m_bNeed_CrPr stays false and make_NetCorrectionPrediction never fires.
    Level().AddObject_To_Objects4CrPr(m_owner);

    // Vanilla MP feeds CalcNumSteps with (ping + (now - timeReceive)) — on
    // LAN that's effectively ~0 and yields NumSteps=0 (no prediction loop
    // runs, only PH_B/I/A_CrPr and curve build).  We don't ship sender
    // timestamps yet (Path 2 TODO), so feed dTime=0 to match the LAN-vanilla
    // case explicitly.  Reason for going through CalcNumSteps anyway: keeps
    // the pipeline call shape identical so the swap to real ping later is
    // a one-line change.
    //
    // Why NumSteps=0 is the right choice: the prediction loop runs against
    // a frozen world — the proxy body advances under control_force without
    // contact-constraint clamping from the (frozen) host prop, so
    // PredictedState ends with the body INSIDE the prop's geom.  make_inter-
    // polation then SetPosition's the body to that penetrated position,
    // and the next ODE step's contact callback sees full-velocity geom-deep
    // penetration → fracture-grade E_NL on the prop.  Vanilla LOCAL actor
    // doesn't have this asymmetry — its body position is only updated by
    // ODE integration AFTER constraint solve, so it never teleports inside
    // a prop's geom.  With NumSteps=0, our pipeline matches: no teleport,
    // body advances only via natural ODE on subsequent normal physics ticks
    // (control_force still drives it via SetAcceleration set in PH_B_CrPr).
    const u32 dTime_ms = 0;
    const u32 NumSteps = physics_world()->CalcNumSteps(dTime_ms);
    Level().SetNumCrSteps(NumSteps);

    m_owner->CrPr_SetActivated(false);
    if (NumSteps > 0 && physics_world()->StepsNum() >= NumSteps)
        m_owner->CrPr_SetActivationStep(u32(physics_world()->StepsNum()) - NumSteps);
    else
        m_owner->CrPr_SetActivationStep(0);
}

void CRemotePhysSync::ph_b_crpr()
{
    if (m_owner->CrPr_IsActivated()) return;
    if (m_owner->CrPr_GetActivationStep() > physics_world()->StepsNum()) return;
    if (!m_owner->g_Alive()) return;
    if (m_NET_A.empty()) return;

    m_owner->CrPr_SetActivated(true);

    // Diagnostic: log first PH_B_CrPr per proxy so we can confirm the
    // predicted-state pipeline is running.  Throttled to once per second
    // afterwards.
    static xr_hash_map<u16, u32> s_log_ms;
    const u32 now_ms = Device.dwTimeGlobal;
    auto it = s_log_ms.find(m_owner->ID());
    if (it == s_log_ms.end() || now_ms - it->second > 1000)
    {
        s_log_ms[m_owner->ID()] = now_ms;
        Msg("[xrRazom][crpr] PH_B_CrPr id=%u accel=(%.2f,%.2f,%.2f) NET_A=%u",
            m_owner->ID(), m_p_accel.x, m_p_accel.y, m_p_accel.z, (u32)m_NET_A.size());
    }

    m_IStart.Pos = m_owner->Position();
    if (!m_mc)
        m_mc = m_owner->character_physics_support()->movement();
    m_IStart.Vel = m_mc->GetVelocity();

    CPHSynchronize* pSyncObj = m_owner->PHGetSyncItem(0);
    if (!pSyncObj) return;
    pSyncObj->get_State(m_LastState);

    const net_update_A& N_A = m_NET_A.back();

    if (!N_A.State.enabled)
    {
        pSyncObj->set_State(N_A.State);
        return;
    }

    // Always-remote branch — proxy is never the local actor.  Vanilla
    // CActor::PH_B_CrPr (Actor_Network.cpp:986-1006) for the non-Local
    // case.
    // Always-remote branch — proxy is never the local actor.  Vanilla
    // CActor::PH_B_CrPr (Actor_Network.cpp:986-1006) for the non-Local
    // case.  set_State is unconditional in vanilla — periodic teleport
    // is how it keeps the remote-actor body synced to peer's reported
    // state, with the predicted-state curve providing smoothing between.
    m_owner->PHUnFreeze();
    pSyncObj->set_State(N_A.State);

    // Path C: peer's commanded acceleration drives control_force during
    // the prediction loop AND across subsequent normal physics ticks
    // (SetAcceleration is persistent on the character body until next
    // PH_B_CrPr).
    Fvector accel = m_p_accel;
    m_mc->Calculate(accel, m_cam_dir, 0.f, 0.f, 0.f, false);
    m_mc->GetPosition(m_owner->Position());
    m_owner->Position().set(m_IStart.Pos);
}

void CRemotePhysSync::ph_i_crpr()
{
    if (!m_owner->CrPr_IsActivated()) return;
    if (!m_owner->g_Alive()) return;

    CPHSynchronize* pSyncObj = m_owner->PHGetSyncItem(0);
    if (!pSyncObj) return;
    pSyncObj->get_State(m_RecalculatedState);
}

void CRemotePhysSync::ph_a_crpr()
{
    if (!m_owner->CrPr_IsActivated()) return;
    if (!m_owner->g_Alive()) return;

    CPHSynchronize* pSyncObj = m_owner->PHGetSyncItem(0);
    if (!pSyncObj) return;

    pSyncObj->get_State(m_PredictedState);
    pSyncObj->set_State(m_RecalculatedState);

    if (!m_bInterpolate) return;
    calculate_interpolation_params();
}

void CRemotePhysSync::calculate_interpolation_params()
{
    // Lifted from CActor::CalculateInterpolationParams (Actor_Network.cpp:1076-1243).
    // Orientation fields stripped — stalker animation pipeline owns torso/body
    // yaw via NET_Last in CAI_Stalker::UpdateCL.
    InterpData* pIRec = &m_IRec;
    InterpData* pIEnd = &m_IEnd;

    pIRec->Pos = m_RecalculatedState.position;
    pIRec->Vel = m_RecalculatedState.linear_vel;

    pIEnd->Pos = m_PredictedState.position;
    pIEnd->Vel = m_PredictedState.linear_vel;

    Fvector SP0, SP1, SP2, SP3;
    Fvector HP0, HP1, HP2, HP3;

    SP0 = m_IStart.Pos;
    HP0 = m_IStart.Pos;

    if (m_bInInterpolation)
    {
        u32 CurTime = Level().timeServer();
        float factor = float(CurTime - m_dwIStartTime) / (m_dwIEndTime - m_dwIStartTime);
        if (factor > 1.0f) factor = 1.0f;

        float c = factor;
        for (u32 k = 0; k < 3; k++)
        {
            SP0[k] = c * (c * (c * m_SCoeff[k][0] + m_SCoeff[k][1]) + m_SCoeff[k][2]) + m_SCoeff[k][3];
            SP1[k] = (c * c * m_SCoeff[k][0] * 3 + c * m_SCoeff[k][1] * 2 + m_SCoeff[k][2]) / 3;

            HP0[k] = c * (c * (c * m_HCoeff[k][0] + m_HCoeff[k][1]) + m_HCoeff[k][2]) + m_HCoeff[k][3];
            HP1[k] = (c * c * m_HCoeff[k][0] * 3 + c * m_HCoeff[k][1] * 2 + m_HCoeff[k][2]) / 3;
        }
        SP1.add(SP0);
    }
    else
    {
        if (m_LastState.linear_vel.x == 0 && m_LastState.linear_vel.y == 0 && m_LastState.linear_vel.z == 0)
        {
            HP1.sub(m_RecalculatedState.position, m_RecalculatedState.previous_position);
        }
        else
        {
            HP1.sub(m_LastState.position, m_LastState.previous_position);
        }
        HP1.mul(1.0f / fixed_step);
        SP1.add(HP1, SP0);
    }
    HP2.sub(m_PredictedState.position, m_PredictedState.previous_position);
    HP2.mul(1.0f / fixed_step);
    SP2.sub(m_PredictedState.position, HP2);

    SP3.set(m_PredictedState.position);
    HP3.set(m_PredictedState.position);

    Fvector TotalPath;
    TotalPath.sub(SP3, SP0);
    float TotalLen = TotalPath.magnitude();

    u32 ConstTime = u32((fixed_step - physics_world()->FrameTime()) * 1000)
                  + Level().GetInterpolationSteps() * u32(fixed_step * 1000);

    m_dwIStartTime = m_dwILastUpdateTime;
    m_dwIEndTime   = m_dwIStartTime + ConstTime;

    Fvector V0, V1;
    V0.set(HP1);
    V1.set(HP2);
    float lV0 = V0.magnitude();
    float lV1 = V1.magnitude();

    if (TotalLen != 0)
    {
        if (V0.x != 0 || V0.y != 0 || V0.z != 0)
        {
            if (lV0 > TotalLen / 3)
            {
                HP1.normalize();
                HP1.normalize();
                HP1.mul(TotalLen / 3);
                SP1.add(HP1, SP0);
            }
        }
        if (V1.x != 0 || V1.y != 0 || V1.z != 0)
        {
            if (lV1 > TotalLen / 3)
            {
                HP2.normalize();
                HP2.mul(TotalLen / 3);
                SP2.sub(SP3, HP2);
            }
        }
    }

    for (u32 i = 0; i < 3; i++)
    {
        m_SCoeff[i][0] = SP3[i] - 3 * SP2[i] + 3 * SP1[i] - SP0[i];
        m_SCoeff[i][1] = 3 * SP2[i] - 6 * SP1[i] + 3 * SP0[i];
        m_SCoeff[i][2] = 3 * SP1[i] - 3 * SP0[i];
        m_SCoeff[i][3] = SP0[i];

        m_HCoeff[i][0] = 2 * HP0[i] - 2 * HP3[i] + HP1[i] + HP2[i];
        m_HCoeff[i][1] = -3 * HP0[i] + 3 * HP3[i] - 2 * HP1[i] - HP2[i];
        m_HCoeff[i][2] = HP1[i];
        m_HCoeff[i][3] = HP0[i];
    }

    m_bInInterpolation = true;
}

void CRemotePhysSync::make_interpolation()
{
    m_dwILastUpdateTime = Level().timeServer();

    if (!m_owner->g_Alive() || !m_bInInterpolation) return;

    u32 CurTime = m_dwILastUpdateTime;

    if (CurTime >= m_dwIEndTime)
    {
        m_bInInterpolation = false;
        CPHSynchronize* pSyncObj = m_owner->PHGetSyncItem(0);
        if (!pSyncObj) return;
        pSyncObj->set_State(m_PredictedState);
        return;
    }

    float factor = 0.0f;
    if (m_dwIEndTime != m_dwIStartTime)
        factor = float(CurTime - m_dwIStartTime) / (m_dwIEndTime - m_dwIStartTime);

    Fvector NewPos;
    NewPos.lerp(m_IStart.Pos, m_IEnd.Pos, factor);

    Fvector IPosL, IPosS, IPosH;
    for (u32 k = 0; k < 3; k++)
    {
        IPosL[k] = NewPos[k];
        IPosS[k] = factor * (factor * (factor * m_SCoeff[k][0] + m_SCoeff[k][1]) + m_SCoeff[k][2]) + m_SCoeff[k][3];
        IPosH[k] = factor * (factor * (factor * m_HCoeff[k][0] + m_HCoeff[k][1]) + m_HCoeff[k][2]) + m_HCoeff[k][3];
    }

    Fvector SpeedVector, ResPosition;
    switch (g_cl_InterpolationType)
    {
    case 0:
        ResPosition.set(IPosL);
        SpeedVector.sub(m_IEnd.Pos, m_IStart.Pos);
        SpeedVector.div(float(m_dwIEndTime - m_dwIStartTime) / 1000.0f);
        break;
    case 1:
        for (int k = 0; k < 3; k++)
            SpeedVector[k] = (factor * factor * m_SCoeff[k][0] * 3
                            + factor * m_SCoeff[k][1] * 2
                            + m_SCoeff[k][2]) / 3;
        ResPosition.set(IPosS);
        break;
    case 2:
        for (int k = 0; k < 3; k++)
            SpeedVector[k] = (factor * factor * m_HCoeff[k][0] * 3
                            + factor * m_HCoeff[k][1] * 2
                            + m_HCoeff[k][2]);
        ResPosition.set(IPosH);
        break;
    default:
        ResPosition.set(IPosL);
        SpeedVector.sub(m_IEnd.Pos, m_IStart.Pos);
        SpeedVector.div(float(m_dwIEndTime - m_dwIStartTime) / 1000.0f);
        break;
    }

    if (!m_mc)
        m_mc = m_owner->character_physics_support()->movement();
    m_mc->SetPosition(ResPosition);
    m_mc->SetVelocity(SpeedVector);

    // Anchor XFORM to body so the visual matches the body's authoritative
    // position (handles animation root-bone drift; same idea as the old
    // ai_stalker.cpp:1310-1311 XFORM().translate_over(body_pos) block).
    Fvector body_pos;
    m_mc->GetPosition(body_pos);
    m_owner->XFORM().translate_over(body_pos);
}
