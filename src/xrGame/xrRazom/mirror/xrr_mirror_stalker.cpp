#include "stdafx.h"
#include "pch_script.h"
#include "../core/xrr_engine_bridge.h"
#include "xrr_mirror_apply.h"
#include "ai/stalker/ai_stalker.h"
#include "stalker_movement_manager_smart_cover.h"
#include "stalker_animation_manager.h"
#include "sight_manager.h"
#include "Inventory.h"
#include "Weapon.h"
#include "Level.h"

// Walk/Run comes from the wire's vtier (apply_stalker_flags), which can lag a stop by a
// tick; this only ever downgrades to Stand, so it cannot add a turn stumble.
static void mirror_stalker_gait_stop(CAI_Stalker* stalker)
{
    if (stalker->NET.size() >= 2
        && stalker->movement().target_movement_type() != MonsterSpace::eMovementTypeStand)
    {
        const CCustomMonster::net_update& cur  = stalker->NET.back();
        const CCustomMonster::net_update& prev = stalker->NET[stalker->NET.size() - 2];
        const u32 dt_ms = (cur.dwTimeStamp > prev.dwTimeStamp)
                          ? cur.dwTimeStamp - prev.dwTimeStamp : 0u;
        const bool stale = Level().timeServer() > cur.dwTimeStamp + 350u;
        const float speed = (dt_ms > 0)
                            ? cur.p_pos.distance_to(prev.p_pos) * 1000.f / float(dt_ms)
                            : 0.f;
        const bool speed_stopped = speed < 0.2f;

        // One stopped sample pair (noise, a turn arc) must persist before Stand: the flip
        // restarts the walk cycle. A stale stream downgrades at once, or the mirror slides.
        static const u32 STOP_DEBOUNCE_MS = 150;
        if (speed_stopped)
        {
            if (stalker->m_xrr_stop_since == 0)
                stalker->m_xrr_stop_since = Device.dwTimeGlobal;
        }
        else
            stalker->m_xrr_stop_since = 0;
        const bool stop_held = stalker->m_xrr_stop_since != 0
            && Device.dwTimeGlobal - stalker->m_xrr_stop_since >= STOP_DEBOUNCE_MS;

        if (stale || stop_held)
        {
            stalker->movement().set_movement_type(MonsterSpace::eMovementTypeStand);
            stalker->m_xrr_stop_since = 0;   // consumed — the next walk starts clean
        }
    }
}

// The raw reload state is not the weapon's own: a finished burst's queued idle switch or
// a shot animation ending overwrites it. A burst being replayed is left to finish.
static void hold_mirror_reload(CAI_Stalker* stalker)
{
    if (stalker->m_xrr_reload_weapon == u16(-1)) return;

    CWeapon* weapon = smart_cast<CWeapon*>(stalker->inventory().ActiveItem());
    if (!weapon || weapon->ID() != stalker->m_xrr_reload_weapon)
    {
        stalker->m_xrr_reload_weapon = u16(-1);
        return;
    }
    if (weapon->GetState() != CWeapon::eReload && !weapon->IsWorking())
        weapon->SetState(CWeapon::eReload);
}

static void mirror_stalker_after_inherited(CAI_Stalker* stalker)
{
    hold_mirror_reload(stalker);

    stalker->movement().m_body.current.yaw   = stalker->NET_Last.o_model;
    stalker->movement().m_body.target.yaw    = stalker->NET_Last.o_model;
    // The host's own head angles, never angles recomputed here from its sight target:
    // an NPC can hold a target while facing away from it.
    stalker->movement().m_head.current.yaw   = stalker->NET_Last.o_torso.yaw;
    stalker->movement().m_head.target.yaw    = stalker->NET_Last.o_torso.yaw;
    stalker->movement().m_head.current.pitch = stalker->NET_Last.o_torso.pitch;
    stalker->movement().m_head.target.pitch  = stalker->NET_Last.o_torso.pitch;

    stalker->movement().force_sync_anim_state();

    if (!Device.Paused())
        stalker->animation().update();

    // CCustomMonster::UpdateCL skips its translate_over while a walk/run cycle holds the
    // animation movement controller; without this the mesh drifts off the ODE body.
    stalker->XFORM().translate_over(stalker->NET_Last.p_pos);

    // The only eye_matrix writer, UpdatePositionAnimation, is skipped for
    // mirrors; g_fireParams fires from eye_matrix.
    stalker->eye_pp_s0();

    xrr_mirror_follow_capsule(stalker);
}

void xrr_mirror_stalker_update_cl(CAI_Stalker* stalker, bool after_inherited)
{
    if (after_inherited)
    {
        mirror_stalker_after_inherited(stalker);
        return;
    }

    // CCustomMonster::UpdateCL rotates XFORM from NET_Last only while this is set.
    stalker->m_update_rotation_on_frame = true;
    mirror_stalker_gait_stop(stalker);
}
