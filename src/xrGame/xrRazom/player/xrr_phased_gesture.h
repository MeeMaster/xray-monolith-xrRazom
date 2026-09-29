#pragma once
#include "../Include/xrRender/animation_motion.h"

class IKinematicsAnimated;

// PEER_ANIM flag bits of a phased set. The cancel bit 0x08 means EXIT on one.
static const u8 XRR_PEER_ANIM_PHASED  = 0x40;
static const u8 XRR_PEER_ANIM_CONFIRM = 0x80;
static const u8 XRR_PEER_ANIM_EXIT    = 0x08;

enum class XrrGestureEdge : u8 { Enter, Confirm, Exit };

// A full-body clip family <base>_in / _idle / _out / _action_out. The sender sends
// only edges; every phase handoff runs here, on the clip-end signal, because a
// sender-timed handoff that lands after a stop-at-end clip ends replays it from frame 0.
class XrrPhasedGesture
{
public:
    bool active() const { return m_phase != eNone; }
    void reset();

    void on_edge(IKinematicsAnimated* ka, u16 owner_id, pcstr base, u8 flags, u32 wire_mstate);

    // Once per g_SetAnimation, before the legs are chosen: advances the phase and
    // applies the release rules. Invalid = no override.
    MotionID resolve(const MotionID& current_legs, u32 wire_mstate);

private:
    enum EPhase : u8 { eNone, eIn, eIdle, eOut };
    enum EExit  : u8 { eExitNone, eExitOut, eExitAction };

    void start(EPhase phase, const MotionID& motion);
    void start_out(EExit exit);
    void release(pcstr why);

    MotionID m_in, m_idle, m_out, m_action_out;
    MotionID m_motion;
    EPhase   m_phase{ eNone };
    EExit    m_pending{ eExitNone };

    // m_current_legs was seen holding this phase's one-shot; its going invalid is the clip end.
    bool m_seen{ false };
    // The ENTER can land while the player still walks in; movement releases only once armed.
    bool m_armed{ false };

    shared_str m_base;
    u16        m_owner_id{ u16(-1) };
};
